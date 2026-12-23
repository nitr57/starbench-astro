// SPDX-License-Identifier: GPL-3.0-or-later

// What the stars of an image tell (starbench/star_field.h).
//
// The surface of FWHM over the field and the pattern of the elongations are fitted by
// iteratively reweighted least squares with Tukey's biweight (P. W. Holland and R. E. Welsch,
// "Robust regression using iteratively reweighted least-squares", Communications in Statistics -
// Theory and Methods 6 (1977), 813-827; the tuning constant 4.685 gives 95 % efficiency for
// normal errors), with the scale 1.4826 x the median absolute residual. The standard errors are
// those of the last weighted fit, s^2 (X^T W X)^-1.
//
// The decomposition of the field follows the published descriptions of inspection tools for
// sensor tilt, which compare the FWHM of the corners (Siril's "tilt" command takes the spread of
// the four quadrants and the outer ring against the centre, src/algos/ccd-inspector.c,
// GPL-3.0-or-later, https://gitlab.com/free-astro/siril; its documentation takes the difference
// between the FWHM of the best and the worst corner as the tilt, and one above 10 % of the FWHM
// as a problem: Free-Astro Team, Siril 1.4.4 documentation, "Image
// Inspectors", section "Tilt" (2025), https://siril.readthedocs.io/en/stable/Image-inspection.html;
// Starbench calls a share above 10 % slight and one above 20 % strong, field_slight_share and
// field_strong_share), extended to a fitted surface so that the direction of the tilt, the
// curvature and a difference of two opposite sides come apart. The elongation of each star is the
// ellipticity (a^2 - b^2) / (a^2 + b^2) of its axes with twice its angle, as weak lensing
// measures shapes (R. D. Blandford et al., Monthly Notices of the Royal Astronomical Society 251
// (1991), 600-627; G. M. Bernstein and M. Jarvis, Astronomical Journal 123 (2002), 583-618): the
// vectors of randomly oriented noise average out, a shared direction or one that follows the
// radius stays. The split into a part all stars share and a part along the radius that grows with
// r^2 is as in the analysis of the focal plane of Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
// https://github.com/setiastro/setiastrosuitepro, image_peeker_pro.py). The fits differ: there a
// weighted mean and separate lines, here one robust fit of all terms. No code of either is used.

#include <starbench/star_field.h>

#include <starbench/world_coordinates.h>

#include "process/credits.h"
#include "stars/linear_solve.h"
#include "stars/star_fit.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <locale>
#include <numbers>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

const double nan = std::numeric_limits<double>::quiet_NaN();

/// The least signal to noise ratio of a star used, as for the medians of measure_stars.
constexpr double least_snr = detail::least_field_snr;
/// A poor fit (stars/star_fit.h).
using detail::excess_residual;
/// MAD to the standard deviation of normally distributed values.
constexpr double mad_factor = 1.4826;
/// Tukey's biweight constant.
constexpr double biweight_constant = 4.685;
constexpr int robust_rounds = 30;
/// What the evaluation needs: stars, and stars in enough zones of a 3 x 3 grid.
constexpr std::size_t fewest_field_stars = 20;
constexpr std::size_t fewest_zone_stars = 3;
constexpr std::size_t fewest_zones = 7;
/// Standard errors a finding must stand above.
constexpr double significance = 3.0;
/// The nearest stars a map value is the median of.
constexpr std::size_t fewest_neighbours = 9;
constexpr std::size_t most_neighbours = 60;

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return nan;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

/// The absolute deviations of values from their median.
std::vector<double> absolute_deviations(std::vector<double> values) {
    const double median = median_of(values);
    for (double& value : values) {
        value = std::abs(value - median);
    }
    return values;
}

StarSpread spread_of(const std::vector<double>& values) {
    StarSpread spread;
    spread.count = values.size();
    if (values.empty()) {
        spread.median = spread.mean = spread.deviation = spread.minimum = spread.maximum = nan;
        return spread;
    }
    spread.median = median_of(values);
    double sum = 0.0;
    std::vector<double> deviations;
    deviations.reserve(values.size());
    for (const double value : values) {
        sum += value;
        deviations.push_back(std::abs(value - spread.median));
    }
    spread.mean = sum / static_cast<double>(values.size());
    spread.deviation = mad_factor * median_of(std::move(deviations));
    const auto [low, high] = std::minmax_element(values.begin(), values.end());
    spread.minimum = *low;
    spread.maximum = *high;
    return spread;
}

/// For each star of the measurement, whether it counts for the figures of the field: used, and
/// none of the extra stars (MeasuredStar::extra) unless no star of the sample is used. The
/// summary, the zones, the maps and the evaluation take these stars alike.
std::vector<bool> field_stars(const StarMeasurement& measurement, std::span<const StarUse> uses) {
    const std::size_t count = std::min(measurement.stars.size(), uses.size());
    bool sample_used = false;
    for (std::size_t i = 0; i < count && !sample_used; ++i) {
        sample_used = uses[i] == StarUse::used && !measurement.stars[i].extra;
    }
    std::vector<bool> counted(count, false);
    for (std::size_t i = 0; i < count; ++i) {
        counted[i] = uses[i] == StarUse::used && (!measurement.stars[i].extra || !sample_used);
    }
    return counted;
}

