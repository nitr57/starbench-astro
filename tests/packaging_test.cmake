# SPDX-License-Identifier: GPL-3.0-or-later

# Tests of the files that the packages and releases are made from, which need no package build:
#
#   cmake -DMODE=qt_licences -DSOURCE_DIR=<repository> -P packaging_test.cmake
#       The notices of the code of third parties in Qt, the source archives of Qt that a release
#       attaches and the Qt that the package workflow installs are of one Qt release, every
#       entry of the notices has its fields, and the acknowledgements that two of the licences
#       ask a package for are read from them (cmake/StarbenchQtCredits.cmake).
#   cmake -DMODE=package_source -DSOURCE_DIR=<repository> -P packaging_test.cmake
#       What the notices of a package say about where its sources are
#       (cmake/StarbenchPackageSource.cmake): what the workflows give, as given; without it no
#       claim that the build did not check or do. The same for the sources of Qt and their copies.
#   cmake -DMODE=names_notice -DSOURCE_DIR=<repository> -P packaging_test.cmake
#       The sentence on the names of other programs is the same in the README, the About dialog
#       and the notices of a build and of a package.
#   cmake -DMODE=qt_modules -DSOURCE_DIR=<repository> -DWORK_DIR=<folder>
#         -P packaging_test.cmake
#       The last install step of a package (cmake/StarbenchPackageFinish.cmake) accepts the Qt
#       libraries, plugins and translation of the modules the notices name, and stops on those
#       of a module that it does not know or that the notices do not name.
#   cmake -DMODE=third_party_sources -DSOURCE_DIR=<repository> -DWORK_DIR=<folder>
#         -P packaging_test.cmake
#       The archive of the third-party sources is the same, byte for byte, when it is made from
#       the same sources in another folder with other file times and modes, holds the files of
#       each source in its folder, and leaves out git's files. Says "skipped" without GNU tar
#       and xz.

cmake_minimum_required(VERSION 3.24)

