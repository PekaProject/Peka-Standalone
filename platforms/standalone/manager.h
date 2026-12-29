#pragma once

#include "computer.h"
#include "menu.h"
#include <imgui.h>

enum class Page { Computers, New, Hardware, Devices, Display };

struct Card {
    fs::path path;
    Settings config;
    enum State { Off, Sleeping, Running, Fault, Missing } state = Off;
};

class Manager {
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window{nullptr, SDL_DestroyWindow};
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer{nullptr, SDL_DestroyRenderer};
    ImFont *regular = nullptr, *bold = nullptr;
    float scale = 1;
    bool ru, dark = false, focusName = false, scroll = false;
    double next = 0;
    ImU32 paper, ink, muted, line, field, selected, hover, accent, onAccent;
    ImVec2 origin;
    ImDrawList* draw = nullptr;

    const char* tr(const char* en, const char* russian) const { return ru ? russian : en; }
    ImVec2 at(float x, float y) const;
    void box(float x, float y, float w, float h, ImU32 color, float round = 0);
    void label(float x, float center, std::string text, ImU32 color, float size = 14,
               bool strong = false, float align = 0, float width = 0);
    bool hit(const char* key, float x, float y, float w, float h);
    bool button(float x, float y, float w, const char* text, bool main = false, float h = 32);
    void toggle(float x, float center, bool& value, const char* title);
    int choice(int id, float x, float y, float width, int current, const std::vector<std::string>& names);
    void theme();
    void icon(float x, float y, const Card& item);
    void board();
    void list(const std::vector<Card>& cards);
    void create();
    void hardware();
    void devices(Computer* pc);
    void display();
    void tabs();
    void contextMenu(const Card& card);

public:
    fs::path path, image;
    std::string editName;
    bool renaming = false;
    Settings draft;
    int source = 0;
    Page page = Page::Computers;
    bool visible = false;

    explicit Manager(bool russian);
    ~Manager();
    SDL_Window* handle() const { return window.get(); }
    void show(Page tab);
    void rename(const std::string& name);
    void hide();
    void event(const SDL_Event& event);
    void render(const std::vector<Card>& cards, Computer* current);
    void refresh() { next = 0; }
};
