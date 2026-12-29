#include "screen.h"
#include "profile.h"
#include <algorithm>
#include <cmath>

Screen::Screen(Runtime& runtime, int id, int output, const Settings& initial)
    : runtime(runtime), id(id), output(output) {
    SDL_Rect bounds{0, 0, 1440, 900};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &bounds);
    int w = std::min({1280, int(bounds.w * 0.9), int(bounds.h * 1.36)});
    auto flags = SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
    window.reset(SDL_CreateWindow(initial.name.c_str(), w, w * 5 / 8, flags));
    check(handle());
    setIcon(handle());
    SDL_SetWindowMinimumSize(handle(), 320, 200);
    auto density = SDL_GetWindowPixelDensity(handle());
    if (density > 0) {
        int scale = int(w * density / 640);
        if (scale >= 1) SDL_SetWindowSize(handle(), int(640 * scale / density), int(400 * scale / density));
    }
    renderer.reset(SDL_CreateRenderer(handle(), nullptr));
    check(renderer.get());
    check(SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255));
    apply(initial);
    present();
    SDL_ShowWindow(handle());
}

void Screen::apply(const Settings& settings) {
    integer = settings.integer;
    smooth = settings.smooth;
    title = settings.name + (output ? " · 2" : "");
    SDL_SetWindowTitle(handle(), (title + " - Peka").c_str());
    status.clear();
    viewport();
}

void Screen::setStatus(std::string_view text) {
    if (text == status) return;
    status = text;
    SDL_SetWindowTitle(handle(), (title + (status.empty() ? "" : " · " + status) + " - Peka").c_str());
}

void Screen::viewport() {
    dirty = true;
    if (!image) return;
    int w, h;
    check(SDL_GetRenderOutputSize(renderer.get(), &w, &h));
    bool exact = integer && w >= image->w && h >= image->h;
    check(SDL_SetRenderLogicalPresentation(renderer.get(), image->w, image->h, exact ?
        SDL_LOGICAL_PRESENTATION_INTEGER_SCALE : SDL_LOGICAL_PRESENTATION_LETTERBOX));
    check(SDL_SetTextureScaleMode(image.get(), smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST));
}

