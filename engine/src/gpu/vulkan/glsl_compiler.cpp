// SPDX-License-Identifier: GPL-3.0-or-later

#include "gpu/vulkan/glsl_compiler.h"

#include <starbench/gpu.h>

#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>

#include <cctype>
#include <cstddef>
#include <memory>
#include <new>
#include <string>
#include <type_traits>

namespace starbench::detail {

namespace {

// glslang hands out SPIR-V as unsigned int.
static_assert(std::is_same_v<unsigned int, std::uint32_t>);

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

/// Reads "<digits>:" from the start of text; returns the digits and removes them and the colon.
std::string_view take_number(std::string_view& text) {
    std::size_t digits = 0;
    while (digits < text.size() && std::isdigit(static_cast<unsigned char>(text[digits])) != 0) {
        ++digits;
    }
    if (digits == 0 || digits == text.size() || text[digits] != ':') {
        return {};
    }
    const std::string_view number = text.substr(0, digits);
    text.remove_prefix(digits + 1);
    return number;
}

/// The messages of glslang's log, one per line. glslang writes "ERROR: <string>:<line>: <text>"
/// (and "WARNING: ..." likewise); these become "line <line>: <text>" and "line <line>: warning:
/// <text>". The closing summary "ERROR: <n> compilation errors. ..." is left out, other lines are
/// kept as they are.
std::string compiler_messages(const char* log) {
    std::string result;
    std::string_view rest = log == nullptr ? std::string_view() : std::string_view(log);
    while (!rest.empty()) {
        const std::size_t end = rest.find('\n');
        std::string_view line = trim(rest.substr(0, end));
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        if (line.empty()) {
            continue;
        }
        std::string text(line);
        bool warning = false;
        if (line.starts_with("ERROR: ") || line.starts_with("WARNING: ")) {
            warning = line.starts_with("WARNING: ");
            line.remove_prefix(warning ? 9 : 7);
            std::string_view location = line;
            const std::string_view source = take_number(location);
            const std::string_view number = take_number(location);
            if (!source.empty() && !number.empty()) {
                text = "line " + std::string(number) + ": " + (warning ? "warning: " : "") +
                       std::string(trim(location));
            } else if (line.find("compilation errors") != std::string_view::npos) {
                continue;
            } else {
                text = std::string(warning ? "warning: " : "") + std::string(line);
            }
        }
        if (!result.empty()) {
            result += '\n';
        }
        result += text;
    }
    return result.empty() ? std::string("the compiler gave no reason") : result;
}

/// glslang's process-wide state while it exists (glslang counts its users).
class GlslangProcess {
  public:
    GlslangProcess() {
        if (glslang_initialize_process() == 0) {
            throw GpuError("the GLSL compiler (glslang) could not be initialised");
        }
    }
    ~GlslangProcess() { glslang_finalize_process(); }
    GlslangProcess(const GlslangProcess&) = delete;
    GlslangProcess& operator=(const GlslangProcess&) = delete;
    GlslangProcess(GlslangProcess&&) = delete;
    GlslangProcess& operator=(GlslangProcess&&) = delete;
};

} // namespace

std::vector<std::uint32_t> compile_compute_shader(std::string_view source) {
    // Initialised once, on first use (thread-safe), and finalised when the program ends.
    static const GlslangProcess process;
    const std::string code(source);
    glslang_input_t input{};
    input.language = GLSLANG_SOURCE_GLSL;
    input.stage = GLSLANG_STAGE_COMPUTE;
    input.client = GLSLANG_CLIENT_VULKAN;
    input.client_version = GLSLANG_TARGET_VULKAN_1_2;
    input.target_language = GLSLANG_TARGET_SPV;
    input.target_language_version = GLSLANG_TARGET_SPV_1_5;
    input.code = code.c_str();
    input.default_version = 450;
    input.default_profile = GLSLANG_NO_PROFILE;
    input.force_default_version_and_profile = 0;
    input.forward_compatible = 0;
    input.messages =
        static_cast<glslang_messages_t>(GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT);
    input.resource = glslang_default_resource();

    // The program refers to the shader, so it is deleted first (declared second).
    const std::unique_ptr<glslang_shader_t, decltype(&glslang_shader_delete)> shader(
        glslang_shader_create(&input), &glslang_shader_delete);
    if (!shader) {
        throw std::bad_alloc();
    }
    if (glslang_shader_preprocess(shader.get(), &input) == 0 ||
        glslang_shader_parse(shader.get(), &input) == 0) {
        throw GpuError(compiler_messages(glslang_shader_get_info_log(shader.get())));
    }

    const std::unique_ptr<glslang_program_t, decltype(&glslang_program_delete)> program(
        glslang_program_create(), &glslang_program_delete);
    if (!program) {
        throw std::bad_alloc();
    }
    glslang_program_add_shader(program.get(), shader.get());
    if (glslang_program_link(program.get(), input.messages) == 0) {
        throw GpuError(compiler_messages(glslang_program_get_info_log(program.get())));
    }

    glslang_program_SPIRV_generate(program.get(), GLSLANG_STAGE_COMPUTE);
    std::vector<std::uint32_t> words(glslang_program_SPIRV_get_size(program.get()));
    if (words.empty()) {
        throw GpuError("the GLSL compiler produced no SPIR-V");
    }
    glslang_program_SPIRV_get(program.get(), words.data());
    return words;
}

} // namespace starbench::detail
