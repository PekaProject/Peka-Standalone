#include "network.h"
#include "profile.h"
#include <nlohmann/json.hpp>

struct Network::Request {
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle{curl_easy_init(), curl_easy_cleanup};
    curl_slist* fields = nullptr;
    Network& owner;
    size_t cursor = 0;
    std::string origin, method, url, data, body, headers;
    bool started = false;
    int status = 0;

    explicit Request(Network& owner) : owner(owner) {
        if (!handle) throw std::runtime_error("Cannot initialize HTTP");
    }
    ~Request() {
        if (started) curl_multi_remove_handle(owner.multi.get(), handle.get());
        curl_slist_free_all(fields);
        owner.buffered -= body.size();
    }

    static size_t receive(char* bytes, size_t width, size_t count, void* context) {
        auto& r = *static_cast<Request*>(context);
        size_t length = width * count;
        if (length > 144 * MiB - r.owner.buffered) return 0;
        try { r.body.append(bytes, length); }
        catch (...) { return 0; }
        r.owner.buffered += length;
        return length;
    }
    static size_t header(char* bytes, size_t width, size_t count, void* context) {
        auto& headers = static_cast<Request*>(context)->headers;
        size_t length = width * count;
        std::string_view line(bytes, length);
        if (line.starts_with("HTTP/")) headers.clear();
        else if (line.find(':') != line.npos) {
            if (headers.size() + length > 32768) return 0;
            try { headers.append(line); }
            catch (...) { return 0; }
        }
        return length;
    }
};

Network::Network() = default;
Network::~Network() { close(); }

void Network::connect(lua_State* L) {
    method<&Network::http>(L, "http", *this);
    method<&Network::response>(L, "response", *this);
    method<&Network::read>(L, "receive", *this);
    method<&Network::cancel>(L, "cancel", *this);
}

void Network::start(Request& request) {
    if (!multi) multi.reset(curl_multi_init());
    if (!multi || curl_multi_add_handle(multi.get(), request.handle.get()) != CURLM_OK)
        request.status = -5;
    else request.started = true;
}

int Network::http(lua_State* L) {
    int fd = lua_tointeger(L, 1);
    auto url = argument(L, 2);
    auto method = argument(L, 4);
    auto fail = [&](int code) { push(L, code); return 1; };
    if (transfers.size() >= 8) return fail(-24);
    if (!url.starts_with("https://") && !url.starts_with("http://")) return fail(-13);
    auto request = std::make_unique<Request>(*this);
    auto& r = *request;
    r.url = url;
    r.method = method;
    r.data = argument(L, 6);
    r.origin = url.substr(0, url.find_first_of("/?#", url.find("://") + 3));
    static const auto trusted = [] {
        auto file = resourcePath() / "network.json";
        if (!fs::exists(file)) return std::vector<std::string>{};
        return nlohmann::json::parse(readBytes(file, 16384)).get<std::vector<std::string>>();
    }();
    bool official = false;
    if ((method == "GET" || method == "HEAD") && url.find_first_of("%\\") == std::string::npos &&
        url.find("/..") == std::string::npos) {
        for (const auto& prefix : trusted)
            if (url.starts_with(prefix)) official = true;
    }
    auto permission = permissions.find(r.origin);
    if (!official && permission != permissions.end() && !permission->second) return fail(-13);

    for (size_t i = 1; i <= lua_objlen(L, 5); ++i) {
        lua_rawgeti(L, 5, int(i));
        auto* list = curl_slist_append(r.fields, lua_tostring(L, -1));
        lua_pop(L, 1);
        if (!list) return fail(-12);
        r.fields = list;
    }
    auto* handle = r.handle.get();
    curl_easy_setopt(handle, CURLOPT_URL, r.url.c_str());
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "Peka/1.0");
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, long(lua_tointeger(L, 3)));
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, r.fields);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Request::receive);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &r);
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, Request::header);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &r);
    curl_easy_setopt(handle, CURLOPT_PRIVATE, &r);
    if (method == "HEAD") curl_easy_setopt(handle, CURLOPT_NOBODY, 1L);
    else if (method != "GET") {
        curl_easy_setopt(handle, CURLOPT_POSTFIELDS, r.data.c_str());
        curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE, long(r.data.size()));
        curl_easy_setopt(handle, CURLOPT_CUSTOMREQUEST, r.method.c_str());
    }
    // Never follow a redirect using the previous origin's permission.
    if (official || permission != permissions.end()) start(r);
    transfers[fd] = std::move(request);
    push(L, 0);
    return 1;
}

std::string Network::pending() const {
    for (auto& [_, r] : transfers)
        if (!r->started && !r->status) return r->origin;
    return {};
}

void Network::allow(const std::string& origin, bool permitted) {
    permissions[origin] = permitted;
    for (auto& [_, r] : transfers) {
        if (r->origin != origin || r->started || r->status) continue;
        if (permitted) start(*r);
        else r->status = -13;
    }
}

void Network::update() {
    if (!multi || transfers.empty()) return;
    int active;
    if (curl_multi_perform(multi.get(), &active) != CURLM_OK) {
        for (auto& [_, r] : transfers) r->status = -5;
        return;
    }
    int count;
    while (auto* message = curl_multi_info_read(multi.get(), &count)) {
        if (message->msg != CURLMSG_DONE) continue;
        auto* h = message->easy_handle;
        Request* r = nullptr;
        curl_easy_getinfo(h, CURLINFO_PRIVATE, &r);
        long status = 0;
        curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
        auto result = message->data.result;
        r->status = result == CURLE_OK && status ? int(status) :
            result == CURLE_OPERATION_TIMEDOUT ? -110 : result == CURLE_WRITE_ERROR ? -90 : -5;
        curl_multi_remove_handle(multi.get(), h);
        r->started = false;
    }
}

int Network::response(lua_State* L) {
    int fd = lua_tointeger(L, 1);
    auto it = transfers.find(fd);
    if (it == transfers.end()) { push(L, -9); return 1; }
    auto& r = *it->second;
    if (!r.status) return 0;
    push(L, r.status);
    push(L, int(r.body.size()));
    push(L, r.headers);
    return 3;
}

int Network::read(lua_State* L) {
    auto& r = *transfers.at(int(lua_tointeger(L, 1)));
    auto count = lua_tointeger(L, 2);
    auto bytes = std::string_view(r.body).substr(r.cursor, count);
    push(L, int(bytes.size()));
    push(L, bytes);
    r.cursor += bytes.size();
    return 2;
}

int Network::cancel(lua_State* L) {
    transfers.erase(int(lua_tointeger(L, 1)));
    return 0;
}

void Network::close() {
    transfers.clear();
    permissions.clear();
    multi.reset();
}
