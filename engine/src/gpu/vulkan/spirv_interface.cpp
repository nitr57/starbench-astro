// SPDX-License-Identifier: GPL-3.0-or-later

// Reads a SPIR-V module as the SPIR-V Specification (version 1.6, The Khronos Group) describes
// it: the physical layout of a module and its instructions (section 2.3: a header of five words,
// then instructions whose first word holds the word count in its upper and the opcode in its lower
// 16 bits), the logical layout, in which every declaration precedes the first function (section
// 2.4), and the numeric values of opcodes and enumerants (section 3).

#include "gpu/vulkan/spirv_interface.h"

#include "gpu/gpu_common.h"

#include <starbench/gpu.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

constexpr std::uint32_t magic_number = 0x07230203;
constexpr std::size_t header_words = 5;

// Opcodes (section 3.52).
namespace opcode {
constexpr std::uint32_t name = 5;
constexpr std::uint32_t entry_point = 15;
constexpr std::uint32_t execution_mode = 16;
constexpr std::uint32_t type_bool = 20;
constexpr std::uint32_t type_int = 21;
constexpr std::uint32_t type_float = 22;
constexpr std::uint32_t type_vector = 23;
constexpr std::uint32_t type_matrix = 24;
constexpr std::uint32_t type_array = 28;
constexpr std::uint32_t type_runtime_array = 29;
constexpr std::uint32_t type_struct = 30;
constexpr std::uint32_t type_pointer = 32;
constexpr std::uint32_t constant = 43;
constexpr std::uint32_t spec_constant_true = 48;
constexpr std::uint32_t spec_constant_op = 52;
constexpr std::uint32_t function = 54;
constexpr std::uint32_t variable = 59;
constexpr std::uint32_t decorate = 71;
constexpr std::uint32_t member_decorate = 72;
constexpr std::uint32_t execution_mode_id = 331;
} // namespace opcode

// Execution model GLCompute (section 3.4).
constexpr std::uint32_t execution_model_gl_compute = 5;

// Execution modes (section 3.6).
constexpr std::uint32_t execution_mode_local_size = 17;
constexpr std::uint32_t execution_mode_local_size_id = 38;

// Storage classes (section 3.7).
namespace storage {
constexpr std::uint32_t uniform_constant = 0;
constexpr std::uint32_t input = 1;
constexpr std::uint32_t uniform = 2;
constexpr std::uint32_t output = 3;
constexpr std::uint32_t workgroup = 4;
constexpr std::uint32_t private_storage = 6;
constexpr std::uint32_t function = 7;
constexpr std::uint32_t push_constant = 9;
constexpr std::uint32_t storage_buffer = 12;
} // namespace storage

// Decorations (section 3.20).
namespace decoration {
constexpr std::uint32_t block = 2;
constexpr std::uint32_t buffer_block = 3;
constexpr std::uint32_t array_stride = 6;
constexpr std::uint32_t binding = 33;
constexpr std::uint32_t descriptor_set = 34;
constexpr std::uint32_t offset = 35;
} // namespace decoration

[[noreturn]] void fail(const std::string& message) { throw GpuError(message); }

/// A literal string: UTF-8 octets packed four to a word, lowest-order octet first, ending with a
/// zero octet (section 2.2.1).
std::string literal_string(std::span<const std::uint32_t> words) {
    std::string text;
    for (const std::uint32_t word : words) {
        for (unsigned octet = 0; octet < 4; ++octet) {
            const auto c = static_cast<char>((word >> (8U * octet)) & 0xFFU);
            if (c == '\0') {
                return text;
            }
            text.push_back(c);
        }
    }
    return text;
}

struct Decorations {
    std::optional<std::uint32_t> binding;
    std::optional<std::uint32_t> set;
    std::optional<std::uint32_t> array_stride;
    bool block = false;
    bool buffer_block = false;
};

/// A type declaration: its opcode and the operands after its result id.
struct Type {
    std::uint32_t opcode = 0;
    std::vector<std::uint32_t> operands;
};

struct Variable {
    std::uint32_t id = 0;
    std::uint32_t pointer_type = 0;
    std::uint32_t storage_class = 0;
};

struct EntryPoint {
    std::uint32_t model = 0;
    std::string name;
};

