# SPDX-License-Identifier: GPL-3.0-or-later

# The notices of a build: the software and data of other authors that its programs contain or
# use, each with its version, what it is used for, its licence, where its source is and the
# licence texts. This is the one list behind THIRD-PARTY-NOTICES.txt of a package
# (cmake/StarbenchPackaging.cmake, which includes this file after every library of the build has
# been found or fetched) and behind what the programs show: Help › Licences of the graphical
# program and `starbench-cli licences`, from a table compiled into the engine
# (starbench/notices.h) that is generated here with Starbench's own LICENSE and AUTHORS.
#
# The list holds what this build has: a library built from fetched sources as compiled into the
# programs, with the version git gives its sources; a library installed on the build machine with
# the version its package gave (starbench_record_installed in cmake/StarbenchFetch.cmake); Qt and
# the font only with the graphical program; the run-time libraries of the compiler where a
# package carries them.
#
# The licence texts of the libraries are copies of the files of the pinned releases, in
# packaging/licenses/<library>/ under the paths the releases have them, so that a build with
# installed libraries shows them too. When a library is built from fetched sources, its files are
# compared with these copies: a release with another text stops the configuration until the copy
# is updated, so that the notices never show a text the programs do not have.
#
# Results, besides the variables below:
#   notices/THIRD-PARTY-NOTICES.txt  in the build folder: the notices of this build, written as a
#                                    package writes them (the tests compare the programs' table
#                                    with it)
#   notices/notices_data.cpp         the table, compiled into starbench_engine
#
# STARBENCH_NOTICE_IDS lists the entries by identifier, in the order of the notices; for each,
# STARBENCH_NOTICE_<id>_NAME, _VERSION, _LICENCE (short, such as "MIT"), _ENTRY (the entry of the
# notices from the name to the source, ending with a line break), _TEXTS (the licence texts as
# "<kind>|<title>|<file>", kind "appended" for a text that follows at the end of the notices and
# "installed" for one that a package puts into licenses/, into the subfolder its file has under
# packaging/licenses) and _PROGRAM_LICENCE (ON where the GNU GPL of Starbench applies too).
#
# Sources of a package: a package names the place of its own source (STARBENCH_PACKAGE_SOURCE)
# and, for every library compiled into the programs from fetched sources, the folder of
# STARBENCH_THIRD_PARTY_SOURCES_FILE that holds the source it was built from, and where that
# archive is offered (STARBENCH_PACKAGE_THIRD_PARTY_SOURCE); cmake/StarbenchPackaging.cmake sets
# these before it includes this file and makes the archive from the list in the global property
# STARBENCH_THIRD_PARTY_SOURCES ("<folder>|<source dir>|<commit>|<title>|<version>|<upstream>").

include_guard(GLOBAL)

include(FetchContent)
find_package(Git QUIET)

set(STARBENCH_NOTICES_DIR "${PROJECT_BINARY_DIR}/notices")
set(STARBENCH_NOTICES_RULE
    "-----------------------------------------------------------------------------------------\n")
set(STARBENCH_NOTICE_IDS "")
set(_starbench_notices_licences "${PROJECT_SOURCE_DIR}/packaging/licenses")
set_property(GLOBAL PROPERTY STARBENCH_THIRD_PARTY_SOURCES "")

# The notices of the code of third parties in Qt that a package carries
# (packaging/licenses/qt/generate.py; cmake/StarbenchDeployQt.cmake checks its Qt release).
set(STARBENCH_QT_LICENCE_FILE "${_starbench_notices_licences}/qt/THIRD-PARTY-CODE-IN-QT.txt")

# _starbench_notices_wrap(<out> <first> <indent> <text>)
#
# <text> as lines of at most 89 characters, the first starting with <first>, the others with
# <indent>; ends with a line break.
function(_starbench_notices_wrap out first indent text)
    # The text may come in several arguments, which are joined as they are.
    set(_text "${text}")
    if(ARGC GREATER 4)
        math(EXPR _last "${ARGC} - 1")
        foreach(_index RANGE 4 ${_last})
            string(APPEND _text "${ARGV${_index}}")
        endforeach()
    endif()
    # A semicolon would separate list elements: it is kept as a marker of one character's
    # length until the lines are made.
    string(REPLACE ";" "|" _text "${_text}")
    string(REGEX REPLACE "[ \n]+" ";" _words "${_text}")
    set(_result "")
    set(_line "${first}")
    set(_empty TRUE)
    foreach(_word IN LISTS _words)
        if(_word STREQUAL "")
            continue()
        endif()
        string(LENGTH "${_line} ${_word}" _length)
        if(_empty)
            string(APPEND _line "${_word}")
            set(_empty FALSE)
        elseif(_length GREATER 89)
            string(APPEND _result "${_line}\n")
            set(_line "${indent}${_word}")
        else()
            string(APPEND _line " ${_word}")
        endif()
    endforeach()
    string(REPLACE "|" ";" _result "${_result}${_line}\n")
    set(${out} "${_result}" PARENT_SCOPE)
endfunction()

# Version of the sources in <source_dir> as git describes them, in <out>, and their commit in
# <commit_out> (both empty when they are not a git checkout).
function(_starbench_source_version out commit_out source_dir)
    set(_version "")
    set(_commit "")
    if(GIT_FOUND AND EXISTS "${source_dir}/.git")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${source_dir}" describe --tags --always
            OUTPUT_VARIABLE _version
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${source_dir}" rev-parse HEAD
            OUTPUT_VARIABLE _commit
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
        if(_commit AND NOT _version STREQUAL _commit AND NOT _commit MATCHES "^${_version}")
            string(APPEND _version " (commit ${_commit})")
        endif()
    endif()
    set(${out} "${_version}" PARENT_SCOPE)
    set(${commit_out} "${_commit}" PARENT_SCOPE)
endfunction()

# The version of a library that libXISF bundles, read from its header in <dir>: "lz4" from
# lz4/lz4.h, "pugixml" from pugixml/pugixml.hpp.
function(_starbench_bundled_version out library dir)
    set(_version "")
    if(library STREQUAL "lz4")
        set(_header "${dir}/lz4/lz4.h")
        if(EXISTS "${_header}")
            file(STRINGS "${_header}" _lines
                REGEX "^#define LZ4_VERSION_(MAJOR|MINOR|RELEASE) +[0-9]+")
            foreach(_part IN ITEMS MAJOR MINOR RELEASE)
                if(_lines MATCHES "LZ4_VERSION_${_part} +([0-9]+)")
                    list(APPEND _version "${CMAKE_MATCH_1}")
                endif()
            endforeach()
            list(LENGTH _version _count)
            if(_count EQUAL 3)
                list(JOIN _version "." _version)
            else()
                set(_version "")
            endif()
        endif()
    elseif(library STREQUAL "pugixml")
        set(_header "${dir}/pugixml/pugixml.hpp")
        if(EXISTS "${_header}")
            # major * 1000 + minor * 10 + patch since pugixml 1.10.
            file(STRINGS "${_header}" _lines REGEX "define PUGIXML_VERSION [0-9]+")
            set(_number 0)
            if(_lines MATCHES "PUGIXML_VERSION ([0-9]+)")
                set(_number "${CMAKE_MATCH_1}")
            endif()
            if(_number GREATER_EQUAL 1100)
                math(EXPR _major "${_number} / 1000")
                math(EXPR _minor "(${_number} % 1000) / 10")
                math(EXPR _patch "${_number} % 10")
                set(_version "${_major}.${_minor}")
                if(_patch GREATER 0)
                    string(APPEND _version ".${_patch}")
                endif()
            endif()
        endif()
    endif()
    if(NOT _version)
        message(FATAL_ERROR "Notices: the version of ${library} that libXISF bundles could not "
            "be read from ${_header}; check _starbench_bundled_version in "
            "cmake/StarbenchNotices.cmake.")
    endif()
    set(${out} "${_version}" PARENT_SCOPE)
