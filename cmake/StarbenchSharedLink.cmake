# SPDX-License-Identifier: GPL-3.0-or-later

# starbench_check_shared_link(<result> <name> <source file name> <source text> <library>...)
#
# Sets <result> in the caller to TRUE if a shared library compiled from <source text> and linked
# with <library>... (targets or files) can be built, and to FALSE otherwise.
#
# The Python interface links the engine and every library the engine uses into an extension
# module, which is a shared library. An installed static library (such as libzstd.a or
# libglslang.a) can only be linked into it if it was compiled as position-independent code,
# which the library itself does not tell. This check links it into a small shared library that
# calls the library's functions, so that the archive members the engine needs are pulled in and
# checked. The source file name decides the language (.c or .cpp).
#
# The check runs only where it matters: when CMAKE_POSITION_INDEPENDENT_CODE is ON (the Python
# interface is built) and on platforms with ELF shared libraries. Windows DLLs and macOS, where
# all code is position-independent, always get TRUE.
function(starbench_check_shared_link result name source_name source_text)
    if(NOT CMAKE_POSITION_INDEPENDENT_CODE OR WIN32 OR APPLE)
        set(${result} TRUE PARENT_SCOPE)
        return()
    endif()
    set(_dir "${CMAKE_BINARY_DIR}/CMakeFiles/starbench_shared_link/${name}")
    file(WRITE "${_dir}/${source_name}" "${source_text}")
    # A try_compile project builds an executable; -shared makes the link step produce a shared
    # library instead, and -fPIC compiles the source for one.
    # The result is a cache entry (try_compile has no other kind before CMake 3.25), named after
    # the check; the check itself runs at every configuration.
    set(_linked STARBENCH_SHARED_LINK_${name})
    try_compile(${_linked} "${_dir}/build"
        SOURCES "${_dir}/${source_name}"
        COMPILE_DEFINITIONS -fPIC
        LINK_OPTIONS -shared
        LINK_LIBRARIES ${ARGN}
        OUTPUT_VARIABLE _output)
    if(NOT ${_linked})
        file(WRITE "${_dir}/output.txt" "${_output}")
    endif()
    set(${result} ${${_linked}} PARENT_SCOPE)
endfunction()
