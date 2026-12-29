#pragma once

#include "audio.h"
#include "folder.h"
#include "network.h"
#include "profile.h"
#include "screen.h"

class Computer {
    Runtime& runtime;
    int id;
    Audio audio;
    std::array<Folder, 2> ports;
    bool started = false, faulted = false;
    double nextStep = 0;
    int frame(lua_State* L);
    int cursor(lua_State* L);
    std::string medium() const;
    void detach();
    void screens();

public:
    Profile profile;
    Network network;
    std::unique_ptr<Screen> main, extra;
    std::string ip;
    Computer(Runtime& runtime, int id, const fs::path& folder);
    ~Computer();
    void boot(bool resume = true, std::string_view executor = {});
    void power();
    void paste(std::string_view input);
    void reset();
    void shutdown();
    bool sleep();
    void apply(Settings settings);
    void insert(const fs::path& image);
    void insert(std::string name, std::string_view contents);
    void eject();
    void plug(int port, const fs::path& folder = {}, bool write = false);
    const Folder& usb(int port) const { return ports.at(port); }
    void listen(bool enabled) { audio.listen(enabled); }
    bool listening() const { return audio.listening(); }
    bool running() const { return started; }
    bool stalled() const { return faulted; }
    int tick(double slice);
    void event(Screen& screen, const SDL_Event& event);
    Screen* find(SDL_WindowID window) const;
};