endfunction()

# _starbench_notices_add(<id> <name> <version> <licence> <entry> <program licence>
#                        [<kind> <title> <file>]...)
#
# Adds an entry to the list; <kind> is "appended" or "installed" (see above).
function(_starbench_notices_add id name version licence entry program_licence)
    set(_texts "")
    set(_rest ${ARGN})
    list(LENGTH _rest _count)
    while(_count GREATER 0)
        list(POP_FRONT _rest _kind _title _file)
        if(NOT EXISTS "${_file}")
            message(FATAL_ERROR "Notices: the licence text ${_file} of ${name} is missing.")
        endif()
        list(APPEND _texts "${_kind}|${_title}|${_file}")
        set_property(DIRECTORY "${PROJECT_SOURCE_DIR}" APPEND PROPERTY
            CMAKE_CONFIGURE_DEPENDS "${_file}")
        list(LENGTH _rest _count)
    endwhile()
    set(_ids ${STARBENCH_NOTICE_IDS})
    list(APPEND _ids "${id}")
    set(STARBENCH_NOTICE_IDS "${_ids}" PARENT_SCOPE)
    set(STARBENCH_NOTICE_${id}_NAME "${name}" PARENT_SCOPE)
    set(STARBENCH_NOTICE_${id}_VERSION "${version}" PARENT_SCOPE)
    set(STARBENCH_NOTICE_${id}_LICENCE "${licence}" PARENT_SCOPE)
    set(STARBENCH_NOTICE_${id}_ENTRY "${entry}" PARENT_SCOPE)
    set(STARBENCH_NOTICE_${id}_TEXTS "${_texts}" PARENT_SCOPE)
    set(STARBENCH_NOTICE_${id}_PROGRAM_LICENCE "${program_licence}" PARENT_SCOPE)
endfunction()

# _starbench_notices_library(<id> <FetchContent name> <title> <used for> <licence>
#                            <licence line> <upstream> <copies>
#                            [PROGRAM_LICENCE] [<licence file>...]
#                            [BUNDLED_IN <id> <folder>])
#
# Adds a library that the build compiled from fetched sources or uses as installed on the build
# machine, and nothing if it uses neither. The licence files are paths relative to the sources of
# the release and to <copies>, the folder of their copies in packaging/licenses. BUNDLED_IN: a
# library whose copy lies in <folder> of the sources of the entry <id>, added only when that
# library is built from fetched sources (the libraries that libXISF bundles); its version is read
# from its own header there.
function(_starbench_notices_library id fetch_name title used_for licence licence_line upstream
         copies)
    cmake_parse_arguments(PARSE_ARGV 8 _option "PROGRAM_LICENCE" "" "BUNDLED_IN")
    set(_files ${_option_UNPARSED_ARGUMENTS})
    FetchContent_GetProperties(${fetch_name})
    string(TOLOWER "${fetch_name}" _lower)
    get_property(_installed GLOBAL PROPERTY STARBENCH_INSTALLED_${fetch_name} SET)
    set(_name "${title}")
    set(_heading "")
    if(${_lower}_POPULATED)
        set(_dir "${${_lower}_SOURCE_DIR}")
        if(_option_BUNDLED_IN)
            list(GET _option_BUNDLED_IN 0 _parent)
            list(GET _option_BUNDLED_IN 1 _subfolder)
            _starbench_bundled_version(_version ${_subfolder} "${_dir}")
            set(_parent_name "${STARBENCH_NOTICE_${_parent}_NAME}")
            set(_parent_version "${STARBENCH_NOTICE_${_parent}_VERSION}")
            set(_heading "${title} ${_version}, as bundled with ${_parent_name} ${_parent_version}")
            # The list of the programs shows "<name> <version>": the library's own version,
            # then the release of libXISF it came with.
            string(REGEX REPLACE " \\(commit [0-9a-f]+\\)$" "" _parent_release
                "${_parent_version}")
            set(_version "${_version}, as bundled with ${_parent_name} ${_parent_release}")
            set(_folder "${STARBENCH_NOTICE_${_parent}_FOLDER}/${_subfolder}")
            string(CONCAT _upstream_text "${upstream}; the copy that ${_parent_name} bundles is "
                "its folder ${_subfolder} (${STARBENCH_NOTICE_${_parent}_UPSTREAM})")
        else()
            _starbench_source_version(_version _commit "${_dir}")
            string(REGEX REPLACE " .*" "" _folder "${_version}")
            string(REGEX REPLACE "[^A-Za-z0-9._-]" "-" _folder "${id}-${_folder}")
            string(REGEX REPLACE "-$" "" _folder "${_folder}")
            set_property(GLOBAL APPEND PROPERTY STARBENCH_THIRD_PARTY_SOURCES
                "${_folder}|${_dir}|${_commit}|${title}|${_version}|${upstream}")
            set(_upstream_text "${upstream}")
        endif()
        foreach(_file IN LISTS _files)
            if(NOT EXISTS "${_dir}/${_file}")
                message(FATAL_ERROR "Notices: the licence file ${_file} of ${title} is missing "
                    "from ${_dir}; check its entry in cmake/StarbenchNotices.cmake.")
            endif()
            file(READ "${_dir}/${_file}" _theirs)
            file(READ "${copies}/${_file}" _ours)
            string(REPLACE "\r\n" "\n" _theirs "${_theirs}")
            string(REPLACE "\r\n" "\n" _ours "${_ours}")
            if(NOT _theirs STREQUAL _ours)
                message(FATAL_ERROR "Notices: the licence file ${_file} of ${title} in "
                    "${_dir} differs from its copy in ${copies}, which the notices and the "
                    "programs show. Copy the new text there and check the licence of the "
                    "entry in cmake/StarbenchNotices.cmake.")
            endif()
        endforeach()
        set(_how "${used_for}, compiled into the programs")
        set(_where "\n             (the text follows at the end of this file)")
        # A package names the folder of the archive of third-party sources that holds the
        # source it was built from, and where the archive is.
        if(STARBENCH_PACKAGE AND STARBENCH_THIRD_PARTY_SOURCES_FILE)
            string(APPEND _upstream_text "; the source this package was built from is the "
                "folder ${_folder} of ${STARBENCH_THIRD_PARTY_SOURCES_FILE}, "
                "${STARBENCH_THIRD_PARTY_SOURCES_PLACE}")
        endif()
    elseif(_installed AND NOT _option_BUNDLED_IN)
        get_property(_version GLOBAL PROPERTY STARBENCH_INSTALLED_${fetch_name})
        # The Vulkan headers are compiled in, so the package needs nothing of them.
        if(STARBENCH_PACKAGE AND NOT fetch_name STREQUAL "vulkan_headers")
            message(WARNING "STARBENCH_PACKAGE: ${title} is used from the build machine, not "
                "built from source. The package then needs it on the user's machine as well; "
                "build it from source with the STARBENCH_FETCH_* option of ${title} (see "
                "docs/developer/building.md).")
        endif()
        set(_how "${used_for};\n             the library installed on the build machine")
        string(CONCAT _where "\n             (the text follows at the end of this file; it is the "
            "text of the release\n             that the build fetches when none is installed)")
        set(_upstream_text "${upstream}")
        set(_folder "")
    else()
        return()
    endif()
    if(NOT _files)
        set(_where "")
    endif()
    set(_texts "")
    foreach(_file IN LISTS _files)
        list(APPEND _texts appended "${title}: ${_file}" "${copies}/${_file}")
    endforeach()
    if(id STREQUAL "glslang" AND _folder)
        list(APPEND _texts appended "glslang: COPYRIGHT.txt" "${copies}/COPYRIGHT.txt")
    elseif(id STREQUAL "libraw" AND _folder)
        list(APPEND _texts appended "LibRaw: INCLUDED-CODE.txt" "${copies}/INCLUDED-CODE.txt")
    elseif(id STREQUAL "libtiff" AND _folder)
        list(APPEND _texts appended "libtiff: INCLUDED-CODE.txt" "${copies}/INCLUDED-CODE.txt")
    endif()
    if(NOT _heading)
        set(_heading "${title} ${_version}")
    endif()
    _starbench_notices_wrap(_source "  Source:    " "             " "${_upstream_text}")
    string(CONCAT _entry "${_heading}\n"
        "  Used for:  ${_how}\n"
        "  Licence:   ${licence_line}${_where}\n"
        "${_source}")
    if(_folder AND id STREQUAL "libxisf")
        string(APPEND _entry "  Copyright (C) 2026 Dušan Poizl\n")
    elseif(_folder AND id STREQUAL "vulkan-headers")
        string(APPEND _entry
            "  Copyright 2014-2026 The Khronos Group Inc. (vk_platform.h)\n"
            "  Copyright 2015-2026 The Khronos Group Inc. (core and video headers)\n")
    endif()
    set(_program_licence OFF)
    if(_option_PROGRAM_LICENCE)
        set(_program_licence ON)
    endif()
    string(STRIP "${_version}" _version)
    _starbench_notices_add("${id}" "${_name}" "${_version}" "${licence}" "${_entry}"
        ${_program_licence} ${_texts})
    set(STARBENCH_NOTICE_${id}_FOLDER "${_folder}" PARENT_SCOPE)
    set(STARBENCH_NOTICE_${id}_UPSTREAM "${upstream}" PARENT_SCOPE)
    foreach(_variable IN ITEMS IDS ${id}_NAME ${id}_VERSION ${id}_LICENCE ${id}_ENTRY ${id}_TEXTS
            ${id}_PROGRAM_LICENCE)
        set(STARBENCH_NOTICE_${_variable} "${STARBENCH_NOTICE_${_variable}}" PARENT_SCOPE)
    endforeach()
