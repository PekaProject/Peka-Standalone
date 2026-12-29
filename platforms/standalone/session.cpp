#include "session.h"
#include <cmath>
#include <csignal>
#include <random>

namespace dev {
static volatile std::sig_atomic_t cancelled = 0;

void cancel(int) {
    cancelled = 1;
}

std::string encode(const Json& value, int indent) {
    return value.dump(indent, ' ', false, Json::error_handler_t::replace);
}

static void pushData(lua_State* L, const Json& value, int depth = 0) {
    if (value.is_string())
        push(L, value.get_ref<const std::string&>());
    else if (value.is_boolean())
        push(L, value.get<bool>());
    else if (value.is_number())
        push(L, value.get<double>());
    else if (value.is_null())
        lua_pushnil(L);
    else if (value.is_object() && depth < 2) {
        lua_createtable(L, 0, int(value.size()));
        for (auto& [k, field] : value.items()) {
            if (k.find('\0') != std::string::npos) throw std::runtime_error("Invalid field name");
            pushData(L, field, depth + 1);
            lua_setfield(L, -2, k.c_str());
        }
    } else
        throw std::runtime_error("Expected a flat command object");
}

static Json readData(lua_State* L, int index, int depth = 0) {
    switch (lua_type(L, index)) {
    case LUA_TNIL:
        return nullptr;
    case LUA_TBOOLEAN:
        return bool(lua_toboolean(L, index));
    case LUA_TSTRING:
        return std::string(argument(L, index));
    case LUA_TNUMBER: {
        double n = lua_tonumber(L, index);
        if (std::abs(n) < 9007199254740992.0 && std::trunc(n) == n) return int64_t(n);
        return n;
    }
    case LUA_TTABLE: {
        if (depth >= 12 || !lua_checkstack(L, 3)) throw std::runtime_error("Nested response too deep");
        auto count = lua_objlen(L, index);
        if (count) {
            Json rows = Json::array();
            for (size_t i = 1; i <= count; ++i) {
                lua_rawgeti(L, index, int(i));
                rows.push_back(readData(L, lua_gettop(L), depth + 1));
                lua_pop(L, 1);
            }
            return rows;
        }
        Json result = Json::object();
        lua_pushnil(L);
        while (lua_next(L, index)) {
            if (lua_type(L, -2) != LUA_TSTRING) throw std::runtime_error("Invalid response key");
            result[std::string(argument(L, -2))] = readData(L, lua_gettop(L), depth + 1);
            lua_pop(L, 1);
        }
        return result.empty() ? Json::array() : result;
    }
    default:
        throw std::runtime_error("Invalid response value");
    }
}

fs::path Workspace::create() {
    std::random_device random;
    auto folder =
        fs::temp_directory_path() / ("peka-" + std::to_string(random()) + "-" + std::to_string(random()));
    if (!fs::create_directory(folder)) throw std::runtime_error("Temporary folder in use");
    path = folder;
#ifndef _WIN32
    fs::permissions(path, fs::perms::owner_all);
#endif
    return path / "Test.peka";
}

Workspace::~Workspace() {
    if (!path.empty()) {
        std::error_code ec;
        fs::remove_all(path, ec);
        if (ec) SDL_Log("Cannot remove %s: %s", utf8(path).c_str(), ec.message().c_str());
    }
}

Session::Session(Launch config) : options(std::move(config)) {
    if (options.program.empty()) {
        auto folder = options.write ? options.profile : scratch.create();
        if (options.profile.empty()) {
            if (options.install) {
                if (media().installer.empty()) throw std::runtime_error("No bundled installer");
                Profile::create(folder, "Test", {}, media().installer);
            } else {
                auto image = options.disk.empty() ? media().disk : options.disk;
                if (image.empty()) throw std::runtime_error("No bundled disk. Use --disk or --profile");
                Profile::create(folder, "Test", image);
            }
        } else if (!options.write) {
            Profile original(options.profile);
            original.checkpoint(folder, options.resume ? readBytes(original.snapshot(), 128 * MiB) : "");
        }
        computer = std::make_unique<Computer>(runtime, 1, folder);
        if (options.profile.empty()) computer->profile.config.serial = 1;
        if (options.resume && !fs::exists(computer->profile.snapshot()))
            throw std::runtime_error("No suspended session in this profile");
        if (options.write && fs::exists(computer->profile.snapshot()) && !options.resume)
            throw std::runtime_error("Suspended machine: use --resume with --write or use a disposable copy");
        for (size_t i = 0; i < options.usb.size(); ++i) computer->plug(int(i), options.usb[i]);
    }
    const bool bundled = computer && options.disk.empty();
    options.settings["labels"] = Json::object();
    if (bundled) {
        if (!media().labels.empty()) options.settings["labels"] = Json::parse(readBytes(media().labels, MiB));
        options.settings["prompt"] = media().prompt;
        if (!options.settings.contains("shellMask")) options.settings["shellMask"] = media().shellMask;
    }
    boot(options.resume, options.settings.value("shift", false));
}

void Session::boot(bool resume, bool shell) {
    if (running) {
        if (computer)
            computer->shutdown();
        else
            runtime.call("stop", 0, 1);
        running = false;
    }
    if (computer) computer->boot(resume, options.settings.at("mode").get<std::string>());
    auto L = runtime.begin("developer");
    lua_register(L, "interrupted", [](lua_State* state) {
        lua_pushboolean(state, cancelled != 0);
        return 1;
    });
    options.settings["resume"] = resume;
    options.settings["shift"] = shell;
    options.settings["name"] = utf8(options.program.stem());
    push(L, 1);
    pushData(L, options.settings);
    if (!computer) {
        push(L, readBytes(options.program, 4 * MiB));
        lua_newtable(L);
        size_t left = 64 * MiB;
        for (const auto& [id, file] : options.resources) {
            auto data = readBytes(file, left);
            left -= data.size();
            push(L, data);
            lua_rawseti(L, -2, id);
        }
        audio.close();
        lua_newtable(L);
        audio.connect(L, true);
    }
    runtime.invoke(0);
    running = true;
    for (auto& file : options.symbols) {
        Json req = Json::object();
        if (!computer) req["pid"] = 0;
        loadSymbols(file, req);
    }
}

Json Session::call(const Json& request, std::string* data) {
    auto L = runtime.begin("developer");
    push(L, 1);
    pushData(L, request);
    runtime.invoke(data ? 2 : 1);
    if (data) {
        if (lua_type(L, 2) != LUA_TSTRING) throw std::runtime_error("Missing binary response");
        data->assign(argument(L, 2));
    }
    return readData(L, 1);
}

Json Session::loadSymbols(const fs::path& path, Json request) {
    request["cmd"] = "symbols";
    request["name"] = utf8(path.stem());
    auto L = runtime.begin("developer");
    push(L, 1);
    pushData(L, request);
    push(L, readBytes(path, 64 * MiB));
    runtime.invoke(1);
    return readData(L, 1);
}

static std::string png(int width, int height, std::string& data) {
    if (width <= 0 || height <= 0 || size_t(width) * height * 4 != data.size())
        throw std::runtime_error("Invalid screen dimensions");
    for (size_t i = 3; i < data.size(); i += 4) data[i] = char(255);
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, data.data(), width * 4),
        SDL_DestroySurface);
    check(surface != nullptr);
    std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> file(SDL_IOFromDynamicMem(), SDL_CloseIO);
    check(file && SDL_SavePNG_IO(surface.get(), file.get(), false));
    auto length = SDL_GetIOSize(file.get());
    check(length > 0 && SDL_SeekIO(file.get(), 0, SDL_IO_SEEK_SET) == 0);
    std::string bytes(size_t(length), '\0');
    check(SDL_ReadIO(file.get(), bytes.data(), bytes.size()) == bytes.size());
    return bytes;
}