// --- Robust linear fits ----------------------------------------------------------------------

/// One observation: its row of the design matrix, its value and the star it belongs to (the
/// observations of a star share one weight).
template <std::size_t N> struct Observation {
    std::array<double, N> row{};
    double value = 0.0;
    std::size_t star = 0;
};

template <std::size_t N> struct RobustFit {
    std::array<double, N> coefficients{};
    std::array<double, N * N> covariance{};
    /// 1.4826 x the median of the stars' absolute residuals.
    double scale = 0.0;
    bool ok = false;
};

template <std::size_t N>
std::optional<std::array<double, N>> weighted_solve(const std::vector<Observation<N>>& data,
                                                    std::span<const double> weights,
                                                    std::array<double, N * N>& normal) {
    normal.fill(0.0);
    std::array<double, N> right{};
    for (const Observation<N>& observation : data) {
        const double w = weights[observation.star];
        if (w <= 0.0) {
            continue;
        }
        for (std::size_t r = 0; r < N; ++r) {
            right[r] += w * observation.row[r] * observation.value;
            for (std::size_t c = 0; c < N; ++c) {
                normal[r * N + c] += w * observation.row[r] * observation.row[c];
            }
        }
    }
    if (!detail::solve_linear<N>(normal, right)) {
        return std::nullopt;
    }
    return right;
}

/// The residual of each star: the root mean square of the residuals of its observations.
template <std::size_t N>
std::vector<double> star_residuals(const std::vector<Observation<N>>& data,
                                   const std::array<double, N>& coefficients, std::size_t stars) {
    std::vector<double> squares(stars, 0.0);
    std::vector<double> counts(stars, 0.0);
    for (const Observation<N>& observation : data) {
        double model = 0.0;
        for (std::size_t k = 0; k < N; ++k) {
            model += observation.row[k] * coefficients[k];
        }
        const double residual = observation.value - model;
        squares[observation.star] += residual * residual;
        counts[observation.star] += 1.0;
    }
    for (std::size_t s = 0; s < stars; ++s) {
        squares[s] = counts[s] > 0.0 ? std::sqrt(squares[s] / counts[s]) : 0.0;
    }
    return squares;
}

template <std::size_t N>
RobustFit<N> robust_fit(const std::vector<Observation<N>>& data, std::span<double> weights) {
    RobustFit<N> fit;
    const std::size_t stars = weights.size();
    std::fill(weights.begin(), weights.end(), 1.0);
    std::array<double, N * N> normal{};
    std::optional<std::array<double, N>> solution = weighted_solve(data, weights, normal);
    if (!solution) {
        return fit;
    }
    double scale = 0.0;
    for (int round = 0; round < robust_rounds; ++round) {
        const std::vector<double> residuals = star_residuals(data, *solution, stars);
        scale = mad_factor * median_of(residuals);
        if (!(scale > 0.0)) {
            break;
        }
        for (std::size_t s = 0; s < stars; ++s) {
            const double u = residuals[s] / (biweight_constant * scale);
            weights[s] = std::abs(u) < 1.0 ? (1.0 - u * u) * (1.0 - u * u) : 0.0;
        }
        const std::array<double, N> previous = *solution;
        solution = weighted_solve(data, weights, normal);
        if (!solution) {
            return fit;
        }
        double change = 0.0;
        double size = 0.0;
        for (std::size_t k = 0; k < N; ++k) {
            change = std::max(change, std::abs((*solution)[k] - previous[k]));
            size = std::max(size, std::abs((*solution)[k]));
        }
        if (change <= 1e-10 * std::max(size, 1e-300)) {
            break;
        }
    }
    // The covariance s^2 (X^T W X)^-1, one column at a time.
    const std::vector<double> residuals = star_residuals(data, *solution, stars);
    scale = mad_factor * median_of(residuals);
    for (std::size_t c = 0; c < N; ++c) {
        std::array<double, N> unit{};
        unit[c] = 1.0;
        if (!detail::solve_linear<N>(normal, unit)) {
            return fit;
        }
        for (std::size_t r = 0; r < N; ++r) {
            fit.covariance[r * N + c] = scale * scale * unit[r];
        }
    }
    fit.coefficients = *solution;
    fit.scale = scale;
    fit.ok = true;
    return fit;
}

// --- Words -----------------------------------------------------------------------------------

std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

std::string percent(double share) { return fixed(100.0 * share, 0) + " %"; }

/// The side of the image a direction points to (degrees from the x axis towards y, downwards).
std::string side_words(double degrees) {
    static const std::array<const char*, 8> sides{
        "the right", "the bottom right", "the bottom", "the bottom left",
        "the left",  "the top left",     "the top",    "the top right"};
    double turned = std::fmod(degrees + 22.5, 360.0);
    if (turned < 0.0) {
        turned += 360.0;
    }
    return sides[static_cast<std::size_t>(turned / 45.0) % 8];
}

