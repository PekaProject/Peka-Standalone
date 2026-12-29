#include "app.h"
#include <algorithm>
#include <cctype>
#include <iostream>

struct Picker {
    Action action;
    fs::path target, chosen;
    std::string start, message;
    SDL_DialogFileFilter filter{};
};

namespace {
struct Cancelled {};

void SDLCALL chosen(void* param, const char* const* names, int) {
    std::unique_ptr<Picker> result(static_cast<Picker*>(param));
    if (!names) result->message = SDL_GetError();
    else if (*names) result->chosen = pathOf(*names);
    SDL_Event event{};
    event.type = menuEvent + 1;
    event.user.data1 = result.release();
    if (!SDL_PushEvent(&event)) delete static_cast<Picker*>(event.user.data1);
}

std::string checkedName(std::string name) {
    auto first = name.find_first_not_of(' ');
    if (first == name.npos || name.size() > 128 || name.find_first_of("\r\n") != name.npos)
        throw std::runtime_error("Invalid computer name");
    return name.substr(first, name.find_last_not_of(' ') - first + 1);
}

std::string urlFor(const fs::path& path) {
    std::string uri = "file://";
#ifdef _WIN32
    uri += '/';
#endif
    for (unsigned char c : path.generic_u8string()) {
        if (std::isalnum(c) || std::string_view("/._-~:").find(char(c)) != std::string_view::npos)
            uri += char(c);
        else {
            const char* hex = "0123456789ABCDEF";
            uri += '%';
            uri += hex[c / 16];
            uri += hex[c % 16];
        }
    }
    return uri;
}
}

App::App(const Options& options) : ru(options.ru), library(options.home.empty() ? preferencePath() : fs::absolute(options.home)) {
    auto path = options.machine;
    if (path.empty() && !options.install && options.image.empty()) {
        for (auto& dir : library.recent) {
            std::error_code ec;
            if (fs::exists(dir / "machine.json", ec)) { path = dir; break; }
        }
        if (options.manage || (path.empty() && media().disk.empty())) {
            show(Page::Computers, path);
            return;
        }
    }
    if (path.empty()) path = library.available(tr("Home", "Домашний"));
    if (!fs::exists(path)) {
        if (options.install && media().installer.empty()) throw std::runtime_error("No bundled installer");
        if (options.install) Profile::create(path, utf8(path.stem()), {}, media().installer);
        else Profile::create(path, utf8(path.stem()), options.image.empty() ? media().disk : options.image);
    } else if (options.install || !options.image.empty()) throw std::runtime_error("Choose an unused profile for your new disk");
    try {
        start(fs::canonical(path));
        if (options.manage) show(Page::Computers, front);
    } catch (const Cancelled&) {
        show(Page::Computers, path);
    } catch (const std::exception& e) {
        error(e);
        show(Page::Computers, path);
    }
}

bool App::managing() const { return manager && manager->visible; }

fs::path App::target() const {
    return managing() && SDL_GetKeyboardFocus() == manager->handle() ? manager->path : front;
}

Computer* App::find(const fs::path& path) const {
    auto it = machines.find(path);
    return it != machines.end() ? it->second.get() : nullptr;
}

Computer& App::get(const fs::path& path) {
    if (auto* pc = find(path)) return *pc;
    auto pc = std::make_unique<Computer>(runtime, ++serial, path);
    auto& ref = *pc;
    machines.emplace(path, std::move(pc));
    return ref;
}

Screen* App::screen(Computer& pc) const {
    if (auto* display = pc.find(active)) return display;
    return pc.main.get();
}

SDL_Window* App::window() const {
    if (auto* win = SDL_GetKeyboardFocus()) return win;
    if (managing()) return manager->handle();
    if (auto* pc = find(front); pc && pc->main) return pc->main->handle();
    return nullptr;
}

void App::error(const std::exception& e) {
    std::cerr << e.what() << '\n';
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Peka", e.what(), window());
}

