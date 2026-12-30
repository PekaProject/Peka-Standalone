package.loaders={package.loaders[1],function(name)
    if not name:match("^[%w_]+%.[%w_]+$") then return end
    local path=name:gsub("%.","/")..".lua"
    return assert(loadstring(resource(path),"@"..path))
end}

-- Grow in small areas except on Apple Silicon, where a second allocation can flush the cache.
local area=jit.os=="OSX" and jit.arch=="arm64" and 8192 or 64
jit.opt.start("sizemcode="..area,"maxmcode=8192","maxtrace=8000")

local memory=require("d2.memory")
local platform=require("machine.platform").new({
    memory=memory,
    version=resource("VERSION"),
    firmware=function() return resource("bios.d2") end,
    font=function() return resource("fonts/unifont.bitmap") end,
    crypto={sha256=sha256,ed25519_verify=verify}
})
local Sound=require("machine.sound")
local pointer=require("machine.pointer")
local hibernate=require("machine.hibernate")
local hardware=platform.hardware
local machines={}
local bridge=require("host.network")
local lan=require("machine.lan").new(bridge)
local flash=require("host.folder")

local function output(host,card)
    local audio=host.audio
    if not card or not audio then return end
    local function stream(rate,samples,gain)
        local id=audio.play(rate,samples,gain,1,true)
        if id then return id,function(chunk) audio.feed(id,chunk) end end
    end
    return Sound.new({
        load=function(_,rate,data) return {rate=rate,data=data} end,
        play=function(sample,gain,pitch) return audio.play(sample.rate,sample.data,gain,pitch,false) end,
        stream=card=="d2_fm" and stream or nil,pcm=stream,active=audio.active,stop=audio.stop,time=audio.time,
        pause=audio.pause,resume=audio.resume,update=audio.gain,volume=audio.gain,pan=audio.pan,
        input=audio.record and {clock=seconds,request=function(ready) ready(audio.record()) end,
            info=function() return {sample_rate=48000,channels=1,bits_per_sample=16} end,
            fetch=audio.fetch}
    })
end

local function rtc()
    local t=os.date("*t")
    return (t.hour*60+t.min)*60+t.sec
end

local function disk(host,slot,sectors)
    if not sectors then return end
    local device=host.drive(slot,sectors)
    device.sectors,device.store,device.generation=sectors,{fingerprint=device.fingerprint},0
    return device
end

local function connect()
    local line={router="ethernet",gateway="internet",count=0}
    local links={}
    for id,m in pairs(machines) do
        if m.network~=0 then
            links[id]=line
            line.count=line.count+1
        end
    end
    lan:connect(links)
    for id,n in pairs(lan.nodes) do
        if machines[id].network==1 then
            n.flags,n.gateway=1,nil
            for _,s in pairs(n.sockets) do
                if s.remote then s:fail(-100) end
            end
        end
    end
end

function display(id,second)
    local m=machines[id]
    if second==m.second then return end
    m.pc.monitors={[0]={{w=1,h=1}},[1]=second and {{w=1,h=1}} or {}}
    if not second then m.pc.focusOutput=0 end
    m.second=second
    m.frames[1]=nil
    m.shape,m.sprite=nil,nil
end

function boot(id,host,parts,serial,bios,network,second,medium,snapshot,executor)
    if medium~="" then parts.medium=medium end
    local cfg=assert(hardware.configure(parts))
    local pc,pool=platform.boot(parts,{
        hdd=disk(host,0,cfg.hdd),secondary=disk(host,1,cfg.secondary),floppy=disk(host,2,cfg.disk),
        settings=bios,save=function(_,value) return host.saveBios(value) end,
        clock=seconds,rtc=rtc,sound=output(host,cfg.audio),usb={count=2},mode=executor
    })
    local m={pc=pc,pool=pool,host=host,frames={},network=network,
        credit=hardware.budget(cfg.speed,100000000/60)}
    machines[id]=m
    pc.box={serial=serial,parts=parts}
    if snapshot then
        hibernate.restore(snapshot,pc,pool,platform.vm.loader,nil,crc32)
        pc:releaseKeys()
    end
    display(id,second)
    if executor then return "" end
    local nic=lan:attach(pc,id,serial)
    nic.host=host
    connect()
    return nic.ip
end

function networkMode(id,mode)
    machines[id].network=mode
    connect()
end