/// An axis (degrees, modulo 180) in words.
std::string axis_words(double degrees) {
    static const std::array<const char*, 4> axes{"left and right", "top left and bottom right",
                                                 "top and bottom", "top right and bottom left"};
    double turned = std::fmod(degrees + 22.5, 180.0);
    if (turned < 0.0) {
        turned += 180.0;
    }
    return axes[static_cast<std::size_t>(turned / 45.0) % 4];
}

std::string elongation_axis_words(double degrees) {
    static const std::array<const char*, 4> axes{"horizontally", "from top left to bottom right",
                                                 "vertically", "from bottom left to top right"};
    double turned = std::fmod(degrees + 22.5, 180.0);
    if (turned < 0.0) {
        turned += 180.0;
    }
    return axes[static_cast<std::size_t>(turned / 45.0) % 4];
}

/// The angle of an axis from -90 to 90 degrees.
double axis_degrees(double radians2) {
    double degrees = 0.5 * radians2 * 180.0 / std::numbers::pi;
    if (degrees > 90.0) {
        degrees -= 180.0;
    } else if (degrees <= -90.0) {
        degrees += 180.0;
    }
    return degrees;
}

std::string verdict_of(const StarFieldEvaluation& evaluation) {
    if (!evaluation.judged) {
        return evaluation.problem;
    }
    std::vector<std::string> sentences;
    const std::string px = " px";
    const auto& corners = evaluation.corner_fwhm;
    for (const FieldFinding& finding : evaluation.findings) {
        const std::string strength = finding.strength == FindingStrength::strong ? "" : "slight ";
        switch (finding.kind) {
        case FieldFindingKind::tilt:
            sentences.push_back(
                "A " + strength + "tilt: the stars grow towards " + side_words(finding.direction) +
                ", by " + fixed(finding.size, 2) + px + " (" + percent(finding.share) +
                " of the median FWHM) from the best to the worst " +
                "corner; fitted FWHM top left " + fixed(corners[0], 2) + ", top right " +
                fixed(corners[1], 2) + ", bottom left " + fixed(corners[2], 2) + ", bottom right " +
                fixed(corners[3], 2) + px +
                ". A sensor tilted against the focal plane, or a focuser or adapter that sags, "
                "makes one side worse.");
            break;
        case FieldFindingKind::curvature:
            if (finding.size > 0.0) {
                sentences.push_back(
                    "The stars grow from the centre to the corners by " + fixed(finding.size, 2) +
                    px + " (" + percent(finding.share) + "; " + fixed(evaluation.centre_fwhm, 2) +
                    " px in the centre): " + strength +
                    "field curvature, or a flattener whose spacing does not suit the optics.");
            } else {
                sentences.push_back("The stars are smaller in the corners than in the centre by " +
                                    fixed(-finding.size, 2) + px + " (" + percent(finding.share) +
                                    "): the focus lies in the outer field, as with " + strength +
                                    "field curvature focused for the edges.");
            }
            break;
        case FieldFindingKind::two_sides:
            sentences.push_back(
                "The stars are larger at " + axis_words(finding.direction) +
                " than on the other two sides, by " + fixed(finding.size, 2) + px + " (" +
                percent(finding.share) + "): a " + strength +
                "tilt with the best focus in the middle of the field, astigmatism, or optics held "
                "under strain.");
            break;
        case FieldFindingKind::shared_elongation:
            sentences.push_back("Every star is elongated " +
                                elongation_axis_words(finding.direction) + " (eccentricity " +
                                fixed(finding.size, 2) + ", " + fixed(finding.direction, 0) +
                                " degrees): tracking, guiding, wind or flexure during the "
                                "exposure rather than the optics.");
            break;
        case FieldFindingKind::radial_elongation:
        case FieldFindingKind::tangential_elongation:
            sentences.push_back(
                std::string("Stars away from the centre are elongated ") +
                (finding.kind == FieldFindingKind::radial_elongation
                     ? "towards the centre"
                     : "across the direction to the centre") +
                " (eccentricity " + fixed(finding.size, 2) +
                " in the corners): the spacing between a flattener or coma corrector and the "
                "sensor is likely wrong, or the optics show coma or astigmatism off the axis.");
            break;
        }
    }
    if (sentences.empty()) {
        sentences.push_back("Nothing notable: FWHM differs by less than " +
                            percent(field_slight_share) + " across the field (centre " +
                            fixed(evaluation.centre_fwhm, 2) + " px, corners " +
                            fixed(*std::min_element(corners.begin(), corners.end()), 2) + " to " +
                            fixed(*std::max_element(corners.begin(), corners.end()), 2) +
                            " px), and the stars show no shared or radial elongation.");
    }
    std::string text;
    for (const std::string& sentence : sentences) {
        text += (text.empty() ? "" : " ") + sentence;
    }
    return text;
}

double ellipticity_of_eccentricity(double eccentricity) {
    const double square = eccentricity * eccentricity;
    return square / (2.0 - square);
}

} // namespace

double eccentricity_of_ellipticity(double ellipticity) noexcept {
    const double e = std::abs(ellipticity);
    return std::sqrt(2.0 * e / (1.0 + e));
}

// --- Summary ---------------------------------------------------------------------------------

