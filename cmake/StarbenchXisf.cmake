# SPDX-License-Identifier: GPL-3.0-or-later

# Dependencies of XISF support: libXISF by Dušan Poizl (GPL-3.0-or-later,
# https://gitea.nouspiro.space/nou/libXISF). Included from engine/CMakeLists.txt when
# STARBENCH_WITH_XISF is ON; defines the INTERFACE target starbench_xisf_dependencies.
#
# An installed libXISF of at least STARBENCH_XISF_MINIMUM_VERSION is used when one is found.
# Upstream installs a pkg-config file (libxisf.pc) and no CMake package, so it is looked up with
# pkg-config. Some distributions ship a libxisf.pc whose private requirements (liblz4, pugixml)
# have no .pc file installed, which makes pkg-config reject the package; then its version and
# directories are still read from libxisf.pc and the header and library are searched for there.
# The minimum is 0.2.17: older releases return wrong pixels instead of an error for corrupt zlib
# and LZ4 data and cannot read big-endian data blocks.
#
# Otherwise (no installed libXISF, an older one, one of unknown version, or STARBENCH_FETCH_XISF
# ON), the pinned upstream release is downloaded with FetchContent and compiled here as a static
# library together with the copies of lz4 and pugixml that upstream bundles. zlib and zstd come
# from StarbenchZlib.cmake and StarbenchZstd.cmake, so the program links one copy of each; the
# copy of zlib that upstream bundles is not compiled. The engine reads XISF files without libXISF
# (engine/src/io/xisf_header.cpp) and writes them with it. Upstream's own CMakeLists.txt is not
# used: it always adds its test program and six CTest tests and installs the library.

set(STARBENCH_XISF_MINIMUM_VERSION 0.2.17)
# Release built from source: tag v0.2.17.
set(STARBENCH_LIBXISF_REPOSITORY "https://gitea.nouspiro.space/nou/libXISF.git")
set(STARBENCH_LIBXISF_COMMIT 7d94f01467b72cfca0bafd98c213060546ac7a03)
set(STARBENCH_LIBXISF_VERSION 0.2.17)

