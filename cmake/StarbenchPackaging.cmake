# SPDX-License-Identifier: GPL-3.0-or-later

# Licence texts for every installation, and with STARBENCH_PACKAGE the package for users: a
# folder that is unpacked anywhere and started without installing Qt, made by
# CPack as starbench-<version>-<system>-<architecture> with the extension of the system
# (.tar.gz on Linux, .zip on Windows, .dmg with Starbench.app on macOS). Included last from the
# top-level CMakeLists.txt; the layout is described in cmake/StarbenchInstallDirs.cmake and Qt is
# copied in by cmake/StarbenchDeployQt.cmake.
#
# The same commands make the package on every system (a multi-configuration generator such as
# Visual Studio needs --config and -C as written; the others ignore them):
#
#     cmake -S . -B build/package -DCMAKE_BUILD_TYPE=Release -DSTARBENCH_PACKAGE=ON
#         -DSTARBENCH_BUILD_TESTS=OFF -DSTARBENCH_WITH_PYTHON=OFF -DSTARBENCH_FETCH_XISF=ON
#         -DSTARBENCH_FETCH_TIFF=ON -DSTARBENCH_FETCH_ZLIB=ON -DSTARBENCH_FETCH_ZSTD=ON
#         -DSTARBENCH_FETCH_PNG=ON -DSTARBENCH_FETCH_JPEG=ON -DSTARBENCH_FETCH_RAW=ON
#         [-DSTARBENCH_FETCH_VULKAN_HEADERS=ON -DSTARBENCH_FETCH_VOLK=ON
#          -DSTARBENCH_FETCH_GLSLANG=ON]
#         -DCMAKE_PREFIX_PATH=<Qt 6.10 or newer>
#     cmake --build build/package --config Release
#     cpack --config build/package/CPackConfig.cmake -C Release -B build/package/out
#
# The libraries are built from source (the FETCH options) so that they are linked into the
# programs and the package does not depend on libraries of the build machine.
#
# The package carries THIRD-PARTY-NOTICES.txt: which software of other authors is in it, under
# which licence, where its source is, followed by the licence texts. It is written here from the
# list of cmake/StarbenchNotices.cmake, which follows what the build used, so it names exactly the
# libraries that went into the programs; the programs show the same list. The Python interface is
# never part of a package, and neither are external tools or their models.

include_guard(GLOBAL)

# The project's licence and authors, in every installation; with STARBENCH_PACKAGE also inside
# the bundle on macOS, so that they stay with Starbench.app when it is copied out of the image.
set(_starbench_doc_dirs "${STARBENCH_INSTALL_DOC_DIR}")
if(STARBENCH_PACKAGE AND APPLE AND STARBENCH_WITH_APP)
    list(APPEND _starbench_doc_dirs "${STARBENCH_MACOS_BUNDLE_NAME}.app/Contents/Resources")
endif()
foreach(_dir IN LISTS _starbench_doc_dirs)
    install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" DESTINATION "${_dir}" RENAME LICENSE.txt)
    install(FILES "${PROJECT_SOURCE_DIR}/AUTHORS" DESTINATION "${_dir}" RENAME AUTHORS.txt)
    # The engine, and so every program, holds measured spectra under CC BY 4.0, whose
    # attribution and licence go with every copy (engine/src/spectra/measured_spectra_data.cpp).
    if(_dir STREQUAL ".")
        set(_licenses licenses)
    else()
        set(_licenses "${_dir}/licenses")
    endif()
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/licenses/reference-spectra.txt"
        "${PROJECT_SOURCE_DIR}/packaging/licenses/CC-BY-4.0.txt"
        "${PROJECT_SOURCE_DIR}/packaging/licenses/CC-BY-SA-4.0.txt"
        "${PROJECT_SOURCE_DIR}/packaging/licenses/CC-BY-NC-SA-4.0.txt"
        DESTINATION "${_licenses}")
endforeach()
unset(_licenses)

# The collections of camera and filter curves, which the programs read when they run
# (starbench/spectral_curves.h); each folder carries its README with its origin and licence, the
# Siril SPCC database also its licence file.
install(DIRECTORY "${PROJECT_SOURCE_DIR}/data/curves/" DESTINATION "${STARBENCH_INSTALL_CURVE_DIR}")

# Windows users obtain the Visual C++ runtime from Microsoft. Keep these instructions
# beside the programs so they are available even if the Windows loader cannot start them.
if(STARBENCH_PACKAGE AND MSVC)
    message(STATUS "Compiler for the Windows package: MSVC ${CMAKE_CXX_COMPILER_VERSION}")
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/README-WINDOWS.txt"
        DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