int App::ask(const std::string& title, const std::string& text, const char* yes, const char* no, const char* other) const {
    SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, no ? no : tr("Cancel", "Отмена")},
        {0, 1, yes}, {0, 2, other}
    };
    SDL_MessageBoxData data{SDL_MESSAGEBOX_INFORMATION, window(), title.c_str(), text.c_str(),
                            other ? 3 : 2, buttons, nullptr};
    int pressed = 0;
    SDL_ShowMessageBox(&data, &pressed);
    return std::max(0, pressed);
}

void App::start(const fs::path& path, bool remember) {
    auto& pc = get(path);
    if (!pc.running()) {
        try {
            pc.boot();
        } catch (const std::exception& e) {
            if (!fs::exists(pc.profile.snapshot())) throw;
            if (!ask(pc.profile.config.name, tr("Could not resume.\n", "Не удалось выйти из сна.\n") +
                     std::string(e.what()) + tr("\nStart from disk and discard the session?",
                     "\nЗагрузить с диска и сбросить сохранённый сеанс?"), tr("Start", "Загрузить"))) {
                pc.main.reset();
                pc.extra.reset();
                throw Cancelled{};
            }
            pc.boot(false);
        }
    }
    front = path;
    active = pc.main->number();
    if (remember) library.visit(path);
    SDL_RestoreWindow(pc.main->handle());
    SDL_RaiseWindow(pc.main->handle());
    if (managing()) hide();
}

void App::refresh() {
    cards.clear();
    for (auto& path : library.recent) {
        Card item;
        item.path = path;
        try {
            auto* pc = find(path);
            item.config = pc ? pc->profile.config : Profile::inspect(path);
            if (pc && pc->running()) item.state = pc->stalled() ? Card::Fault : Card::Running;
            else if (fs::exists(path / "sleep.d2h")) item.state = Card::Sleeping;
        } catch (const std::exception&) {
            item.config.name = utf8(path.stem());
            item.state = Card::Missing;
        }
        cards.push_back(std::move(item));
    }
    if (manager) manager->refresh();
}

void App::show(Page page, const fs::path& path) {
    if (!manager) manager = std::make_unique<Manager>(ru);
    auto& ui = *manager;
    refresh();
    ui.path = path;
    if (page == Page::Computers) {
        if (std::find(library.recent.begin(), library.recent.end(), path) == library.recent.end())
            ui.path = library.recent.empty() ? fs::path{} : library.recent.front();
    } else if (page == Page::New) {
        ui.draft = {};
        ui.draft.name = utf8(library.available(tr("Computer", "Компьютер")).stem());
        ui.source = media().disk.empty() ? 1 : 0;
        ui.image.clear();
    } else {
        if (path.empty()) { show(Page::Computers, {}); return; }
        ui.draft = get(path).profile.config;
    }
    ui.show(page);
}

void App::hide() {
    manager->hide();
    if (auto* pc = find(front); pc && pc->main) SDL_RaiseWindow(pc->main->handle());
    else if (std::none_of(machines.begin(), machines.end(), [](auto& pair) { return bool(pair.second->main); }))
        done = true;
}

bool App::close(fs::path path) {
    auto* pc = find(path);
    if (!pc) return true;
    if (pc->running()) {
        std::string reason;
        bool saved = false;
        try { saved = pc->sleep(); }
        catch (const std::exception& e) { reason = "\n"s + e.what(); }
        if (!saved && !ask(pc->profile.config.name, tr("Cannot suspend. Power off and lose unsaved work?",
            "Сон недоступен. Выключить ПК и потерять несохранённые данные?") + reason, tr("Power Off", "Выключить")))
            return false;
    }
    machines.erase(path);
    if (button.path == path) button = {};
    if (front == path) {
        front.clear();
        active = 0;
        for (auto& [dir, other] : machines) if (other->main) { front = dir; break; }
    }
    if (managing()) refresh();
    else if (front.empty()) done = true;
    return true;
}

void App::quit() {
    while (!machines.empty()) {
        auto path = machines.begin()->first;
        if (!close(path)) return;
    }
    done = true;
}

