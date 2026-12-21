<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Building

This page holds text moved from the former documentation and is not rewritten yet.

## Options of the build

<!-- MOVED FROM README.md 190-230 -->

FITS support is always built in. XISF, TIFF and camera raw support are built by default. Their
libraries (libXISF, libtiff, LibRaw, zlib and zstd) are used when they are installed; otherwise they
are downloaded at configure time, which needs git and network access, and built with the project. To
leave a format out, set `STARBENCH_WITH_XISF`, `STARBENCH_WITH_TIFF` or `STARBENCH_WITH_RAW` to
`OFF`, for example `cmake --preset dev -DSTARBENCH_WITH_TIFF=OFF`. The options
`STARBENCH_FETCH_XISF`, `STARBENCH_FETCH_TIFF`, `STARBENCH_FETCH_RAW`, `STARBENCH_FETCH_ZLIB` and
`STARBENCH_FETCH_ZSTD` (all `OFF` by default) build the respective library from source even when it
is installed. zlib is needed without those formats too: the star catalogue undoes the gzip of the
files of Gaia DR3 with it.
Exporting PNG and JPEG files is always built, with libpng (1.6 or newer) and libjpeg-turbo, used
when installed and otherwise downloaded in the same way; `STARBENCH_FETCH_PNG` and
`STARBENCH_FETCH_JPEG` build them from source even when they are installed. An installed libjpeg
that is not libjpeg-turbo is not taken.

GPU support is built by default except on macOS; `STARBENCH_WITH_VULKAN=OFF` leaves it out. It
needs the Vulkan headers (1.3.272 or newer) and glslang (14.0.0 or newer), which are used when
installed and otherwise downloaded and built like the format libraries, and volk, whose source is
always compiled with the project (from an installed volk or downloaded).
`STARBENCH_FETCH_VULKAN_HEADERS`, `STARBENCH_FETCH_VOLK` and `STARBENCH_FETCH_GLSLANG` force the
download. The program does not link the Vulkan loader: it runs on machines without a graphics driver
and uses the GPU where a Vulkan 1.2 driver is installed (on Linux, for example, Mesa's
`mesa-vulkan-drivers`). The tests use the Khronos validation layer when it is installed
(`vulkan-validationlayers` on Debian and Ubuntu).

The graphical program is built by default and needs an installed Qt 6 (Core, Gui and Widgets, and
Test for its tests), which is never downloaded: from the system's packages, or from the Qt
installer with `CMAKE_PREFIX_PATH` pointing at it. `STARBENCH_WITH_APP=OFF` leaves the program
out, and without Qt the configuration stops and says so. Its translations (`app/translations`)
are compiled with Qt's Linguist tools (`qt6-tools-dev` and `qt6-l10n-tools` on Debian and
Ubuntu; the Qt installer brings them); `STARBENCH_WITH_TRANSLATIONS=OFF` builds a program that
shows English only. After a change of the texts in the source, `cmake --build <folder> --target
update_translations` brings the `.ts` files up to date, and Qt Linguist or a text editor fills
in the new translations.

The Python interface is built by default; `STARBENCH_WITH_PYTHON=OFF` leaves it out, and without
Python's development files the configuration stops and says so. It uses pybind11 (3.0 or newer),
the installed one if there is one, otherwise a pinned release that is downloaded;
`STARBENCH_FETCH_PYBIND11` forces the download. A different interpreter is chosen with
`-DPython_EXECUTABLE=<path>`. The Python tests need numpy and pytest in that interpreter; without
them they are reported as skipped (with `STARBENCH_REQUIRE_PYTHON_TESTS=1` in the environment, as
in continuous integration, that is an error).