# Where the sources of a package can be had, for its notices: Starbench's own source, and the
# archive of the sources of the libraries compiled into the programs (the target
# starbench_third_party_sources below makes it). Continuous integration passes the address of the
# commit and of its run, the release workflow that of the release (.github/workflows); a package
# made elsewhere names the commit in the repository and the build target that writes the archive,
# and says that where they are published was not given (cmake/StarbenchPackageSource.cmake).
if(STARBENCH_PACKAGE)
    include("${CMAKE_CURRENT_LIST_DIR}/StarbenchPackageSource.cmake")
    # Build folders of earlier versions keep the text they computed once ("Starbench <version>,
    # commit <hash>"), which would name a version and commit that are no longer the package's.
    if(STARBENCH_PACKAGE_SOURCE MATCHES "^Starbench [0-9.]+(, commit [0-9a-f]+)?$")
        unset(STARBENCH_PACKAGE_SOURCE CACHE)
    endif()
    set(STARBENCH_PACKAGE_SOURCE "" CACHE STRING
        "Where the source code of the package can be had (the notices name it); empty: the \
commit in STARBENCH_REPOSITORY_URL")
    set(STARBENCH_PACKAGE_THIRD_PARTY_SOURCE "" CACHE STRING
        "Where the archive of the sources of the libraries compiled into the programs can be had \
(the notices name it); empty: made beside the package")
    set(STARBENCH_PACKAGE_QT_SOURCE "" CACHE STRING
        "Where copies of the source archives of the Qt modules in the package can be had besides \
Qt's download server (the notices name it); empty: none")
    set(STARBENCH_THIRD_PARTY_SOURCES_NAME "starbench-${PROJECT_VERSION}-third-party-sources")
    set(STARBENCH_THIRD_PARTY_SOURCES_FILE "${STARBENCH_THIRD_PARTY_SOURCES_NAME}.tar.xz")
    starbench_third_party_sources_place(STARBENCH_THIRD_PARTY_SOURCES_PLACE
        "${STARBENCH_PACKAGE_THIRD_PARTY_SOURCE}")

    find_package(Git QUIET)
    set(_starbench_commit "")
    if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${PROJECT_SOURCE_DIR}" rev-parse HEAD
            OUTPUT_VARIABLE _starbench_commit
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
    endif()
    set(_starbench_changes "")
    if(_starbench_commit)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${PROJECT_SOURCE_DIR}"
                status --porcelain --untracked-files=normal
            RESULT_VARIABLE _starbench_status
            OUTPUT_VARIABLE _starbench_changes
            ERROR_QUIET)
        if(NOT _starbench_status STREQUAL "0")
            set(_starbench_changes "unknown")
        endif()
    endif()
    starbench_package_source_text(STARBENCH_PACKAGE_SOURCE_TEXT "${STARBENCH_PACKAGE_SOURCE}"
        "${_starbench_commit}" "${_starbench_changes}" "${PROJECT_VERSION}"
        "${STARBENCH_REPOSITORY_URL}")
    if(_starbench_changes)
        message(WARNING "STARBENCH_PACKAGE: the sources have changes that are not committed, so "
            "the commit ${_starbench_commit} is not the source of the package. Commit them "
            "before making a package that is passed on.")
    endif()
    if(NOT STARBENCH_PACKAGE_SOURCE OR NOT STARBENCH_PACKAGE_THIRD_PARTY_SOURCE)
        message(STATUS "STARBENCH_PACKAGE: the notices of the package say that the build was "
            "not told where its sources are published; set STARBENCH_PACKAGE_SOURCE and "
            "STARBENCH_PACKAGE_THIRD_PARTY_SOURCE for a package that is passed on.")
    endif()
endif()

# The list of the notices, the notices of this build in the build folder and the table that the
# programs show; the package's notices below are written from the same list.
include(StarbenchNotices)

if(NOT STARBENCH_PACKAGE)
    unset(_starbench_doc_dirs)
    if(STARBENCH_DEB)
        include("${CMAKE_CURRENT_LIST_DIR}/StarbenchDebian.cmake")
    endif()
    return()
endif()

# --- What the package is called --------------------------------------------------------------

if(WIN32)
    set(STARBENCH_PACKAGE_SYSTEM windows)
elseif(APPLE)
    set(STARBENCH_PACKAGE_SYSTEM macos)
else()
    string(TOLOWER "${CMAKE_SYSTEM_NAME}" STARBENCH_PACKAGE_SYSTEM)
endif()