void App::choose(Action op, const fs::path& path) {
    if (picking) return;
    auto storage = std::make_unique<Picker>();
    auto* picker = storage.get();
    picker->action = op;
    picker->target = path;
    bool save = op == Action::Export || op == Action::SaveFloppy || op == Action::SaveEject;
    bool folder = op == Action::Usb1 || op == Action::Usb2 || op == Action::Open;
    if (op == Action::Export || op == Action::Import) picker->filter = {"Peka ZIP", "zip"};
    else picker->filter = {"D2 Image", "img;ima;dsk;bin"};
    if (save) {
        auto& pc = get(path);
        auto name = op == Action::Export ? utf8(path.filename()) + ".zip" : pc.profile.config.floppy;
        if (pathOf(name).extension().empty()) name += ".img";
        auto* desktop = SDL_GetUserFolder(SDL_FOLDER_DESKTOP);
        picker->start = utf8((desktop ? pathOf(desktop) : library.root) / pathOf(name).filename());
    } else if (op == Action::Open) picker->start = utf8(library.root / "Computers");
    picking = true;
    storage.release();
    if (save) {
        SDL_ShowSaveFileDialog(chosen, picker, window(), &picker->filter, 1, picker->start.c_str());
    } else if (folder) {
        SDL_ShowOpenFolderDialog(chosen, picker, window(), picker->start.empty() ? nullptr : picker->start.c_str(), false);
    } else SDL_ShowOpenFileDialog(chosen, picker, window(), &picker->filter, 1, nullptr, false);
}

void App::selected(const Picker& picker) {
    picking = false;
    if (!picker.message.empty()) throw std::runtime_error(picker.message);
    auto& chosen = picker.chosen;
    if (chosen.empty()) return;
    auto op = picker.action;
    if (op == Action::SelectImage) {
        if (managing() && manager->page == Page::New) manager->image = chosen;
        return;
    }
    if (op == Action::Open) {
        auto folder = fs::canonical(chosen);
        Profile::inspect(folder);
        start(folder);
        return;
    }
    if (op == Action::Import) {
        auto folder = library.available(utf8(chosen.stem().stem()));
        Profile::unpack(chosen, folder);
        folder = fs::canonical(folder);
        library.visit(folder);
        show(Page::Computers, folder);
        return;
    }
    auto* pc = find(picker.target);
    if (!pc) return;
    if (op == Action::Insert) {
        confirmChange(*pc);
        pc->insert(chosen);
    } else if (op == Action::Usb1 || op == Action::Usb2) {
        auto answer = ask(pc->profile.config.name, tr("Share this folder with the guest?\n",
            "Открыть доступ к папке для этого ПК?\n") + utf8(chosen),
            tr("Read Only", "Только чтение"), nullptr, tr("Read and Write", "Чтение и запись"));
        if (answer) pc->plug(op == Action::Usb2, chosen, answer == 2);
    } else {
        auto dest = chosen;
        if (dest.extension().empty()) {
            dest += op == Action::Export ? ".zip" : ".img";
            if (fs::exists(dest) && !ask(utf8(dest.filename()),
                    tr("Replace the existing file?", "Заменить существующий файл?"),
                    tr("Replace", "Заменить"))) return;
        }
        for (auto d = fs::weakly_canonical(dest.parent_path()); !d.empty() && d.has_relative_path(); d = d.parent_path())
            if (fs::exists(d / "machine.json") && fs::is_directory(d / "disks"))
                throw std::runtime_error(tr("Save outside the computer folder", "Сохраните файл вне папки компьютера"));
        if (op == Action::Export) pc->profile.pack(dest);
        else {
            pc->profile.exportDisk(dest);
            if (op == Action::SaveEject) pc->eject();
        }
    }
    if (managing()) {
        if (manager->path == pc->profile.path) manager->draft.floppy = pc->profile.config.floppy;
        refresh();
    }
}

void App::confirmChange(Computer& pc) {
    if (!fs::exists(pc.profile.snapshot())) return;
    if (!ask(pc.profile.config.name, tr("This computer is asleep. Discard its saved session to change the hardware?",
        "ПК в режиме сна. Сбросить сохранённый сеанс для смены оборудования?"), tr("Discard Session", "Сбросить")))
        throw Cancelled{};
}

