#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build the Type 2 launcher from the archives beside this script, without network or root.
# Usage: bash build-runtime.sh NEW-DIRECTORY
set -euo pipefail
export LC_ALL=C
if [[ $# != 1 || $(realpath -m "$1") == *[[:space:]]* ]]; then
    echo "usage: $0 NEW-DIRECTORY (build path without whitespace)" >&2
    exit 2
fi
source_dir=$(cd "$(dirname "$0")" && pwd -P)
(cd "$source_dir" && sha256sum --strict -c sources.sha256)
mkdir -- "$1"
cd "$1"
build=$PWD
while read -r _ archive; do
    tar -xf "$source_dir/$archive"
done < "$source_dir/sources.sha256"
runtime=$(realpath type2-runtime-*)
version=$(basename "$runtime" | cut -d- -f3)
prefix=$build/prefix
# Use the upstream patch for finding the host's fusermount helper, never install a helper.
export CFLAGS="-Os -ffunction-sections -fdata-sections -ffile-prefix-map=$build=."
(
    cd fuse-*
    patch -p1 < "$runtime/patches/libfuse/mount.c.diff"
    sed -i '1i /* Modified for Starbench on 2026-12-21: use AppImage FUSERMOUNT_PROG. */' lib/mount.c
    meson setup build --prefix="$prefix" --libdir=lib --default-library=static \
        -Dutils=false -Dexamples=false -Dtests=false -Duseroot=false \
        -Ddisable-libc-symbol-version=true
    ninja -C build -j4 install
)
(
    cd squashfuse-*
    export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
    ./autogen.sh
    ./configure --disable-shared --enable-static --without-xz --without-lzo \
        --without-lz4 --without-zstd --prefix="$prefix"
    make -j4 libsquashfuse.la libsquashfuse_ll.la
    mkdir -p "$prefix/include/squashfuse"
    cp ./*.h "$prefix/include/squashfuse/"
    cp .libs/libsquashfuse{,_ll}.a "$prefix/lib/"
)
# Only glibc and zlib come from the host. Omit the upstream static build's musl/zstd credits.
cd "$runtime/src/runtime"
sed -i '/  \* musl libc,/,+1d; /  \* libzstd,/,+1d' runtime.c
read -ra flags <<< "$CFLAGS"
gcc "${flags[@]}" -std=gnu99 -D_FILE_OFFSET_BITS=64 -DGIT_COMMIT="\"$version\"" \
    -I"$prefix/include" -I"$prefix/include/fuse3" -T data_sections.ld \
    -fPIE -pie -Wl,--gc-sections -Wl,-z,relro,-z,now -s runtime.c \
    "$prefix/lib/libsquashfuse_ll.a" "$prefix/lib/libsquashfuse.a" "$prefix/lib/libfuse3.a" \
    -lz -pthread -ldl -o "$build/runtime"
# The AppImage magic is in the ELF padding. Write it after stripping, as upstream does.
printf 'AI\002' | dd of="$build/runtime" bs=1 seek=8 conv=notrunc status=none
test "$("$build/runtime" --appimage-offset)" = "$(stat -c %s "$build/runtime")"
if readelf -d "$build/runtime" | grep NEEDED | grep -Ev '\[(libc\.so\.6|libz\.so\.1)\]'; then
    echo "Unexpected dependency of the AppImage runtime" >&2
    exit 1
fi
