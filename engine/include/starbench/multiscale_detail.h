// SPDX-License-Identifier: GPL-3.0-or-later

// The scales of Multiscale Detail (multiscale_detail) and the identifiers of their settings,
// for a user interface that shows the settings of each scale in a row of its own, marks the scales
// that are changed and previews one scale alone. The method is described at the top of
// src/processes/multiscale_detail.cpp.

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view multiscale_detail_identifier = "multiscale_detail";

/// The number of scales: 1, 2, 4, ..., 128 pixels.
inline constexpr std::size_t multiscale_detail_scale_count = 8;

/// The size in pixels of the scale of the index (0 for 1 pixel up to 7 for 128 pixels): 2 to the
/// power of the index. The scale of s pixels holds structures of s to 2 s pixels across; it is
/// layer index of the decomposition.
[[nodiscard]] constexpr std::size_t multiscale_detail_scale(std::size_t index) noexcept {
    return std::size_t{1} << index;
}

/// The settings of every scale, which end the identifiers of its parameters.
inline constexpr std::string_view multiscale_detail_amount = "amount";
inline constexpr std::string_view multiscale_detail_threshold = "threshold";
inline constexpr std::string_view multiscale_detail_reduction = "reduction";

/// The identifier of a setting of the scale of the index: "scale_<s>_<setting>", such as
/// "scale_4_amount" for the index 2.
[[nodiscard]] std::string multiscale_detail_parameter(std::size_t index, std::string_view setting);

/// Whether any setting of the scale of the index differs from its default.
[[nodiscard]] bool multiscale_detail_scale_changed(const ParameterSet& parameters,
                                                   std::size_t index);

/// The number of scales the process computes with the parameters, from the finest: up to the
/// largest scale whose settings change the image (0 for none, when the image stays as it is).
[[nodiscard]] std::size_t multiscale_detail_scales_used(const ParameterSet& parameters);

/// Preview-only version of the process, outside the registry. A separate identifier keeps
/// its display pixels out of the prepared step used by Apply. To inspect a scale, request
/// Details with amount 1 on that scale, other settings neutral and star protection off.
/// Zero is middle grey, with a common contrast for all channels.
[[nodiscard]] const Process& multiscale_detail_preview();

} // namespace starbench
