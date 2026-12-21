// SPDX-License-Identifier: GPL-3.0-or-later

// The float controls of the native way of the exact kernels (gpu/vulkan/spirv_float_controls.h)
// on hand-written SPIR-V modules and on the exact kernels the engine ships, and the kernels'
// declarations of their 64-bit arithmetic (gpu/tiled_kernel.h): a kernel declared to divide
// does not compile with the prelude without division, one declared not to does. The modules are
// checked with spirv-val where the build found it (STARBENCH_SPIRV_VAL). Needs no device.

#include "gpu/float64_way.h"
#include "gpu/tiled_kernel.h"
#include "gpu/vulkan/glsl_compiler.h"
#include "gpu/vulkan/spirv_float_controls.h"

#include "kernels/float64_check.comp.h"
#include "kernels/kernel_list.h"

#include <starbench/gpu.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef STARBENCH_SPIRV_VAL
#error "STARBENCH_SPIRV_VAL must name spirv-val or be empty"
#endif
#ifndef STARBENCH_TEST_OUTPUT_DIR
#error "STARBENCH_TEST_OUTPUT_DIR must name a directory below the build directory"
#endif

using starbench::detail::apply_float_controls;
using starbench::detail::FloatControls;

namespace {

using Words = std::vector<std::uint32_t>;

constexpr std::uint32_t op_capability = 17;
constexpr std::uint32_t op_execution_mode = 16;
constexpr std::uint32_t op_decorate = 71;
constexpr std::uint32_t no_contraction = 42;

/// An instruction: its word count and opcode, then its operands.
void put(Words& module, std::uint32_t opcode, const Words& operands) {
    module.push_back((static_cast<std::uint32_t>(operands.size() + 1) << 16U) | opcode);
    module.insert(module.end(), operands.begin(), operands.end());
}

/// A compute shader of SPIR-V 1.5 that adds, multiplies and converts doubles, with the
/// execution mode RoundingModeRTE for 64 bits declared itself and NoContraction on its sum, as
/// glslang writes a kernel with spirv_execution_mode and precise. Ids: 1 main, 2 void, 3 the
/// function type, 4 double, 5 float, 6 the constant 1.0, 7 the label, 8 the sum, 9 the product,
/// 10 the conversion to float.
Words hand_written_module(bool with_mode) {
    Words m{0x07230203U, 0x00010500U, 0, 11, 0};
    put(m, op_capability, {1});  // Shader
    put(m, op_capability, {10}); // Float64
    if (with_mode) {
        put(m, op_capability, {4467}); // RoundingModeRTE
    }
    put(m, 14, {0, 1});                          // OpMemoryModel Logical GLSL450
    put(m, 15, {5, 1, 0x6E69616DU, 0});          // OpEntryPoint GLCompute %1 "main"
    put(m, op_execution_mode, {1, 17, 1, 1, 1}); // LocalSize 1 1 1
    if (with_mode) {
        put(m, op_execution_mode, {1, 4462, 64}); // RoundingModeRTE 64
    }
    put(m, op_decorate, {8, no_contraction});
    put(m, 19, {2});                    // OpTypeVoid
    put(m, 33, {3, 2});                 // OpTypeFunction
    put(m, 22, {4, 64});                // OpTypeFloat 64
    put(m, 22, {5, 32});                // OpTypeFloat 32
    put(m, 43, {4, 6, 0, 0x3FF00000U}); // OpConstant 1.0
    put(m, 54, {2, 1, 0, 3});           // OpFunction
    put(m, 248, {7});                   // OpLabel
    put(m, 129, {4, 8, 6, 6});          // OpFAdd
    put(m, 133, {4, 9, 8, 6});          // OpFMul
    put(m, 115, {5, 10, 9});            // OpFConvert
    put(m, 253, {});                    // OpReturn
    put(m, 56, {});                     // OpFunctionEnd
    return m;
}

/// The instructions of a module after its header, as opcode and operands.
std::vector<std::pair<std::uint32_t, Words>> instructions(const Words& module) {
    std::vector<std::pair<std::uint32_t, Words>> result;
    for (std::size_t at = 5; at < module.size();) {
        const std::uint32_t count = module[at] >> 16U;
        REQUIRE(count > 0);
        REQUIRE(at + count <= module.size());
        result.emplace_back(module[at] & 0xFFFFU,
                            Words(module.begin() + static_cast<std::ptrdiff_t>(at + 1),
                                  module.begin() + static_cast<std::ptrdiff_t>(at + count)));
        at += count;
    }
    return result;
}

std::size_t count_of(const Words& module, std::uint32_t opcode, const Words& operands) {
    const auto all = instructions(module);
    return static_cast<std::size_t>(
        std::count(all.begin(), all.end(), std::pair{opcode, operands}));
}

/// Whether spirv-val accepts the module for Vulkan 1.2; true without spirv-val.
bool valid(const Words& module, const std::string& name) {
    const std::string validator = STARBENCH_SPIRV_VAL;
    if (validator.empty()) {
        return true;
    }
    const std::filesystem::path path =
        std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) / ("float_controls_" + name + ".spv");
    std::filesystem::create_directories(path.parent_path());
    {
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(module.data()),
                   static_cast<std::streamsize>(module.size() * sizeof(std::uint32_t)));
    }
    const std::string command =
        "\"" + validator + "\" --target-env vulkan1.2 \"" + path.string() + "\"";
    return std::system(command.c_str()) == 0;
}

} // namespace

