# C64 Emulator
C64 Emulator is a Commodore 64 with 1541 drive, datasette and cartridges. Open or drop a program, disk, tape or cartridge image and it starts by itself. A debugger with a VICE-style monitor, sprite and character set viewers and music tools look inside the running machine. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/c64-emulator/) for Linux, Windows and macOS.

- 6510 with the undocumented opcodes, VIC-II (PAL) with sprites, bad lines, raster interrupts and the border flip-flop, two CIAs and a SID 6581 or 8580 with filter.
- PRG, P00, D64, G64, T64, TAP, CRT and ZIP; programs, disks and tapes start automatically; several disks of a ZIP to switch between.
- Real 1541 drive when its ROM is found (copy protections, fast loaders), otherwise a virtual drive that loads fast and runs uploaded drive code.
- Datasette with TAP images in real time (Warp speeds it up); cartridges: normal 8/16 KB and Ultimax, Ocean, Magic Desk, EasyFlash, Dinamic, C64 Game System, Super Games, Fun Play, Epyx FastLoad and Simons' BASIC.
- New blank disks: SAVE on the C64 and save the disk as D64 or G64.
- Keyboard as on the PC with the C64 symbols where you see them, joystick on the number pad, arrow keys or W A S D, up to two gamepads.
- Debugger: break, single steps, step over and out, next raster line or frame, breakpoints on addresses, reads, writes and raster lines, registers, flags, stack, memory editor, I/O summary, instruction history and a monitor with the usual commands.
- Sprite viewer (also multiplexed sprites, collected animation frames, all 256 slots of a VIC bank) and character set viewer, saving PNG, raw data and assembler source.
- Music: records the SID as WAV, or finds the music routine of a running program and saves the tune as a SID file.
- Save and load state, paste text, warp, full screen, small or full border, sharp or smooth pixels.

![c64emulator_preview.png](documentation/c64emulator_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [C64Emulator-1.0.0-x64-setup.exe](binaries/C64Emulator-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "C64 Emulator" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [C64Emulator-1.0.0-x64-portable.zip](binaries/C64Emulator-1.0.0-x64-portable.zip) | Unpack anywhere and start `c64emulator.exe`. Settings are kept in `C64Emulator-Data` next to it as long as `portable.txt` is there. |
| Linux | [C64Emulator-1.0.0-x86_64.AppImage](binaries/C64Emulator-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x C64Emulator-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `C64Emulator-1.0.0-x86_64.flatpak` | Run `flatpak install --user C64Emulator-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.C64Emulator`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `C64Emulator-1.0.0-macos-arm64.zip` | Unpack and move "C64 Emulator" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## C64 ROMs
The program runs a C64, and a C64 needs its system ROMs (KERNAL, BASIC and character ROM; the C64 Emulator also uses the DOS ROM of the 1541 drive). The original Commodore ROMs are not included, as they are still under copyright. Without them the program uses the free [MEGA65 Open ROMs](https://github.com/MEGA65/open-roms), which come with it: they run most programs, but their BASIC is incomplete.

To use the original ROMs, do one of these:
- **C64 ROMs…** (File menu of the C64 Emulator and the SID Tracker, Program menu of the C64 Assembler, sidebar of the SID Player): choose the ROM files once; the choice is kept.
- Put them into the folder `data/roms` next to the program (Windows), or into `sources/shared/roms` before building: then they are part of every package you build.
- Install [VICE](https://vice-emu.sourceforge.io): its ROM folders are found automatically.

Common file names are recognised, such as `kernal-901227-03.bin`, `basic-901226-01.bin`, `chargen-901225-01.bin` and `dos1541-325302-01+901229-05.bin`, and the names VICE uses (`kernal`, `basic`, `chargen`, `dos1541`, `d1541II`). The status line shows which ROMs are in use.

# Usage
| Area | What it does |
|:-|:-|
| Sidebar | media (open, disk, tape and cartridge slots), the directory of the disk (click a program to start it), joystick and settings |
| Toolbar | open, pause, reset, sound, warp, save and load state, paste text, full screen; the panels Debugger, Sprites, Characters and Music |
| Screen | click it to type on the C64; below it the drive LED, drive and tape status, joystick port and speed, and the special C64 keys |

Keys while the screen has the keyboard: `Esc` RUN/STOP, `Page Up` RESTORE, `Tab` CTRL, `Left Alt` C=, `Home` / `Shift+Home` HOME / CLR, `Backspace` / `Insert` DEL / INST, `F1`…`F8`, `` ` `` or `_` ←, `^` ↑, `Ctrl+F12` reset, `Ctrl+V` types the clipboard, `F11` full screen. In full screen `Esc` or `F11` leaves it; RUN/STOP is then a button in the bar that appears when the mouse moves.

The monitor of the debugger knows `r`, `m`, `i`, `d`, `a`, `>`, `f`, `h`, `c`, `t`, `g`, `x`, `z`, `n`, `ret`, `break`, `watch`, `raster`, `del`, `enable`, `disable`, `bank`, `io`, `history`, `save`, `reset` and `cls` (`help` lists them).

![c64emulator_debugger.png](documentation/c64emulator_debugger.png)

Common to all C64-Tools:
- View › Theme switches between the light and the dark theme or follows the system; View › Text size makes everything larger or smaller; `F11` switches to full screen.
- Settings, window size and recent folders are kept between runs (Windows: `%APPDATA%\wagiminator`, Linux: `~/.local/share/wagiminator`, macOS: `~/Library/Application Support/wagiminator`).
- Help › Quick guide (`F1`) explains the tool inside the program; Help › Browser version opens the browser tool.

# Building from Source
The sources are in [sources](sources/): C++17 with [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui). CMake fetches SDL3 from GitHub if they are not installed.

```
cd sources
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/c64emulator
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_C64Emulator`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`); the MEGA65 Open ROMs (LGPL 3, in `sources/shared/roms`).
