# SPDX-License-Identifier: GPL-3.0-or-later

# The last install step of a package (STARBENCH_PACKAGE), run by `cmake --install` and by CPack
# after every file is in place; included from an install(CODE) of
# cmake/StarbenchPackaging.cmake, which sets:
#
#   STARBENCH_NOTICES_FILES  the folders, relative to the installation, that hold
#                            THIRD-PARTY-NOTICES.txt
#   STARBENCH_QT_MODULES     the Qt modules whose files the notices say the package holds
#                            (cmake/StarbenchDeployQt.cmake); empty without Qt
#   STARBENCH_ICU_MARKER     the line of the notices that is replaced by the notice on ICU
#   STARBENCH_SIGN_BUNDLE    on macOS, the application bundle to sign; empty elsewhere
#   STARBENCH_PACKAGE_WORK_DIR  a folder of the build for files fetched here
#   STARBENCH_MSVC_PACKAGE  the Windows programs use the system Visual C++ runtime
#
# Qt: the notices name the source archives of the Qt modules the package holds, and licenses/qt
# holds the notices of the code of third parties in them. Both were written before Qt was
# copied in, so they are checked against what was copied: a package whose Qt libraries, plugins
# and translation come from other modules than the notices name, or from a module this file does
# not know, or whose licenses/qt is empty, is not made.
#
# ICU: Qt's binaries for Linux ship ICU next to the Qt libraries, and the deployment copies it
# into lib/ when Qt's libraries use it. Whether it did is known only now, as is its version. Its
# pinned licence accompanies the SDK version. For other local builds fetch the upstream text.
#
# Signature: on Apple silicon, macOS starts no program without a valid signature, and the
# signature that the linker gave the program does not survive macdeployqt, which changes the
# binaries. The bundle is therefore signed ad hoc (no identity, so it is not "from an identified
# developer", see docs/developer/packaging.md), nested code first, as codesign --deep does.

# The install script runs separately from the project configuration.
cmake_policy(PUSH)
cmake_policy(VERSION 3.24)

set(_prefix "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")

if(STARBENCH_MSVC_PACKAGE)
    # windeployqt 6.10 can copy Windows' ICU dependency of Qt6Core from System32.
    # Leave it to Windows, but keep any other copy for the binary check below.
    set(_staged_icu "${_prefix}/icuuc.dll")
    set(_system_icu "$ENV{SystemRoot}/System32/icuuc.dll")
    if(STARBENCH_QT_MODULES AND EXISTS "${_prefix}/Qt6Core.dll" AND EXISTS "${_staged_icu}"
       AND DEFINED ENV{SystemRoot} AND EXISTS "${_system_icu}")
        file(SHA256 "${_system_icu}" _system_hash)
        file(SHA256 "${_staged_icu}" _staged_hash)
        if(_staged_hash STREQUAL _system_hash)
            file(REMOVE "${_staged_icu}")
        endif()
    endif()

    # Check before assigning plugins by directory. A runtime DLL under platforms/ must
    # never pass as a Qt plugin. The only executables are the two Starbench programs.
    file(GLOB_RECURSE _windows_files RELATIVE "${_prefix}" "${_prefix}/*")
    foreach(_file IN LISTS _windows_files)
        string(TOLOWER "${_file}" _lower)
        if((_lower MATCHES "[.]dll$" AND NOT _lower MATCHES "(^|/)q[^/]*[.]dll$")
           OR (_lower MATCHES "[.](exe|msi|msm|msu|cab)$"
               AND NOT _lower MATCHES "^starbench(-cli)?[.]exe$"))
            message(FATAL_ERROR "Unexpected Windows binary: ${_file}")
        endif()
    endforeach()
endif()

