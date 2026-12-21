# C64 Disk Viewer
C64 Disk Viewer turns a Commodore 64 disk image (.d64) into a picture of the floppy: every ring is a track, every segment a sector and every stripe a bit. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/d64-viewer/) for Linux, Windows and macOS.

- Files, BAM and directory, free sectors (with the data left there), read errors from the error info and extra tracks in their own colours.
- The directory in the C64 font; a click on a file highlights its sectors.
- Images with 35, 40 and 42 tracks, with or without error info, SpeedDOS and DolphinDOS BAM.
- Zoom and pan, the picture as PNG in several sizes, also with a transparent background.

![d64viewer_preview.png](documentation/d64viewer_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [D64Viewer-1.0.0-x64-setup.exe](binaries/D64Viewer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "C64 Disk Viewer" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [D64Viewer-1.0.0-x64-portable.zip](binaries/D64Viewer-1.0.0-x64-portable.zip) | Unpack anywhere and start `d64viewer.exe`. Settings are kept in `D64Viewer-Data` next to it as long as `portable.txt` is there. |
| Linux | [D64Viewer-1.0.0-x86_64.AppImage](binaries/D64Viewer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x D64Viewer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `D64Viewer-1.0.0-x86_64.flatpak` | Run `flatpak install --user D64Viewer-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.D64Viewer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `D64Viewer-1.0.0-macos-arm64.zip` | Unpack and move "C64 Disk Viewer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Open or drop a D64 file. The wheel zooms, dragging moves, a double click fits the picture.

![d64viewer_light.png](documentation/d64viewer_light.png)

Common to all C64-Tools:
- View › Theme switches between the light and the dark theme or follows the system; View › Text size makes everything larger or smaller; `F11` switches to full screen.
- Settings, window size and recent folders are kept between runs (Windows: `%APPDATA%\wagiminator`, Linux: `~/.local/share/wagiminator`, macOS: `~/Library/Application Support/wagiminator`).
- Help › Quick guide (`F1`) explains the tool inside the program; Help › Browser version opens the browser tool.

# Building from Source
The sources are in [sources](sources/): C++17 with [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [Blend2D](https://blend2d.com). CMake fetches SDL3, Blend2D from GitHub if they are not installed.

```
cd sources
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/d64viewer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_D64Viewer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), Blend2D (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
