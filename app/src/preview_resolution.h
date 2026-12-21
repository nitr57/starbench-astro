// SPDX-License-Identifier: GPL-3.0-or-later

// The preview resolution: how finely the quick pass of a preview is computed (quick_preview.h),
// chosen once for all images and kept in the settings (Settings::preview_resolution).

#pragma once

#include <QString>

#include <cstddef>
#include <optional>

namespace starbench::app {

/// The resolution of the quick pass of previews.
enum class PreviewResolution {
    /// As many pixels as the view shows (quick_stride), more where a length of a process that
    /// scales would become too short (limited_stride), the default: fluid at any size, and
    /// exact on the screen from 50 % on for a process that is exact on a reduced copy.
    automatic,
    /// No quick pass: every preview is computed for the whole image at full size.
    full,
    /// Blocks two, four or eight pixels across, larger where the view shows fewer, smaller
    /// where a length of a process that scales would become too short (limited_stride).
    half,
    quarter,
    eighth,
};

/// All resolutions in the order a menu lists them.
inline constexpr PreviewResolution all_preview_resolutions[] = {
    PreviewResolution::automatic, PreviewResolution::full, PreviewResolution::half,
    PreviewResolution::quarter, PreviewResolution::eighth};

/// The least stride a resolution asks for: 2, 4 or 8, and 1 for automatic and full.
[[nodiscard]] std::size_t resolution_stride(PreviewResolution resolution) noexcept;

/// The name of a resolution in the settings: "automatic", "full", "1/2", "1/4", "1/8".
[[nodiscard]] QString resolution_key(PreviewResolution resolution);
/// The resolution of a name in the settings; nothing for an unknown name.
[[nodiscard]] std::optional<PreviewResolution> resolution_of_key(const QString& key);

/// The name of a resolution for the user: "Automatic", "Full", "1/2", "1/4", "1/8".
[[nodiscard]] QString resolution_name(PreviewResolution resolution);
/// What a resolution does, for the status tip of its menu entry.
[[nodiscard]] QString resolution_tip(PreviewResolution resolution);

} // namespace starbench::app
