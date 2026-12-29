local D=require("vm.debugger")
local Monitor=require("machine.monitor")
local E=require("host.execution")
local pointer=require("machine.pointer")
local limits=require("vm.isa").limits
local Session={}
Session.__index=Session

local function identify(self,image)
    local hash=self.digests[image]
    if not hash then
        hash=E.hex(sha256(image.binary))
        self.digests[image]=hash
    end
    local entry=self.maps[hash]
    if entry and entry.checked~=image then
        D.check(image,entry.map,hash)
        entry.checked=image
    end
    local label=self.labels[hash] or (entry and entry.name)
    if not label and image.data:sub(17,21)=="D2AP\1" then
        label=image.data:sub(25,80):match("^[^%z]+")
    end
    return label,entry and entry.map,hash
end

local function start(platform,machines,output,id,r,program,attachments,host)
    local dev=setmetatable({time=0,labels=r.labels,maps={},digests=setmetatable({},{__mode="k"}),
        state="paused",log={},length=0,total=0,limit=r.limit,timeout=r.timeout},Session)
    local function clock() return dev.time end
    local function rtc() return math.floor(dev.time)%86400 end
    if program then
        local image=platform.vm.prepare(program,r.mode)
        local pc=platform.computer.new(image,{clock=clock,rtc=rtc,sound=output(host,"d2_fm")})
        local parts={"d2_m1","d2_cpu100","d2_ram32","d2_ram32","d2_video","d2_fm"}
        local config=assert(platform.hardware.configure(parts,image.ram))
        for key,data in pairs(attachments) do pc:attach(tonumber(key),data) end
        platform.connect(pc,nil,config,{direct=true})
        machines[id]={pc=pc,host=host,frames={},network=0}
        display(id,true)
        dev.labels[E.hex(sha256(program))]=r.name
    end
    local m=assert(machines[id],"Computer is not running")
    local pc=m.pc
    pc.clock,pc.since,pc.rtc=clock,0,rtc
    if not r.resume then pc.elapsed=0 end
    dev.hz=pc.hardware.speed*1000000
    m.dev,dev.pc=dev,pc
    dev.audio=m.host.audio.advance
    dev.monitor=Monitor.new(pc,seconds,function(image) return identify(dev,image) end)
    if r.shift then pc:keyboard(256) dev.shift=true end
    if r.trace then dev.monitor:record(true) end
    return {state=dev.state}
end

-- Arm before the first instruction even for a short-lived process launched from the shell.
function Session:arm()
    local pending=self.pendingBreak
    local cpu=self.pc.cpu
    if pending.seen[cpu] then return end
    local name,_,hash=identify(self,cpu.image)
    if pending.program~=name and pending.program~=hash then
        pending.seen[cpu]=true
        return
    end
    self.pendingBreak=nil
    return self.monitor:breakpoint(nil,pending.where)
end

