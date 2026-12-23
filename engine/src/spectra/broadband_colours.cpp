// SPDX-License-Identifier: GPL-3.0-or-later

// The colours of stars and their recolouring for broadband_star_colour (spectra/
// broadband_colours.h). The idea of giving narrowband stars the broadband colour of the black
// body their narrowband ratio implies: R. Raupach, Planck Star Color Mapping,
// https://github.com/DrRaupach/PSCM (GPL-3.0); no code used.

#include "spectra/broadband_colours.h"

#include "channels/lightness.h"
#include "process/parallel.h"
#include "processes/brightness.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace starbench::detail {

namespace {

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

std::vector<ChannelResponse> channel_list(const CameraResponse& camera) {
    return {camera.channels.begin(), camera.channels.end()};
}

/// The logarithms of red over green and blue over green of three signals; NaN where a signal is
/// not above 0.
LogColour log_colour(double red, double green, double blue) noexcept {
    if (!(red > 0.0) || !(green > 0.0) || !(blue > 0.0)) {
        return {not_a_number, not_a_number};
    }
    return {std::log(red / green), std::log(blue / green)};
}

/// The median of the values (which it reorders); NaN for none.
double median_of(std::vector<double>& values) {
    if (values.empty()) {
        return not_a_number;
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    double result = *middle;
    if (values.size() % 2 == 0) {
        result = 0.5 * (result + *std::max_element(values.begin(), middle));
    }
    return result;
}

/// A pixel of the annulus: its place from the star's centre and its sample.
struct RingPixel {
    double dx = 0.0;
    double dy = 0.0;
    double value = 0.0;
};

/// The values of the terms of a background surface at an offset.
std::array<double, 6> surface_terms(double dx, double dy) noexcept {
    return {1.0, dx, dy, dx * dx, dx * dy, dy * dy};
}

/// Solves the normal equations of a least squares fit by Gaussian elimination with partial
/// pivoting; false for a singular system.
bool solve(std::array<std::array<double, 6>, 6> a, std::array<double, 6> b, std::size_t size,
           std::array<double, 6>& x) {
    for (std::size_t k = 0; k < size; ++k) {
        std::size_t pivot = k;
        for (std::size_t i = k + 1; i < size; ++i) {
            if (std::abs(a[i][k]) > std::abs(a[pivot][k])) {
                pivot = i;
            }
        }
        if (!(std::abs(a[pivot][k]) > 1e-300)) {
            return false;
        }
        std::swap(a[k], a[pivot]);
        std::swap(b[k], b[pivot]);
        for (std::size_t i = k + 1; i < size; ++i) {
            const double factor = a[i][k] / a[k][k];
            for (std::size_t j = k; j < size; ++j) {
                a[i][j] -= factor * a[k][j];
            }
            b[i] -= factor * b[k];
        }
    }
    x = {};
    for (std::size_t k = size; k-- > 0;) {
        double sum = b[k];
        for (std::size_t j = k + 1; j < size; ++j) {
            sum -= a[k][j] * x[j];
        }
        x[k] = sum / a[k][k];
    }
    return true;
}

/// The background surface of an annulus.
struct FittedSurface {
    BackgroundSurface surface;
    /// The robust standard deviation of the annulus' pixels around the surface.
    double noise = 0.0;
    /// The number of terms fitted, and the matrix of the normal equations they came from; no terms
    /// where nothing could be fitted and the surface is the median of the pixels.
    std::size_t size = 0;
    std::array<std::array<double, 6>, 6> normal{};
    std::size_t pixels = 0;

    /// The variance of the background summed over an aperture, in units of the variance of one
    /// pixel, from the sums of the terms over the aperture's pixels (the first is their number).
    /// The fitted terms have the covariance N^-1 sigma^2 (N the normal matrix), so their sum
    /// s^T c has the variance s^T N^-1 s sigma^2; a median has pi / 2 times the variance of a mean.
    [[nodiscard]] double variance_of_sum(const std::array<double, 6>& sums) const {
        std::array<double, 6> solution{};
        if (size == 0 || !solve(normal, sums, size, solution)) {
            return 0.5 * std::numbers::pi * sums[0] * sums[0] / static_cast<double>(pixels);
        }
        double result = 0.0;
        for (std::size_t k = 0; k < size; ++k) {
            result += sums[k] * solution[k];
        }
        return result;
    }
};

/// The surface fitted to the pixels of the annulus by least squares (a quadratic one, which
/// follows the gradient and the curvature of a nebula across the annulus, as a median cannot; a
/// plane with too few pixels), the pixels further from it than 3 robust standard deviations
/// left out, four times.
FittedSurface clipped_surface(const std::vector<RingPixel>& pixels) {
    FittedSurface fitted;
    fitted.pixels = pixels.size();
    BackgroundSurface& surface = fitted.surface;
    std::vector<double> values;
    for (const RingPixel& pixel : pixels) {
        values.push_back(pixel.value);
    }
    surface.terms[0] = median_of(values);
    const std::size_t size = pixels.size() >= 24 ? 6 : 3;
    const auto residuals = [&] {
        std::vector<double> result;
        result.reserve(pixels.size());
        for (const RingPixel& pixel : pixels) {
            result.push_back(std::abs(pixel.value - surface.at(pixel.dx, pixel.dy)));
        }
        return result;
    };
    for (int round = 0; round < 4; ++round) {
        const std::vector<double> distance = residuals();
        std::vector<double> work = distance;
        const double spread = 1.4826 * median_of(work);
        std::array<std::array<double, 6>, 6> normal{};
        std::array<double, 6> right{};
        std::size_t used = 0;
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            if (spread > 0.0 && distance[i] > 3.0 * spread) {
                continue;
            }
            const std::array<double, 6> row = surface_terms(pixels[i].dx, pixels[i].dy);
            for (std::size_t j = 0; j < size; ++j) {
                for (std::size_t k = 0; k < size; ++k) {
                    normal[j][k] += row[j] * row[k];
                }
                right[j] += row[j] * pixels[i].value;
            }
            ++used;
        }
        std::array<double, 6> solution{};
        if (used < 2 * size || !solve(normal, right, size, solution)) {
            break;
        }
        surface.terms = solution;
        fitted.size = size;
        fitted.normal = normal;
    }
    std::vector<double> distance = residuals();
    fitted.noise = 1.4826 * median_of(distance);
    return fitted;
}

/// Rows of the image per band of the index of footprints.
constexpr std::size_t band_rows = 16;

/// A star prepared for the recolouring.
struct Footprint {
    double x = 0.0;
    double y = 0.0;
    double amplitude = 0.0;
    /// The terms of q = a dx^2 + 2 b dx dy + c dy^2, in units of the widened profile.
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
    /// Reach squared: q times this is q of the fitted profile itself.
    double widening = 1.0;
    /// The edge of the footprint as q there, and its square root.
    double edge = 0.0;
    double edge_radius = 0.0;
    /// The pixel rectangle, inclusive.
    long long first_column = 0;
    long long last_column = -1;
    long long first_row = 0;
    long long last_row = -1;
    std::array<BackgroundSurface, 3> background{};
    /// The target colour after Saturation, or nothing for a star left as it is.
    std::optional<std::array<double, 3>> colour;
};

} // namespace