/// What the declarations of a module say, as far as the kernel rules need it.
struct Declarations {
    std::vector<EntryPoint> entry_points;
    std::optional<std::array<std::uint32_t, 3>> local_size;
    bool local_size_id = false;
    bool specialisation_constants = false;
    std::unordered_map<std::uint32_t, std::string> names;
    std::unordered_map<std::uint32_t, Decorations> decorations;
    /// Offsets of structure members, by (structure, member).
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> member_offsets;
    std::unordered_map<std::uint32_t, Type> types;
    /// Values of integer constants (their lowest 32 bits).
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    /// Variables outside functions.
    std::vector<Variable> variables;
};

void need_operands(std::span<const std::uint32_t> operands, std::size_t count) {
    if (operands.size() < count) {
        fail("the SPIR-V module is malformed (an instruction has too few operands)");
    }
}

Declarations parse(std::span<const std::uint32_t> words) {
    if (words.size() < header_words || words[0] != magic_number) {
        fail("the compiler did not produce a SPIR-V module");
    }
    Declarations declarations;
    std::size_t position = header_words;
    while (position < words.size()) {
        const std::uint32_t word_count = words[position] >> 16U;
        const std::uint32_t code = words[position] & 0xFFFFU;
        if (word_count == 0 || word_count > words.size() - position) {
            fail("the SPIR-V module is malformed (an instruction has a wrong word count)");
        }
        const auto operands = words.subspan(position + 1, word_count - 1);
        position += word_count;

        switch (code) {
        case opcode::function:
            // Everything the rules concern is declared before the first function.
            return declarations;
        case opcode::name:
            need_operands(operands, 1);
            declarations.names[operands[0]] = literal_string(operands.subspan(1));
            break;
        case opcode::entry_point:
            need_operands(operands, 2);
            declarations.entry_points.push_back({operands[0], literal_string(operands.subspan(2))});
            break;
        case opcode::execution_mode:
            need_operands(operands, 2);
            if (operands[1] == execution_mode_local_size) {
                need_operands(operands, 5);
                declarations.local_size = std::array{operands[2], operands[3], operands[4]};
            } else if (operands[1] == execution_mode_local_size_id) {
                declarations.local_size_id = true;
            }
            break;
        case opcode::execution_mode_id:
            need_operands(operands, 2);
            if (operands[1] == execution_mode_local_size_id) {
                declarations.local_size_id = true;
            }
            break;
        case opcode::decorate: {
            need_operands(operands, 2);
            Decorations& target = declarations.decorations[operands[0]];
            switch (operands[1]) {
            case decoration::block:
                target.block = true;
                break;
            case decoration::buffer_block:
                target.buffer_block = true;
                break;
            case decoration::array_stride:
                need_operands(operands, 3);
                target.array_stride = operands[2];
                break;
            case decoration::binding:
                need_operands(operands, 3);
                target.binding = operands[2];
                break;
            case decoration::descriptor_set:
                need_operands(operands, 3);
                target.set = operands[2];
                break;
            default:
                break;
            }
            break;
        }
        case opcode::member_decorate:
            need_operands(operands, 3);
            if (operands[2] == decoration::offset) {
                need_operands(operands, 4);
                declarations.member_offsets[{operands[0], operands[1]}] = operands[3];
            }
            break;
        case opcode::type_bool:
        case opcode::type_int:
        case opcode::type_float:
        case opcode::type_vector:
        case opcode::type_matrix:
        case opcode::type_array:
        case opcode::type_runtime_array:
        case opcode::type_struct:
        case opcode::type_pointer: {
            need_operands(operands, 1);
            const auto rest = operands.subspan(1);
            declarations.types[operands[0]] = Type{code, {rest.begin(), rest.end()}};
            break;
        }
        case opcode::constant:
            need_operands(operands, 3);
            declarations.constants[operands[1]] = operands[2];
            break;
        case opcode::variable:
            need_operands(operands, 3);
            declarations.variables.push_back({operands[1], operands[0], operands[2]});
            break;
        default:
            if (code >= opcode::spec_constant_true && code <= opcode::spec_constant_op) {
                declarations.specialisation_constants = true;
            }
            break;
        }
    }
    return declarations;
}

/// Checks a module's declarations against the kernel rules.
class InterfaceReader {
  public:
    explicit InterfaceReader(const Declarations& declarations) : declarations_(declarations) {}

