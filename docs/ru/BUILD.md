# Сборка Peka

[English](../BUILD.md) · Русский

Понадобятся Git, curl, [Task](https://taskfile.dev/), Python 3.10+, CMake 3.24+, компилятор C++20 и [инструменты D2](https://github.com/PekaProject/D2/blob/main/docs/ru/D2CC.md). Для Clang и LLVM выберите одну основную версию, начиная с 21.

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

`task check` проверяет отладчик из сборки, восстановление сеанса PekOS, установку и работу с дисками с виртуальными драйверами SDL. `task check -- --online` также проверяет подписи на Pages и устанавливает Peka Dev во временной папке.

`task play` открывает терминал со встроенным LuaJIT. Выполните `task play -- --disk my-os.img` для своей текстовой ОС. Ключ `--shift` удерживает Shift при загрузке. Записи на диск сохраняются до выхода. Отладчик, команды компилятора и автоматизация описаны в [руководстве разработчика](DEVELOPER.md).

## Система в комплекте

`task build` собирает D2 и Peka Computer без исходников PekOS. При первой сборке он скачивает выпуск с Pages и сверяет SHA-256 из [default.json](../../distribution/default.json). Архив остаётся в `build/downloads`. Готовое приложение запускается без сети.

- `task build -- --bare` оставляет только компьютер с BIOS. На первом запуске откроется список компьютеров.
- `task build -- --media ./my-os` включает свою систему. Те же ключи работают с `task package` и `task check`.

В `my-os` положите образ и `manifest.json`. Для начала подойдёт `kernel.img` из `task media -- --bare`.

```json
{"name":"Example","version":"1.0","disk":"kernel.img"}
```

Обязательны имя и диск D2B1 до 128 МиБ. Поле `installer` задаёт отдельную загрузочную дискету до 16 МиБ. Образы должны состоять из целых секторов по 512 байт. Указывайте только имена файлов в этой папке. В сборку попадут копии образов. Для публичной раздачи приложите лицензии своей системы.

Для отладки можно добавить `labels` с именем JSON-файла, где ключи - SHA-256 программ, значения - имена. Поле `automation` принимает `boot` (условие `ready`, `desktop`, `prompt` или `frame`), `prompt` (окончание приглашения) и `shellMask` (маска клавиш до приглашения). По умолчанию отладчик ждёт готовности без нажатия клавиш. Свой комплект не получает сетевых исключений.