std::array<double, 3> unit_luminance_colour(const LogColour& colour) noexcept {
    const std::array<double, 3> linear{std::exp(colour[0]), 1.0, std::exp(colour[1])};
    const double y =
        luminance_red * linear[0] + luminance_green * linear[1] + luminance_blue * linear[2];
    return {linear[0] / y, linear[1] / y, linear[2] / y};
}

// --- Target colours ------------------------------------------------------------------------------

TargetColours::TargetColours(const CameraResponse& target, const Curve& white)
    : spectra_(gaia_xp_wavelengths(), channel_list(target), target.sensor, target.detector),
      bodies_(channel_list(target), target.sensor, target.detector, {},
              gaia_xp_wavelengths().front(), gaia_xp_wavelengths().back()) {
    for (std::size_t c = 0; c < 3; ++c) {
        white_[c] = synthetic_signal(white, target.channels[c], target.sensor, target.detector,
                                     spectra_.grid().front(), spectra_.grid().back());
        if (!(white_[c] > 0.0)) {
            throw CurveError("the white reference gives no signal in the channel '" +
                             target.channels[c].name + "'");
        }
    }
}

LogColour TargetColours::spectrum(std::span<const double> fluxes) const {
    const std::vector<double> s = spectra_.signals(fluxes);
    return log_colour(s[0] / white_[0], s[1] / white_[1], s[2] / white_[2]);
}