if(MODE STREQUAL "qt_licences")
    set(_file "${SOURCE_DIR}/packaging/licenses/qt/THIRD-PARTY-CODE-IN-QT.txt")
    file(STRINGS "${_file}" _version LIMIT_COUNT 1 REGEX "^Qt version: ")
    string(REPLACE "Qt version: " "" _version "${_version}")
    if(NOT _version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "${_file} has no line 'Qt version: <version>'.")
    endif()

    file(STRINGS "${SOURCE_DIR}/.github/workflows/package.yml" _pin
        REGEX "^ *QT_VERSION: \"[0-9.]+\"$")
    string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" _pin "${_pin}")
    if(NOT _pin STREQUAL _version)
        message(FATAL_ERROR "package.yml installs Qt '${_pin}', but ${_file} is written for Qt "
            "${_version}.")
    endif()

    file(STRINGS "${SOURCE_DIR}/packaging/qt-sources.sha256" _sums REGEX "^[0-9a-f]")
    set(_modules "")
    foreach(_line IN LISTS _sums)
        if(NOT _line MATCHES "^[0-9a-f]+  ([a-z0-9]+)-everywhere-src-([0-9.]+[0-9])\\.tar\\.xz$")
            message(FATAL_ERROR "qt-sources.sha256: not a line of sha256sum: ${_line}")
        endif()
        list(APPEND _modules "${CMAKE_MATCH_1}")
        if(NOT CMAKE_MATCH_2 STREQUAL _version)
            message(FATAL_ERROR "qt-sources.sha256 names Qt ${CMAKE_MATCH_2}, not ${_version}.")
        endif()
        string(REGEX MATCH "^[0-9a-f]+" _sum "${_line}")
        string(LENGTH "${_sum}" _length)
        if(NOT _length EQUAL 64)
            message(FATAL_ERROR "qt-sources.sha256: not a SHA-256 sum: ${_line}")
        endif()
    endforeach()
    # The modules whose libraries and plugins some package holds (cmake/StarbenchDeployQt.cmake).
    foreach(_module IN ITEMS qtbase qtsvg qtwayland)
        if(NOT _module IN_LIST _modules)
            message(FATAL_ERROR "qt-sources.sha256 lacks the source archive of ${_module}.")
        endif()
    endforeach()
    # Qt's German translation goes into a package only once its source is listed.
    if(NOT "qttranslations" IN_LIST _modules)
        message(STATUS "Open step: qt-sources.sha256 does not list the source archive of "
            "qttranslations, so the packages leave out Qt's German translation.")
    endif()

    # Every component between the list and the shared texts: its name, where it is in Qt, the
    # packages, the licence, and its text or the number of a shared one; as many as the list
    # counts.
    file(READ "${_file}" _text)
    string(REGEX MATCH "\n([0-9]+) components:\n" _count "${_text}")
    set(_listed "${CMAKE_MATCH_1}")
    string(FIND "${_text}" "\nLicence texts that several components share\n" _end)
    if(_end GREATER -1)
        string(SUBSTRING "${_text}" 0 ${_end} _text)
    endif()
    # The entries are separated by lines of dashes; licence texts can hold such lines too, so
    # the text is walked rather than split into a list.
    string(REPEAT "-" 89 _separator)
    set(_separator "\n${_separator}\n")
    string(LENGTH "${_separator}" _separator_length)
    string(FIND "${_text}" "${_separator}" _at)
    set(_components 0)
    while(_at GREATER -1)
        math(EXPR _start "${_at} + ${_separator_length}")
        string(SUBSTRING "${_text}" ${_start} -1 _text)
        string(FIND "${_text}" "${_separator}" _at)
        if(_at GREATER -1)
            string(SUBSTRING "${_text}" 0 ${_at} _entry)
        else()
            set(_entry "${_text}")
        endif()
        math(EXPR _components "${_components} + 1")
        string(REGEX MATCH "^[^\n]*" _name "${_entry}")
        foreach(_field IN ITEMS In Packages Licence)
            if(NOT _entry MATCHES "\n  ${_field}: +[^ ]")
                message(FATAL_ERROR "${_file}: '${_name}' has no field '${_field}'.")
            endif()
        endforeach()
        if(NOT _entry MATCHES "\n  Packages: +(Linux|Windows|macOS)")
            message(FATAL_ERROR "${_file}: '${_name}' names no package.")
        endif()
        if(NOT _entry MATCHES "\n=== " AND NOT _entry MATCHES "\n  Text: +\\[[0-9]+\\] ")
            message(FATAL_ERROR "${_file}: '${_name}' has no licence text.")
        endif()
    endwhile()
    if(NOT _listed OR NOT _components EQUAL _listed)
        message(FATAL_ERROR "${_file} lists '${_listed}' components but has ${_components}.")
    endif()
    message(STATUS "Qt ${_version}: ${_components} components; notices, source archives "
        "(${_modules}) and package workflow agree")

    # The acknowledgements that the licences of libjpeg-turbo and FreeType ask a package for.
    include("${SOURCE_DIR}/cmake/StarbenchQtCredits.cmake")
    starbench_qt_credits(_credits "${_file}")
    string(CONCAT _expected "This software is based in part on the work of the Independent "
        "JPEG Group. Portions of this software are copyright © [0-9][0-9][0-9][0-9] The "
        "FreeType Project \\(www\\.freetype\\.org\\)\\. All rights reserved\\.")
    if(NOT _credits MATCHES "^${_expected}$")
        message(FATAL_ERROR "The acknowledgements for Qt are not as the licences ask: "
            "'${_credits}'")
    endif()
    message(STATUS "Acknowledgements for Qt: ${_credits}")

