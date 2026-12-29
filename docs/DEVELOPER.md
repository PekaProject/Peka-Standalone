# Peka Developer Tools

English · [Русский](ru/DEVELOPER.md)

Run `Peka exec "dir C:/"` to boot PekOS, run one command and exit. Use `Peka shell` for a terminal session. Both use a temporary disk.

Replace `Peka` in the examples with the path to the executable from the [build](BUILD.md).

| Host | Executable |
| --- | --- |
| macOS | `dist/Peka.app/Contents/MacOS/Peka` |
| Windows | `dist\Peka\Peka-cli.exe` |
| Linux | `dist/Peka/Peka` |

These commands run without a window. The board uses guest time, with silent audio and no microphone or network. A new command starts its own computer. To keep the same machine between commands, use `debug` or `--stdio`. Neither attaches to an open window.

## A program for the M1 board

Build the example from the root of this repository after `task build`.

```sh
task cc:bare -- computer/examples/boot.c computer/examples/title.c --listing build/boot.lst -o build/boot.d2
Peka run build/boot.d2 --frames 1 --screenshot frame.png
Peka debug build/boot.d2
```

At the prompt, stop at the call to `title`, step into it and return to the caller.

```text
break boot.c:131
continue
step
inspect
finish
clear
wait frame
screenshot next.png
quit
```

`run` starts a D2IR image directly. Use `--resource 0=data.bin` to attach data. `--mode ref` selects the reference executor instead of `auto`. The debugger picks up the matching `.lst` next to the image. Without a listing, use a function ID and instruction number such as `1:2`. Both start at 1.

## An application for PekOS

Run these commands from the PekOS repository to use its SDK.

```sh
mkdir build/usb
task cc -- system/examples/os/hello.c --listing build/hello.lst -o build/usb/hello.d2
Peka exec "S:/hello.d2 Peka" --usb build/usb
Peka --stdio --usb build/usb --listing build/hello.lst
```

Send these lines to the last process. The breakpoint waits for the application, even if it runs for less than a frame.

```jsonl
{"id":1,"cmd":"break","program":"hello","where":"main"}
{"id":2,"cmd":"exec","text":"S:/hello.d2 Peka"}
{"id":3,"cmd":"inspect"}
{"id":4,"cmd":"continue","until":"prompt"}
{"id":5,"cmd":"quit"}
```

For Lua, put `demo.lua` in the same folder and run `Peka exec "lua S:/demo.lua" --usb build/usb`. D2 breakpoints apply to the interpreter. In PekOS, `task symbols` produces `build/symbols` and matching disks. In Standalone run `task build -- --media ../PekOS/build/media` to use them. Pass `--listing` once per file. The debugger matches each listing to the SHA-256 of the loaded image. Optimized C can map several instructions to one line or omit a line entirely.

## Memory and performance

```sh
Peka profile build/boot.d2 --warmup 10 --frames 120 --limit 350000000
Peka run build/boot.d2 --limit 1000000 --dump-on-fault=report --json
```

The first command samples 120 frames after warmup. Look at D2 units by function and line, host milliseconds by device and frame times. `--top 5` limits each list of functions and lines. `--exact` counts units at instruction boundaries. Use it for short sections. Stepping, watches and exact profiling change host timings.

The second command deliberately runs out of budget. Open `report/report.json` for the stopped process, its stack, registers, console, devices and recent port calls. `ram.bin` is that process's memory. A PNG is saved for each display that has a frame. Dumps may contain private data. Use a new path for each capture.

The default budget per run is 200 million units including I/O and 30 seconds on the host. Set `--limit` and `--timeout` to change it. A one-shot command exits with 0 on success, 1 on a guest fault or nonzero halt, 2 on a host or usage error, 124 on a limit or timeout and 130 on interruption. `--dump-on-fault` covers faults, limits and timeouts.

## Computers and disks

```sh
Peka boot --install --screenshot installer.png
Peka boot build/kernel.img --until ready
Peka ps --profile Test.peka
Peka inspect --pid 0 --profile Test.peka --resume --json
Peka dump kernel.bin --pid 0 --address 0x1000 --size 256
```

Use `task media` to build the sample kernel. `--disk` selects a D2B1 disk image. `--profile` copies a closed [computer](COMPUTERS.md). `--resume` restores a suspended session at the saved instruction. Only `--write` changes the original profile and consumes its saved session on resume. Use `save Test.peka` to keep a new copy. Each `--usb` attaches a read-only folder, first `S:/` and then `T:/`.

## Session protocol

`Peka --stdio` starts paused before the first instruction. Send one UTF-8 JSON object per line, up to 65536 bytes. Each reply echoes the optional `id` and contains `ok` plus `result` or `error`. A guest failure includes its stopped state in `result`. Check `result.state` before continuing. Guest serial output stays in `result.serial`, up to 64 KiB with a `skippedBytes` count. `--json` gives the same envelope for a single command.

```jsonl
{"cmd":"info"}
{"cmd":"wait","until":"desktop"}
{"cmd":"ps"}
{"cmd":"click","x":34,"y":388}
{"cmd":"wait","frames":2}
{"cmd":"screenshot","path":"menu.png","screen":0}
{"cmd":"quit"}
```

Use `help` in the text debugger for positional arguments. It also accepts JSON. Paths refer to the host except in `exec`. Send addresses as integers in JSON.

| Commands | Fields and behavior |
| --- | --- |
| `info`, `status`, `ps`, `devices`, `console` | Protocol version, current stop, processes, devices and terminal text. PID 0 is the board's program, BIOS or kernel. |
| `continue`, `run`, `wait` | Stop at `frames`, guest `ms`, text `contains` or `until` (`ready`, `desktop`, `prompt`, `terminal`, `frame`, `sleep`, `output`, `halt`). Override `limit` and `timeout` per request. |
| `exec` | One shell command in `text`. At boot this holds Shift. From the desktop use `{"cmd":"reset","shell":true}` first. |
| `symbols`, `break` | Load a listing with `path`. Set `where` to a function, `file:line` or `ID:PC`. Target a `pid` or wait for a `program` by name or SHA-256. |
| `step`, `next`, `finish` | Advance by `count` D2 units, step over a call or return from the current function. |
| `inspect`, `where`, `disasm` | Stack, current instruction or disassembly for an optional `pid`. `disasm` accepts `func`, `pc` and `count`. |
| `read`, `dump`, `watch`, `clear` | Set `address`, `size` and optional `pid`. Read up to 65536 bytes as hex, dump to `path` or watch one range of 1 to 64 bytes. `clear` removes stops. |
| `profile`, `report`, `trace` | Start a new profile with `mode` set to `sample` or `exact`. Read it with `report` and optional `top` before switching `off`. `trace` takes `enabled` and keeps the last 64 port calls. |
| `key`, `text`, `release` | Key `name` and optional `down`, UTF-8 `text` or release all keys. For held keys, send `down:true`, advance the guest, then `down:false`. |
| `click`, `mouse` | `x`, `y`, `buttons` (left 1, right 2, middle 4), `wheel`, `ctrl`, `shift` and `screen` (0 or 1). Coordinates are pixels or deltas in relative mode. Advance the guest to process input. |
| `screenshot`, `bundle`, `save` | Give a new `path` for a PNG, report folder or `.peka` checkpoint. `screenshot` accepts `screen`. |
| `insert`, `eject`, `power`, `reset`, `quit` | Insert a floppy from `path`, eject it, press power, reboot or exit. If the guest halts with `power` set to `restart`, send `reset` to follow the restart. |
