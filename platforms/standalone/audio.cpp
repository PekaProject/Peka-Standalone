#include "audio.h"
#include <algorithm>
#include <array>
#include <cmath>

static constexpr int sampleRate = 48000;

float Audio::Voice::sample(size_t frame, unsigned channel) const {
    auto* raw = reinterpret_cast<const Uint8*>(bytes.data());
    if (!stereo) return (raw[frame] - 128) / 128.f;
    auto* pair = raw + frame * 4 + channel * 2;
    return Sint16(pair[0] | (pair[1] << 8)) / 32768.f;
}

void Audio::Voice::mix(float* out, int frames) {
    if (paused) return;
    auto end = length();
    double step = double(rate) * pitch / sampleRate;
    float left = gain * std::min(1.f, 1.f - pan);
    float right = gain * std::min(1.f, 1.f + pan);
    for (int i = 0; i < frames && position < end; ++i, position += step) {
        size_t a = size_t(position), b = std::min(a + 1, end - 1);
        auto fraction = float(position - a);
        out[i * 2] += left * std::lerp(sample(a, 0), sample(b, 0), fraction);
        out[i * 2 + 1] += right * std::lerp(sample(a, 1), sample(b, 1), fraction);
    }
}

void SDLCALL Audio::mix(void* userdata, SDL_AudioStream* stream, int needed, int) {
    auto& audio = *static_cast<Audio*>(userdata);
    while (needed > 0) {
        std::array<float, 2048> buffer{};
        int count = std::min(int(buffer.size() / 2), (needed + 7) / 8);
        {
            std::lock_guard lock(audio.mutex);
            for (auto& pair : audio.voices) pair.second.mix(buffer.data(), count);
        }
        for (int i = 0; i < count * 2; ++i) buffer[i] = std::clamp(buffer[i], -1.f, 1.f);
        if (!SDL_PutAudioStreamData(stream, buffer.data(), count * 8)) break;
        needed -= count * 8;
    }
}

int Audio::play(lua_State* L) {
    Voice voice;
    voice.rate = luaL_checkinteger(L, 1);
    voice.bytes = argument(L, 2);
    voice.gain = float(lua_tonumber(L, 3));
    voice.pitch = float(lua_tonumber(L, 4));
    voice.stereo = lua_toboolean(L, 5);
    if (!speaker && !silent) {
        SDL_AudioSpec format{SDL_AUDIO_F32, 2, sampleRate};
        speaker.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, mix, this));
        if (!speaker || !SDL_ResumeAudioStreamDevice(speaker.get())) {
            speaker.reset();
            return 0;
        }
    }
    {
        std::lock_guard lock(mutex);
        std::erase_if(voices, [](auto& pair) {
            auto& v = pair.second;
            return !v.stereo && v.position >= v.length();
        });
        do { next = next % 65535 + 1; } while (voices.contains(next));
        voices.emplace(next, std::move(voice));
    }
    push(L, next);
    return 1;
}

int Audio::feed(lua_State* L) {
    int id = lua_tointeger(L, 1);
    auto chunk = argument(L, 2);
    std::lock_guard lock(mutex);
    if (auto it = voices.find(id); it != voices.end()) {
        auto& v = it->second;
        auto used = std::min(size_t(v.position), v.length());
        v.bytes.erase(0, used * 4);
        v.consumed += used;
        v.position -= used;
        if (v.bytes.size() + chunk.size() <= size_t(v.rate) * 4) v.bytes.append(chunk);
    }
    return 0;
}

int Audio::active(lua_State* L) {
    std::lock_guard lock(mutex);
    auto it = voices.find(lua_tointeger(L, 1));
    push(L, it != voices.end() && (it->second.stereo || it->second.position < it->second.length()));
    return 1;
}

int Audio::stop(lua_State* L) {
    std::lock_guard lock(mutex);
    voices.erase(lua_tointeger(L, 1));
    return 0;
}

