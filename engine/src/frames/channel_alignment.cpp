// SPDX-License-Identifier: GPL-3.0-or-later

// The colour channels of a frame aligned each by itself (starbench/registration.h,
// ChannelAlignment): the shift and scale of a channel against the frame's transformation, fitted
// to the pairs of its stars with the stars of the reference's channel, the transformation of a
// channel, and the resampling of each channel with its own. See
// docs/methods/channel-alignment.md for the method and the sources.

#include <starbench/registration.h>

#include "frames/acquisition.h"
#include "frames/resampling_device.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

namespace {

using Position = std::array<double, 2>;

/// The uncertainty of a star's position along each axis, as star_matching.cpp weighs the pairs:
/// sqrt(2 / pi) / (peak signal to noise ratio) pixels, a floor for what the profile model leaves,
/// and more for a saturated star.
const double position_noise = std::sqrt(2.0 / std::numbers::pi);
constexpr double position_floor = 0.02;
constexpr double saturated_position = 0.1;

/// The first search for the channel's offset reaches this many times the match radius, and at
/// least least_search pixels: the dispersion of the atmosphere can move a colour by several
/// pixels against the light of all colours at a low altitude and a fine pixel scale.
constexpr double search_factor = 3.0;
constexpr double least_search = 10.0;
/// The refinement as match_stars makes it: within five times the scatter of the residuals, at
/// least half a pixel and at most the match radius, until the pairs no longer change.
constexpr double scatter_radius = 5.0;
constexpr double least_radius = 0.5;
constexpr int refinement_rounds = 20;
/// The median distance of a two-dimensional normal error over its sigma along each axis.
const double rayleigh_median = std::sqrt(2.0 * std::numbers::ln2);
/// The fewest pairs the scale is fitted to; with fewer only the shift is. On synthetic colour
/// frames with a lateral colour of 4e-4 and 6e-4 the fit with the scale was off the truth by half
/// as much as the shift alone already from 10 pairs (docs/developer/recorded-figures.md, "Stars and
/// matching").
constexpr std::size_t least_scale_pairs = 8;

double position_variance(const MeasuredStar& star) {
    const double snr = star.signal_to_noise > 0.0 ? star.signal_to_noise : 1.0;
    const double measured = position_noise / snr;
    double variance = measured * measured + position_floor * position_floor;
    if (star.saturated) {
        variance += saturated_position * saturated_position;
    }
    return variance;
}

/// The stars of the channel sorted into square cells, to find the nearest one to a point.
class StarCells {
  public:
    StarCells(const std::vector<MeasuredStar>& stars, double cell)
        : stars_(stars), cell_(std::max(cell, 1.0)) {
        for (std::size_t i = 0; i < stars.size(); ++i) {
            cells_[key(stars[i].x, stars[i].y)].push_back(i);
        }
    }

    /// The nearest star within radius of (x, y), the first in order among equally near ones.
    [[nodiscard]] std::optional<std::size_t> nearest(double x, double y, double radius) const {
        const auto [cx, cy] = key(x, y);
        const auto reach = static_cast<std::int64_t>(std::ceil(radius / cell_));
        std::optional<std::size_t> best;
        double best_distance = radius;
        for (std::int64_t dy = -reach; dy <= reach; ++dy) {
            for (std::int64_t dx = -reach; dx <= reach; ++dx) {
                const auto found = cells_.find({cx + dx, cy + dy});
                if (found == cells_.end()) {
                    continue;
                }
                for (const std::size_t i : found->second) {
                    const double d = std::hypot(stars_[i].x - x, stars_[i].y - y);
                    if (d < best_distance || (d == best_distance && best && i < *best)) {
                        best_distance = d;
                        best = i;
                    }
                }
            }
        }
        return best;
    }

