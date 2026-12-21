# SPDX-License-Identifier: GPL-3.0-or-later

# Qt 6 for the graphical program (app/): Qt Core, Gui, Widgets and Network (for the MCP server on
# the loopback interface), and Qt Test for its tests.
# Qt's modules used here are available under LGPL-3.0-only, GPL-2.0-only or GPL-3.0-only (see
# docs/licensing.md). Included from app/CMakeLists.txt when STARBENCH_WITH_APP is ON.
#
# Qt is never downloaded or built by this project: an installed Qt 6 of at least
# STARBENCH_QT_MINIMUM_VERSION is required. On Debian and Ubuntu it comes with the package
# qt6-base-dev; elsewhere from a package manager or the Qt installer, with CMAKE_PREFIX_PATH (or
# Qt6_DIR) pointing at it. Qt Test is looked for only when the tests are built.
#
# 6.4 is the oldest version the program is written for (Debian 12 ships Qt 6.4).
#
# The translations of the program's texts (app/translations) are compiled with Qt's Linguist
# tools, lrelease and lupdate: on Debian and Ubuntu the packages qt6-tools-dev and
# qt6-l10n-tools; the Qt installer and aqtinstall install them with Qt. Without them, configure
# with -DSTARBENCH_WITH_TRANSLATIONS=OFF to build a program that shows English only.

include_guard(GLOBAL)

set(STARBENCH_QT_MINIMUM_VERSION 6.4)

set(_starbench_qt_components Core Gui Widgets Network)
if(STARBENCH_BUILD_TESTS)
    list(APPEND _starbench_qt_components Test)
endif()

option(STARBENCH_WITH_TRANSLATIONS "Build the translations of the graphical program" ON)
if(STARBENCH_WITH_TRANSLATIONS)
    list(APPEND _starbench_qt_components LinguistTools)
    # lrelease and lupdate run during the build, so a cross build takes them from the Qt of the
    # build machine, as it takes moc, rcc and uic. A Qt made for the target that brings tools of
    # its own (the Windows packages do) would otherwise hand out programs that do not run here.
    if(CMAKE_CROSSCOMPILING AND QT_HOST_PATH_CMAKE_DIR
       AND EXISTS "${QT_HOST_PATH_CMAKE_DIR}/Qt6LinguistTools/Qt6LinguistToolsConfig.cmake")
        set(Qt6LinguistTools_DIR "${QT_HOST_PATH_CMAKE_DIR}/Qt6LinguistTools" CACHE PATH
            "The Linguist tools of the build machine's Qt" FORCE)
    endif()
endif()

find_package(Qt6 ${STARBENCH_QT_MINIMUM_VERSION} QUIET COMPONENTS ${_starbench_qt_components})
if(NOT Qt6_FOUND)
    list(JOIN _starbench_qt_components ", " _starbench_qt_list)
    message(FATAL_ERROR
        "STARBENCH_WITH_APP is ON, but Qt 6 (${STARBENCH_QT_MINIMUM_VERSION} or newer, with the "
        "components ${_starbench_qt_list}) was not found. Install the Qt 6 development files "
        "(on Debian and Ubuntu: qt6-base-dev) and point CMAKE_PREFIX_PATH at Qt if it is not in "
        "a standard place, or configure with -DSTARBENCH_WITH_APP=OFF to build without the "
        "graphical program. The component LinguistTools comes with qt6-tools-dev and "
        "qt6-l10n-tools; -DSTARBENCH_WITH_TRANSLATIONS=OFF builds without the translations.")
endif()
message(STATUS "Qt: using Qt ${Qt6_VERSION} for the graphical program")
# For the notices (cmake/StarbenchNotices.cmake), which are written at the top level.
set_property(GLOBAL PROPERTY STARBENCH_QT_VERSION "${Qt6_VERSION}")

unset(_starbench_qt_components)
