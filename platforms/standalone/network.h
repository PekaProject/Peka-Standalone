#pragma once

#include "host.h"
#include <curl/curl.h>
#include <map>

class Network {
    struct Request;
    std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi{nullptr, curl_multi_cleanup};
    std::map<int, std::unique_ptr<Request>> transfers;
    std::map<std::string, bool> permissions;
    size_t buffered = 0;
    int http(lua_State*);
    int response(lua_State*);
    int read(lua_State*);
    int cancel(lua_State*);
    void start(Request& request);
public:
    Network();
    ~Network();
    void connect(lua_State*);
    void close();
    void update();
    std::string pending() const;
    void allow(const std::string& origin, bool permitted);
};
