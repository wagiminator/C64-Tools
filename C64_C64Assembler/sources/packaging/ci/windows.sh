#!/bin/sh
# CI (and local) build for Windows with MinGW-w64: dist/C64Assembler-<ver>-x64-setup.exe and dist/C64Assembler-<ver>-x64-portable.zip
# On Windows: run in an MSYS2 UCRT64 shell (packages mingw-w64-ucrt-x86_64-gcc, -cmake, -ninja, zip) with NSIS installed.
# On Linux (cross build): TOOLCHAIN=<mingw toolchain file> sh packaging/ci/windows.sh (needs mingw-w64, nsis, zip).
set -e
cd "$(dirname "$0")/../.."
VER=$(sed -n 's/^project(c64assembler VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
B=build-windows
if [ -n "$TOOLCHAIN" ]; then
  cmake -S . -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN"
  STRIP=x86_64-w64-mingw32-strip
else
  cmake -S . -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release
  STRIP=strip
fi
cmake --build $B
rm -rf dist/windows && mkdir -p dist/windows
$STRIP -o dist/windows/c64assembler.exe $B/c64assembler.exe
cp -r $B/data dist/windows/
if [ -f dist/windows/libusb-1.0.dll ]; then $STRIP dist/windows/libusb-1.0.dll; fi
# makensis from MSYS2 or a Windows NSIS installation
MAKENSIS=$(command -v makensis || echo "/c/Program Files (x86)/NSIS/makensis.exe")
(cd packaging/windows && "$MAKENSIS" -V2 -DSRC=../../dist/windows -DOUT=../../dist/C64Assembler-$VER-x64-setup.exe installer.nsi)
PORT=C64Assembler-$VER-x64-portable
rm -rf "dist/$PORT" "dist/$PORT.zip" && mkdir -p "dist/$PORT"
cp -r dist/windows/* "dist/$PORT/"
printf 'Settings are kept in the folder C64Assembler-Data next to the program while this file is here.\r\n' > "dist/$PORT/portable.txt"
(cd dist && zip -qr "$PORT.zip" "$PORT")
rm -rf "dist/$PORT" dist/windows
ls -la dist
