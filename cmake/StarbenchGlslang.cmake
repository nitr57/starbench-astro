# SPDX-License-Identifier: GPL-3.0-or-later

# glslang (https://github.com/KhronosGroup/glslang), the GLSL compiler of the GPU backend: compute
# shaders are compiled from GLSL to SPIR-V when the program creates a kernel. Its parts are under
# BSD-3-Clause, BSD-2-Clause, MIT and Apache-2.0, and its preprocessor also under a permissive
# NVIDIA licence (see docs/licensing.md). Included by StarbenchVulkan.cmake; the first inclusion
# defines the INTERFACE target starbench_glslang.
#
# The engine uses glslang's C interface (glslang/Include/glslang_c_interface.h and
# glslang/Public/resource_limits_c.h), which has the same include paths in the source tree and in
# an installation.
#
# An installed glslang of at least STARBENCH_GLSLANG_MINIMUM_VERSION is used when
# find_package(glslang CONFIG) finds one. The minimum is 14.0.0, the oldest release checked to
# install its CMake package with the targets glslang::glslang and
# glslang::glslang-default-resource-limits and to provide every function of the C interface used
# here. An installed glslang may consist of static or shared libraries and may depend on
# SPIRV-Tools (when it was built with the optimiser); starbench_glslang links the targets of its
# CMake package and whatever they name in turn, so no library names are written here. When the
# Python interface is built, it must also link into a shared library (starbench_check_shared_link):
# distributions often ship glslang as static libraries only, which need not be
# position-independent. Otherwise, or when STARBENCH_FETCH_GLSLANG is ON, the pinned release is
# fetched and built as static libraries with upstream's CMake project, which is needed because the
# sources of the grammar and of the build information are configured by it. The build is lean:
# GLSL input and SPIR-V output only, without HLSL, the SPIR-V optimiser (which would need
# SPIRV-Tools), the command-line programs, the tests and the install rules.

include_guard(GLOBAL)

include(StarbenchSharedLink)

set(STARBENCH_GLSLANG_MINIMUM_VERSION 14.0.0)

# A shared library that calls the parts of glslang's C interface the engine uses, for
# starbench_check_shared_link.
set(_starbench_glslang_link_check [=[
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
extern "C" int starbench_check_glslang(const glslang_input_t* input) {
    glslang_initialize_process();
    glslang_shader_t* shader = glslang_shader_create(input);
    glslang_program_t* program = glslang_program_create();
    int result = glslang_shader_preprocess(shader, input) + glslang_shader_parse(shader, input);
    glslang_program_add_shader(program, shader);
    result += glslang_program_link(program, 0);
    glslang_program_SPIRV_generate(program, GLSLANG_STAGE_COMPUTE);
    result += static_cast<int>(glslang_program_SPIRV_get_size(program));
    result += glslang_default_resource() != nullptr ? 1 : 0;
    glslang_program_delete(program);
    glslang_shader_delete(shader);
    glslang_finalize_process();
    return result;
}
]=])

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit). 16.2.0 is the glslang release of the Vulkan SDK
# 1.4.341.0, like the pinned Vulkan-Headers and volk.
set(STARBENCH_GLSLANG_REPOSITORY "https://github.com/KhronosGroup/glslang.git")
set(STARBENCH_GLSLANG_TAG "16.2.0")
set(STARBENCH_GLSLANG_COMMIT "f0bd0257c308b9a26562c1a30c4748a0219cc951")

# An installed glslang built with the SPIR-V optimiser names SPIRV-Tools-opt among its link
# dependencies, but some packagings of its CMake configuration do not look that package up. A bare
# name would then be passed to the linker as -lSPIRV-Tools-opt, without the SPIRV-Tools library it
# needs in turn. This looks up, as CMake packages, all names in the link interfaces of <targets>
# (and of the targets they name) that are not targets yet, so that each resolves to the imported
# target its own package defines with its dependencies. Names no package is found for stay as
# they are.
function(_starbench_resolve_link_dependencies targets)
    set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
    set(_pending ${targets})
    set(_seen "")
    while(_pending)
        list(POP_FRONT _pending _target)
        if(_target IN_LIST _seen)
            continue()
        endif()
        list(APPEND _seen "${_target}")
        get_target_property(_links ${_target} INTERFACE_LINK_LIBRARIES)
        if(NOT _links)
            continue()
        endif()
        foreach(_link IN LISTS _links)
            if(TARGET "${_link}")
                list(APPEND _pending "${_link}")
            elseif(_link MATCHES "^[A-Za-z][A-Za-z0-9_.+-]*$" AND NOT _link MATCHES "::")
                find_package(${_link} CONFIG QUIET)
                if(TARGET "${_link}")
                    list(APPEND _pending "${_link}")
                endif()
            endif()
        endforeach()
    endwhile()
