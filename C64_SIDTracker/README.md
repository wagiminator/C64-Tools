# SID Tracker
SID Tracker composes music for the SID chip of the C64: notes go into patterns for the three voices, the order list lines the patterns up and instruments shape the sound. The song plays on an emulated C64 and is saved as a SID file, as music for your own C64 programs, as a C64 program to RUN or as WAV. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/sid-tracker/) for Linux, Windows and macOS.

- Patterns of up to 64 rows for three voices, order list with transpose and loop point, up to 128 patterns and 31 instruments.
- Instruments with ADSR envelope, hard restart, a wave program (waveform and note per frame, loop), pulse width sweep, vibrato and filter.
- Commands: slides, portamento, vibrato, envelope, waveform, arpeggio, pulse width, filter, volume and speed.
- Plays on an emulated C64 with the same player as the exported files; changes are heard from the next row on.
- Notes from the computer keyboard like on a piano or from the on-screen keyboard; copy, cut, paste and transpose of selections.
- Export as PSID file, as music with a load address for your own programs (JSR init, JSR play every frame), as a program to RUN and as WAV.
- Undo and redo, the song is kept between sessions, demo song "Harbour Lights".

![sidtracker_preview.png](documentation/sidtracker_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [SIDTracker-1.0.0-x64-setup.exe](binaries/SIDTracker-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "SID Tracker" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [SIDTracker-1.0.0-x64-portable.zip](binaries/SIDTracker-1.0.0-x64-portable.zip) | Unpack anywhere and start `sidtracker.exe`. Settings are kept in `SIDTracker-Data` next to it as long as `portable.txt` is there. |
| Linux | [SIDTracker-1.0.0-x86_64.AppImage](binaries/SIDTracker-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x SIDTracker-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `SIDTracker-1.0.0-x86_64.flatpak` | Run `flatpak install --user SIDTracker-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.SIDTracker`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `SIDTracker-1.0.0-macos-arm64.zip` | Unpack and move "SID Tracker" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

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
| Sidebar | song title, author, speed, rows, calls per frame, SID model, load address; the order list and the patterns of the selected position |
| Pattern | the notes of the three voices with oscilloscopes, mute and solo; tools for the selection; the piano keyboard |
| Instruments | the list and the editor of the selected instrument |

Keys: notes `Z S X D C`… and `Q 2 W 3 E`…, `A` or `1` key off, hex digits in the other columns, `Delete` clears, `Insert` / `Backspace` move the rows below, arrows, `Tab`, `Page Up` / `Page Down`, `Shift` + arrows selects, `Ctrl+C X V`, `Space` play from the cursor or stop, `F5` play song, `F7` loop position, `Esc` stop, `[` `]` instrument, `*` `/` on the number pad octave. The commands are listed in Help › Quick guide.

The player of the exported files is `sources/source/driver.asm` (64tass); `build.js` turns it into the tables of `src/driver.h`.

![sidtracker_edit.png](documentation/sidtracker_edit.png)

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
./build/sidtracker
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_SIDTracker`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`); the MEGA65 Open ROMs (LGPL 3, in `sources/shared/roms`).
