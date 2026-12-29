local Folder={}
Folder.__index=Folder

function Folder:scan(force)
    local now=seconds()
    if not force and self.checked and now-self.checked<0.4 then return self.revision end
    local rev,files=self.io.scan(self.revision)
    if rev<0 then return rev end
    self.checked=now
    if files then self.revision,self.files=rev,files end
    return rev
end

function Folder:read(key,offset,count)
    return self.io.read(key,offset,count)
end

function Folder:stage(key,offset,bytes,replace)
    return self.io.stage(key,offset,bytes,replace)
end

function Folder:cancel() self.io.discard() end
function Folder:close() self:cancel() end

function Folder:commit(changes,charge)
    for key,e in pairs(changes) do
        local rc=self.io.change(key,e.parent,e.type,e.size,e.name)
        if rc<0 then self:cancel() return rc end
        charge(math.min(e.size,65536))
    end
    local rc=self.io.commit()
    self.checked=nil
    if rc<0 then self:cancel() return rc end
    local rev=self:scan(true)
    return rev<0 and rev or 0
end

return function(host,port,id)
    local io=host.usb[port]
    return {folder=setmetatable({io=io,id=id,files={},revision=0},Folder)}
end
