<h1 align="center">Peka Standalone</h1>

<p align="center"><a href="README.md">English</a> · Русский</p>

Запустите [Peka Computer](https://github.com/PekaProject/Peka-Computer/blob/main/README.ru.md) в окне на macOS, Windows или Linux. При первом запуске откроется рабочий стол [PekOS](https://github.com/PekaProject/PekOS/blob/main/README.ru.md). При закрытии окна Peka сохранит сеанс.

[Соберите приложение](docs/ru/BUILD.md) со своей системой или без неё. Готовая поставка включает PekOS.

Нажмите **Ctrl+Alt+M** (на Mac ещё **⌘1**), чтобы открыть список компьютеров. Здесь можно включить второй ПК, заменить детали или загрузить [свой диск D2B1](https://github.com/PekaProject/Peka-Computer/blob/main/docs/ru/KERNEL.md). Запущенные вместе компьютеры видят друг друга в локальной сети.

## Запуск из исходников

Установите [инструменты сборки](docs/ru/BUILD.md) и выполните

```sh
task dev
```

Команда `task dev -- --manager` сразу откроет список компьютеров. Для разового запуска в терминале подойдёт `task play -- "ver" "dir"`. Записи на диск в этом режиме живут до выхода.

С [инструментами разработчика](docs/ru/DEVELOPER.md) можно отладить программу D2, измерить время кадра или управлять PekOS через стандартный ввод.

[Управление и диски](docs/ru/COMPUTERS.md) · [Сборка](docs/ru/BUILD.md) · [Лицензия](LICENSE)