endfunction()

# --- The entries, in the order of the notices ------------------------------------------------

# Qt and the interface font, with the graphical program. A package names the Qt release it copied
# (STARBENCH_PACKAGE_QT_VERSION, from cmake/StarbenchDeployQt.cmake), the source archives of the
# Qt modules it holds (STARBENCH_PACKAGE_QT_MODULES) and where they are, and carries the notices
# of the code of third parties in Qt (STARBENCH_QT_LICENCE_FILE, written for that release); a
# build without a package uses the Qt it was built with.
get_property(_starbench_qt_version GLOBAL PROPERTY STARBENCH_PACKAGE_QT_VERSION)
get_property(_starbench_qt_modules GLOBAL PROPERTY STARBENCH_PACKAGE_QT_MODULES)
get_property(_starbench_qt_sbom GLOBAL PROPERTY STARBENCH_PACKAGE_QT_SBOM)
get_property(_starbench_qt_built GLOBAL PROPERTY STARBENCH_QT_VERSION)
if(_starbench_qt_version OR (STARBENCH_WITH_APP AND _starbench_qt_built))
    set(_starbench_qt_packaged "${_starbench_qt_version}")
    if(NOT _starbench_qt_version)
        set(_starbench_qt_version "${_starbench_qt_built}")
    endif()
    string(REGEX MATCH "^[0-9]+\\.[0-9]+" _starbench_qt_series "${_starbench_qt_version}")
    set(_starbench_qt_release "qt/${_starbench_qt_series}/${_starbench_qt_version}/submodules/")
    set(_starbench_qt_texts "")
    if(_starbench_qt_packaged)
        include("${CMAKE_CURRENT_LIST_DIR}/StarbenchPackageSource.cmake")
        starbench_qt_source_text(_starbench_text "${_starbench_qt_modules}"
            "${_starbench_qt_version}" "${_starbench_qt_release}"
            "${STARBENCH_PACKAGE_QT_SOURCE}")
        _starbench_notices_wrap(_starbench_source "  Source:    " "             "
            "${_starbench_text}")
        string(CONCAT _starbench_text "The program uses Qt's libraries and plugins as shared "
            "libraries. Their code is unchanged. Packaging may set their library paths; on macOS "
            "it also removes local symbols and renews the signatures. You may replace them with "
            "your own build of Qt "
            "${_starbench_qt_version}, including compatible modifications. You may reverse "
            "engineer the program to debug changes to Qt. "
            "Qt contains code of third parties under their own "
            "licences: licenses/qt/THIRD-PARTY-CODE-IN-QT.txt names each with its licence "
            "text")
        if(_starbench_qt_sbom)
            string(APPEND _starbench_text ", and licenses/qt holds Qt's software bills of "
                "materials (SPDX documents) of these modules.")
        else()
            string(APPEND _starbench_text ".")
        endif()
        _starbench_notices_wrap(_starbench_more "  " "  " "${_starbench_text}")
        # The acknowledgements that two of these licences ask a package to carry.
        include("${CMAKE_CURRENT_LIST_DIR}/StarbenchQtCredits.cmake")
        starbench_qt_credits(_starbench_text "${STARBENCH_QT_LICENCE_FILE}")
        _starbench_notices_wrap(_starbench_credit "  Credit:    " "             "
            "${_starbench_text}")
        string(APPEND _starbench_more "${_starbench_credit}")
        string(CONCAT _starbench_qt_text
            "Qt ${_starbench_qt_version}\n"
            "  Used for:  the graphical program: the Qt libraries and Qt plugins in this package\n"
            "  Licence:   LGPL-3.0-only: licenses/LGPL-3.0.txt, which adds permissions to the\n"
            "             GNU General Public License version 3 in LICENSE.txt\n"
            "${_starbench_source}${_starbench_more}")
        set(_starbench_qt_kind installed)
        list(APPEND _starbench_qt_texts installed
            "Qt: code of third parties in Qt: qt/THIRD-PARTY-CODE-IN-QT.txt"
            "${STARBENCH_QT_LICENCE_FILE}")
        # Qt's German translation, a file of qttranslations, has a licence of its own. Qt's bill
        # of materials of the module names it ("BSD-3-Clause" beside Qt's commercial licence).
        if("qttranslations" IN_LIST _starbench_qt_modules)
            _starbench_notices_wrap(_starbench_text "  " "  "
                "The German translation of Qt's own texts, the file qtbase_de.qm of the module "
                "qttranslations, unchanged, is under another licence, BSD-3-Clause: "
                "licenses/qt/BSD-3-Clause.txt.")
            string(APPEND _starbench_qt_text "${_starbench_text}")
            list(APPEND _starbench_qt_texts installed
                "Qt: German translation of Qt's texts: qt/BSD-3-Clause.txt"
                "${_starbench_notices_licences}/qt/BSD-3-Clause.txt")
        endif()
        # Qt6::Core links Qt's start-up code (WinMain) statically into a graphical program for
        # Windows. It is not under the LGPL of the libraries.
        if(WIN32)
            _starbench_notices_wrap(_starbench_text "  " "  "
                "Qt's start-up code for Windows, QtEntryPoint, is compiled into starbench.exe and "
                "is under another licence, BSD-3-Clause: licenses/qt/QtEntryPoint.txt.")
            string(APPEND _starbench_qt_text "${_starbench_text}")
            list(APPEND _starbench_qt_texts installed
                "Qt: start-up code for Windows: qt/QtEntryPoint.txt"
                "${_starbench_notices_licences}/qt/QtEntryPoint.txt")
        endif()
    else()
        string(CONCAT _starbench_qt_text
            "Qt ${_starbench_qt_version}\n"
            "  Used for:  the graphical program: the Qt libraries it was built with, as shared\n"
            "             libraries of the build machine\n"
            "  Licence:   LGPL-3.0-only (the text follows at the end of this file), which adds\n"
            "             permissions to the GNU General Public License version 3 in LICENSE.txt\n"
            "  Source:    qtbase-everywhere-src-${_starbench_qt_version} and the other Qt "
            "modules, at\n"
            "             https://download.qt.io/official_releases/${_starbench_qt_release}\n"
            "             or, once the release is no longer current, at\n"
            "             https://download.qt.io/archive/${_starbench_qt_release}\n"
            "  Qt contains code of third parties under their own licences, which Qt lists at\n"
            "  https://doc.qt.io/qt-${_starbench_qt_series}/licenses-used-in-qt.html.\n")
        set(_starbench_qt_kind appended)
    endif()
    string(APPEND _starbench_qt_text
        "  Copyright (C) The Qt Company Ltd. and other contributors.\n")
    _starbench_notices_add(qt "Qt" "${_starbench_qt_version}" "LGPL-3.0-only"
        "${_starbench_qt_text}" ON
        ${_starbench_qt_kind} "Qt: LGPL-3.0.txt" "${_starbench_notices_licences}/LGPL-3.0.txt"
        ${_starbench_qt_texts})

    # The interface font of the graphical program is one of its resources (app/fonts).
    string(CONCAT _starbench_entry
        "Inter 4.1\n"
        "  Used for:  the interface font of the graphical program: four font files, unchanged,\n"
        "             compiled into it as resources\n"
        "  Licence:   OFL-1.1 (SIL Open Font License, Version 1.1)\n"
        "             (the text follows at the end of this file)\n"
        "  Source:    https://github.com/rsms/inter\n")
    _starbench_notices_add(inter "Inter" "4.1" "OFL-1.1" "${_starbench_entry}" OFF
        appended "Inter: LICENSE.txt" "${PROJECT_SOURCE_DIR}/app/fonts/LICENSE.txt")
