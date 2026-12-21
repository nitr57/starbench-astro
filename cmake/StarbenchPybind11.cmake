# SPDX-License-Identifier: GPL-3.0-or-later

# pybind11 (https://github.com/pybind/pybind11, BSD-3-Clause), the C++ library the Python interface
# is written with. It consists of headers and of CMake functions that build an extension module
# for a Python interpreter; nothing of it is compiled on its own. Included by
# python/CMakeLists.txt; the first inclusion provides the function pybind11_add_module and the
# targets pybind11::module and pybind11::headers.
#
# Python must have been found before, with find_package(Python ... Development.Module) (see the
# top-level CMakeLists.txt). pybind11 then builds for that interpreter (its "FindPython mode").
#
# An installed pybind11 of at least STARBENCH_PYBIND11_MINIMUM_VERSION is used when
# find_package(pybind11 CONFIG) finds one. The minimum is 3.0.0, the first release that supports
# Python 3.14 and the oldest with every part of pybind11 the bindings use (among them
# gil_safe_call_once_and_store and the std::filesystem::path conversion). Otherwise, or when
# STARBENCH_FETCH_PYBIND11 is ON, the pinned release is fetched and added as a subdirectory,
# without its tests and install rules; its headers are system headers for the bindings, so the
# project's warning flags apply to the bindings only.

include_guard(GLOBAL)

set(STARBENCH_PYBIND11_MINIMUM_VERSION 3.0.0)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit).
set(STARBENCH_PYBIND11_REPOSITORY "https://github.com/pybind/pybind11.git")
set(STARBENCH_PYBIND11_TAG "v3.1.0")
set(STARBENCH_PYBIND11_COMMIT "97bf890db679505a14dfe547a5e77bb2bd05dc90")

# Sets <found> in the caller to TRUE if an installed pybind11 of a supported version was found.
function(_starbench_find_installed_pybind11 found)
    set(${found} FALSE PARENT_SCOPE)
    # Global, so that the imported targets can be used in every directory.
    set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
    # The FindPython mode, with the Python found before.
    set(PYBIND11_FINDPYTHON ON)
    # No version in the call: the package's version file decides compatibility by its own rules.
    find_package(pybind11 CONFIG QUIET)
    if(NOT pybind11_FOUND OR NOT COMMAND pybind11_add_module)
        message(STATUS "pybind11: no installed pybind11 found; fetching it")
        return()
    endif()
    if(NOT pybind11_VERSION OR pybind11_VERSION VERSION_LESS STARBENCH_PYBIND11_MINIMUM_VERSION)
        message(STATUS "pybind11: the installed pybind11 '${pybind11_VERSION}' is older than "
            "${STARBENCH_PYBIND11_MINIMUM_VERSION}; fetching it")
        return()
    endif()
    message(STATUS "pybind11: using the installed pybind11 ${pybind11_VERSION} (${pybind11_DIR})")
    set(${found} TRUE PARENT_SCOPE)
endfunction()

# Fetches pybind11 and adds it as a subdirectory.
function(_starbench_fetch_pybind11)
    include(FetchContent)

    # These variables are local to this function and so to pybind11's directory. Option names as
    # in pybind11's CMakeLists.txt of the pinned release.
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(PYBIND11_INSTALL OFF)
    set(PYBIND11_TEST OFF)
    set(PYBIND11_FINDPYTHON ON)

    FetchContent_Declare(pybind11
        GIT_REPOSITORY "${STARBENCH_PYBIND11_REPOSITORY}"
        GIT_TAG "${STARBENCH_PYBIND11_TAG}"
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(pybind11)
    starbench_verify_fetched_commit(pybind11 "${pybind11_SOURCE_DIR}"
        "${STARBENCH_PYBIND11_COMMIT}")
    if(NOT COMMAND pybind11_add_module)
        message(FATAL_ERROR
            "pybind11 ${STARBENCH_PYBIND11_TAG} did not define the function pybind11_add_module.")
    endif()
    message(STATUS "pybind11: using the fetched pybind11 ${STARBENCH_PYBIND11_TAG}")
endfunction()

set(_starbench_pybind11_found FALSE)
if(NOT STARBENCH_FETCH_PYBIND11)
    _starbench_find_installed_pybind11(_starbench_pybind11_found)
endif()
if(NOT _starbench_pybind11_found)
    _starbench_fetch_pybind11()
endif()
unset(_starbench_pybind11_found)
