# Building Peka

English · [Русский](ru/BUILD.md)

Install Git, [Task](https://taskfile.dev/), Python 3.10+, CMake 3.24+, a C++20 compiler and the [D2 toolchain](https://github.com/PekaProject/D2/blob/main/docs/D2CC.md). Use matching versions of Clang and LLVM 21 or later.

- **macOS**. Install Xcode Command Line Tools with Swift. With Homebrew LLVM 21, run `export CLANG="$(brew --prefix llvm@21)/bin/clang"` before building.
- **Linux**. Install Make, pkg-config, the development packages for libcurl, OpenSSL and [SDL's Linux dependencies](https://wiki.libsdl.org/SDL3/README-linux#build-dependencies). See the [Ubuntu build](../.github/workflows/check.yml) for package names.
- **Windows x64**. Use the x64 Native Tools Command Prompt for Visual Studio 2022 and Ninja. Set `VCPKG_ROOT` to your [vcpkg](https://github.com/microsoft/vcpkg) folder. Run `vcpkg install curl:x64-windows-static openssl:x64-windows-static`.

## Build and run

```sh
task build
task dev -- --manager
task package
```

The first build fetches [pinned sources](../peka.lock) and builds SDL3, LuaJIT and the UI libraries. The application and ZIP go in `dist/`. The installed player does not invoke Python or a compiler.

To boot the example kernel in a new computer, run

```sh
task media
task dev -- --disk build/kernel.img
```

`task check` checks the installed debugger, verifies a saved PekOS session and runs an installation and disk test with SDL's dummy drivers. `task check -- --online` also checks signatures on Pages and installs Peka Dev in a temporary directory.

`task play` starts the built-in terminal with embedded LuaJIT. Use `task play -- --disk my-os.img` for a custom text system. Add `--shift` to hold Shift at boot. Disk writes last for one session. See [Developer Tools](DEVELOPER.md) for the debugger, compiler commands and automation.
