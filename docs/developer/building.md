<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Building

What the build of Starbench needs, its options, its targets, and how the programs and the tests run
from the build folder. The short way to a program you can use is in
[Getting started](../getting-started.md#building-from-source); how a package is made is in
[Packaging](packaging.md).

## Quick start

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

This builds everything in `build/dev`, with debug information and without optimisation. A build inside
the source folder itself is refused.

## Tools

- CMake 3.24 or newer, and a compiler for C and C++20.
- Ninja for the presets `dev`, `release` and the two for Windows from Linux.
- git and network access, for every library that is not installed: the configuration downloads it.
- pkg-config, to find an installed libXISF and LibRaw. Without it the two are built from source.
- For the graphical program an installed Qt 6.4 or newer with Core, Gui, Widgets and Network, with Test
  for its tests and the Linguist tools for its translations. Qt is never downloaded. It comes from the
  system's packages (`qt6-base-dev`, `qt6-tools-dev` and `qt6-l10n-tools` on Debian and Ubuntu) or
  from the Qt installer, with `CMAKE_PREFIX_PATH` pointing at it.
- For the Python interface Python 3.10 or newer with its development files.

If Qt or Python is missing, the configuration stops and names the option that leaves the part out.

## Presets

`CMakePresets.json` has these presets. Each builds in `build/<preset>`.

| Preset | Build type | Generator | Particular |
|---|---|---|---|
| `dev` | Debug | Ninja | |
| `release` | Release | Ninja | |
| `ci` | RelWithDebInfo | the default of the system | warnings are errors |
| `windows-mingw` | Release | Ninja | Windows programs made on Linux, without the Python interface |
| `windows-mingw-package` | Release | Ninja | the package of those, see [Packaging](packaging.md#windows-build-with-mingw) |

All five serve `cmake --preset` and `cmake --build --preset`. `ctest --preset` knows the first
three. Without a preset and without `CMAKE_BUILD_TYPE` the build type is Release, if the generator
has only one configuration.

An option is added to the preset on the command line, for example
`cmake --preset dev -DSTARBENCH_WITH_TIFF=OFF`.

## Options

### Parts of the build

| Option | Default | Effect |
|---|---|---|
| `STARBENCH_BUILD_TESTS` | `ON` | builds the tests |
| `STARBENCH_WERROR` | `OFF` | makes compiler warnings errors |
| `STARBENCH_WITH_XISF` | `ON` | XISF files, and with them projects |
| `STARBENCH_WITH_TIFF` | `ON` | TIFF files |
| `STARBENCH_WITH_RAW` | `ON` | reading the raw files of cameras |
| `STARBENCH_WITH_VULKAN` | `ON`, on macOS `OFF` | GPU support |
| `STARBENCH_WITH_PYTHON` | `ON` | the Python interface |
| `STARBENCH_WITH_APP` | `ON` | the graphical program |
| `STARBENCH_WITH_TRANSLATIONS` | `ON` | the translations of the graphical program; without them its own texts are English only |

FITS files, and the export as PNG and JPEG, are always built in.

### Libraries

An installed library is used when it is new enough. Otherwise a pinned release is downloaded and built
with the project. Each option in the table is `OFF` by default; `ON` takes the pinned release even
when the library is installed.

| Library | Used from version | Pinned release | Option |
|---|---|---|---|
| libXISF | 0.2.17 | 0.2.17 | `STARBENCH_FETCH_XISF` |
| libtiff | 4.5.0 | 4.7.2 | `STARBENCH_FETCH_TIFF` |
| LibRaw | 0.21.0 | 0.22.3 | `STARBENCH_FETCH_RAW` |
| libpng | 1.6.0 | 1.6.59 | `STARBENCH_FETCH_PNG` |
| libjpeg-turbo | any | 3.2.1 | `STARBENCH_FETCH_JPEG` |
| zlib | any | 1.3.2 | `STARBENCH_FETCH_ZLIB` |
| zstd | any | 1.6.0 | `STARBENCH_FETCH_ZSTD` |
| Vulkan headers | 1.3.272 | 1.4.341 | `STARBENCH_FETCH_VULKAN_HEADERS` |
| volk | 335 | 1.4.341.0 of the Vulkan SDK | `STARBENCH_FETCH_VOLK` |
| glslang | 14.0.0 | 16.2.0 | `STARBENCH_FETCH_GLSLANG` |
| pybind11 | 3.0.0 | 3.1.0 | `STARBENCH_FETCH_PYBIND11` |

- Every library has its file in `cmake/`, such as `cmake/StarbenchTiff.cmake`, which gives the reason
  for the minimum.
- zlib is needed without the image formats too: the star catalogue reads compressed files with it.
- An installed libjpeg that is not libjpeg-turbo is not taken.
- The source of volk is always compiled with the project, also from an installed volk. The programs do
  not link the Vulkan loader; volk opens it when they run.
- After a download the configuration compares the commit of the tag with the one written in the build
  file and stops when they differ (`starbench_verify_fetched_commit` in `cmake/StarbenchFetch.cmake`).
- `FETCHCONTENT_SOURCE_DIR_<NAME>` of CMake takes a source folder of yours instead of a download.
  Nothing is compared then.
- With the Python interface, the engine goes into a shared module. On Linux an installed static zstd,
  glslang or LibRaw that cannot be linked into one is not taken, and the library is built from source
  (`cmake/StarbenchSharedLink.cmake`).

The tests use Catch2 3, an installed one or the release 3.16.1. For the Khronos validation layer and
the Python packages of the tests see [Testing](testing.md#what-a-test-run-needs).

### Python

`-DPython_EXECUTABLE=<path>` chooses the interpreter the module is built for.

The package `starbench` lies in `python/starbench`. Its extension module `starbench._engine` is compiled
from `python/src` with pybind11 and links the engine statically.

- The engine and the libraries built with it are compiled as position-independent code, because they end
  up in a shared module (`CMakeLists.txt`).
- Where the linker can, the module keeps the symbols of the static libraries to itself
  (`--exclude-libs`, `python/CMakeLists.txt`).
- A new process needs no code here: `python/starbench/_processes.py` makes the functions from the
  declarations. `python/tests/test_processes.py` checks that the code of the package names no process, and
  that no parameter has the name of an argument of these functions.
- The rules for ownership, lifetimes, locks and threads stand at the top of `python/src/module.cpp`. They
  also say how an image and its NumPy views share a buffer, and what a process does with it.

### Packages and installation

| Option | Default | Effect |
|---|---|---|
| `STARBENCH_PACKAGE` | `OFF` | makes the package for users, see [Packaging](packaging.md#packages) |
| `STARBENCH_PACKAGE_ANY_QT` | `OFF` | lets a package carry another Qt release than its notices are for |
| `STARBENCH_PACKAGE_SOURCE`, `STARBENCH_PACKAGE_THIRD_PARTY_SOURCE`, `STARBENCH_PACKAGE_QT_SOURCE` | empty | where the sources of the package are, for its notices |
| `STARBENCH_DEB` | `OFF` | makes a Debian package, see [Packaging](packaging.md#debian-package) |
| `STARBENCH_DEB_MAINTAINER` | empty | the maintainer the Debian package names; required for it |
| `STARBENCH_DEB_RELEASE` | `1` | the release number of the Debian package |
| `STARBENCH_REPOSITORY_URL` | the address of the repository | the address that the notices of a package and the Debian package name |
| `STARBENCH_MACOS_BUNDLE_IDENTIFIER` | `org.starbench-astro.starbench` | the identifier of the bundle on macOS |
| `STARBENCH_MINGW_QT` | empty | the Qt for Windows of a build with MinGW |

`STARBENCH_PACKAGE` and `STARBENCH_DEB` exclude each other. Most options for a package and for the
Debian package exist only when the respective one is made.

## Compiler settings

- Warnings are set in `cmake/StarbenchWarnings.cmake`, for the targets of Starbench only. Code of
  libraries is compiled without them.
- `cmake/StarbenchFloatingPoint.cmake` keeps the compiler from fusing a multiplication and an
  addition (`-ffp-contract=off`, `/fp:precise`). Many GPU kernels repeat the double-precision
  operations of the CPU, and tests compare the two bit for bit. The other kernels are compared
  within the tolerance that their process declares.
- Some files of the engine are compiled for AVX2, AVX-512 or the SHA instructions as well. The engine
  chooses among them when it runs, by what the processor has.

## Targets

`cmake --build <build folder> --target <target>` builds one of them.

| Target | What it is |
|---|---|
| `starbench_engine` | the engine, a static library |
| `starbench-cli` | the command line program |
| `starbench_app_core` | the graphical program without its `main`, which the tests link too |
| `starbench` | the graphical program |
| `starbench_python`, `starbench_python_files` | the Python module and the files beside it |
| `starbench_tests` | the tests of the engine |
| `starbench_app_tests` | the tests of the graphical program |
| `frame_memory_tests` | the tests of the memory that work on frames takes, on Linux |
| `engine_benchmark`, `starbench_app_tour` | measurements and pictures for review, see [Testing](testing.md#benchmarks-and-the-tour) |
| `update_documentation` | writes the generated blocks of this documentation, see [Writing the documentation](documentation.md#generated-blocks) |
| `update_translations` | brings the translation file up to date, see [Translations](translations.md) |
| `starbench_third_party_sources` | the archive of library sources of a package |

`tests/CMakeLists.txt` defines more programs, which make images for the tests of the command line, play
an outside program, or compare results.

## Running from the build folder

Nothing has to be installed.

```sh
build/dev/cli/starbench-cli --version
build/dev/app/starbench
PYTHONPATH=build/dev/python python3 -c "import starbench"
```

On macOS the graphical program is `Starbench.app` in the same folder. The Python interface runs from
the build folder only: no install rule covers it.

A program from the build folder uses the settings and folders of the installed one. How to keep them
apart, and how to run the tests, is in [Testing](testing.md#running-the-tests).

## Files

| File | What it holds |
|---|---|
| `CMakeLists.txt` | the version, the options, the order of the parts |
| `CMakePresets.json` | the presets |
| `cmake/` | one file for each library and for each subject of the build |
| `engine/CMakeLists.txt`, `cli/CMakeLists.txt`, `app/CMakeLists.txt`, `python/CMakeLists.txt` | the parts |
| `tests/CMakeLists.txt`, `app/tests/CMakeLists.txt`, `python/tests/CMakeLists.txt` | their tests |

## See also

- [Packaging](packaging.md)
- [Testing](testing.md)
- [Getting started](../getting-started.md)
