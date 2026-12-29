#pragma once

#include "host.h"
#include <mutex>
#include <unordered_map>

class Audio {
    struct Voice {
        int rate = 0;
        bool stereo = false, paused = false;
        float gain = 1, pitch = 1, pan = 0;
        double position = 0;
        uint64_t consumed = 0;
        std::string bytes;
        size_t length() const { return stereo ? bytes.size() / 4 : bytes.size(); }
        float sample(size_t frame, unsigned channel) const;
        void mix(float* out, int frames);
    };
    using Stream = std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>;
    std::mutex mutex;
    std::unordered_map<int, Voice> voices;
    int next = 0;
    bool silent = false;
    Stream speaker{nullptr, SDL_DestroyAudioStream}, microphone{nullptr, SDL_DestroyAudioStream};
    static void SDLCALL mix(void*, SDL_AudioStream*, int, int);
    int play(lua_State*);
    int advance(lua_State*);
    int feed(lua_State*);
    int active(lua_State*);
    int stop(lua_State*);
    int time(lua_State*);
    int pause(lua_State*);
    int resume(lua_State*);
    int gain(lua_State*);
    int pan(lua_State*);
    int record(lua_State*);
    int fetch(lua_State*);

public:
    void connect(lua_State*, bool headless = false);
    void close();
    void listen(bool enabled);
    void pauseInput();
    bool listening() const { return bool(microphone); }
};
