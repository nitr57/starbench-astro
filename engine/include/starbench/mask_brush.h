// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/brush.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Spatial corrections to a generated mask. Restore moves back towards the current automatic
/// weight, even after the settings used to generate the mask have changed.
enum class MaskAction { add, remove, restore };

struct MaskStroke {
    MaskAction action = MaskAction::add;
    BrushStroke stroke;

    friend bool operator==(const MaskStroke&, const MaskStroke&) = default;
};

inline constexpr char mask_strokes_key[] = "mask_strokes";
inline constexpr std::size_t mask_text_limit = 4 * 1024 * 1024;

/// Process-local text kept with the step. Empty means the unmodified mask.
[[nodiscard]] ParameterDeclaration mask_strokes_parameter(std::string group = {});
[[nodiscard]] std::string mask_strokes_text(std::span<const MaskStroke> strokes);
[[nodiscard]] std::vector<MaskStroke> read_mask_strokes(std::string_view text);
[[nodiscard]] std::optional<std::string> mask_strokes_problem(std::string_view text);

/// Replay in image coordinates on a one-channel mask, in order, using the normal brush's
/// coverage, opacity and flow. The source image and document selection are never paint targets.
void paint_mask_strokes(Image& weights, std::span<const MaskStroke> strokes,
                        const ExecutionContext& context = {});

} // namespace starbench
