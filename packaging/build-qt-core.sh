#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build the replacement from the pinned source without using an installed Qt SDK.
set -euo pipefail

if [[ $# != 2 || $(uname -s) != Linux ]]; then
    echo "usage on Linux: $0 <source archive directory> <new build directory>" >&2
    exit 2
fi
pins=$(dirname "$0")/qt-sources.sha256
line=$(grep -E '^[0-9a-f]{64}  qtbase-everywhere-src-[0-9.]+\.tar\.xz$' "$pins")
[[ $line != *$'\n'* ]] || exit 1
archive=${line#*  }
(cd "$1" && sha256sum --check --strict - <<<"$line")
mkdir "$2"
tar -xJf "$1/$archive" -C "$2" --no-same-owner
unset Qt6_DIR Qt6_ROOT CMAKE_PREFIX_PATH QTDIR
cmake -S "$2/${archive%.tar.xz}" -B "$2/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF \
    -DFEATURE_glib=ON -DFEATURE_icu=OFF -DFEATURE_gui=OFF -DFEATURE_widgets=OFF \
    -DFEATURE_relocatable=ON
cmake --build "$2/build" --target Core --parallel 4
sha256sum "$2/build/lib/libQt6Core.so.6"