endif()

# The libraries compiled into the programs, in the order of cmake/Starbench*.cmake.
if(STARBENCH_WITH_XISF)
    _starbench_notices_library(libxisf starbench_libxisf "libXISF" "XISF files"
        "GPL-3.0-or-later" "GPL-3.0-or-later (the same licence as Starbench, LICENSE.txt)"
        "https://gitea.nouspiro.space/nou/libXISF" "${_starbench_notices_licences}/libxisf"
        PROGRAM_LICENCE)
    # The copies of LZ4 and pugixml in libXISF's sources, with the versions their headers give.
    _starbench_notices_library(lz4 starbench_libxisf "LZ4" "XISF compression (LZ4)"
        "BSD-2-Clause" "BSD-2-Clause" "https://github.com/lz4/lz4"
        "${_starbench_notices_licences}/libxisf" lz4/LICENSE BUNDLED_IN libxisf lz4)
    _starbench_notices_library(pugixml starbench_libxisf "pugixml" "XISF headers (XML)" "MIT"
        "MIT" "https://github.com/zeux/pugixml" "${_starbench_notices_licences}/libxisf"
        pugixml/LICENSE BUNDLED_IN libxisf pugixml)
endif()
if(STARBENCH_WITH_TIFF)
    _starbench_notices_library(libtiff libtiff "libtiff" "TIFF files" "libtiff"
        "libtiff (BSD-style)" "https://gitlab.com/libtiff/libtiff"
        "${_starbench_notices_licences}/libtiff" LICENSE.md)
endif()
if(STARBENCH_WITH_RAW)
    _starbench_notices_library(libraw libraw "LibRaw" "camera raw files"
        "LGPL-2.1-only, BSD-3-Clause, MIT"
        "LGPL-2.1-only OR CDDL-1.0, used under LGPL-2.1-only; the code of others it
             contains is under BSD-3-Clause and MIT"
        "https://github.com/LibRaw/LibRaw" "${_starbench_notices_licences}/libraw"
        LICENSE.LGPL COPYRIGHT)
endif()
_starbench_notices_library(libpng libpng "libpng" "exporting PNG files" "libpng-2.0"
    "PNG Reference Library License version 2" "https://github.com/pnggroup/libpng"
    "${_starbench_notices_licences}/libpng" LICENSE)
_starbench_notices_library(libjpeg-turbo libjpeg_turbo "libjpeg-turbo"
    "exporting JPEG files, camera raw files"
    "IJG AND BSD-3-Clause"
    "IJG License (README.ijg); its build system BSD-3-Clause and its SIMD code,
             where built, the zlib License, which the IJG License subsumes (LICENSE.md)"
    "https://github.com/libjpeg-turbo/libjpeg-turbo"
    "${_starbench_notices_licences}/libjpeg-turbo" LICENSE.md README.ijg)