  private:
    [[nodiscard]] std::pair<std::int64_t, std::int64_t> key(double x, double y) const {
        const auto clamp = [](double value) {
            return static_cast<std::int64_t>(std::clamp(std::floor(value), -1e15, 1e15));
        };
        return {clamp(x / cell_), clamp(y / cell_)};
    }

    const std::vector<MeasuredStar>& stars_;
    double cell_;
    std::map<std::pair<std::int64_t, std::int64_t>, std::vector<std::size_t>> cells_;
};

/// A pair: the image of a reference star under the frame's transformation, the offset of its
/// partner in the channel from that image, and the inverse of the variance of that offset.
struct ChannelPair {
    std::size_t reference = 0;
    std::size_t star = 0;
    double ux = 0.0;
    double uy = 0.0;
    double ox = 0.0;
    double oy = 0.0;
    double weight = 1.0;
};

/// The shift and scale (as s = scale - 1) and what they leave.
struct ShiftScale {
    double dx = 0.0;
    double dy = 0.0;
    double s = 0.0;
};

std::array<double, 2> residual(const ChannelPair& pair, const ShiftScale& fit) {
    return {pair.ox - (fit.s * pair.ux + fit.dx), pair.oy - (fit.s * pair.uy + fit.dy)};
}

/// Solves the symmetric system a x = b of three unknowns by Gaussian elimination with partial
/// pivoting; nothing if it is singular. a is replaced by its inverse in inverse.
std::optional<std::array<double, 3>> solve3(const std::array<std::array<double, 3>, 3>& a,
                                            const std::array<double, 3>& b,
                                            std::array<std::array<double, 3>, 3>& inverse) {
    // The augmented matrix [a | b | I].
    std::array<std::array<double, 7>, 3> m{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            m[r][c] = a[r][c];
            m[r][4 + c] = r == c ? 1.0 : 0.0;
        }
        m[r][3] = b[r];
    }
    for (std::size_t col = 0; col < 3; ++col) {
        std::size_t pivot = col;
        for (std::size_t r = col + 1; r < 3; ++r) {
            if (std::abs(m[r][col]) > std::abs(m[pivot][col])) {
                pivot = r;
            }
        }
        if (!(std::abs(m[pivot][col]) > 1e-300)) {
            return std::nullopt;
        }
        std::swap(m[col], m[pivot]);
        for (std::size_t r = 0; r < 3; ++r) {
            if (r == col) {
                continue;
            }
            const double factor = m[r][col] / m[col][col];
            for (std::size_t c = col; c < 7; ++c) {
                m[r][c] -= factor * m[col][c];
            }
        }
    }
    std::array<double, 3> x{};
    for (std::size_t r = 0; r < 3; ++r) {
        x[r] = m[r][3] / m[r][r];
        for (std::size_t c = 0; c < 3; ++c) {
            inverse[r][c] = m[r][4 + c] / m[r][r];
        }
    }
    return x;
}

/// The weighted least-squares fit of the shift (and of the scale with with_scale) to the pairs,
/// in coordinates divided by length (about the size of the frame) for a well-conditioned system,
/// with the standard errors from the covariance scaled by the weighted residual over the
/// degrees of freedom.
struct FitResult {
    ShiftScale fit;
    double shift_error = 0.0;
    double scale_error = 0.0;
};

