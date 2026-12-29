<h1 align="center">Peka Standalone</h1>

<p align="center"><a href="README.md">English</a> · Русский</p>

Запустите [Peka Computer](https://github.com/PekaProject/Peka-Computer/blob/main/README.ru.md) в терминале. По умолчанию загружается [PekOS](https://github.com/PekaProject/PekOS/blob/main/README.ru.md). Можно подключить и диск со своей системой.

```sh
task play
```

Когда появится `C:/>`, введите `help`. При запуске можно сразу передать несколько команд или указать путь к [своему диску D2B1](https://github.com/PekaProject/Peka-Computer/blob/main/docs/ru/KERNEL.md).

```sh
task play -- "ver" "dir"
task play -- --disk my-os.img
```

**Изменения на диске хранятся до выхода.** Исходный образ остаётся целым. Флаг `--shift` удерживает Shift во время загрузки.

## Что понадобится

Установите Git, Python 3.10+, [Task](https://taskfile.dev/), LuaJIT 2.1 и [инструменты D2](https://github.com/PekaProject/D2/blob/main/docs/ru/D2CC.md). Task скачает исходники по ревизиям из [peka.lock](peka.lock). Если `luajit` нет в `PATH`, укажите путь в `LUAJIT`.

[Консоль](platforms/standalone/console.lua) · [Образы дисков](tools/standalone.py) · [Лицензия](LICENSE)