void App::apply(Computer& pc) {
    auto& draft = manager->draft;
    auto& config = pc.profile.config;
    if (draft.parts[7] != "d2_fdd" && !config.floppy.empty())
        throw std::runtime_error(tr("Eject the floppy first", "Сначала извлеките дискету"));
    if (draft.parts != config.parts) {
        confirmChange(pc);
        if (pc.running() && !pc.stalled() && !ask(config.name,
            tr("Changing hardware while the computer is on can interrupt your work.",
               "При замене деталей работающий ПК может зависнуть. Несохранённые данные могут пропасть."),
            tr("Replace", "Заменить"))) throw Cancelled{};
    }
    pc.apply(draft);
}

void App::change(Computer& pc, Action op) {
    auto config = pc.profile.config;
    auto& path = pc.profile.path;
    switch (op) {
    case Action::Power:
        if (!pc.running()) start(path);
        else pc.power();
        break;
    case Action::Reset:
        if (!pc.running()) start(path);
        else pc.reset();
        break;
    case Action::Faster: config.unlimited = !config.unlimited; pc.apply(config); break;
    case Action::Second:
        if (config.parts[4].empty()) throw std::runtime_error(tr("Requires D2 Graphics", "Нужна D2 Graphics"));
        config.second = !config.second;
        pc.apply(config);
        break;
    case Action::Mute:
        config.volume = config.volume ? 0 : 80;
        pc.apply(config);
        break;
    case Action::Microphone: pc.listen(!pc.listening()); break;
    case Action::CreateFloppy:
    case Action::Installer:
    case Action::Insert:
        if (config.parts[7] != "d2_fdd") throw std::runtime_error(tr("No floppy drive", "Нет дисковода"));
        if (!config.floppy.empty()) throw std::runtime_error(tr("Eject the floppy first", "Сначала извлеките дискету"));
        if (op == Action::Insert) { choose(op, path); break; }
        confirmChange(pc);
        if (op == Action::CreateFloppy) pc.insert("Blank.img", std::string(1440 * 1024, '\0'));
        else pc.insert(utf8(media().installer.filename()), readBytes(media().installer, 16 * MiB));
        break;
    case Action::Eject:
        if (config.floppy.empty()) return;
        confirmChange(pc);
        if (pc.profile.modified()) {
            int answer = ask(config.name, tr("Save changes to the floppy before ejecting?",
                "Сохранить изменения на дискете перед извлечением?"), tr("Save As…", "Сохранить…"),
                nullptr, tr("Discard", "Не сохранять"));
            if (answer == 1) choose(Action::SaveEject, path);
            if (answer != 2) return;
        }
        pc.eject();
        break;
    case Action::Usb1:
    case Action::Usb2:
        if (!pc.usb(op == Action::Usb2).path().empty()) pc.plug(op == Action::Usb2);
        else choose(op, path);
        break;
    case Action::SaveFloppy:
        if (config.floppy.empty()) return;
        choose(op, path);
        break;
    case Action::Export: choose(op, path); break;
    case Action::Duplicate: {
        auto name = config.name + tr(" Copy", " копия");
        auto copy = library.available(name);
        pc.profile.duplicate(copy, name);
        copy = fs::canonical(copy);
        library.visit(copy);
        show(Page::Computers, copy);
        break;
    }
    case Action::ShowFolder: check(SDL_OpenURL(urlFor(path).c_str())); break;
    case Action::SaveName:
        config.name = checkedName(manager->editName);
        pc.apply(config);
        manager->renaming = false;
        break;
    case Action::Paste:
        if (pc.running()) {
            std::unique_ptr<char, decltype(&SDL_free)> text(SDL_GetClipboardText(), SDL_free);
            if (text) pc.paste(text.get());
        }
        break;
    default:
        if (auto* view = screen(pc)) {
            if (op == Action::Fullscreen) view->fullscreen();
            if (op == Action::Fit) { config.integer = false; pc.apply(config); }
            if (op >= Action::Actual && op <= Action::Triple) view->zoom(1 + int(op) - int(Action::Actual));
        }
    }
}

