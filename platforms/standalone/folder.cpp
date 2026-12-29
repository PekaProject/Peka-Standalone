#include "folder.h"
#include "profile.h"
#include <algorithm>
#include <set>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
constexpr int limit = 64 * MiB;
constexpr int count = 2048;

bool valid(const std::string& name) {
    if (name.empty() || name.size() > 47 || name.front() == '.' ||
        name.back() == '.' || name.back() == ' ') return false;
    for (unsigned char c : name) {
        if (c < 32 || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos) return false;
    }
    auto base = name.substr(0, name.find('.'));
    for (auto& c : base) c = char(SDL_toupper(static_cast<unsigned char>(c)));
    return !base.ends_with(' ') && base != "CON" && base != "PRN" && base != "AUX" && base != "NUL" &&
        !(base.size() == 4 && (base.starts_with("LPT") || base.starts_with("COM")) && SDL_isdigit(base[3]));
}

struct Folded {
    bool operator()(const std::string& a, const std::string& b) const {
        return SDL_strcasecmp(a.c_str(), b.c_str()) < 0;
    }
};

int status(lua_State* L, int code) {
    push(L, code);
    return 1;
}

bool link(const fs::path& p) {
#ifdef _WIN32
    return (GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    return fs::is_symlink(fs::symlink_status(p));
#endif
}
}

void Folder::validate(const fs::path& file) const {
    if (root.empty() || file.lexically_relative(root).empty()) throw std::runtime_error("USB disconnected");
    for (auto p = file; ; p = p.parent_path()) {
        if (p.empty() || p == p.root_path() || link(p)) throw std::runtime_error("Invalid USB path");
        if (p != file && !fs::is_directory(p)) throw std::runtime_error("USB directory changed");
        if (p == root) break;
    }
}

Folder::Stamp Folder::stamp(const fs::path& file) const {
    if (link(file)) throw std::runtime_error("USB links are not supported");
    if (fs::is_directory(file)) return {{}, -1};
    if (!fs::is_regular_file(file) || fs::hard_link_count(file) != 1 || fs::file_size(file) > limit)
        throw std::runtime_error("USB requires regular files up to 64 MiB");
    return {fs::last_write_time(file), int(fs::file_size(file))};
}

void Folder::mount(const fs::path& path, bool writable) {
    if (!fs::is_directory(path) || link(path)) throw std::runtime_error("Choose a folder for USB");
    eject();
    root = fs::canonical(path);
    write = writable;
    try { refresh(); }
    catch (...) { eject(); throw; }
}

void Folder::eject() {
    discard(nullptr);
    paths.clear();
    stamps.clear();
    entries.clear();
    revision = 0;
    write = false;
    root.clear();
}

void Folder::refresh() {
    validate(root);
    if (fs::canonical(root) != root) throw std::runtime_error("USB directory changed");
    std::map<fs::path, Stamp> next;
    std::set<std::string, Folded> names;
    int total = 0;
    for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
        auto path = it->path();
        auto name = utf8(path.filename());
        if (name.starts_with('.')) {
            it.disable_recursion_pending();
            continue;
        }
        auto relative = utf8(path.lexically_relative(root));
        if (!valid(name) || !names.insert(relative).second || relative.size() > 250 ||
            it.depth() >= 16 || next.size() >= count)
            throw std::runtime_error("Unsupported USB entry: " + relative);
        auto info = stamp(path);
        if (info.size < 0 && fs::exists(path / "machine.json") && fs::is_directory(path / "disks"))
            throw std::runtime_error("Cannot share a computer as a USB folder");
        total += std::max(0, info.size);
        if (total > limit) throw std::runtime_error("USB folder exceeds 64 MiB");
        next[path] = info;
    }
    if (revision && stamps == next) return;
    discard(nullptr);
    std::map<fs::path, int> ids{{root, 0}};
    Paths current;
    for (auto& [id, file] : paths) {
        if (!next.contains(file)) continue;
        ids[file] = id;
        current[id] = file;
    }
    int available = count;
    Rows rows;
    for (auto& [file, info] : next) {
        if (!ids.contains(file)) {
            while (current.contains(available)) --available;
            ids[file] = available;
            current[available--] = file;
        }
        int id = ids.at(file);
        int version = stamps.contains(file) && stamps.at(file) == info && entries.contains(id) ?
            entries.at(id).version : revision + 1;
        rows[id] = {ids.at(file.parent_path()), info.size < 0 ? 2 : 1, std::max(0, info.size),
                    version, utf8(file.filename())};
    }
    stamps = std::move(next);
    paths = std::move(current);
    entries = std::move(rows);
    ++revision;
}

