local console=require("machine.console")
local E={}

function E.integer(value,name,low,high)
    assert(type(value)=="number" and value>=low and value<=high and value%1==0,
        name.." must be an integer in "..low..".."..high)
    return value
end

function E.hex(bytes)
    return (bytes:gsub(".",function(c) return string.format("%02x",c:byte()) end))
end

function E.screen(pc)
    return (console(pc):gsub("%s+$",""))
end

local function terminal(pc)
    local out=not pc.bios and pc.card and pc.card[0]
    -- D2H6 restores text cells before the first redraw.
    return out and (out.active=="text" or (pc.restored and not out.active and out.text and pc.inputMode<2))
end

local function prompt(d)
    local pc=d.pc
    return terminal(pc) and pc.textMode and (d.prompt=="" or E.screen(pc):sub(-#d.prompt)==d.prompt)
end

local function desktop(pc)
    return not pc.bios and pc.frame and pc.inputMode>=10 and pc.textMode
end

local function capture(d,chunk)
    if d.length<65536 then
        local s=chunk:sub(1,65536-d.length)
        d.log[#d.log+1]=s
        d.length=d.length+#s
    end
    d.total=d.total+#chunk
end

function E.status(d)
    local pc,mon=d.pc,d.monitor
    local output=table.concat(d.log)
    return {state=d.state,where=mon:location(d.pid),steps=mon.steps,cost=mon.cost,clock=pc:seconds(),
        frames=pc.frames,width=pc.width,height=pc.height,inputMode=pc.inputMode,textMode=pc.textMode or false,
        serial=output,skippedBytes=d.total-#output,value=d.value,watch=d.change,power=pc.powerRequest}
end

local conditions={halt=true,ready=true,desktop=true,prompt=true,terminal=true,sleep=true,frame=true,output=true}
local function reached(d,condition,event)
    local pc=d.pc
    if condition==event then return true end
    if condition=="desktop" then return event=="frame" and desktop(pc) end
    if condition=="terminal" then return event=="sleep" and terminal(pc) end
    if condition=="prompt" then return (event=="frame" or event=="sleep") and prompt(d) end
    if condition=="ready" then
        if pc.bios or not pc.frame then return false end
        if d.prompt=="" then return event=="frame" or event=="sleep" end
        if event=="sleep" then return prompt(d) end
        return event=="frame" and (pc.inputMode~=1 or prompt(d))
    end
end

local function onStart(d,cmd,request)
    local mon=d.monitor
    mon.target=nil
    if cmd=="step" or cmd=="next" or cmd=="finish" then
        local count=E.integer(request.count or 1,"count",1,1000000000)
        assert(cmd=="step" or count==1,"Only step accepts a count")
        mon:step(request.pid or d.pid,cmd,count)
    end
    if cmd=="exec" then
        local text=request.text
        assert(type(text)=="string" and #text<1024 and not text:find("[%z\r\n]"),
            "Expected one shell command shorter than 1024 bytes")
        if d.pc.bios then
            d.shift=true
            d.pc:keyboard(d.shellMask)
        else
            assert(prompt(d) or (request["until"]=="terminal" and terminal(d.pc) and d.pc.textMode),
                "Boot with --shell first, or reset with shell enabled")
            d.pc:input(text.."\r")
            return d.pc.frames
        end
    end
end

-- The clock advances only during guest work and sleeps, including in an interactive session.
function E.run(d,r)
    local pc,mon,cmd=d.pc,d.monitor,r.cmd
    local limit=E.integer(r.limit or d.limit,"limit",1,1000000000000)
    local timeout=r.timeout or d.timeout
    assert(type(timeout)=="number" and timeout>0 and timeout<=3600,"timeout must be in (0, 3600] seconds")
    local frames=r.frames and E.integer(r.frames,"frames",1,10000000)
    local millis=r.ms and E.integer(r.ms,"ms",1,3600000)
    local condition=r["until"]
    if cmd=="exec" then condition=condition or "prompt" end
    if not condition and (cmd=="wait" or cmd=="boot") and not frames and not millis then
        condition=d.shift and "prompt" or "ready"
    end
    assert(not condition or conditions[condition],"Unknown wait condition")
    assert(not r.contains or type(r.contains)=="string" and #r.contains>0,"Expected text to find")
    local sent=onStart(d,cmd,r)
    local start,base,first,now=seconds(),mon.cost,pc.frames,d.time
    local deadline=start+timeout
    local untilTime=millis and now+millis/1000
    local goal=frames and first+frames
    local lastScreen=-1
    d.pid,d.value,d.change=nil,nil,nil
    local function finish(reason,pid,value)
        mon.target=nil
        d.state,d.pid,d.value=reason,pid,value
        local s=E.status(d)
        s.ms,s.spent=(seconds()-start)*1000,mon.cost-base
        if cmd=="exec" or reason=="prompt" or reason=="terminal" or r.contains then s.console=E.screen(pc) end
        return s
    end
    while true do
        if interrupted() then return finish("interrupted") end
        if seconds()>=deadline then return finish("timeout") end
        local remaining=limit-(mon.cost-base)
        if remaining<=0 then return finish("limit") end
        local grant=math.min(65536,remaining)
        if untilTime then
            local ticks=math.ceil((untilTime-d.time)*d.hz)
            if ticks<=0 then return finish("time") end
            grant=math.min(grant,ticks)
        end
        if d.pendingBreak then d:arm() end
        local event,n,value,pid=mon:run(grant)
        local previous=d.time
        d.time=d.time+n/d.hz
        if event=="sleep" then d.time=math.min(untilTime or math.huge,d.time+value+.000001) end
        local sound=pc.sound
        if sound and (sound.pcm or sound.song or next(sound.voices)) then
            d.audio(d.time-previous)
            if sound.song then sound:update() end
        end
        if #pc.serial>0 then
            capture(d,pc.serial)
            pc.serial=""
        end
        if event=="out" then
            capture(d,tostring(value).."\n")
            if condition=="output" then return finish("output",pid,value) end
        elseif event=="watch" then
            d.change={address=value.address,before=E.hex(value.before),after=E.hex(value.after),writer=value.writer}
            return finish(event,pid)
        elseif event~="budget" and event~="frame" and event~="sleep" then
            return finish(event,pid,value)
        end
        if goal and pc.frames>=goal then return finish("frames") end
        if r.contains and pc.frames~=lastScreen then
            lastScreen=pc.frames
            if E.screen(pc):find(r.contains,1,true) then return finish("match") end
        end
        if d.shift and not pc.bios and (event=="frame" or event=="sleep") and prompt(d) then
            d.shift=nil
            pc:keyboard(0)
            if cmd=="exec" and not sent then
                pc:input(r.text.."\r")
                sent=pc.frames
            end
        end
        if condition and not r.contains and reached(d,condition,event) then
            if cmd~="exec" or (sent and sent<pc.frames and
                (not pc.textQueue or pc.textQueue.first==pc.textQueue.last)) then
                return finish(condition)
            end
        end
    end
end

return E
