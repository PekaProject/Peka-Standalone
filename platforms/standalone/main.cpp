#include "app.h"
#include "developer.h"
#include <SDL3/SDL_main.h>
#include <iostream>

static Options parse(int argc, char** argv) {
    Options options;
    auto** locales = SDL_GetPreferredLocales(nullptr);
    if (locales && *locales) options.ru = std::string_view((*locales)->language) == "ru";
    SDL_free(locales);
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--install") options.install = true;
        else if (arg == "--manager") options.manage = true;
        else if (arg == "--lang" && i+1 < argc) options.ru = std::string_view(argv[++i]) == "ru";
        else if (arg == "--disk" && i+1 < argc) options.image = pathOf(argv[++i]);
        else if (arg == "--profile" && i+1 < argc) options.machine = pathOf(argv[++i]);
        else if (arg == "--home" && i+1 < argc) options.home = pathOf(argv[++i]);
        else if (!arg.starts_with("-") && options.machine.empty()) options.machine = pathOf(arg);
        else throw std::runtime_error("Peka [--manager] [--home <path>] [--profile <folder>] [--install | --disk <file>] [--lang ru|en]");
    }
    if (options.install && !options.image.empty()) throw std::runtime_error("Choose one boot image");
    return options;
}

int main(int argc, char** argv) {
    SDL_SetAppMetadata("Peka", PEKA_VERSION, "io.github.pekaproject.standalone");
    if (dev::requested(argc, argv)) return dev::launch(argc, argv);
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    int result = 1;
    try {
        auto options = parse(argc, argv);
        check(SDL_Init(SDL_INIT_VIDEO));
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) throw std::runtime_error("Cannot initialize the network");
        menuEvent = SDL_RegisterEvents(2);
        check(menuEvent != 0);
#ifdef __APPLE__
        nativeMenu(options.ru);
#endif
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) SDL_Log("Audio: %s", SDL_GetError());
        App(options).run();
        result = 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Peka", e.what(), nullptr);
    }
    curl_global_cleanup();
    SDL_Quit();
    return result;
}
