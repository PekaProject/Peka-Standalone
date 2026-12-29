local Gateway=require("machine.gateway")
local Network={}

function Network:request(nic,pid,op,param,data)
    if op~=20 then return -13 end
    local req=Gateway.parse(op,param,data)
    if not req then return -22 end
    local s,err=nic:socket(pid,"http")
    if not s then return err end
    local rc=nic.host.http(s.fd,req.url,req.timeout,req.method,req.headers,req.body)
    if rc<0 then s:close() return rc end
    s.host,s.port,s.gateway=req.host,req.port,nic.gateway
    s.remote,s.connecting=self,true
    return s.fd
end

function Network:update(nic)
    for fd,s in pairs(nic.sockets) do
        if s.remote==self and s.connecting and not s.error then
            local status,length,headers=nic.host.response(fd)
            if status then
                s.connecting=nil
                if status<0 then s:fail(status)
                else
                    s.status,s.headers=status,headers
                    nic.rx=nic.rx+length
                    s:wake()
                end
            end
        end
    end
end

function Network:poll(s) return s.connecting and 0 or 5 end
function Network:write() return -22 end

function Network:read(s,len)
    return s.nic.host.receive(s.fd,len)
end

function Network:drop(s)
    s.nic.host.cancel(s.fd)
end

return Network
