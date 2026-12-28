local host={}

-- При прямом запуске D2IR на Apple Silicon выделение следующей
-- области кода иногда заканчивается сбросом всех трасс LuaJIT.
function host.configureD2()
    if not jit or not jit.status() then return "off" end
    for i,value in pairs(arg or {}) do
        if type(i)=="number" and i<0 and value:match("^%-O") then return "custom" end
    end
    if jit.os~="OSX" or jit.arch~="arm64" then return "stock" end
    jit.opt.start("sizemcode=2048","maxmcode=2048")
    return "sizemcode=2048,maxmcode=2048"
end

-- LuaJIT резервирует буфер по запрошенному размеру ещё до чтения файла.
function host.read(path,limit)
    local file=assert(io.open(path,"rb"))
    local size=file:seek("end")
    if size and size>limit then
        file:close()
        error("Размер файла "..path.." превышает "..limit.." байт")
    end
    if not size or not file:seek("set") then
        file:close()
        error("Не удалось определить размер файла "..path)
    end
    local bytes=size==0 and "" or file:read(size)
    local extra,err=file:read(1)
    file:close()
    assert(bytes and not err,"Не удалось прочитать файл "..path)
    assert(#bytes==size and not extra,"Во время чтения изменился размер файла "..path)
    return bytes
end

return host
