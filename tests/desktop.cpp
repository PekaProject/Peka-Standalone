#include "manager.h"
#include <iostream>

static void expect(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static lua_State* checkGuest(Runtime& vm, const char* source) {
    auto* L = vm.begin("power");
    lua_settop(L, 0);
    if (luaL_loadstring(L, source)) throw std::runtime_error(lua_tostring(L, -1));
    vm.invoke(1);
    return L;
}

static void waitFor(Computer& pc, Runtime& vm, const char* condition, double timeout = 8) {
    auto end = seconds() + timeout;
    do {
        auto delay = pc.tick(0.004);
        if (lua_toboolean(checkGuest(vm, condition), -1)) return;
        SDL_Delay(delay);
    } while (seconds() < end && pc.running());
    if (pc.running()) checkGuest(vm, "for i,m in pairs(hosts) do print(i, m.pc.frames, m.pc.inputMode, require('machine.console')(m.pc)) end");
    throw std::runtime_error("Guest timeout: "s + condition);
}

static void install(Runtime& vm, Computer& pc) {
    auto click = [&](int x, int y) {
        int w, h;
        SDL_GetWindowSize(pc.main->handle(), &w, &h);
        for (bool down : {true, false}) {
            SDL_Event e{};
            e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.down = down;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.x = x * w / 640.f;
            e.button.y = y * h / 400.f;
            pc.event(*pc.main, e);
        }
    };
    waitFor(pc, vm, "local p=hosts[2].pc return not p.bios and p.inputMode==11 and p.width==640 and p.textMode");
    checkGuest(vm, "first=hosts[2].pc.frames");
    click(452, 319);
    waitFor(pc, vm, "return hosts[2].pc.frames>first");
    click(162, 316);
    waitFor(pc, vm, "return hosts[2].pc.frames>=first+3");
    expect(fs::file_size(pc.profile.disk(0, 128 * MiB)) > MiB, "Empty HDD after installation");
    pc.eject();
    checkGuest(vm, "prior=hosts[2]");
    click(440, 316);
    waitFor(pc, vm, "return hosts[2]~=prior and hosts[2].pc.inputMode==11 and hosts[2].pc.width==640 and not hosts[2].pc.bios");
    checkGuest(vm, "prior=nil");
    std::cout << "PekOS installed and restarted\n";
}

static void terminal(Runtime& vm, Computer& pc, bool online) {
    checkGuest(vm, "function terminal() return require('machine.console')(hosts[1].pc) end");
    auto prompt = "return terminal():match('C:/>%s*$')";
    auto boot = [&] {
        pc.reset();
        vm.call("keyboard", 0, 1, 0, 256, 0);
        waitFor(pc, vm, prompt);
        vm.call("release", 0, 1);
    };
    boot();
    pc.paste("echo PekaSaved > C:/home/documents/check.txt\r");
    waitFor(pc, vm, "return terminal():find('check.txt',1,true) and terminal():match('C:/>%s*$')");
    boot();
    pc.paste("type C:/home/documents/check.txt\r");
    waitFor(pc, vm, "return terminal():find('PekaSaved',1,true) and terminal():match('C:/>%s*$')");
    std::cout << "Persistent disk OK\n";
    if (online) {
        pc.paste("update --check\r");
        waitFor(pc, vm, "return terminal():match('update %-%-check.-PekOS %d+%.%d+%.%d+') and terminal():match('C:/>%s*$')", 20);
        pc.paste("install dev\r");
        waitFor(pc, vm, "return terminal():find('Y / Esc',1,true)", 16);
        pc.paste("y");
        waitFor(pc, vm, "return terminal():find('Установка завершена',1,true)", 30);
        std::cout << "Peka Dev installed from Pages\n";
    }
}

static void devices(Runtime& vm, Computer& pc, const fs::path& home) {
    auto dir = home / "usb";
    fs::create_directory(dir);
    saveBytes(dir / "sample.txt", "input");
    pc.plug(0, dir);
    pc.plug(1, dir, true);
    checkGuest(vm, R"(
        local a,b=hosts[1].pc.bus.usb[1].folder,hosts[1].pc.bus.usb[2].folder
        assert(a:scan(true)>0 and b:scan(true)>0)
        local k=next(a.files)
        assert(a:read(k,0,50)=="input")
        assert(a:stage(k,0,"!",true)==-30)
        function save(data)
            local file={[k]={parent=0,type=1,name="sample.txt",size=#data}}
            return b:commit(file,function() end)
        end
        assert(b:stage(k,0,"guest",true)==0 and save("guest")==0)
        assert(b:stage(k,0,"lost",true)==0)
    )");
    expect(readBytes(dir / "sample.txt", 32) == "guest", "USB write");
    saveBytes(dir / "sample.txt", "outside");
    checkGuest(vm, "assert(save('lost')==-116)");
    expect(readBytes(dir / "sample.txt", 32) == "outside", "USB conflict");
    pc.plug(1);
    pc.plug(0);
}

static void network(Runtime& vm, Computer& pc, Computer& other) {
    expect(!pc.ip.empty() && pc.ip != other.ip, "LAN addresses");
    checkGuest(vm, R"(
        local a,b=hosts[1].pc.nic,hosts[2].pc.nic
        assert(a.line and a.line==b.line)
        local server=b:bind(2,"listen",4321)
        local client=a:dial(1,b.ip,4321)
        local fd=b.sockets[server]:accept()
        assert(a.sockets[client]:write("ping")==4)
        local n,reply=b.sockets[fd]:read(4)
        assert(n==4 and reply=="ping")
        local tx,rx=a:bind(1,"udp",1234),b:bind(2,"udp",1234)
        assert(a.sockets[tx]:sendto(b.ip,1234,"lan")==3)
        local size,msg=b.sockets[rx]:read(3)
        assert(size==3 and msg=="lan")
        a:release(1)
        b:release(2)
        assert(a.world.bridge:request(a,1,20,0,"GET\0https://example.invalid/\0\0")>0)
    )");
    expect(!pc.network.pending().empty(), "Private HTTP request bypassed consent");
    auto settings = pc.profile.config;
    settings.network = 1;
    pc.apply(settings);
    expect(pc.network.pending().empty(), "Network access survived disconnect");
    checkGuest(vm, "local n=hosts[1].pc.nic assert(n.line and not n.gateway)");
    settings.network = 2;
    pc.apply(settings);
}

static void checkDefault(Runtime& vm, const fs::path& root, bool online) {
    auto path = root / pathOf("Домашний ПК.peka");
    Profile::create(path, "One", media().disk);
    Profile::create(root / "Two.peka", "Two", {}, media().installer);
    Computer pc(vm, 1, path);
    bool locked = false;
    try { Profile again(path); } catch (const std::runtime_error&) { locked = true; }
    expect(locked, "Two writers accepted");
    pc.boot();
    waitFor(pc, vm, "return hosts[1].pc.inputMode==11 and hosts[1].pc.width==640");
    {
        Manager manager(true);
        manager.draft = pc.profile.config;
        manager.path = path;
        for (auto page : {Page::Computers, Page::Hardware, Page::Devices, Page::Display, Page::New}) {
            manager.show(page);
            manager.render({{path, pc.profile.config, Card::Running}}, &pc);
        }
        std::cout << "Computer manager OK\n";
    }
    devices(vm, pc, root);
    {
        Computer two(vm, 2, root / "Two.peka");
        two.boot();
        network(vm, pc, two);
        install(vm, two);
    }
    if (online) {
        auto* L = vm.begin("power");
        push(L, "b9b0896e6bbd2be662e0c9c4c2fe5c6a5070194dfaae64b6969eede26ab02ed3");
        lua_setglobal(L, "expected");
        checkGuest(vm, R"(
            local n=hosts[1].pc.nic
            function get(path)
                local url="https://pekaproject.github.io/PekOS/"..path
                local fd=n.world.bridge:request(n,19,20,12000,"GET\0"..url.."\0\0")
                return n.sockets[fd]
            end
            catalog,update=get("catalog.bin"),get("pekos/index.bin")
        )");
        waitFor(pc, vm, "return not catalog.connecting and not update.connecting", 15);
        checkGuest(vm, R"(
            assert(catalog.status==200 and update.status==200)
            local _,c=catalog:read(32768)
            local _,u=update:read(32768)
            local pub=c:sub(1,32)
            assert(pub==expected:gsub("..",function(s) return string.char(tonumber(s,16)) end))
            assert(verify(pub,c:sub(97),c:sub(33,96)))
            assert(verify(pub,u:sub(65),u:sub(1,64)))
            assert(not verify(pub,u:sub(65).."x",u:sub(1,64)))
            catalog:close()
            update:close()
        )");
    }
    expect(pc.sleep(), "Sleep");
    pc.profile.pack(root / "computer.zip");
    Profile::unpack(root / "computer.zip", root / "Copy.peka");
    Profile copy(root / "Copy.peka");
    expect(copy.config.serial != pc.profile.config.serial && !fs::exists(copy.snapshot()), "Duplicate state");
    expect(readBytes(copy.disk(0, 128 * MiB), 128 * MiB) == readBytes(pc.profile.disk(0, 128 * MiB), 128 * MiB),
           "Disk transfer");
    pc.boot();
    checkGuest(vm, "assert(hosts[1].pc.inputMode>=2 and not hosts[1].pc.bus.usb[1].folder)");
    terminal(vm, pc, online);
    pc.shutdown();
}

static void run(const fs::path& root, bool online, bool bundled) {
    Runtime vm;
    checkGuest(vm, R"(
        local _,t=debug.getupvalue(power,1)
        hosts=assert(t)
    )");
    auto blank = root / "Empty.peka";
    Profile::create(blank, "Empty");
    expect(!fs::exists(blank / "disks/A.img") && !fs::file_size(blank / "disks/HD128.img"), "Expected empty drives");
    if (bundled) checkDefault(vm, root, online);
    auto image = root / "kernel.img";
    Profile::create(root / "Custom.peka", "Custom", image);
    Computer custom(vm, 3, root / "Custom.peka");
    auto settings = custom.profile.config;
    settings.network = 0;
    settings.unlimited = true;
    custom.apply(settings);
    custom.boot();
    waitFor(custom, vm, "local p=hosts[3].pc return not p.bios and p.width==320 and p.height==240 and p.inputMode==11");
    checkGuest(vm, "assert(not hosts[3].pc.nic.line)");
    std::cout << "D2B1 kernel OK\n";
}

int main(int argc, char** argv) {
    std::cout << std::unitbuf;
    int result = 1;
    try {
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
        expect(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK, "curl");
        run(resourcePath(), argc > 1 && std::string_view(argv[1]) == "--online",
            argc > 1 && std::string_view(argv[argc - 1]) == "--default");
        std::cout << "Peka Standalone OK\n";
        result = 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
    }
    curl_global_cleanup();
    SDL_Quit();
    return result;
}