LogColour TargetColours::black_body(double temperature) const {
    const std::vector<double> s = bodies_.signals(temperature);
    return log_colour(s[0] / white_[0], s[1] / white_[1], s[2] / white_[2]);
}

// --- The image's channels ------------------------------------------------------------------------

ChannelTemperature::ChannelTemperature(const CameraResponse& channels)
    : channels_(channels),
      spectra_(gaia_xp_wavelengths(), channel_list(channels), channels.sensor, channels.detector),
      bodies_(channel_list(channels), channels.sensor, channels.detector, {},
              gaia_xp_wavelengths().front(), gaia_xp_wavelengths().back()) {
    constexpr std::size_t points = 600;
    const double low = std::log(coolest);
    const double high = std::log(hottest);
    for (std::size_t k = 0; k < points; ++k) {
        const double t = low + (high - low) * static_cast<double>(k) / (points - 1.0);
        log_temperatures_.push_back(t);
        colours_.push_back(colour(std::exp(t)));
    }
    for (std::size_t i = 0; i < 2; ++i) {
        double least = std::numeric_limits<double>::infinity();
        double most = -least;
        for (const LogColour& c : colours_) {
            least = std::min(least, c[i]);
            most = std::max(most, c[i]);
        }
        informative_[i] = std::isfinite(least) && std::isfinite(most) && most - least > 1e-6;
    }
}

LogColour ChannelTemperature::colour(double temperature) const {
    const std::vector<double> s = bodies_.signals(temperature);
    return log_colour(s[0], s[1], s[2]);
}

LogColour ChannelTemperature::spectrum(std::span<const double> fluxes) const {
    const std::vector<double> s = spectra_.signals(fluxes);
    return log_colour(s[0], s[1], s[2]);
}

LogColour ChannelTemperature::white(const Curve& white_reference) const {
    std::array<double, 3> s{};
    for (std::size_t c = 0; c < 3; ++c) {
        s[c] =
            synthetic_signal(white_reference, channels_.channels[c], channels_.sensor,
                             channels_.detector, spectra_.grid().front(), spectra_.grid().back());
    }
    return log_colour(s[0], s[1], s[2]);
}

std::optional<double> ChannelTemperature::fit(const LogColour& measured,
                                              const LogColour& variance) const {
    std::array<double, 2> weight{};
    bool any = false;
    for (std::size_t i = 0; i < 2; ++i) {
        if (informative_[i] && std::isfinite(measured[i]) && std::isfinite(variance[i]) &&
            variance[i] >= 0.0) {
            weight[i] = 1.0 / std::max(variance[i], 1e-8);
            any = true;
        }
    }
    if (!any) {
        return std::nullopt;
    }
    const auto misfit = [&](const LogColour& c) {
        double sum = 0.0;
        for (std::size_t i = 0; i < 2; ++i) {
            if (weight[i] > 0.0) {
                const double d = measured[i] - c[i];
                sum += weight[i] * d * d;
            }
        }
        return sum;
    };
    std::size_t best = 0;
    double least = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < colours_.size(); ++k) {
        const double m = misfit(colours_[k]);
        if (m < least) {
            least = m;
            best = k;
        }
    }
    // Golden-section search between the neighbours of the best point of the grid.
    double low = log_temperatures_[best == 0 ? 0 : best - 1];
    double high = log_temperatures_[std::min(best + 1, log_temperatures_.size() - 1)];
    const double ratio = (std::sqrt(5.0) - 1.0) / 2.0;
    const auto at = [&](double t) { return misfit(colour(std::exp(t))); };
    double left = high - ratio * (high - low);
    double right = low + ratio * (high - low);
    double left_value = at(left);
    double right_value = at(right);
    for (int step = 0; step < 60 && high - low > 1e-10; ++step) {
        if (left_value <= right_value) {
            high = right;
            right = left;
            right_value = left_value;
            left = high - ratio * (high - low);
            left_value = at(left);
        } else {
            low = left;
            left = right;
            left_value = right_value;
            right = low + ratio * (high - low);
            right_value = at(right);
        }
    }
    return std::exp(0.5 * (low + high));
}

