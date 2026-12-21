# C64 Pixel Studio
C64 Pixel Studio draws graphics for the C64: sprites, sprite objects made of several sprites and animation frames, character sets, tiles and game levels built from them, and multicolour bitmaps. Pictures can be converted to C64 graphics. Everything is saved in C64 formats for your programs. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/pixel-studio/) for Linux, Windows and macOS.

- Sprites in hires and multicolour, with pen, line, rectangle, oval, fill and colour pick; flip, shift, invert, copy and paste (characters also rotate).
- Objects of several sprites (also expanded) with animation frames and a preview that plays them.
- Character sets with per-character colours, tiles from characters and levels from tiles with a large map editor.
- Multicolour bitmaps (Koala layout) with the colour rules of the C64, and a converter for PNG, JPEG, GIF, BMP and other pictures with dithering.
- Import and export: raw data, SpritePad (SPD), Koala, Art Studio, maps, assembler source; the project as one JSON file (same format as the browser version).
- Undo and redo, autosave of the project between sessions.

![pixelstudio_preview.png](documentation/pixelstudio_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [PixelStudio-1.0.0-x64-setup.exe](binaries/PixelStudio-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "C64 Pixel Studio" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [PixelStudio-1.0.0-x64-portable.zip](binaries/PixelStudio-1.0.0-x64-portable.zip) | Unpack anywhere and start `pixelstudio.exe`. Settings are kept in `PixelStudio-Data` next to it as long as `portable.txt` is there. |
| Linux | [PixelStudio-1.0.0-x86_64.AppImage](binaries/PixelStudio-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x PixelStudio-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `PixelStudio-1.0.0-x86_64.flatpak` | Run `flatpak install --user PixelStudio-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.PixelStudio`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `PixelStudio-1.0.0-macos-arm64.zip` | Unpack and move "C64 Pixel Studio" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
The modes are in the toolbar: Sprites, Objects, Characters, Tiles, Level and Bitmap. Left and right mouse button draw with two colours; `Alt` picks a colour from the picture. The character ROM of the C64 is taken from the original ROM file when it is found (see the C64 Emulator), otherwise from the free Open ROMs.

![pixelstudio_map.png](documentation/pixelstudio_map.png)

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
./build/pixelstudio
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_PixelStudio`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