endfunction()

# Adds an installed glslang of a supported version to starbench_glslang. Sets <found> in the caller
# to TRUE if it did.
function(_starbench_find_installed_glslang found)
    set(${found} FALSE PARENT_SCOPE)
    # Global, so that targets in other directories (tests, command line) can resolve them.
    set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
    # No version in the call: glslang's package accepts only requests of its own major version.
    find_package(glslang CONFIG QUIET)
    if(NOT TARGET glslang::glslang OR NOT TARGET glslang::glslang-default-resource-limits)
        message(STATUS "glslang: no installed glslang found; building it from source")
        return()
    endif()
    if(NOT glslang_VERSION OR glslang_VERSION VERSION_LESS STARBENCH_GLSLANG_MINIMUM_VERSION)
        message(STATUS "glslang: the installed glslang '${glslang_VERSION}' is older than "
            "${STARBENCH_GLSLANG_MINIMUM_VERSION}; building it from source")
        return()
    endif()
    set(_targets glslang::glslang glslang::glslang-default-resource-limits)
    # Releases before 15 keep the SPIR-V generator, including its part of the C interface, in a
    # library of its own.
    if(TARGET glslang::SPIRV)
        list(APPEND _targets glslang::SPIRV)
    endif()
    _starbench_resolve_link_dependencies("${_targets}")
    starbench_check_shared_link(_linkable glslang check_glslang.cpp
        "${_starbench_glslang_link_check}" ${_targets})
    if(NOT _linkable)
        message(STATUS "glslang: the installed glslang ${glslang_VERSION} cannot be linked into "
            "the Python extension module (not position-independent); building it from source")
        return()
    endif()
    target_link_libraries(starbench_glslang INTERFACE ${_targets})
    message(STATUS "glslang: using the installed glslang ${glslang_VERSION}")
    starbench_record_installed(glslang "${glslang_VERSION}")
    set(${found} TRUE PARENT_SCOPE)
endfunction()

# Fetches glslang and builds it as static libraries; adds them to starbench_glslang.
function(_starbench_fetch_glslang)
    include(FetchContent)

    # These variables are local to this function and so to glslang's directory. Option names as in
    # glslang's CMakeLists.txt of the pinned release.
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_COMPILE_WARNING_AS_ERROR OFF)
    set(BUILD_EXTERNAL OFF)
    set(BUILD_WERROR OFF)
    set(GLSLANG_TESTS OFF)
    set(GLSLANG_ENABLE_INSTALL OFF)
    set(ENABLE_GLSLANG_BINARIES OFF)
    set(ENABLE_GLSLANG_JS OFF)
    set(ENABLE_HLSL OFF)
    set(ENABLE_OPT OFF)
    set(ENABLE_SPIRV ON)
    # With exceptions, a failed allocation inside glslang reaches the engine as std::bad_alloc
    # instead of ending the program.
    set(ENABLE_EXCEPTIONS ON)

    FetchContent_Declare(glslang
        GIT_REPOSITORY "${STARBENCH_GLSLANG_REPOSITORY}"
        GIT_TAG "${STARBENCH_GLSLANG_TAG}"
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(glslang)
    starbench_verify_fetched_commit(glslang "${glslang_SOURCE_DIR}" "${STARBENCH_GLSLANG_COMMIT}")
    foreach(_target IN ITEMS glslang glslang-default-resource-limits)
        if(NOT TARGET ${_target})
            message(FATAL_ERROR
                "glslang ${STARBENCH_GLSLANG_TAG} did not define the target '${_target}'.")
        endif()
    endforeach()
    message(STATUS "glslang: building glslang ${STARBENCH_GLSLANG_TAG} from source")

    # glslang's warnings are its own business; its headers are system headers for its users.
    foreach(_target IN ITEMS glslang glslang-default-resource-limits MachineIndependent
            GenericCodeGen OSDependent SPIRV)
        if(TARGET ${_target})
            starbench_target_third_party(${_target})
            get_target_property(_include_dirs ${_target} INTERFACE_INCLUDE_DIRECTORIES)
            if(_include_dirs)
                set_target_properties(${_target} PROPERTIES
                    INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_include_dirs}")
            endif()
        endif()
    endforeach()
    target_link_libraries(starbench_glslang INTERFACE glslang glslang-default-resource-limits)
endfunction()

add_library(starbench_glslang INTERFACE)

set(_starbench_glslang_found FALSE)
if(NOT STARBENCH_FETCH_GLSLANG)
    _starbench_find_installed_glslang(_starbench_glslang_found)
endif()
if(NOT _starbench_glslang_found)
    _starbench_fetch_glslang()
endif()
unset(_starbench_glslang_found)
