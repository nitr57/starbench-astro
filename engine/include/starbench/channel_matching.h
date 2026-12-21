// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>
#include <starbench/reference_fit.h>

#include <array>
#include <string>

namespace starbench {

/// A registered source, with the document header when the pixels are a rendered composite.
struct MatchingSource {
    const Image& image;
    std::string name;
    const ImageMetadata* header = nullptr;
};

struct HdrComposition {
    Image image;
    LinearFitResult fit;
};

/// Match a linear long exposure to the short exposure's scale by a robust line per channel,
/// using pairs between zero and start. Blend towards the short exposure according to the
/// brightest channel in the long one, with full replacement from end onwards. No clipping.
/// Requires registered mono or RGB images, 0 < start < end <= 1 and positive fitted slopes.
/// Throws ProcessError on invalid input or an indeterminate fit.
[[nodiscard]] HdrComposition compose_hdr(MatchingSource longer, MatchingSource shorter,
                                         double start, double end,
                                         const ExecutionContext& context = {});

struct PsfMatch {
    Image image;
    std::array<double, 3> fwhm{};
    std::array<double, 3> sigma{};
};

/// Measure clean stars separately in each RGB plane. Broaden the sharper planes to the
/// largest median FWHM by Gaussian convolution, retaining all original samples of the
/// broadest. Throws ProcessError for non-RGB input or fewer than three clean stars per plane.
[[nodiscard]] PsfMatch match_channel_psfs(MatchingSource source,
                                          const ExecutionContext& context = {});

} // namespace starbench