# zlib and zstd are used by the libraries built from source (cmake/StarbenchZlib.cmake,
# cmake/StarbenchZstd.cmake), and only then.
_starbench_notices_library(zlib zlib "zlib"
    "compression in XISF, TIFF, PNG and camera raw files" "Zlib" "Zlib"
    "https://github.com/madler/zlib" "${_starbench_notices_licences}/zlib" LICENSE)
_starbench_notices_library(zstd zstd "Zstandard (zstd)" "XISF compression (zstd)" "BSD-3-Clause"
    "BSD-3-Clause OR GPL-2.0-only, used under BSD-3-Clause" "https://github.com/facebook/zstd"
    "${_starbench_notices_licences}/zstd" LICENSE)
if(STARBENCH_WITH_VULKAN)
    _starbench_notices_library(vulkan-headers vulkan_headers "Vulkan-Headers"
        "GPU support (declarations only)" "Apache-2.0" "Apache-2.0 for the C headers"
        "https://github.com/KhronosGroup/Vulkan-Headers"
        "${_starbench_notices_licences}/vulkan-headers"
        LICENSE.md LICENSES/Apache-2.0.txt LICENSES/MIT.txt)
    _starbench_notices_library(volk volk "volk"
        "GPU support: loading the system's Vulkan driver" "MIT" "MIT"
        "https://github.com/zeux/volk" "${_starbench_notices_licences}/volk" LICENSE.md)
    _starbench_notices_library(glslang glslang "glslang" "GPU support: compiling the GPU kernels"
        "BSD-3-Clause, BSD-2-Clause, MIT, Apache-2.0"
        "BSD-3-Clause, BSD-2-Clause, MIT and Apache-2.0,
             each for the parts its licence file names"
        "https://github.com/KhronosGroup/glslang" "${_starbench_notices_licences}/glslang"
        LICENSE.txt)
endif()

# Data compiled into the engine: the measured white references of the colour calibration.
string(CONCAT _starbench_entry
    "Reference spectra of the REFERENCE-ATLASES collection (MAST)\n"
    "  Used for:  the measured white references of the colour calibration (a solar spectrum and\n"
    "             four galaxy templates), adapted, compiled into the programs\n"
    "  Licence:   CC-BY-4.0: licenses/CC-BY-4.0.txt; the attribution, the works and the changes\n"
    "             are in licenses/reference-spectra.txt (both texts follow at the end of this\n"
    "             file)\n"
    "  Source:    Spectral Atlas Files for Synphot Software, the ReDCaT Team at STScI,\n"
    "             doi:10.17909/t9-khb7-4049, https://archive.stsci.edu/hlsp/reference-atlases\n")
_starbench_notices_add(reference-spectra "Reference spectra (MAST)" "" "CC-BY-4.0"
    "${_starbench_entry}" OFF
    appended "Reference spectra: reference-spectra.txt"
    "${_starbench_notices_licences}/reference-spectra.txt"
    appended "Reference spectra: CC-BY-4.0.txt" "${_starbench_notices_licences}/CC-BY-4.0.txt")

# One camera measurement backs five mono profile identifiers.
string(CONCAT _starbench_entry
    "Monochrome sensor response of the QHY600M Pro (Sony IMX455)\n"
    "  Used for:  the IMX455 and approximations for IMX411, IMX461, IMX533 and IMX571.\n"
    "             Starbench digitised the open circles in Fig. 10 and converted percentages\n"
    "             to fractions rounded to four places. See curves/starbench/README.md.\n"
    "  Licence:   CC-BY-4.0, https://creativecommons.org/licenses/by/4.0/\n"
    "  Source:    Miguel R. Alarcon, Javier Licandro, Miquel Serra-Ricart, Enrique Joven,\n"
    "             Vicens Gaitan and Rebeca de Sousa (2023), Scientific CMOS sensors in\n"
    "             Astronomy: IMX455 and IMX411, https://arxiv.org/abs/2302.03700v2\n")
_starbench_notices_add(imx455 "Sony IMX455 quantum efficiency" "" "CC-BY-4.0"
    "${_starbench_entry}" OFF
    installed "Sensor response: CC-BY-4.0.txt" "${_starbench_notices_licences}/CC-BY-4.0.txt")

# Formula and credit for users who supply their own dwarf sequence. No table is shipped.
string(CONCAT _starbench_entry
    "Stellar colour temperatures from Gaia BP - RP\n"
    "  Default:   M. Montalto et al., The all-sky PLATO input catalogue (2021), Eq. 4,\n"
    "             with Starbench extensions at the ends of the colour range.\n"
    "  Source:    https://www.aanda.org/articles/aa/pdf/2021/09/aa40717-21.pdf\n"
    "  Optional:  user-supplied local table only. For the dwarf sequence below, the author\n"
    "             requests a citation. No redistribution licence is stated.\n"
    "  Credit:    E. E. Mamajek, \"A Modern Mean Dwarf Stellar Color and Effective Temperature\n"
    "             Sequence\", version 2022.04.16,\n"
    "             M. J. Pecaut and E. E. Mamajek, \"Intrinsic Colors, Temperatures, and\n"
    "             Bolometric Corrections of Pre-main-sequence Stars\", ApJS 208 (2013), 9\n")
_starbench_notices_add(star-colours "Stellar colour temperatures" ""
    "citation requested" "${_starbench_entry}" OFF)

# Data compiled into the engine: the outlines of the letters that Annotation draws into pictures
# (engine/src/annotation/glyph_table.cpp, written by make_glyph_table.py beside it). The objects
# and star names it labels are not part of any package: the programs fetch them when the user
# asks (starbench/annotation.h), and the labels credit them.
string(CONCAT _starbench_entry
    "Letters of Annotation: Inter 4.1 and Noto Serif 2.015\n"
    "  Used for:  the letters that Annotation draws into pictures: the outlines and spacing of\n"
    "             the characters it uses, from Inter Regular and Medium and Noto Serif Italic,\n"
    "             compiled into the programs as a table\n"
    "  Licence:   OFL-1.1 (SIL Open Font License, Version 1.1) (the texts follow at the end of\n"
    "             this file)\n"
    "  Source:    https://github.com/rsms/inter,\n"
    "             https://github.com/notofonts/latin-greek-cyrillic\n"
    "  Not part of this package: the catalogues that Annotation reads (OpenNGC, CC BY-SA 4.0;\n"
    "             the IAU Catalog of Star Names; the Yale Bright Star Catalogue), which the\n"
    "             programs download only when asked to\n")
set(_starbench_letters_texts
    appended "Letters of Annotation: Noto Serif OFL.txt"
    "${_starbench_notices_licences}/noto-serif/OFL.txt")
if(NOT "inter" IN_LIST STARBENCH_NOTICE_IDS)
    list(APPEND _starbench_letters_texts
        appended "Letters of Annotation: Inter LICENSE.txt"
        "${PROJECT_SOURCE_DIR}/app/fonts/LICENSE.txt")
