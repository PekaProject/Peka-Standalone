#pragma once

#include <SDL3/SDL.h>
#include <lua.hpp>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace fs = std::filesystem;
using namespace std::string_literals;

inline fs::path pathOf(std::string_view text) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

inline std::string utf8(const fs::path& path) {
    auto u = path.u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}

inline double seconds() { return SDL_GetTicksNS() / 1e9; }

inline void check(bool result) {
    if (!result) throw std::runtime_error(SDL_GetError());
}

inline std::string_view argument(lua_State* L, int i) {
    size_t size;
    auto* value = luaL_checklstring(L, i, &size);
    return {value, size};
}

inline void push(lua_State* L, std::string_view value) {
    lua_pushlstring(L, value.data(), value.size());
}
inline void push(lua_State* L, const char* value) { lua_pushstring(L, value); }
inline void push(lua_State* L, int value) { lua_pushinteger(L, value); }
inline void push(lua_State* L, double value) { lua_pushnumber(L, value); }
inline void push(lua_State* L, bool value) { lua_pushboolean(L, value); }

template<auto Method, class T>
void method(lua_State* L, const char* name, T& object) {
    lua_pushlightuserdata(L, &object);
    lua_pushcclosure(L, [](lua_State* state) -> int {
        auto* self = static_cast<T*>(lua_touserdata(state, lua_upvalueindex(1)));
        try {
            return (self->*Method)(state);
        } catch (const std::exception& e) {
            lua_pushstring(state, e.what());
        }
        return lua_error(state);
    }, 1);
    lua_setfield(L, -2, name);
}

class Runtime {
    std::unique_ptr<lua_State, decltype(&lua_close)> state{luaL_newstate(), lua_close};

public:
    Runtime();
    lua_State* begin(const char* function);
    void invoke(int returns);
    template<class... Args>
    lua_State* call(const char* name, int returns, const Args&... args) {
        auto L = begin(name);
        (push(L, args), ...);
        invoke(returns);
        return L;
    }
};
