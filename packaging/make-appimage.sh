#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Wrap the Linux CPack archive without deploying another Qt or collecting host libraries.
# Optional third argument: directory containing the three pinned sources for an offline build.
set -euo pipefail
export LC_ALL=C
if [[ $# -lt 2 || $# -gt 3 || $1 != *-linux-x86_64.tar.gz || $(uname -sm) != "Linux x86_64" ]]; then
    echo "usage: $0 starbench-VERSION-linux-x86_64.tar.gz NEW-DIRECTORY [SOURCE-DIR]" >&2
    exit 2
fi
recipe=$(cd "$(dirname "$0")/appimage" && pwd -P)
archive=$(realpath "$1")
name=$(basename "$archive" .tar.gz)
image=$(dirname "$archive")/$name.AppImage
mkdir -- "$2"
work=$(realpath "$2")
tar -xzf "$archive" -C "$work"
app=$work/$name
test -x "$app/bin/starbench"
test -x "$app/bin/starbench-cli"

id=org.starbench_astro.starbench
install -m755 "$recipe/AppRun" "$app/AppRun"
sed '/^TryExec=/d' "$app/share/applications/$id.desktop" > "$app/$id.desktop"
desktop-file-validate "$app/$id.desktop"
cp "$app/share/icons/hicolor/512x512/apps/$id.png" "$app/$id.png"
ln -s "$id.png" "$app/.DirIcon"

sources=$app/runtime-sources
mkdir "$sources"
cp "$recipe"/{sources.sha256,build-runtime.sh} "$sources/"
while read -r _ file; do
    if [[ $# == 3 ]]; then
        cp "$3/$file" "$sources/"
    else
        case "$file" in
            fuse-*) url="https://github.com/libfuse/libfuse/releases/download/${file%.tar.xz}/$file" ;;
            squashfuse-*)
                tag=${file#squashfuse-}
                url="https://codeload.github.com/vasi/squashfuse/tar.gz/refs/tags/${tag%.tar.gz}" ;;
            type2-runtime-*)
                commit=${file#type2-runtime-}
                url="https://codeload.github.com/AppImage/type2-runtime/tar.gz/${commit%.tar.gz}" ;;
            *) exit 1 ;;
        esac
        curl --disable -fsSL --proto '=https' --proto-redir '=https' --retry 3 \
            --max-time 180 "$url" -o "$sources/$file"
    fi
done < "$recipe/sources.sha256"
# Verifies all three hashes before extracting or compiling any third-party code.
build=$work/runtime-build
bash "$sources/build-runtime.sh" "$build"

terms=$app/licenses/appimage
mkdir "$terms"
cp "$recipe/README.txt" "$app/README-AppImage.txt"
cp "$build"/type2-runtime-*/LICENSE "$terms/runtime.txt"
sed -n '1,/[*]\/$/p' "$build"/type2-runtime-*/src/runtime/runtime.c >> "$terms/runtime.txt"
cp "$build"/squashfuse-*/LICENSE "$terms/squashfuse.txt"
cp "$build"/fuse-*/LGPL2.txt "$terms/LGPL-2.1.txt"
{
    grep -hi 'copyright (c)' "$build"/fuse-*/lib/*.c | sort -u
    cat "$build"/fuse-*/{LICENSE,AUTHORS}
} > "$terms/libfuse.txt"
printf '\nAppImage launcher (MIT), squashfuse (BSD) and libfuse (LGPL 2.1)\n' \
    >> "$app/THIRD-PARTY-NOTICES.txt"
cat "$recipe/README.txt" >> "$app/THIRD-PARTY-NOTICES.txt"

mksquashfs "$app" "$work/payload.sqfs" -noappend -all-root -comp gzip -processors 4 -no-progress
cat "$build/runtime" "$work/payload.sqfs" > "$work/image"
chmod 755 "$work/image"
mv -T "$work/image" "$image"
echo "Created $image"