endif()
_starbench_notices_add(annotation-letters "Letters of Annotation (Inter, Noto Serif)" ""
    "OFL-1.1" "${_starbench_entry}" OFF ${_starbench_letters_texts})
unset(_starbench_letters_texts)

# Code ported into the engine from other GPL projects: the demosaicing methods RCD and VNG of
# engine/src/frames/debayer.cpp. Their licences are the GNU GPL version 3 or later (RCD's own
# repository: version 3), whose text is Starbench's own LICENSE; the authors and the changes are
# named next to the code.
string(CONCAT _starbench_entry
    "Demosaicing methods RCD and VNG (librtprocess)\n"
    "  Used for:  debayering raw colour frames (RCD, the default, and VNG), ported to C++20\n"
    "             with changes in engine/src/frames/debayer.cpp\n"
    "  Authors:   RCD by Luis Sanz Rodriguez (2017-2018), its librtprocess version (rcd.cc)\n"
    "             by Luis Sanz Rodriguez and Ingo Weyrich (2017-2018); VNG of librtprocess\n"
    "             (vng4.cc) by Ingo Weyrich, after the VNG of dcraw by Dave Coffin; the helpers\n"
    "             of librtprocess (bayerhelper.h) by Carlo Vaccari (2018) and Ingo Weyrich\n"
    "             (2019)\n"
    "  Licence:   GPL-3.0-or-later (librtprocess; RCD's own repository: GPL-3.0); the text is\n"
    "             Starbench's own licence\n"
    "  Source:    https://github.com/CarVac/librtprocess (src/demosaic/rcd.cc,\n"
    "             src/demosaic/vng4.cc, src/include/bayerhelper.h),\n"
    "             https://github.com/LuisSR/RCD-Demosaicing\n")
_starbench_notices_add(demosaicing "Demosaicing methods RCD and VNG (librtprocess)" ""
    "GPL-3.0-or-later" "${_starbench_entry}" ON)

# Data installed beside the programs: the curves of cameras and filters of the colour calibration
# (data/curves). The Siril SPCC database is licensed under version 3 of the GPL only, which is the
# text of LICENSE.txt; its folder's README states the origin and what was left out.
set(_starbench_spcc_commit "304efb29396e0aaf7a38adb10ef01fc8b236e70d")
string(CONCAT _starbench_entry
    "Siril SPCC database\n"
    "  Used for:  curves of sensors, filters and white references that the colour calibration\n"
    "             offers. Basic subset in curves/siril-spcc-database. Full archive optional.\n"
    "  Licence:   GPL-3.0-only for the collection. CIE D50, D65 and the Raspberry Pi HQ\n"
    "             graph: CC-BY-SA-4.0. Optional RIT download data: CC-BY-NC-SA-4.0.\n"
    "             See LICENSE.txt for the GNU General Public License version 3. The\n"
    "             origin and the files left out are in the folder's README.md (it follows at\n"
    "             the end of this file). Check the individual data sources before sharing.\n"
    "             The collection licence covers the collection as such.\n"
    "  Source:    https://gitlab.com/free-astro/siril-spcc-database, commit\n"
    "             ${_starbench_spcc_commit}\n")
_starbench_notices_add(spcc-database "Siril SPCC database" "${_starbench_spcc_commit}"
    "GPL-3.0-only, CC-BY-SA-4.0, CC-BY-NC-SA-4.0" "${_starbench_entry}" ON
    appended "CIE and Raspberry Pi: CC-BY-SA-4.0.txt"
    "${_starbench_notices_licences}/CC-BY-SA-4.0.txt"
    appended "Siril SPCC database: README.md"
    "${PROJECT_SOURCE_DIR}/data/curves/siril-spcc-database/README.md")

string(CONCAT _starbench_entry
    "RIT Camera Spectral Sensitivity Database (external, optional Siril download)\n"
    "  Licence:   CC-BY-NC-SA-4.0. Non-commercial use only under this grant.\n"
    "  Source:    https://www.gujinwei.org/research/camspec/db.html\n")
_starbench_notices_add(rit "RIT Camera Spectral Sensitivity Database" "" "CC-BY-NC-SA-4.0"
    "${_starbench_entry}" ON
    appended "RIT: CC-BY-NC-SA-4.0.txt" "${_starbench_notices_licences}/CC-BY-NC-SA-4.0.txt")

# MinGW's run-time libraries, which the programs built with it need beside them; a package for
# Windows made with MinGW carries them (cmake/StarbenchDeployQtCross.cmake). The packages for
# Windows that are published are built with MSVC (docs/licensing.md); a MinGW package is for
# testing. Its notices name the toolchain, because the DLLs are that toolchain's build of GCC and
# MinGW-w64, whose source its provider publishes, not GCC's own release.
if(MINGW)
    set(_starbench_gcc "${CMAKE_CXX_COMPILER_VERSION}")
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" --version
        OUTPUT_VARIABLE _starbench_toolchain ERROR_QUIET)
    string(REGEX REPLACE "\n.*" "" _starbench_toolchain "${_starbench_toolchain}")
    string(STRIP "${_starbench_toolchain}" _starbench_toolchain)
    if(NOT _starbench_toolchain)
        get_filename_component(_starbench_toolchain "${CMAKE_CXX_COMPILER}" NAME)
    endif()
    _starbench_notices_wrap(_starbench_toolchain_line "  Toolchain: " "             "
        "${_starbench_toolchain}")
    _starbench_notices_wrap(_starbench_source "  Source:    " "             "
        "the toolchain's own build of GCC ${_starbench_gcc} for MinGW-w64: its source is the "
        "source of GCC ${_starbench_gcc} (https://gcc.gnu.org/) with the changes of the "
        "toolchain's provider, which the provider publishes (for a distribution's cross "
        "compiler, its source packages of GCC and MinGW-w64)")
    _starbench_notices_wrap(_starbench_note "  " "  "
        "This package was made with MinGW for testing; the packages for Windows that are "
        "published are built with MSVC and carry none of these files.")
    string(CONCAT _starbench_entry
        "GCC run-time libraries ${_starbench_gcc}\n"
        "  Files:     libstdc++-6.dll, libgcc_s_seh-1.dll\n"
        "  Licence:   GPL-3.0-or-later WITH GCC-exception-3.1: the GNU General Public License\n"
        "             version 3 in LICENSE.txt with the GCC Runtime Library Exception, version\n"
        "             3.1, in licenses/GCC-RUNTIME-LIBRARY-EXCEPTION-3.1.txt\n"
        "${_starbench_toolchain_line}${_starbench_source}${_starbench_note}")
    _starbench_notices_add(gcc-runtime "GCC run-time libraries" "${_starbench_gcc}"
        "GPL-3.0-or-later WITH GCC-exception-3.1" "${_starbench_entry}" ON
        installed "GCC Runtime Library Exception: GCC-RUNTIME-LIBRARY-EXCEPTION-3.1.txt"
        "${_starbench_notices_licences}/GCC-RUNTIME-LIBRARY-EXCEPTION-3.1.txt")
    _starbench_notices_wrap(_starbench_source "  Source:    " "             "
        "the MinGW-w64 sources of the toolchain named above, as its provider publishes them; "
        "upstream: https://github.com/mingw-w64/mingw-w64 (mingw-w64-libraries/winpthreads)")
    string(CONCAT _starbench_entry
        "winpthreads (MinGW-w64)\n"
        "  Files:     libwinpthread-1.dll\n"
        "  Licence:   MIT, BSD-3-Clause (the text follows at the end of this file)\n"
        "${_starbench_source}")
    _starbench_notices_add(winpthreads "winpthreads (MinGW-w64)" "" "MIT, BSD-3-Clause"
        "${_starbench_entry}" OFF
        appended "winpthreads" "${_starbench_notices_licences}/winpthreads.txt")
    if(STARBENCH_PACKAGE)
        message(WARNING "STARBENCH_PACKAGE: a package made with MinGW carries MinGW's run-time "
            "libraries (libstdc++, libgcc, winpthread) as the toolchain '${_starbench_toolchain}' "
            "built them. Whoever passes such a package on must be able to give their source as "
            "that toolchain's provider publishes it. The packages for Windows that are "
            "published are built with MSVC (docs/licensing.md).")
    endif()
    unset(_starbench_gcc)
    unset(_starbench_note)
    unset(_starbench_toolchain)
    unset(_starbench_toolchain_line)
