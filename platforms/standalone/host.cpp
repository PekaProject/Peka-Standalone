#include "host.h"
#include "profile.h"
#include <miniz.h>
#ifdef __APPLE__
extern "C" void peka_sha256(const char*, size_t, char*);
extern "C" int peka_ed25519_verify(const char*, const char*, size_t, const char*);
#else
#include <openssl/evp.h>
#endif

static int resource(lua_State* L) {
    auto name = argument(L, 1);
    try {
        push(L, readBytes(resourcePath() / pathOf(name), 16 * MiB));
        return 1;
    } catch (const std::exception& e) {
        lua_pushstring(L, e.what());
    }
    return lua_error(L);
}

static int hash(lua_State* L) {
    auto data = argument(L, 1);
#ifdef __APPLE__
    char digest[32];
    peka_sha256(data.data(), data.size(), digest);
    lua_pushlstring(L, digest, sizeof digest);
#else
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned size;
    if (!EVP_Digest(data.data(), data.size(), digest, &size, EVP_sha256(), nullptr)) return 0;
    lua_pushlstring(L, reinterpret_cast<char*>(digest), size);
#endif
    return 1;
}

static int verify(lua_State* L) {
    auto key = argument(L, 1), data = argument(L, 2), signature = argument(L, 3);
    if (key.size() != 32 || signature.size() != 64) { push(L, false); return 1; }
#ifdef __APPLE__
    bool valid = peka_ed25519_verify(key.data(), data.data(), data.size(), signature.data());
#else
    auto bytes = [](std::string_view s) { return reinterpret_cast<const unsigned char*>(s.data()); };
    auto* publicKey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, bytes(key), key.size());
    auto* ctx = EVP_MD_CTX_new();
    bool valid = ctx && publicKey && EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, publicKey) == 1 &&
        EVP_DigestVerify(ctx, bytes(signature), signature.size(), bytes(data), data.size()) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(publicKey);
#endif
    push(L, valid);
    return 1;
}

static int checksum(lua_State* L) {
    auto data = argument(L, 1);
    lua_pushnumber(L, mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(data.data()), data.size()));
    return 1;
}

static std::runtime_error failure(lua_State* L) {
    auto* message = lua_tostring(L, -1);
    return std::runtime_error(message ? message : "D2 error");
}

Runtime::Runtime() {
    auto L = state.get();
    if (!L) throw std::bad_alloc();
    luaL_openlibs(L);
    lua_register(L, "resource", resource);
    lua_register(L, "seconds", [](lua_State* state) { push(state, seconds()); return 1; });
    lua_register(L, "sha256", hash);
    lua_register(L, "verify", verify);
    lua_register(L, "crc32", checksum);
    auto code = readBytes(resourcePath() / "desktop.lua", MiB);
    if (luaL_loadbuffer(L, code.data(), code.size(), "@desktop.lua") || lua_pcall(L, 0, 0, 0))
        throw failure(L);
}

lua_State* Runtime::begin(const char* function) {
    auto L = state.get();
    lua_settop(L, 0);
    lua_getglobal(L, function);
    return L;
}

void Runtime::invoke(int returns) {
    auto L = state.get();
    if (lua_pcall(L, lua_gettop(L) - 1, returns, 0)) throw failure(L);
}