std::optional<FitResult> fit_pairs(const std::vector<ChannelPair>& pairs, bool with_scale,
                                   double length) {
    const std::size_t parameters = with_scale ? 3 : 2;
    if (2 * pairs.size() <= parameters) {
        return std::nullopt;
    }
    FitResult result;
    std::array<std::array<double, 3>, 3> covariance{};
    if (with_scale) {
        std::array<std::array<double, 3>, 3> normal{};
        std::array<double, 3> right{};
        for (const ChannelPair& pair : pairs) {
            const double w = pair.weight;
            const double ux = pair.ux / length;
            const double uy = pair.uy / length;
            normal[0][0] += w;
            normal[1][1] += w;
            normal[0][2] += w * ux;
            normal[1][2] += w * uy;
            normal[2][2] += w * (ux * ux + uy * uy);
            right[0] += w * pair.ox;
            right[1] += w * pair.oy;
            right[2] += w * (ux * pair.ox + uy * pair.oy);
        }
        normal[2][0] = normal[0][2];
        normal[2][1] = normal[1][2];
        const auto solved = solve3(normal, right, covariance);
        if (!solved) {
            return std::nullopt;
        }
        result.fit = {(*solved)[0], (*solved)[1], (*solved)[2] / length};
    } else {
        double sum = 0.0;
        double sx = 0.0;
        double sy = 0.0;
        for (const ChannelPair& pair : pairs) {
            sum += pair.weight;
            sx += pair.weight * pair.ox;
            sy += pair.weight * pair.oy;
        }
        if (!(sum > 0.0)) {
            return std::nullopt;
        }
        result.fit = {sx / sum, sy / sum, 0.0};
        covariance[0][0] = 1.0 / sum;
        covariance[1][1] = 1.0 / sum;
    }
    double chi_square = 0.0;
    for (const ChannelPair& pair : pairs) {
        const auto r = residual(pair, result.fit);
        chi_square += pair.weight * (r[0] * r[0] + r[1] * r[1]);
    }
    const double factor = chi_square / static_cast<double>(2 * pairs.size() - parameters);
    result.shift_error = std::sqrt(factor * (covariance[0][0] + covariance[1][1]) / 2.0);
    result.scale_error = with_scale ? std::sqrt(factor * covariance[2][2]) / length : 0.0;
    return result;
}

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    double median = values[middle];
    if (values.size() % 2 == 0) {
        median =
            (median + *std::max_element(values.begin(),
                                        values.begin() + static_cast<std::ptrdiff_t>(middle))) /
            2.0;
    }
    return median;
}

} // namespace

std::string_view channel_fit_identifier(ChannelAlignment::Fit fit) noexcept {
    switch (fit) {
    case ChannelAlignment::Fit::shift:
        return "shift";
    case ChannelAlignment::Fit::shift_and_scale:
        return "shift_and_scale";
    case ChannelAlignment::Fit::none:
        break;
    }
    return "none";
}

std::optional<ChannelAlignment::Fit> channel_fit_from_identifier(std::string_view text) {
    for (const auto fit : {ChannelAlignment::Fit::none, ChannelAlignment::Fit::shift,
                           ChannelAlignment::Fit::shift_and_scale}) {
        if (channel_fit_identifier(fit) == text) {
            return fit;
        }
    }
    return std::nullopt;
}

FrameTransform channel_transform(const FrameTransform& frame, const ChannelAlignment& channel,
                                 std::size_t width, std::size_t height) {
    if (channel.shift_x == 0.0 && channel.shift_y == 0.0 && channel.scale == 1.0) {
        return frame;
    }
    const double k = channel.scale;
    const double tx = (1.0 - k) * static_cast<double>(width) / 2.0 + channel.shift_x;
    const double ty = (1.0 - k) * static_cast<double>(height) / 2.0 + channel.shift_y;
    // The channel's map S = [k 0 tx; 0 k ty; 0 0 1] after the frame's: S M takes the point of
    // the reference to the point of the channel exactly, with and without perspective, since
    // S is affine.
    FrameTransform result = frame;
    const auto& m = frame.matrix;
    for (std::size_t c = 0; c < 3; ++c) {
        result.matrix[c] = k * m[c] + tx * m[6 + c];
        result.matrix[3 + c] = k * m[3 + c] + ty * m[6 + c];
    }
    // The correction of the distortion is a shift in the frame, which S scales by k.
    if (frame.distortion && k != 1.0) {
        auto scaled = std::make_shared<DistortionModel>(*frame.distortion);
        for (auto& weight : scaled->weights) {
            weight[0] *= k;
            weight[1] *= k;
        }
        for (double& a : scaled->affine_x) {
            a *= k;
        }
        for (double& a : scaled->affine_y) {
            a *= k;
        }
        scaled->largest *= k;
        result.distortion = std::move(scaled);
    }
    return result;
}

