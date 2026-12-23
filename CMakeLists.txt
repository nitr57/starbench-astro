# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.24)

# Refuse in-source builds before project() writes anything into the source tree.
file(REAL_PATH "${CMAKE_SOURCE_DIR}" _starbench_source_dir)
file(REAL_PATH "${CMAKE_BINARY_DIR}" _starbench_binary_dir)
if(_starbench_source_dir STREQUAL _starbench_binary_dir)
    message(FATAL_ERROR
        "In-source builds are not supported. Use a separate build directory, "
        "for example with 'cmake --preset dev'. Remove CMakeCache.txt and CMakeFiles/ "
        "from the source directory before trying again.")
endif()

# Without a build type, single-configuration generators compile without optimisation, and the
# program then takes several times as long for everything. A plain 'cmake -S . -B <folder>'
# therefore gives an optimised build; the presets and -DCMAKE_BUILD_TYPE=... choose another.
get_property(_starbench_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _starbench_multi_config AND NOT CMAKE_BUILD_TYPE)
    message(STATUS "No build type given: building Release (optimised)")
    set(CMAKE_BUILD_TYPE Release CACHE STRING
        "Build type: Debug, Release, RelWithDebInfo or MinSizeRel" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

# C is needed for the dependencies that are built from source when they are not installed.
project(starbench VERSION 0.2.1 LANGUAGES C CXX)
# The copyright line of the programs, as the About window, `starbench-cli licences` and the macOS
# bundle show it (cmake/StarbenchNotices.cmake, app/macos/Info.plist.in).
set(STARBENCH_COPYRIGHT "Copyright 2026 the Starbench Astro authors.")
# Where Starbench's source is published: the notices of a package built outside a release name
# it, with the commit, as the place of the package's source (cmake/StarbenchPackaging.cmake).
set(STARBENCH_REPOSITORY_URL "https://github.com/nitr57/starbench-astro" CACHE STRING
    "Address of the repository of Starbench, which the notices of a package name as its source")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(STARBENCH_BUILD_TESTS "Build the tests" ON)
option(STARBENCH_WERROR "Treat compiler warnings as errors" OFF)
option(STARBENCH_WITH_XISF "Build XISF file support" ON)
option(STARBENCH_WITH_TIFF "Build TIFF file support" ON)
option(STARBENCH_WITH_RAW "Build support for reading the raw files of cameras" ON)
# macOS has no native Vulkan and is built CPU-only.
if(APPLE)
    set(_starbench_vulkan_default OFF)
else()
    set(_starbench_vulkan_default ON)
endif()
option(STARBENCH_WITH_VULKAN "Build GPU support through Vulkan" ${_starbench_vulkan_default})
unset(_starbench_vulkan_default)
option(STARBENCH_WITH_PYTHON
    "Build the Python interface (needs Python 3.10 or newer with its development files)" ON)
option(STARBENCH_WITH_APP "Build the graphical program (needs an installed Qt 6)" ON)
option(STARBENCH_PACKAGE
    "Make the installation a self-contained package for users: Qt, its plugins and (on Windows) \
the compiler's run-time libraries are copied into it (needs Qt 6.10 or newer; see \
cmake/StarbenchPackaging.cmake)" OFF)
option(STARBENCH_DEB
    "Make a Debian package for Ubuntu 26.04 or newer with CPack, linked against the libraries of \
the distribution (Linux only; see cmake/StarbenchDebian.cmake)" OFF)
option(STARBENCH_PACKAGE_ANY_QT
    "Let a package made to try the program carry another Qt release than the one its notices \
were written for (packaging/licenses/qt); such a package is not for publishing" OFF)

# Libraries of the optional formats and of GPU support are used when they are installed and
# otherwise built from pinned upstream sources (see cmake/Starbench*.cmake). These options force
# the source build.
option(STARBENCH_FETCH_XISF "Build libXISF from source even if it is installed" OFF)
option(STARBENCH_FETCH_TIFF "Build libtiff from source even if it is installed" OFF)
option(STARBENCH_FETCH_RAW "Build LibRaw from source even if it is installed" OFF)
option(STARBENCH_FETCH_PNG "Build libpng from source even if it is installed" OFF)
option(STARBENCH_FETCH_JPEG "Build libjpeg-turbo from source even if it is installed" OFF)
option(STARBENCH_FETCH_ZLIB
    "Build zlib from source even if it is installed (when a library built from source needs it)"
    OFF)
option(STARBENCH_FETCH_ZSTD
    "Build zstd from source even if it is installed (when a library built from source needs it)"
    OFF)
option(STARBENCH_FETCH_VULKAN_HEADERS "Fetch the Vulkan headers even if they are installed" OFF)
option(STARBENCH_FETCH_VOLK "Fetch volk even if it is installed" OFF)
option(STARBENCH_FETCH_GLSLANG "Build glslang from source even if it is installed" OFF)
option(STARBENCH_FETCH_PYBIND11 "Fetch pybind11 even if it is installed" OFF)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(StarbenchWarnings)
include(StarbenchFloatingPoint)
include(StarbenchFetch)

if(STARBENCH_WITH_PYTHON)
    # Looked for first, so that a missing Python stops the configuration before any library is
    # downloaded. Development.Module is what an extension module needs (headers, and the import
    # library on Windows), not the library for embedding Python.
    find_package(Python 3.10 COMPONENTS Interpreter Development.Module)
    if(NOT Python_FOUND)
        message(FATAL_ERROR
            "The Python interface needs Python 3.10 or newer with its development files (the "
            "headers, on Debian and Ubuntu in the package python3-dev), and none was found. "
            "Install them, point CMake at the interpreter with -DPython_EXECUTABLE=<path>, or "
            "configure with -DSTARBENCH_WITH_PYTHON=OFF to build without the Python interface.")
    endif()
    # The engine and every library linked into it end up in the extension module, a shared
    # library, so all of them are compiled as position-independent code; that includes the
    # libraries built from source, whose targets are created after this point.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

include(StarbenchInstallDirs)

add_subdirectory(engine)
add_subdirectory(cli)

if(STARBENCH_BUILD_TESTS)
    enable_testing()
    # The tests that run a program through a script (tests/run_cli.cmake) start it themselves, and
    # in a cross build through the emulator (Wine) as add_test does. '|' separates its arguments,
    # since a list cannot be passed whole with -D.
    string(REPLACE ";" "|" STARBENCH_TEST_EMULATOR "${CMAKE_CROSSCOMPILING_EMULATOR}")
    if(STARBENCH_WITH_PYTHON)
        # Both test binaries embed the interpreter path as a C++ string literal.
        # Windows backslashes would be read as escape sequences.
        file(TO_CMAKE_PATH "${Python_EXECUTABLE}" STARBENCH_TEST_PYTHON)
    endif()
    add_subdirectory(tests)
endif()

# After the tests, so that its tests are registered with testing enabled.
if(STARBENCH_WITH_PYTHON)
    add_subdirectory(python)
endif()

# The graphical program; app/CMakeLists.txt does nothing unless STARBENCH_WITH_APP is ON. After the
# tests, because its own tests use their test framework.
add_subdirectory(app)

# Licence texts, and with STARBENCH_PACKAGE the copy of Qt and the package made by CPack. Last,
# because its install steps work on what the install rules of the programs have put in place.
include(StarbenchPackaging)
