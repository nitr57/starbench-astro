// SPDX-License-Identifier: GPL-3.0-or-later

// Linear Fit estimates a separate gain and offset for each input channel. Each fit uses
// paired values x (input) and y (reference) at matching coordinates in registered images.
// The resulting map x -> a + b x applies to the whole channel.
//
// The line is the one with the least mean absolute deviation of the pairs from it, which a few
// pairs far from it (stars of another filter in the reference, a satellite trail) pull much less
// than they pull the least-squares line. Only pairs whose two samples both lie strictly between the
// low and the high limit are fitted. docs/architecture.md (section "Linear Fit") has the method.
//
// Fitting reads the reference image, applying the line does not. So the process has two forms,
// chosen by its parameter "functions": "fit" reads the image named in "reference" through
// ExecutionContext::images (or, as "fit_to" says, takes a channel of the image itself) and fits,
// "given" applies the functions in "given_functions". A document settles a step that fits
// (Process::settle) into one with the functions given, which its history computes again without the
// reference.
//
//     const starbench::LinearFitResult fit =
//         starbench::fit_linear(image, reference, 0.0, 0.92);
//     // fit.channels[c].offset, .scale, .deviation for each channel c

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view linear_fit_identifier = "linear_fit";

/// The line fitted to the pairs of one channel.
struct ChannelLinearFit {
    /// a and b of y = a + b x, with the least mean absolute deviation.
    double offset = 0.0;
    double scale = 1.0;
    /// The mean absolute deviation of the pairs from that line, (1/n) sum |y - a - b x|.
    double deviation = 0.0;
    /// The number of pairs fitted, and of the pixels of the channel.
    std::size_t pairs = 0;
    std::size_t pixels = 0;
    /// The least-squares line of the same pairs, from which the fit starts.
    double least_squares_offset = 0.0;
    double least_squares_scale = 1.0;
    /// The number of times the median of the residuals was computed: a measure of the work.
    int evaluations = 0;
    /// Whether this channel is the one the others were fitted to (fit_linear_to_channel), left
    /// as it is: the line 0 + 1 x, without pairs.
    bool unchanged = false;
};

/// What a linear fit found: one line per channel of the image, and what it was fitted with.
/// Reported as findings (ExecutionContext::findings) as a std::shared_ptr<const LinearFitResult>.
struct LinearFitResult {
    /// The name of the reference image, as the parameters gave it; empty for fit_linear and for
    /// a fit to a channel of the image.
    std::string reference;
    /// Whether a grey image was fitted to the luminance of a colour reference.
    bool reference_luminance = false;
    double low_limit = 0.0;
    double high_limit = 1.0;
    std::vector<ChannelLinearFit> channels;
};

/// Fits each channel of image to the same channel of reference: the line through the pairs whose
/// samples both lie strictly between low_limit and high_limit (each rounded to the nearest float;
/// NaN and infinities never lie between them), with the least mean absolute deviation. Both images
/// must have the same width and height, and the same number of channels, but for a grey image
/// with a colour reference, which is fitted to the reference's linear luminance
/// 0.2126 R + 0.7152 G + 0.0722 B. The result does not depend on the number of threads of the
/// context, whose cancellation flag and progress callback are honoured. Throws ProcessError,
/// with a message for the user, for images of different sizes, a colour image with a grey
/// reference, limits that are not 0 <= low < high <= 1, a channel with fewer than three pairs
/// within the limits or whose pairs all have the same sample of the image, and
/// ProcessCancelled.
[[nodiscard]] LinearFitResult fit_linear(const Image& image, const Image& reference,
                                         double low_limit, double high_limit,
                                         const ExecutionContext& context = {});

/// Fits the other channels of image to its channel `channel`, which stays as it is (its line is
/// 0 + 1 x and marked unchanged), as fit_linear does. A grey image is its own channel and stays
/// as it is whatever `channel` says. Throws ProcessError for a channel the colour image does not
/// have, and as fit_linear does.
[[nodiscard]] LinearFitResult fit_linear_to_channel(const Image& image, std::size_t channel,
                                                    double low_limit, double high_limit,
                                                    const ExecutionContext& context = {});

/// The functions as the parameter "given_functions" takes them: "a, b" per channel, separated by
/// "; ", each number with the fewest digits that read back as the same double.
[[nodiscard]] std::string linear_functions_text(std::span<const ChannelLinearFit> channels);

} // namespace starbench
