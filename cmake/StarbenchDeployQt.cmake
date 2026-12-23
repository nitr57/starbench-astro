# SPDX-License-Identifier: GPL-3.0-or-later

# Copies Qt into the package (STARBENCH_PACKAGE): the Qt libraries that the program "starbench"
# needs and the Qt plugins they load, with Qt's own deployment support
# (qt_deploy_runtime_dependencies). Included from app/CMakeLists.txt, where Qt was found, after
# the install rule of the program.
#
# Qt 6.10 or newer is needed for this, because the plugins are chosen with options that came with
# 6.10 (INCLUDE_PLUGINS). The program itself still builds with Qt 6.4; only a package needs the
# newer Qt.
#
# What each system gets:
# - Linux: Qt's generic deployment, which follows the run-time dependencies of the program
#   (file(GET_RUNTIME_DEPENDENCIES)). Only the Qt libraries (libQt6*) and ICU (libicu*, which
#   Qt's binaries ship next to their libraries) are copied, into lib/; everything else, such as
#   the C library, X11, Wayland, OpenGL and fontconfig, belongs to the user's system. The
#   platform plugins are xcb (the default), wayland and offscreen; the program finds lib/ through
#   its run path $ORIGIN/../lib and the plugins through bin/qt.conf.
# - Windows: windeployqt, with the platform plugins windows and offscreen, without Qt's software
#   OpenGL and the Direct3D shader compilers (the program draws its widgets without either) and
#   without the compiler's run-time libraries. MSVC packages use the system installation.
# - Windows, built on Linux with MinGW (cmake/toolchains/mingw-w64.cmake): windeployqt cannot run
#   there, so cmake/StarbenchDeployQtCross.cmake does what it does, with the plugins it would
#   choose for these modules, and also copies MinGW's run-time DLLs (libstdc++, libgcc,
#   winpthread), which the program and Qt's DLLs need.
# - macOS: macdeployqt, which puts the frameworks and plugins into the bundle; the program finds
#   the frameworks through its run path @executable_path/../Frameworks. It does not deploy
#   the offscreen platform plugin, which is copied in afterwards; the bundle is signed by
#   cmake/StarbenchPackageFinish.cmake once everything is in place.
# Of Qt's translations every package carries one file, qtbase_de.qm of the module qttranslations,
# as Qt ships it: the German texts of Qt's own buttons and dialogs, which the program loads with
# its own German ones (install_translations in app/src/language.cpp). It goes to translations/,
# on macOS to Contents/Resources/translations, where qt.conf leads Qt. Without the file those
# texts stay English and nothing else changes. Qt's deployment is told to copy no translations,
# since it would merge the catalogues of every language into new files. The file goes into a
# package only when packaging/qt-sources.sha256 lists the source archive of qttranslations, so
# that a release never carries it without its source.

include_guard(GLOBAL)

set(STARBENCH_PACKAGE_QT_MINIMUM_VERSION 6.10)

if(Qt6_VERSION VERSION_LESS STARBENCH_PACKAGE_QT_MINIMUM_VERSION)
    message(FATAL_ERROR
        "STARBENCH_PACKAGE is ON, but Qt ${Qt6_VERSION} is older than "
        "${STARBENCH_PACKAGE_QT_MINIMUM_VERSION}, which a package needs (Qt's deployment of "
        "the plugins the program uses). The program itself builds with Qt "
        "${STARBENCH_QT_MINIMUM_VERSION}: configure with -DSTARBENCH_PACKAGE=OFF to build "
        "without making a package, or point CMAKE_PREFIX_PATH at a newer Qt.")
endif()
if(NOT QT6_IS_SHARED_LIBS_BUILD)
    message(FATAL_ERROR "STARBENCH_PACKAGE is ON, but Qt ${Qt6_VERSION} at "
        "${QT6_INSTALL_PREFIX} is a static build; the package is made with a shared Qt.")
endif()
# The notices of the code of third parties in Qt that a package carries are written for one Qt
# release (packaging/licenses/qt/generate.py), the one .github/workflows/package.yml installs, and
# the release workflow attaches the source archives of that release (packaging/qt-sources.sha256).
# A package with another Qt would carry notices that need not fit it. STARBENCH_PACKAGE_ANY_QT
# makes a package with the Qt that is there all the same, to try the program on another machine:
# it warns instead, and such a package is not for publishing.
set(_starbench_qt_licence_file
    "${PROJECT_SOURCE_DIR}/packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt")
set(_starbench_qt_licence_version "")
if(EXISTS "${_starbench_qt_licence_file}")
    file(STRINGS "${_starbench_qt_licence_file}" _starbench_qt_licence_version LIMIT_COUNT 1
        REGEX "^Qt version: [0-9]+\\.[0-9]+\\.[0-9]+$")
    string(REPLACE "Qt version: " "" _starbench_qt_licence_version
        "${_starbench_qt_licence_version}")