StarFieldSummary summarise_star_field(const StarMeasurement& measurement) {
    StarFieldSummary summary;
    const std::vector<MeasuredStar>& stars = measurement.stars;
    summary.fitted = stars.size();
    summary.rejected = measurement.rejected;
    summary.found = stars.size() + measurement.rejected;
    summary.background = measurement.background;
    summary.noise = measurement.noise;
    summary.uses.assign(stars.size(), StarUse::used);
    // The figures and the median of the residuals are those of the sample where the stars are a
    // sample with extra ones besides (MeasuredStar::extra), unless none of the sample is left
    // (the median: detail::poor_fit_limit, of the stars used before the poor fits are taken out).
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const MeasuredStar& star = stars[i];
        StarUse& use = summary.uses[i];
        if (star.saturated) {
            use = StarUse::saturated;
        } else if (!(star.signal_to_noise >= least_snr)) {
            use = StarUse::faint;
        } else if (star.crowded) {
            use = StarUse::crowded;
        } else if (star.edge) {
            use = StarUse::edge;
        }
    }
    const double limit = detail::poor_fit_limit(stars);
    std::vector<double> fwhm;
    std::vector<double> major;
    std::vector<double> eccentricity;
    std::vector<double> ratio;
    std::vector<double> hfd;
    std::vector<double> beta;
    std::vector<double> residual;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const MeasuredStar& star = stars[i];
        StarUse& use = summary.uses[i];
        if (use == StarUse::used && excess_residual(star) > limit) {
            use = StarUse::poor_fit;
        }
        switch (use) {
        case StarUse::used:
            ++summary.used;
            break;
        case StarUse::saturated:
            ++summary.saturated;
            break;
        case StarUse::faint:
            ++summary.faint;
            break;
        case StarUse::crowded:
            ++summary.crowded;
            break;
        case StarUse::edge:
            ++summary.edge;
            break;
        case StarUse::poor_fit:
            ++summary.poor_fit;
            break;
        }
    }
    const std::vector<bool> counted = field_stars(measurement, summary.uses);
    for (std::size_t i = 0; i < stars.size(); ++i) {
        if (!counted[i]) {
            continue;
        }
        const MeasuredStar& star = stars[i];
        fwhm.push_back(star.fwhm);
        major.push_back(star.fwhm_major);
        eccentricity.push_back(star.eccentricity);
        ratio.push_back(star.fwhm_major > 0.0 ? star.fwhm_minor / star.fwhm_major : nan);
        hfd.push_back(star.hfd);
        if (star.beta > 0.0) {
            beta.push_back(star.beta);
        }
        residual.push_back(star.residual);
    }
    summary.fwhm = spread_of(fwhm);
    summary.fwhm_major = spread_of(major);
    summary.eccentricity = spread_of(eccentricity);
    summary.axis_ratio = spread_of(ratio);
    summary.hfd = spread_of(hfd);
    summary.beta = spread_of(beta);
    summary.residual = spread_of(residual);
    return summary;
}

double frame_star_weight(const StarMeasurement& measurement, const StarFieldSummary& summary) {
    constexpr std::size_t brightest = 20;
    std::vector<double> fluxes;
    // The stars are sorted brightest first.
    for (std::size_t i = 0;
         i < measurement.stars.size() && i < summary.uses.size() && fluxes.size() < brightest;
         ++i) {
        if (summary.uses[i] == StarUse::used) {
            fluxes.push_back(measurement.stars[i].flux);
        }
    }
    const double signal = median_of(std::move(fluxes));
    const double width = summary.fwhm.median;
    if (!(measurement.noise > 0.0) || !std::isfinite(signal) || !(width > 0.0)) {
        return nan;
    }
    const double ratio = signal / (measurement.noise * width);
    return ratio * ratio;
}

// --- Zones and maps --------------------------------------------------------------------------

std::vector<FieldZone> grid_zones(std::size_t width, std::size_t height, std::size_t grid) {
    std::vector<FieldZone> zones;
    if (grid == 0) {
        return zones;
    }
    const double w = static_cast<double>(width) / static_cast<double>(grid);
    const double h = static_cast<double>(height) / static_cast<double>(grid);
    for (std::size_t row = 0; row < grid; ++row) {
        for (std::size_t column = 0; column < grid; ++column) {
            zones.push_back({static_cast<double>(column) * w, static_cast<double>(row) * h, w, h});
        }
    }
    return zones;
}

std::vector<FieldZone> mosaic_crops(std::size_t width, std::size_t height, std::size_t grid,
                                    std::size_t crop_size) {
    std::vector<FieldZone> crops;
    if (grid < 2 || width == 0 || height == 0) {
        return crops;
    }
    const std::size_t size = std::min({crop_size, width, height});
    for (std::size_t row = 0; row < grid; ++row) {
        const std::size_t top = (height - size) * row / (grid - 1);
        for (std::size_t column = 0; column < grid; ++column) {
            const std::size_t left = (width - size) * column / (grid - 1);
            crops.push_back({static_cast<double>(left), static_cast<double>(top),
                             static_cast<double>(size), static_cast<double>(size)});
        }
    }
    return crops;
}

