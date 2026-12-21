# C64 Packer
C64 Packer makes C64 programs smaller. The packed program starts with RUN like before, unpacks itself and starts the original. Exomizer packs smallest, TSCrunch unpacks fastest. Programs can also go on a tape image with a fast loader. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/c64-packer/) for Linux, Windows and macOS.

- Two formats: Exomizer (smallest) and TSCrunch (fastest), compared side by side with size and unpacking time.
- Self-extracting programs with a BASIC line, for BASIC and machine code programs, reaching up to $FBFF (also under the ROMs).
- Every packed program is unpacked once on an emulated 6502 before it can be saved, to check it.
- Memory map of the unpacking, raw packed data for your own unpacker (forward and backward variants), the unpacker sources.
- Tape image (TAP) with a fast loader that starts by itself after LOAD.

![c64packer_preview.png](documentation/c64packer_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [C64Packer-1.0.0-x64-setup.exe](binaries/C64Packer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "C64 Packer" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [C64Packer-1.0.0-x64-portable.zip](binaries/C64Packer-1.0.0-x64-portable.zip) | Unpack anywhere and start `c64packer.exe`. Settings are kept in `C64Packer-Data` next to it as long as `portable.txt` is there. |
| Linux | [C64Packer-1.0.0-x86_64.AppImage](binaries/C64Packer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x C64Packer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `C64Packer-1.0.0-x86_64.flatpak` | Run `flatpak install --user C64Packer-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.C64Packer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `C64Packer-1.0.0-macos-arm64.zip` | Unpack and move "C64 Packer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Open or drop a PRG (or P00) file, choose the format, then save the packed program, the raw data or the tape image. The unpacker sources (64tass) are in `sources/asm/`.

![c64packer_tscrunch.png](documentation/c64packer_tscrunch.png)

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
./build/c64packer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_C64Packer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`); the TSCrunch unpacker by Antonio Savona (Apache 2.0, see `sources/LICENSE-tscrunch.txt`); Exomizer is a format by Magnus Lind, its packer and unpacker here are written for this program.
