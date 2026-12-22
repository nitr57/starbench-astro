# SPDX-License-Identifier: GPL-3.0-or-later

# starbench_target_warnings(<target>)
#
# Enables the project's compiler warnings on <target>. When STARBENCH_WERROR is ON, warnings are
# treated as errors.
function(starbench_target_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wshadow
            -Wconversion
            -Wsign-conversion
            -Wold-style-cast
            -Wnon-virtual-dtor
            -Woverloaded-virtual
        )
    endif()

    if(STARBENCH_WERROR)
        set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR ON)
    endif()
endfunction()

# starbench_target_third_party(<target>)
#
# For libraries built from upstream sources: their warnings are not ours to fix, so they are
# switched off and never treated as errors, whatever STARBENCH_WERROR or
# CMAKE_COMPILE_WARNING_AS_ERROR say.
function(starbench_target_third_party target)
    set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W0)
    else()
        target_compile_options(${target} PRIVATE -w)
    endif()
endfunction()
