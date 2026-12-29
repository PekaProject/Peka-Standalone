#pragma once

#include "computer.h"
#include <nlohmann/json.hpp>

namespace dev {
using Json = nlohmann::json;

struct Launch {
    fs::path program, disk, profile;
    std::vector<fs::path> symbols, usb;
    std::map<int, fs::path> resources;
    Json settings = {{"cmd", "start"}, {"mode", "auto"}, {"limit", 200000000}, {"timeout", 30.0}};
    bool write = false, resume = false, install = false;
};

struct Workspace {
    fs::path path;
    ~Workspace();
    fs::path create();
};

class Session {
    Workspace scratch;
    Audio audio;
    Runtime runtime;
    std::unique_ptr<Computer> computer;
    Launch options;
    bool running = false;
    void boot(bool resume, bool shell);
    Json call(const Json& request, std::string* data = nullptr);
    Json loadSymbols(const fs::path& path, Json request);
    Json capture(const fs::path& path, Json request);

public:
    explicit Session(Launch config);
    Json request(Json message);
    Json bundle(const fs::path& path);
};

void cancel(int);
std::string encode(const Json& value, int indent = -1);
}