local function listing(d,r,bytes)
    local map=D.listing(bytes)
    local cpu=r.pid~=nil and d.monitor:cpu(r.pid)
    if cpu then
        local _,_,digest=identify(d,cpu.image)
        D.check(cpu.image,map,digest)
    end
    d.maps[map.hash]={map=map,name=r.name,checked=cpu and cpu.image or nil}
    return {sha256=map.hash,functions=#map.functions,name=r.name}
end

local function memory(m,pid,r,raw)
    local cpu,id=m:cpu(pid)
    local address=E.integer(r.address or 0,"address",0,cpu.size-1)
    local max=math.min(cpu.size-address,raw and limits.ram or 65536)
    local size=E.integer(r.size or (raw and max or math.min(max,64)),"size",1,max)
    local bytes=cpu:read(address,size)
    local info={pid=id,address=address,size=size}
    if raw then return info,bytes end
    info.hex=E.hex(bytes)
    if size==1 or size==2 or size==4 then
        local n=0
        for i=size,1,-1 do n=n*256+bytes:byte(i) end
        info.unsigned=n
        info.signed=n>=2^(size*8-1) and n-2^(size*8) or n
    end
    return info
end

local function instructions(m,pid,r)
    local cpu,id=m:cpu(pid)
    local top=cpu.stack[cpu.depth]
    local fid=E.integer(r.func or top.fid,"func",1,#cpu.image.funcs)
    local last=cpu.image.funcs[fid].len
    local first=E.integer(r.pc or (fid==top.fid and math.max(1,top.pc-4) or 1),"pc",1,last)
    local count=E.integer(r.count or 12,"count",1,256)
    local _,map=m.symbols(cpu.image)
    local rows={}
    for pc=first,math.min(last,first+count-1) do
        local row=D.location(cpu,map,fid,pc)
        row.current=fid==top.fid and pc==top.pc
        rows[#rows+1]=row
    end
    return {pid=id,instructions=rows}
end

local function key(pc,r)
    local bank=E.integer(r.bank,"bank",0,3)
    local state=pc.keyboardState[bank].mask
    if r.mask then
        pc:keyboard(E.integer(r.mask,"mask",0,2147483647),bank)
    else
        local bitMask=bit.lshift(1,E.integer(r.bit,"bit",0,30))
        local down=r.down~=false
        local value=down and bit.bor(state,bitMask) or bit.band(state,bit.bnot(bitMask))
        pc:keyboard(value,bank)
        if down and r.code and r.code~=0 then pc:input(r.code) end
        if r.down==nil then pc:keyboard(state,bank) end
    end
    return {bank=bank,mask=pc.keyboardState[bank].mask}
end

local function mouse(pc,r)
    assert(pc.inputMode>=2,"Mouse input is disabled by the guest")
    local x=E.integer(r.x,"x",-32768,32767)
    local y=E.integer(r.y,"y",-32768,32767)
    local index=E.integer(r.screen or 0,"screen",0,1)
    local _,_,width,height=pc:output(index)
    if bit.band(pc.inputMode,4)==0 then
        assert(width and x>=0 and x<width and y>=0 and y<height,"Outside the display")
    end
    local click=r.cmd=="click"
    local buttons=E.integer(r.buttons or (click and 1 or 0),"buttons",0,7)
    local wheel=E.integer(r.wheel or 0,"wheel",-32768,32767)
    pc.focusOutput=index
    local mods=(r.ctrl and 65536 or 0)+(r.shift and 131072 or 0)
    pointer.push(pc,x,y,buttons+mods,wheel)
    if click and pc.inputMode>=4 then
        local relative=bit.band(pc.inputMode,4)~=0
        pointer.push(pc,relative and 0 or x,relative and 0 or y,mods,0)
    end
    return {queued=true}
end

local run={run=true,boot=true,continue=true,wait=true,exec=true,step=true,next=true,finish=true}

return function(platform,machines,output,id,r,bytes,attachments,host)
    local cmd=r.cmd
    if cmd=="start" then return start(platform,machines,output,id,r,bytes,attachments,host) end
    local d=machines[id].dev
    local pc,m=d.pc,d.monitor
    local pid=r.pid or d.pid
    if r.pid~=nil then E.integer(r.pid,"pid",0,16) end
    if run[cmd] then return E.run(d,r) end
    if cmd=="status" then return E.status(d) end
    if cmd=="ps" then return {processes=m:ps()} end
    if cmd=="where" then return m:location(pid) end
    if cmd=="inspect" then return m:inspect(pid) end
    if cmd=="disasm" then return instructions(m,pid,r) end
    if cmd=="devices" then return m:devices() end
    if cmd=="console" then return {console=E.screen(pc)} end
    if cmd=="symbols" then return listing(d,r,bytes) end
    if cmd=="read" or cmd=="dump" then return memory(m,pid,r,cmd=="dump") end
    if cmd=="screenshot" then
        local index=E.integer(r.screen or 0,"screen",0,1)
        local frame,frames,w,h=pc:output(index)
        assert(frame,"No frame on this display")
        return {screen=index,width=w,height=h,frames=frames},frame
    end
    if cmd=="break" then
        assert(type(r.where)=="string" and #r.where>0,"Expected a breakpoint location")
        if r.program then
            assert(type(r.program)=="string" and not r.pid,"Choose either program or pid")
            assert(not d.pendingBreak,"Clear the pending program breakpoint first")
            d.pendingBreak={where=r.where,program=r.program,seen=setmetatable({},{__mode="k"})}
            local locations=d:arm()
            return {locations=locations,program=r.program,pending=not locations}
        end
        return {locations=m:breakpoint(pid,r.where)}
    end
    if cmd=="watch" then
        local address=E.integer(r.address,"address",0,limits.ram-1)
        local size=E.integer(r.size or 1,"size",1,64)
        m:watch(pid,address,size)
        return {address=address,size=size}
    end
    if cmd=="clear" then
        m:clear(pid)
        if not r.pid then d.pendingBreak=nil end
        return {cleared=true}
    end
    if cmd=="trace" then m:record(r.enabled~=false) return {enabled=m.trace~=nil} end
    if cmd=="profile" then
        m:profile(r.mode or "sample")
        return {mode=r.mode or "sample"}
    end
    if cmd=="report" then return m:report(E.integer(r.top or 15,"top",1,256)) end
    if cmd=="text" then
        assert(pc.textMode,"Text input is disabled by the guest")
        assert(type(r.text)=="string" and #r.text<=4096 and not r.text:find("%z"),"Invalid input text")
        local count=pc.textQueue and pc.textQueue.last-pc.textQueue.first or 0
        local _,length=r.text:gsub("[^\128-\191]","")
        assert(count+length<=1024,"Text input queue full")
        pc:input(r.text)
        return {queued=length}
    end
    if cmd=="key" then return key(pc,r) end
    if cmd=="mouse" or cmd=="click" then return mouse(pc,r) end
    if cmd=="release" then pc:releaseKeys() return {released=true} end
    if cmd=="power" then return {accepted=pc:pressPower()} end
    error("Unknown command")
end