void App::action(Action op) {
    auto path = target();
    if (picking) return;
    switch (op) {
    case Action::Computers: show(Page::Computers, path); return;
    case Action::New: show(Page::New, path); return;
    case Action::Open:
    case Action::Import:
    case Action::SelectImage: choose(op, path); return;
    case Action::Create: {
        auto name = checkedName(manager->draft.name);
        auto folder = library.available(name);
        Profile::create(folder, name, manager->source == 0 ? media().disk :
                                      manager->source == 2 ? manager->image : fs::path{});
        folder = fs::canonical(folder);
        library.visit(folder);
        start(folder);
        return;
    }
    case Action::Start: start(manager->path); return;
    case Action::Hardware: show(Page::Hardware, path); return;
    case Action::Devices: show(Page::Devices, path); return;
    case Action::Display: show(Page::Display, path); return;
    case Action::Cancel:
        if (!managing()) return;
        if (manager->renaming) manager->renaming = false;
        else if (manager->page == Page::Computers) hide();
        else show(Page::Computers, manager->path);
        return;
    case Action::Save:
    case Action::Back:
        path = manager->path;
        apply(get(path));
        if (op == Action::Back || !find(path)->main) show(Page::Computers, path);
        else {
            front = path;
            hide();
        }
        return;
    case Action::Rename:
        manager->rename(get(manager->path).profile.config.name);
        return;
    case Action::Forget:
        if (find(path) && find(path)->main) return;
        library.forget(path);
        machines.erase(path);
        show(Page::Computers, {});
        return;
    case Action::Sleep: close(manager->path); return;
    case Action::CloseWindow:
        if (managing() && SDL_GetKeyboardFocus() == manager->handle()) hide();
        else if (auto* pc = find(path); pc && pc->extra && screen(*pc) == pc->extra.get())
            change(*pc, Action::Second);
        else close(path);
        return;
    default:
        if (path.empty()) { show(Page::Computers, {}); return; }
        change(get(path), op);
        if (managing()) refresh();
    }
}

void App::releaseButton() {
    auto held = std::move(button);
    button = {};
    auto* pc = find(held.path);
    if (!pc) return;
    if (held.code == SDL_SCANCODE_R) pc->boot(false);
    else if (held.code == SDL_SCANCODE_P) pc->power();
}

bool App::shortcut(Computer& pc, const SDL_KeyboardEvent& key) {
    if (button.code != SDL_SCANCODE_UNKNOWN && key.scancode == button.code) {
        if (!key.down) releaseButton();
        return true;
    }
    if (!key.down) return false;
    bool ctrlAlt = (key.mod & SDL_KMOD_CTRL) && (key.mod & SDL_KMOD_ALT) && !(key.mod & SDL_KMOD_MODE);
#ifdef _WIN32
    // AltGr also sets Ctrl on Windows.
    if (key.mod & SDL_KMOD_RALT) ctrlAlt = false;
#endif
    if (key.scancode == SDL_SCANCODE_RETURN && (key.mod & SDL_KMOD_ALT)) {
        if (!key.repeat) screen(pc)->fullscreen();
        return true;
    }
    if (!pc.running() && key.scancode == SDL_SCANCODE_RETURN) {
        if (!key.repeat && button.path.empty()) pc.boot();
        return true;
    }
    if (!ctrlAlt) return false;
    if (key.repeat) return true;
    switch (key.scancode) {
    case SDL_SCANCODE_M: action(Action::Computers); break;
    case SDL_SCANCODE_N: action(Action::New); break;
    case SDL_SCANCODE_O: action(Action::Open); break;
    case SDL_SCANCODE_COMMA: action(Action::Hardware); break;
    case SDL_SCANCODE_D: action(Action::Devices); break;
    case SDL_SCANCODE_F: action(Action::Fullscreen); break;
    case SDL_SCANCODE_U: action(Action::Faster); break;
    case SDL_SCANCODE_V: action(Action::Paste); break;
    case SDL_SCANCODE_E: action(Action::Eject); break;
    case SDL_SCANCODE_1: action(Action::Actual); break;
    case SDL_SCANCODE_2: action(Action::Double); break;
    case SDL_SCANCODE_3: action(Action::Triple); break;
    case SDL_SCANCODE_P:
    case SDL_SCANCODE_R:
        if (button.path.empty()) {
            button = {pc.profile.path, key.scancode, seconds()};
            if (key.scancode == SDL_SCANCODE_R) pc.shutdown();
        }
        break;
    default: return false;
    }
    return true;
}

