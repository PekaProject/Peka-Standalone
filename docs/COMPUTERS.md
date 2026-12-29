# Computers

English · [Русский](ru/COMPUTERS.md)

Open `Peka.app` on macOS, `Peka.exe` on Windows or `./Peka` on Linux. Keep the files that came with it in the same folder. Peka opens the last computer you used. On the first run it creates Home with a D2-100, 16 MiB of RAM and PekOS on HD128.

## Starting a second computer

Press **Ctrl+Alt+M** and choose **New**. Give the computer a name and pick a disk.

- **PekOS** starts with a fresh copy of the desktop.
- **Empty Disk** leaves the hard drive and floppy drive empty. To install a system, insert the installer from the devices menu and restart the computer.
- **Custom Image** copies a bootable [D2B1 disk](https://github.com/PekaProject/Peka-Computer/blob/main/docs/KERNEL.md) of up to 128 MiB. Writes go to the copy.

Right-click a computer to rename it, export it or open its folder. **Configure** lets you replace parts. Power off first to avoid interrupting a running program. Switching from HD128 to HD32 leaves the HD128 image in the computer folder. Switch back to use it again.

**Uncap CPU speed** lets this computer use spare execution time. Its clock, audio and other computers keep their normal timing.

## Controls

| Key | Action |
| --- | --- |
| Ctrl+Alt+M | Computers (also ⌘1 on Mac) |
| Ctrl+Alt+N / O | New computer / open a computer folder |
| Ctrl+Alt+, / D | Hardware / devices |
| Ctrl+Alt+P | Power button. Hold for three seconds to cut power |
| Ctrl+Alt+R | Hold in reset until released |
| Enter | Turn on a computer that is off |
| F2 | Hold during startup to enter the M1 BIOS |
| Ctrl+Alt+E | Eject the floppy |
| Ctrl+Alt+U | Toggle the CPU speed limit |
| Alt+Enter | Toggle full screen |
| Ctrl+Alt+1 / 2 / 3 | Set the pixel scale |
| Ctrl+Alt+V | Paste up to 1,024 characters |
| Right Ctrl or right ⌘ | Release the mouse from a game. Click to capture it again |

With D2 Graphics installed, enable the second monitor under **Display**. A program must send output to it. Closing that window disconnects it.

## Moving files

Drag a folder onto the guest or connect it under **Devices**. Choose read-only unless you want guest programs to change the files on your computer. Each USB port can share up to 64 MiB in 2,048 entries. Names must fit in 47 UTF-8 bytes. Hidden dotfiles are skipped. Links and nested computers are rejected.

Drag a floppy image onto the window to insert a copy. If the guest writes to it, Peka offers to save the modified image on eject.

The computers in one process share a TCP/UDP network. **Devices** shows the local IP. Choose local only, local and internet, or disconnect. Internet mode allows PekOS to check for updates and install programs from the official catalog. Other HTTP and HTTPS destinations need permission per computer until shutdown.

Microphone input is off by default. Connect it in **Devices**. Only the focused computer can record when a guest program asks for audio.

## Keeping a computer

Close the main window to suspend the computer. Open it again to resume. After a hardware change or an invalid snapshot you can start from disk. Save your documents in the guest before changing hardware.

| System | Default computer folder |
| --- | --- |
| macOS | `~/Library/Application Support/PekaProject/Peka/Computers` |
| Windows | `%APPDATA%/PekaProject/Peka/Computers` |
| Linux | `$XDG_DATA_HOME/PekaProject/Peka/Computers` or `~/.local/share/PekaProject/Peka/Computers` |

Each `.peka` folder contains `machine.json`, `disks/` and a suspended session when present. **Remove from List** leaves the folder intact. One process can open a given computer at a time.

For a second machine, use **Duplicate** or **Export** and **Open > Import ZIP**. Both copy the disks and settings with a new serial number. They leave out live memory, network connections, USB folders and microphone access.

## Command line

```sh
Peka --manager
Peka --profile ./Lab.peka --install
Peka --profile ./Kernel.peka --disk ./kernel.img
Peka --home ./Library --lang en
```

`--profile` opens a folder or creates it if missing. `--install` and `--disk` require a new computer. `--home` sets the library root. Choose `ru` or `en` to override the host language.
