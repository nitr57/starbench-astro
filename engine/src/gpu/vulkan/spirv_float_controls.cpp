// SPDX-License-Identifier: GPL-3.0-or-later

#include "gpu/vulkan/spirv_float_controls.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <set>
#include <stdexcept>

namespace starbench::detail {

namespace {

constexpr std::uint32_t magic = 0x07230203U;
constexpr std::size_t header_words = 5;
/// Version 1.4, in which SPV_KHR_float_controls became part of the core.
constexpr std::uint32_t version_with_float_controls = 0x00010400U;

constexpr std::uint32_t op_capability = 17;
constexpr std::uint32_t op_entry_point = 15;
constexpr std::uint32_t op_execution_mode = 16;
constexpr std::uint32_t op_decorate = 71;
constexpr std::uint32_t op_f_convert = 115;

constexpr std::uint32_t mode_denorm_preserve = 4459;
constexpr std::uint32_t mode_rounding_rtz = 4463;
constexpr std::uint32_t mode_signed_zero_inf_nan_preserve = 4461;
constexpr std::uint32_t mode_rounding_rte = 4462;

constexpr std::array<std::uint32_t, 3> float_control_capabilities{
    4464, // DenormPreserve
    4466, // SignedZeroInfNanPreserve
    4467, // RoundingModeRTE
};

constexpr std::uint32_t decoration_no_contraction = 42;

/// The sections of a module up to the annotations, in their order (specification, 2.4); every
/// later instruction belongs to rest.
enum Section : int {
    capabilities,
    extensions,
    imports,
    memory_model,
    entry_points,
    execution_modes,
    debug,
    annotations,
    rest,
    section_count,
};

/// The section an instruction belongs to; -1 for OpNop, OpLine and OpNoLine, which may stand in
/// several sections and belong to the one they stand in.
int section_of(std::uint32_t opcode) {
    switch (opcode) {
    case 0:   // OpNop
    case 8:   // OpLine
    case 317: // OpNoLine
        return -1;
    case 17: // OpCapability
        return capabilities;
    case 10: // OpExtension
        return extensions;
    case 11: // OpExtInstImport
        return imports;
    case 14: // OpMemoryModel
        return memory_model;
    case 15: // OpEntryPoint
        return entry_points;
    case 16:  // OpExecutionMode
    case 331: // OpExecutionModeId
        return execution_modes;
    case 2:   // OpSourceContinued
    case 3:   // OpSource
    case 4:   // OpSourceExtension
    case 5:   // OpName
    case 6:   // OpMemberName
    case 7:   // OpString
    case 330: // OpModuleProcessed
        return debug;
    case 71:   // OpDecorate
    case 72:   // OpMemberDecorate
    case 73:   // OpDecorationGroup
    case 74:   // OpGroupDecorate
    case 75:   // OpGroupMemberDecorate
    case 332:  // OpDecorateId
    case 5632: // OpDecorateString
    case 5633: // OpMemberDecorateString
        return annotations;
    default:
        return rest;
    }
}

/// Whether an instruction converts between floating-point types or computes in floating point;
/// its result id is its second operand.
bool is_float_arithmetic(std::uint32_t opcode) {
    switch (opcode) {
    case op_f_convert:
    case 127: // OpFNegate
    case 129: // OpFAdd
    case 131: // OpFSub
    case 133: // OpFMul
    case 136: // OpFDiv
    case 140: // OpFRem
    case 141: // OpFMod
    case 142: // OpVectorTimesScalar
    case 143: // OpMatrixTimesScalar
    case 144: // OpVectorTimesMatrix
    case 145: // OpMatrixTimesVector
    case 146: // OpMatrixTimesMatrix
    case 147: // OpOuterProduct
    case 148: // OpDot
        return true;
    default:
        return false;
    }
}

bool is_float_control(std::uint32_t mode) {
    return mode >= mode_denorm_preserve && mode <= mode_rounding_rtz;
}

void append(std::vector<std::uint32_t>& words, std::initializer_list<std::uint32_t> instruction) {
    words.push_back((static_cast<std::uint32_t>(instruction.size()) << 16U) | *instruction.begin());
    words.insert(words.end(), instruction.begin() + 1, instruction.end());
}

} // namespace

std::vector<std::uint32_t> apply_float_controls(std::span<const std::uint32_t> words,
                                                const FloatControls& controls) {
    if (words.size() < header_words || words[0] != magic) {
        throw std::invalid_argument("apply_float_controls: not a SPIR-V module");
    }
    if (words[1] < version_with_float_controls) {
        throw std::invalid_argument(
            "apply_float_controls: the module is older than SPIR-V 1.4, which has float controls "
            "in its core");
    }

    // The instructions of each section, as ranges of words, and what the module already holds.
    struct Range {
        std::size_t start;
        std::size_t count;
    };
    std::array<std::vector<Range>, section_count> sections;
    std::set<std::uint32_t> present_capabilities;
    std::vector<std::uint32_t> entry_point_ids;
    std::set<std::uint32_t> decorated;
    std::set<std::uint32_t> to_decorate;
    int current = capabilities;
    for (std::size_t at = header_words; at < words.size();) {
        const std::uint32_t count = words[at] >> 16U;
        const std::uint32_t opcode = words[at] & 0xFFFFU;
        if (count == 0 || count > words.size() - at) {
            throw std::invalid_argument("apply_float_controls: an instruction runs past the end");
        }
        const int section = section_of(opcode);
        if (section >= 0) {
            if (section < current) {
                throw std::invalid_argument(
                    "apply_float_controls: an instruction stands outside its section");
            }
            current = section;
        }
        sections[static_cast<std::size_t>(current)].push_back({at, count});
        const std::span<const std::uint32_t> instruction = words.subspan(at, count);
        if (opcode == op_capability && count >= 2) {
            present_capabilities.insert(instruction[1]);
        } else if (opcode == op_entry_point && count >= 3) {
            entry_point_ids.push_back(instruction[2]);
        } else if (opcode == op_decorate && count >= 3 &&
                   instruction[2] == decoration_no_contraction) {
            decorated.insert(instruction[1]);
        } else if (is_float_arithmetic(opcode) && count >= 3) {
            to_decorate.insert(instruction[2]);
        }
        at += count;
    }

    const auto replaced = [&](std::span<const std::uint32_t> instruction) {
        return (instruction[0] & 0xFFFFU) == op_execution_mode && instruction.size() == 4 &&
               is_float_control(instruction[2]) &&
               std::find(controls.widths.begin(), controls.widths.end(), instruction[3]) !=
                   controls.widths.end();
    };
    std::vector<std::uint32_t> result(words.begin(), words.begin() + header_words);
    result.reserve(words.size() + 3 + 3 * entry_point_ids.size() * controls.widths.size() +
                   3 * to_decorate.size());
    for (std::size_t section = 0; section < section_count; ++section) {
        for (const Range& range : sections[section]) {
            const std::span<const std::uint32_t> instruction =
                words.subspan(range.start, range.count);
            if (!replaced(instruction)) {
                result.insert(result.end(), instruction.begin(), instruction.end());
            }
        }
        if (section == capabilities && !controls.widths.empty()) {
            for (const std::uint32_t capability : float_control_capabilities) {
                if (present_capabilities.count(capability) == 0) {
                    append(result, {op_capability, capability});
                }
            }
        } else if (section == execution_modes) {
            for (const std::uint32_t entry : entry_point_ids) {
                for (const std::uint32_t width : controls.widths) {
                    append(result, {op_execution_mode, entry, mode_denorm_preserve, width});
                    append(result,
                           {op_execution_mode, entry, mode_signed_zero_inf_nan_preserve, width});
                    append(result, {op_execution_mode, entry, mode_rounding_rte, width});
                }
            }
        } else if (section == annotations) {
            for (const std::uint32_t id : to_decorate) {
                if (decorated.count(id) == 0) {
                    append(result, {op_decorate, id, decoration_no_contraction});
                }
            }
        }
    }
    return result;
}

} // namespace starbench::detail