int Audio::time(lua_State* L) {
    std::lock_guard lock(mutex);
    auto it = voices.find(lua_tointeger(L, 1));
    if (it == voices.end()) push(L, 0);
    else {
        const auto& v = it->second;
        push(L, (v.consumed + std::min(v.position, double(v.length()))) / v.rate);
    }
    return 1;
}

int Audio::pause(lua_State* L) {
    std::lock_guard lock(mutex);
    if (auto it = voices.find(lua_tointeger(L, 1)); it != voices.end()) it->second.paused = true;
    return 0;
}

int Audio::resume(lua_State* L) {
    std::lock_guard lock(mutex);
    if (auto it = voices.find(lua_tointeger(L, 1)); it != voices.end()) it->second.paused = false;
    return 0;
}

int Audio::gain(lua_State* L) {
    std::lock_guard lock(mutex);
    if (auto it = voices.find(lua_tointeger(L, 1)); it != voices.end()) {
        it->second.gain = float(lua_tonumber(L, 2));
        if (lua_isnumber(L, 3)) it->second.pitch = float(lua_tonumber(L, 3));
    }
    return 0;
}

int Audio::pan(lua_State* L) {
    std::lock_guard lock(mutex);
    if (auto it = voices.find(lua_tointeger(L, 1)); it != voices.end())
        it->second.pan = float(lua_tonumber(L, 2) - 128) / 128.f;
    return 0;
}

void Audio::listen(bool enabled) {
    microphone.reset();
    if (!enabled) return;
    SDL_AudioSpec spec{SDL_AUDIO_S16LE, 1, sampleRate};
    microphone.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, nullptr, nullptr));
    check(microphone.get());
}

int Audio::record(lua_State* L) {
    if (!microphone) return 0;
    SDL_ClearAudioStream(microphone.get());
    push(L, SDL_ResumeAudioStreamDevice(microphone.get()));
    return 1;
}

void Audio::pauseInput() {
    if (microphone && !SDL_AudioStreamDevicePaused(microphone.get())) {
        SDL_PauseAudioStreamDevice(microphone.get());
        SDL_ClearAudioStream(microphone.get());
    }
}

int Audio::fetch(lua_State* L) {
    if (!microphone) return 0;
    if (SDL_AudioStreamDevicePaused(microphone.get()) && !SDL_ResumeAudioStreamDevice(microphone.get())) return 0;
    char data[32768];
    int count = SDL_GetAudioStreamData(microphone.get(), data, sizeof data);
    if (count < 0) return 0;
    lua_pushlstring(L, data, count);
    return 1;
}

void Audio::close() {
    speaker.reset();
    microphone.reset();
    voices.clear();
}

// A headless machine has no audio callback. Consume samples in guest time.
int Audio::advance(lua_State* L) {
    double dt = luaL_checknumber(L, 1);
    for (auto& pair : voices) {
        auto& v = pair.second;
        if (!v.paused) v.position = std::min(double(v.length()), v.position + dt * v.rate * v.pitch);
    }
    return 0;
}

void Audio::connect(lua_State* L, bool headless) {
    silent = headless;
    lua_newtable(L);
    method<&Audio::play>(L, "play", *this);
    method<&Audio::feed>(L, "feed", *this);
    method<&Audio::active>(L, "active", *this);
    method<&Audio::stop>(L, "stop", *this);
    method<&Audio::time>(L, "time", *this);
    method<&Audio::pause>(L, "pause", *this);
    method<&Audio::resume>(L, "resume", *this);
    method<&Audio::gain>(L, "gain", *this);
    method<&Audio::pan>(L, "pan", *this);
    if (silent) method<&Audio::advance>(L, "advance", *this);
    else {
        method<&Audio::record>(L, "record", *this);
        method<&Audio::fetch>(L, "fetch", *this);
    }
    lua_setfield(L, -2, "audio");
}