elseif(MODE STREQUAL "package_source")
    # What a package says about where its sources are: what the workflows give, as given;
    # without it nothing that the build did not check or do.
    include("${SOURCE_DIR}/cmake/StarbenchPackageSource.cmake")
    set(_repository "https://example.org/starbench")
    set(_commit "0123456789abcdef0123456789abcdef01234567")
    starbench_package_source_text(_given "https://example.org/release" "${_commit}" ""
        1.2.3 "${_repository}")
    starbench_package_source_text(_clean "" "${_commit}" "" 1.2.3 "${_repository}")
    starbench_package_source_text(_changed "" "${_commit}" " M README.md\n" 1.2.3
        "${_repository}")
    starbench_package_source_text(_unknown "" "" "" 1.2.3 "${_repository}")
    starbench_third_party_sources_place(_at "https://example.org/release")
    starbench_third_party_sources_place(_text "an artifact of the run")
    starbench_third_party_sources_place(_default "")
    set(_release "qt/6.1/6.1.2/submodules/")
    starbench_qt_source_text(_qt "qtbase;qtsvg;qtwayland" 6.1.2 "${_release}" "")
    starbench_qt_source_text(_qt_copies "qtbase;qtsvg" 6.1.2 "${_release}"
        "https://example.org/release")
    starbench_qt_source_text(_qt_one qtbase 6.1.2 "${_release}" "an artifact of the run")
    string(CONCAT _told "the build was not told where the source of this package is "
        "published \\(STARBENCH_PACKAGE_SOURCE\\)")
    set(_start "^Starbench 1\\.2\\.3, ")
    set(_expected_given "^https://example\\.org/release$")
    string(CONCAT _expected_clean "${_start}commit ${_commit} of ${_repository}; ${_told}, "
        "and it was not checked that this commit is published there\\.$")
    string(CONCAT _expected_changed "${_start}commit ${_commit} of ${_repository}, with "
        "changes that were not committed, so the commit is not the whole source of this "
        "package; ${_told}\\.$")
    string(CONCAT _expected_unknown "${_start}built from sources without their git history, "
        "so the commit is not known; the project's repository is ${_repository}, and "
        "${_told}\\.$")
    set(_expected_at "^at https://example\\.org/release$")
    set(_expected_text "^an artifact of the run$")
    string(CONCAT _expected_default "^which the build target starbench_third_party_sources of "
        "the build that made this package writes from the sources it used; the build was not "
        "told whether that archive was made or where it is offered "
        "\\(STARBENCH_PACKAGE_THIRD_PARTY_SOURCE\\)$")
    # Qt's own places always; copies (STARBENCH_PACKAGE_QT_SOURCE) only where the build was told
    # of them.
    string(CONCAT _places ", the source of the Qt modules in this package, at "
        "https://download\\.qt\\.io/official_releases/qt/6\\.1/6\\.1\\.2/submodules/ or, once the "
        "release is no longer current, at "
        "https://download\\.qt\\.io/archive/qt/6\\.1/6\\.1\\.2/submodules/")
    set(_src "-everywhere-src-6\\.1\\.2\\.tar\\.xz")
    set(_expected_qt "^qtbase${_src}, qtsvg${_src} and qtwayland${_src}${_places}$")
    string(CONCAT _expected_qt_copies "^qtbase${_src} and qtsvg${_src}${_places}; copies of "
        "these archives: https://example\\.org/release$")
    string(CONCAT _expected_qt_one "^qtbase${_src}${_places}; copies of these archives: an "
        "artifact of the run$")
    # The notices hand over the option.
    file(READ "${SOURCE_DIR}/cmake/StarbenchNotices.cmake" _notices)
    if(NOT _notices MATCHES
       "starbench_qt_source_text\\([^)]*\"\\\${STARBENCH_PACKAGE_QT_SOURCE}\"\\)")
        message(FATAL_ERROR "cmake/StarbenchNotices.cmake does not give "
            "STARBENCH_PACKAGE_QT_SOURCE to starbench_qt_source_text.")
    endif()
    foreach(_name IN ITEMS given clean changed unknown at text default qt qt_copies qt_one)
        if(NOT "${_${_name}}" MATCHES "${_expected_${_name}}")
            message(FATAL_ERROR "${_name}: '${_${_name}}' does not match "
                "'${_expected_${_name}}'")
        endif()
    endforeach()
    foreach(_name IN ITEMS _clean _changed _unknown _default)
        if("${${_name}}" MATCHES "made with this package|/tree/")
            message(FATAL_ERROR "${_name} claims what the build did not check: ${${_name}}")
        endif()
    endforeach()
    message(STATUS "the texts on the sources of a package say what the build knows")

