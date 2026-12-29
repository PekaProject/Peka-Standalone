#include "profile.h"

#include <algorithm>
#include <limits>
#include <random>
#include <map>
#include <set>
#include <miniz.h>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

using Json = nlohmann::json;

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Settings, name, serial, parts, bios, network, unlimited,
                                  integer, smooth, second, volume, floppy, floppyCRC)

static uint32_t checksum(std::string_view data) {
    return uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(data.data()), data.size()));
}

const std::vector<std::string>& Settings::choices(size_t slot) {
    static const std::array<std::vector<std::string>, 8> ids{{
        {"d2_m1"}, {"d2_cpu50", "d2_cpu100", "d2_cpu200", ""}, {"", "d2_ram8", "d2_ram16", "d2_ram32"},
        {"", "d2_ram8", "d2_ram16", "d2_ram32"}, {"", "d2_video"}, {"", "d2_pcm", "d2_fm"},
        {"", "d2_hd32", "d2_hdd"}, {"", "d2_fdd", "d2_bay32", "d2_bay128"}
    }};
    return ids.at(slot);
}

int Settings::ram() const {
    int total = 0;
    for (int i : {2, 3}) {
        if (parts[i] == "d2_ram8") total += 8;
        if (parts[i] == "d2_ram16") total += 16;
        if (parts[i] == "d2_ram32") total += 32;
    }
    return total;
}

std::string Settings::cpu() const {
    return parts[1].starts_with("d2_cpu") ? "D2-" + parts[1].substr(6) : "-";
}

fs::path resourcePath() {
    auto* base = SDL_GetBasePath();
    check(base);
    return pathOf(base);
}

fs::path preferencePath() {
    std::unique_ptr<char, decltype(&SDL_free)> pref(SDL_GetPrefPath("PekaProject", "Peka"), SDL_free);
    check(pref.get());
    return pathOf(pref.get());
}

void setIcon(SDL_Window* window) {
#ifdef __APPLE__
    (void)window;
#else
    auto* logo = SDL_LoadPNG(utf8(resourcePath() / "Peka.png").c_str());
    if (!logo) return;
    SDL_SetWindowIcon(window, logo);
    SDL_DestroySurface(logo);
#endif
}

static void fileOnly(const fs::path& path) {
    auto status = fs::symlink_status(path);
    if (fs::exists(status) && (!fs::is_regular_file(status) || fs::hard_link_count(path) != 1))
        throw std::runtime_error("Expected a regular file: " + utf8(path));
}

std::string readBytes(const fs::path& path, size_t limit) {
    fileOnly(path);
    auto size = fs::file_size(path);
    if (size > limit) throw std::runtime_error("File too large: " + utf8(path));
    std::string data(size, '\0');
    std::ifstream input(path, std::ios::binary);
    if (!input.read(data.data(), data.size()) || input.peek() != EOF)
        throw std::runtime_error("Cannot read " + utf8(path));
    return data;
}

void saveBytes(const fs::path& path, std::string_view data) {
    fileOnly(path);
    auto temp = path;
    temp += ".tmp-" + std::to_string(SDL_GetTicksNS());
    fileOnly(temp);
    auto tmp = utf8(temp);
    if (SDL_SaveFile(tmp.c_str(), data.data(), data.size()) && SDL_RenamePath(tmp.c_str(), utf8(path).c_str()))
        return;
    std::string message = SDL_GetError();
    SDL_RemovePath(tmp.c_str());
    throw std::runtime_error("Cannot save " + utf8(path) + "\n" + message);
}

Library::Library(fs::path home) : root(std::move(home)) {
    fs::create_directories(root);
    auto index = root / "recent.json";
    if (!fs::exists(index)) return;
    auto list = Json::parse(readBytes(index, MiB), nullptr, false);
    if (list.is_array()) for (auto& item : list) {
        if (!item.is_string()) continue;
        auto p = pathOf(item.get<std::string>());
        if (p.is_absolute()) recent.push_back(p);
    }
}