endif()
if(NOT _starbench_qt_licence_version)
    message(FATAL_ERROR "STARBENCH_PACKAGE: ${_starbench_qt_licence_file}, the notices of the "
        "code of third parties in Qt that a package carries, is missing or has no line "
        "'Qt version: <version>'.")
endif()
if(STARBENCH_PACKAGE_ANY_QT AND NOT Qt6_VERSION VERSION_EQUAL _starbench_qt_licence_version)
    message(WARNING "STARBENCH_PACKAGE_ANY_QT: the package carries Qt ${Qt6_VERSION} (from "
        "${QT6_INSTALL_PREFIX}), but its notices of the code of third parties in Qt and "
        "packaging/qt-sources.sha256 were written for Qt ${_starbench_qt_licence_version}. It "
        "is a package to try the program with; do not publish it.")
elseif(NOT Qt6_VERSION VERSION_EQUAL _starbench_qt_licence_version)
    message(FATAL_ERROR "STARBENCH_PACKAGE: the package would carry Qt ${Qt6_VERSION} (from "
        "${QT6_INSTALL_PREFIX}), but ${_starbench_qt_licence_file} was written for Qt "
        "${_starbench_qt_licence_version}. Make the package with Qt "
        "${_starbench_qt_licence_version}, or, for a new Qt release: set QT_VERSION in "
        ".github/workflows/package.yml, write the file anew with "
        "'packaging/licenses/qt/generate.py ${Qt6_VERSION}', check the difference, and put the "
        "SHA-256 sums of that release's source archives into packaging/qt-sources.sha256 (see "
        "docs/licensing.md, \"Releases\"). To try the program with the Qt that is there, "
        "configure with -DSTARBENCH_PACKAGE_ANY_QT=ON; such a package is not for publishing.")
endif()
file(STRINGS "${PROJECT_SOURCE_DIR}/packaging/qt-sources.sha256" _starbench_lines
    REGEX "^[0-9a-f]+  .*-everywhere-src-")
foreach(_starbench_line IN LISTS _starbench_lines)
    if(NOT STARBENCH_PACKAGE_ANY_QT
        AND NOT _starbench_line MATCHES "-everywhere-src-${Qt6_VERSION}\\.tar\\.xz$")
        message(FATAL_ERROR "STARBENCH_PACKAGE: packaging/qt-sources.sha256 names "
            "'${_starbench_line}', not an archive of Qt ${Qt6_VERSION}; update it with the "
            "SHA-256 sums Qt publishes for that release (see docs/licensing.md, \"Releases\").")
    endif()
endforeach()
# Qt's German translation (see the top).
set(_starbench_qt_german "")
if(STARBENCH_WITH_TRANSLATIONS)
    if(_starbench_lines MATCHES "qttranslations-everywhere-src-")
        set(_starbench_qt_german
            "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_TRANSLATIONS}/qtbase_de.qm")
        if(NOT EXISTS "${_starbench_qt_german}" AND STARBENCH_PACKAGE_ANY_QT)
            message(WARNING "STARBENCH_PACKAGE: ${_starbench_qt_german}, Qt's German "
                "translation, is missing; the standard buttons of the German program stay "
                "English in this package.")
            set(_starbench_qt_german "")
        elseif(NOT EXISTS "${_starbench_qt_german}")
            message(FATAL_ERROR "STARBENCH_PACKAGE: ${_starbench_qt_german}, Qt's German "
                "translation, is missing. Install the module qttranslations of Qt "
                "${Qt6_VERSION}, which Qt's own binaries hold, or configure with "
                "-DSTARBENCH_WITH_TRANSLATIONS=OFF for a program that shows English only.")
        endif()
    else()
        message(WARNING "STARBENCH_PACKAGE: packaging/qt-sources.sha256 does not list "
            "qttranslations-everywhere-src-${Qt6_VERSION}.tar.xz, so the package leaves out "
            "Qt's German translation and the standard buttons of the German program stay "
            "English. Add the line with the SHA-256 sum that Qt publishes beside the archive.")
    endif()
endif()
unset(_starbench_line)
unset(_starbench_lines)
unset(_starbench_qt_licence_file)
unset(_starbench_qt_licence_version)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND QT6_INSTALL_PREFIX STREQUAL "/usr")
    message(WARNING
        "STARBENCH_PACKAGE: Qt ${Qt6_VERSION} is the Qt of the distribution. The package will "
        "contain the distribution's Qt and ICU and need the libraries they were built against, "
        "so it runs on this distribution, not everywhere. Packages for users are made with "
        "Qt's own binaries (see .github/workflows/package.yml).")
endif()

set(_starbench_qt_plugins "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")

