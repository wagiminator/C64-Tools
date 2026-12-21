#!/bin/sh
# CI (and local) build for Linux: dist/C64Assembler-<ver>-x86_64.AppImage and dist/C64Assembler-<ver>-x86_64.flatpak
# Run from anywhere. Needs cmake, ninja, a C++17 compiler, the SDL3 build headers (see the README)
# and an internet connection for linuxdeploy; the Flatpak part needs flatpak and flatpak-builder (skipped with NO_FLATPAK=1).
set -e
cd "$(dirname "$0")/../.."
VER=$(sed -n 's/^project(c64assembler VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
rm -rf build/AppDir
DESTDIR="$PWD/build/AppDir" cmake --install build --strip
# the PNG becomes the icon of the AppImage (with the SVG next to it, linuxdeploy takes the SVG and .DirIcon stays empty)
rm -rf build/AppDir/usr/share/icons/hicolor/scalable
LD=build/linuxdeploy-x86_64.AppImage
[ -f "$LD" ] || { curl -fL -o "$LD" https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage; chmod +x "$LD"; }
mkdir -p dist
rm -f dist/C64Assembler-*.AppImage
(cd build && APPIMAGE_EXTRACT_AND_RUN=1 LDAI_OUTPUT="../dist/C64Assembler-$VER-x86_64.AppImage" ARCH=x86_64 \
  ./linuxdeploy-x86_64.AppImage --appdir AppDir --output appimage \
  --desktop-file AppDir/usr/share/applications/io.github.wagiminator.C64Assembler.desktop --icon-file AppDir/usr/share/icons/hicolor/256x256/apps/io.github.wagiminator.C64Assembler.png)
if [ -z "$NO_FLATPAK" ]; then sh packaging/flatpak/build-flatpak.sh; fi
ls -la dist