# The architecture the programs are built for, which on Windows and macOS need not be the one of
# the build machine.
if(MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
    set(_starbench_arch "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
elseif(APPLE AND CMAKE_OSX_ARCHITECTURES)
    list(LENGTH CMAKE_OSX_ARCHITECTURES _starbench_arch_count)
    if(_starbench_arch_count GREATER 1)
        set(_starbench_arch universal)
    else()
        set(_starbench_arch "${CMAKE_OSX_ARCHITECTURES}")
    endif()
else()
    set(_starbench_arch "${CMAKE_SYSTEM_PROCESSOR}")
endif()
string(TOLOWER "${_starbench_arch}" _starbench_arch)
if(_starbench_arch MATCHES "^(x64|amd64|x86_64)$")
    set(_starbench_arch x86_64)
elseif(_starbench_arch MATCHES "^(arm64|aarch64)$")
    set(_starbench_arch arm64)
endif()
set(STARBENCH_PACKAGE_ARCHITECTURE "${_starbench_arch}")
set(STARBENCH_PACKAGE_NAME
    "starbench-${PROJECT_VERSION}-${STARBENCH_PACKAGE_SYSTEM}-${STARBENCH_PACKAGE_ARCHITECTURE}")

# --- The notices -------------------------------------------------------------------------------

# THIRD-PARTY-NOTICES.txt of the package: the list of cmake/StarbenchNotices.cmake under a header
# that names the package and where its source and the sources of the libraries compiled into it
# are. The libraries are those the build compiled from fetched sources; one used from the build
# machine is reported there, because a package for users must not need it.
set(_starbench_notices "${PROJECT_BINARY_DIR}/package/THIRD-PARTY-NOTICES.txt")
_starbench_notices_wrap(_starbench_source_line "Source code of this package: " ""
    "${STARBENCH_PACKAGE_SOURCE_TEXT}")
get_property(_starbench_third_party GLOBAL PROPERTY STARBENCH_THIRD_PARTY_SOURCES)
set(_starbench_third_party_line "")
if(_starbench_third_party)
    _starbench_notices_wrap(_starbench_third_party_line "" ""
        "The source code of the libraries compiled into its programs, as the build used it, is "
        "in ${STARBENCH_THIRD_PARTY_SOURCES_FILE}, ${STARBENCH_THIRD_PARTY_SOURCES_PLACE}; the "
        "entry of each names its folder there.")
    string(PREPEND _starbench_third_party_line "\n")
endif()
string(CONCAT _starbench_notices_header
    "Starbench ${PROJECT_VERSION} for ${STARBENCH_PACKAGE_SYSTEM} "
    "(${STARBENCH_PACKAGE_ARCHITECTURE}): notices on the software in this package\n\n"
    "Starbench is free software: you can redistribute it and/or modify it under the terms of\n"
    "the GNU General Public License as published by the Free Software Foundation, either\n"
    "version 3 of the License, or (at your option) any later version (GPL-3.0-or-later). It is\n"
    "distributed WITHOUT ANY WARRANTY. The licence is in LICENSE.txt, the authors are named in\n"
    "AUTHORS.txt.\n\n"
    "${_starbench_source_line}${_starbench_third_party_line}\n"
    "The package contains the following software of other authors, each under its own\n"
    "licence. External programs that Starbench can run and their models are not part of it.\n\n"
    "The names of other programs, products and their makers in the program and its\n"
    "documentation say what Starbench works with or where a method it uses is described. They\n"
    "belong to their owners, some of them as trade marks. Starbench is not connected with these\n"
    "makers, and they have not endorsed it.\n\n")

# The notice on ICU is written at install time, after Qt was copied (see
# cmake/StarbenchPackageFinish.cmake), in front of the data the programs fetch.
set(_starbench_icu_marker "@STARBENCH_ICU_NOTICE@")
get_property(_starbench_qt_version GLOBAL PROPERTY STARBENCH_PACKAGE_QT_VERSION)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND _starbench_qt_version)
    starbench_write_notices("${_starbench_notices}" "${_starbench_notices_header}"
        "${_starbench_icu_marker}" gaia)
else()
    starbench_write_notices("${_starbench_notices}" "${_starbench_notices_header}")
endif()

# The licence texts that a package holds as files of their own in licenses/ (Qt's LGPL, the
# notices of the code of third parties in Qt in licenses/qt, the GCC exception), each in the
# subfolder its copy has in packaging/licenses, and Qt's software bills of materials.
get_property(_starbench_qt_sbom GLOBAL PROPERTY STARBENCH_PACKAGE_QT_SBOM)
foreach(_dir IN LISTS _starbench_doc_dirs)
    if(_dir STREQUAL ".")
        set(_licenses licenses)
    else()
        set(_licenses "${_dir}/licenses")
    endif()
    foreach(_id IN LISTS STARBENCH_NOTICE_IDS)
        foreach(_text IN LISTS STARBENCH_NOTICE_${_id}_TEXTS)
            string(REPLACE "|" ";" _parts "${_text}")
            list(GET _parts 0 _kind)
            list(GET _parts 2 _file)
            if(_kind STREQUAL "installed")
                file(RELATIVE_PATH _relative "${PROJECT_SOURCE_DIR}/packaging/licenses"
                    "${_file}")
                get_filename_component(_subfolder "${_relative}" DIRECTORY)
                if(_relative MATCHES "^\\.\\./" OR NOT _subfolder)
                    install(FILES "${_file}" DESTINATION "${_licenses}")
                else()
                    install(FILES "${_file}" DESTINATION "${_licenses}/${_subfolder}")
                endif()
            endif()
        endforeach()
    endforeach()
    if(_starbench_qt_sbom)
        install(FILES ${_starbench_qt_sbom} DESTINATION "${_licenses}/qt")
    endif()
endforeach()

# The archive of the sources of the libraries compiled into the programs, as the build fetched
# them (cmake/StarbenchThirdPartySources.cmake): `cmake --build <build> --target
# starbench_third_party_sources` writes it to third-party-sources/ in the build folder. The list
# names each library's folder in the archive, its sources, their commit, name, version and
# upstream address.
if(_starbench_third_party)
    set(_starbench_list "${PROJECT_BINARY_DIR}/third-party-sources/sources.txt")
    list(SORT _starbench_third_party)
    list(JOIN _starbench_third_party "\n" _starbench_lines)
    file(WRITE "${_starbench_list}.new" "${_starbench_lines}\n")
    configure_file("${_starbench_list}.new" "${_starbench_list}" COPYONLY)
    file(REMOVE "${_starbench_list}.new")
    set(_starbench_archive
        "${PROJECT_BINARY_DIR}/third-party-sources/${STARBENCH_THIRD_PARTY_SOURCES_FILE}")
    add_custom_target(starbench_third_party_sources
        COMMAND "${CMAKE_COMMAND}"
            "-DLIST=${_starbench_list}"
            "-DNAME=${STARBENCH_THIRD_PARTY_SOURCES_NAME}"
            "-DOUTPUT=${_starbench_archive}"
            "-DSTARBENCH_VERSION=${PROJECT_VERSION}"
            "-DSTARBENCH_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
            -P "${PROJECT_SOURCE_DIR}/cmake/StarbenchThirdPartySources.cmake"
        COMMENT "Archiving the sources of the libraries compiled into the programs"
        VERBATIM)
endif()

foreach(_dir IN LISTS _starbench_doc_dirs)
    install(FILES "${_starbench_notices}" DESTINATION "${_dir}")
endforeach()

# --- After everything is in place: the ICU notice on Linux, the signature on macOS ----------

set(_starbench_sign "")
if(APPLE AND STARBENCH_WITH_APP)
    set(_starbench_sign "${STARBENCH_MACOS_BUNDLE_NAME}.app")
endif()
get_property(_starbench_qt_modules GLOBAL PROPERTY STARBENCH_PACKAGE_QT_MODULES)
install(CODE "
set(STARBENCH_NOTICES_FILES \"${_starbench_doc_dirs}\")
set(STARBENCH_MSVC_PACKAGE \"${MSVC}\")
set(STARBENCH_QT_MODULES \"${_starbench_qt_modules}\")
set(STARBENCH_ICU_MARKER \"${_starbench_icu_marker}\")
set(STARBENCH_SIGN_BUNDLE \"${_starbench_sign}\")
set(STARBENCH_PACKAGE_WORK_DIR \"${PROJECT_BINARY_DIR}/package\")
include(\"${PROJECT_SOURCE_DIR}/cmake/StarbenchPackageFinish.cmake\")
")

# --- CPack -------------------------------------------------------------------------------------

set(CPACK_PACKAGE_NAME starbench)
set(CPACK_PACKAGE_VENDOR "Starbench Astro")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "Astrophotography image processing for deep-sky images")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "${STARBENCH_PACKAGE_NAME}")
set(CPACK_VERBATIM_VARIABLES ON)
# Release builds carry no debug information, but their symbol tables are of no use to a user.
set(CPACK_STRIP_FILES ON)
if(WIN32)
    set(CPACK_GENERATOR ZIP)
elseif(APPLE)
    set(CPACK_GENERATOR DragNDrop)
    set(CPACK_DMG_VOLUME_NAME "Starbench ${PROJECT_VERSION}")
else()
    set(CPACK_GENERATOR TGZ)
endif()
# Only the package for users; the source is in the repository.
set(CPACK_SOURCE_GENERATOR "")
include(CPack)

unset(_starbench_arch)
unset(_starbench_arch_count)
unset(_starbench_archive)
unset(_starbench_changes)
unset(_starbench_commit)
unset(_starbench_doc_dirs)
unset(_starbench_icu_marker)
unset(_starbench_lines)
unset(_starbench_list)
unset(_starbench_notices)
unset(_starbench_notices_header)
unset(_starbench_qt_modules)
unset(_starbench_qt_sbom)
unset(_starbench_qt_version)
unset(_starbench_sign)
unset(_starbench_source_line)
unset(_starbench_third_party)
unset(_starbench_third_party_line)
