# C64 Tape Transfer
C64 Tape Transfer reads a cassette from the Datasette into a TAP file, writes TAP files back to tape, shows every pulse and cleans up worn recordings, with the TapeBuddy64, TapeDump64 (read only) or DumpMaster64 adapter of the [C64 Collection](https://github.com/wagiminator/C64-Collection). This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/tap-transfer/) for Linux, Windows and macOS.

- Read cassettes into TAP files (version 0 or 1) while the pulses appear on the screen.
- Write TAP files to tape.
- Pulse view with the ROM loader blocks decoded, zoom and an overview strip of the whole tape, pulse length chart and the ROM loader files on the tape.
- Optimize: removes glitches, joins pauses, sets ROM loader pulses to their ideal lengths, repairs damaged ROM loader blocks from their second copy.
- Firmware update of the adapters over UPDI.

![taptransfer_preview.png](documentation/taptransfer_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [TapTransfer-1.0.0-x64-setup.exe](binaries/TapTransfer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "C64 Tape Transfer" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [TapTransfer-1.0.0-x64-portable.zip](binaries/TapTransfer-1.0.0-x64-portable.zip) | Unpack anywhere and start `taptransfer.exe`. Settings are kept in `TapTransfer-Data` next to it as long as `portable.txt` is there. |
| Linux | [TapTransfer-1.0.0-x86_64.AppImage](binaries/TapTransfer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x TapTransfer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `TapTransfer-1.0.0-x86_64.flatpak` | Run `flatpak install --user TapTransfer-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.TapTransfer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `TapTransfer-1.0.0-macos-arm64.zip` | Unpack and move "C64 Tape Transfer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## Hardware and drivers
The adapters are serial devices (CH340 or CDC). Set the switch of the adapter to UART.

- **Windows:** the CH340 driver comes with Windows 10/11 or from the manufacturer (WCH).
- **Linux:** your user must be in the group `dialout` (Debian, Ubuntu) or `uucp` (Arch): `sudo usermod -aG dialout $USER`, then log in again.
- **macOS:** needs nothing.

# Usage
Reading: rewind the cassette, click Read tape and press PLAY within 10 seconds; reading ends with STOP, at the end of the tape or after 25 seconds without signal. Writing: click Write to tape and press RECORD and PLAY within 10 seconds. For format-aware cleaning of turbo tapes use TAPClean.

![taptransfer_light.png](documentation/taptransfer_light.png)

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
./build/taptransfer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_TapTransfer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