if(STARBENCH_QT_MODULES)
    foreach(_dir IN LISTS STARBENCH_NOTICES_FILES)
        cmake_path(APPEND _prefix "${_dir}" licenses qt OUTPUT_VARIABLE _qt_licences)
        cmake_path(NORMAL_PATH _qt_licences)
        file(GLOB _files "${_qt_licences}/*")
        if(NOT _files)
            message(FATAL_ERROR "STARBENCH_PACKAGE: ${_qt_licences} is empty; the package must "
                "carry the notices of the code of third parties in Qt "
                "(packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt, see "
                "cmake/StarbenchPackaging.cmake).")
        endif()
        if(NOT EXISTS "${_qt_licences}/THIRD-PARTY-CODE-IN-QT.txt")
            message(FATAL_ERROR "STARBENCH_PACKAGE: ${_qt_licences}/THIRD-PARTY-CODE-IN-QT.txt "
                "is missing.")
        endif()
    endforeach()

    # The modules whose libraries and plugins were copied. Every Qt library (libQt6<name>.so,
    # Qt6<name>.dll, Qt<name>.framework) and every plugin (a library in a folder of plugins/ or
    # PlugIns/, and any DLL in a folder of its own, where windeployqt puts plugins without a
    # plugins folder) is assigned to its module by the lists below; one that they do not know
    # stops the package, since the notices would not name its module and licenses/qt need not
    # cover it. The lists: the libraries of qtbase that
    # a program can load, Qt SVG's libraries and its SVG plugins, the plugins that Qt 6.10 still
    # builds in qtwayland (the other Wayland parts are in qtbase), and the image format plugins
    # of Qt Image Formats, which Qt's deployment copies where that module is installed (as in a
    # distribution's Qt), but which no package is meant to hold. A message file (.qm) is known
    # only if it is Qt's German translation, in the folder where cmake/StarbenchDeployQt.cmake
    # puts it.
    set(_qtbase_libraries Concurrent Core DBus EglFSDeviceIntegration EglFsKmsGbmSupport
        EglFsKmsSupport Gui Network OpenGL OpenGLWidgets PrintSupport Sql Test
        WaylandClient WaylandEglClientHwIntegration WlShellIntegration Widgets XcbQpa Xml)
    # Plugin folders whose plugins all come from qtbase.
    set(_qtbase_plugin_folders egldeviceintegrations generic networkinformation platforms
        platformthemes printsupport sqldrivers styles tls wayland-graphics-integration-client
        xcbglintegrations)
    file(GLOB_RECURSE _files RELATIVE "${_prefix}" LIST_DIRECTORIES true "${_prefix}/*")
    set(_found qtbase)
    # Share the module decisions with the check of the unpacked package. Keep this manifest
    # outside the installation. Hashes are recorded after signing below.
    set(_qt_files "")
    set(_unknown "")
    foreach(_file IN LISTS _files)
        # A failed MATCHES clears CMAKE_MATCH_<n>, so each pattern is tried on its own.
        set(_kind "")
        if(_file MATCHES "(^|/)(lib)?Qt6([A-Za-z]+)\\.(so|dll)(\\.|$)")
            set(_kind library)
        elseif(_file MATCHES "(^|/)()Qt([A-Za-z]+)\\.framework$")
            set(_kind library)
        elseif(_file MATCHES "(^|/)(plugins|PlugIns)/([^/]+)/([^/]+)\\.(so|dylib|dll)$")
            set(_kind plugin)
        elseif(_file MATCHES "^()()([^/]+)/([^/]+)\\.dll$")
            set(_kind plugin)
        elseif(_file MATCHES "\\.qm$")
            set(_kind translation)
        endif()
        set(_module "")
        if(_kind STREQUAL "library")
            # The name without the suffix d of a debug build.
            set(_name "${CMAKE_MATCH_3}")
            if(NOT _name IN_LIST _qtbase_libraries AND _name MATCHES "^(.+)d$"
               AND CMAKE_MATCH_1 IN_LIST _qtbase_libraries)
                set(_name "${CMAKE_MATCH_1}")
            endif()
            if(_name MATCHES "^Svg(Widgets)?d?$")
                set(_module qtsvg)
            elseif(_name IN_LIST _qtbase_libraries)
                set(_module qtbase)
            else()
                set(_module "?")
            endif()
        elseif(_kind STREQUAL "plugin")
            set(_folder "${CMAKE_MATCH_3}")
            # The plugin's name without the prefix lib and the suffix d of a debug build.
            string(REGEX REPLACE "^lib" "" _name "${CMAKE_MATCH_4}")
            if(_folder IN_LIST _qtbase_plugin_folders)
                set(_module qtbase)
            elseif(_folder STREQUAL "imageformats" AND _name MATCHES "^q(gif|ico|jpeg)d?$")
                set(_module qtbase)
            elseif(_folder STREQUAL "imageformats" AND _name MATCHES "^qsvgd?$")
                set(_module qtsvg)
            elseif(_folder STREQUAL "imageformats"
                   AND _name MATCHES "^q(icns|jp2|mng|tga|tiff|wbmp|webp)d?$")
                set(_module qtimageformats)
            elseif(_folder STREQUAL "iconengines" AND _name MATCHES "^qsvgicond?$")
                set(_module qtsvg)
            elseif(_folder STREQUAL "platforminputcontexts"
                   AND _name MATCHES "^(compose|ibus)platforminputcontextplugind?$")
                set(_module qtbase)
            elseif(_folder STREQUAL "wayland-decoration-client" AND _name STREQUAL "bradient")
                set(_module qtbase)
            elseif(_folder STREQUAL "wayland-decoration-client" AND _name STREQUAL "adwaita")
                set(_module qtwayland)
            elseif(_folder STREQUAL "wayland-shell-integration"
                   AND _name MATCHES "^(ivi-shell|qt-shell)$")
                set(_module qtwayland)
            elseif(_folder STREQUAL "wayland-shell-integration"
                   AND _name MATCHES "^(xdg-shell|wl-shell-plugin|fullscreen-shell-v1)$")
                set(_module qtbase)
            else()
                set(_module "?")
            endif()
        elseif(_kind STREQUAL "translation")
            if(_file MATCHES "^([^/]+\\.app/Contents/Resources/)?translations/qtbase_de\\.qm$")
                set(_module qttranslations)
            else()
                set(_module "?")
            endif()
        endif()
        if(_module STREQUAL "?")
            list(APPEND _unknown "${_file}")
        elseif(_module)
            list(APPEND _found ${_module})
            list(APPEND _qt_files "${_module}|${_file}")
        endif()
    endforeach()
    if(_unknown)
        list(JOIN _unknown ", " _unknown)
        message(FATAL_ERROR "STARBENCH_PACKAGE: the package holds Qt files of a module "
            "that cmake/StarbenchPackageFinish.cmake does not know: ${_unknown}. Find "
            "their module, add it to the lists there and to the modules of this system in "
            "cmake/StarbenchDeployQt.cmake (STARBENCH_PACKAGE_QT_MODULES), and check that "
            "packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt covers it.")
    endif()
    list(REMOVE_DUPLICATES _found)
    set(_named ${STARBENCH_QT_MODULES})
    list(SORT _found)
    list(SORT _named)
    if(NOT _found STREQUAL _named)
        message(FATAL_ERROR "STARBENCH_PACKAGE: the notices name the Qt modules '${_named}', "
            "but the package holds files of '${_found}'. Correct the modules of this system in "
            "cmake/StarbenchDeployQt.cmake (STARBENCH_PACKAGE_QT_MODULES) and check that "
            "packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt covers them.")
    endif()