elseif(MODE STREQUAL "names_notice")
    # The sentence on the names of other programs is the same in the README, the About dialog
    # and the notices of a build and of a package; line breaks and the joints of string
    # literals do not count.
    string(CONCAT _sentence
        "The names of other programs, products and their makers in the program and its "
        "documentation say what Starbench works with or where a method it uses is described. "
        "They belong to their owners, some of them as trade marks. Starbench is not connected "
        "with these makers, and they have not endorsed it.")
    foreach(_name IN ITEMS README.md app/src/about_dialog.cpp cmake/StarbenchNotices.cmake
            cmake/StarbenchPackaging.cmake)
        file(READ "${SOURCE_DIR}/${_name}" _text)
        # The joints of adjacent string literals ("...\n" "..." in CMake, "..." "..." in C++).
        string(REGEX REPLACE "\\\\n\"[ \n]*\"" " " _text "${_text}")
        string(REGEX REPLACE "\"[ \n]*\"" "" _text "${_text}")
        string(REGEX REPLACE "[ \n]+" " " _text "${_text}")
        string(FIND "${_text}" "${_sentence}" _at)
        if(_at EQUAL -1)
            message(FATAL_ERROR "${_name} does not have the sentence on the names of other "
                "programs as the others have it:\n${_sentence}")
        endif()
    endforeach()
    message(STATUS "the sentence on the names of other programs is the same in all four places")

