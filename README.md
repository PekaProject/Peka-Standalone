# Peka Standalone

Консольная версия [компьютера M1](https://github.com/PekaProject/Computer). Запускает [PekOS](https://github.com/PekaProject/PekOS) или вашу систему с собственного диска. Изменения диска живут в памяти до выхода.

## Запуск

Установите Git, Python 3.10+, [Task](https://taskfile.dev/), LuaJIT 2.1 и инструменты сборки [D2](https://github.com/PekaProject/D2). В корне репозитория выполните

```sh
task play
```

При первой сборке Task скачает исходники по ревизиям из [peka.lock](peka.lock). Приглашение `C:/>` означает, что загрузка закончилась. Введите `help` или передайте команды при запуске.

```sh
task play -- "ver" "dir"
task play -- --disk my-os.img
```

Для своего диска нужен загрузочный образ [D2B1](https://github.com/PekaProject/Computer/blob/main/docs/KERNEL.md). Флаг `--shift` удерживает Shift во время загрузки. По умолчанию используется `luajit` из PATH, другой путь можно указать в `LUAJIT`.

[Консоль](platforms/standalone/console.lua) · [Сборка образа](tools/standalone.py) · [Лицензия](LICENSE)
