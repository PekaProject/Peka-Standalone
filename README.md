<h1 align="center">Peka Standalone</h1>

<p align="center">English · <a href="README.ru.md">Русский</a></p>

Run a [Peka Computer](https://github.com/PekaProject/Peka-Computer) in a window on macOS, Windows or Linux. The first boot takes you to the [PekOS](https://github.com/PekaProject/PekOS) desktop. Close the window and Peka saves your session.

[Build the player](docs/BUILD.md) with your own system or no bundled disk. The standard package includes PekOS.

Press **Ctrl+Alt+M** (or **⌘1** on Mac) to open Computers. Start another machine, change its hardware or boot your own [D2B1 disk](https://github.com/PekaProject/Peka-Computer/blob/main/docs/KERNEL.md). Computers running together share a local network.

## From source

Install the [build tools](docs/BUILD.md), then run

```sh
task dev
```

Use `task dev -- --manager` to open Computers first. For a terminal session with temporary disk writes, run `task play -- "ver" "dir"`.

Use the [developer tools](docs/DEVELOPER.md) to debug a D2 program, profile a frame or drive PekOS over standard input.

[Controls and disks](docs/COMPUTERS.md) · [Building Peka](docs/BUILD.md) · [License](LICENSE)
