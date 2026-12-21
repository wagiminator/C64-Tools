# SID Player
SID Player plays C64 music (PSID and RSID files) on an emulated C64 and shows the SID chip at work: a live oscilloscope for every voice, notes, envelopes, filter, registers and a tracker log of every tick. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/sid-player/) for Linux, Windows and macOS.

- PSID and RSID tunes, also for two and three SIDs, PAL and NTSC, CIA timer speed, BASIC tunes and digis.
- Playlist: open or drop files, several songs per tune, automatic next tune.
- Oscilloscope of every voice before volume and filter, waveform, gate, sync and ring flags, pulse width and envelope.
- Filter, volume, a piano keyboard with the playing notes, the registers with every change and a spectrum.
- Tracker log: one row per call of the play routine with notes, waveform, envelope, pulse width and filter.
- Mute and solo per voice, SID model automatic, 6581 or 8580, WAV export.

![sidplayer_preview.png](documentation/sidplayer_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [SIDPlayer-1.0.0-x64-setup.exe](binaries/SIDPlayer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "SID Player" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [SIDPlayer-1.0.0-x64-portable.zip](binaries/SIDPlayer-1.0.0-x64-portable.zip) | Unpack anywhere and start `sidplayer.exe`. Settings are kept in `SIDPlayer-Data` next to it as long as `portable.txt` is there. |
| Linux | [SIDPlayer-1.0.0-x86_64.AppImage](binaries/SIDPlayer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x SIDPlayer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `SIDPlayer-1.0.0-x86_64.flatpak` | Run `flatpak install --user SIDPlayer-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.SIDPlayer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `SIDPlayer-1.0.0-macos-arm64.zip` | Unpack and move "SID Player" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## C64 ROMs
The program runs a C64, and a C64 needs its system ROMs (KERNAL, BASIC and character ROM; the C64 Emulator also uses the DOS ROM of the 1541 drive). The original Commodore ROMs are not included, as they are still under copyright. Without them the program uses the free [MEGA65 Open ROMs](https://github.com/MEGA65/open-roms), which come with it: they run most programs, but their BASIC is incomplete.

To use the original ROMs, do one of these:
- **C64 ROMs…** (File menu of the C64 Emulator and the SID Tracker, Program menu of the C64 Assembler, sidebar of the SID Player): choose the ROM files once; the choice is kept.
- Put them into the folder `data/roms` next to the program (Windows), or into `sources/shared/roms` before building: then they are part of every package you build.
- Install [VICE](https://vice-emu.sourceforge.io): its ROM folders are found automatically.

Common file names are recognised, such as `kernal-901227-03.bin`, `basic-901226-01.bin`, `chargen-901225-01.bin` and `dos1541-325302-01+901229-05.bin`, and the names VICE uses (`kernal`, `basic`, `chargen`, `dos1541`, `d1541II`). The status line shows which ROMs are in use.

# Usage
Keys: `Space` play/pause, `←` `→` song, `↑` `↓` tune, `1`…`9` mute a voice, `0` all voices on.

The demo tune "Blue Circuit" comes with the program; its source is in `sources/source/`.

![sidplayer_light.png](documentation/sidplayer_light.png)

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
./build/sidplayer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_SIDPlayer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`); the MEGA65 Open ROMs (LGPL 3, in `sources/shared/roms`).