std::vector<ZoneFigures> zone_figures(const StarMeasurement& measurement,
                                      std::span<const StarUse> uses,
                                      std::span<const FieldZone> zones) {
    std::vector<ZoneFigures> figures;
    const std::vector<bool> counted = field_stars(measurement, uses);
    for (const FieldZone& zone : zones) {
        std::vector<double> fwhm;
        std::vector<double> eccentricity;
        std::vector<double> hfd;
        for (std::size_t i = 0; i < counted.size(); ++i) {
            const MeasuredStar& star = measurement.stars[i];
            if (!counted[i] || star.x < zone.left || star.x >= zone.left + zone.width ||
                star.y < zone.top || star.y >= zone.top + zone.height) {
                continue;
            }
            fwhm.push_back(star.fwhm);
            eccentricity.push_back(star.eccentricity);
            hfd.push_back(star.hfd);
        }
        figures.push_back(
            {zone, fwhm.size(), median_of(fwhm), median_of(eccentricity), median_of(hfd)});
    }
    return figures;
}

double FieldMap::value_at(double x, double y, std::size_t width, std::size_t height) const {
    if (columns == 0 || rows == 0 || values.size() != columns * rows) {
        return nan;
    }
    // Cell centres lie at (column + 0.5) x the cell size.
    const double fx =
        std::clamp(x / static_cast<double>(width) * static_cast<double>(columns) - 0.5, 0.0,
                   static_cast<double>(columns - 1));
    const double fy = std::clamp(y / static_cast<double>(height) * static_cast<double>(rows) - 0.5,
                                 0.0, static_cast<double>(rows - 1));
    const auto c0 = static_cast<std::size_t>(fx);
    const auto r0 = static_cast<std::size_t>(fy);
    const std::size_t c1 = std::min(c0 + 1, columns - 1);
    const std::size_t r1 = std::min(r0 + 1, rows - 1);
    const double tx = fx - static_cast<double>(c0);
    const double ty = fy - static_cast<double>(r0);
    const auto at = [&](std::size_t c, std::size_t r) { return values[r * columns + c]; };
    return (1.0 - ty) * ((1.0 - tx) * at(c0, r0) + tx * at(c1, r0)) +
           ty * ((1.0 - tx) * at(c0, r1) + tx * at(c1, r1));
}

FieldMap field_map(const StarMeasurement& measurement, std::span<const StarUse> uses,
                   FieldQuantity quantity, std::size_t cells) {
    FieldMap map;
    std::vector<std::array<double, 3>> points;
    const std::vector<bool> counted = field_stars(measurement, uses);
    for (std::size_t i = 0; i < counted.size(); ++i) {
        if (!counted[i]) {
            continue;
        }
        const MeasuredStar& star = measurement.stars[i];
        points.push_back(
            {star.x, star.y, quantity == FieldQuantity::fwhm ? star.fwhm : star.eccentricity});
    }
    if (points.size() < 5 || measurement.width == 0 || measurement.height == 0) {
        map.minimum = map.maximum = map.scatter = nan;
        return map;
    }
    cells = std::clamp<std::size_t>(cells, 2, 64);
    const auto width = static_cast<double>(measurement.width);
    const auto height = static_cast<double>(measurement.height);
    const double longer = std::max(width, height);
    const auto across = [&](double side) {
        return std::max<std::size_t>(
            1, static_cast<std::size_t>(std::lround(static_cast<double>(cells) * side / longer)));
    };
    map.columns = across(width);
    map.rows = across(height);
    const std::size_t neighbours =
        std::min(points.size(), std::clamp(points.size() / 40, fewest_neighbours, most_neighbours));
    map.neighbours = neighbours;
    map.values.resize(map.columns * map.rows);
    std::vector<std::pair<double, std::size_t>> distances(points.size());
    for (std::size_t row = 0; row < map.rows; ++row) {
        const double cy = (static_cast<double>(row) + 0.5) * height / static_cast<double>(map.rows);
        for (std::size_t column = 0; column < map.columns; ++column) {
            const double cx =
                (static_cast<double>(column) + 0.5) * width / static_cast<double>(map.columns);
            for (std::size_t k = 0; k < points.size(); ++k) {
                const double dx = points[k][0] - cx;
                const double dy = points[k][1] - cy;
                distances[k] = {dx * dx + dy * dy, k};
            }
            std::partial_sort(distances.begin(),
                              distances.begin() + static_cast<std::ptrdiff_t>(neighbours),
                              distances.end());
            std::vector<double> nearest;
            nearest.reserve(neighbours);
            for (std::size_t k = 0; k < neighbours; ++k) {
                nearest.push_back(points[distances[k].second][2]);
            }
            map.values[row * map.columns + column] = median_of(std::move(nearest));
        }
    }
    const auto [low, high] = std::minmax_element(map.values.begin(), map.values.end());
    map.minimum = *low;
    map.maximum = *high;
    // The scatter of the stars about the map, which the field's own changes do not widen; the
    // standard error of a median is sqrt(pi / 2) times that of a mean.
    std::vector<double> residuals;
    residuals.reserve(points.size());
    for (const auto& point : points) {
        residuals.push_back(
            point[2] - map.value_at(point[0], point[1], measurement.width, measurement.height));
    }
    map.scatter = std::sqrt(std::numbers::pi / 2.0) * mad_factor *
                  median_of(absolute_deviations(std::move(residuals))) /
                  std::sqrt(static_cast<double>(neighbours));
    return map;
}