endif()

set(_icu_notice "")
file(GLOB _icu "${_prefix}/lib/libicuuc.so.*")
if(_icu)
    list(GET _icu 0 _icu)
    get_filename_component(_icu_name "${_icu}" NAME)
    string(REGEX MATCH "libicuuc\\.so\\.([0-9]+)" _match "${_icu_name}")
    set(_major "${CMAKE_MATCH_1}")
    file(GLOB _icu_files RELATIVE "${_prefix}/lib" "${_prefix}/lib/libicu*")
    list(JOIN _icu_files ", " _icu_files)
    string(REPEAT "-" 89 _rule)
    string(CONCAT _icu_notice
        "${_rule}\n"
        "ICU ${_major} (International Components for Unicode)\n"
        "  Used for:  Unicode and locale support in Qt, as shared libraries in lib/:\n"
        "             ${_icu_files}\n"
        "  Licence:   the ICU licence (the Unicode licence, with the notices of the parts ICU\n"
        "             contains): licenses/ICU-LICENSE.txt\n"
        "  Source:    https://github.com/unicode-org/icu (release ${_major})\n\n")

    if(EXISTS "${_prefix}/lib/libicuuc.so.73.2" AND _major STREQUAL "73")
        # https://github.com/unicode-org/icu/blob/release-73-2/icu4c/LICENSE
        set(_icu_licence "${CMAKE_CURRENT_LIST_DIR}/../packaging/licenses/ICU-73.2.txt")
        file(READ "${_icu_licence}" _icu_text)
        string(SHA256 _digest "${_icu_text}")
        if(NOT _digest STREQUAL
                "f3005e195ff74d8812cc1f182a1c446fab678d70a10e3dada497585befee5416")
            message(FATAL_ERROR "Unexpected licence for ICU 73.2")
        endif()
        string(REPLACE "ICU 73 (" "ICU 73.2 (" _icu_notice "${_icu_notice}")
        string(REPLACE "(release 73)" "(release-73-2)" _icu_notice "${_icu_notice}")
    else()
        # The licence file moved from icu4c/ to the top of the repository between releases.
        set(_icu_base "https://raw.githubusercontent.com/unicode-org/icu/maint/maint-${_major}")
        set(_icu_licence "${STARBENCH_PACKAGE_WORK_DIR}/ICU-${_major}-LICENSE.txt")
        set(_icu_found FALSE)
        foreach(_attempt 1 2)
            foreach(_path icu4c/LICENSE LICENSE)
                file(DOWNLOAD "${_icu_base}/${_path}" "${_icu_licence}"
                    STATUS _status TIMEOUT 60 TLS_VERIFY ON)
                list(GET _status 0 _code)
                if(_code EQUAL 0)
                    file(READ "${_icu_licence}" _icu_text)
                    string(LENGTH "${_icu_text}" _icu_length)
                    if(_icu_length GREATER 5000 AND _icu_text MATCHES "Unicode, Inc\\.")
                        set(_icu_found TRUE)
                        break()
                    endif()
                endif()
            endforeach()
            if(_icu_found)
                break()
            endif()
        endforeach()
        if(NOT _icu_found)
            message(FATAL_ERROR "STARBENCH_PACKAGE: the licence of ICU ${_major}, which is in the "
                "package, could not be fetched from ${_icu_base} (${_status}). The package must "
                "carry it; try again when the network is available.")
        endif()
    endif()
    foreach(_dir IN LISTS STARBENCH_NOTICES_FILES)
        file(MAKE_DIRECTORY "${_prefix}/${_dir}/licenses")
        configure_file("${_icu_licence}" "${_prefix}/${_dir}/licenses/ICU-LICENSE.txt" COPYONLY)
    endforeach()
