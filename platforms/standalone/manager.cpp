#include "manager.h"
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ui = ImGui;

static constexpr ImU32 rgb(unsigned c) {
    return IM_COL32(c >> 16, (c >> 8) & 255, c & 255, 255);
}

static ImFont* font(bool bold) {
    auto& io = ui::GetIO();
#ifdef _WIN32
    auto windir = SDL_getenv("WINDIR");
    auto fonts = pathOf(windir ? windir : "C:\\Windows") / "Fonts";
    std::vector<fs::path> paths{fonts / (bold ? "seguisb.ttf" : "segoeui.ttf"),
                                fonts / (bold ? "arialbd.ttf" : "arial.ttf")};
#elif defined(__APPLE__)
    std::vector<fs::path> paths{bold ? "/System/Library/Fonts/Supplemental/Arial Bold.ttf" :
                                      "/System/Library/Fonts/Supplemental/Arial.ttf"};
#else
    std::string weight = bold ? "Bold" : "Regular";
    std::vector<fs::path> paths{"/usr/share/fonts/truetype/noto/NotoSans-" + weight + ".ttf",
        "/usr/share/fonts/noto/NotoSans-" + weight + ".ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-" + weight + ".ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans"s + (bold ? "-Bold.ttf" : ".ttf"),
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans"s + (bold ? "-Bold.ttf" : ".ttf")};
#endif
    for (auto& path : paths) {
        if (!fs::is_regular_file(path)) continue;
        auto* face = io.Fonts->AddFontFromFileTTF(utf8(path).c_str(), 16);
        if (face) return face;
    }
    return io.Fonts->AddFontDefault();
}

Manager::Manager(bool russian) : ru(russian) {
    SDL_Rect bounds{0, 0, 1280, 720};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &bounds);
#ifndef __APPLE__
    scale = std::max(1.f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
#endif
    scale = std::min({(bounds.w - 8) / 604.f, (bounds.h - 52) / 395.f, scale});
    scale = std::max(scale, 0.65f);
    window.reset(SDL_CreateWindow("Peka", int(604 * scale), int(395 * scale),
                                  SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY));
    check(handle());
    setIcon(handle());
    renderer.reset(SDL_CreateRenderer(handle(), nullptr));
    check(renderer.get());
    IMGUI_CHECKVERSION();
    ui::CreateContext();
    auto& io = ui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    regular = font(false);
    bold = font(true);
    check(ImGui_ImplSDL3_InitForSDLRenderer(handle(), renderer.get()));
    check(ImGui_ImplSDLRenderer3_Init(renderer.get()));
    theme();
}

Manager::~Manager() {
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ui::DestroyContext();
}

void Manager::theme() {
    dark = SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
    if (dark) ui::StyleColorsDark();
    else ui::StyleColorsLight();
    paper = rgb(dark ? 0x292a2d : 0xffffff);
    ink = rgb(dark ? 0xf3f4f6 : 0x22252a);
    muted = rgb(dark ? 0xb5b7bf : 0x666a73);
    line = rgb(dark ? 0x46484c : 0xe0e2e7);
    field = rgb(dark ? 0x38393d : 0xf4f4f6);
    selected = rgb(dark ? 0x484b51 : 0xeaeef4);
    hover = rgb(dark ? 0x53565b : 0xe2e6eb);
    accent = rgb(dark ? 0xf5854c : 0xce4712);
    onAccent = dark ? rgb(0x25262a) : rgb(0xffffff);
    auto& style = ui::GetStyle();
    style.FrameRounding = style.PopupRounding = 6 * scale;
    style.GrabRounding = 8 * scale;
    style.FrameBorderSize = 1;
    style.WindowBorderSize = 0;
    style.WindowPadding = {9 * scale, 7 * scale};
    style.FramePadding = {8 * scale, 5 * scale};
    style.ItemSpacing = {6 * scale, 5 * scale};
    style.ScrollbarSize = 10 * scale;
    style.WindowMinSize = {4, 4};
    auto color = [&](int id, ImU32 c) { style.Colors[id] = ui::ColorConvertU32ToFloat4(c); };
    color(ImGuiCol_WindowBg, paper);
    color(ImGuiCol_Text, ink);
    color(ImGuiCol_Border, line);
    color(ImGuiCol_PopupBg, dark ? field : paper);
    color(ImGuiCol_FrameBg, field);
    color(ImGuiCol_FrameBgHovered, hover);
    color(ImGuiCol_FrameBgActive, selected);
    color(ImGuiCol_Button, field);
    color(ImGuiCol_ButtonHovered, hover);
    color(ImGuiCol_Header, selected);
    color(ImGuiCol_HeaderHovered, hover);
    color(ImGuiCol_CheckMark, accent);
    color(ImGuiCol_SliderGrab, accent);
    color(ImGuiCol_SliderGrabActive, accent);
    color(ImGuiCol_TextSelectedBg, rgb(dark ? 0x425576 : 0xc3dcff));
    style.Colors[ImGuiCol_ScrollbarBg].w = 0;
}

void Manager::show(Page tab) {
    page = tab;
    renaming = false;
    const char* title = tab == Page::Computers ? tr("Computers", "Компьютеры") :
                        tab == Page::New ? tr("New Computer", "Новый компьютер") : draft.name.c_str();
    SDL_SetWindowTitle(handle(), title);
    focusName = tab == Page::New;
    scroll = tab == Page::Computers;
    if (!visible) SDL_ShowWindow(handle());
    SDL_RaiseWindow(handle());
    SDL_ShowCursor();
    visible = true;
    refresh();
}

void Manager::hide() {
    SDL_HideWindow(handle());
    visible = false;
}

void Manager::rename(const std::string& name) {
    editName = name;
    renaming = focusName = true;
    refresh();
}

void Manager::event(const SDL_Event& event) {
    if (event.type == SDL_EVENT_SYSTEM_THEME_CHANGED) theme();
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
        ui::GetIO().AddMousePosEvent(event.button.x, event.button.y);
    ImGui_ImplSDL3_ProcessEvent(&event);
    refresh();
}

ImVec2 Manager::at(float x, float y) const {
    return {origin.x + std::round(x * scale), origin.y + std::round(y * scale)};
}

void Manager::box(float x, float y, float w, float h, ImU32 c, float round) {
    draw->AddRectFilled(at(x, y), at(x + w, y + h), c, round * scale);
}

void Manager::label(float x, float y, std::string text, ImU32 color, float size,
                    bool strong, float align, float width) {
    auto* face = strong ? bold : regular;
    float h = std::round(size * scale * 1.12f);
    float length = face->CalcTextSizeA(h, FLT_MAX, 0, text.c_str()).x;
    if (width > 0 && length > width * scale) {
        do {
            size_t last = text.size() - 1;
            while (last && (text[last] & 0xc0) == 0x80) --last;
            text.erase(last);
            length = face->CalcTextSizeA(h, FLT_MAX, 0, (text + "…").c_str()).x;
        } while (!text.empty() && length > width * scale);
        text += "…";
    }
    auto pos = at(x - align * length / scale, y - h * 0.5f / scale);
    draw->AddText(face, h, pos, color, text.c_str());
}

bool Manager::hit(const char* key, float x, float y, float w, float h) {
    ui::SetCursorScreenPos(at(x, y));
    ui::PushID(int(x * 1000 + y));
    bool hit = ui::InvisibleButton(key, {w * scale, h * scale}, ImGuiButtonFlags_EnableNav);
    ui::PopID();
    if (ui::IsItemHovered()) ui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return hit;
}

bool Manager::button(float x, float y, float width, const char* text, bool main, float h) {
    bool pressed = hit(text, x, y, width, h);
    auto active = ui::IsItemActive(), hot = ui::IsItemHovered();
    float round = h > 28 ? 7 : 6;
    if (main) {
        auto c = hot ? rgb(dark ? 0xff9a62 : 0xba3d0c) : accent;
        box(x, y, width, h, active ? rgb(dark ? 0xdd6f39 : 0xa3330a) : c, round);
    } else {
        box(x, y, width, h, line, round);
        box(x + 1, y + 1, width - 2, h - 2, active ? selected : hot ? hover : field, round - 1);
    }
    label(x + width / 2, y + h / 2, text, main ? onAccent : ink, h > 28 ? 14 : 13, main, 0.5f);
    return pressed;
}

void Manager::toggle(float x, float center, bool& value, const char* title) {
    if (hit(title, x, center - 13, 253, 26)) value = !value;
    if (value) {
        box(x, center - 8, 16, 16, accent, 4);
        draw->AddLine(at(x + 3, center), at(x + 7, center + 4), onAccent, 2 * scale);
        draw->AddLine(at(x + 7, center + 4), at(x + 13, center - 4), onAccent, 2 * scale);
    } else {
        box(x, center - 8, 16, 16, muted, 4);
        box(x + 1, center - 7, 14, 14, paper, 3);
    }
    label(x + 27, center, title, ink);
}

int Manager::choice(int id, float x, float y, float width, int current, const std::vector<std::string>& names) {
    ui::PushID(id);
    ui::SetCursorScreenPos(at(x, y));
    ui::SetNextItemWidth(width * scale);
    ui::PushFont(regular, 15 * scale);
    if (ui::BeginCombo("##item", names.at(current).c_str(),
                       ImGuiComboFlags_HeightRegular | ImGuiComboFlags_NoArrowButton)) {
        for (size_t i = 0; i < names.size(); ++i) {
            if (ui::Selectable(names[i].c_str(), int(i) == current)) current = int(i);
            if (int(i) == current) ui::SetItemDefaultFocus();
        }
        ui::EndCombo();
    }
    float end = x + width;
    draw->AddLine(at(end - 18, y + 11), at(end - 14, y + 15), muted, 1.6f * scale);
    draw->AddLine(at(end - 14, y + 15), at(end - 10, y + 11), muted, 1.6f * scale);
    ui::PopFont();
    ui::PopID();
    return current;
}

void Manager::icon(float x, float y, const Card& item) {
    auto rect = [&](int a, int b, int w, int h, unsigned c) { box(x + a, y + b, w, h, rgb(c)); };
    bool awake = item.state == Card::Running;
    rect(2, 2, 34, 27, 0x8a8275);
    rect(2, 2, 33, 26, 0xe6dfcc);
    rect(5, 5, 27, 19, 0x53564e);
    rect(6, 6, 25, 17, awake ? 0x145055 : item.state == Card::Sleeping ? 0x31423f : 0x292e32);
    rect(10, 29, 18, 3, 0xb0aa9f);
    rect(7, 32, 24, 2, 0x8a8275);
    rect(39, 1, 13, 33, 0x8a8275);
    rect(39, 1, 12, 32, 0xe6dfcc);
    rect(41, 5, 8, 2, 0x6d675d);
    rect(41, 10, 8, 2, 0xa89d8a);
    rect(46, 27, 3, 3, awake ? 0x358e6d : 0x938e83);
    if (awake || item.state == Card::Sleeping) {
        rect(15, 9, 3, 11, 0xff894d);
        rect(17, 9, 6, 2, 0xff894d);
        rect(17, 14, 6, 2, 0xff894d);
        rect(21, 10, 3, 5, 0xff894d);
    }
}

void Manager::board() {
    auto rect = [&](int a, int b, int w, int h, unsigned c) {
        box(29 + a * 1.1f, 73 + b * 1.1f, w * 1.1f, h * 1.1f, rgb(c));
    };
    rect(9, 8, 202, 192, 0x113c35);
    rect(9, 4, 202, 192, 0x257360);
    rect(14, 9, 192, 182, 0x216251);
    for (int i = 0; i < 5; ++i) {
        rect(111 + i * 4, 24, 2, 90, 0x37856b);
        rect(50, 91 + i * 4, 69 + i * 4, 2, 0x37856b);
        rect(57, 156 + i * 6, 110, 2, 0x37856b);
        rect(2, 18 + i * 24, 21, 17, 0x8d9593);
        rect(2, 18 + i * 24, 17, 14, 0xced6cf);
    }
    rect(39, 21, 66, 66, 0xb49957);
    rect(43, 25, 58, 58, 0x222728);
    if (!draft.parts[1].empty()) {
        rect(48, 30, 48, 48, 0xbebeb6);
        rect(53, 34, 39, 39, 0xdeddd2);
        label(108, 132, "D2", rgb(0x404241), 18, true, .5);
    }
    for (int i = 0; i < 2; ++i) {
        int x = 146 + i * 26, y = 118 + i * 31;
        rect(x, 16, 15, 92, 0xe1cfa6);
        rect(x + 2, 21, 11, 82, 0x302e2e);
        if (!draft.parts[i + 2].empty()) {
            rect(x + 2, 18, 11, 87, 0x4da682);
            for (int j = 0; j < 6; ++j) rect(x + 3, 24 + j * 13, 9, 10, 0x192830);
        }
        rect(26, y, 141, 10, 0xdfd4b8);
        if (!draft.parts[4 + i].empty()) {
            rect(12, y - 4, i ? 106 : 143, 13, i ? 0x8c4c33 : 0x215874);
            rect(13, y - 6, i ? 105 : 142, 6, i ? 0xcc8056 : 0x51a1be);
            rect(29, y - 4, 38, 10, 0x202529);
            rect(9, y - 9, 6, 28, 0xc4c6bf);
        }
    }
    rect(171, 118, 26, 34, 0x282f2f);
    rect(172, 163, 25, 15, 0xc0c7c1);
    rect(131, 171, 29, 10, 0x1c3331);
    for (int i = 0; i < 4; ++i) {
        int x = i % 2 ? 200 : 15, y = i > 1 ? 185 : 9;
        rect(x, y, 6, 6, 0xd1b566);
        rect(x + 1, y + 1, 4, 4, 0x22272a);
    }
    label(150, 316, "Peka M1", muted, 13, false, .5);
}

void Manager::contextMenu(const Card& card) {
    if (!ui::BeginPopup("actions")) return;
    auto item = [](const char* title, Action action) { if (ui::MenuItem(title)) command(action); };
    if (card.state != Card::Missing) {
        item(tr("Open", "Открыть"), Action::Start);
        item(tr("Configure…", "Настроить…"), Action::Hardware);
        if (card.state == Card::Running || card.state == Card::Fault) {
            item(tr("Power", "Питание"), Action::Power);
            item(tr("Reset", "Перезапустить"), Action::Reset);
            item(tr("Suspend and Close", "Сохранить и закрыть"), Action::Sleep);
        }
        ui::Separator();
        item(tr("Rename…", "Переименовать…"), Action::Rename);
        item(tr("Duplicate", "Дублировать"), Action::Duplicate);
        item(tr("Export…", "Экспортировать…"), Action::Export);
        item(tr("Show Folder", "Открыть папку"), Action::ShowFolder);
        ui::Separator();
    }
    if (card.state != Card::Running && card.state != Card::Fault)
        item(tr("Remove from List", "Убрать из списка"), Action::Forget);
    ui::EndPopup();
}

void Manager::list(const std::vector<Card>& cards) {
    bool found = false;
    ui::SetCursorScreenPos(at(0, 10));
    ui::BeginChild("list", {604 * scale, 310 * scale}, 0, ImGuiWindowFlags_NoBackground);
    auto old = origin;
    origin = ui::GetWindowPos();
    origin.y -= ui::GetScrollY();
    draw = ui::GetWindowDrawList();
    int index = 0;
    for (auto& card : cards) {
        ui::PushID(index);
        float y = 10.f + index++ * 75;
        bool edit = renaming && path == card.path;
        bool pressed = !edit && hit("computer", 23, y, 558, 75);
        bool over = !edit && ui::IsItemHovered();
        bool right = !edit && ui::IsItemClicked(ImGuiMouseButton_Right);
        bool twice = over && ui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        if (pressed || right || twice) {
            renaming = false;
            path = card.path;
        }
        if (right) ui::OpenPopup("actions");
        if (over || path == card.path) box(23, y, 558, 75, over && path != card.path ? field : selected, 9);
        if (scroll && path == card.path) ui::SetScrollHereY(.5);
        if (path == card.path && card.state != Card::Missing) {
            found = true;
            if (twice) command(Action::Start);
        }
        icon(38, y + 20, card);
        auto& config = card.config;
        auto spec = card.state == Card::Missing ? utf8(card.path) :
            config.cpu() + "    " + std::to_string(config.ram()) + tr(" MiB", " МиБ");
        if (renaming && path == card.path) {
            ui::SetCursorScreenPos(at(101, y + 12));
            ui::SetNextItemWidth(290 * scale);
            if (focusName) ui::SetKeyboardFocusHere();
            focusName = false;
            if (ui::InputText("##rename", &editName, ImGuiInputTextFlags_EnterReturnsTrue |
                              ImGuiInputTextFlags_AutoSelectAll)) command(Action::SaveName);
        } else label(109, y + 28, config.name, ink, 16, true, 0, 318);
        label(109, y + 48, spec, muted, 13, false, 0, 318);
        const char* status[] = {tr("Off","Выключен"), tr("Sleeping","Спит"), tr("Running","Работает"),
                                tr("Halted","Остановлен"), tr("Missing","Недоступен")};
        unsigned colors[] = {0xa9aaaf, 0xdc9a2c, 0x29985e, 0xda5a36, 0xa9aaaf};
        auto desc = status[card.state];
        float w = regular->CalcTextSizeA(std::round(14.56f * scale), FLT_MAX, 0, desc).x;
        draw->AddCircleFilled(at(553 - w / scale, y + 38), 4 * scale, rgb(colors[card.state]));
        label(566, y + 38, desc, muted, 13, false, 1);
        contextMenu(card);
        ui::PopID();
    }
    if (cards.empty()) label(302, 151, tr("No computers", "Нет компьютеров"), muted, 16, false, .5);
    scroll = false;
    ui::EndChild();
    origin = old;
    draw = ui::GetWindowDrawList();
    if (button(22, 347, 93, tr("+  New", "+  Новый"))) command(Action::New);
    if (button(125, 347, 101, tr("Open…", "Открыть…"))) ui::OpenPopup("open");
    if (ui::BeginPopup("open")) {
        if (ui::MenuItem(tr("Computer Folder…", "Папка компьютера…"))) command(Action::Open);
        if (ui::MenuItem(tr("Import ZIP…", "Импорт ZIP…"))) command(Action::Import);
        ui::EndPopup();
    }
    if (found) {
        if (button(357, 347, 101, tr("Configure", "Настроить"))) command(Action::Hardware);
        auto* title = tr("Start", "Запустить");
        for (auto& card : cards) if (card.path == path) {
            if (card.state == Card::Running || card.state == Card::Fault) title = tr("Show", "Перейти");
            if (card.state == Card::Sleeping) title = tr("Resume", "Продолжить");
        }
        if (button(468, 347, 114, title, true)) command(Action::Start);
    }
}

void Manager::create() {
    label(23, 43, tr("Name", "Имя"), ink);
    ui::SetCursorScreenPos(at(181, 26));
    ui::SetNextItemWidth(400 * scale);
    ui::PushStyleVar(ImGuiStyleVar_FramePadding, {9 * scale, 8 * scale});
    ui::PushStyleColor(ImGuiCol_FrameBg, paper);
    if (focusName) ui::SetKeyboardFocusHere();
    focusName = false;
    bool enter = ui::InputText("##name", &draft.name, ImGuiInputTextFlags_AutoSelectAll |
                               ImGuiInputTextFlags_EnterReturnsTrue);
    if (ui::IsItemActive()) draw->AddRect(at(179, 24), at(583, 61), rgb(0x9bb7df), 7 * scale, 0, 1.5f * scale);
    ui::PopStyleColor();
    ui::PopStyleVar();
    label(23, 89, tr("Boot", "Загрузка"), muted, 13);
    const char* names[] = {"PekOS", tr("Empty Disk", "Чистый диск"), tr("Custom Image", "Свой образ")};
    const char* descriptions[] = {tr("Open the desktop right away", "Сразу открыть рабочий стол"),
        tr("PekOS installer in drive A", "Установочная дискета PekOS в приводе"),
        tr("Bootable D2B1 disk", "Загрузочный диск D2B1")};
    for (int i = 0; i < 3; ++i) {
        float y = 105 + i * 68;
        bool picked = hit("boot", 23, y, i == 2 ? 435 : 558, 63);
        if (picked) source = i;
        if (i == source || ui::IsItemHovered()) box(23, y, 558, 63, i == source ? selected : field, 9);
        auto p = at(44, y + 31);
        auto c = source == i ? accent : muted;
        draw->AddCircleFilled(p, 7.5f * scale, c);
        draw->AddCircleFilled(p, (i == source ? 2.5f : 6.5f) * scale, paper);
        label(64, y + 23, names[i], ink, 14, true);
        label(64, y + 42, i == 2 && !image.empty() ? utf8(image.filename()) : descriptions[i], muted, 13, false, 0, 375);
    }
    if (button(465, 257, 102, tr("Choose…", "Выбрать…"))) {
        source = 2;
        command(Action::SelectImage);
    }
    label(22, 364, tr("D2-100    16 MiB    HD128", "D2-100    16 МиБ    HD128"), muted, 13);
    if (button(400, 347, 82, tr("Cancel", "Отмена"))) command(Action::Cancel);
    if ((button(492, 347, 90, tr("Create", "Создать"), true) || enter) && !draft.name.empty())
        command(source == 2 && image.empty() ? Action::SelectImage : Action::Create);
}

void Manager::hardware() {
    board();
    std::string empty = tr("Empty", "Свободно"), unit = tr(" MiB", " МиБ");
    const char* titles[] = {tr("Processor", "Процессор"), tr("Memory A", "Память A"), tr("Memory B", "Память B"),
        tr("Video", "Видео"), tr("Sound", "Звук"), tr("Disk", "Диск"), tr("Bay", "Отсек")};
    static const std::vector<std::string> values[] = {
        {"d2_cpu50", "d2_cpu100", "d2_cpu200", ""}, {"", "d2_ram8", "d2_ram16", "d2_ram32"},
        {"", "d2_ram8", "d2_ram16", "d2_ram32"}, {"", "d2_video"}, {"", "d2_pcm", "d2_fm"},
        {"", "d2_hd32", "d2_hdd"}, {"", "d2_fdd", "d2_bay32", "d2_bay128"}
    };
    const std::vector<std::string> names[] = {
        {"D2-50", "D2-100", "D2-200", empty}, {empty, "8" + unit, "16" + unit, "32" + unit},
        {empty, "8" + unit, "16" + unit, "32" + unit}, {"M1 Video", "D2 Graphics"},
        {empty, "D2 PCM", "D2 Sound FM"}, {empty, "HD 32" + unit, "HD 128" + unit},
        {empty, "D2 FDD+", "HD 32" + unit, "HD 128" + unit}
    };
    for (int i = 0; i < 7; ++i) {
        float y = 77 + i * 34;
        label(311, y + 13, titles[i], muted);
        auto& current = draft.parts[i + 1];
        auto& ids = values[i];
        auto item = std::find(ids.begin(), ids.end(), current);
        int index = item == ids.end() ? 0 : int(item - ids.begin());
        current = ids.at(choice(i, 436, y, 145, index, names[i]));
    }
    toggle(22, 363, draft.unlimited, tr("Uncap CPU speed", "Без ограничения скорости"));
    if (button(410, 347, 82, tr("Cancel", "Отмена"))) command(Action::Cancel);
    if (button(502, 347, 80, tr("Done", "Готово"), true)) command(Action::Save);
}

void Manager::devices(Computer* pc) {
    const char* names[] = {tr("Floppy", "Дискета"), "USB 1", "USB 2", tr("Network", "Сеть"),
                           tr("Volume", "Звук"), tr("Microphone", "Микрофон")};
    for (int i = 0; i < 6; ++i) {
        label(23, 94 + i * 42, names[i], ink);
        if (i < 5) box(23, 115 + i * 42, 558, 1, line);
    }
    auto& config = pc ? pc->profile.config : draft;
    if (config.parts[7] != "d2_fdd") label(581, 94, tr("No drive", "Нет привода"), muted, 14, false, 1);
    else if (!config.floppy.empty()) {
        label(487, 94, config.floppy, muted, 14, false, 1, 295);
        if (button(505, 81, 76, tr("Eject", "Извлечь"), false, 26)) command(Action::Eject);
    } else if (button(473, 81, 108, tr("Insert…", "Вставить…"), false, 26)) ui::OpenPopup("disk");
    if (ui::BeginPopup("disk")) {
        if (ui::MenuItem(tr("PekOS Installer", "Установочная PekOS"))) command(Action::Installer);
        if (ui::MenuItem(tr("Blank Floppy", "Чистая дискета"))) command(Action::CreateFloppy);
        if (ui::MenuItem(tr("Image File…", "Файл образа…"))) command(Action::Insert);
        ui::EndPopup();
    }
    for (int i = 0; i < 2; ++i) {
        int y = 136 + i * 42;
        bool attached = pc && !pc->usb(i).path().empty();
        if (attached) {
            auto& folder = pc->usb(i);
            label(471, y, utf8(folder.path().filename()) + (folder.writable() ?
                tr(" · read/write", " · чтение и запись") : tr(" · read only", " · только чтение")), muted, 14, false, 1, 320);
        }
        auto* title = attached ? tr("Disconnect", "Отключить") : tr("Choose Folder…", "Выбрать папку…");
        float w = attached ? 93 : 129;
        if (button(581 - w, y - 13, w, title, false, 26)) command(i == 0 ? Action::Usb1 : Action::Usb2);
    }
    if (pc && pc->running() && config.network && draft.network == config.network)
        label(342, 220, pc->ip, muted, 13, false, 1);
    draft.network = choice(25, 363, 207, 218, draft.network, {tr("Disconnected", "Отключена"),
        tr("Local only", "Только локальная"), tr("Local and Internet", "Локальная и интернет")});
    bool moved = hit("volume", 362, 248, 174, 28);
    if (moved || ui::IsItemActive())
        draft.volume = std::clamp(int(100 * (ui::GetIO().MousePos.x - at(363, 0).x) / (172 * scale) + .5f), 0, 100);
    if (ui::IsItemFocused()) {
        if (ui::IsKeyPressed(ImGuiKey_LeftArrow)) draft.volume = std::max(0, draft.volume - 5);
        if (ui::IsKeyPressed(ImGuiKey_RightArrow)) draft.volume = std::min(100, draft.volume + 5);
    }
    float fill = 172 * draft.volume / 100.f;
    box(363, 260, 172, 5, line, 2);
    if (fill) box(363, 260, fill, 5, accent, 2);
    draw->AddCircleFilled(at(363 + fill, 262.5f), 8 * scale, line);
    draw->AddCircleFilled(at(363 + fill, 262.5f), 7 * scale, rgb(0xffffff));
    label(581, 262, std::to_string(draft.volume) + "%", ink, 14, false, 1);
    bool mic = pc && pc->listening();
    if (button(472, 291, 109, mic ? tr("Disconnect", "Отключить") : tr("Connect", "Подключить"), false, 26))
        command(Action::Microphone);
}

void Manager::display() {
    const char* labels[] = {tr("Scale", "Масштаб"), tr("Smoothing", "Сглаживание"), tr("Second Display", "Второй монитор")};
    for (int i = 0; i < 3; ++i) {
        label(23, 94 + i * 42, labels[i], ink);
        if (i < 2) box(23, 115 + i * 42, 558, 1, line);
    }
    draft.integer = choice(30, 363, 81, 218, draft.integer,
        {tr("Fit Window", "По размеру окна"), tr("Integer Scale", "Целочисленный")});
    std::vector<std::string> state{tr("Off", "Выключено"), tr("On", "Включено")};
    draft.smooth = choice(31, 363, 123, 218, draft.smooth, state);
    if (draft.parts[4].empty()) {
        draft.second = false;
        label(581, 178, tr("Requires D2 Graphics", "Нужна D2 Graphics"), muted, 14, false, 1);
    } else draft.second = choice(32, 363, 165, 218, draft.second, state);
}

void Manager::tabs() {
    const char* names[] = {tr("Hardware", "Оборудование"), tr("Devices", "Устройства"), tr("Display", "Экран")};
    box(147, 21, 310, 32, field, 8);
    int x = 151;
    for (int i = 0; i < 3; ++i) {
        int width = i == 0 ? 123 : i == 1 ? 103 : 68;
        auto tab = Page(int(Page::Hardware) + i);
        if (hit(names[i], x, 25, width, 24)) page = tab;
        bool on = page == tab;
        if (on || ui::IsItemHovered()) box(x, 25, width, 24, on ? (dark ? selected : paper) : hover, 5);
        label(x + width * .5f, 37, names[i], on ? ink : muted, 13, true, .5);
        x += width + 4;
    }
}

void Manager::render(const std::vector<Card>& cards, Computer* current) {
    if (!visible || seconds() < next || SDL_GetWindowFlags(handle()) & SDL_WINDOW_MINIMIZED) return;
    bool focused = SDL_GetKeyboardFocus() == handle();
    next = seconds() + (focused ? .016 : .2);
    auto& io = ui::GetIO();
    if (SDL_GetMouseFocus() == handle()) io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    else io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ui::NewFrame();
    ui::PushFont(regular, 16 * scale);
    ui::SetNextWindowPos({0, 0});
    ui::SetNextWindowSize(io.DisplaySize);
    ui::Begin("Peka", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
              ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollWithMouse);
    origin = ui::GetWindowPos();
    draw = ui::GetWindowDrawList();
    box(0, 330, 604, 1, line);
    if (page == Page::Computers) list(cards);
    else if (page == Page::New) create();
    else {
        tabs();
        if (page == Page::Hardware) hardware();
        else {
            if (page == Page::Devices) devices(current);
            if (page == Page::Display) display();
            if (button(22, 347, 72, tr("Back", "Назад"))) command(Action::Back);
            if (button(502, 347, 80, tr("Done", "Готово"), true)) command(Action::Save);
        }
    }
    if (!ui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && ui::IsKeyPressed(ImGuiKey_Escape, false))
        command(Action::Cancel);
    ui::End();
    ui::PopFont();
    ui::Render();
    SDL_SetRenderScale(renderer.get(), io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
    SDL_RenderClear(renderer.get());
    ImGui_ImplSDLRenderer3_RenderDrawData(ui::GetDrawData(), renderer.get());
    SDL_RenderPresent(renderer.get());
}
