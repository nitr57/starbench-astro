# SPDX-License-Identifier: GPL-3.0-or-later

# volk (https://github.com/zeux/volk, MIT licence), the loader of Vulkan functions for the Vulkan
# implementation of the GPU backend. Included by StarbenchVulkan.cmake; the first inclusion defines
# the static library starbench_volk.
#
# volk opens the Vulkan loader (libvulkan.so.1, vulkan-1.dll) when the program asks for it and
# fetches every Vulkan function through vkGetInstanceProcAddr and vkGetDeviceProcAddr. The engine
# therefore does not link the loader at build time, and a program built with GPU support starts on
# a machine without any Vulkan loader or driver; it then has no GPU devices. volk also defines the
# Vulkan functions as global function pointers under their usual names, which is what libraries
# written against the plain Vulkan interface expect.
#
# volk.c is always compiled here, against the Vulkan headers of starbench_vulkan_headers. volk's
# function tables (VolkInstanceTable, VolkDeviceTable) are structs whose members depend on the
# headers they are compiled with, so the code that fills them and the code that reads them must see
# the same headers; a separately built volk library would not guarantee that.
#
# The sources come from an installed volk of at least STARBENCH_VOLK_MINIMUM_VERSION when
# find_package(volk CONFIG) finds one that installed volk.c next to volk.h (upstream does, for its
# target volk::volk_headers). Otherwise, or when STARBENCH_FETCH_VOLK is ON, the pinned release is
# fetched; its CMake project is not used. The minimum is 335 (volk versions count Vulkan header
# releases), the first release with volkLoadInstanceTable, through which every device keeps the
# functions of its own Vulkan instance.

include_guard(GLOBAL)

set(STARBENCH_VOLK_MINIMUM_VERSION 335)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit). volk tags the release of each Vulkan SDK.
set(STARBENCH_VOLK_REPOSITORY "https://github.com/zeux/volk.git")
set(STARBENCH_VOLK_TAG "vulkan-sdk-1.4.341.0")
set(STARBENCH_VOLK_COMMIT "d979819fd03de3a7606d6e23d6ff4968942599da")
set(STARBENCH_VOLK_VERSION "341")

# Sets <source_dir> in the caller to the directory with volk.h and volk.c of an installed volk of a
# supported version, or to "" if there is none.
function(_starbench_find_installed_volk source_dir)
    set(${source_dir} "" PARENT_SCOPE)
    find_package(volk ${STARBENCH_VOLK_MINIMUM_VERSION} CONFIG QUIET)
    # Another library of the same name (a vector library from GNU Radio) defines Volk::volk
    # instead; checking for upstream's target keeps it from being picked up.
    if(NOT TARGET volk::volk_headers)
        message(STATUS "volk: no installed volk ${STARBENCH_VOLK_MINIMUM_VERSION} or newer "
            "found; fetching it")
        return()
    endif()
    get_target_property(_include_dirs volk::volk_headers INTERFACE_INCLUDE_DIRECTORIES)
    find_path(STARBENCH_VOLK_SOURCE_DIR NAMES volk.c HINTS ${_include_dirs} NO_DEFAULT_PATH)
    mark_as_advanced(STARBENCH_VOLK_SOURCE_DIR)
    if(NOT STARBENCH_VOLK_SOURCE_DIR OR NOT EXISTS "${STARBENCH_VOLK_SOURCE_DIR}/volk.h")
        message(STATUS "volk: the installed volk ${volk_VERSION} has no volk.c next to volk.h; "
            "fetching it")
        return()
    endif()
    message(STATUS "volk: using the installed volk ${volk_VERSION} (${STARBENCH_VOLK_SOURCE_DIR})")
    starbench_record_installed(volk "${volk_VERSION}")
    set(${source_dir} "${STARBENCH_VOLK_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

# Fetches the pinned volk release. Sets <source_dir> in the caller to the directory with volk.h
# and volk.c.
function(_starbench_fetch_volk source_dir)
    include(FetchContent)
    FetchContent_Declare(volk
        GIT_REPOSITORY "${STARBENCH_VOLK_REPOSITORY}"
        GIT_TAG "${STARBENCH_VOLK_TAG}"
        GIT_SHALLOW TRUE
        # Sources only: a subdirectory without CMakeLists.txt keeps FetchContent_MakeAvailable
        # from adding upstream's own build.
        SOURCE_SUBDIR "no-cmake-build"
    )
    FetchContent_MakeAvailable(volk)
    starbench_verify_fetched_commit(volk "${volk_SOURCE_DIR}" "${STARBENCH_VOLK_COMMIT}")
    if(NOT EXISTS "${volk_SOURCE_DIR}/volk.c" OR NOT EXISTS "${volk_SOURCE_DIR}/volk.h")
        message(FATAL_ERROR "volk: the sources in ${volk_SOURCE_DIR} are incomplete")
    endif()
    message(STATUS "volk: building the fetched volk ${STARBENCH_VOLK_VERSION}")
    set(${source_dir} "${volk_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

include(StarbenchVulkanHeaders)

set(_starbench_volk_dir "")
if(NOT STARBENCH_FETCH_VOLK)
    _starbench_find_installed_volk(_starbench_volk_dir)
endif()
if(NOT _starbench_volk_dir)
    _starbench_fetch_volk(_starbench_volk_dir)
endif()

# Users see volk.h as a system header; volk.c is compiled as the third-party code it is. Its
# header is copied into the build directory so that the include directory holds nothing else.
add_library(starbench_volk STATIC "${_starbench_volk_dir}/volk.c")
configure_file("${_starbench_volk_dir}/volk.h" "${CMAKE_CURRENT_BINARY_DIR}/volk-include/volk.h"
    COPYONLY)
target_include_directories(starbench_volk PRIVATE "${_starbench_volk_dir}")
target_include_directories(starbench_volk SYSTEM INTERFACE
    "${CMAKE_CURRENT_BINARY_DIR}/volk-include")
target_link_libraries(starbench_volk PUBLIC starbench_vulkan_headers ${CMAKE_DL_LIBS})
starbench_target_third_party(starbench_volk)
unset(_starbench_volk_dir)