ChannelAlignment fit_channel(const StarMeasurement& reference_channel,
                             const StarMeasurement& frame_channel, const FrameTransform& frame,
                             std::size_t width, std::size_t height,
                             const StarMatchingOptions& options) {
    // match_stars checks its options before it looks at the stars.
    try {
        (void)match_stars(StarMeasurement{}, StarMeasurement{}, options);
    } catch (const ParameterError&) {
        throw;
    } catch (const ProcessError&) {
        // Too few stars: the options themselves are valid.
    }
    ChannelAlignment result;
    result.stars = frame_channel.stars.size();
    const std::size_t least_pairs = std::max<std::size_t>(options.minimum_pairs, 3);
    if (reference_channel.stars.size() < least_pairs || frame_channel.stars.size() < least_pairs) {
        return result;
    }
    const double centre_x = static_cast<double>(width) / 2.0;
    const double centre_y = static_cast<double>(height) / 2.0;
    const double length = std::max(1.0, std::hypot(centre_x, centre_y));

    // The images of the reference's stars in the frame, relative to its centre.
    std::vector<Position> images(reference_channel.stars.size());
    std::vector<bool> finite(images.size(), false);
    for (std::size_t r = 0; r < images.size(); ++r) {
        const auto p = frame.apply(reference_channel.stars[r].x, reference_channel.stars[r].y);
        images[r] = {p[0] - centre_x, p[1] - centre_y};
        finite[r] = std::isfinite(p[0]) && std::isfinite(p[1]);
    }
    const double search = std::max(search_factor * options.match_radius, least_search);
    const StarCells cells(frame_channel.stars, search);

    // The channel's offset at first: the median offset of the nearest stars within the search.
    std::vector<double> offsets_x;
    std::vector<double> offsets_y;
    for (std::size_t r = 0; r < images.size(); ++r) {
        if (!finite[r]) {
            continue;
        }
        const double x = images[r][0] + centre_x;
        const double y = images[r][1] + centre_y;
        if (const auto s = cells.nearest(x, y, search)) {
            offsets_x.push_back(frame_channel.stars[*s].x - x);
            offsets_y.push_back(frame_channel.stars[*s].y - y);
        }
    }
    if (offsets_x.size() < least_pairs) {
        result.pairs = offsets_x.size();
        return result;
    }
    ShiftScale estimate{median_of(offsets_x), median_of(offsets_y), 0.0};

    // Pairs within the radius of the predicted points, each star once, the nearest first; the
    // fit; and the radius narrowed to the scatter, until the pairs no longer change.
    double radius = options.match_radius;
    std::vector<ChannelPair> pairs;
    std::vector<ChannelPair> previous;
    std::optional<FitResult> fitted;
    for (int round = 0; round < refinement_rounds; ++round) {
        std::vector<std::pair<double, ChannelPair>> candidates;
        for (std::size_t r = 0; r < images.size(); ++r) {
            if (!finite[r]) {
                continue;
            }
            const double ux = images[r][0];
            const double uy = images[r][1];
            const double x = centre_x + ux + estimate.s * ux + estimate.dx;
            const double y = centre_y + uy + estimate.s * uy + estimate.dy;
            if (const auto s = cells.nearest(x, y, radius)) {
                const MeasuredStar& star = frame_channel.stars[*s];
                ChannelPair pair;
                pair.reference = r;
                pair.star = *s;
                pair.ux = ux;
                pair.uy = uy;
                pair.ox = star.x - (centre_x + ux);
                pair.oy = star.y - (centre_y + uy);
                pair.weight =
                    1.0 / (position_variance(reference_channel.stars[r]) + position_variance(star));
                candidates.emplace_back(std::hypot(star.x - x, star.y - y), pair);
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<bool> taken(frame_channel.stars.size(), false);
        pairs.clear();
        for (const auto& [distance, pair] : candidates) {
            if (!taken[pair.star]) {
                taken[pair.star] = true;
                pairs.push_back(pair);
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const ChannelPair& a, const ChannelPair& b) {
            return a.reference < b.reference;
        });
        if (pairs.size() < least_pairs) {
            fitted.reset();
            break;
        }
        fitted = fit_pairs(pairs, pairs.size() >= least_scale_pairs, length);
        if (!fitted) {
            break;
        }
        estimate = fitted->fit;
        std::vector<double> distances;
        distances.reserve(pairs.size());
        for (const ChannelPair& pair : pairs) {
            const auto r = residual(pair, estimate);
            distances.push_back(std::hypot(r[0], r[1]));
        }
        const double scatter = median_of(distances) / rayleigh_median;
        radius = std::clamp(scatter_radius * scatter, std::min(least_radius, options.match_radius),
                            options.match_radius);
        const bool same = pairs.size() == previous.size() &&
                          std::equal(pairs.begin(), pairs.end(), previous.begin(),
                                     [](const ChannelPair& a, const ChannelPair& b) {
                                         return a.reference == b.reference && a.star == b.star;
                                     });
        if (same) {
            break;
        }
        previous = pairs;
    }
    if (!fitted) {
        result.pairs = pairs.size();
        return result;
    }
    const bool with_scale = pairs.size() >= least_scale_pairs;
    result.fit = with_scale ? ChannelAlignment::Fit::shift_and_scale : ChannelAlignment::Fit::shift;
    result.shift_x = fitted->fit.dx;
    result.shift_y = fitted->fit.dy;
    result.scale = 1.0 + fitted->fit.s;
    result.shift_error = fitted->shift_error;
    result.scale_error = fitted->scale_error;
    result.pairs = pairs.size();
    double squares = 0.0;
    for (const ChannelPair& pair : pairs) {
        const auto r = residual(pair, fitted->fit);
        squares += r[0] * r[0] + r[1] * r[1];
    }
    result.rms_residual = std::sqrt(squares / static_cast<double>(pairs.size()));
    return result;
}

Image resample_channels(const Image& frame, std::span<const FrameTransform> transforms,
                        std::size_t width, std::size_t height, const ResamplingOptions& options,
                        const ExecutionContext& context) {
    detail::FrameOnDevice none;
    return detail::resample_channels_shared(frame, transforms, width, height, options, context,
                                            none);
}

namespace detail {

Image resample_channels_shared(const Image& frame, std::span<const FrameTransform> transforms,
                               std::size_t width, std::size_t height,
                               const ResamplingOptions& options, const ExecutionContext& context,
                               FrameOnDevice& on) {
    const std::size_t channels = frame.channels();
    if (transforms.size() != channels) {
        throw ParameterError(
            "transforms", "one transformation per channel is needed: " + std::to_string(channels) +
                              " channels, " + std::to_string(transforms.size()) +
                              " transformations");
    }
    Image result = Image::uninitialized(width, height, channels);
    result.metadata() = frame.metadata();
    for (std::size_t c = 0; c < channels; ++c) {
        Image single = Image::uninitialized(frame.width(), frame.height(), 1);
        std::copy(frame.plane(c).begin(), frame.plane(c).end(), single.plane(0).begin());
        const Image resampled = resample_frame_shared(
            single, transforms[c], width, height, options,
            context.part(static_cast<double>(c) / static_cast<double>(channels),
                         static_cast<double>(c + 1) / static_cast<double>(channels)),
            on);
        std::copy(resampled.plane(0).begin(), resampled.plane(0).end(), result.plane(c).begin());
    }
    return result;
}

} // namespace detail

} // namespace starbench