// --- Evaluation ------------------------------------------------------------------------------

std::vector<Credit> star_field_credits() {
    return {detail::seti_astro_suite_pro_credit(CreditKind::idea, "focal plane analysis",
                                                "split of the elongations into a shared part and "
                                                "a part along the radius")};
}

StarFieldEvaluation evaluate_star_field(const StarMeasurement& measurement,
                                        std::span<const StarUse> uses) {
    StarFieldEvaluation evaluation;
    evaluation.median_fwhm = evaluation.scatter = evaluation.centre_fwhm = nan;
    evaluation.corner_fwhm.fill(nan);
    const auto width = static_cast<double>(measurement.width);
    const auto height = static_cast<double>(measurement.height);
    const double half_diagonal = 0.5 * std::hypot(width, height);
    std::vector<std::size_t> used;
    const std::vector<bool> counted = field_stars(measurement, uses);
    for (std::size_t i = 0; i < counted.size(); ++i) {
        if (counted[i]) {
            used.push_back(i);
        }
    }
    evaluation.stars = used.size();
    std::vector<double> widths;
    for (const std::size_t i : used) {
        widths.push_back(measurement.stars[i].fwhm);
    }
    evaluation.median_fwhm = median_of(widths);

    // Enough stars, spread over the field.
    const std::vector<FieldZone> zones = grid_zones(measurement.width, measurement.height, 3);
    const std::vector<ZoneFigures> figures = zone_figures(measurement, uses, zones);
    const auto covered = static_cast<std::size_t>(
        std::count_if(figures.begin(), figures.end(),
                      [](const ZoneFigures& zone) { return zone.stars >= fewest_zone_stars; }));
    if (used.size() < fewest_field_stars) {
        evaluation.problem = "Too few stars to judge the field: " + std::to_string(used.size()) +
                             " measured cleanly, at least " + std::to_string(fewest_field_stars) +
                             " are needed.";
        evaluation.verdict = evaluation.problem;
        return evaluation;
    }
    if (covered < fewest_zones) {
        evaluation.problem = "The stars do not cover the field: only " + std::to_string(covered) +
                             " of the 9 zones of a 3 x 3 grid have " +
                             std::to_string(fewest_zone_stars) + " stars or more, at least " +
                             std::to_string(fewest_zones) + " must.";
        evaluation.verdict = evaluation.problem;
        return evaluation;
    }

    // The surface of FWHM.
    std::vector<Observation<6>> sizes;
    std::vector<Observation<4>> shapes;
    for (std::size_t k = 0; k < used.size(); ++k) {
        const MeasuredStar& star = measurement.stars[used[k]];
        const double x = (star.x - 0.5 * width) / half_diagonal;
        const double y = (star.y - 0.5 * height) / half_diagonal;
        const double plus = x * x - y * y;
        const double cross = 2.0 * x * y;
        sizes.push_back({{1.0, x, y, x * x + y * y, plus, cross}, star.fwhm, k});
        const double a2 = star.fwhm_major * star.fwhm_major;
        const double b2 = star.fwhm_minor * star.fwhm_minor;
        const double e = a2 + b2 > 0.0 ? (a2 - b2) / (a2 + b2) : 0.0;
        const double twice = 2.0 * star.angle * std::numbers::pi / 180.0;
        // e1 = u1 + t (x^2 - y^2) - q (2 x y), e2 = u2 + t (2 x y) + q (x^2 - y^2).
        shapes.push_back({{1.0, 0.0, plus, -cross}, e * std::cos(twice), k});
        shapes.push_back({{0.0, 1.0, cross, plus}, e * std::sin(twice), k});
    }
    // Both fits use the same stars, but each starts with equal weights.
    std::vector<double> weights(used.size());
    const RobustFit<6> surface = robust_fit(sizes, weights);
    const RobustFit<4> pattern = robust_fit(shapes, weights);
    if (!surface.ok || !pattern.ok) {
        evaluation.problem = "The stars do not allow a fit over the field.";
        evaluation.verdict = evaluation.problem;
        return evaluation;
    }
    evaluation.judged = true;
    const auto& c = surface.coefficients;
    const auto& v = surface.covariance;
    evaluation.scatter = surface.scale;
    evaluation.centre_fwhm = c[0];
    const double xc = 0.5 * width / half_diagonal;
    const double yc = 0.5 * height / half_diagonal;
    const std::array<std::array<double, 2>, 4> corners{
        {{-xc, -yc}, {xc, -yc}, {-xc, yc}, {xc, yc}}};
    for (std::size_t k = 0; k < 4; ++k) {
        const double x = corners[k][0];
        const double y = corners[k][1];
        evaluation.corner_fwhm[k] = c[0] + c[1] * x + c[2] * y + c[3] * (x * x + y * y) +
                                    c[4] * (x * x - y * y) + c[5] * 2.0 * x * y;
    }
    // The plane: from the best to the worst corner.
    const double sx = c[1] >= 0.0 ? 1.0 : -1.0;
    const double sy = c[2] >= 0.0 ? 1.0 : -1.0;
    evaluation.tilt = 2.0 * (std::abs(c[1]) * xc + std::abs(c[2]) * yc);
    evaluation.tilt_error =
        2.0 * std::sqrt(std::max(0.0, xc * xc * v[1 * 6 + 1] + yc * yc * v[2 * 6 + 2] +
                                          2.0 * sx * sy * xc * yc * v[1 * 6 + 2]));
    evaluation.tilt_direction = std::atan2(c[2], c[1]) * 180.0 / std::numbers::pi;
    evaluation.curvature = c[3];
    evaluation.curvature_error = std::sqrt(std::max(0.0, v[3 * 6 + 3]));
    const double amplitude = std::hypot(c[4], c[5]);
    evaluation.two_sides = 2.0 * amplitude;
    evaluation.two_sides_error =
        amplitude > 0.0
            ? 2.0 *
                  std::sqrt(std::max(0.0, (c[4] * c[4] * v[4 * 6 + 4] + c[5] * c[5] * v[5 * 6 + 5] +
                                           2.0 * c[4] * c[5] * v[4 * 6 + 5]) /
                                              (amplitude * amplitude)))
            : 2.0 * std::sqrt(std::max(0.0, 0.5 * (v[4 * 6 + 4] + v[5 * 6 + 5])));
    evaluation.two_sides_direction = axis_degrees(std::atan2(c[5], c[4]));

    // The elongations.
    const auto& p = pattern.coefficients;
    const auto& w = pattern.covariance;
    const double shared = std::hypot(p[0], p[1]);
    evaluation.shared_elongation = shared;
    evaluation.shared_error =
        shared > 0.0 ? std::sqrt(std::max(0.0, (p[0] * p[0] * w[0] + p[1] * p[1] * w[5] +
                                                2.0 * p[0] * p[1] * w[1]) /
                                                   (shared * shared)))
                     : std::sqrt(std::max(0.0, 0.5 * (w[0] + w[5])));
    evaluation.shared_direction = axis_degrees(std::atan2(p[1], p[0]));
    evaluation.radial_elongation = p[2];
    evaluation.radial_error = std::sqrt(std::max(0.0, w[2 * 4 + 2]));

    // The findings.
    const double median = evaluation.median_fwhm;
    const auto size_finding = [&](FieldFindingKind kind, double size, double error,
                                  double direction) {
        const double share = std::abs(size) / median;
        if (share >= field_slight_share && std::abs(size) >= significance * error) {
            evaluation.findings.push_back(
                {kind,
                 share >= field_strong_share ? FindingStrength::strong : FindingStrength::slight,
                 size, share, direction});
        }
    };
    size_finding(FieldFindingKind::tilt, evaluation.tilt, evaluation.tilt_error,
                 evaluation.tilt_direction);
    size_finding(FieldFindingKind::curvature, evaluation.curvature, evaluation.curvature_error,
                 0.0);
    size_finding(FieldFindingKind::two_sides, evaluation.two_sides, evaluation.two_sides_error,
                 evaluation.two_sides_direction);
    const double slight = ellipticity_of_eccentricity(field_slight_eccentricity);
    const double strong = ellipticity_of_eccentricity(field_strong_eccentricity);
    const auto shape_finding = [&](FieldFindingKind kind, double size, double error,
                                   double direction) {
        if (std::abs(size) >= slight && std::abs(size) >= significance * error) {
            evaluation.findings.push_back(
                {kind, std::abs(size) >= strong ? FindingStrength::strong : FindingStrength::slight,
                 eccentricity_of_ellipticity(size), std::abs(size), direction});
        }
    };
    shape_finding(FieldFindingKind::shared_elongation, shared, evaluation.shared_error,
                  evaluation.shared_direction);
    shape_finding(evaluation.radial_elongation >= 0.0 ? FieldFindingKind::radial_elongation
                                                      : FieldFindingKind::tangential_elongation,
                  evaluation.radial_elongation, evaluation.radial_error, 0.0);
    std::stable_sort(evaluation.findings.begin(), evaluation.findings.end(),
                     [](const FieldFinding& a, const FieldFinding& b) {
                         return a.strength == FindingStrength::strong &&
                                b.strength != FindingStrength::strong;
                     });
    evaluation.verdict = verdict_of(evaluation);
    return evaluation;
}

