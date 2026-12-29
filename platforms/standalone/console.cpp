#define SDL_MAIN_HANDLED
#include "developer.h"
#include "host.h"
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <vector>
#include <windows.h>

// The graphical executable has no console on Windows.
int wmain(int argc, wchar_t** argv) {
    SDL_SetMainReady();
    std::vector<std::string> arguments;
    std::vector<char*> values;
    for (int i = 0; i < argc; ++i) arguments.push_back(utf8(argv[i]));
    for (auto& arg : arguments) values.push_back(arg.data());
    _setmode(_fileno(stdout), _O_BINARY);
    auto input = GetConsoleCP(), output = GetConsoleOutputCP();
    if (input) SetConsoleCP(CP_UTF8);
    if (output) SetConsoleOutputCP(CP_UTF8);
    int status = dev::launch(argc, values.data());
    if (input) SetConsoleCP(input);
    if (output) SetConsoleOutputCP(output);
    return status;
}
