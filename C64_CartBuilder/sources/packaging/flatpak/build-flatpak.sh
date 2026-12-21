#!/bin/sh
# Builds C64 Cartridge Builder as a Flatpak, installs it for the current user and writes dist/CartBuilder-<version>-x86_64.flatpak.
# Needs flatpak and flatpak-builder (Debian/Ubuntu: sudo apt install flatpak flatpak-builder).
# The first run downloads the freedesktop runtime and SDK 25.08 from Flathub (about 1 GB).
set -e
cd "$(dirname "$0")/../.."
APP=io.github.wagiminator.CartBuilder
VER=$(sed -n 's/^project(cartbuilder VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user -y --noninteractive flathub org.freedesktop.Platform//25.08 org.freedesktop.Sdk//25.08
flatpak-builder --user --install --force-clean --repo=.flatpak-repo .flatpak-builder/build packaging/flatpak/$APP.yml
mkdir -p dist
flatpak build-bundle .flatpak-repo dist/CartBuilder-$VER-x86_64.flatpak $APP --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo
echo
echo "Installed: start it from the menu or with: flatpak run $APP"
echo "Bundle for other computers: dist/CartBuilder-$VER-x86_64.flatpak (flatpak install --user <file>)"