if(WIN32 AND CMAKE_CROSSCOMPILING)
    set(_starbench_dll_dirs "")
    foreach(_dll IN ITEMS libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll)
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=${_dll}
            OUTPUT_VARIABLE _found OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT IS_ABSOLUTE "${_found}")
            message(FATAL_ERROR "STARBENCH_PACKAGE: ${_dll}, a run-time library of MinGW that "
                "the package needs, was not found by ${CMAKE_CXX_COMPILER}.")
        endif()
        get_filename_component(_found "${_found}" DIRECTORY)
        list(APPEND _starbench_dll_dirs "${_found}")
    endforeach()
    list(REMOVE_DUPLICATES _starbench_dll_dirs)
    if(NOT CMAKE_OBJDUMP)
        message(FATAL_ERROR "STARBENCH_PACKAGE: MinGW's objdump, which the package needs to "
            "find the DLLs of the programs, was not found.")
    endif()
    # The plugins windeployqt deploys for Core, Gui, Widgets and Network, less those that need
    # libraries the package does not carry (Qt Svg, OpenSSL), plus offscreen for --self-test.
    set(_starbench_cross_plugins
        platforms/qwindows.dll platforms/qoffscreen.dll
        styles/qmodernwindowsstyle.dll
        imageformats/qgif.dll imageformats/qico.dll imageformats/qjpeg.dll
        generic/qtuiotouchplugin.dll
        networkinformation/qnetworklistmanager.dll
        tls/qschannelbackend.dll tls/qcertonlybackend.dll)
    install(CODE "
set(STARBENCH_DEPLOY_PROGRAMS \"$<TARGET_FILE_NAME:starbench>;$<TARGET_FILE_NAME:starbench-cli>\")
set(STARBENCH_DEPLOY_QT_PREFIX \"${QT6_INSTALL_PREFIX}\")
set(STARBENCH_DEPLOY_PLUGINS \"${_starbench_cross_plugins}\")
set(STARBENCH_DEPLOY_DLL_DIRS \"${_starbench_dll_dirs}\")
set(STARBENCH_DEPLOY_OBJDUMP \"${CMAKE_OBJDUMP}\")
set(STARBENCH_DEPLOY_STRIP \"${CMAKE_STRIP}\")
include(\"${PROJECT_SOURCE_DIR}/cmake/StarbenchDeployQtCross.cmake\")
")
    set(_starbench_deploy "")
    unset(_starbench_cross_plugins)
    unset(_starbench_dll_dirs)
    unset(_found)
elseif(APPLE)
    set(_starbench_deploy [=[
qt_deploy_runtime_dependencies(
    EXECUTABLE "@STARBENCH_MACOS_BUNDLE_NAME@.app"
    NO_TRANSLATIONS
)

# The offscreen platform plugin, which macdeployqt leaves out: for --self-test and for runs
# without a screen. Its Qt frameworks are found through the bundle's Frameworks folder.
set(_platforms "${QT_DEPLOY_PREFIX}/@STARBENCH_MACOS_BUNDLE_NAME@.app/Contents/PlugIns/platforms")
if(NOT EXISTS "${_platforms}/libqoffscreen.dylib")
    file(COPY "@_starbench_qt_plugins@/platforms/libqoffscreen.dylib"
        DESTINATION "${_platforms}")
    execute_process(
        COMMAND install_name_tool -add_rpath "@loader_path/../../Frameworks"
            "${_platforms}/libqoffscreen.dylib"
        RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "install_name_tool failed on the offscreen platform plugin")
    endif()
endif()
]=])
    if(_starbench_qt_german)
        # Where Qt looks for its translations: a bundle keeps such files in Resources, which the
        # qt.conf that macdeployqt writes there does not say.
        string(APPEND _starbench_deploy [=[

set(_qt_conf "${QT_DEPLOY_PREFIX}/@STARBENCH_MACOS_BUNDLE_NAME@.app/Contents/Resources/qt.conf")
file(READ "${_qt_conf}" _paths)
if(NOT _paths MATCHES "Translations *=")
    string(REPLACE "[Paths]" "[Paths]\nTranslations = Resources/translations" _paths "${_paths}")
    if(NOT _paths MATCHES "Translations *=")
        message(FATAL_ERROR "${_qt_conf} has no section [Paths]")
    endif()
    file(WRITE "${_qt_conf}" "${_paths}")
endif()
]=])
    endif()
    # The Qt frameworks are in Contents/Frameworks of the bundle. Installing takes the run paths
    # of the build out of the program, and macdeployqt adds the one to the frameworks only when
    # it finds one to Qt to replace, so the program is given it here.
    set_target_properties(starbench PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
elseif(WIN32)
    set(_starbench_deploy [=[
qt_deploy_runtime_dependencies(
    EXECUTABLE "$<TARGET_FILE:starbench>"
    GENERATE_QT_CONF
    PLUGINS_DIR plugins
    NO_TRANSLATIONS
    NO_COMPILER_RUNTIME
    INCLUDE_PLUGINS qoffscreen
    DEPLOY_TOOL_OPTIONS --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler
)
]=])
else()
    set(_starbench_deploy [=[
qt_deploy_runtime_dependencies(
    EXECUTABLE "$<TARGET_FILE:starbench>"
    GENERATE_QT_CONF
    LIB_DIR "@CMAKE_INSTALL_LIBDIR@"
    PLUGINS_DIR plugins
    NO_TRANSLATIONS
    INCLUDE_PLUGINS qoffscreen qwayland
    EXCLUDE_PLUGIN_TYPES egldeviceintegrations generic
    POST_INCLUDE_REGEXES "/libQt6[^/]*$" "/libicu[^/]*$"
    POST_EXCLUDE_REGEXES ".*"
)
]=])
    # The Qt libraries are in lib/, next to bin/. The run path is written as DT_RPATH, which
    # unlike DT_RUNPATH also applies to the libraries and plugins loaded on the program's behalf
    # that have no run path of their own (Qt's binaries have one; a distribution's Qt has none).
    set_target_properties(starbench PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    target_link_options(starbench PRIVATE "LINKER:--disable-new-dtags")
endif()
if(_starbench_deploy)
    string(CONFIGURE "${_starbench_deploy}" _starbench_deploy @ONLY)
    # qt6_generate_deploy_script and not qt_generate_deploy_script: the name without the 6 is a
    # macro, which evaluates its arguments once more, so that the variables the script is to
    # read when it runs (${QT_DEPLOY_PREFIX} and its own) would be replaced here, by nothing.
    qt6_generate_deploy_script(
        TARGET starbench
        NAME starbench_package
        OUTPUT_SCRIPT _starbench_deploy_script
        CONTENT "${_starbench_deploy}"
    )
    install(SCRIPT "${_starbench_deploy_script}")
endif()

# Qt's German translation, unchanged.
if(_starbench_qt_german)
    if(APPLE)
        set(_starbench_qt_translations
            "${STARBENCH_MACOS_BUNDLE_NAME}.app/Contents/Resources/translations")
    else()
        set(_starbench_qt_translations translations)
    endif()
    install(FILES "${_starbench_qt_german}" DESTINATION "${_starbench_qt_translations}")
    unset(_starbench_qt_translations)
endif()

# The Qt modules whose libraries and plugins the deployment above copies, whose source archives
# the notices name: qtbase everywhere; Qt SVG, whose library comes with the SVG image and icon
# plugins, except in the package made with MinGW, which leaves them out; on Linux also qtwayland,
# whose decoration and shell plugins (the rest of Qt's Wayland support is in qtbase since Qt
# 6.10) Qt's generic deployment copies; and qttranslations for the German translation. That
# module holds no code of third parties, so licenses/qt/THIRD-PARTY-CODE-IN-QT.txt has nothing on
# it. cmake/StarbenchPackageFinish.cmake checks this list against what was copied.
if(WIN32 AND CMAKE_CROSSCOMPILING)
    set(_starbench_qt_modules qtbase)
elseif(APPLE OR WIN32)
    set(_starbench_qt_modules qtbase qtsvg)
else()
    set(_starbench_qt_modules qtbase qtsvg qtwayland)
endif()
if(_starbench_qt_german)
    list(APPEND _starbench_qt_modules qttranslations)
endif()

# For the notices of cmake/StarbenchPackaging.cmake, which is processed in the top directory,
# where Qt's variables are not visible: the version, the modules, and Qt's software bills of
# materials of these modules (the SPDX documents of their binaries, not the much larger ones of
# their sources, .source.spdx), where the Qt installation has them.
set(_starbench_qt_sbom "")
foreach(_module IN LISTS _starbench_qt_modules)
    set(_file "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_ARCHDATA}/sbom/${_module}-${Qt6_VERSION}.spdx")
    if(EXISTS "${_file}")
        list(APPEND _starbench_qt_sbom "${_file}")
    endif()
endforeach()
set_property(GLOBAL PROPERTY STARBENCH_PACKAGE_QT_VERSION "${Qt6_VERSION}")
set_property(GLOBAL PROPERTY STARBENCH_PACKAGE_QT_MODULES "${_starbench_qt_modules}")
set_property(GLOBAL PROPERTY STARBENCH_PACKAGE_QT_SBOM "${_starbench_qt_sbom}")
unset(_file)
unset(_module)
unset(_starbench_qt_german)
unset(_starbench_qt_modules)
unset(_starbench_qt_sbom)
unset(_starbench_qt_plugins)
unset(_starbench_deploy)
unset(_starbench_deploy_script)
