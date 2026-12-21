# SPDX-License-Identifier: GPL-3.0-or-later

# libjpeg-turbo (https://libjpeg-turbo.org), whose libjpeg library is under the IJG License and
# whose build system is under the Modified (3-clause) BSD License, both permissive and compatible
# with GPL-3.0-or-later, for the export of images as JPEG files (engine/src/io/image_export.cpp).
# Included from engine/CMakeLists.txt; defines the INTERFACE library starbench_jpeg_dependencies.
#
# An installed libjpeg-turbo is used when find_package(JPEG) finds a libjpeg whose jconfig.h
# names a libjpeg-turbo version. Otherwise, or when STARBENCH_FETCH_JPEG is ON, a pinned
# libjpeg-turbo release is fetched from the upstream repository at configure time (for the
# notices, which compare its licence files) and built by ExternalProject as a static library:
# libjpeg-turbo's CMake project refuses to be added to another one and asks for ExternalProject.
# Only the libjpeg library is built, without the TurboJPEG library, the programs, the tests and
# the SIMD extensions (which would need an assembler; encoding speed does not matter for
# exporting one image). The export uses the libjpeg API alone (jpeg_write_marker for the ICC
# profile, not libjpeg-turbo's own jpeg_write_icc_profile), so any libjpeg-turbo will do.

include_guard(GLOBAL)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit).
set(STARBENCH_LIBJPEG_TURBO_REPOSITORY "https://github.com/libjpeg-turbo/libjpeg-turbo.git")
set(STARBENCH_LIBJPEG_TURBO_TAG "3.2.1")
set(STARBENCH_LIBJPEG_TURBO_COMMIT "7b4993786d856cbccabfc0ed2f923ba000e326cc")

# Looks for an installed libjpeg-turbo. Sets <found> in the caller to TRUE and creates the global
# imported target JPEG::JPEG if one is usable.
function(_starbench_find_installed_jpeg found)
    set(${found} FALSE PARENT_SCOPE)
    # Global, so that targets in other directories (tests, command line) can resolve JPEG::JPEG.
    set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL ON)
    find_package(JPEG QUIET)
    if(NOT JPEG_FOUND OR NOT TARGET JPEG::JPEG)
        message(STATUS "libjpeg-turbo: no installed libjpeg found; building it from source")
        return()
    endif()
    # The version of libjpeg-turbo, which its jconfig.h states (next to jpeglib.h, or in a
    # folder of the architecture on Debian and Ubuntu).
    set(_version "")
    foreach(_dir IN LISTS JPEG_INCLUDE_DIRS)
        file(GLOB _configs "${_dir}/jconfig.h" "${_dir}/*/jconfig.h")
        foreach(_config IN LISTS _configs)
            file(STRINGS "${_config}" _line REGEX "^#define[ \t]+LIBJPEG_TURBO_VERSION[ \t]")
            if(_line)
                string(REGEX REPLACE "^#define[ \t]+LIBJPEG_TURBO_VERSION[ \t]+([0-9.]+).*$"
                    "\\1" _version "${_line}")
                break()
            endif()
        endforeach()
        if(_version)
            break()
        endif()
    endforeach()
    if(NOT _version)
        message(STATUS "libjpeg-turbo: the installed libjpeg is not libjpeg-turbo; building "
            "libjpeg-turbo from source")
        return()
    endif()
    message(STATUS "libjpeg-turbo: using the installed libjpeg-turbo ${_version}")
    starbench_record_installed(libjpeg_turbo "${_version}")
    set(${found} TRUE PARENT_SCOPE)
endfunction()

