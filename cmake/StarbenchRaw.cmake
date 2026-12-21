# SPDX-License-Identifier: GPL-3.0-or-later

# Dependencies of camera raw files: LibRaw (https://www.libraw.org), under LGPL-2.1 or CDDL-1.0 at
# the user's choice. Starbench uses it under the LGPL-2.1, which is compatible with
# GPL-3.0-or-later. Included from engine/CMakeLists.txt when STARBENCH_WITH_RAW is ON; defines the
# INTERFACE library starbench_raw_dependencies.
#
# An installed LibRaw of at least STARBENCH_RAW_MINIMUM_VERSION is used when pkg-config finds its
# thread-safe library (libraw_r; LibRaw installs no CMake package). Otherwise, or when
# STARBENCH_FETCH_RAW is ON, a pinned LibRaw release is fetched from the upstream repository and
# compiled here as a static library. The repository holds no CMake project, so its source files are
# listed here as its own Makefile.am lists them. They are built with zlib (StarbenchZlib.cmake),
# which deflated DNG files need, and libjpeg-turbo (StarbenchJpeg.cmake), which lossy DNG files
# need, and without LibRaw's options for colour management (LCMS), Foveon files (X3F) and the DNG
# and GoPro SDKs, whose results the reader does not use.
#
# The minimum version is 0.21.0, the first of the series with the fields raw_format.cpp reads.

set(STARBENCH_RAW_MINIMUM_VERSION 0.21.0)

# Pinned release: fetched by tag and verified against the commit the tag pointed to when it was
# chosen (starbench_verify_fetched_commit).
set(STARBENCH_LIBRAW_REPOSITORY "https://github.com/LibRaw/LibRaw.git")
set(STARBENCH_LIBRAW_TAG "0.22.3")
set(STARBENCH_LIBRAW_COMMIT "cf02d66eb5c19d4e46df7aee0582e47a4918509a")

include(StarbenchSharedLink)

# Calls what the reader uses, so that the decoders of an installed static library are linked.
set(_starbench_raw_link_check "#include <libraw/libraw.h>
int starbench_check_raw(const char* path) {
    LibRaw raw;
    return raw.open_file(path) + raw.unpack();
}
")

# Adds an installed LibRaw of a supported version to starbench_raw_dependencies. Sets <found> in
# the caller to TRUE if it did.
function(_starbench_find_installed_libraw found)
    set(${found} FALSE PARENT_SCOPE)
    find_package(PkgConfig QUIET)
    if(NOT PKG_CONFIG_FOUND)
        message(STATUS "LibRaw: pkg-config not found, so no installed LibRaw can be found; "
            "building it from source")
        return()
    endif()
    pkg_check_modules(STARBENCH_LIBRAW_R QUIET IMPORTED_TARGET GLOBAL
        "libraw_r>=${STARBENCH_RAW_MINIMUM_VERSION}")
    if(NOT STARBENCH_LIBRAW_R_FOUND)
        message(STATUS "LibRaw: no installed LibRaw of at least "
            "${STARBENCH_RAW_MINIMUM_VERSION} found; building it from source")
        return()
    endif()
    starbench_check_shared_link(_linkable raw check_raw.cpp "${_starbench_raw_link_check}"
        PkgConfig::STARBENCH_LIBRAW_R)
    if(NOT _linkable)
        message(STATUS "LibRaw: the installed LibRaw ${STARBENCH_LIBRAW_R_VERSION} cannot be "
            "linked into the Python extension module (not position-independent); building it from source")
        return()
    endif()
    target_link_libraries(starbench_raw_dependencies INTERFACE PkgConfig::STARBENCH_LIBRAW_R)
    # A LibRaw built with OpenMP names it in its link options. Only such a one guards its memory and
    # its reading of the file for several threads (raw_format.cpp).
    if("${STARBENCH_LIBRAW_R_LDFLAGS};${STARBENCH_LIBRAW_R_LDFLAGS_OTHER}"
            MATCHES "openmp|gomp|-lomp")
        target_compile_definitions(starbench_raw_dependencies INTERFACE STARBENCH_LIBRAW_OPENMP=1)
    endif()
    message(STATUS "LibRaw: using the installed LibRaw ${STARBENCH_LIBRAW_R_VERSION}")
    starbench_record_installed(libraw "${STARBENCH_LIBRAW_R_VERSION}")
    set(${found} TRUE PARENT_SCOPE)
endfunction()

# Fetches LibRaw and builds it as the static library starbench_libraw.
function(_starbench_build_libraw)
    include(FetchContent)
    include(StarbenchZlib)
    include(StarbenchJpeg)

    FetchContent_Declare(libraw
        GIT_REPOSITORY "${STARBENCH_LIBRAW_REPOSITORY}"
        GIT_TAG "${STARBENCH_LIBRAW_TAG}"
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(libraw)
    set(_dir "${libraw_SOURCE_DIR}")
    starbench_verify_fetched_commit(libraw "${_dir}" "${STARBENCH_LIBRAW_COMMIT}")

    # The sources of lib_libraw_r_la in Makefile.am: everything in src but the placeholders
    # (*_ph.cpp), which stand in for parts that a smaller build leaves out.
    file(GLOB_RECURSE _sources "${_dir}/src/*.cpp")
    list(FILTER _sources EXCLUDE REGEX "_ph\\.cpp$")
    if(NOT _sources)
        message(FATAL_ERROR "LibRaw: the sources in ${_dir} are incomplete")
    endif()
    add_library(starbench_libraw STATIC ${_sources})
    set_target_properties(starbench_libraw PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    starbench_target_third_party(starbench_libraw)
    # LIBRAW_NODLL: the headers of a static library declare nothing as imported (Windows).
    target_compile_definitions(starbench_libraw
        PRIVATE USE_ZLIB USE_JPEG USE_JPEG8
        PUBLIC LIBRAW_NODLL)
    if(WIN32)
        target_compile_definitions(starbench_libraw PRIVATE _USE_MATH_DEFINES)
        target_link_libraries(starbench_libraw PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_compile_definitions(starbench_libraw PRIVATE
            _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    endif()
    target_include_directories(starbench_libraw PRIVATE "${_dir}")
    target_include_directories(starbench_libraw SYSTEM INTERFACE "${_dir}")
    target_link_libraries(starbench_libraw PRIVATE ZLIB::ZLIB starbench_jpeg_dependencies)
    message(STATUS "LibRaw: building LibRaw ${STARBENCH_LIBRAW_TAG} from source")
endfunction()

add_library(starbench_raw_dependencies INTERFACE)

set(_starbench_libraw_found FALSE)
if(NOT STARBENCH_FETCH_RAW)
    _starbench_find_installed_libraw(_starbench_libraw_found)
endif()
if(NOT _starbench_libraw_found)
    _starbench_build_libraw()
    target_link_libraries(starbench_raw_dependencies INTERFACE starbench_libraw)
endif()
unset(_starbench_libraw_found)
