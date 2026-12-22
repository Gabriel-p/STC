#!/bin/bash
# Optional local build tools for the Ubuntu 24.04 x86-64 reference desktop.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p .local/{deb,root}
cd .local/deb
packages=(libjsoncpp25 librhash0 cmake cmake-data ninja-build libgtk-3-dev
    libatk1.0-dev libglib2.0-dev libcairo2-dev libpango1.0-dev libgdk-pixbuf-2.0-dev
    libharfbuzz-dev libfreetype-dev libpng-dev libx11-dev x11proto-dev
    libfontconfig-dev libfribidi-dev libpixman-1-dev libwayland-dev libxkbcommon-dev)
if [[ ${1:-} == --wayland-test ]]; then
    packages+=(weston libweston-13-0)
fi
apt-get download "${packages[@]}"
for package in *.deb; do dpkg-deb -x "$package" ../root; done