static void saveList(const fs::path& root, const std::vector<fs::path>& recent) {
    auto names = Json::array();
    for (auto& p : recent) names.push_back(utf8(p));
    saveBytes(root / "recent.json", names.dump(2));
}

void Library::visit(const fs::path& path) {
    if (!recent.empty() && recent.front() == path) return;
    std::erase(recent, path);
    recent.insert(recent.begin(), path);
    if (recent.size() > 64) recent.resize(64);
    saveList(root, recent);
}

void Library::forget(const fs::path& path) {
    std::erase(recent, path);
    saveList(root, recent);
}

fs::path Library::available(std::string name) const {
    for (char& c : name) {
        if (std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos ||
            static_cast<unsigned char>(c) < 32) c = '_';
    }
    if (name.empty()) name = "Peka";
    auto folder = root / "Computers";
    fs::create_directories(folder);
    auto path = folder / pathOf(name + ".peka");
    for (int i = 2; fs::exists(path); ++i)
        path = folder / pathOf(name + " " + std::to_string(i) + ".peka");
    return path;
}

Lock::Lock(const fs::path& path) {
    fileOnly(path);
#ifdef _WIN32
    file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool acquired = file != INVALID_HANDLE_VALUE;
#else
    file = open(path.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    bool acquired = file >= 0 && flock(file, LOCK_EX | LOCK_NB) == 0;
    if (!acquired && file >= 0) close(file);
#endif
    if (!acquired) throw std::runtime_error("Cannot lock this computer. Is it already running?\n" + utf8(path.parent_path()));
}

Lock::~Lock() {
#ifdef _WIN32
    CloseHandle(file);
#else
    close(file);
#endif
}

void Drive::mount(const fs::path& path, size_t maxBytes, bool create) {
    close();
    fileOnly(path);
    if (create && !fs::exists(path)) saveBytes(path, "");
    size = fs::file_size(path);
    capacity = maxBytes;
    if (size > capacity || size % 512 != 0) throw std::runtime_error("Invalid disk size: " + utf8(path));
    stream.open(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!stream) throw std::runtime_error("Cannot mount " + utf8(path));
}

void Drive::close() {
    if (stream.is_open()) stream.close();
    stream.clear();
}

int Drive::disconnect(lua_State*) {
    close();
    return 0;
}

// Images may omit trailing zero sectors. A transfer is at most 32 sectors.
int Drive::transfer(lua_State* L) {
    auto sector = luaL_checkinteger(L, 2);
    auto count = luaL_checkinteger(L, 3);
    if (sector < 0 || count < 1 || count > 32 || size_t(sector + count) > capacity / 512)
        throw std::runtime_error("Invalid disk transfer");
    size_t offset = sector * 512, length = count * 512;
    if (lua_isnoneornil(L, 4)) {
        char data[16384]{};
        if (offset < size) {
            stream.seekg(offset);
            stream.read(data, std::min(length, size - offset));
        }
        if (stream) {
            lua_pushlstring(L, data, length);
            return 1;
        }
    } else {
        auto data = argument(L, 4);
        if (data.size() != length) throw std::runtime_error("Wrong sector count");
        stream.seekp(offset);
        stream.write(data.data(), length).flush();
        if (stream) {
            size = std::max(size, offset + length);
            push(L, true);
            return 1;
        }
    }
    lua_pushnil(L);
    push(L, -6);
    return 2;
}

int Drive::fingerprint(lua_State* L) {
    unsigned char data[65536];
    mz_ulong sum = MZ_CRC32_INIT;
    stream.seekg(0);
    for (size_t i = 0; i < size; i += sizeof data) {
        auto length = std::min(size - i, sizeof data);
        if (!stream.read(reinterpret_cast<char*>(data), length))
            throw std::runtime_error("Cannot read disk for snapshot");
        sum = mz_crc32(sum, data, length);
    }
    lua_pushnumber(L, size);
    lua_pushnumber(L, sum);
    return 2;
}

Settings Profile::inspect(const fs::path& folder) {
    auto json = Json::parse(readBytes(folder / "machine.json", 16384));
    auto data = json.get<Settings>();
    if (!json.at("parts").is_array() || json.at("parts").size() != data.parts.size())
        throw std::runtime_error("Invalid hardware list");
    for (size_t i = 0; i < data.parts.size(); ++i) {
        const auto& ids = Settings::choices(i);
        if (std::find(ids.begin(), ids.end(), data.parts[i]) == ids.end())
            throw std::runtime_error("Invalid hardware in slot " + std::to_string(i));
    }
    if (data.name.empty() || data.name.size() > 128 || data.name.find_first_of("\r\n\0", 0, 3) != std::string::npos ||
        data.floppy.size() > 255 || data.floppy.find_first_of("/\\\r\n\0", 0, 5) != std::string::npos ||
        (!data.floppy.empty() && data.parts[7] != "d2_fdd") ||
        data.serial <= 0 || data.serial > 65536 * 254 ||
        data.bios < 0 || data.bios > 3 || data.network < 0 || data.network > 2 ||
        data.volume < 0 || data.volume > 100)
        throw std::runtime_error("Invalid machine.json");
    return data;
}

static fs::path lockPath(const fs::path& folder) {
    if (!fs::is_regular_file(fs::symlink_status(folder / "machine.json")))
        throw std::runtime_error("Missing machine.json in " + utf8(folder));
    return folder / "machine.lock";
}

Profile::Profile(const fs::path& folder) :
    lock(lockPath(folder)), path(folder), config(inspect(folder)) {
    auto status = fs::symlink_status(folder / "disks");
    if (!fs::is_directory(status)) throw std::runtime_error("Missing disks directory");
}

static int serial() {
    std::random_device source;
    return std::uniform_int_distribution<int>(1, 65536 * 254)(source);
}

const Media& media() {
    static const auto bundled = [] {
        Media m;
        auto root = resourcePath() / "media";
        if (!fs::exists(root / "manifest.json")) return m;
        auto info = Json::parse(readBytes(root / "manifest.json", 65536));
        auto file = [&](const char* key) {
            auto path = pathOf(info.at(key).get<std::string>());
            if (path.empty() || path != path.filename() || path == "." || path == ".." ||
                fs::is_symlink(root / path) || !fs::is_regular_file(root / path))
                throw std::runtime_error("Invalid media file: "s + key);
            return root / path;
        };
        m.name = info.at("name");
        auto version = info.value("version", "");
        m.title = version.empty() ? m.name : m.name + " " + version;
        m.disk = file("disk");
        if (info.contains("installer")) m.installer = file("installer");
        if (info.contains("labels")) m.labels = file("labels");
        auto automation = info.value("automation", Json::object());
        m.prompt = automation.value("prompt", "");
        m.shellMask = automation.value("shellMask", 0);
        m.boot = automation.value("boot", "ready");
        return m;
    }();
    return bundled;
}

void Profile::create(const fs::path& folder, std::string name, const fs::path& image, const fs::path& floppy) {
    if (name.empty() || name.size() > 128) throw std::runtime_error("Invalid computer name");
    std::string data;
    if (!image.empty()) {
        data = readBytes(image, 128 * MiB);
        if (data.size() % 512 != 0 || !data.starts_with("D2B1"))
            throw std::runtime_error("Expected a bootable D2B1 image");
    }
    if (!fs::create_directories(folder)) throw std::runtime_error("Computer already exists: " + utf8(folder));
    try {
        fs::create_directory(folder / "disks");
        Settings settings;
        settings.name = std::move(name);
        settings.serial = serial();
        saveBytes(folder / "disks/HD128.img", data);
        if (!floppy.empty()) {
            auto contents = readBytes(floppy, 16 * MiB);
            saveBytes(folder / "disks/A.img", contents);
            settings.floppy = utf8(floppy.filename());
            settings.floppyCRC = checksum(contents);
        }
        saveBytes(folder / "machine.json", Json(settings).dump(2));
    } catch (...) {
        fs::remove_all(folder);
        throw;
    }
}

void Profile::save(const Settings& data) {
    bool changed = data.parts != config.parts || data.floppy != config.floppy;
    saveBytes(path / "machine.json", Json(data).dump(2));
    config = data;
    if (changed) fs::remove(snapshot());
}

fs::path Profile::disk(int slot, size_t capacity) const {
    if (slot == 2) return path / "disks/A.img";
    return path / "disks" / ((slot ? "Bay"s : "HD"s) + std::to_string(capacity / MiB) + ".img");
}

int Profile::device(lua_State* L) {
    int slot = luaL_checkinteger(L, 1);
    auto& drive = drives.at(slot);
    size_t capacity = luaL_checkinteger(L, 2) * 512;
    drive.mount(disk(slot, capacity), capacity, slot != 2);
    lua_newtable(L);
    method<&Drive::transfer>(L, "transfer", drive);
    method<&Drive::disconnect>(L, "close", drive);
    method<&Drive::fingerprint>(L, "fingerprint", drive);
    return 1;
}

int Profile::bios(lua_State* L) {
    auto updated = config;
    updated.bios = luaL_checkinteger(L, 1);
    save(updated);
    push(L, true);
    return 1;
}

void Profile::connect(lua_State* L) {
    method<&Profile::device>(L, "drive", *this);
    method<&Profile::bios>(L, "saveBios", *this);
}

void Profile::detach() {
    for (auto& d : drives) d.close();
}

void Profile::insert(const fs::path& image) {
    insert(utf8(image.filename()), readBytes(image, 32 * MiB));
}

void Profile::insert(std::string name, std::string_view data) {
    if (!config.floppy.empty() || config.parts[7] != "d2_fdd")
        throw std::runtime_error("No empty floppy drive");
    if (name.empty() || name.size() > 255 || name.find_first_of("/\\\r\n\0", 0, 5) != std::string::npos ||
        data.size() % 512 || data.size() > 32 * MiB)
        throw std::runtime_error("Invalid floppy image");
    saveBytes(disk(2, 0), data);
    auto next = config;
    next.floppy = std::move(name);
    next.floppyCRC = checksum(data);
    save(next);
}

bool Profile::modified() const {
    return !config.floppy.empty() && checksum(readBytes(disk(2, 0), 32 * MiB)) != config.floppyCRC;
}

void Profile::exportDisk(const fs::path& destination) const {
    if (config.floppy.empty()) throw std::runtime_error("No floppy inserted");
    saveBytes(destination, readBytes(disk(2, 0), 32 * MiB));
}

void Profile::eject() {
    auto next = config;
    next.floppy.clear();
    next.floppyCRC = 0;
    save(next);
    fs::remove(disk(2, 0));
}

namespace {
const std::map<std::string, size_t> files = {
    {"machine.json", 16384}, {"disks/HD32.img", 32 * MiB}, {"disks/HD128.img", 128 * MiB},
    {"disks/Bay32.img", 32 * MiB}, {"disks/Bay128.img", 128 * MiB}, {"disks/A.img", 32 * MiB}
};

struct Archive {
    mz_zip_archive zip{};
    ~Archive() { mz_zip_end(&zip); }
};

size_t writeChunk(void* stream, mz_uint64 pos, const void* data, size_t length) {
    auto& out = *static_cast<std::ofstream*>(stream);
    return out.seekp(pos).write(static_cast<const char*>(data), length) ? length : 0;
}

size_t readChunk(void* stream, mz_uint64 pos, void* data, size_t length) {
    auto& in = *static_cast<std::ifstream*>(stream);
    return in.seekg(pos).read(static_cast<char*>(data), length) ? length : 0;
}

template<class Copy>
void copyProfile(const fs::path& folder, Copy copy) {
    if (!fs::create_directories(folder)) throw std::runtime_error("Computer already exists");
    try {
        fs::create_directory(folder / "disks");
        copy();
        auto settings = Profile::inspect(folder);
        if (!settings.floppy.empty() && !fs::exists(folder / "disks/A.img"))
            throw std::runtime_error("Missing floppy disk");
    } catch (...) {
        fs::remove_all(folder);
        throw;
    }
}
}

void Profile::duplicate(const fs::path& folder, std::string name) const {
    auto settings = config;
    settings.serial = serial();
    settings.name = std::move(name);
    copy(folder, settings, {});
}

void Profile::checkpoint(const fs::path& folder, std::string_view state) const {
    copy(folder, config, state);
}

void Profile::copy(const fs::path& folder, const Settings& settings, std::string_view state) const {
    copyProfile(folder, [&] {
        saveBytes(folder / "machine.json", Json(settings).dump(2));
        if (!state.empty()) saveBytes(folder / "sleep.d2h", state);
        for (auto& [file, limit] : files) {
            if (file == "machine.json" || !fs::exists(path / file)) continue;
            fileOnly(path / file);
            if (fs::file_size(path / file) > limit) throw std::runtime_error("Disk too large");
            fs::copy_file(path / file, folder / file);
        }
    });
}

void Profile::pack(const fs::path& destination) const {
    fileOnly(destination);
    auto temp = destination;
    temp += ".tmp-" + std::to_string(SDL_GetTicksNS());
    fileOnly(temp);
    try {
        std::ofstream out(temp, std::ios::binary);
        Archive a;
        a.zip.m_pWrite = writeChunk;
        a.zip.m_pIO_opaque = &out;
        if (!out || !mz_zip_writer_init(&a.zip, 0)) throw std::runtime_error("Cannot create archive");
        for (auto& [file, limit] : files) {
            if (!fs::exists(path / file)) continue;
            auto data = readBytes(path / file, limit);
            if (!mz_zip_writer_add_mem(&a.zip, file.c_str(), data.data(), data.size(), MZ_BEST_SPEED))
                throw std::runtime_error("Cannot export " + file);
        }
        if (!mz_zip_writer_finalize_archive(&a.zip)) throw std::runtime_error("Cannot finish archive");
        out.close();
        if (!out) throw std::runtime_error("Cannot write archive");
        fs::rename(temp, destination);
    } catch (...) {
        fs::remove(temp);
        throw;
    }
}

// Create plain files with known names. Session state and host permissions never travel.
void Profile::unpack(const fs::path& archive, const fs::path& folder) {
    fileOnly(archive);
    std::ifstream in(archive, std::ios::binary);
    Archive a;
    a.zip.m_pRead = readChunk;
    a.zip.m_pIO_opaque = &in;
    auto size = fs::file_size(archive);
    if (!in || size > 360 * MiB || !mz_zip_reader_init(&a.zip, size, 0) ||
        mz_zip_reader_get_num_files(&a.zip) > files.size())
        throw std::runtime_error("Invalid Peka archive");
    copyProfile(folder, [&] {
        std::set<std::string> seen;
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&a.zip); ++i) {
            mz_zip_archive_file_stat info{};
            if (!mz_zip_reader_file_stat(&a.zip, i, &info)) throw std::runtime_error("Invalid archive entry");
            std::string name(info.m_filename);
            auto it = files.find(name);
            if (it == files.end() || !seen.insert(name).second || info.m_uncomp_size > it->second ||
                (name != "machine.json" && info.m_uncomp_size % 512) ||
                mz_zip_reader_get_filename(&a.zip, i, nullptr, 0) != name.size() + 1)
                throw std::runtime_error("Unexpected archive entry");
            std::string data(size_t(info.m_uncomp_size), '\0');
            if (!mz_zip_reader_extract_to_mem(&a.zip, i, data.data(), data.size(), 0))
                throw std::runtime_error("Cannot import " + name);
            saveBytes(folder / it->first, data);
        }
        auto settings = inspect(folder);
        settings.serial = serial();
        saveBytes(folder / "machine.json", Json(settings).dump(2));
    });
}
