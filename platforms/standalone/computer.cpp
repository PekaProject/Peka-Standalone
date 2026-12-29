#include "computer.h"
#include <algorithm>
#include <cmath>

Computer::Computer(Runtime& runtime, int id, const fs::path& folder)
    : runtime(runtime), id(id), profile(folder) {}

Computer::~Computer() {
    try { detach(); }
    catch (const std::exception& e) { SDL_Log("M1: %s", e.what()); }
}

int Computer::frame(lua_State* L) {
    auto* screen = lua_tointeger(L, 1) == 1 ? extra.get() : main.get();
    if (screen) screen->frame(lua_tointeger(L, 2), lua_tointeger(L, 3), argument(L, 4));
    return 0;
}

int Computer::cursor(lua_State* L) {
    for (auto* screen : {main.get(), extra.get()}) {
        if (screen) screen->shape(lua_tointeger(L, 1), lua_tointeger(L, 2),
                                  lua_tointeger(L, 3), lua_tointeger(L, 4), argument(L, 5));
    }
    return 0;
}

std::string Computer::medium() const {
    if (profile.config.floppy.empty()) return "";
    auto size = fs::file_size(profile.disk(2, 0));
    if (size == 1440 * 1024) return "d2_disk";
    return size > 16 * MiB ? "d2_data32" : "d2_data";
}

void Computer::screens() {
    const auto& config = profile.config;
    if (!main) main = std::make_unique<Screen>(runtime, id, 0, config);
    else main->apply(config);
    if (!config.second || config.parts[4].empty()) extra.reset();
    else if (!extra) extra = std::make_unique<Screen>(runtime, id, 1, config);
    else extra->apply(config);
}

