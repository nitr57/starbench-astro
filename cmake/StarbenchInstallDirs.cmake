# SPDX-License-Identifier: GPL-3.0-or-later

# Where `cmake --install` puts the programs and the files that belong to them. Included from the
# top-level CMakeLists.txt before the programs are added.
#
# An ordinary installation follows the conventions of the system (GNUInstallDirs): the programs in
# bin, the licence texts in share/doc/starbench. With STARBENCH_PACKAGE the installation is the
# package for users, which is unpacked anywhere and must find everything relative to itself:
#
#   Linux    starbench-<version>-linux-<arch>/
#                bin/starbench, bin/starbench-cli, bin/qt.conf
#                lib/      the Qt libraries (and ICU, where Qt's binaries ship it)
#                plugins/  Qt's plugins
#                share/applications/, share/icons/hicolor/  the desktop file and the icon, as in
#                          any installation on Linux (app/CMakeLists.txt); the program does not
#                          read them, so the folder still works wherever it is unpacked
#                share/starbench/curves/  the camera and filter curves (data/curves)
#                LICENSE.txt, AUTHORS.txt, THIRD-PARTY-NOTICES.txt, licenses/
#   Windows  starbench-<version>-windows-<arch>/
#                starbench.exe, starbench-cli.exe, the Qt DLLs, qt.conf, plugins/,
#                README-WINDOWS.txt (MSVC) or the MinGW run-time DLLs (cross-build),
#                share/starbench/curves/ and the licence files as on Linux
#   macOS    the disk image holds Starbench.app and the licence files as on Linux; the
#            command-line program is inside the bundle, next to the program, and the curves
#            are in its resources:
#                Starbench.app/Contents/MacOS/starbench-cli
#                Starbench.app/Contents/Resources/curves/
#
# On macOS the command-line program is part of the bundle, so that dragging Starbench.app into
# Applications installs both, both are covered by the one signature of the bundle, and
# starbench-cli never sits apart from the program it belongs to.

include_guard(GLOBAL)

# A Debian package installs under /usr, and the programs look for the curves under the prefix they
# were configured with (spectra_folders_config.h), so the prefix is /usr from the start.
if(STARBENCH_DEB AND CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX /usr CACHE PATH "Install path prefix" FORCE)
endif()
# The folders it makes have the permissions Debian asks for, whatever the umask of the build.
if(STARBENCH_DEB)
    set(CMAKE_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
endif()

if(STARBENCH_PACKAGE)
    set(CMAKE_INSTALL_LIBDIR lib)
    if(WIN32)
        # The programs at the top of the folder, where a user who unpacked the archive looks.
        set(CMAKE_INSTALL_BINDIR .)
    endif()
endif()
include(GNUInstallDirs)

# The name of the bundle on macOS, and so of the program there (Starbench.app/Contents/MacOS/
# Starbench).
set(STARBENCH_MACOS_BUNDLE_NAME Starbench)

if(APPLE AND STARBENCH_WITH_APP)
    set(STARBENCH_INSTALL_CLI_DIR "${STARBENCH_MACOS_BUNDLE_NAME}.app/Contents/MacOS")
else()
    set(STARBENCH_INSTALL_CLI_DIR "${CMAKE_INSTALL_BINDIR}")
endif()

if(STARBENCH_PACKAGE)
    set(STARBENCH_INSTALL_DOC_DIR .)
else()
    set(STARBENCH_INSTALL_DOC_DIR "${CMAKE_INSTALL_DOCDIR}")
endif()

# The collections of camera and filter curves of the colour calibration (data/curves): in
# share/starbench/curves, or inside the bundle on macOS (Contents/Resources/curves), so that they
# lie at the same place relative to the programs wherever the installation or package is. The
# engine looks for them there (spectra_folders_config.h, written by engine/CMakeLists.txt) and,
# in a build that is not a package, in the source tree and under the installation prefix.
if(APPLE AND STARBENCH_WITH_APP)
    set(STARBENCH_INSTALL_CURVE_DIR "${STARBENCH_MACOS_BUNDLE_NAME}.app/Contents/Resources/curves")
else()
    set(STARBENCH_INSTALL_CURVE_DIR "${CMAKE_INSTALL_DATADIR}/starbench/curves")
endif()
cmake_path(SET _starbench_programs NORMALIZE "/prefix/${STARBENCH_INSTALL_CLI_DIR}")
cmake_path(SET _starbench_curves NORMALIZE "/prefix/${STARBENCH_INSTALL_CURVE_DIR}")
cmake_path(RELATIVE_PATH _starbench_curves BASE_DIRECTORY "${_starbench_programs}"
    OUTPUT_VARIABLE STARBENCH_CURVE_DIR_FROM_PROGRAMS)
if(STARBENCH_PACKAGE)
    set(STARBENCH_SOURCE_CURVE_DIR "")
    set(STARBENCH_INSTALLED_CURVE_DIR "")
elseif(STARBENCH_DEB)
    # The programs of a Debian package do not name the folder they were built in.
    set(STARBENCH_SOURCE_CURVE_DIR "")
    cmake_path(ABSOLUTE_PATH STARBENCH_INSTALL_CURVE_DIR BASE_DIRECTORY "${CMAKE_INSTALL_PREFIX}"
        NORMALIZE OUTPUT_VARIABLE STARBENCH_INSTALLED_CURVE_DIR)
else()
    set(STARBENCH_SOURCE_CURVE_DIR "${PROJECT_SOURCE_DIR}/data/curves")
    cmake_path(ABSOLUTE_PATH STARBENCH_INSTALL_CURVE_DIR BASE_DIRECTORY "${CMAKE_INSTALL_PREFIX}"
        NORMALIZE OUTPUT_VARIABLE STARBENCH_INSTALLED_CURVE_DIR)
endif()
unset(_starbench_programs)
unset(_starbench_curves)
