# SPDX-License-Identifier: GPL-3.0-or-later

# Vulkan-Headers (https://github.com/KhronosGroup/Vulkan-Headers, Apache-2.0 for the C headers)
# for the Vulkan implementation of the GPU backend. Included by
# StarbenchVulkan.cmake; the first inclusion defines the INTERFACE target starbench_vulkan_headers,
# which carries the directory of vulkan/vulkan_core.h as a system include directory.
#
# Only the headers are needed: the engine does not link the Vulkan loader at build time but loads
# it when the program runs (see StarbenchVolk.cmake).
#
# Installed headers of at least STARBENCH_VULKAN_HEADERS_MINIMUM_VERSION are used when one of these
# finds them: find_package(VulkanHeaders CONFIG), for the package configuration file that upstream
# installs (target Vulkan::Headers), or CMake's FindVulkan module, which also looks at the
# VULKAN_SDK environment variable of the Vulkan SDK. Otherwise, or when
# STARBENCH_FETCH_VULKAN_HEADERS is ON, the pinned release is fetched. Its CMake project is not
# used; the include directory is all that is needed.
#
# The minimum is 1.3.272, the first release with VK_EXT_layer_settings, through which the tests
# switch on synchronisation validation.

include_guard(GLOBAL)

set(STARBENCH_VULKAN_HEADERS_MINIMUM_VERSION 1.3.272)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit). v1.4.341 is an annotated tag; the commit is the one it
# points to. The release matches the volk and glslang releases of the same Vulkan SDK (1.4.341.0).
set(STARBENCH_VULKAN_HEADERS_REPOSITORY "https://github.com/KhronosGroup/Vulkan-Headers.git")
set(STARBENCH_VULKAN_HEADERS_TAG "v1.4.341")
set(STARBENCH_VULKAN_HEADERS_COMMIT "b5c8f996196ba4aa6d8f97e52b5d3b6e70f7e4e2")
set(STARBENCH_VULKAN_HEADERS_VERSION "1.4.341")

# Sets <include_dir> in the caller to the include directory of installed Vulkan headers of a
# supported version, or to "" if there are none.
function(_starbench_find_installed_vulkan_headers include_dir)
    set(${include_dir} "" PARENT_SCOPE)

    set(_version "")
    set(_dir "")
    find_package(VulkanHeaders CONFIG QUIET)
    if(TARGET Vulkan::Headers)
        set(_version "${VulkanHeaders_VERSION}")
        get_target_property(_dir Vulkan::Headers INTERFACE_INCLUDE_DIRECTORIES)
    else()
        find_package(Vulkan QUIET)
        if(Vulkan_INCLUDE_DIR)
            set(_version "${Vulkan_VERSION}")
            set(_dir "${Vulkan_INCLUDE_DIR}")
        endif()
    endif()

    if(NOT _dir)
        message(STATUS "Vulkan-Headers: no installed Vulkan headers found; fetching them")
        return()
    endif()
    if(NOT _version)
        message(STATUS "Vulkan-Headers: cannot tell the version of the installed headers in "
            "${_dir}; fetching them")
        return()
    endif()
    if(_version VERSION_LESS STARBENCH_VULKAN_HEADERS_MINIMUM_VERSION)
        message(STATUS "Vulkan-Headers: the installed headers ${_version} are older than "
            "${STARBENCH_VULKAN_HEADERS_MINIMUM_VERSION}; fetching them")
        return()
    endif()
    message(STATUS "Vulkan-Headers: using the installed headers ${_version} (${_dir})")
    starbench_record_installed(vulkan_headers "${_version}")
    set(${include_dir} "${_dir}" PARENT_SCOPE)
endfunction()

# Fetches the pinned Vulkan-Headers release. Sets <include_dir> in the caller to its include
# directory.
function(_starbench_fetch_vulkan_headers include_dir)
    include(FetchContent)
    FetchContent_Declare(vulkan_headers
        GIT_REPOSITORY "${STARBENCH_VULKAN_HEADERS_REPOSITORY}"
        GIT_TAG "${STARBENCH_VULKAN_HEADERS_TAG}"
        GIT_SHALLOW TRUE
        # Sources only: a subdirectory without CMakeLists.txt keeps FetchContent_MakeAvailable
        # from adding upstream's own build, which only adds install and test rules.
        SOURCE_SUBDIR "no-cmake-build"
    )
    FetchContent_MakeAvailable(vulkan_headers)
    starbench_verify_fetched_commit(vulkan_headers "${vulkan_headers_SOURCE_DIR}"
        "${STARBENCH_VULKAN_HEADERS_COMMIT}")
    if(NOT EXISTS "${vulkan_headers_SOURCE_DIR}/include/vulkan/vulkan_core.h")
        message(FATAL_ERROR
            "Vulkan-Headers: the sources in ${vulkan_headers_SOURCE_DIR} are incomplete")
    endif()
    message(STATUS
        "Vulkan-Headers: using the fetched headers ${STARBENCH_VULKAN_HEADERS_VERSION}")
    set(${include_dir} "${vulkan_headers_SOURCE_DIR}/include" PARENT_SCOPE)
endfunction()

set(_starbench_vulkan_include_dir "")
if(NOT STARBENCH_FETCH_VULKAN_HEADERS)
    _starbench_find_installed_vulkan_headers(_starbench_vulkan_include_dir)
endif()
if(NOT _starbench_vulkan_include_dir)
    _starbench_fetch_vulkan_headers(_starbench_vulkan_include_dir)
endif()

add_library(starbench_vulkan_headers INTERFACE)
target_include_directories(starbench_vulkan_headers SYSTEM INTERFACE
    ${_starbench_vulkan_include_dir})
# No function prototypes: every Vulkan function is called through pointers that volk loads.
target_compile_definitions(starbench_vulkan_headers INTERFACE VK_NO_PROTOTYPES)
unset(_starbench_vulkan_include_dir)
