# C64 Cartridge Builder
C64 Cartridge Builder puts one or more C64 programs on a Magic Desk cartridge, such as the 64k/256k and the 512k cartridge of the [C64 Collection](https://github.com/wagiminator/C64-Collection). Several programs get a selection menu; a single program starts right away. The result is a BIN file for the EPROM and a CRT file for emulators. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/cart-builder/) for Linux, Windows and macOS.

- Up to 8 menus with up to 62 programs each, selected with F1…F8 or RETURN; a program in several menus is stored once.
- PRG and P00 files, names up to 31 characters, start address for machine code that does not start at its load address.
- Menu title, colours, spacing and a preview of the menu in the C64 font.
- EPROM sizes from 64 KB to 1 MB, fill level and layout of the banks.
- BIN for the EPROM programmer and CRT for emulators; the project as a file.

![cartbuilder_preview.png](documentation/cartbuilder_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [CartBuilder-1.0.0-x64-setup.exe](binaries/CartBuilder-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "C64 Cartridge Builder" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [CartBuilder-1.0.0-x64-portable.zip](binaries/CartBuilder-1.0.0-x64-portable.zip) | Unpack anywhere and start `cartbuilder.exe`. Settings are kept in `CartBuilder-Data` next to it as long as `portable.txt` is there. |
| Linux | [CartBuilder-1.0.0-x86_64.AppImage](binaries/CartBuilder-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x CartBuilder-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `CartBuilder-1.0.0-x86_64.flatpak` | Run `flatpak install --user CartBuilder-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.CartBuilder`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `CartBuilder-1.0.0-macos-arm64.zip` | Unpack and move "C64 Cartridge Builder" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Drop programs on a menu to add them there, drag entries by their handle to reorder them or to move them to another menu. The menu program is the one of the Magic Desk Cartridge Generator by Žarko Živanov (GPL v3) with the single program variant by Feandreu; its sources are in `sources/source/`.

![cartbuilder_light.png](documentation/cartbuilder_light.png)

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
./build/cartbuilder
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_CartBuilder`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`); the menu programs of the Magic Desk Cartridge Generator by Žarko Živanov (GPL 3, in `sources/source`).