# Fetches libjpeg-turbo and builds its static libjpeg with ExternalProject into the build folder;
# starbench_jpeg_dependencies links it.
function(_starbench_fetch_jpeg)
    include(FetchContent)
    include(ExternalProject)
    FetchContent_Declare(libjpeg_turbo
        GIT_REPOSITORY "${STARBENCH_LIBJPEG_TURBO_REPOSITORY}"
        GIT_TAG "${STARBENCH_LIBJPEG_TURBO_TAG}"
        GIT_SHALLOW TRUE
        # Sources only: a subdirectory without CMakeLists.txt keeps FetchContent_MakeAvailable
        # from adding libjpeg-turbo's own project, which ExternalProject builds instead.
        SOURCE_SUBDIR "no-cmake-build"
    )
    FetchContent_MakeAvailable(libjpeg_turbo)
    starbench_verify_fetched_commit(libjpeg_turbo "${libjpeg_turbo_SOURCE_DIR}"
        "${STARBENCH_LIBJPEG_TURBO_COMMIT}")
    message(STATUS "libjpeg-turbo: building libjpeg-turbo ${STARBENCH_LIBJPEG_TURBO_TAG} from "
        "source")

    set(_prefix "${CMAKE_BINARY_DIR}/_deps/libjpeg_turbo-install")
    # libjpeg-turbo names its static library jpeg-static.lib for MSVC and libjpeg.a otherwise.
    if(MSVC OR CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
        set(_library "${_prefix}/lib/jpeg-static.lib")
    else()
        set(_library "${_prefix}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}jpeg.a")
    endif()
    # The compiler, the target system and the settings that make the library linkable into the
    # programs and the Python module. The generator, its platform and toolset are passed by
    # ExternalProject itself.
    set(_arguments
        "-DCMAKE_INSTALL_PREFIX=${_prefix}"
        -DCMAKE_INSTALL_LIBDIR=lib
        -DCMAKE_INSTALL_INCLUDEDIR=include
        -DCMAKE_BUILD_TYPE=Release
        "-DCMAKE_POSITION_INDEPENDENT_CODE=${CMAKE_POSITION_INDEPENDENT_CODE}"
        -DENABLE_SHARED=OFF
        -DENABLE_STATIC=ON
        -DWITH_TURBOJPEG=OFF
        -DWITH_TOOLS=OFF
        -DWITH_TESTS=OFF
        -DWITH_SIMD=OFF)
    # The generators of Visual Studio and Xcode choose the compiler themselves.
    if(NOT CMAKE_GENERATOR MATCHES "Visual Studio|Xcode")
        list(APPEND _arguments "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}")
    endif()
    foreach(_variable IN ITEMS CMAKE_TOOLCHAIN_FILE CMAKE_OSX_ARCHITECTURES
            CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_OSX_SYSROOT CMAKE_MSVC_RUNTIME_LIBRARY
            CMAKE_C_COMPILER_LAUNCHER)
        if(DEFINED ${_variable} AND NOT "${${_variable}}" STREQUAL "")
            # Lists (several architectures, a launcher with arguments) with '|', which
            # LIST_SEPARATOR below turns back into ';'.
            string(REPLACE ";" "|" _value "${${_variable}}")
            list(APPEND _arguments "-D${_variable}=${_value}")
        endif()
    endforeach()
    ExternalProject_Add(starbench_libjpeg_turbo_build
        SOURCE_DIR "${libjpeg_turbo_SOURCE_DIR}"
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/libjpeg_turbo-build"
        INSTALL_DIR "${_prefix}"
        DOWNLOAD_COMMAND ""
        UPDATE_COMMAND ""
        LIST_SEPARATOR "|"
        CMAKE_ARGS ${_arguments}
        BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config Release
        INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR> --config Release
        BUILD_BYPRODUCTS "${_library}"
    )
    # The folder must exist when the build is generated, before the library is installed there.
    file(MAKE_DIRECTORY "${_prefix}/include")
    target_link_libraries(starbench_jpeg_dependencies INTERFACE "${_library}")
    target_include_directories(starbench_jpeg_dependencies SYSTEM INTERFACE "${_prefix}/include")
    add_dependencies(starbench_jpeg_dependencies starbench_libjpeg_turbo_build)
endfunction()

add_library(starbench_jpeg_dependencies INTERFACE)

set(_starbench_jpeg_found FALSE)
if(NOT STARBENCH_FETCH_JPEG)
    _starbench_find_installed_jpeg(_starbench_jpeg_found)
endif()
if(_starbench_jpeg_found)
    target_link_libraries(starbench_jpeg_dependencies INTERFACE JPEG::JPEG)
else()
    _starbench_fetch_jpeg()
endif()
unset(_starbench_jpeg_found)