// --- Everything at once ----------------------------------------------------------------------

StarFieldReport inspect_star_field(const Image& image, const StarFieldOptions& options,
                                   const ExecutionContext& context) {
    if (!(options.grid >= 2 && options.grid <= 9)) {
        throw ParameterError("grid",
                             std::to_string(options.grid) + " is outside the allowed range 2 to 9");
    }
    StarFieldReport report;
    ExecutionContext measuring = context;
    measuring.progress = [&context](double fraction) { context.report_progress(0.98 * fraction); };
    report.measurement = measure_stars(image, options.detection, measuring);
    report.summary = summarise_star_field(report.measurement);
    report.zones =
        zone_figures(report.measurement, report.summary.uses,
                     grid_zones(report.measurement.width, report.measurement.height, options.grid));
    report.evaluation = evaluate_star_field(report.measurement, report.summary.uses);
    context.report_progress(1.0);
    return report;
}

std::optional<ImagePixelScale> find_pixel_scale(const ImageMetadata& metadata) {
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (reading.solution) {
        const double scale = reading.solution->pixel_scale();
        if (std::isfinite(scale) && scale > 0.0) {
            return ImagePixelScale{scale, "plate solution"};
        }
    }
    const ApproximatePointing pointing = approximate_pointing(metadata);
    if (pointing.pixel_scale && std::isfinite(*pointing.pixel_scale) &&
        *pointing.pixel_scale > 0.0) {
        return ImagePixelScale{*pointing.pixel_scale, pointing.scale_keywords};
    }
    return std::nullopt;
}