Json Session::capture(const fs::path& path, Json request) {
    if (path.empty()) throw std::runtime_error("Expected a file path");
    if (fs::exists(path)) throw std::runtime_error("File already exists: " + utf8(path));
    std::string bytes;
    auto info = call(request, &bytes);
    if (request.at("cmd") == "screenshot")
        bytes = png(info.at("width").get<int>(), info.at("height").get<int>(), bytes);
    saveBytes(path, bytes);
    info["path"] = utf8(path);
    return info;
}

Json Session::bundle(const fs::path& path) {
    if (!fs::create_directory(path)) throw std::runtime_error("Report folder already exists: " + utf8(path));
    try {
#ifndef _WIN32
        fs::permissions(path, fs::perms::owner_all);
#endif
        Json report = {{"format", 1}, {"version", PEKA_VERSION}, {"screens", Json::array()}};
        for (auto cmd : {"status", "inspect", "ps", "devices", "console"}) report[cmd] = call({{"cmd", cmd}});
        report["ram"] = capture(path / "ram.bin", {{"cmd", "dump"}});
        report["ram"]["path"] = "ram.bin";
        for (auto& video : report["devices"].at("video")) {
            int index = video.at("index");
            std::string name = index ? "screen-2.png" : "screen.png";
            auto info = capture(path / name, {{"cmd", "screenshot"}, {"screen", index}});
            info["path"] = name;
            report["screens"].push_back(info);
        }
        saveBytes(path / "report.json", encode(report, 2) + "\n");
        return {{"path", utf8(path)}, {"pid", report["inspect"]["pid"]}};
    } catch (...) {
        std::error_code ec;
        fs::remove_all(path, ec);
        throw;
    }
}