    [[nodiscard]] ShaderInterface read() const {
        check_entry_point();
        ShaderInterface result;
        result.local_size = *declarations_.local_size;

        std::map<std::uint32_t, std::uint32_t> bindings; // binding -> variable
        bool has_parameters = false;
        for (const Variable& variable : declarations_.variables) {
            switch (variable.storage_class) {
            case storage::input:
            case storage::output:
            case storage::private_storage:
            case storage::workgroup:
            case storage::function:
                break;
            case storage::push_constant:
                if (has_parameters) {
                    fail("the shader declares more than one push constant block");
                }
                has_parameters = true;
                result.parameter_size = parameter_size(variable);
                break;
            case storage::storage_buffer:
                add_buffer(variable, bindings);
                break;
            case storage::uniform:
                // Before SPIR-V 1.3, storage buffers were uniform blocks decorated BufferBlock.
                if (decorations(pointee(variable)).buffer_block) {
                    add_buffer(variable, bindings);
                    break;
                }
                fail(describe(variable) +
                     " is a uniform block; kernels take their samples from storage buffers and "
                     "their parameters from a push constant block");
            case storage::uniform_constant:
                fail(describe(variable) +
                     " is an image, a sampler or another opaque resource; kernels use only "
                     "storage buffers and one push constant block");
            default:
                fail(describe(variable) + " has a storage class that kernels do not support");
            }
        }

        std::uint32_t expected = 0;
        for (const auto& [binding, variable] : bindings) {
            if (binding != expected) {
                fail("the buffers must use the bindings 0 to " +
                     std::to_string(bindings.size() - 1) + " without gaps, but binding " +
                     std::to_string(expected) + " is not used");
            }
            ++expected;
        }
        if (bindings.size() > max_kernel_buffers) {
            fail("the shader declares " + std::to_string(bindings.size()) + " buffers; at most " +
                 std::to_string(max_kernel_buffers) + " are allowed");
        }
        result.buffer_count = static_cast<std::uint32_t>(bindings.size());
        return result;
    }

  private:
    void check_entry_point() const {
        const auto& entry_points = declarations_.entry_points;
        if (entry_points.size() != 1 || entry_points[0].model != execution_model_gl_compute ||
            entry_points[0].name != "main") {
            fail("the shader must be a compute shader with the entry point main");
        }
        if (declarations_.specialisation_constants || declarations_.local_size_id) {
            fail("specialisation constants (layout(constant_id = ...) or local_size_x_id) are "
                 "not supported; give the local group size as numbers, such as "
                 "layout(local_size_x = 256) in;");
        }
        if (!declarations_.local_size) {
            fail("the shader declares no local group size; declare it as "
                 "layout(local_size_x = 256) in;");
        }
    }

    [[nodiscard]] const Type& type(std::uint32_t id) const {
        const auto found = declarations_.types.find(id);
        if (found == declarations_.types.end()) {
            fail("the SPIR-V module is malformed (a type is not declared)");
        }
        return found->second;
    }

    [[nodiscard]] Decorations decorations(std::uint32_t id) const {
        const auto found = declarations_.decorations.find(id);
        return found == declarations_.decorations.end() ? Decorations{} : found->second;
    }

    [[nodiscard]] std::string name(std::uint32_t id) const {
        const auto found = declarations_.names.find(id);
        return found == declarations_.names.end() ? std::string() : found->second;
    }

    /// The type a variable points to.
    [[nodiscard]] std::uint32_t pointee(const Variable& variable) const {
        const Type& pointer = type(variable.pointer_type);
        if (pointer.opcode != opcode::type_pointer || pointer.operands.size() < 2) {
            fail("the SPIR-V module is malformed (a variable is not a pointer)");
        }
        return pointer.operands[1];
    }

    /// A variable for messages: the name of its block type, else its own name.
    [[nodiscard]] std::string describe(const Variable& variable) const {
        if (const std::string block = name(pointee(variable)); !block.empty()) {
            return "'" + block + "'";
        }
        if (const std::string own = name(variable.id); !own.empty()) {
            return "'" + own + "'";
        }
        return "a resource";
    }

