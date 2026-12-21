# SPDX-License-Identifier: GPL-3.0-or-later

# zstd (https://github.com/facebook/zstd, dual-licensed BSD-3-Clause or GPL-2.0; used here under
# the BSD licence) for the engine's XISF data blocks and for libXISF when it is built from source
# (zstd codec). Included by StarbenchXisf.cmake; the first inclusion defines the INTERFACE target
# starbench_zstd, so the program links exactly one zstd.
#
# An installed zstd is used when one is found, through its CMake package or, failing that, its
# pkg-config file. When the Python interface is built (CMAKE_POSITION_INDEPENDENT_CODE ON), the
# shared library is preferred, because an installed static libzstd.a need not be
# position-independent, and the library chosen must pass starbench_check_shared_link. Otherwise,
# or when STARBENCH_FETCH_ZSTD is ON, a pinned zstd release is fetched and the sources of its
# library (lib/common, lib/compress, lib/decompress) are compiled here into the static library
# starbench_libzstd. zstd's own CMake project (build/cmake) is not used: it
# always adds install and package export rules, changes CMAKE_C_FLAGS for its directory, and
# enables assembly only by looking at the host processor, which is wrong for macOS universal
# builds. The library sources need no configuration step; the upstream lib/README.md describes
# this "modular build". The x86-64 assembly Huffman decoder is left out (ZSTD_DISABLE_ASM, as
# upstream does for MSVC), so the same portable C code is built with every compiler.

include_guard(GLOBAL)

include(StarbenchSharedLink)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit).
set(STARBENCH_ZSTD_REPOSITORY "https://github.com/facebook/zstd.git")
set(STARBENCH_ZSTD_TAG "v1.6.0")
set(STARBENCH_ZSTD_COMMIT "916e8e70b33317d469a41ee837e47317807815c8")
set(STARBENCH_ZSTD_VERSION "1.6.0")

# A shared library that calls the zstd functions libXISF uses, for starbench_check_shared_link.
set(_starbench_zstd_link_check [=[
#include <zstd.h>
size_t starbench_check_zstd(void* target, size_t size, const void* source, size_t count) {
    size_t result = ZSTD_compress(target, size, source, count, ZSTD_maxCLevel());
    result += ZSTD_decompress(target, size, source, count) + ZSTD_compressBound(count);
    return ZSTD_isError(result) ? 0 : result;
}
]=])

# Sets <target> in the caller to the target of an installed zstd, or to "" if none is found.
function(_starbench_find_installed_zstd target)
    set(${target} "" PARENT_SCOPE)
    # Global, so that targets in other directories (tests, command line) can resolve them.
    set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
    find_package(zstd CONFIG QUIET)
    # zstd::libzstd exists from 1.5.6 on; older packages define only the other two.
    set(_candidates zstd::libzstd zstd::libzstd_shared zstd::libzstd_static)
    if(CMAKE_POSITION_INDEPENDENT_CODE)
        set(_candidates zstd::libzstd_shared zstd::libzstd zstd::libzstd_static)
    endif()
    set(_found "")
    foreach(_candidate IN LISTS _candidates)
        if(TARGET ${_candidate})
            set(_found ${_candidate})
            set(_version "${zstd_VERSION}")
            set(_description "${zstd_VERSION} (${_candidate})")
            break()
        endif()
    endforeach()
    if(NOT _found)
        find_package(PkgConfig QUIET)
        if(PKG_CONFIG_FOUND)
            pkg_check_modules(STARBENCH_ZSTD QUIET IMPORTED_TARGET GLOBAL libzstd)
            if(STARBENCH_ZSTD_FOUND)
                set(_found PkgConfig::STARBENCH_ZSTD)
                set(_version "${STARBENCH_ZSTD_VERSION}")
                set(_description "${STARBENCH_ZSTD_VERSION} (pkg-config)")
            endif()
        endif()
    endif()
    if(NOT _found)
        message(STATUS "zstd: no installed zstd found; building it from source")
        return()
    endif()
    starbench_check_shared_link(_linkable zstd check_zstd.c "${_starbench_zstd_link_check}"
        ${_found})
    if(NOT _linkable)
        message(STATUS "zstd: the installed zstd ${_description} cannot be linked into the "
            "Python extension module (not position-independent); building it from source")
        return()
    endif()
    message(STATUS "zstd: using the installed zstd ${_description}")
    starbench_record_installed(zstd "${_version}")
    set(${target} ${_found} PARENT_SCOPE)
endfunction()

# Fetches zstd and builds its library as the static library starbench_libzstd.
function(_starbench_fetch_zstd)
    include(FetchContent)
    FetchContent_Declare(zstd
        GIT_REPOSITORY "${STARBENCH_ZSTD_REPOSITORY}"
        GIT_TAG "${STARBENCH_ZSTD_TAG}"
        GIT_SHALLOW TRUE
        # Sources only: a subdirectory without CMakeLists.txt keeps FetchContent_MakeAvailable
        # from adding zstd's own build.
        SOURCE_SUBDIR "no-cmake-build"
    )
    FetchContent_MakeAvailable(zstd)
    starbench_verify_fetched_commit(zstd "${zstd_SOURCE_DIR}" "${STARBENCH_ZSTD_COMMIT}")
    set(_lib "${zstd_SOURCE_DIR}/lib")
    if(NOT EXISTS "${_lib}/zstd.h")
        message(FATAL_ERROR "zstd: the sources in ${zstd_SOURCE_DIR} are incomplete")
    endif()
    message(STATUS "zstd: building zstd ${STARBENCH_ZSTD_VERSION} from source")

    # Compression and decompression with their common code; no dictionary builder, no legacy
    # formats, no multithreading (libXISF uses the single-call functions).
    file(GLOB _sources CONFIGURE_DEPENDS
        "${_lib}/common/*.c" "${_lib}/compress/*.c" "${_lib}/decompress/*.c")
    add_library(starbench_libzstd STATIC ${_sources})
    target_compile_definitions(starbench_libzstd PRIVATE ZSTD_DISABLE_ASM ZSTD_LEGACY_SUPPORT=0)
    starbench_target_third_party(starbench_libzstd)

    # Users see only the public headers, copied into the build directory, as system headers.
    set(_public "${CMAKE_CURRENT_BINARY_DIR}/zstd-include")
    foreach(_header IN ITEMS zstd.h zstd_errors.h)
        configure_file("${_lib}/${_header}" "${_public}/${_header}" COPYONLY)
    endforeach()
    target_include_directories(starbench_libzstd SYSTEM INTERFACE "${_public}")
endfunction()

add_library(starbench_zstd INTERFACE)

set(_starbench_zstd_target "")
if(NOT STARBENCH_FETCH_ZSTD)
    _starbench_find_installed_zstd(_starbench_zstd_target)
endif()
if(NOT _starbench_zstd_target)
    _starbench_fetch_zstd()
    set(_starbench_zstd_target starbench_libzstd)
endif()
target_link_libraries(starbench_zstd INTERFACE ${_starbench_zstd_target})
unset(_starbench_zstd_target)
