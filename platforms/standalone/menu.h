#pragma once

#include <SDL3/SDL.h>

enum class Action {
    Computers, New, Open, Export, Duplicate, Hardware, Devices, Display,
    Power, Reset, Sleep, CloseWindow,
    Fullscreen, Fit, Actual, Double, Triple, Second, Insert, Eject, Usb1, Usb2, Mute,
    Faster, SaveFloppy, CreateFloppy, Installer, Rename, ShowFolder, Paste,
    Save, Back, Cancel, Start, Create, SelectImage, Microphone, Forget, Import, SaveEject, SaveName
};

inline Uint32 menuEvent;
inline void command(Action action) {
    SDL_Event event{};
    event.type = menuEvent;
    event.user.code = int(action);
    SDL_PushEvent(&event);
}

#ifdef __APPLE__
void nativeMenu(bool russian);
#endif
