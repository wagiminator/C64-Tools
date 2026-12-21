# C64 Disk Transfer
C64 Disk Transfer reads a floppy disk in a 1541 or 1541-II into a D64 image, writes D64 images back to disks, formats disks and shows directories, with the DiskBuddy64, DiskMaster64 or DumpMaster64 adapter of the [C64 Collection](https://github.com/wagiminator/C64-Collection). This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/d64-transfer/) for Linux, Windows and macOS.

- Read disks into D64 images, with error info for unreadable sectors, optionally only the sectors marked as used.
- Write D64 images to disks with verify, format disks with 35 or 40 tracks, show the directory of the disk in the drive.
- Disk map of every sector of the transfer, log, stop after the current track.
- Firmware update of the adapters: DiskBuddy64 and DumpMaster64 over UPDI, DiskMaster64 over its USB bootloader.
- A demo mode shows everything without hardware.

![d64transfer_preview.png](documentation/d64transfer_preview.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [D64Transfer-1.0.0-x64-setup.exe](binaries/D64Transfer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "C64 Disk Transfer" to the start menu folder "C64-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [D64Transfer-1.0.0-x64-portable.zip](binaries/D64Transfer-1.0.0-x64-portable.zip) | Unpack anywhere and start `d64transfer.exe`. Settings are kept in `D64Transfer-Data` next to it as long as `portable.txt` is there. |
| Linux | [D64Transfer-1.0.0-x86_64.AppImage](binaries/D64Transfer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x D64Transfer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `D64Transfer-1.0.0-x86_64.flatpak` | Run `flatpak install --user D64Transfer-1.0.0-x86_64.flatpak`, then start it from the menu or with `flatpak run io.github.wagiminator.D64Transfer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `D64Transfer-1.0.0-macos-arm64.zip` | Unpack and move "C64 Disk Transfer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## Hardware and drivers
The adapters are serial devices (CH340 or CDC). Set the switch of DiskBuddy64 and DumpMaster64 to UART.

- **Windows:** the CH340 driver comes with Windows 10/11 or from the manufacturer (WCH).
- **Linux:** your user must be in the group `dialout` (Debian, Ubuntu) or `uucp` (Arch): `sudo usermod -aG dialout $USER`, then log in again. For the firmware update of the DiskMaster64 copy the udev rule [`60-d64transfer.rules`](sources/packaging/linux/60-d64transfer.rules) to `/etc/udev/rules.d/` and reload with `sudo udevadm control --reload && sudo udevadm trigger` (also needed for the AppImage and the Flatpak).
- **macOS:** needs nothing.

# Usage
Plug in the adapter and connect the drive; the adapter is found automatically. Reading and writing take about a minute per disk; the drive gets a fast loader uploaded before every transfer.

![d64transfer_light.png](documentation/d64transfer_light.png)

Common to all C64-Tools:
- View › Theme switches between the light and the dark theme or follows the system; View › Text size makes everything larger or smaller; `F11` switches to full screen.
- Settings, window size and recent folders are kept between runs (Windows: `%APPDATA%\wagiminator`, Linux: `~/.local/share/wagiminator`, macOS: `~/Library/Application Support/wagiminator`).
- Help › Quick guide (`F1`) explains the tool inside the program; Help › Browser version opens the browser tool.

# Building from Source
The sources are in [sources](sources/): C++17 with [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui) and [libusb](https://libusb.info). CMake fetches SDL3 and libusb from GitHub if they are not installed (on Linux the system libusb is used).

```
cd sources
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/d64transfer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libusb-1.0-0-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `C64_D64Transfer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), libusb (LGPL 2.1, shipped as a separate library), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