// --- Mosaic ----------------------------------------------------------------------------------

Mosaic make_mosaic(const Image& image, std::span<const DisplayTransfer> transfers,
                   const MosaicOptions& options, const ExecutionContext& context) {
    if (!(options.grid >= 2 && options.grid <= 9)) {
        throw ParameterError("grid",
                             std::to_string(options.grid) + " is outside the allowed range 2 to 9");
    }
    if (!(options.crop_size >= 16 && options.crop_size <= 4096)) {
        throw ParameterError("crop_size", std::to_string(options.crop_size) +
                                              " is outside the allowed range 16 to 4096");
    }
    if (!(options.magnify >= 1 && options.magnify <= 8 && options.reduce >= 1 &&
          options.reduce <= 8) ||
        (options.magnify > 1 && options.reduce > 1)) {
        throw ParameterError("magnify and reduce are each 1 to 8, and one of them is 1");
    }
    if (options.separation > 64) {
        throw ParameterError("separation", std::to_string(options.separation) +
                                               " is outside the allowed range 0 to 64");
    }
    if (image.width() == 0 || image.height() == 0 || image.channels() == 0) {
        throw ParameterError("the image is empty");
    }
    const std::size_t shown = display_channel_count(image);
    if (!transfers.empty() && transfers.size() != shown) {
        throw std::invalid_argument("one display transfer per shown channel is needed");
    }
    Mosaic mosaic;
    mosaic.crops = mosaic_crops(image.width(), image.height(), options.grid, options.crop_size);
    const auto size = static_cast<std::size_t>(mosaic.crops.front().width);
    const std::size_t out = options.magnify > 1 ? size * options.magnify : size / options.reduce;
    if (out == 0) {
        throw ParameterError("the crops are smaller than the reduction");
    }
    const std::size_t side = options.grid * out + (options.grid - 1) * options.separation;
    mosaic.image = Image(side, side, shown);
    for (std::size_t c = 0; c < shown; ++c) {
        std::fill(mosaic.image.plane(c).begin(), mosaic.image.plane(c).end(), options.separator);
    }
    std::vector<float> values(size * size);
    std::vector<float> samples(size * size);
    for (std::size_t k = 0; k < mosaic.crops.size(); ++k) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const FieldZone& crop = mosaic.crops[k];
        const auto left = static_cast<std::size_t>(crop.left);
        const auto top = static_cast<std::size_t>(crop.top);
        const std::size_t column = k % options.grid;
        const std::size_t row = k / options.grid;
        const std::size_t place_x = column * (out + options.separation);
        const std::size_t place_y = row * (out + options.separation);
        mosaic.places.push_back({place_x, place_y});
        for (std::size_t c = 0; c < shown; ++c) {
            const std::span<const float> plane = image.plane(c);
            for (std::size_t y = 0; y < size; ++y) {
                std::copy_n(plane.begin() +
                                static_cast<std::ptrdiff_t>((top + y) * image.width() + left),
                            size, samples.begin() + static_cast<std::ptrdiff_t>(y * size));
            }
            display_values(transfers.empty() ? DisplayTransfer{} : transfers[c], samples, values);
            const std::span<float> target = mosaic.image.plane(c);
            for (std::size_t y = 0; y < out; ++y) {
                for (std::size_t x = 0; x < out; ++x) {
                    float value = 0.0F;
                    if (options.magnify > 1 || options.reduce == 1) {
                        value = values[(y / options.magnify) * size + x / options.magnify];
                    } else {
                        double sum = 0.0;
                        double count = 0.0;
                        for (std::size_t dy = 0; dy < options.reduce; ++dy) {
                            for (std::size_t dx = 0; dx < options.reduce; ++dx) {
                                const float sample = values[(y * options.reduce + dy) * size +
                                                            x * options.reduce + dx];
                                if (!std::isnan(sample)) {
                                    sum += sample;
                                    count += 1.0;
                                }
                            }
                        }
                        value = count > 0.0 ? static_cast<float>(sum / count)
                                            : std::numeric_limits<float>::quiet_NaN();
                    }
                    target[(place_y + y) * side + place_x + x] = value;
                }
            }
        }
        context.report_progress(static_cast<double>(k + 1) /
                                static_cast<double>(mosaic.crops.size()));
    }
    return mosaic;
}

} // namespace starbench