// --- Photometry ----------------------------------------------------------------------------------

ChannelFluxes measure_channels(const Image& image, double x, double y, const ApertureRadii& radii,
                               double clip) {
    ChannelFluxes result;
    const auto width = static_cast<long long>(image.width());
    const auto height = static_cast<long long>(image.height());
    const std::size_t channels = std::min<std::size_t>(image.channels(), 3);
    const auto first = [](double from) { return static_cast<long long>(std::floor(from)); };
    const long long x0 = std::max(0LL, first(x - radii.outer));
    const long long x1 = std::min(width - 1, first(x + radii.outer));
    const long long y0 = std::max(0LL, first(y - radii.outer));
    const long long y1 = std::min(height - 1, first(y + radii.outer));
    // The light is measured only where the aperture lies inside the image.
    bool whole = x - radii.aperture >= 0.0 && y - radii.aperture >= 0.0 &&
                 x + radii.aperture <= static_cast<double>(width) &&
                 y + radii.aperture <= static_cast<double>(height);
    std::array<double, 3> sum{};
    std::size_t inside = 0;
    std::array<double, 6> aperture_terms{};
    std::array<std::vector<RingPixel>, 3> ring;
    const double aperture = radii.aperture * radii.aperture;
    const double inner = radii.inner * radii.inner;
    const double outer = radii.outer * radii.outer;
    for (long long row = y0; row <= y1; ++row) {
        const double dy = static_cast<double>(row) + 0.5 - y;
        for (long long column = x0; column <= x1; ++column) {
            const double dx = static_cast<double>(column) + 0.5 - x;
            const double d = dx * dx + dy * dy;
            const bool in_aperture = d <= aperture;
            const bool in_ring = d >= inner && d <= outer;
            if (!in_aperture && !in_ring) {
                continue;
            }
            const auto at = static_cast<std::size_t>(row * width + column);
            std::array<double, 3> value{};
            bool finite = true;
            bool below_clip = true;
            for (std::size_t c = 0; c < channels; ++c) {
                value[c] = image.plane(c)[at];
                finite = finite && std::isfinite(value[c]);
                below_clip = below_clip && (clip <= 0.0 || value[c] < clip);
            }
            if (!finite) {
                whole = whole && !in_aperture;
                continue;
            }
            if (!below_clip) {
                continue;
            }
            if (in_aperture) {
                for (std::size_t c = 0; c < channels; ++c) {
                    sum[c] += value[c];
                }
                const std::array<double, 6> terms = surface_terms(dx, dy);
                for (std::size_t k = 0; k < 6; ++k) {
                    aperture_terms[k] += terms[k];
                }
                ++inside;
            } else {
                for (std::size_t c = 0; c < channels; ++c) {
                    ring[c].push_back(RingPixel{.dx = dx, .dy = dy, .value = value[c]});
                }
            }
        }
    }
    if (ring[0].size() < 8) {
        return result;
    }
    const double n = static_cast<double>(inside);
    for (std::size_t c = 0; c < channels; ++c) {
        const FittedSurface fitted = clipped_surface(ring[c]);
        result.background[c] = fitted.surface;
        result.noise[c] = fitted.noise;
        double under = 0.0;
        for (std::size_t k = 0; k < 6; ++k) {
            under += fitted.surface.terms[k] * aperture_terms[k];
        }
        result.flux[c] = sum[c] - under;
        // The noise of the aperture's pixels and that of the background under them.
        result.variance[c] =
            fitted.noise * fitted.noise * (n + fitted.variance_of_sum(aperture_terms));
    }
    result.has_background = true;
    result.measured = whole && inside > 0;
    return result;
}

// --- The recolouring -----------------------------------------------------------------------------