elseif(MODE STREQUAL "qt_modules")
    # The last install step of a package (cmake/StarbenchPackageFinish.cmake) on made-up
    # installations: it accepts the Qt libraries and plugins of the modules the notices name, and
    # stops on one of a module that the notices do not name or that it does not know.
    file(REMOVE_RECURSE "${WORK_DIR}")
    set(_linux lib/libQt6Core.so.6 lib/libQt6Gui.so.6.10.3 lib/libQt6Svg.so.6
        lib/libQt6WaylandClient.so.6 plugins/platforms/libqxcb.so
        plugins/platforms/libqwayland.so plugins/imageformats/libqjpeg.so
        plugins/imageformats/libqsvg.so plugins/iconengines/libqsvgicon.so
        plugins/platforminputcontexts/libcomposeplatforminputcontextplugin.so
        plugins/wayland-shell-integration/libxdg-shell.so
        plugins/wayland-shell-integration/libqt-shell.so
        plugins/wayland-decoration-client/libbradient.so
        plugins/wayland-decoration-client/libadwaita.so)
    set(_windows Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll Qt6Svg.dll starbench.exe
        starbench-cli.exe platforms/qwindows.dll styles/qmodernwindowsstyle.dll
        imageformats/qjpeg.dll imageformats/qsvg.dll iconengines/qsvgicon.dll
        tls/qschannelbackend.dll)
    # Each case: its name, the modules the notices name, the files, and what is expected: "ok"
    # or a part of the error.
    set(_linux_modules qtbase qtsvg qtwayland)
    set(_windows_modules qtbase qtsvg)
    # Qt's German translation, in the folder for it; one the notices do not name, one in another
    # folder and one of another language or catalogue stop the package.
    set(_german_modules ${_linux_modules} qttranslations)
    set(_german ${_linux} translations/qtbase_de.qm)
    set(_german_expected ok)
    set(_german_bundle_modules qtbase qttranslations)
    set(_german_bundle Starbench.app/Contents/Frameworks/QtCore.framework/QtCore
        Starbench.app/Contents/Resources/translations/qtbase_de.qm)
    set(_german_bundle_expected ok)
    set(_german_missing_modules ${_german_modules})
    set(_german_missing ${_linux})
    set(_german_missing_expected "but the package holds")
    set(_german_unnamed_modules ${_linux_modules})
    set(_german_unnamed ${_german})
    set(_german_unnamed_expected "but the package holds")
    set(_german_elsewhere_modules ${_german_modules})
    set(_german_elsewhere ${_linux} bin/translations/qtbase_de.qm)
    set(_german_elsewhere_expected "does not know")
    set(_other_language_modules ${_german_modules})
    set(_other_language ${_german} translations/qt_fr.qm)
    set(_other_language_expected "does not know")
    set(_qml_plugin_modules ${_linux_modules})
    set(_qml_plugin ${_linux} plugins/qmltooling/libqmldbg_server.so)
    set(_qml_library_modules ${_windows_modules})
    set(_qml_library ${_windows} Qt6Qml.dll)
    set(_input_method_modules ${_linux_modules})
    set(_input_method ${_linux} plugins/platforminputcontexts/libqtvirtualkeyboardplugin.so)
    set(_image_formats_modules ${_windows_modules})
    set(_image_formats ${_windows} imageformats/qtiff.dll)
    set(_linux_expected ok)
    set(_windows_expected ok)
    set(_qml_plugin_expected "does not know")
    set(_qml_library_expected "does not know")
    set(_input_method_expected "does not know")
    set(_image_formats_expected "but the package holds")
    # Keep the mock system separate from the "windows" case on case-insensitive volumes.
    set(_system_root "${WORK_DIR}/mock-system")
    file(WRITE "${_system_root}/System32/icuuc.dll" "system ICU")
    set(_system_icu_modules ${_windows_modules})
    set(_system_icu ${_windows} icuuc.dll)
    set(_system_icu_expected ok)
    foreach(_case IN ITEMS runtime nested installer other_icu nested_icu)
        set(_${_case}_modules ${_windows_modules})
        set(_${_case}_expected "Unexpected Windows binary")
    endforeach()
    set(_runtime ${_windows} MSVCP140.dll)
    set(_nested ${_windows} plugins/platforms/vcruntime140_1.DLL)
    set(_installer ${_windows} vc_redist.x64.exe)
    set(_other_icu ${_windows} icuuc.dll)
    set(_nested_icu ${_windows} plugins/platforms/icuuc.dll)
    foreach(_name IN ITEMS linux windows qml_plugin qml_library input_method image_formats
                           runtime nested installer system_icu other_icu nested_icu
                           german german_bundle german_missing german_unnamed
                           german_elsewhere other_language)
        set(_root "${WORK_DIR}/${_name}")
        set(_msvc OFF)
        if(_${_name}_modules STREQUAL _windows_modules)
            set(_msvc ON)
        endif()
        foreach(_file IN LISTS _${_name} ITEMS licenses/qt/THIRD-PARTY-CODE-IN-QT.txt)
            file(WRITE "${_root}/${_file}" "")
        endforeach()
        if(_name STREQUAL "system_icu")
            file(WRITE "${_root}/icuuc.dll" "system ICU")
        elseif(_name STREQUAL "nested_icu")
            file(WRITE "${_root}/plugins/platforms/icuuc.dll" "system ICU")
        endif()
        file(WRITE "${WORK_DIR}/${_name}.cmake"
            "set(ENV{SystemRoot} \"${_system_root}\")\n"
            "set(STARBENCH_NOTICES_FILES .)\n"
            "set(STARBENCH_MSVC_PACKAGE ${_msvc})\n"
            "set(STARBENCH_QT_MODULES \"${_${_name}_modules}\")\n"
            "set(STARBENCH_ICU_MARKER \"@STARBENCH_ICU_NOTICE@\")\n"
            "set(STARBENCH_SIGN_BUNDLE \"\")\n"
            "set(STARBENCH_PACKAGE_WORK_DIR \"${WORK_DIR}\")\n"
            "include(\"${SOURCE_DIR}/cmake/StarbenchPackageFinish.cmake\")\n")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env --unset=DESTDIR "${CMAKE_COMMAND}"
                "-DCMAKE_INSTALL_PREFIX=${_root}" -P "${WORK_DIR}/${_name}.cmake"
            RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _output)
        string(REGEX REPLACE "[ \n]+" " " _output "${_output}")
        set(_expected "${_${_name}_expected}")
        if(_expected STREQUAL "ok")
            if(NOT _result EQUAL 0)
                message(FATAL_ERROR "${_name}: the finish step failed: ${_output}")
            endif()
            if(_name STREQUAL "system_icu" AND
               (EXISTS "${_root}/icuuc.dll" OR NOT EXISTS "${_system_root}/System32/icuuc.dll"))
                message(FATAL_ERROR "${_name}: only the staged copy of system ICU should be removed")
            endif()
        elseif(_result EQUAL 0)
            message(FATAL_ERROR "${_name}: the finish step accepted the package")
        else()
            string(FIND "${_output}" "${_expected}" _at)
            if(_at EQUAL -1)
                message(FATAL_ERROR "${_name}: the finish step failed otherwise: ${_output}")
            endif()
        endif()
    endforeach()
    message(STATUS "the finish step knows the modules of the Qt libraries and plugins")