static fs::path fileName(const Json& request) {
    auto name = request.value("path", "");
    if (name.empty() || name.find('\0') != std::string::npos)
        throw std::runtime_error("Expected a file path");
    return pathOf(name);
}

static void translateKey(Json& request) {
    auto name = request.at("name").get<std::string>();
    if (name == "Enter") name = "Return";
    if (name == "Shift" || name == "Alt" || name == "Ctrl") name = "Left " + name;
    if (name == "Esc") name = "Escape";
    auto key = SDL_GetScancodeFromName(name.c_str());
    int index = keyIndex(key);
    if (index < 0) throw std::runtime_error("Unknown M1 key " + name);
    request["bank"] = index / 31;
    request["bit"] = index % 31;
    int code = keyCode(key, request.value("ctrl", false) ? SDL_KMOD_CTRL : SDL_KMOD_NONE);
    if (!code && name.size() == 1) code = name[0];
    if (key == SDL_SCANCODE_SPACE) code = ' ';
    request["code"] = code;
}

Json Session::request(Json message) {
    cancelled = 0;
    auto cmd = message.at("cmd").get<std::string>();
    if (cmd.empty() || cmd == "start") throw std::runtime_error("Unknown command");
    for (auto& [k, v] : message.items()) {
        if (!v.is_primitive() || v.is_null()) throw std::runtime_error("Invalid field: " + k);
    }
    if (cmd == "info") {
        return {{"protocol", 1},
                {"version", PEKA_VERSION},
                {"mode", options.settings.at("mode")},
                {"direct", !computer},
                {"write", options.write}};
    }
    if (cmd == "reset") {
        boot(false, message.value("shell", false));
        return call({{"cmd", "status"}});
    }
    if (cmd == "symbols") return loadSymbols(fileName(message), message);
    if (cmd == "dump" || cmd == "screenshot") return capture(fileName(message), message);
    if (cmd == "bundle") return bundle(fileName(message));
    if (cmd == "save") {
        if (!computer) throw std::runtime_error("Use bundle for a direct D2 program");
        auto folder = fileName(message);
        if (folder.extension() != ".peka" || fs::exists(folder))
            throw std::runtime_error("Choose a new .peka folder");
        auto L = runtime.call("freeze", 1, 1);
        if (lua_type(L, 1) != LUA_TSTRING) throw std::runtime_error("Cannot save this machine");
        computer->profile.checkpoint(folder, argument(L, 1));
        return {{"path", utf8(folder)}};
    }
    if (cmd == "key" && message.contains("name")) translateKey(message);
    if (cmd == "insert" || cmd == "eject") {
        if (!computer) throw std::runtime_error("No floppy drive in direct mode");
        if (cmd == "insert")
            computer->insert(fileName(message));
        else {
            if (options.write && computer->profile.modified() && !message.value("discard", false))
                throw std::runtime_error("Floppy changed. Save a copy or eject with discard set to true");
            computer->eject();
        }
        return {{"floppy", computer->profile.config.floppy}};
    }
    return call(message);
}

} // namespace dev
