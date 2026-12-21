# SPDX-License-Identifier: GPL-3.0-or-later

# Writes a C++ header that holds the text of a file as a character array; run at build time by
# starbench_embed_kernels (StarbenchEmbedKernels.cmake).
#
# Usage: cmake -DINPUT=<file> -DOUTPUT=<header> -DNAME=<identifier> -DDISPLAY_NAME=<text>
#              -P embed_text.cmake

foreach(_variable IN ITEMS INPUT OUTPUT NAME DISPLAY_NAME)
    if(NOT DEFINED ${_variable})
        message(FATAL_ERROR "embed_text.cmake: ${_variable} is not set")
    endif()
endforeach()

file(READ "${INPUT}" _hex HEX)
string(LENGTH "${_hex}" _digits)
math(EXPR _size "${_digits} / 2")
# In pieces of 4096 digits (whole bytes): the expression recurses once per byte, and a whole
# file of some 30 kB overflows the stack of CMake's matcher.
foreach(_start RANGE 0 ${_digits} 4096)
    string(SUBSTRING "${_hex}" ${_start} 4096 _piece)
    if(_piece MATCHES "^(..)*(0[0-8bcef]|1[0-9a-f]|7f|[89a-f][0-9a-f])")
        message(FATAL_ERROR
            "${DISPLAY_NAME}: kernel sources must be ASCII text without control characters "
            "other than tab, line feed and carriage return")
    endif()
endforeach()

# One byte per element, 16 per line. The array ends with a zero byte that the string view leaves
# out, so that an empty file still gives a valid array.
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " _bytes "${_hex}")
string(REPEAT "0x[0-9a-f][0-9a-f], " 16 _line_pattern)
string(REGEX REPLACE "(${_line_pattern})" "\\1\n    " _bytes "${_bytes}")
string(REGEX REPLACE " +\n" "\n" _bytes "${_bytes}")

set(_content "// SPDX-License-Identifier: GPL-3.0-or-later
// Generated from ${DISPLAY_NAME} by cmake/embed_text.cmake; do not edit.

#pragma once

#include <string_view>

namespace starbench::kernels {

namespace text {
inline constexpr char ${NAME}[] = {
    ${_bytes}0x00};
} // namespace text

/// The text of ${DISPLAY_NAME} (${_size} bytes).
inline constexpr std::string_view ${NAME}{text::${NAME}, sizeof(text::${NAME}) - 1};

} // namespace starbench::kernels
")

file(WRITE "${OUTPUT}" "${_content}")
