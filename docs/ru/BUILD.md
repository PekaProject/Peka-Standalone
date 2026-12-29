# Сборка Peka

[English](../BUILD.md) · Русский

Понадобятся Git, [Task](https://taskfile.dev/), Python 3.10+, CMake 3.24+, компилятор C++20 и [инструменты D2](https://github.com/PekaProject/D2/blob/main/docs/ru/D2CC.md). Для Clang и LLVM выберите одну основную версию, начиная с 21.

- **macOS**. Установите Xcode Command Line Tools со Swift. Если LLVM 21 установлен через Homebrew, выполните `export CLANG="$(brew --prefix llvm@21)/bin/clang"`.
- **Linux**. Установите Make, pkg-config, пакеты разработки libcurl, OpenSSL и [зависимости SDL для Linux](https://wiki.libsdl.org/SDL3/README-linux#build-dependencies). Названия пакетов для Ubuntu есть в [сценарии сборки](../../.github/workflows/check.yml).
- **Windows x64**. Откройте x64 Native Tools Command Prompt для Visual Studio 2022. Установите Ninja и укажите папку [vcpkg](https://github.com/microsoft/vcpkg) в `VCPKG_ROOT`. Выполните `vcpkg install curl:x64-windows-static openssl:x64-windows-static`.

## Сборка и запуск

```sh
task build
task dev -- --manager
task package
```

При первой сборке Task скачает [закреплённые версии исходников](../../peka.lock). CMake соберёт SDL3, LuaJIT и библиотеки интерфейса. Приложение и ZIP появятся в `dist/`. Для запуска готового приложения Python и компилятор не нужны.

Загрузить пример ядра в новом компьютере можно так

```sh
task media
task dev -- --disk build/kernel.img
```

`task check` проверяет установку и работу с дисками во временной папке с виртуальными драйверами SDL. `task check -- --online` также проверяет подписи на Pages и устанавливает Peka Dev в этой папке.

Для отдельной текстовой консоли установите LuaJIT 2.1 или укажите путь к нему в `LUAJIT`. Выполните `task play` для интерактивного запуска или `task play -- --disk my-os.img` для своей текстовой ОС. Ключ `--shift` удерживает Shift при загрузке. Закрытие консоли отменяет записи на диск.