    void add_buffer(const Variable& variable,
                    std::map<std::uint32_t, std::uint32_t>& bindings) const {
        const Decorations variable_decorations = decorations(variable.id);
        const std::string description = describe(variable);
        if (!variable_decorations.binding) {
            fail("the buffer " + description +
                 " has no binding; declare it as layout(std430, set = 0, binding = N)");
        }
        const std::uint32_t binding = *variable_decorations.binding;
        if (variable_decorations.set.value_or(0) != 0) {
            fail("the buffer " + description + " is in set " +
                 std::to_string(*variable_decorations.set) + "; all buffers must be in set 0");
        }

        const std::uint32_t block = pointee(variable);
        const Type& block_type = type(block);
        if (block_type.opcode == opcode::type_array ||
            block_type.opcode == opcode::type_runtime_array) {
            fail("the buffer at binding " + std::to_string(binding) +
                 " is an array of blocks; each buffer must be a block of its own");
        }
        // The element type: a 32-bit float, or a 32-bit integer (signed or not) through which a
        // kernel sees the bits of the samples.
        bool sample_array = false;
        if (block_type.opcode == opcode::type_struct && block_type.operands.size() == 1) {
            const Type& member = type(block_type.operands[0]);
            if (member.opcode == opcode::type_runtime_array && !member.operands.empty()) {
                const Type& element = type(member.operands[0]);
                sample_array =
                    (element.opcode == opcode::type_float || element.opcode == opcode::type_int) &&
                    !element.operands.empty() && element.operands[0] == 32;
            }
        }
        if (!sample_array) {
            fail("the buffer " + description + " at binding " + std::to_string(binding) +
                 " must hold exactly one array of float, uint or int without a size, such as "
                 "{ float samples[]; }");
        }
        if (!bindings.emplace(binding, variable.id).second) {
            fail("two buffers use binding " + std::to_string(binding));
        }
    }

    [[nodiscard]] std::uint32_t parameter_size(const Variable& variable) const {
        const std::uint32_t block = pointee(variable);
        const Type& block_type = type(block);
        if (block_type.opcode != opcode::type_struct) {
            fail("the push constant block is malformed");
        }
        std::uint64_t end = 0;
        for (std::uint32_t member = 0; member < block_type.operands.size(); ++member) {
            const auto offset = declarations_.member_offsets.find({block, member});
            if (offset == declarations_.member_offsets.end()) {
                fail("the SPIR-V module is malformed (a member of the push constant block has "
                     "no offset)");
            }
            end = std::max(end, offset->second + member_size(block_type.operands[member]));
        }
        if (end > max_parameter_size) {
            fail("the push constant block has " + std::to_string(end) + " bytes; at most " +
                 std::to_string(max_parameter_size) + " are allowed");
        }
        return static_cast<std::uint32_t>(end);
    }

    /// Bytes a member of the push constant block occupies: a 32-bit number, a vector of them or an
    /// array of either (its length times its stride).
    [[nodiscard]] std::uint64_t member_size(std::uint32_t id) const {
        const Type& member = type(id);
        switch (member.opcode) {
        case opcode::type_int:
        case opcode::type_float:
            if (!member.operands.empty() && member.operands[0] == 32) {
                return 4;
            }
            break;
        case opcode::type_vector:
            if (member.operands.size() >= 2) {
                return member_size(member.operands[0]) * member.operands[1];
            }
            break;
        case opcode::type_array: {
            if (member.operands.size() < 2) {
                break;
            }
            const Type& element = type(member.operands[0]);
            if (element.opcode == opcode::type_array || element.opcode == opcode::type_struct ||
                element.opcode == opcode::type_matrix) {
                break;
            }
            (void)member_size(member.operands[0]);
            const auto length = declarations_.constants.find(member.operands[1]);
            const auto stride = decorations(id).array_stride;
            if (length == declarations_.constants.end() || !stride) {
                fail("the SPIR-V module is malformed (an array in the push constant block has "
                     "no length or stride)");
            }
            return std::uint64_t{length->second} * *stride;
        }
        default:
            break;
        }
        fail("the push constant block may hold only 32-bit numbers (float, int, uint), vectors "
             "of them and arrays of either");
    }

    const Declarations& declarations_;
};

} // namespace

ShaderInterface read_shader_interface(std::span<const std::uint32_t> words) {
    const Declarations declarations = parse(words);
    return InterfaceReader(declarations).read();
}

} // namespace starbench::detail
