# SPDX-License-Identifier: GPL-3.0-or-later

# Dependencies of the TIFF format: libtiff (https://libtiff.gitlab.io/libtiff/), under the libtiff
# licence, a permissive BSD-style licence compatible with GPL-3.0-or-later. Included from
# engine/CMakeLists.txt when STARBENCH_WITH_TIFF is ON; defines the INTERFACE library
# starbench_tiff_dependencies.
#
# An installed libtiff of at least STARBENCH_TIFF_MINIMUM_VERSION is used when find_package(TIFF)
# finds one. Otherwise, or when STARBENCH_FETCH_TIFF is ON, a pinned libtiff release is fetched
# from the upstream repository and built as a static library with only the codecs that need no
# further libraries (LZW, PackBits and the other built-in ones) plus Deflate. Deflate needs zlib,
# which StarbenchZlib.cmake provides (installed, or built from source), so that Deflate-compressed
# TIFF files, which are common, are readable on machines without zlib (Windows).
#
# The minimum version is 4.5.0 because tiff_format.cpp needs TIFFOpenExt and TIFFOpenWExt with
# per-handle error and warning handlers (TIFFOpenOptions), which first appeared in 4.5.0.

set(STARBENCH_TIFF_MINIMUM_VERSION 4.5.0)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit).
set(STARBENCH_LIBTIFF_REPOSITORY "https://gitlab.com/libtiff/libtiff.git")
set(STARBENCH_LIBTIFF_TAG "v4.7.2")
set(STARBENCH_LIBTIFF_COMMIT "d01a94be176f5f6a87f7ee1c0b32e65416aa2b4d")

# Looks for an installed libtiff of a supported version. Sets <found> in the caller to TRUE and
# creates the global imported target TIFF::TIFF if one is usable.
function(_starbench_find_installed_tiff found)
    set(${found} FALSE PARENT_SCOPE)
    # Global, so that the targets that link the engine in other directories (tests, command line)
    # can resolve TIFF::TIFF and whatever it links.
    set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
    find_package(TIFF QUIET)
    if(NOT TIFF_FOUND)
        message(STATUS "libtiff: no installed libtiff found; building it from source")
        return()
    endif()
    # TIFF_VERSION exists since CMake 4.2, TIFF_VERSION_STRING before.
    set(_version "${TIFF_VERSION}")
    if(NOT _version)
        set(_version "${TIFF_VERSION_STRING}")
    endif()
    if(NOT _version)
        message(STATUS
            "libtiff: cannot tell the version of the installed libtiff; building it from source")
        return()
    endif()
    if(_version VERSION_LESS STARBENCH_TIFF_MINIMUM_VERSION)
        message(STATUS "libtiff: the installed libtiff ${_version} is older than "
            "${STARBENCH_TIFF_MINIMUM_VERSION}; building it from source")
        return()
    endif()
    message(STATUS "libtiff: using the installed libtiff ${_version}")
    starbench_record_installed(libtiff "${_version}")
    set(${found} TRUE PARENT_SCOPE)
endfunction()

# Fetches libtiff and builds it as the static library target tiff.
function(_starbench_fetch_tiff)
    include(FetchContent)

    # Deflate support: ZLIB::ZLIB, which libtiff's find_package(ZLIB) finds as well.
    include(StarbenchZlib)

    # These variables are local to this function and so to libtiff's directory. libtiff declares
    # cmake_policy(VERSION 3.10), so option() ignores normal variables unless CMP0077 defaults to
    # NEW. Option names as in libtiff's CMakeLists.txt and cmake/*.cmake of the pinned release.
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    # libtiff's warnings are its own business; never turn them into errors here.
    set(CMAKE_COMPILE_WARNING_AS_ERROR OFF)
    set(tiff-static ON)
    set(tiff-tools OFF)
    set(tiff-tests OFF)
    set(tiff-contrib OFF)
    set(tiff-docs OFF)
    set(tiff-install OFF)
    set(tiff-cxx OFF)
    set(tiff-opengl OFF)
    set(zlib ON)
    set(libdeflate OFF)
    set(jpeg OFF)
    set(old-jpeg OFF)
    set(jpeg12 OFF)
    set(jbig OFF)
    set(lerc OFF)
    set(lzma OFF)
    set(zstd OFF)
    set(webp OFF)

    FetchContent_Declare(libtiff
        GIT_REPOSITORY "${STARBENCH_LIBTIFF_REPOSITORY}"
        GIT_TAG "${STARBENCH_LIBTIFF_TAG}"
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(libtiff)
    starbench_verify_fetched_commit(libtiff "${libtiff_SOURCE_DIR}" "${STARBENCH_LIBTIFF_COMMIT}")
    if(NOT TARGET tiff)
        message(FATAL_ERROR "libtiff ${STARBENCH_LIBTIFF_TAG} did not define the target 'tiff'.")
    endif()
    message(STATUS "libtiff: building libtiff ${STARBENCH_LIBTIFF_TAG} from source")

    # Our warning flags (and warnings as errors) apply to our code only: libtiff's headers are
    # system headers for its users.
    get_target_property(_include_dirs tiff INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(tiff PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_include_dirs}")
endfunction()

add_library(starbench_tiff_dependencies INTERFACE)

set(_starbench_tiff_found FALSE)
if(NOT STARBENCH_FETCH_TIFF)
    _starbench_find_installed_tiff(_starbench_tiff_found)
endif()

if(_starbench_tiff_found)
    get_target_property(_starbench_tiff_include_dirs TIFF::TIFF INTERFACE_INCLUDE_DIRECTORIES)
    target_link_libraries(starbench_tiff_dependencies INTERFACE TIFF::TIFF)
else()
    _starbench_fetch_tiff()
    get_target_property(_starbench_tiff_include_dirs tiff INTERFACE_INCLUDE_DIRECTORIES)
    target_link_libraries(starbench_tiff_dependencies INTERFACE tiff)
endif()
if(_starbench_tiff_include_dirs)
    target_include_directories(starbench_tiff_dependencies SYSTEM INTERFACE
        ${_starbench_tiff_include_dirs})
endif()
unset(_starbench_tiff_found)
unset(_starbench_tiff_include_dirs)
