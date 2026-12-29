#pragma once

#include "host.h"
#include <array>
#include <fstream>
#include <vector>

constexpr size_t MiB = 1024 * 1024;

std::string readBytes(const fs::path& path, size_t limit);
void saveBytes(const fs::path& path, std::string_view data);
fs::path resourcePath();
fs::path preferencePath();
void setIcon(SDL_Window* window);

struct Media {
    std::string name, title;
    fs::path disk, installer, labels;
    std::string prompt, boot = "ready";
    int shellMask = 0;
};

const Media& media();

struct Settings {
    std::string name;
    int serial = 0;
    std::array<std::string, 8> parts{
        "d2_m1", "d2_cpu100", "d2_ram16", "", "d2_video", "d2_fm", "d2_hdd", "d2_fdd"
    };
    int bios = 3;
    int network = 2;
    bool unlimited = false;
    bool integer = false;
    bool smooth = false;
    bool second = false;
    int volume = 80;
    std::string floppy;
    uint32_t floppyCRC = 0;
    static const std::vector<std::string>& choices(size_t slot);
    int ram() const;
    std::string cpu() const;
};

struct Library {
    fs::path root;
    std::vector<fs::path> recent;
    explicit Library(fs::path home);
    void visit(const fs::path& path);
    void forget(const fs::path& path);
    fs::path available(std::string name) const;
};

class Lock {
public:
    explicit Lock(const fs::path& file);
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
private:
#ifdef _WIN32
    void* file;
#else
    int file;
#endif
};

class Drive {
    std::fstream stream;
    size_t size = 0, capacity = 0;
public:
    void mount(const fs::path& path, size_t maxBytes, bool create);
    void close();
    int transfer(lua_State* L);
    int fingerprint(lua_State* L);
    int disconnect(lua_State* L);
};

class Profile {
    Lock lock;
    std::array<Drive, 3> drives;
    int device(lua_State* L);
    int bios(lua_State* L);

public:
    fs::path path;
    Settings config;
    explicit Profile(const fs::path& folder);
    static Settings inspect(const fs::path& folder);
    static void create(const fs::path& folder, std::string name, const fs::path& image = {}, const fs::path& floppy = {});
    void save(const Settings& data);
    void connect(lua_State* L);
    void detach();
    void insert(const fs::path& image);
    void insert(std::string name, std::string_view contents);
    bool modified() const;
    void exportDisk(const fs::path& destination) const;
    void eject();
    fs::path disk(int slot, size_t capacity) const;
    fs::path snapshot() const { return path / "sleep.d2h"; }
    void pack(const fs::path& destination) const;
    void duplicate(const fs::path& folder, std::string name) const;
    void checkpoint(const fs::path& folder, std::string_view state) const;
    static void unpack(const fs::path& archive, const fs::path& folder);
private:
    void copy(const fs::path& folder, const Settings& settings, std::string_view state) const;
};