void Screen::upload(Texture& target, int w, int h, std::string_view pixels, bool blend) {
    dirty = true;
    if (w == 0 || h == 0) {
        target.reset();
        return;
    }
    if (w < 0 || h < 0 || pixels.size() != size_t(w) * h * 4)
        throw std::runtime_error("Invalid D2 framebuffer");
    if (!target || target->w != w || target->h != h) {
        target.reset(SDL_CreateTexture(renderer.get(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h));
        check(target.get());
        check(SDL_SetTextureBlendMode(target.get(), blend ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE));
        check(SDL_SetTextureScaleMode(target.get(), SDL_SCALEMODE_NEAREST));
        if (!blend) viewport();
    }
    check(SDL_UpdateTexture(target.get(), nullptr, pixels.data(), w * 4));
}

void Screen::frame(int w, int h, std::string_view pixels) {
    upload(image, w, h, pixels, false);
}

void Screen::shape(int hx, int hy, int w, int h, std::string_view pixels) {
    hotX = hx;
    hotY = hy;
    upload(cursor, w, h, pixels, true);
    updateCursor();
}

void Screen::present() {
    if (!dirty || (SDL_GetWindowFlags(handle()) & SDL_WINDOW_MINIMIZED)) return;
    auto r = renderer.get();
    check(SDL_RenderClear(r));
    if (image) check(SDL_RenderTexture(r, image.get(), nullptr, nullptr));
    if (image && cursor && inside && !captured && mode >= 2 && !(mode & 4)) {
        SDL_FRect dst{float(x - hotX), float(y - hotY), float(cursor->w), float(cursor->h)};
        check(SDL_RenderTexture(r, cursor.get(), nullptr, &dst));
    }
    check(SDL_RenderPresent(r));
    dirty = false;
}

void Screen::capture(bool enabled) {
    if (enabled == captured) return;
    captured = SDL_SetWindowRelativeMouseMode(handle(), enabled) && enabled;
    dx = dy = 0;
    dirty = true;
    updateCursor();
}

void Screen::updateCursor() {
    if (SDL_GetMouseFocus() != handle()) return;
    if (captured || (cursor && image && inside && mode >= 2 && !(mode & 4))) SDL_HideCursor();
    else SDL_ShowCursor();
}

void Screen::input(int flags, bool text) {
    if (flags != mode) {
        if ((mode ^ flags) & 4) escaped = false;
        mode = flags;
        buttons = 0;
        capture((flags & 4) && focused() && !escaped);
        if (mode >= 2 && !(mode & 4) && focused() && SDL_GetMouseFocus() == handle()) {
            float px, py;
            SDL_GetMouseState(&px, &py);
            pointer(px, py, 0, 0, 0, false, 0);
        }
        updateCursor();
    }
    if (text != typing) {
        typing = text;
        if (text) SDL_StartTextInput(handle());
        else SDL_StopTextInput(handle());
    }
}

void Screen::clear() {
    input(0, false);
    keys.fill(0);
    buttons = 0;
    image.reset();
    cursor.reset();
    escaped = false;
    dirty = true;
    updateCursor();
}

void Screen::fullscreen() {
    check(SDL_SetWindowFullscreen(handle(), !(SDL_GetWindowFlags(handle()) & SDL_WINDOW_FULLSCREEN)));
}

void Screen::zoom(int scale) {
    if (!image) return;
    if (SDL_GetWindowFlags(handle()) & SDL_WINDOW_FULLSCREEN) fullscreen();
    float factor = scale / SDL_GetWindowPixelDensity(handle());
    SDL_SetWindowSize(handle(), std::max(320, int(image->w * factor)), std::max(200, int(image->h * factor)));
}

// Keep the physical matrix independent of the current text layout.
#define KEY(k) SDL_SCANCODE_##k
static constexpr SDL_Scancode keysByBank[][31] = {
    {KEY(UP), KEY(DOWN), KEY(LEFT), KEY(RIGHT), KEY(A), KEY(D), KEY(LCTRL), KEY(SPACE),
     KEY(LSHIFT), KEY(RETURN), KEY(ESCAPE), KEY(TAB), KEY(1), KEY(2), KEY(3), KEY(4),
     KEY(5), KEY(6), KEY(7), KEY(Y), KEY(N), KEY(MINUS), KEY(EQUALS), KEY(PAUSE), KEY(LALT),
     KEY(BACKSPACE), KEY(F2), KEY(F3), KEY(F6), KEY(F9), KEY(F10)},
    {KEY(W), KEY(S), KEY(F), KEY(M), KEY(Z), KEY(X), KEY(P), KEY(RCTRL), KEY(RSHIFT), KEY(RALT),
     KEY(KP_ENTER), KEY(KP_MINUS), KEY(KP_PLUS), KEY(B), KEY(C), KEY(E), KEY(G), KEY(H), KEY(I),
     KEY(J), KEY(K), KEY(L), KEY(O), KEY(Q), KEY(R), KEY(T), KEY(U), KEY(V), KEY(8), KEY(9), KEY(0)},
    {KEY(F1), KEY(F4), KEY(F5), KEY(F7), KEY(F8), KEY(F11), KEY(F12), KEY(INSERT), KEY(HOME),
     KEY(END), KEY(DELETE), KEY(PAGEUP), KEY(PAGEDOWN), KEY(CAPSLOCK), KEY(GRAVE), KEY(LEFTBRACKET),
     KEY(RIGHTBRACKET), KEY(BACKSLASH), KEY(SEMICOLON), KEY(APOSTROPHE), KEY(COMMA), KEY(PERIOD),
     KEY(SLASH), KEY(KP_0), KEY(KP_1), KEY(KP_2), KEY(KP_3), KEY(KP_4), KEY(KP_5), KEY(KP_6), KEY(KP_7)},
    {KEY(KP_8), KEY(KP_9), KEY(NUMLOCKCLEAR), KEY(KP_MULTIPLY), KEY(KP_DIVIDE), KEY(KP_EQUALS),
     KEY(KP_PERIOD), KEY(PRINTSCREEN), KEY(F13), KEY(F14), KEY(F15), KEY(F16), KEY(F17), KEY(F18),
     KEY(F19), KEY(F20), KEY(F21), KEY(F22), KEY(F23), KEY(F24)}
};

int keyIndex(SDL_Scancode key) {
    if (key == KEY(UNKNOWN)) return -1;
    for (int i = 0; i < 4; ++i)
        for (int bit = 0; bit < 31; ++bit)
            if (keysByBank[i][bit] == key) return i * 31 + bit;
    return -1;
}

int keyCode(SDL_Scancode key, SDL_Keymod mod) {
    if ((mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) && key >= KEY(A) && key <= KEY(Z))
        return 1 + key - KEY(A);
    if (key == KEY(RETURN) || key == KEY(KP_ENTER)) return 13;
    if (key == KEY(BACKSPACE)) return 8;
    if (key == KEY(TAB)) return 9;
    if (key == KEY(ESCAPE)) return 27;
    static constexpr SDL_Scancode codes[] = {KEY(LEFT), KEY(RIGHT), KEY(UP), KEY(DOWN),
        KEY(HOME), KEY(END), KEY(DELETE), KEY(PAGEUP), KEY(PAGEDOWN), KEY(F1), KEY(F2), KEY(F3),
        KEY(F4), KEY(F5), KEY(F6), KEY(F7), KEY(F8), KEY(F9), KEY(F10)};
    for (unsigned i = 0; i < std::size(codes); ++i) if (codes[i] == key) return 0x110000 + i;
    return 0;
}

void Screen::key(const SDL_KeyboardEvent& e) {
    if (e.scancode == KEY(UNKNOWN)) return;
    if (e.down && !e.repeat && captured && (e.scancode == KEY(RCTRL) || e.scancode == KEY(RGUI))) {
        escaped = true;
        capture(false);
        keys.fill(0);
        buttons = 0;
        runtime.call("release", 0, id);
        return;
    }
    int bank = -1, mask = 0;
    int index = e.repeat ? -1 : keyIndex(e.scancode);
    if (index >= 0) {
        bank = index / 31;
        int bit = 1 << (index % 31);
        if (e.down) keys[bank] |= bit;
        else keys[bank] &= ~bit;
        mask = keys[bank];
    }
    auto code = e.down ? keyCode(e.scancode, e.mod) : 0;
    if (bank >= 0 || code) runtime.call("keyboard", 0, id, bank, mask, code);
}
#undef KEY

void Screen::pointer(float px, float py, float rx, float ry, int button, bool down, int wheel) {
    if (!image || mode < 2) return;
    int mx = 0, my = 0;
    if (mode & 4) {
        if (!captured) {
            if (down && button) {
                escaped = false;
                capture(true);
            }
            return;
        }
        dx += rx;
        dy += ry;
        mx = int(dx);
        my = int(dy);
        dx -= mx;
        dy -= my;
    } else {
        float fx, fy;
        if (!SDL_RenderCoordinatesFromWindow(renderer.get(), px, py, &fx, &fy)) return;
        inside = fx >= 0 && fy >= 0 && fx < image->w && fy < image->h;
        dirty = true;
        updateCursor();
        if (!inside && !buttons) return;
        x = mx = std::clamp(int(fx), 0, int(image->w) - 1);
        y = my = std::clamp(int(fy), 0, int(image->h) - 1);
    }
    if (down) buttons |= button;
    else buttons &= ~button;
    int mask = buttons;
    if (mode >= 8) {
        auto mods = SDL_GetModState();
        if (mods & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) mask |= 65536;
        if (mods & SDL_KMOD_SHIFT) mask |= 131072;
    }
    runtime.call("mouse", 0, id, mx, my, mask, wheel);
}

void Screen::event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_EXPOSED:
        viewport();
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        runtime.call("focus", 0, id, output);
        if ((mode & 4) && !escaped) capture(true);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        capture(false);
        keys.fill(0);
        buttons = 0;
        runtime.call("release", 0, id);
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        inside = false;
        dirty = true;
        if (!SDL_GetMouseFocus()) SDL_ShowCursor();
        break;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
        updateCursor();
        break;
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_KEY_DOWN:
        key(e.key);
        break;
    case SDL_EVENT_TEXT_INPUT:
        runtime.call("text", 0, id, e.text.text);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        pointer(e.motion.x, e.motion.y, e.motion.xrel, e.motion.yrel, 0, false, 0);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        int bit = e.button.button == SDL_BUTTON_LEFT ? 1 : e.button.button == SDL_BUTTON_RIGHT ? 2 :
                  e.button.button == SDL_BUTTON_MIDDLE ? 4 : 0;
        if (bit) pointer(e.button.x, e.button.y, 0, 0, bit, e.button.down, 0);
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (e.wheel.integer_y) pointer(e.wheel.mouse_x, e.wheel.mouse_y, 0, 0, 0, false, e.wheel.integer_y);
        break;
    }
}