int Folder::scan(lua_State* L) {
    refresh();
    auto previous = lua_tointeger(L, 1);
    push(L, revision);
    if (previous == revision) return 1;
    lua_newtable(L);
    for (auto& [key, e] : entries) {
        lua_newtable(L);
        push(L, e.parent); lua_setfield(L, -2, "parent");
        push(L, e.kind); lua_setfield(L, -2, "type");
        push(L, e.size); lua_setfield(L, -2, "size");
        push(L, e.version); lua_setfield(L, -2, "revision");
        push(L, e.name); lua_setfield(L, -2, "name");
        lua_rawseti(L, -2, key);
    }
    return 2;
}

int Folder::read(lua_State* L) {
    int id = lua_tointeger(L, 1), offset = lua_tointeger(L, 2), size = lua_tointeger(L, 3);
    const auto& file = paths.at(id);
    validate(file);
    auto info = stamp(file);
    if (info != stamps.at(file)) {
        lua_pushnil(L);
        push(L, -116);
        return 2;
    }
    if (info.size < 0 || offset < 0 || size < 0 || size > 65536) throw std::runtime_error("Invalid USB read");
    size = std::clamp(info.size - offset, 0, size);
    std::string data(size, '\0');
    std::ifstream input(file, std::ios::binary);
    if (!input.seekg(offset).read(data.data(), size)) throw std::runtime_error("USB read failed");
    push(L, data);
    return 1;
}

int Folder::stage(lua_State* L) {
    if (!write) return status(L, -30);
    int key = lua_tointeger(L, 1);
    size_t offset = lua_tointeger(L, 2);
    auto bytes = argument(L, 3);
    bool replace = lua_toboolean(L, 4);
    if (offset > limit - bytes.size() || staged + bytes.size() > limit) return status(L, -28);
    auto [it, fresh] = patches.try_emplace(key, Patch{offset, replace, {}});
    auto& p = it->second;
    if (!fresh && (replace || p.offset + p.data.size() != offset)) return status(L, -22);
    p.data.append(bytes);
    staged += bytes.size();
    return status(L, 0);
}

int Folder::change(lua_State* L) {
    if (!write) return status(L, -30);
    int key = lua_tointeger(L, 1), type = lua_tointeger(L, 3);
    double size = lua_tonumber(L, 4);
    if (key < 1 || key > count || type < 0 || type > 2 || size < 0 || size > limit) return status(L, -22);
    changes[key] = {int(lua_tointeger(L, 2)), type, int(size), revision + 1, std::string(argument(L, 5))};
    return status(L, 0);
}

int Folder::discard(lua_State*) {
    staged = 0;
    patches.clear();
    changes.clear();
    return 0;
}

fs::path Folder::resolve(const Rows& rows, int key, int depth) const {
    if (key == 0) return root;
    auto& e = rows.at(key);
    if (depth >= 16 || (depth && e.kind != 2) || !valid(e.name)) throw std::runtime_error("Invalid USB entry");
    return resolve(rows, e.parent, depth + 1) / pathOf(e.name);
}

