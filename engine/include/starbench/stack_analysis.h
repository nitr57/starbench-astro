// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/frame_io.h>

namespace starbench {

/// Zero-based pixel centres in the registered frames. The motion between these positions
/// is linear in frame index. The aligned comet appears halfway between them.
struct CometTrack {
    double first_x;
    double first_y;
    double last_x;
    double last_y;
};

struct AnalysedStack {
    /// Split: the means of frames 1,3,... and 2,4,..., then their signed difference.
    /// Comet: the stationary median, the median of the aligned residuals and their sum.
    Image first;
    Image second;
    Image result;
    /// Split only: RMS of the signed difference over all comparable channel samples.
    double rms = 0.0;
};

/// Frames must be registered on the stars and on a common photometric scale. At least
/// two for a split, three for a comet. Non-finite samples contribute to neither pass.
/// The three images and up to 256 MiB of strips must fit the frame memory budget.
/// Frames that cannot be read in strips use FrameSet's temporary decoded copies.
[[nodiscard]] AnalysedStack analyse_stack(std::span<const std::filesystem::path> paths,
                                          std::optional<CometTrack> track = {},
                                          const ExecutionContext& context = {},
                                          const FrameIO& io = {});

} // namespace starbench
