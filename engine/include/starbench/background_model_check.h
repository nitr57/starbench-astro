// SPDX-License-Identifier: GPL-3.0-or-later

// Sampling and quality checks for both surface models of Gradient Removal.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace starbench {

class ParameterSet;

/// Whether the enabled selection supplies the background samples instead of blending the result.
[[nodiscard]] bool measures_selection(const ParameterSet& parameters);

/// The highest Degree of the polynomial of Gradient Removal.
inline constexpr std::size_t gradient_removal_highest_degree = 6;

/// The check of the polynomial background model of one channel. Where the model holds part of a
/// nebula that fills much of the frame, it lies above the sky between the bright parts, and the
/// darkest cells of the grid lie well below it; a smooth sky, its noise and faint structure leave
/// them close to it. The check warns (gradient_model_warns) where the noise width is above 0 and
/// the model spans at least range_noise_widths noise widths and range_measuring_widths times the
/// measuring scatter, and the darkest cells lie at least depth_noise_widths noise widths and
/// depth_measuring_widths times the measuring scatter below it. A gradient that the model cannot
/// follow gives the same sign.
struct GradientModelCheck {
    /// How far the model must span, in noise widths, for the check to warn.
    static constexpr double range_noise_widths = 3.0;
    /// How far the model must span, in measuring scatters, for the check to warn: so that a
    /// model fitted to the measuring scatter of small cells does not warn.
    static constexpr double range_measuring_widths = 10.0;
    /// How far the darkest cells must lie below the model, in noise widths, for it to warn.
    static constexpr double depth_noise_widths = 0.4;
    /// How far the darkest cells must lie below the model, in measuring scatters, for it to warn.
    static constexpr double depth_measuring_widths = 5.0;

    /// "the image" for one channel, "the red channel" and so on.
    std::string channel;
    /// The noise width of a pixel: the median over the cells of 1.4826 times the MAD of the
    /// samples each cell kept after its clipping. 0 in an image without noise, where the check
    /// does not warn.
    double noise = 0.0;
    /// The range of the model over the image: its highest value less its lowest.
    double range = 0.0;
    /// How far the darkest cells lie below the model: the median of the levels less the model of
    /// the cells the final fit used, less the value below which a twentieth of the levels less
    /// the model of all cells lie.
    double depth = 0.0;
    /// How far measuring alone scatters the level of a cell: 1.2533 times its noise width over
    /// the square root of the samples it kept, the standard error of a median (the median over
    /// the cells).
    double measuring = 0.0;
    /// Whether the check warns for this channel.
    bool warned = false;
};

/// Whether the check warns, from its noise, range, depth and measuring scatter (see
/// GradientModelCheck): all of the conditions hold, and the noise width is finite.
[[nodiscard]] bool gradient_model_warns(const GradientModelCheck& check);

/// The final decision per cell. The flexible fit retains a small weight for rejected objects.
enum class GradientCell { sky, rejected, excluded, missing };

struct GradientSamples {
    /// Row major, including cells without a measurement.
    std::vector<GradientCell> cells;
    /// Measured level less fitted surface at each cell centre, NaN without a measurement.
    std::vector<double> residuals;
    std::size_t used = 0;
    double median_absolute_residual = 0.0;
    std::size_t largest_gap = 0; // Side of the largest square without sky, in cells.
    bool poor_coverage = false;
    bool large_residual = false;
};

/// Serialise a row-major exclusion map. Empty means no manual overrides.
[[nodiscard]] std::string gradient_exclusions(std::size_t columns, std::size_t rows,
                                              const std::vector<char>& excluded);

/// The grid for either model, in pixels. With Polynomial (except model output) this also
/// includes one check for each channel it corrected,
/// and the sentences it reported as cautions (one for each channel it warned about). The process
/// reports it as findings, a std::shared_ptr<const GradientRemovalFindings>.
struct GradientRemovalFindings {
    /// The Degree of the polynomial, which the advice of the warnings follows.
    std::size_t degree = 0;
    std::vector<GradientModelCheck> channels;
    std::vector<std::string> warnings;
    std::vector<std::size_t> x_edges = {};
    std::vector<std::size_t> y_edges = {};
    std::vector<GradientSamples> samples = {};
    bool flexible = false;
    std::vector<char> excluded = {}; // Manual exclusions, independent of the selection.
};

} // namespace starbench