int Folder::commit(lua_State* L) {
    if (!write) return status(L, -30);
    auto before = revision;
    refresh();
    if (before != revision) return status(L, -116);
    auto rows = entries;
    for (auto& [key, e] : changes) {
        if (!e.kind) {
            if (!rows.erase(key)) return status(L, -2);
        } else {
            if (rows.contains(key) && rows.at(key).kind != e.kind) return status(L, -22);
            rows[key] = e;
        }
    }
    for (auto& [key, _] : patches) if (!rows.contains(key)) return status(L, -22);
    std::set<std::string, Folded> names;
    int total = 0;
    Paths targets;
    for (auto& [key, e] : rows) {
        auto path = resolve(rows, key);
        auto name = utf8(path.lexically_relative(root));
        if (name.size() > 250 || !names.insert(name).second) return status(L, -17);
        if ((total += e.size) > limit) return status(L, -28);
        size_t size = entries.contains(key) ? entries.at(key).size : 0;
        if (patches.contains(key)) {
            auto& p = patches.at(key);
            if (e.kind != 1) return status(L, -22);
            size = std::max(p.replace ? 0 : size, p.offset + p.data.size());
        }
        if (size != size_t(e.size) || (e.kind == 2 && size)) return status(L, -22);
        targets[key] = path;
    }
    publish(rows, targets);
    paths = std::move(targets);
    entries = std::move(rows);
    discard(nullptr);
    refresh();
    return status(L, 0);
}

void Folder::publish(const Rows& rows, const Paths& targets) {
    auto work = root / (".peka-" + std::to_string(SDL_GetTicksNS()));
    if (!fs::create_directory(work)) throw std::runtime_error("Cannot stage USB files");
    std::map<fs::path, fs::path> backups, writes;
    std::set<fs::path> directories, removed;
    std::vector<fs::path> created;
    try {
        for (auto& [id, dest] : targets) {
            if (rows.at(id).kind == 2) {
                directories.insert(dest);
                continue;
            }
            if (paths.contains(id) && paths.at(id) == dest && !patches.contains(id)) continue;
            auto patch = patches.find(id);
            std::string bytes;
            if (paths.contains(id) && (patch == patches.end() || !patch->second.replace)) {
                validate(paths.at(id));
                bytes = readBytes(paths.at(id), limit);
            }
            bytes.resize(rows.at(id).size);
            if (patch != patches.end()) bytes.replace(patch->second.offset, patch->second.data.size(), patch->second.data);
            auto temp = work / ("new-" + std::to_string(id));
            saveBytes(temp, bytes);
            writes[dest] = temp;
        }
        for (auto& [id, file] : paths) {
            if (entries.at(id).kind == 2) continue;
            if (targets.contains(id) && targets.at(id) == file && !writes.contains(file)) continue;
            validate(file);
            if (stamp(file) != stamps.at(file)) throw std::runtime_error("USB file changed");
            auto backup = work / ("before-" + std::to_string(id));
            fs::rename(file, backup);
            backups[file] = backup;
        }
        // Children must leave first. Never remove hidden files or unlisted contents.
        for (auto it = stamps.rbegin(); it != stamps.rend(); ++it) {
            if (it->second.size >= 0 || directories.contains(it->first)) continue;
            validate(it->first);
            if (!fs::is_directory(it->first) || !fs::remove(it->first)) throw std::runtime_error("USB directory changed");
            removed.insert(it->first);
        }
        for (auto& dir : directories) {
            validate(dir.parent_path());
            if (!stamps.contains(dir) || stamps.at(dir).size >= 0) {
                if (!fs::create_directory(dir)) throw std::runtime_error("USB name collision");
                created.push_back(dir);
            }
        }
        for (auto& [file, temp] : writes) {
            validate(file.parent_path());
            if (fs::exists(fs::symlink_status(file))) throw std::runtime_error("USB name collision");
            fs::rename(temp, file);
            created.push_back(file);
        }
    } catch (...) {
        for (auto it = created.rbegin(); it != created.rend(); ++it) fs::remove(*it);
        for (auto& dir : removed) fs::create_directory(dir);
        for (auto& [file, backup] : backups) fs::rename(backup, file);
        fs::remove_all(work);
        throw;
    }
    fs::remove_all(work);
}

void Folder::connect(lua_State* L) {
    lua_newtable(L);
    method<&Folder::scan>(L, "scan", *this);
    method<&Folder::read>(L, "read", *this);
    method<&Folder::stage>(L, "stage", *this);
    method<&Folder::change>(L, "change", *this);
    method<&Folder::commit>(L, "commit", *this);
    method<&Folder::discard>(L, "discard", *this);
}
