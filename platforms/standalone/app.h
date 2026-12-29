#pragma once

#include "manager.h"
#include <map>

struct Options {
    fs::path home, machine, image;
    bool install = false, manage = false, ru = false;
};

struct Picker;

class App {
    bool ru;
    Library library;
    Runtime runtime;
    std::map<fs::path, std::unique_ptr<Computer>> machines;
    std::unique_ptr<Manager> manager;
    std::vector<Card> cards;
    fs::path front;
    SDL_WindowID active = 0;
    int serial = 0;
    bool done = false, picking = false;
    struct {
        fs::path path;
        SDL_Scancode code = SDL_SCANCODE_UNKNOWN;
        double since = 0;
    } button;

    const char* tr(const char* en, const char* russian) const { return ru ? russian : en; }
    SDL_Window* window() const;
    bool managing() const;
    fs::path target() const;
    Computer* find(const fs::path& path) const;
    Computer& get(const fs::path& path);
    Screen* screen(Computer& pc) const;
    void start(const fs::path& path, bool remember = true);
    bool close(fs::path path);
    void quit();
    void show(Page page, const fs::path& path);
    void hide();
    void refresh();
    void confirmChange(Computer& pc);
    void apply(Computer& pc);
    void change(Computer& pc, Action action);
    void action(Action action);
    void event(const SDL_Event& event);
    bool shortcut(Computer& pc, const SDL_KeyboardEvent& key);
    void releaseButton();
    int tick();
    void choose(Action action, const fs::path& path);
    void selected(const Picker& picker);
    void error(const std::exception& e);
    int ask(const std::string& title, const std::string& text, const char* yes, const char* no = nullptr,
            const char* other = nullptr) const;

public:
    explicit App(const Options& options);
    void run();
};