TEST_CASE("the float controls replace a module's own and mark every floating-point instruction",
          "[gpu][float64]") {
    for (const bool with_mode : {true, false}) {
        CAPTURE(with_mode);
        const Words module = hand_written_module(with_mode);
        CHECK(valid(module, "before"));
        const Words result = apply_float_controls(module, FloatControls{.widths = {32, 64}});
        CHECK(valid(result, "after"));
        // Each capability once, each mode for each width once, no other float control.
        for (const std::uint32_t capability : {4464U, 4466U, 4467U}) {
            CHECK(count_of(result, op_capability, {capability}) == 1);
        }
        for (const std::uint32_t mode : {4459U, 4461U, 4462U}) {
            for (const std::uint32_t width : {32U, 64U}) {
                CHECK(count_of(result, op_execution_mode, {1, mode, width}) == 1);
            }
        }
        CHECK(count_of(result, op_execution_mode, {1, 17, 1, 1, 1}) == 1);
        // NoContraction on the sum (once, as before), the product and the conversion.
        for (const std::uint32_t id : {8U, 9U, 10U}) {
            CHECK(count_of(result, op_decorate, {id, no_contraction}) == 1);
        }
        // The header and the function are unchanged.
        CHECK(std::equal(module.begin(), module.begin() + 5, result.begin()));
        CHECK(apply_float_controls(result, FloatControls{.widths = {32, 64}}) == result);
    }
    // Only the widths given: the module's mode for 64 bits stays with 32 bits alone.
    const Words only32 =
        apply_float_controls(hand_written_module(true), FloatControls{.widths = {32}});
    CHECK(count_of(only32, op_execution_mode, {1, 4462, 64}) == 1);
    CHECK(count_of(only32, op_execution_mode, {1, 4459, 32}) == 1);
    CHECK(count_of(only32, op_execution_mode, {1, 4459, 64}) == 0);
    CHECK(valid(only32, "only32"));
}

TEST_CASE("the float controls refuse what is not a well-formed module", "[gpu][float64]") {
    const FloatControls controls{.widths = {32, 64}};
    const Words module = hand_written_module(true);
    CHECK_THROWS_AS(apply_float_controls(Words{}, controls), std::invalid_argument);
    Words wrong_magic = module;
    wrong_magic[0] = 0x03022307U;
    CHECK_THROWS_AS(apply_float_controls(wrong_magic, controls), std::invalid_argument);
    Words old_version = module;
    old_version[1] = 0x00010300U;
    CHECK_THROWS_AS(apply_float_controls(old_version, controls), std::invalid_argument);
    // The last instruction runs past the end.
    Words truncated = module;
    truncated.pop_back();
    truncated.back() = (3U << 16U) | 253U;
    CHECK_THROWS_AS(apply_float_controls(truncated, controls), std::invalid_argument);
    // A word count of 0.
    Words zero = module;
    zero[5] = 17U;
    CHECK_THROWS_AS(apply_float_controls(zero, controls), std::invalid_argument);
    // A capability after the memory model.
    Words reordered(module.begin(), module.begin() + 5);
    for (const auto& [opcode, operands] : instructions(module)) {
        put(reordered, opcode, operands);
        if (opcode == 14) {
            put(reordered, op_capability, {4464});
        }
    }
    CHECK_THROWS_AS(apply_float_controls(reordered, controls), std::invalid_argument);
}

TEST_CASE("the exact kernels declare whether they divide, and compile in every way",
          "[gpu][float64]") {
    using starbench::detail::float64_arithmetic;
    using starbench::detail::Float64Arithmetic;
    using starbench::detail::Float64Way;
    using starbench::detail::tile_kernel_source;
    REQUIRE_FALSE(starbench::kernels::shipped.empty());
    std::size_t declared = 0;
    for (const auto& kernel : starbench::kernels::shipped) {
        INFO(kernel.name);
        const Float64Arithmetic arithmetic = float64_arithmetic(kernel.name);
        if (arithmetic == Float64Arithmetic::none) {
            // Only the self-test calls f64_* directly here. curves_fast uses the emulated
            // arithmetic through the tone range.
            if (kernel.name != "float64_check") {
                CHECK(kernel.source.find("f64_") == std::string_view::npos);
            }
            continue;
        }
        ++declared;
        const std::vector<std::uint32_t> emulated =
            starbench::detail::compile_compute_shader(tile_kernel_source(kernel.source));
        CHECK_FALSE(emulated.empty());
        const auto native = [&kernel](Float64Way way) {
            return apply_float_controls(
                starbench::detail::compile_compute_shader(tile_kernel_source(kernel.source, way)),
                FloatControls{.widths = {32, 64}});
        };
        if (arithmetic == Float64Arithmetic::with_division) {
            CHECK_THROWS_AS(native(Float64Way::native_without_division), starbench::GpuError);
            const Words module = native(Float64Way::native);
            CHECK(valid(module, std::string(kernel.name)));
        } else {
            const Words module = native(Float64Way::native_without_division);
            CHECK(valid(module, std::string(kernel.name)));
        }
    }
    CHECK(declared == starbench::detail::float64_declarations().size());
    for (const auto& declaration : starbench::detail::float64_declarations()) {
        INFO(declaration.kernel);
        CHECK(std::any_of(starbench::kernels::shipped.begin(), starbench::kernels::shipped.end(),
                          [&](const auto& kernel) { return kernel.name == declaration.kernel; }));
    }
    // The self-test kernel in both native ways.
    for (const Float64Way way : {Float64Way::native, Float64Way::native_without_division}) {
        const Words module =
            apply_float_controls(starbench::detail::compile_compute_shader(
                                     tile_kernel_source(starbench::kernels::float64_check, way)),
                                 FloatControls{.widths = {32, 64}});
        CHECK(valid(module, std::string("float64_check_") +
                                (way == Float64Way::native ? "native" : "without_division")));
    }
}
