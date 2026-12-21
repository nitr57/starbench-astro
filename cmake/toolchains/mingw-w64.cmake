# SPDX-License-Identifier: GPL-3.0-or-later
#
# Cross-compiling for 64-bit Windows on Linux with MinGW-w64 (the "posix" thread model, which
# std::thread and std::mutex need). Used by the presets windows-mingw and
# windows-mingw-package.
#
# Qt has to be there twice, in the same version:
# - Qt for Windows built with MinGW, for instance from Qt's download server with aqtinstall:
#     aqt install-qt windows desktop 6.10.2 win64_mingw --outputdir ~/Qt
#   given with -DSTARBENCH_MINGW_QT=<prefix> (the folder that holds lib/cmake/Qt6); without it
#   ~/Qt/<version of the Linux Qt>/mingw_64 is tried.
# - Qt for Linux, whose moc, rcc and uic run during the build (QT_HOST_PATH). The installed one
#   is found by itself; -DQT_HOST_PATH=<prefix> gives another.
#
# The tests run through Wine when it is installed (CMAKE_CROSSCOMPILING_EMULATOR).

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(_starbench_mingw x86_64-w64-mingw32)
find_program(CMAKE_C_COMPILER NAMES ${_starbench_mingw}-gcc-posix REQUIRED)
find_program(CMAKE_CXX_COMPILER NAMES ${_starbench_mingw}-g++-posix REQUIRED)
find_program(CMAKE_RC_COMPILER NAMES ${_starbench_mingw}-windres REQUIRED)

# Libraries and headers come from the MinGW sysroot and from Qt for Windows, never from the
# Linux system; programs (git, pkg-config, Python) from the Linux system.
set(CMAKE_FIND_ROOT_PATH /usr/${_starbench_mingw})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# pkg-config would otherwise report the Linux libraries (/usr/include) as found.
set(ENV{PKG_CONFIG_LIBDIR} "/usr/${_starbench_mingw}/lib/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")

# The Linux Qt, for its build tools.
if(NOT QT_HOST_PATH)
    find_program(_starbench_host_qtpaths NAMES qtpaths6 qtpaths NO_CMAKE_FIND_ROOT_PATH)
    if(_starbench_host_qtpaths)
        execute_process(COMMAND "${_starbench_host_qtpaths}" --query QT_HOST_PREFIX
            OUTPUT_VARIABLE _starbench_host_prefix OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND "${_starbench_host_qtpaths}" --query QT_HOST_LIBS
            OUTPUT_VARIABLE _starbench_host_libs OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND "${_starbench_host_qtpaths}" --query QT_VERSION
            OUTPUT_VARIABLE _starbench_host_qt_version OUTPUT_STRIP_TRAILING_WHITESPACE)
        set(QT_HOST_PATH "${_starbench_host_prefix}" CACHE PATH "Prefix of the Linux Qt")
        set(QT_HOST_PATH_CMAKE_DIR "${_starbench_host_libs}/cmake" CACHE PATH
            "CMake folder of the Linux Qt")
    endif()
endif()

# Qt for Windows.
if(NOT STARBENCH_MINGW_QT AND _starbench_host_qt_version)
    set(_starbench_guess "$ENV{HOME}/Qt/${_starbench_host_qt_version}/mingw_64")
    if(EXISTS "${_starbench_guess}/lib/cmake/Qt6")
        set(STARBENCH_MINGW_QT "${_starbench_guess}")
    endif()
endif()
set(STARBENCH_MINGW_QT "${STARBENCH_MINGW_QT}" CACHE PATH
    "Prefix of Qt for Windows built with MinGW (holds lib/cmake/Qt6)")
if(STARBENCH_MINGW_QT)
    list(APPEND CMAKE_FIND_ROOT_PATH "${STARBENCH_MINGW_QT}")
    list(APPEND CMAKE_PREFIX_PATH "${STARBENCH_MINGW_QT}")
endif()

# The tests run under Wine, through wine-run.sh, which puts the folders of MinGW's run-time
# libraries (libstdc++, libgcc, winpthread) and of Qt's DLLs on Wine's search path.
find_program(_starbench_wine NAMES wine NO_CMAKE_FIND_ROOT_PATH)
if(_starbench_wine)
    set(_starbench_dll_dirs "")
    foreach(_dll IN ITEMS libstdc++-6.dll libwinpthread-1.dll)
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=${_dll}
            OUTPUT_VARIABLE _found OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(IS_ABSOLUTE "${_found}")
            get_filename_component(_found "${_found}" DIRECTORY)
            list(APPEND _starbench_dll_dirs "${_found}")
        endif()
    endforeach()
    if(STARBENCH_MINGW_QT)
        list(APPEND _starbench_dll_dirs "${STARBENCH_MINGW_QT}/bin")
    endif()
    list(REMOVE_DUPLICATES _starbench_dll_dirs)
    set(CMAKE_CROSSCOMPILING_EMULATOR
        "${CMAKE_CURRENT_LIST_DIR}/wine-run.sh;${_starbench_dll_dirs};--")
    # Wine's drive Z: is the Linux root. The tests are built with paths of the build tree, which
    # a Windows program takes as absolute only with a drive: they are written as Z:/...
    set(STARBENCH_TEST_PATH_PREFIX "Z:")
endif()
