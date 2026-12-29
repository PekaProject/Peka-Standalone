#pragma once

#include "host.h"
#include <array>

struct Settings;
int keyIndex(SDL_Scancode key);
int keyCode(SDL_Scancode key, SDL_Keymod mod);

class Screen {
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window{nullptr, SDL_DestroyWindow};
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer{nullptr, SDL_DestroyRenderer};
    Texture image{nullptr, SDL_DestroyTexture}, cursor{nullptr, SDL_DestroyTexture};
    Runtime& runtime;
    int id, output;
    std::array<int, 4> keys{};
    int mode = 0, buttons = 0, hotX = 0, hotY = 0;
    int x = 0, y = 0;
    float dx = 0, dy = 0;
    bool integer = false, smooth = false, inside = false, captured = false, escaped = false;
    bool typing = false, dirty = true;
    std::string title, status;

    void key(const SDL_KeyboardEvent& event);
    void pointer(float px, float py, float rx, float ry, int button, bool down, int wheel);
    void capture(bool enabled);
    void updateCursor();
    void upload(Texture& target, int w, int h, std::string_view data, bool blend);
    void viewport();

public:
    Screen(Runtime& runtime, int id, int output, const Settings& initial);
    SDL_Window* handle() const { return window.get(); }
    SDL_WindowID number() const { return SDL_GetWindowID(handle()); }
    bool focused() const { return SDL_GetWindowFlags(handle()) & SDL_WINDOW_INPUT_FOCUS; }
    void apply(const Settings& settings);
    void setStatus(std::string_view text);
    void frame(int w, int h, std::string_view pixels);
    void shape(int hx, int hy, int w, int h, std::string_view pixels);
    void present();
    void input(int flags, bool text);
    void event(const SDL_Event& event);
    void clear();
    void fullscreen();
    void zoom(int scale);
    void refresh() { dirty = true; }
};