endif()

# Not software of the programs, but data they fetch on request: the credit ESA asks for.
string(CONCAT _starbench_entry
    "Gaia data (not part of this package)\n"
    "  Used for:  the star catalogue of plate solving and colour calibration, fetched from the\n"
    "             Gaia archive of ESA, its files for bulk download (cdn.gea.esac.esa.int) or\n"
    "             VizieR (below) on the user's request and kept in the user's cache\n"
    "  Licence:   CC BY-NC 3.0 IGO, (c) ESA/Gaia/DPAC\n"
    "             (https://www.cosmos.esa.int/web/gaia-users/license)\n"
    "  Credit:    This work has made use of data from the European Space Agency (ESA)\n"
    "             mission Gaia (https://www.cosmos.esa.int/gaia), processed by the Gaia Data\n"
    "             Processing and Analysis Consortium (DPAC,\n"
    "             https://www.cosmos.esa.int/web/gaia/dpac/consortium). Funding for the DPAC\n"
    "             has been provided by national institutions, in particular the institutions\n"
    "             participating in the Gaia Multilateral Agreement.\n")
_starbench_notices_add(gaia "Gaia data" "DR3" "CC-BY-NC-3.0-IGO" "${_starbench_entry}" OFF)

# The service that serves the same data when the archive does not answer: the acknowledgement the
# CDS asks for.
string(CONCAT _starbench_entry
    "VizieR (a service, not part of this package)\n"
    "  Used for:  the same Gaia data, fetched from VizieR at the CDS in Strasbourg or one of\n"
    "             its mirrors when the Gaia archive of ESA does not answer\n"
    "  Licence:   the data are the Gaia data above, under their licence\n"
    "  Credit:    This research has made use of the VizieR catalogue access tool, CDS,\n"
    "             Strasbourg, France (DOI: 10.26093/cds/vizier). The original description of\n"
    "             the VizieR service was published in A&AS 143, 23.\n")
_starbench_notices_add(vizier "VizieR" "" "CC-BY-NC-3.0-IGO" "${_starbench_entry}" OFF)

# The H-alpha all-sky map that Gradient Removal by Reference may take as its reference, cut for
# the image's field by hips2fits at the CDS: the acknowledgements the paper of the map asks to
# carry on (those of its three surveys) and those of the CDS for the HiPS and the service.
string(CONCAT _starbench_entry
    "H-alpha all-sky map (not part of this package)\n"
    "  Used for:  the reference of Gradient Removal by Reference where the user chooses it,\n"
    "             fetched for the image's field from hips2fits at the CDS in Strasbourg\n"
    "             (alasky.cds.unistra.fr) and kept in the user's cache\n"
    "  Data:      D. P. Finkbeiner, A Full-Sky H-alpha Template for Microwave Foreground\n"
    "             Prediction, ApJS 146, 407 (2003), composed of the Virginia Tech Spectral-Line\n"
    "             Survey (VTSS; Dennison, Simonetti and Topasna 1998), the Southern H-Alpha\n"
    "             Sky Survey Atlas (SHASSA; Gaustad et al. 2001, PASP 113, 1326) and the\n"
    "             Wisconsin H-Alpha Mapper Northern Sky Survey (WHAM; Haffner et al. 2003,\n"
    "             ApJS 149, 405)\n"
    "  Licence:   HiPS CDS/P/Finkbeiner by CNRS/Unistra under ODbL-1.0\n"
    "             (https://doi.org/10.26093/cds/aladin/3a4t-avb); the map itself is in the\n"
    "             public domain, as NASA's SkyView states it\n"
    "             HiPS licence: https://opendatacommons.org/licenses/odbl/1-0/\n"
    "             For display or publication of survey images see the VTSS guidance at\n"
    "             https://www1.phys.vt.edu/~halpha/ack.html\n"
    "  Credit:    This research made use of the H-alpha map of Finkbeiner (2003), which\n"
    "             includes data of the Virginia Tech Spectral-Line Survey (VTSS) and of the\n"
    "             Southern H-Alpha Sky Survey Atlas (SHASSA), both supported by the National\n"
    "             Science Foundation, and of the Wisconsin H-Alpha Mapper (WHAM), funded\n"
    "             primarily by the National Science Foundation. This research made use of\n"
    "             hips2fits (https://alasky.cds.unistra.fr/hips-image-services/hips2fits), a\n"
    "             service provided by CDS, and of the HiPS CDS/P/Finkbeiner\n"
    "             (DOI: 10.26093/cds/aladin/3a4t-avb).\n")
_starbench_notices_add(halpha-map "H-alpha all-sky map" "" "ODbL-1.0" "${_starbench_entry}" OFF)

unset(_starbench_count)
unset(_starbench_entry)
unset(_starbench_last)
unset(_starbench_module)
unset(_starbench_more)
unset(_starbench_qt_archives)
unset(_starbench_qt_built)
unset(_starbench_qt_kind)
unset(_starbench_qt_modules)
unset(_starbench_qt_packaged)
unset(_starbench_qt_release)
unset(_starbench_qt_series)
unset(_starbench_qt_text)
unset(_starbench_qt_texts)
unset(_starbench_source)
unset(_starbench_text)

# --- Writing them ------------------------------------------------------------------------------

