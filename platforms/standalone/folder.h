#pragma once

#include "host.h"
#include <map>

class Folder {
    struct Stamp {
        fs::file_time_type time;
        int size;
        bool operator==(const Stamp&) const = default;
    };
    struct Entry {
        int parent, kind, size, version;
        std::string name;
    };
    struct Patch {
        size_t offset;
        bool replace;
        std::string data;
    };
    using Rows = std::map<int, Entry>;
    using Paths = std::map<int, fs::path>;

    fs::path root;
    bool write = false;
    int revision = 0;
    size_t staged = 0;
    Paths paths;
    Rows entries, changes;
    std::map<int, Patch> patches;
    std::map<fs::path, Stamp> stamps;

    Stamp stamp(const fs::path& file) const;
    void refresh();
    void validate(const fs::path& file) const;
    fs::path resolve(const Rows& rows, int key, int depth = 0) const;
    void publish(const Rows& rows, const Paths& targets);
    int scan(lua_State*);
    int read(lua_State*);
    int stage(lua_State*);
    int change(lua_State*);
    int discard(lua_State*);
    int commit(lua_State*);

public:
    void connect(lua_State*);
    void mount(const fs::path& path, bool writable);
    void eject();
    const fs::path& path() const { return root; }
    bool writable() const { return write; }
};
