<h1 align="center">Peka Standalone</h1>

<p align="center">English · <a href="README.ru.md">Русский</a></p>

Boot a [Peka Computer](https://github.com/PekaProject/Peka-Computer) in your terminal. Standalone starts [PekOS](https://github.com/PekaProject/PekOS) by default and can also boot a disk you made yourself.

```sh
task play
```

At `C:/>`, type `help`. You can also pass commands on the command line or point the BIOS at a [D2B1 disk](https://github.com/PekaProject/Peka-Computer/blob/main/docs/KERNEL.md).

```sh
task play -- "ver" "dir"
task play -- --disk my-os.img
```

**Disk writes last only for this session.** The original image stays intact. To hold Shift during boot, pass `--shift`.

## Requirements

Install Git, Python 3.10+, [Task](https://taskfile.dev/), LuaJIT 2.1 and the [D2 toolchain](https://github.com/PekaProject/D2/blob/main/docs/D2CC.md). Task fetches the sources pinned in [peka.lock](peka.lock). Set `LUAJIT` if `luajit` isn't on your `PATH`.

[Console](platforms/standalone/console.lua) · [Disk images](tools/standalone.py) · [License](LICENSE)