# starbench_write_notices(<file> <header> [<marker> <identifier>])
#
# Writes the notices: <header>, every entry after a rule, then the texts that follow at the end.
# <marker> goes before the entry <identifier>, for a part that is written at install time.
function(starbench_write_notices file header)
    file(WRITE "${file}" "${header}")
    set(_texts "")
    foreach(_id IN LISTS STARBENCH_NOTICE_IDS)
        if(ARGC GREATER 3 AND _id STREQUAL ARGV3)
            file(APPEND "${file}" "${ARGV2}")
        endif()
        file(APPEND "${file}" "${STARBENCH_NOTICES_RULE}${STARBENCH_NOTICE_${_id}_ENTRY}\n")
        foreach(_text IN LISTS STARBENCH_NOTICE_${_id}_TEXTS)
            if(_text MATCHES "^appended\\|")
                list(APPEND _texts "${_text}")
            endif()
        endforeach()
    endforeach()
    file(APPEND "${file}" "${STARBENCH_NOTICES_RULE}Licence texts\n${STARBENCH_NOTICES_RULE}\n")
    foreach(_text IN LISTS _texts)
        string(REPLACE "|" ";" _parts "${_text}")
        list(GET _parts 1 _title)
        list(GET _parts 2 _file)
        file(READ "${_file}" _content)
        file(APPEND "${file}" "=== ${_title}\n\n${_content}\n\n")
    endforeach()
endfunction()

# Appends the value of the variable <variable> to the bytes and sets <out> to its place there,
# "{offset, size}" in C++. Keep these bytes in memory so Windows text output cannot insert
# carriage returns after the offsets were measured.
function(_starbench_notices_piece out variable)
    string(LENGTH "${_notice_bytes}" _sbnp_offset)
    string(LENGTH "${${variable}}" _sbnp_size)
    set(_notice_bytes "${_notice_bytes}${${variable}}" PARENT_SCOPE)
    set(${out} "{${_sbnp_offset}U, ${_sbnp_size}U}" PARENT_SCOPE)
endfunction()

# Writes the C++ table of the notices (engine/src/notices_data.h declares it) to <file>; the file
# changes only when the table does.
function(starbench_write_notices_source file)
    file(MAKE_DIRECTORY "${STARBENCH_NOTICES_DIR}")
    set(_notice_bytes "")
    set(_components "")
    set(_texts "")
    set(_text_count 0)
    list(LENGTH STARBENCH_NOTICE_IDS _component_count)
    foreach(_id IN LISTS STARBENCH_NOTICE_IDS)
        set(_value "${_id}")
        _starbench_notices_piece(_identifier _value)
        _starbench_notices_piece(_name STARBENCH_NOTICE_${_id}_NAME)
        _starbench_notices_piece(_version STARBENCH_NOTICE_${_id}_VERSION)
        _starbench_notices_piece(_licence STARBENCH_NOTICE_${_id}_LICENCE)
        _starbench_notices_piece(_entry STARBENCH_NOTICE_${_id}_ENTRY)
        set(_first ${_text_count})
        foreach(_text IN LISTS STARBENCH_NOTICE_${_id}_TEXTS)
            string(REPLACE "|" ";" _parts "${_text}")
            list(GET _parts 1 _title_value)
            list(GET _parts 2 _file)
            file(READ "${_file}" _content)
            _starbench_notices_piece(_title _title_value)
            _starbench_notices_piece(_body _content)
            string(APPEND _texts "    {${_title}, ${_body}},\n")
            math(EXPR _text_count "${_text_count} + 1")
        endforeach()
        math(EXPR _count "${_text_count} - ${_first}")
        if(STARBENCH_NOTICE_${_id}_PROGRAM_LICENCE)
            set(_program "true")
        else()
            set(_program "false")
        endif()
        string(APPEND _components "    {${_identifier}, ${_name}, ${_version}, ${_licence}, "
            "${_entry},\n     ${_first}U, ${_count}U, ${_program}},\n")
    endforeach()
    foreach(_part IN ITEMS LICENSE AUTHORS)
        file(READ "${PROJECT_SOURCE_DIR}/${_part}" _content)
        _starbench_notices_piece(_${_part} _content)
        set_property(DIRECTORY "${PROJECT_SOURCE_DIR}" APPEND PROPERTY
            CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/${_part}")
    endforeach()
    _starbench_notices_piece(_copyright STARBENCH_COPYRIGHT)

    # One byte per element, 16 per line, as cmake/embed_text.cmake writes them.
    string(HEX "${_notice_bytes}" _hex)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " _bytes "${_hex}")
    string(REPEAT "0x[0-9a-f][0-9a-f], " 16 _line_pattern)
    string(REGEX REPLACE "(${_line_pattern})" "\\1\n    " _bytes "${_bytes}")
    string(REGEX REPLACE " +\n" "\n" _bytes "${_bytes}")

    # The arrays end with an empty element, so that none is empty in C++.
    string(CONCAT _source
        "// SPDX-License-Identifier: GPL-3.0-or-later\n"
        "// Generated by cmake/StarbenchNotices.cmake from the notices of this build; do not "
        "edit.\n\n"
        "#include \"notices_data.h\"\n\n"
        "namespace starbench::notices_data {\n\n"
        "const unsigned char bytes[] = {\n    ${_bytes}0x00};\n\n"
        "const Component components[] = {\n${_components}    {}};\n"
        "const std::size_t component_count = ${_component_count}U;\n\n"
        "const Text texts[] = {\n${_texts}    {}};\n"
        "const std::size_t text_count = ${_text_count}U;\n\n"
        "const Span program_licence = ${_LICENSE};\n"
        "const Span program_authors = ${_AUTHORS};\n"
        "const Span program_copyright = ${_copyright};\n\n"
        "} // namespace starbench::notices_data\n")
    file(WRITE "${file}.new" "${_source}")
    configure_file("${file}.new" "${file}" COPYONLY)
    file(REMOVE "${file}.new")
endfunction()

# The notices of this build in the build folder, and the table of the programs.
file(MAKE_DIRECTORY "${STARBENCH_NOTICES_DIR}")
string(CONCAT _starbench_notices_header
    "Starbench ${PROJECT_VERSION}: notices on the software in this build\n\n"
    "Starbench is free software: you can redistribute it and/or modify it under the terms of\n"
    "the GNU General Public License as published by the Free Software Foundation, either\n"
    "version 3 of the License, or (at your option) any later version (GPL-3.0-or-later). It is\n"
    "distributed WITHOUT ANY WARRANTY. The licence is in LICENSE.txt, the authors are named in\n"
    "AUTHORS.txt.\n\n"
    "The programs of this build contain or use the following software and data of other\n"
    "authors, each under its own licence. External programs that Starbench can run and their\n"
    "models are not part of it.\n\n"
    "The names of other programs, products and their makers in the program and its\n"
    "documentation say what Starbench works with or where a method it uses is described. They\n"
    "belong to their owners, some of them as trade marks. Starbench is not connected with these\n"
    "makers, and they have not endorsed it.\n\n")
starbench_write_notices("${STARBENCH_NOTICES_DIR}/THIRD-PARTY-NOTICES.txt"
    "${_starbench_notices_header}")
unset(_starbench_notices_header)
starbench_write_notices_source("${STARBENCH_NOTICES_DIR}/notices_data.cpp")
target_sources(starbench_engine PRIVATE "${STARBENCH_NOTICES_DIR}/notices_data.cpp")
