# SPDX-License-Identifier: GPL-3.0-or-later

# libpng (http://www.libpng.org/pub/png/libpng.html), under the PNG Reference Library License
# version 2, a permissive licence compatible with GPL-3.0-or-later, for the export of images as
# PNG files (engine/src/io/image_export.cpp). Included from engine/CMakeLists.txt; defines the
# INTERFACE library starbench_png_dependencies.
#
# An installed libpng of at least STARBENCH_PNG_MINIMUM_VERSION is used when find_package(PNG)
# finds one. Otherwise, or when STARBENCH_FETCH_PNG is ON, a pinned libpng release is fetched
# from the upstream repository and built as a static library with libpng's own CMake project,
# which supports being added to another project. It needs zlib, which StarbenchZlib.cmake
# provides (installed, or built from source).
#
# The minimum version is 1.6.0: png_set_sRGB_gAMA_and_cHRM and the handling of the sRGB chunk
# that the export relies on are those of the 1.6 series.

include_guard(GLOBAL)

set(STARBENCH_PNG_MINIMUM_VERSION 1.6.0)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit).
set(STARBENCH_LIBPNG_REPOSITORY "https://github.com/pnggroup/libpng.git")
set(STARBENCH_LIBPNG_TAG "v1.6.59")
set(STARBENCH_LIBPNG_COMMIT "cd952f49f95bb27154ae77dbb103032d95f6e580")

# Looks for an installed libpng of a supported version. Sets <found> in the caller to TRUE and
# creates the global imported target PNG::PNG if one is usable.
function(_starbench_find_installed_png found)
    set(${found} FALSE PARENT_SCOPE)
    # Global, so that the targets that link the engine in other directories (tests, command line)
    # can resolve PNG::PNG and whatever it links.
    set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
    find_package(PNG QUIET)
    if(NOT PNG_FOUND OR NOT TARGET PNG::PNG)
        message(STATUS "libpng: no installed libpng found; building it from source")
        return()
    endif()
    # PNG_VERSION exists since CMake 4.2, PNG_VERSION_STRING before.
    set(_version "${PNG_VERSION}")
    if(NOT _version)
        set(_version "${PNG_VERSION_STRING}")
    endif()
    if(NOT _version OR _version VERSION_LESS STARBENCH_PNG_MINIMUM_VERSION)
        message(STATUS "libpng: the installed libpng '${_version}' is older than "
            "${STARBENCH_PNG_MINIMUM_VERSION}; building it from source")
        return()
    endif()
    message(STATUS "libpng: using the installed libpng ${_version}")
    starbench_record_installed(libpng "${_version}")
    set(${found} TRUE PARENT_SCOPE)
endfunction()

# Fetches libpng and builds it as the static library target png_static.
function(_starbench_fetch_png)
    include(FetchContent)
    include(StarbenchZlib)

    # Local to this function and so to libpng's directory. Option names as in libpng's
    # CMakeLists.txt of the pinned release.
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_COMPILE_WARNING_AS_ERROR OFF)
    set(PNG_SHARED OFF)
    set(PNG_STATIC ON)
    set(PNG_FRAMEWORK OFF)
    set(PNG_TESTS OFF)
    set(PNG_TOOLS OFF)
    set(PNG_EXECUTABLES OFF)
    set(SKIP_INSTALL_ALL ON)

    FetchContent_Declare(libpng
        GIT_REPOSITORY "${STARBENCH_LIBPNG_REPOSITORY}"
        GIT_TAG "${STARBENCH_LIBPNG_TAG}"
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(libpng)
    starbench_verify_fetched_commit(libpng "${libpng_SOURCE_DIR}" "${STARBENCH_LIBPNG_COMMIT}")
    if(NOT TARGET png_static)
        message(FATAL_ERROR
            "libpng ${STARBENCH_LIBPNG_TAG} did not define the target 'png_static'.")
    endif()
    message(STATUS "libpng: building libpng ${STARBENCH_LIBPNG_TAG} from source")
    starbench_target_third_party(png_static)
    get_target_property(_include_dirs png_static INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(png_static PROPERTIES
        INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_include_dirs}")
endfunction()

add_library(starbench_png_dependencies INTERFACE)

set(_starbench_png_found FALSE)
if(NOT STARBENCH_FETCH_PNG)
    _starbench_find_installed_png(_starbench_png_found)
endif()
if(_starbench_png_found)
    target_link_libraries(starbench_png_dependencies INTERFACE PNG::PNG)
else()
    _starbench_fetch_png()
    target_link_libraries(starbench_png_dependencies INTERFACE png_static)
endif()
unset(_starbench_png_found)