void Computer::boot(bool resume, std::string_view executor) {
    if (started) return;
    auto& config = profile.config;
    const bool headless = !executor.empty();
    if (!headless) screens();
    auto L = runtime.begin("boot");
    push(L, id);
    lua_newtable(L);
    method<&Computer::frame>(L, "frame", *this);
    method<&Computer::cursor>(L, "cursor", *this);
    profile.connect(L);
    if (!headless) network.connect(L);
    audio.connect(L, headless);
    lua_newtable(L);
    for (int i = 0; i < 2; ++i) {
        ports[i].connect(L);
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, "usb");
    lua_newtable(L);
    for (size_t i = 0; i < config.parts.size(); ++i) {
        if (config.parts[i].empty()) push(L, false);
        else push(L, config.parts[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    push(L, config.serial);
    push(L, config.bios);
    push(L, headless ? 0 : config.network);
    push(L, headless ? config.second : bool(extra));
    push(L, medium());
    if (resume && fs::exists(profile.snapshot())) push(L, readBytes(profile.snapshot(), 128 * MiB));
    else lua_pushnil(L);
    if (headless) push(L, executor);
    try {
        runtime.invoke(1);
        ip = argument(L, -1);
        started = true;
        for (int i = 0; i < 2; ++i) {
            if (!ports[i].path().empty()) runtime.call("plug", 0, id, i + 1, i + 1);
        }
        faulted = false;
        nextStep = 0;
        fs::remove(profile.snapshot());
    } catch (...) {
        runtime.call("stop", 0, id);
        started = false;
        profile.detach();
        throw;
    }
}

void Computer::detach() {
    if (!started) return;
    started = false;
    runtime.call("stop", 0, id);
    profile.detach();
    audio.close();
    network.close();
    ip.clear();
}

void Computer::shutdown() {
    detach();
    faulted = false;
    if (main) main->clear();
    if (extra) extra->clear();
}

void Computer::power() {
    if (!started) boot();
    else if (faulted || !lua_toboolean(runtime.call("power", 1, id), -1)) shutdown();
    nextStep = 0;
}

void Computer::paste(std::string_view input) {
    if (input.size() > 4096 || SDL_utf8strnlen(input.data(), input.size()) > 1024)
        throw std::runtime_error("Paste up to 1024 characters at once");
    runtime.call("text", 0, id, input);
    nextStep = 0;
}

void Computer::reset() {
    shutdown();
    boot(false);
}

bool Computer::sleep() {
    if (!started) return true;
    auto L = runtime.call("freeze", 1, id);
    if (!lua_isstring(L, -1)) return false;
    saveBytes(profile.snapshot(), argument(L, -1));
    shutdown();
    return true;
}

void Computer::apply(Settings settings) {
    auto previous = profile.config;
    settings.bios = previous.bios;
    settings.floppy = previous.floppy;
    settings.floppyCRC = previous.floppyCRC;
    if (settings.parts[7] != "d2_fdd" && !settings.floppy.empty())
        throw std::runtime_error("Eject the floppy first");
    if (settings.parts[4].empty()) settings.second = false;
    if (started) {
        for (size_t i = 1; i < settings.parts.size(); ++i) {
            if (previous.parts[i] == settings.parts[i]) continue;
            if (!previous.parts[i].empty()) runtime.call("replace", 0, id, int(i + 1), "");
            if (!settings.parts[i].empty()) runtime.call("replace", 0, id, int(i + 1), settings.parts[i]);
        }
        if (previous.network != settings.network) {
            runtime.call("networkMode", 0, id, settings.network);
            network.close();
        }
    }
    profile.save(settings);
    if (main) screens();
    if (started) runtime.call("display", 0, id, bool(extra));
    nextStep = 0;
}

void Computer::insert(const fs::path& image) {
    profile.insert(image);
    if (started) runtime.call("floppy", 0, id, medium());
}

void Computer::insert(std::string name, std::string_view contents) {
    profile.insert(std::move(name), contents);
    if (started) runtime.call("floppy", 0, id, medium());
}

void Computer::eject() {
    if (profile.config.floppy.empty()) return;
    if (started) runtime.call("floppy", 0, id, "");
    profile.eject();
}

void Computer::plug(int port, const fs::path& folder, bool write) {
    auto& device = ports.at(port);
    Folder next;
    if (!folder.empty()) {
        auto path = fs::canonical(folder);
        auto relative = fs::canonical(profile.path).lexically_relative(path);
        if (path == path.root_path() || (!relative.empty() && *relative.begin() != ".."))
            throw std::runtime_error("Choose a folder outside the computer package");
        for (auto p = path; p.has_relative_path(); p = p.parent_path()) {
            if (fs::exists(p / "machine.json") && fs::is_directory(p / "disks"))
                throw std::runtime_error("Cannot share a computer as a USB folder");
        }
        next.mount(path, write);
    }
    if (started && !device.path().empty()) runtime.call("plug", 0, id, port + 1, 0);
    device = std::move(next);
    if (started && !folder.empty()) runtime.call("plug", 0, id, port + 1, port + 1);
}

Screen* Computer::find(SDL_WindowID window) const {
    if (main && window == main->number()) return main.get();
    return extra && window == extra->number() ? extra.get() : nullptr;
}

void Computer::event(Screen& screen, const SDL_Event& event) {
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) audio.pauseInput();
    if (started) screen.event(event);
    else if (event.type == SDL_EVENT_WINDOW_EXPOSED) screen.refresh();
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_TEXT_INPUT ||
        event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) nextStep = 0;
}

int Computer::tick(double slice) {
    if (started && seconds() >= nextStep) {
        network.update();
        auto& config = profile.config;
        auto L = runtime.call("step", 6, id, slice, config.unlimited, config.volume / 100.0,
                              listening() && (main->focused() || (extra && extra->focused())));
        auto state = argument(L, 1);
        if (state == "off") shutdown();
        else if (state == "restart") reset();
        else {
            nextStep = seconds() + lua_tonumber(L, 2) / 1000;
            faulted = !lua_isnil(L, 5);
            if (!lua_toboolean(L, 6)) audio.pauseInput();
            int mode = lua_tointeger(L, 3);
            bool text = lua_toboolean(L, 4);
            for (auto* screen : {main.get(), extra.get()}) {
                if (screen) screen->input(mode, text);
            }
        }
    }
    if (main) main->present();
    if (extra) extra->present();
    return started ? std::max(0, int(std::ceil((nextStep - seconds()) * 1000))) : 100;
}