function replace(id,slot,part)
    local m=machines[id]
    local pc=m.pc
    local parts=pc.box.parts
    if part=="" then part=false end
    assert(hardware.change(parts,slot,part))
    if not pc.stalled then
        local device
        if part and slot==6 then device=output(m.host,part)
        elseif part and slot==7 then device=disk(m.host,0,hardware.parts[part][3])
        elseif part and slot==8 and not hardware.floppy(part) then device=disk(m.host,1,hardware.parts[part][3]) end
        hardware.replace(pc,slot,part,device)
    end
    parts[slot]=part
end

function floppy(id,medium)
    local m=machines[id]
    local pc=m.pc
    local parts=pc.box.parts
    if medium=="" then medium=nil end
    if medium then assert(hardware.accepts(parts,medium)) end
    if not pc.stalled then
        local drive=medium and disk(m.host,2,hardware.media[medium].sectors)
        hardware.replaceMedium(pc,drive)
    end
    parts.medium=medium
end

function plug(id,port,token)
    local m=machines[id]
    if not m.pc.stalled then
        m.pc.bus:plug(port,token>0 and flash(m.host,port,token) or nil)
    end
end

function keyboard(id,bank,mask,code)
    local pc=machines[id].pc
    if bank>=0 then pc:keyboard(mask,bank) end
    if code~=0 then pc:input(code) end
end
function text(id,value) machines[id].pc:input(value) end
function mouse(id,x,y,buttons,wheel) pointer.push(machines[id].pc,x,y,buttons,wheel) end
function release(id) machines[id].pc:releaseKeys() end
function power(id) return machines[id].pc:pressPower() end
function focus(id,output) machines[id].pc.focusOutput=output end

local function send(m,index)
    local frame,count,w,h=m.pc:output(index)
    if frame and m.frames[index]~=count then
        m.host.frame(index,w,h,frame)
        m.frames[index]=count
    elseif not frame and m.frames[index] then
        m.host.frame(index,0,0,"")
        m.frames[index]=nil
    end
end

function step(id,slice,unlimited,gain,microphone)
    local m=machines[id]
    local pc=m.pc
    if pc.nic then bridge:update(pc.nic) end
    if pc.sound then
        if gain~=pc.sound.external then pc.sound:setGain(gain) end
        pc.sound:inputFrame(microphone)
        pc.sound:update()
    end

    -- Uncapped execution still yields to the other machines and the window thread.
    local now=seconds()
    local deadline=now+slice
    local remaining=m.credit(now)
    local wait=0
    while unlimited or remaining>0 do
        local state,used,delay=pc:run(unlimited and 65536 or math.min(remaining,65536))
        now=seconds()
        remaining=m.credit(now,unlimited and 0 or used)
        if state=="halt" or state=="power" then
            if state=="halt" and delay~=0 then error("D2 halt "..tostring(delay)) end
            return pc.powerRequest or "off"
        elseif state=="sleep" then
            wait=math.min(20,math.ceil(delay*1000))
            break
        elseif state=="frame" then break
        elseif state~="budget" then
            error("D2: "..state.." "..tostring(delay))
        end
        if now>=deadline then break end
    end
    if not unlimited and remaining==0 and wait==0 then wait=1 end
    if #pc.serial>0 then
        io.stderr:write(pc.serial)
        pc.serial=""
    end
    send(m,0)
    if m.second then send(m,1) end
    local info=pc.card and pc.card.pointer
    local sprite=info and pc.card.sprites[info.id]
    if info~=m.shape or sprite~=m.sprite then
        if sprite then
            m.host.cursor(info.x,info.y,sprite.w,sprite.h,memory.read(sprite.ram,0,sprite.w*sprite.h*4))
        else m.host.cursor(0,0,0,0,"") end
        m.shape,m.sprite=info,sprite
    end
    local capture=pc.sound and pc.sound.capture
    return "",wait,pc.inputMode,pc.textMode,pc.stalled,capture and capture.token
end

function freeze(id)
    local m=machines[id]
    if not hibernate.canSave(m.pc) then return end
    m.pc:releaseKeys()
    return hibernate.save(m.pc,m.pool,crc32)
end

function stop(id)
    local m=machines[id]
    if not m then return end
    if m.dev then m.dev.monitor:close() end
    if m.pool then m.pool:clear() else m.pc:disconnect() end
    machines[id]=nil
    connect()
    collectgarbage()
end

function developer(...)
    return require("host.developer")(platform,machines,output,...)
end