void App::event(const SDL_Event& e) {
    if (e.type == SDL_EVENT_QUIT) { quit(); return; }
    if (e.type == menuEvent) { action(Action(e.user.code)); return; }
    if (e.type == menuEvent + 1) {
        auto picker = std::unique_ptr<Picker>(static_cast<Picker*>(e.user.data1));
        selected(*picker);
        return;
    }
    if (e.type == SDL_EVENT_SYSTEM_THEME_CHANGED && manager) manager->event(e);
    auto* win = SDL_GetWindowFromEvent(&e);
    if (!win) return;
    if (manager && win == manager->handle()) {
        if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            if (managing()) hide();
        } else manager->event(e);
        return;
    }
    auto number = SDL_GetWindowID(win);
    for (auto& [dir, ptr] : machines) {
        auto& pc = *ptr;
        auto* display = pc.find(number);
        if (!display) continue;
        if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            if (display == pc.extra.get()) change(pc, Action::Second);
            else close(dir);
            return;
        }
        if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED || e.type == SDL_EVENT_KEY_DOWN) {
            front = dir;
            active = number;
            if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) library.visit(dir);
        }
        if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST && button.path == dir) {
            if (button.code == SDL_SCANCODE_R) releaseButton();
            else button = {};
        }
        if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) {
            auto path = pathOf(e.drop.data);
            if (fs::is_directory(path)) {
                if (fs::exists(path / "machine.json")) start(fs::canonical(path));
                else if (pc.usb(0).path().empty() || pc.usb(1).path().empty())
                    selected({pc.usb(0).path().empty() ? Action::Usb1 : Action::Usb2, dir, path, {}, {}, {}});
            } else if (path.extension() == ".zip") selected({Action::Import, {}, path, {}, {}, {}});
            else pc.insert(path);
            return;
        }
        if ((e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) && shortcut(pc, e.key)) return;
        pc.event(*display, e);
        return;
    }
}

int App::tick() {
    int wait = 100;
    if (button.code == SDL_SCANCODE_P && seconds() - button.since >= 3) {
        if (auto* pc = find(button.path); pc && pc->running()) pc->shutdown();
        button = {};
    }
    auto count = std::count_if(machines.begin(), machines.end(), [](auto& pair) { return pair.second->running(); });
    double slice = .004 / std::max(1, int(count));
    for (auto& [path, pc] : machines) {
        if (!pc->main) continue;
        bool running = pc->running(), stalled = pc->stalled();
        try {
            wait = std::min(wait, pc->tick(slice));
            auto origin = pc->network.pending();
            if (!origin.empty()) {
                auto text = tr("Allow this computer to connect until it shuts down?\n",
                               "Разрешить подключение до выключения ПК?\n") + origin;
                pc->network.allow(origin, ask(pc->profile.config.name, text, tr("Allow", "Разрешить"),
                                              tr("Deny", "Запретить")) == 1);
            }
        } catch (const std::exception& e) {
            pc->shutdown();
            error(e);
        }
        const char* state = "";
        if (button.path == path && button.code == SDL_SCANCODE_R) state = tr("Reset", "Сброс");
        else if (!pc->running()) state = tr("Off · Enter to start", "Выключен · Enter для включения");
        else if (pc->stalled()) state = tr("Halted", "Остановлен");
        pc->main->setStatus(state);
        if (pc->extra) pc->extra->setStatus(state);
        if (stalled != pc->stalled() || running != pc->running()) {
            if (managing()) refresh();
        }
    }
    if (managing()) {
        manager->render(cards, find(manager->path));
        wait = std::min(wait, 16);
    }
    return wait;
}

void App::run() {
    SDL_Event e;
    while (!done) {
        int delay = tick();
        if (!SDL_WaitEventTimeout(&e, delay)) continue;
        do {
            try { event(e); }
            catch (const Cancelled&) {}
            catch (const std::exception& ex) { error(ex); }
        } while (!done && SDL_PollEvent(&e));
    }
}
