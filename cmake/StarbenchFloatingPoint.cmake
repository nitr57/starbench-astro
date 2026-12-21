# SPDX-License-Identifier: GPL-3.0-or-later

# starbench_target_exact_arithmetic(<target>)
#
# Floating-point expressions of <target> are evaluated as written: GCC and Clang may otherwise
# fuse a product and a sum into one operation with a single rounding where the processor has one
# (they do so by default on AArch64, and on x86-64 with -march options that enable FMA). The GPU
# kernels repeat the CPU's double-precision operations exactly (engine/src/gpu/float64.glsl) and
# rely on this order, and the tests compare the engine bit for bit with references of their own,
# which must be evaluated the same way: a fused operation in a reference differs from the engine
# in the last bit of a double, which shows in a sample wherever a difference of nearly equal
# numbers is all that is left. So every target of the project is built this way, not the engine
# alone. MSVC (Visual Studio 2022 and later) fuses only with /fp:contract.
function(starbench_target_exact_arithmetic target)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        target_compile_options(${target} PRIVATE /fp:precise)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang"
           AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        target_compile_options(${target} PRIVATE /clang:-ffp-contract=off)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endif()
endfunction()