# Adds an installed libXISF of a supported version to starbench_xisf_dependencies. Sets <found>
# in the caller to TRUE if it did.
function(_starbench_find_installed_libxisf found)
    set(${found} FALSE PARENT_SCOPE)
    find_package(PkgConfig QUIET)
    if(NOT PKG_CONFIG_FOUND)
        message(STATUS "XISF: pkg-config not found, so no installed libXISF can be found; "
            "building libXISF from source")
        return()
    endif()

    pkg_check_modules(STARBENCH_LIBXISF QUIET IMPORTED_TARGET GLOBAL
        "libxisf>=${STARBENCH_XISF_MINIMUM_VERSION}")
    if(STARBENCH_LIBXISF_FOUND)
        target_link_libraries(starbench_xisf_dependencies INTERFACE PkgConfig::STARBENCH_LIBXISF)
        message(STATUS "XISF: using the installed libXISF ${STARBENCH_LIBXISF_VERSION}")
        starbench_record_installed(starbench_libxisf "${STARBENCH_LIBXISF_VERSION}")
        set(${found} TRUE PARENT_SCOPE)
        return()
    endif()

    # pkg-config rejected the package or found none. Its version can still be read if libxisf.pc
    # exists but has unresolvable private requirements.
    execute_process(
        COMMAND "${PKG_CONFIG_EXECUTABLE}" --modversion libxisf
        OUTPUT_VARIABLE _version
        RESULT_VARIABLE _result
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(NOT _result EQUAL 0 OR NOT _version)
        message(STATUS "XISF: no installed libXISF found; building libXISF from source")
        return()
    endif()
    if(_version VERSION_LESS STARBENCH_XISF_MINIMUM_VERSION)
        message(STATUS "XISF: the installed libXISF ${_version} is older than "
            "${STARBENCH_XISF_MINIMUM_VERSION}; building libXISF from source")
        return()
    endif()

    pkg_get_variable(_include_hint libxisf includedir)
    pkg_get_variable(_library_hint libxisf libdir)
    find_path(STARBENCH_LIBXISF_INCLUDE_DIR libxisf.h HINTS ${_include_hint})
    find_library(STARBENCH_LIBXISF_LIBRARY NAMES XISF HINTS ${_library_hint})
    mark_as_advanced(STARBENCH_LIBXISF_INCLUDE_DIR STARBENCH_LIBXISF_LIBRARY)
    if(NOT STARBENCH_LIBXISF_INCLUDE_DIR OR NOT STARBENCH_LIBXISF_LIBRARY)
        message(STATUS "XISF: the files of the installed libXISF ${_version} were not found; "
            "building libXISF from source")
        return()
    endif()
    target_include_directories(starbench_xisf_dependencies SYSTEM INTERFACE
        "${STARBENCH_LIBXISF_INCLUDE_DIR}")
    target_link_libraries(starbench_xisf_dependencies INTERFACE "${STARBENCH_LIBXISF_LIBRARY}")
    message(STATUS
        "XISF: using the installed libXISF ${_version} (${STARBENCH_LIBXISF_LIBRARY})")
    starbench_record_installed(starbench_libxisf "${_version}")
    set(${found} TRUE PARENT_SCOPE)
endfunction()

# Fetches libXISF and builds it as the static library starbench_libxisf.
function(_starbench_build_libxisf)
    include(StarbenchZlib)
    include(StarbenchZstd)

    include(FetchContent)
    FetchContent_Declare(starbench_libxisf
        GIT_REPOSITORY "${STARBENCH_LIBXISF_REPOSITORY}"
        GIT_TAG "${STARBENCH_LIBXISF_COMMIT}"
        # Sources only: a subdirectory without CMakeLists.txt keeps FetchContent_MakeAvailable
        # from adding upstream's own build.
        SOURCE_SUBDIR "no-cmake-build"
    )
    FetchContent_MakeAvailable(starbench_libxisf)
    set(_dir "${starbench_libxisf_SOURCE_DIR}")
    if(NOT EXISTS "${_dir}/libxisf.cpp")
        message(FATAL_ERROR "XISF: the libXISF sources in ${_dir} are incomplete")
    endif()

    # libXISF's own sources and the bundled lz4 and pugixml. libxisf.cpp includes <zlib.h> and,
    # with HAVE_ZSTD, <zstd.h> from the include path, which ZLIB::ZLIB and starbench_zstd provide;
    # the bundled zlib directory is deliberately not on the include path.
    add_library(starbench_libxisf STATIC
        "${_dir}/bytearray.cpp"
        "${_dir}/libxisf.cpp"
        "${_dir}/streambuffer.cpp"
        "${_dir}/utils.cpp"
        "${_dir}/variant.cpp"
        "${_dir}/lz4/lz4.c"
        "${_dir}/lz4/lz4hc.c"
        "${_dir}/pugixml/pugixml.cpp"
    )
    # Upstream is written for C++17.
    set_target_properties(starbench_libxisf PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    starbench_target_third_party(starbench_libxisf)
    # M_PI: the C library of Windows (MSVC and MinGW alike) declares it only on request.
    if(WIN32)
        target_compile_definitions(starbench_libxisf PRIVATE _USE_MATH_DEFINES)
    endif()
    if(MSVC)
        target_compile_definitions(starbench_libxisf PRIVATE
            _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    endif()
    target_include_directories(starbench_libxisf PRIVATE
        "${_dir}"
        "${_dir}/lz4"
        "${_dir}/pugixml")
    target_compile_definitions(starbench_libxisf PRIVATE HAVE_ZSTD PUBLIC LIBXISF_STATIC_LIB)
    target_link_libraries(starbench_libxisf PRIVATE ZLIB::ZLIB starbench_zstd)

    # Users see only the two public headers, copied into the build directory, as system headers.
    set(_public "${CMAKE_CURRENT_BINARY_DIR}/libxisf-include")
    foreach(_header IN ITEMS libxisf.h libXISF_global.h)
        configure_file("${_dir}/${_header}" "${_public}/${_header}" COPYONLY)
    endforeach()
    target_include_directories(starbench_libxisf SYSTEM INTERFACE "${_public}")

    message(STATUS "XISF: building libXISF ${STARBENCH_LIBXISF_VERSION} from source")
endfunction()

add_library(starbench_xisf_dependencies INTERFACE)
# The engine decodes the data blocks of XISF units itself (engine/src/io/xisf_header.cpp) and
# compresses the blocks of project files with zstd, so it links zlib and zstd whichever libXISF it
# writes with.
include(StarbenchZlib)
include(StarbenchZstd)
target_link_libraries(starbench_xisf_dependencies INTERFACE ZLIB::ZLIB starbench_zstd)

set(_starbench_libxisf_found FALSE)
if(NOT STARBENCH_FETCH_XISF)
    _starbench_find_installed_libxisf(_starbench_libxisf_found)
endif()
# xisf_format.cpp checks again at compile time that the header found is recent enough.
if(NOT _starbench_libxisf_found)
    _starbench_build_libxisf()
    target_link_libraries(starbench_xisf_dependencies INTERFACE starbench_libxisf)
endif()
unset(_starbench_libxisf_found)