elseif(MODE STREQUAL "third_party_sources")
    find_program(_tar NAMES gtar tar)
    find_program(_xz NAMES xz)
    if(_tar)
        execute_process(COMMAND "${_tar}" --version OUTPUT_VARIABLE _tar_version ERROR_QUIET)
    endif()
    if(NOT _xz OR NOT _tar_version MATCHES "GNU tar")
        # The test's SKIP_REGULAR_EXPRESSION.
        message(STATUS "GNU tar or xz is missing; skipped")
        return()
    endif()

    # The same two sources in two places, made at other times with other modes; one of them
    # has git's folder, and a file that git would ignore needs a checkout, so none here.
    file(REMOVE_RECURSE "${WORK_DIR}")
    foreach(_place IN ITEMS one two)
        set(_root "${WORK_DIR}/${_place}")
        file(MAKE_DIRECTORY "${_root}/alpha-src/sub" "${_root}/beta-src/.git")
        file(WRITE "${_root}/alpha-src/LICENSE" "alpha licence\n")
        file(WRITE "${_root}/alpha-src/sub/code.c" "int alpha;\n")
        file(WRITE "${_root}/beta-src/beta.h" "#define BETA 1\n")
        file(WRITE "${_root}/beta-src/.git/HEAD" "ref: refs/heads/${_place}\n")
        if(_place STREQUAL "two")
            file(TOUCH "${_root}/alpha-src/LICENSE")
            file(CHMOD "${_root}/alpha-src/sub/code.c" PERMISSIONS OWNER_READ OWNER_WRITE
                GROUP_READ GROUP_WRITE WORLD_READ WORLD_WRITE)
            execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1)
            file(TOUCH "${_root}/beta-src/beta.h")
        endif()
        file(WRITE "${_root}/sources.txt"
            "beta-2.0|${_root}/beta-src||Beta|2.0|https://example.org/beta\n"
            "alpha-1.0|${_root}/alpha-src||Alpha|1.0|https://example.org/alpha\n")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env SOURCE_DATE_EPOCH=1700000000
                "${CMAKE_COMMAND}" "-DLIST=${_root}/sources.txt" -DNAME=starbench-1.2.3-test
                "-DOUTPUT=${_root}/out/test.tar.xz" -DSTARBENCH_VERSION=1.2.3
                -P "${SOURCE_DIR}/cmake/StarbenchThirdPartySources.cmake"
            RESULT_VARIABLE _result)
        if(NOT _result EQUAL 0)
            message(FATAL_ERROR "the archive of ${_place} was not made")
        endif()
        file(SHA256 "${_root}/out/test.tar.xz" _sha_${_place})
    endforeach()
    if(NOT _sha_one STREQUAL _sha_two)
        message(FATAL_ERROR "the two archives differ: ${_sha_one} and ${_sha_two}")
    endif()

    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env TZ=UTC "${_tar}" --list --verbose --numeric-owner
            --file "${WORK_DIR}/one/out/test.tar.xz"
        OUTPUT_VARIABLE _listing RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "the archive cannot be listed")
    endif()
    foreach(_member IN ITEMS
            "starbench-1.2.3-test/README.txt"
            "starbench-1.2.3-test/alpha-1.0/LICENSE"
            "starbench-1.2.3-test/alpha-1.0/sub/code.c"
            "starbench-1.2.3-test/beta-2.0/beta.h")
        if(NOT _listing MATCHES " ${_member}\n")
            message(FATAL_ERROR "${_member} is not in the archive:\n${_listing}")
        endif()
    endforeach()
    if(_listing MATCHES "\\.git" OR _listing MATCHES "-src")
        message(FATAL_ERROR "the archive holds git's files or the folders' own names:\n"
            "${_listing}")
    endif()
    if(NOT _listing MATCHES "-rw-r--r-- 0/0 " OR _listing MATCHES "rw-rw" OR
       NOT _listing MATCHES "2023-11-14")
        message(FATAL_ERROR "owners, modes or times are not those of the archive:\n${_listing}")
    endif()
    message(STATUS "the archive is reproducible: ${_sha_one}")
else()
    message(FATAL_ERROR "packaging_test.cmake: unknown MODE '${MODE}'")
endif()