endif()
foreach(_dir IN LISTS STARBENCH_NOTICES_FILES)
    set(_file "${_prefix}/${_dir}/THIRD-PARTY-NOTICES.txt")
    if(EXISTS "${_file}")
        file(READ "${_file}" _text)
        string(FIND "${_text}" "${STARBENCH_ICU_MARKER}" _at)
        if(NOT _at EQUAL -1)
            string(REPLACE "${STARBENCH_ICU_MARKER}" "${_icu_notice}" _text "${_text}")
            file(WRITE "${_file}" "${_text}")
        endif()
    endif()
endforeach()

if(STARBENCH_SIGN_BUNDLE)
    set(_bundle "${_prefix}/${STARBENCH_SIGN_BUNDLE}")
    message(STATUS "Signing ${_bundle} ad hoc")
    execute_process(
        COMMAND codesign --force --deep --sign - --timestamp=none "${_bundle}"
        RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "codesign failed on ${_bundle}")
    endif()
    execute_process(
        COMMAND codesign --verify --deep --strict --verbose=2 "${_bundle}"
        RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "The signature of ${_bundle} does not verify")
    endif()
endif()

if(STARBENCH_QT_MODULES)
    file(MAKE_DIRECTORY "${STARBENCH_PACKAGE_WORK_DIR}")
    set(_inventory "")
    foreach(_entry IN LISTS _qt_files)
        string(REPLACE "|" ";" _fields "${_entry}")
        list(GET _fields 0 _module)
        list(GET _fields 1 _file)
        if(_file MATCHES "/(Qt[A-Za-z]+)\\.framework$")
            # Record the actual binary, not the Versions/Current symlink.
            set(_binary "${_prefix}/${_file}/${CMAKE_MATCH_1}")
            file(REAL_PATH "${_binary}" _resolved)
            file(REAL_PATH "${_prefix}" _base)
            file(RELATIVE_PATH _file "${_base}" "${_resolved}")
        endif()
        file(SHA256 "${_prefix}/${_file}" _sha)
        string(APPEND _inventory "${_module}|${_sha}|${_file}\n")
    endforeach()
    file(WRITE "${STARBENCH_PACKAGE_WORK_DIR}/qt-files.txt" "${_inventory}")
endif()

cmake_policy(POP)