std::size_t recolour_stars(Image& image, std::span<const RecolourStar> stars,
                           const RecolourOptions& options, const ExecutionContext& context) {
    if (image.channels() != 3 || image.empty()) {
        return 0;
    }
    const auto width = static_cast<long long>(image.width());
    const auto height = static_cast<long long>(image.height());
    std::vector<Footprint> footprints;
    footprints.reserve(stars.size());
    for (const RecolourStar& star : stars) {
        if (!(star.amplitude > 0.0) || !std::isfinite(star.x) || !std::isfinite(star.y) ||
            !(star.sigma_long > 0.0) || !(star.sigma_short > 0.0)) {
            continue;
        }
        // The footprint ends where the profile falls to the threshold, or to a thousandth of its
        // height where that is more: in an image without noise (a synthetic one), and for a star of
        // more than a thousand times the threshold.
        const double threshold = std::max(options.threshold, 1e-3 * star.amplitude);
        if (!(star.amplitude > 1.5 * threshold)) {
            continue;
        }
        Footprint f;
        f.x = star.x;
        f.y = star.y;
        f.amplitude = star.amplitude;
        f.background = star.background;
        f.widening = options.reach * options.reach;
        const double long_axis = options.reach * star.sigma_long;
        const double short_axis = options.reach * star.sigma_short;
        const double cos_a = std::cos(star.angle);
        const double sin_a = std::sin(star.angle);
        const double l2 = 1.0 / (long_axis * long_axis);
        const double s2 = 1.0 / (short_axis * short_axis);
        f.a = cos_a * cos_a * l2 + sin_a * sin_a * s2;
        f.b = cos_a * sin_a * (l2 - s2);
        f.c = sin_a * sin_a * l2 + cos_a * cos_a * s2;
        f.edge = 2.0 * std::log(star.amplitude / threshold);
        f.edge_radius = std::sqrt(f.edge);
        const double half_x = f.edge_radius * std::hypot(long_axis * cos_a, short_axis * sin_a);
        const double half_y = f.edge_radius * std::hypot(long_axis * sin_a, short_axis * cos_a);
        f.first_column = std::max(0LL, static_cast<long long>(std::floor(f.x - half_x)));
        f.last_column = std::min(width - 1, static_cast<long long>(std::floor(f.x + half_x)));
        f.first_row = std::max(0LL, static_cast<long long>(std::floor(f.y - half_y)));
        f.last_row = std::min(height - 1, static_cast<long long>(std::floor(f.y + half_y)));
        if (f.first_column > f.last_column || f.first_row > f.last_row) {
            continue;
        }
        if (star.colour) {
            std::array<double, 3> colour = *star.colour;
            for (double& value : colour) {
                value = 1.0 + options.saturation * (value - 1.0);
            }
            f.colour = colour;
        }
        footprints.push_back(f);
    }
    if (footprints.empty()) {
        return 0;
    }
    // The footprints that reach into each band of rows, in their order.
    const std::size_t bands = (image.height() + band_rows - 1) / band_rows;
    std::vector<std::vector<std::size_t>> in_band(bands);
    for (std::size_t k = 0; k < footprints.size(); ++k) {
        const auto first = static_cast<std::size_t>(footprints[k].first_row) / band_rows;
        const auto last = static_cast<std::size_t>(footprints[k].last_row) / band_rows;
        for (std::size_t band = first; band <= last; ++band) {
            in_band[band].push_back(k);
        }
    }

    const Image original = image;
    const std::array<std::span<const float>, 3> in{original.plane(0), original.plane(1),
                                                   original.plane(2)};
    const std::array<std::span<float>, 3> out{image.plane(0), image.plane(1), image.plane(2)};
    std::vector<std::size_t> changed(image.height(), 0);
    const auto columns = static_cast<std::size_t>(width);
    parallel_for(image.height(), 4, context, [&](std::size_t begin, std::size_t end) {
        // Per pixel of a row: the sum of the fitted profiles, of the profiles times the
        // backgrounds and times the target colours, the profiles of stars left as they are, the
        // sum of the widened profiles (the most light that counts as the stars'), and the fade.
        // The fitted profiles share a pixel among stars, so that a bright star's widened halo
        // does not take over a faint neighbour.
        std::vector<double> total(columns);
        std::vector<double> cap(columns);
        std::vector<std::array<double, 3>> background(columns);
        std::vector<std::array<double, 3>> target(columns);
        std::vector<double> kept(columns);
        std::vector<double> fade(columns);
        for (std::size_t row = begin; row < end; ++row) {
            std::fill(total.begin(), total.end(), 0.0);
            std::fill(cap.begin(), cap.end(), 0.0);
            std::fill(background.begin(), background.end(), std::array<double, 3>{});
            std::fill(target.begin(), target.end(), std::array<double, 3>{});
            std::fill(kept.begin(), kept.end(), 0.0);
            std::fill(fade.begin(), fade.end(), 0.0);
            bool any = false;
            const auto r = static_cast<long long>(row);
            const double dy_base = static_cast<double>(row) + 0.5;
            for (const std::size_t k : in_band[row / band_rows]) {
                const Footprint& f = footprints[k];
                if (r < f.first_row || r > f.last_row) {
                    continue;
                }
                const double dy = dy_base - f.y;
                for (long long column = f.first_column; column <= f.last_column; ++column) {
                    const double dx = static_cast<double>(column) + 0.5 - f.x;
                    const double q = f.a * dx * dx + 2.0 * f.b * dx * dy + f.c * dy * dy;
                    if (q >= f.edge) {
                        continue;
                    }
                    const double m = f.amplitude * std::exp(-0.5 * f.widening * q);
                    const double w =
                        std::min(1.0, (f.edge_radius - std::sqrt(q)) / (f.edge_radius / 3.0));
                    const auto i = static_cast<std::size_t>(column);
                    total[i] += m;
                    cap[i] += f.amplitude * std::exp(-0.5 * q);
                    for (std::size_t c = 0; c < 3; ++c) {
                        background[i][c] += m * f.background[c].at(dx, dy);
                    }
                    if (f.colour) {
                        for (std::size_t c = 0; c < 3; ++c) {
                            target[i][c] += m * (*f.colour)[c];
                        }
                    } else {
                        kept[i] += m;
                    }
                    fade[i] = std::max(fade[i], w);
                    any = true;
                }
            }
            if (!any) {
                continue;
            }
            std::size_t count = 0;
            for (std::size_t i = 0; i < columns; ++i) {
                if (!(fade[i] > 0.0) || !(total[i] > 0.0)) {
                    continue;
                }
                const std::size_t at = row * columns + i;
                const std::array<double, 3> sample{in[0][at], in[1][at], in[2][at]};
                if (!std::isfinite(sample[0]) || !std::isfinite(sample[1]) ||
                    !std::isfinite(sample[2])) {
                    continue;
                }
                std::array<double, 3> excess{};
                for (std::size_t c = 0; c < 3; ++c) {
                    excess[c] = sample[c] - background[i][c] / total[i];
                }
                const double excess_y = luminance_red * excess[0] + luminance_green * excess[1] +
                                        luminance_blue * excess[2];
                if (!(excess_y > 0.0)) {
                    continue;
                }
                const double star_y = std::min(excess_y, cap[i]);
                const double strength = options.strength * fade[i];
                std::array<double, 3> result{};
                for (std::size_t c = 0; c < 3; ++c) {
                    const double own = excess[c] / excess_y;
                    const double wanted = (target[i][c] + kept[i] * own) / total[i];
                    result[c] = sample[c] + star_y * strength * (wanted - own);
                }
                const double y = luminance_red * sample[0] + luminance_green * sample[1] +
                                 luminance_blue * sample[2];
                move_into_range(result, y, std::min({0.0, sample[0], sample[1], sample[2]}),
                                std::max({1.0, sample[0], sample[1], sample[2]}));
                bool differs = false;
                for (std::size_t c = 0; c < 3; ++c) {
                    const auto value = static_cast<float>(result[c]);
                    differs = differs || value != in[c][at];
                    out[c][at] = value;
                }
                count += differs ? 1U : 0U;
            }
            changed[row] = count;
        }
    });
    std::size_t sum = 0;
    for (const std::size_t count : changed) {
        sum += count;
    }
    return sum;
}

} // namespace starbench::detail
