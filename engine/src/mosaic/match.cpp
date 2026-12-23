// SPDX-License-Identifier: GPL-3.0-or-later

// The matching of the fields of a mosaic (starbench/field_matching.h).
// docs/processes/field_match.md describes the method.
//
// The measurements. Every pair of fields whose boxes meet is an overlap where both have data on
// enough pixels. With gains on, the stars of the first field are found and fitted (measure_stars).
// Both fields are measured at those positions (measure_star_fluxes) with one aperture and one
// annulus, those of the field with the wider stars: twice its median FWHM, less the background of
// the annulus. Around a star on a nebula the background is then wrong by the same light in both
// fields, and the ratio of the two keeps little of it. The price: where the seeing differs, the
// circle holds a little more of the wide wings of the narrower stars. Both fields lie on one grid,
// so a star is at the same place in both: no matching by pattern. A pair counts when the star is
// usable in both (found, measured in every channel, neither saturated, blended nor at an edge),
// no pixel of its annulus lacks data in either field, and the two centres lie within max(1 px,
// FWHM / 2) of each other; the root mean square of their distance is reported. Per channel it
// gives r = ln F_first - ln F_second with the variance of its two relative uncertainties plus
// 0.01^2, for what a stack does to stars beyond its noise (profiles, rejection).
//
// The cells. The overlap is cut into square cells of a quarter of its shorter side (8 to 64
// pixels). With gains on, pixels within 1.5 FWHM + 1 pixel of a star (twice that for a saturated
// one) are masked. With gains off, the cells rely on clipping alone. Per channel and
// cell, with the gains, the difference g_first v_first - g_second v_second is clipped three
// times at three robust standard deviations around its median, which takes what is left of
// stars and their halos; a cell with at least a quarter of its pixels (and 16) left gives that
// median D at the centroid of its pixels, with the uncertainty 1.2533 sigma / sqrt(n) of a
// median.
//
// The gains, per channel. Unknowns x_k = ln g_k of the fields that are not the reference; each
// pair gives x_first - x_second = -r with the weight of its variance, and a prior of standard
// deviation 0.3 pulls every x_k to 0 (a gain of 1). One solve with the variance weights alone,
// two with Huber's weights (k = 2), then four with Tukey's biweight (c = 4.685), the
// residuals scaled by 1.4826 times their median absolute value, at least 1. A field whose
// overlaps give fewer than 5 pairs, or whose ln g has a standard error (from the inverse of the
// normal matrix, times the weighted mean of the squares of the residuals over their uncertainties
// where that is above 1) of 0.02 or more, is held at 1 and the system solved again, until no more
// are held. With the mean gauge, the gains that were measured are then divided by their geometric
// mean.
//
// The backgrounds, per channel. Per field the terms b0 + b1 u + b2 w (+ b3 u^2 + b4 u w + b5 w^2)
// in the coordinates of its box; each cell gives B_first - B_second = -D with the weight of its
// uncertainty. A slope along x is free where at least 4 cells of the field's overlaps lie at
// u < -1/3 and 4 at u > 1/3 (likewise along y); a square term where its slope is free and 4 cells
// lie at |u| <= 1/3 as well; the cross term where both slopes are free. The cells of the first
// channel decide this for all channels. Held terms are 0. The priors are multiples of the field's
// noise, or of a thousandth of its level where that is more: 10 times for free slopes, 3 times for
// curvature (the regularisation of the second degree), 10^6 times for the constant; data that pin a
// term outweigh them. Reweight as for the gains, with one plain solve and two Huber solves,
// followed here by three Tukey solves. The reference keeps 0. With the mean gauge the surface
// common to all fields of a group that the overlaps cannot see (constant, and the slopes and square
// terms every field of the group has free) is chosen so that the corrections, sampled on a 5 x 5
// lattice of every box, have the least sum of squares.
//
// The report. For each overlap, the step of Join Fields before and after (overlap_step.h): the
// median difference over the noise of the difference, the noise after a correction being the
// noise before times the gain. The disagreement of an overlap is 1.4826 times the median absolute
// value of its cells' last residuals over their uncertainties; a field's misfit is the median of
// the disagreements of its overlaps.
//
// Sources; no code was taken from any:
// - M. Brown and D. G. Lowe, "Automatic panoramic image stitching using invariant features",
//   International Journal of Computer Vision 74 (2007), 59-73: gain compensation by least
//   squares over all overlaps with a prior on gains of 1.
// - Seti Astro Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro),
//   mosaic_master.py, solve_global_panel_match, as ideas: a gain counts only if the overlaps pin
//   it to 2 %, a slope is free along an axis only with overlaps on both sides of the field's
//   centre, and weak priors hold the rest. The 2 % and the third of the half width from which an
//   overlap counts as lying on one side are the same as there; the widths of the priors are
//   Starbench's own.
// - Montage (California Institute of Technology, BSD-3-Clause, http://montage.ipac.caltech.edu),
//   mBgModel: planes fitted to the differences of overlapping images and solved together.
//   See https://irsa.ipac.caltech.edu/Montage/docs/m101tutorial.html.
// - P. J. Huber, "Robust estimation of a location parameter", Annals of Mathematical Statistics
//   35 (1964), 73-101; A. E. Beaton and J. W. Tukey, "The fitting of power series, meaning
//   polynomials, illustrated on band-spectroscopic data", Technometrics 16 (1974), 147-185: the
//   weights of the reweighted least squares.
// Read for comparison:
// - Siril 1.4 (Team free-astro, GPL-3.0-or-later, https://gitlab.com/free-astro/siril),
//   src/stacking/normalization.c: scale and offset over all pairs of frames by joint weighted
//   least squares with a fixed reference.
// - PixInsight's PhotometricMosaic script as its author describes it (J. Murphy, PixInsight
//   Forum, thread "PhotometricMosaic 4.0", https://pixinsight.com/forum/index.php?threads/
//   photometricmosiac-4-0.14838/); nothing was taken.

#include <starbench/field_matching.h>
#include <starbench/star_measurement.h>
#include <starbench/star_photometry.h>

#include "mosaic/least_squares.h"
#include "mosaic/overlap_step.h"
#include "process/parallel.h"
#include "spectra/star_photometry_detail.h"
#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
#include <variant>

namespace starbench {

namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();

using detail::solve::basis;
using detail::solve::median_of;
using detail::solve::Normal;
using detail::solve::reweighting_rounds;
using detail::solve::robust_scale;
using detail::solve::robust_weight;
using detail::solve::solve;
using detail::solve::Solved;

/// The least pixels where both fields have data for an overlap to count.
constexpr std::size_t least_overlap_pixels = 64;
/// The scatter of a star's flux ratio beyond its noise, as a fraction.
constexpr double star_ratio_floor = 0.01;
/// The prior of the logarithm of a gain: its standard deviation.
constexpr double gain_prior_sigma = 0.3;
/// The cells on each side of a field's centre that free a slope, and in the middle a square
/// term.
constexpr std::size_t cells_per_side = 4;
/// The priors of the background terms in units of the field's noise.
constexpr double slope_prior = 10.0;
constexpr double curvature_prior = 3.0;
constexpr double constant_prior = 1e6;
/// How much more than the median an overlap's disagreement must be to count, and at least.
constexpr double disagreement_factor = 3.0;
constexpr double disagreement_least = 3.0;

/// Shares of the progress.
constexpr double noise_share = 0.25;
constexpr double measure_share = 0.45;
constexpr double cells_share = 0.15;

std::string rounded(double value, int decimals) {
    const double factor = std::pow(10.0, decimals);
    const double r = std::round(value * factor) / factor;
    return detail::shortest_real_text(r == 0.0 ? 0.0 : r);
}

/// A number with about four significant digits.
std::string significant(double value) {
    if (value == 0.0 || !std::isfinite(value)) {
        return std::isfinite(value) ? std::string("0") : std::string("n/a");
    }
    const int digits = 3 - static_cast<int>(std::floor(std::log10(std::abs(value))));
    return rounded(value, std::max(digits, 0));
}

std::string list_text(const std::vector<double>& values, int decimals) {
    std::string text;
    for (const double value : values) {
        text += (text.empty() ? "" : ", ") + (!std::isfinite(value) ? std::string("n/a")
                                              : decimals < 0        ? significant(value)
                                                                    : rounded(value, decimals));
    }
    return text;
}

// --- The fields and their overlaps --------------------------------------------------------------

struct Field {
    std::string name;
    const Image* image = nullptr;
    GridBox box;
    /// The centre and half sides of the box, in grid coordinates.
    double cx = 0.0;
    double cy = 0.0;
    double hx = 1.0;
    double hy = 1.0;
    std::vector<double> noise;
    /// The scale of its values for the priors: the noise, or a thousandth of the level.
    std::vector<double> scale;

    [[nodiscard]] double u(double x) const { return (x - cx) / hx; }
    [[nodiscard]] double w(double y) const { return (y - cy) / hy; }
};

struct StarPair {
    std::vector<double> ratio;
    std::vector<double> variance;
    double offset = 0.0;
};

struct Cell {
    /// The centroid of its pixels in grid coordinates.
    double x = 0.0;
    double y = 0.0;
    double value = 0.0;
    double sigma = 0.0;
    double weight = 1.0;
    double residual = 0.0;
};

struct Overlap {
    std::size_t a = 0;
    std::size_t b = 0;
    GridBox common;
    std::size_t pixels = 0;
    std::vector<StarPair> stars;
    /// 0 usable, 1 without data in either field, 2 near a star.
    std::vector<std::uint8_t> mask;
    std::size_t cell = 16;
    /// Per channel its cells.
    std::vector<std::vector<Cell>> cells;
    std::vector<double> step_before;
    std::vector<double> step_after;
    double disagreement = 0.0;
};

const ImageMetadata& header_of(const FieldImage& field) {
    return field.header ? *field.header : field.image->metadata();
}

struct Checked {
    SkyGrid grid;
    std::vector<GridBox> boxes;
    std::size_t channels = 0;
};

std::variant<Checked, std::string> check_fields(std::span<const FieldImage> fields) {
    if (fields.size() < 2) {
        return std::string("Choose the fields to match: at least two images on one sky grid.");
    }
    Checked checked;
    const FieldImage* first = nullptr;
    for (const FieldImage& field : fields) {
        if (!field.image || field.image->empty()) {
            return field.name + " has no pixels to match.";
        }
        const ImageMetadata& header = header_of(field);
        const auto placement =
            sky_grid_placement(header, field.image->width(), field.image->height());
        if (!placement) {
            if (recorded_sky_grid(header)) {
                return field.name +
                       " was put onto a sky grid, but its solution has changed since (by Rotate, "
                       "Resample or a new plate solution): apply " +
                       std::string(sky_grid_label) + " to it again, with the grid of the others.";
            }
            return field.name + " is not on a sky grid: apply " + std::string(sky_grid_label) +
                   " to every field first, with one grid for all (Apply to All Fields), then "
                   "match them.";
        }
        if (first == nullptr) {
            first = &field;
            checked.grid = placement->grid;
            checked.channels = field.image->channels();
        } else {
            if (!placement->grid.same_as(checked.grid)) {
                return first->name + " and " + field.name +
                       " lie on different sky grids: put them onto one with " +
                       std::string(sky_grid_label) + " (Apply to All Fields), then match them.";
            }
            if (field.image->channels() != checked.channels) {
                return first->name + " has " + std::to_string(checked.channels) + " channel" +
                       (checked.channels == 1 ? "" : "s") + " and " + field.name + " " +
                       std::to_string(field.image->channels()) +
                       ": match fields of one kind. For mono data, match the fields of each "
                       "filter on their own.";
            }
        }
        for (std::size_t k = 0; k < checked.boxes.size(); ++k) {
            if (checked.boxes[k] == placement->box) {
                return fields[k].name + " and " + field.name +
                       " take the same box of the grid: a mosaic holds each field once. Match "
                       "the fields of each filter on their own.";
            }
        }
        checked.boxes.push_back(placement->box);
    }
    return checked;
}

/// The value at a pixel of a crop of a field: the field's sample, or fill where it has no data.
Image crop_of(const Field& field, const GridBox& common, std::span<const std::uint8_t> mask,
              std::span<const double> fill) {
    const std::size_t channels = field.image->channels();
    Image crop = Image::uninitialized(common.width, common.height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        const auto source = field.image->plane(c);
        const auto target = crop.plane(c);
        for (std::size_t j = 0; j < common.height; ++j) {
            const std::size_t row = static_cast<std::size_t>(
                                        common.top + static_cast<std::int64_t>(j) - field.box.top) *
                                        field.box.width +
                                    static_cast<std::size_t>(common.left - field.box.left);
            for (std::size_t i = 0; i < common.width; ++i) {
                const std::size_t at = j * common.width + i;
                target[at] = mask[at] == 1 ? static_cast<float>(fill[c]) : source[row + i];
            }
        }
    }
    return crop;
}

/// The median of each channel of a crop where the mask is 0 (every k-th pixel).
std::vector<double> crop_levels(const Field& field, const GridBox& common,
                                std::span<const std::uint8_t> mask) {
    const std::size_t channels = field.image->channels();
    std::vector<double> levels(channels, 0.0);
    const std::size_t count = common.width * common.height;
    const std::size_t stride = std::max<std::size_t>(1, count / 65536);
    for (std::size_t c = 0; c < channels; ++c) {
        std::vector<double> values;
        for (std::size_t at = 0; at < count; at += stride) {
            if (mask[at] != 0) {
                continue;
            }
            const std::size_t j = at / common.width;
            const std::size_t i = at % common.width;
            const std::size_t index =
                static_cast<std::size_t>(common.top + static_cast<std::int64_t>(j) -
                                         field.box.top) *
                    field.box.width +
                static_cast<std::size_t>(common.left - field.box.left) + i;
            values.push_back(static_cast<double>(field.image->plane(c)[index]));
        }
        levels[c] = values.empty() ? 0.0 : median_of(std::move(values));
    }
    return levels;
}

/// Masks a disc of the crop (state 2) where the mask is 0.
void mask_disc(Overlap& overlap, double x, double y, double radius) {
    const GridBox& common = overlap.common;
    const auto left = static_cast<std::int64_t>(std::floor(x - radius));
    const auto right = static_cast<std::int64_t>(std::ceil(x + radius));
    const auto top = static_cast<std::int64_t>(std::floor(y - radius));
    const auto bottom = static_cast<std::int64_t>(std::ceil(y + radius));
    for (std::int64_t j = std::max<std::int64_t>(0, top);
         j < std::min<std::int64_t>(static_cast<std::int64_t>(common.height), bottom); ++j) {
        for (std::int64_t i = std::max<std::int64_t>(0, left);
             i < std::min<std::int64_t>(static_cast<std::int64_t>(common.width), right); ++i) {
            const double dx = static_cast<double>(i) + 0.5 - x;
            const double dy = static_cast<double>(j) + 0.5 - y;
            if (dx * dx + dy * dy <= radius * radius) {
                std::uint8_t& state = overlap.mask[static_cast<std::size_t>(j) * common.width +
                                                   static_cast<std::size_t>(i)];
                if (state == 0) {
                    state = 2;
                }
            }
        }
    }
}

/// Whether a disc of the crop holds a pixel without data.
bool disc_lacks_data(const Overlap& overlap, double x, double y, double radius) {
    const GridBox& common = overlap.common;
    const auto left = static_cast<std::int64_t>(std::floor(x - radius));
    const auto right = static_cast<std::int64_t>(std::ceil(x + radius));
    const auto top = static_cast<std::int64_t>(std::floor(y - radius));
    const auto bottom = static_cast<std::int64_t>(std::ceil(y + radius));
    if (left < 0 || top < 0 || right > static_cast<std::int64_t>(common.width) ||
        bottom > static_cast<std::int64_t>(common.height)) {
        return true;
    }
    for (std::int64_t j = top; j < bottom; ++j) {
        for (std::int64_t i = left; i < right; ++i) {
            if (overlap.mask[static_cast<std::size_t>(j) * common.width +
                             static_cast<std::size_t>(i)] == 1) {
                return true;
            }
        }
    }
    return false;
}

/// The most by which the radii of the field with the narrower stars are widened: beyond it
/// the photometry takes no aperture.
constexpr double widest_common_radii = 2.5;

/// The options that give a field whose stars have the FWHM own the aperture and annulus of one
/// whose stars have the greater FWHM wider.
StarPhotometryOptions common_radii(double own, double wider) {
    const double factor = std::min(wider / own, widest_common_radii);
    StarPhotometryOptions options;
    options.aperture *= factor;
    options.annulus_inner *= factor;
    options.annulus_outer *= factor;
    return options;
}

/// The stars and the mask of an overlap.
void measure_overlap(Overlap& overlap, const std::vector<Field>& fields, bool with_stars,
                     const ExecutionContext& context) {
    const Field& a = fields[overlap.a];
    const Field& b = fields[overlap.b];
    const GridBox& common = overlap.common;
    const std::size_t channels = a.image->channels();
    if (!with_stars) {
        return;
    }
    const std::vector<double> fill_a = crop_levels(a, common, overlap.mask);
    const std::vector<double> fill_b = crop_levels(b, common, overlap.mask);
    const Image crop_a = crop_of(a, common, overlap.mask, fill_a);
    const Image crop_b = crop_of(b, common, overlap.mask, fill_b);
    const StarMeasurement found = measure_stars(crop_a, {}, context.part(0.0, 0.4));
    std::vector<StarPosition> positions;
    positions.reserve(found.stars.size());
    for (const MeasuredStar& star : found.stars) {
        positions.push_back(StarPosition{star.x, star.y});
    }
    if (positions.empty()) {
        return;
    }
    // Each field with its own radii, then the one with the narrower stars with those of the other.
    const detail::PhotometryStars stars_a =
        detail::find_photometry_stars(crop_a, {}, context.part(0.4, 0.65));
    const detail::PhotometryStars stars_b =
        detail::find_photometry_stars(crop_b, {}, context.part(0.65, 0.9));
    StarPhotometryResult in_a =
        detail::measure_fluxes_at(crop_a, stars_a, positions, {}, context.part(0.9, 0.93));
    StarPhotometryResult in_b =
        detail::measure_fluxes_at(crop_b, stars_b, positions, {}, context.part(0.93, 0.96));
    if (in_a.fwhm > 0.0 && in_a.fwhm < in_b.fwhm) {
        in_a =
            detail::measure_fluxes_at(crop_a, stars_a, positions,
                                      common_radii(in_a.fwhm, in_b.fwhm), context.part(0.96, 1.0));
    } else if (in_b.fwhm > 0.0 && in_b.fwhm < in_a.fwhm) {
        in_b =
            detail::measure_fluxes_at(crop_b, stars_b, positions,
                                      common_radii(in_b.fwhm, in_a.fwhm), context.part(0.96, 1.0));
    }
    const double fwhm = std::max(in_a.fwhm, in_b.fwhm);
    const double limit = std::max(1.0, fwhm / 2.0);
    const double reach = std::max(in_a.annulus_outer, in_b.annulus_outer);
    for (std::size_t s = 0; s < positions.size(); ++s) {
        const StarPhotometry& first = in_a.stars[s];
        const StarPhotometry& second = in_b.stars[s];
        // Every star found masks the cells around it, the usable ones and the others.
        for (const StarPhotometry* star : {&first, &second}) {
            if (star->found) {
                const double width = star->fwhm > 0.0 ? star->fwhm : fwhm;
                const double radius = (1.5 * width + 1.0) * (star->saturated ? 2.0 : 1.0);
                mask_disc(overlap, star->x, star->y, radius);
            }
        }
        if (!first.usable() || !second.usable()) {
            continue;
        }
        const double offset = std::hypot(first.x - second.x, first.y - second.y);
        if (offset > limit || disc_lacks_data(overlap, first.x, first.y, reach) ||
            disc_lacks_data(overlap, second.x, second.y, reach)) {
            continue;
        }
        StarPair pair;
        pair.offset = offset;
        bool any = false;
        for (std::size_t c = 0; c < channels; ++c) {
            const double fa = first.flux[c];
            const double fb = second.flux[c];
            const double ua = first.uncertainty[c];
            const double ub = second.uncertainty[c];
            if (fa > 3.0 * ua && fb > 3.0 * ub && fa > 0.0 && fb > 0.0) {
                pair.ratio.push_back(std::log(fa) - std::log(fb));
                pair.variance.push_back((ua / fa) * (ua / fa) + (ub / fb) * (ub / fb) +
                                        star_ratio_floor * star_ratio_floor);
                any = true;
            } else {
                pair.ratio.push_back(nan);
                pair.variance.push_back(nan);
            }
        }
        if (any) {
            overlap.stars.push_back(std::move(pair));
        }
    }
    // Bright stars found only in the second field mask too, through the clipping of the cells.
}

/// The cells of an overlap for one channel with the gains.
std::vector<Cell> measure_cells(const Overlap& overlap, const std::vector<Field>& fields,
                                std::size_t channel, double gain_a, double gain_b,
                                const ExecutionContext& context) {
    const Field& a = fields[overlap.a];
    const Field& b = fields[overlap.b];
    const GridBox& common = overlap.common;
    const std::size_t size = overlap.cell;
    const std::size_t across = common.width / size;
    const std::size_t down = common.height / size;
    std::vector<std::optional<Cell>> found(across * down);
    const auto plane_a = a.image->plane(channel);
    const auto plane_b = b.image->plane(channel);
    const double level = std::abs(gain_a) * a.scale[channel] + std::abs(gain_b) * b.scale[channel];
    detail::parallel_for(down, 1, context, [&](std::size_t begin, std::size_t end) {
        std::vector<double> values;
        std::vector<double> xs;
        std::vector<double> ys;
        for (std::size_t r = begin; r < end; ++r) {
            for (std::size_t q = 0; q < across; ++q) {
                values.clear();
                xs.clear();
                ys.clear();
                // The cells are spread over the overlap: what is left over lies at its edges.
                const std::size_t i0 = (common.width - across * size) / 2 + q * size;
                const std::size_t j0 = (common.height - down * size) / 2 + r * size;
                for (std::size_t j = j0; j < j0 + size; ++j) {
                    const std::int64_t y = common.top + static_cast<std::int64_t>(j);
                    const std::size_t row_a = static_cast<std::size_t>(y - a.box.top) * a.box.width;
                    const std::size_t row_b = static_cast<std::size_t>(y - b.box.top) * b.box.width;
                    for (std::size_t i = i0; i < i0 + size; ++i) {
                        if (overlap.mask[j * common.width + i] != 0) {
                            continue;
                        }
                        const std::int64_t x = common.left + static_cast<std::int64_t>(i);
                        const double va = static_cast<double>(
                            plane_a[row_a + static_cast<std::size_t>(x - a.box.left)]);
                        const double vb = static_cast<double>(
                            plane_b[row_b + static_cast<std::size_t>(x - b.box.left)]);
                        values.push_back(gain_a * va - gain_b * vb);
                        xs.push_back(static_cast<double>(x) + 0.5);
                        ys.push_back(static_cast<double>(y) + 0.5);
                    }
                }
                if (values.size() * 4 < size * size || values.size() < 16) {
                    continue;
                }
                // Clipped three times at three robust standard deviations around the median.
                std::vector<std::uint8_t> kept(values.size(), 1);
                double centre = 0.0;
                double sigma = 0.0;
                std::size_t count = 0;
                for (int pass = 0; pass < 4; ++pass) {
                    std::vector<double> in;
                    for (std::size_t k = 0; k < values.size(); ++k) {
                        if (kept[k] != 0) {
                            in.push_back(values[k]);
                        }
                    }
                    count = in.size();
                    centre = median_of(in);
                    std::vector<double> deviations;
                    for (const double v : in) {
                        deviations.push_back(v - centre);
                    }
                    sigma = robust_scale(deviations);
                    if (pass == 3) {
                        break;
                    }
                    for (std::size_t k = 0; k < values.size(); ++k) {
                        kept[k] = std::abs(values[k] - centre) <= 3.0 * sigma ? 1 : 0;
                    }
                }
                if (count * 4 < size * size || count < 16) {
                    continue;
                }
                double sx = 0.0;
                double sy = 0.0;
                for (std::size_t k = 0; k < values.size(); ++k) {
                    if (kept[k] != 0) {
                        sx += xs[k];
                        sy += ys[k];
                    }
                }
                // The uncertainty of a median, with a floor for data without noise.
                const double floor = 1e-7 * level + 1e-12;
                const double uncertainty =
                    std::max(1.2533 * sigma / std::sqrt(static_cast<double>(count)), floor);
                found[r * across + q] = Cell{.x = sx / static_cast<double>(count),
                                             .y = sy / static_cast<double>(count),
                                             .value = centre,
                                             .sigma = uncertainty,
                                             .weight = 1.0,
                                             .residual = 0.0};
            }
        }
    });
    std::vector<Cell> cells;
    for (const auto& cell : found) {
        if (cell) {
            cells.push_back(*cell);
        }
    }
    return cells;
}

/// The groups of fields that hang together through the overlaps, the largest first (by count,
/// then by the first field).
std::vector<std::vector<std::size_t>> groups_of(std::size_t count,
                                                const std::vector<Overlap>& overlaps) {
    std::vector<std::size_t> parent(count);
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&parent](std::size_t k) {
        while (parent[k] != k) {
            parent[k] = parent[parent[k]];
            k = parent[k];
        }
        return k;
    };
    for (const Overlap& overlap : overlaps) {
        const std::size_t ra = root(overlap.a);
        const std::size_t rb = root(overlap.b);
        if (ra != rb) {
            parent[std::max(ra, rb)] = std::min(ra, rb);
        }
    }
    std::map<std::size_t, std::vector<std::size_t>> by_root;
    for (std::size_t k = 0; k < count; ++k) {
        by_root[root(k)].push_back(k);
    }
    std::vector<std::vector<std::size_t>> groups;
    for (auto& [first, members] : by_root) {
        groups.push_back(std::move(members));
    }
    std::stable_sort(groups.begin(), groups.end(),
                     [](const auto& x, const auto& y) { return x.size() > y.size(); });
    return groups;
}

// --- The gains ---------------------------------------------------------------------------------

struct GainResult {
    std::vector<double> log_gain;
    std::vector<double> error;
    std::vector<std::size_t> stars;
    std::vector<bool> held;
    /// Per overlap and pair, the last weight (0 for a pair left out).
    std::vector<std::vector<double>> weights;
};

/// Whether the catalogue ties a field's gain in a channel.
bool anchored(const std::vector<FieldAnchor>* anchors, std::size_t k, std::size_t channel) {
    return anchors != nullptr && (*anchors)[k].stars >= anchor_star_minimum &&
           channel < (*anchors)[k].log_ratio.size() &&
           std::isfinite((*anchors)[k].log_ratio[channel]) &&
           std::isfinite((*anchors)[k].error[channel]);
}

/// The gains of one channel. With anchors, each anchored field's anchor is one more measurement
/// of its gain: ln gain + log_ratio is the same for all fields (0 here; the caller moves the
/// gauge), with the variance of the anchor's error and anchor_floor.
GainResult solve_gains(const std::vector<Field>& fields, const std::vector<Overlap>& overlaps,
                       std::size_t channel, const std::vector<bool>& fixed, bool measure,
                       const std::vector<FieldAnchor>* anchors) {
    const std::size_t count = fields.size();
    GainResult result;
    result.log_gain.assign(count, 0.0);
    result.error.assign(count, nan);
    result.stars.assign(count, 0);
    result.held.assign(count, false);
    result.weights.resize(overlaps.size());
    for (std::size_t o = 0; o < overlaps.size(); ++o) {
        result.weights[o].assign(overlaps[o].stars.size(), 0.0);
    }
    // The pairs of each field.
    std::vector<std::size_t> pairs(count, 0);
    for (const Overlap& overlap : overlaps) {
        for (const StarPair& pair : overlap.stars) {
            if (std::isfinite(pair.ratio[channel])) {
                ++pairs[overlap.a];
                ++pairs[overlap.b];
            }
        }
    }
    std::vector<bool> held(count, false);
    for (std::size_t k = 0; k < count; ++k) {
        if (!fixed[k] &&
            (!measure || (pairs[k] < gain_star_minimum && !anchored(anchors, k, channel)))) {
            held[k] = true;
        }
    }
    if (!measure) {
        result.held = held;
        for (std::size_t k = 0; k < count; ++k) {
            result.held[k] = !fixed[k];
        }
        return result;
    }
    for (std::size_t attempt = 0; attempt <= count; ++attempt) {
        std::vector<std::size_t> column(count, count);
        std::size_t unknowns = 0;
        for (std::size_t k = 0; k < count; ++k) {
            if (!fixed[k] && !held[k]) {
                column[k] = unknowns++;
            }
        }
        std::vector<double> x(unknowns, 0.0);
        Solved solved;
        double chi = 1.0;
        for (std::size_t round = 0; round <= reweighting_rounds; ++round) {
            // The residuals of the last solution and their robust scale.
            std::vector<double> standardised;
            const auto residual = [&](const Overlap& overlap, const StarPair& pair) {
                const double xa = column[overlap.a] < count ? x[column[overlap.a]] : 0.0;
                const double xb = column[overlap.b] < count ? x[column[overlap.b]] : 0.0;
                return (xa - xb + pair.ratio[channel]) / std::sqrt(pair.variance[channel]);
            };
            for (const Overlap& overlap : overlaps) {
                for (const StarPair& pair : overlap.stars) {
                    if (std::isfinite(pair.ratio[channel])) {
                        standardised.push_back(residual(overlap, pair));
                    }
                }
            }
            const double scale = std::max(1.0, robust_scale(standardised));
            Normal normal(unknowns);
            double sum = 0.0;
            double weights = 0.0;
            for (std::size_t o = 0; o < overlaps.size(); ++o) {
                const Overlap& overlap = overlaps[o];
                for (std::size_t p = 0; p < overlap.stars.size(); ++p) {
                    const StarPair& pair = overlap.stars[p];
                    if (!std::isfinite(pair.ratio[channel])) {
                        continue;
                    }
                    const double t = residual(overlap, pair);
                    const double robust = round == 0 ? 1.0 : robust_weight(t / scale, round - 1);
                    result.weights[o][p] = robust;
                    if (robust == 0.0) {
                        continue;
                    }
                    sum += robust * t * t;
                    weights += robust;
                    const double w = robust / pair.variance[channel];
                    std::vector<std::size_t> columns;
                    std::vector<double> coefficients;
                    double y = -pair.ratio[channel];
                    if (column[overlap.a] < count) {
                        columns.push_back(column[overlap.a]);
                        coefficients.push_back(1.0);
                    }
                    if (column[overlap.b] < count) {
                        columns.push_back(column[overlap.b]);
                        coefficients.push_back(-1.0);
                    }
                    if (!columns.empty()) {
                        normal.add(columns, coefficients, y, w);
                    }
                }
            }
            for (std::size_t k = 0; k < count; ++k) {
                if (column[k] < count && anchored(anchors, k, channel)) {
                    const FieldAnchor& anchor = (*anchors)[k];
                    const double variance =
                        anchor.error[channel] * anchor.error[channel] + anchor_floor * anchor_floor;
                    normal.add(std::vector<std::size_t>{column[k]}, std::vector<double>{1.0},
                               -anchor.log_ratio[channel], 1.0 / variance);
                }
            }
            for (std::size_t k = 0; k < unknowns; ++k) {
                normal.a[k * unknowns + k] += 1.0 / (gain_prior_sigma * gain_prior_sigma);
            }
            solved = solve(normal, round == reweighting_rounds);
            if (solved.x.empty()) {
                break;
            }
            x = solved.x;
            chi = weights > 0.0 ? sum / weights : 1.0;
        }
        // The stars that count for each field, and the fields that are not pinned well enough.
        std::fill(result.stars.begin(), result.stars.end(), 0);
        for (std::size_t o = 0; o < overlaps.size(); ++o) {
            for (std::size_t p = 0; p < overlaps[o].stars.size(); ++p) {
                if (result.weights[o][p] > 0.0 &&
                    std::isfinite(overlaps[o].stars[p].ratio[channel])) {
                    ++result.stars[overlaps[o].a];
                    ++result.stars[overlaps[o].b];
                }
            }
        }
        bool more = false;
        for (std::size_t k = 0; k < count; ++k) {
            if (column[k] >= count) {
                continue;
            }
            const double variance = solved.variance.empty()
                                        ? std::numeric_limits<double>::infinity()
                                        : solved.variance[column[k]] * std::max(1.0, chi);
            const double error = std::sqrt(variance);
            if (!(error < gain_error_limit) ||
                (result.stars[k] < gain_star_minimum && !anchored(anchors, k, channel))) {
                held[k] = true;
                more = true;
            } else {
                result.log_gain[k] = x[column[k]];
                result.error[k] = error;
            }
        }
        if (!more) {
            break;
        }
        std::fill(result.log_gain.begin(), result.log_gain.end(), 0.0);
        std::fill(result.error.begin(), result.error.end(), nan);
    }
    result.held = held;
    return result;
}

// --- The backgrounds ---------------------------------------------------------------------------

/// The terms each field solves: which of the six are free.
using FreeTerms = std::array<bool, 6>;

FreeTerms free_terms(const Field& field, std::size_t index, const std::vector<Overlap>& overlaps,
                     FieldBackground model) {
    FreeTerms free{true, false, false, false, false, false};
    if (model == FieldBackground::constant) {
        return free;
    }
    std::size_t left = 0;
    std::size_t right = 0;
    std::size_t middle_x = 0;
    std::size_t top = 0;
    std::size_t bottom = 0;
    std::size_t middle_y = 0;
    for (const Overlap& overlap : overlaps) {
        if (overlap.a != index && overlap.b != index) {
            continue;
        }
        // The cells of the first channel decide for all, so that the channels of a field solve the
        // same terms. The others have them at the same places, but for a cell that the clipping
        // leaves too few pixels in one channel only.
        for (const Cell& cell : overlap.cells.empty() ? std::vector<Cell>{} : overlap.cells[0]) {
            const double u = field.u(cell.x);
            const double w = field.w(cell.y);
            left += u < -1.0 / 3.0 ? 1U : 0U;
            right += u > 1.0 / 3.0 ? 1U : 0U;
            middle_x += std::abs(u) <= 1.0 / 3.0 ? 1U : 0U;
            top += w < -1.0 / 3.0 ? 1U : 0U;
            bottom += w > 1.0 / 3.0 ? 1U : 0U;
            middle_y += std::abs(w) <= 1.0 / 3.0 ? 1U : 0U;
        }
    }
    free[1] = left >= cells_per_side && right >= cells_per_side;
    free[2] = top >= cells_per_side && bottom >= cells_per_side;
    if (model == FieldBackground::curved) {
        free[3] = free[1] && middle_x >= cells_per_side;
        free[4] = free[1] && free[2];
        free[5] = free[2] && middle_y >= cells_per_side;
    }
    return free;
}

struct BackgroundResult {
    std::vector<std::array<double, 6>> terms;
};

BackgroundResult solve_backgrounds(const std::vector<Field>& fields, std::vector<Overlap>& overlaps,
                                   std::size_t channel, const std::vector<bool>& fixed,
                                   const std::vector<FreeTerms>& free) {
    const std::size_t count = fields.size();
    std::vector<std::array<std::size_t, 6>> column(count);
    std::size_t unknowns = 0;
    for (std::size_t k = 0; k < count; ++k) {
        column[k].fill(std::numeric_limits<std::size_t>::max());
        if (fixed[k]) {
            continue;
        }
        for (std::size_t t = 0; t < 6; ++t) {
            if (free[k][t]) {
                column[k][t] = unknowns++;
            }
        }
    }
    BackgroundResult result;
    result.terms.assign(count, std::array<double, 6>{});
    std::vector<double> x(unknowns, 0.0);
    const auto value_of = [&](std::size_t k, double gx, double gy) {
        const auto phi = basis(fields[k].u(gx), fields[k].w(gy));
        double sum = 0.0;
        for (std::size_t t = 0; t < 6; ++t) {
            if (column[k][t] < unknowns) {
                sum += x[column[k][t]] * phi[t];
            }
        }
        return sum;
    };
    for (std::size_t round = 0; round <= reweighting_rounds; ++round) {
        std::vector<double> standardised;
        for (Overlap& overlap : overlaps) {
            for (Cell& cell : overlap.cells[channel]) {
                cell.residual = value_of(overlap.a, cell.x, cell.y) -
                                value_of(overlap.b, cell.x, cell.y) + cell.value;
                standardised.push_back(cell.residual / cell.sigma);
            }
        }
        if (round == reweighting_rounds || unknowns == 0) {
            break;
        }
        const double scale = std::max(1.0, robust_scale(standardised));
        Normal normal(unknowns);
        for (Overlap& overlap : overlaps) {
            for (Cell& cell : overlap.cells[channel]) {
                cell.weight =
                    round == 0 ? 1.0 : robust_weight(cell.residual / cell.sigma / scale, round - 1);
                if (cell.weight == 0.0) {
                    continue;
                }
                std::vector<std::size_t> columns;
                std::vector<double> coefficients;
                for (const auto& [k, sign] :
                     {std::pair{overlap.a, 1.0}, std::pair{overlap.b, -1.0}}) {
                    const auto phi = basis(fields[k].u(cell.x), fields[k].w(cell.y));
                    for (std::size_t t = 0; t < 6; ++t) {
                        if (column[k][t] < unknowns) {
                            columns.push_back(column[k][t]);
                            coefficients.push_back(sign * phi[t]);
                        }
                    }
                }
                if (!columns.empty()) {
                    normal.add(columns, coefficients, -cell.value,
                               cell.weight / (cell.sigma * cell.sigma));
                }
            }
        }
        for (std::size_t k = 0; k < count; ++k) {
            const double s = fields[k].scale[channel];
            const std::array<double, 6> prior{constant_prior,  slope_prior,     slope_prior,
                                              curvature_prior, curvature_prior, curvature_prior};
            for (std::size_t t = 0; t < 6; ++t) {
                if (column[k][t] < unknowns) {
                    const double sigma = prior[t] * s;
                    normal.a[column[k][t] * unknowns + column[k][t]] += 1.0 / (sigma * sigma);
                }
            }
        }
        const Solved solved = solve(normal, false);
        if (solved.x.empty()) {
            break;
        }
        x = solved.x;
    }
    for (std::size_t k = 0; k < count; ++k) {
        for (std::size_t t = 0; t < 6; ++t) {
            if (column[k][t] < unknowns) {
                result.terms[k][t] = x[column[k][t]];
            }
        }
    }
    return result;
}

/// For the mean gauge: adds to every field of the group the surface common to all of them that
/// the overlaps cannot see, so that the corrections have the least sum of squares.
void centre_backgrounds(const std::vector<Field>& fields, const std::vector<std::size_t>& group,
                        const std::vector<FreeTerms>& free,
                        std::vector<std::array<double, 6>>& terms) {
    // The terms every field of the group has free; the constant always.
    FreeTerms common{true, true, true, true, true, true};
    for (const std::size_t k : group) {
        for (std::size_t t = 0; t < 6; ++t) {
            common[t] = common[t] && free[k][t];
        }
    }
    // The surface in grid coordinates about the group's centre, in units of the first field's
    // half sides: S = s0 + s1 X + s2 Y + s3 X^2 + s4 X Y + s5 Y^2.
    double gx = 0.0;
    double gy = 0.0;
    for (const std::size_t k : group) {
        gx += fields[k].cx;
        gy += fields[k].cy;
    }
    gx /= static_cast<double>(group.size());
    gy /= static_cast<double>(group.size());
    const double hx = fields[group.front()].hx;
    const double hy = fields[group.front()].hy;
    std::vector<std::size_t> active;
    for (std::size_t t = 0; t < 6; ++t) {
        if (common[t]) {
            active.push_back(t);
        }
    }
    Normal normal(active.size());
    std::vector<std::size_t> columns(active.size());
    std::iota(columns.begin(), columns.end(), 0);
    for (const std::size_t k : group) {
        const Field& field = fields[k];
        for (int j = -2; j <= 2; ++j) {
            for (int i = -2; i <= 2; ++i) {
                const double x = field.cx + field.hx * static_cast<double>(i) / 2.0;
                const double y = field.cy + field.hy * static_cast<double>(j) / 2.0;
                const auto own = basis(field.u(x), field.w(y));
                double correction = 0.0;
                for (std::size_t t = 0; t < 6; ++t) {
                    correction += terms[k][t] * own[t];
                }
                const auto phi = basis((x - gx) / hx, (y - gy) / hy);
                std::vector<double> coefficients;
                for (const std::size_t t : active) {
                    coefficients.push_back(phi[t]);
                }
                // S should be minus the correction.
                normal.add(columns, coefficients, -correction, 1.0);
            }
        }
    }
    const Solved solved = solve(normal, false);
    if (solved.x.empty()) {
        return;
    }
    // S in each field's own coordinates: X = (cx + hx u - gx) / Hx, and so on.
    for (const std::size_t k : group) {
        const Field& field = fields[k];
        const double ax = (field.cx - gx) / hx;
        const double bx = field.hx / hx;
        const double ay = (field.cy - gy) / hy;
        const double by = field.hy / hy;
        std::array<double, 6> s{};
        for (std::size_t i = 0; i < active.size(); ++i) {
            s[active[i]] = solved.x[i];
        }
        // S(u, w) = s0 + s1 (ax + bx u) + s2 (ay + by w) + s3 (ax + bx u)^2
        //         + s4 (ax + bx u)(ay + by w) + s5 (ay + by w)^2.
        std::array<double, 6> own{};
        own[0] = s[0] + s[1] * ax + s[2] * ay + s[3] * ax * ax + s[4] * ax * ay + s[5] * ay * ay;
        own[1] = s[1] * bx + 2.0 * s[3] * ax * bx + s[4] * bx * ay;
        own[2] = s[2] * by + s[4] * ax * by + 2.0 * s[5] * ay * by;
        own[3] = s[3] * bx * bx;
        own[4] = s[4] * bx * by;
        own[5] = s[5] * by * by;
        for (std::size_t t = 0; t < 6; ++t) {
            terms[k][t] += own[t];
        }
    }
}

std::string number_list(const std::vector<std::size_t>& indices, const std::vector<Field>& fields) {
    std::string text;
    for (std::size_t i = 0; i < indices.size(); ++i) {
        text +=
            (i == 0 ? "" : (i + 1 == indices.size() ? " and " : ", ")) + fields[indices[i]].name;
    }
    return text;
}

const char* model_name(FieldBackground model) {
    switch (model) {
    case FieldBackground::constant:
        return "a constant";
    case FieldBackground::plane:
        return "a plane";
    case FieldBackground::curved:
        return "a regularised second-degree surface";
    }
    return "";
}

} // namespace

// --- The solution and its text -----------------------------------------------------------------

const FieldCorrection* FieldSolution::find(const GridBox& box) const noexcept {
    for (const FieldCorrection& field : fields) {
        if (field.box == box) {
            return &field;
        }
    }
    return nullptr;
}

double field_background(const ChannelCorrection& correction, const GridBox& box, std::int64_t x,
                        std::int64_t y) noexcept {
    const double hx = static_cast<double>(box.width) / 2.0;
    const double hy = static_cast<double>(box.height) / 2.0;
    const double u = (static_cast<double>(x - box.left) + 0.5 - hx) / (hx > 0.0 ? hx : 1.0);
    const double w = (static_cast<double>(y - box.top) + 0.5 - hy) / (hy > 0.0 ? hy : 1.0);
    const auto& b = correction.background;
    return b[0] + b[1] * u + b[2] * w + b[3] * u * u + b[4] * u * w + b[5] * w * w;
}

float corrected_sample(float value, double gain, double background) noexcept {
    if (std::isnan(value)) {
        return value;
    }
    const double result = gain * static_cast<double>(value) + background;
    constexpr auto largest = static_cast<double>(std::numeric_limits<float>::max());
    if (!(std::abs(result) > largest)) {
        return static_cast<float>(result);
    }
    return result > 0.0 ? std::numeric_limits<float>::infinity()
                        : -std::numeric_limits<float>::infinity();
}

std::string field_solution_text(const FieldSolution& solution) {
    const auto number = [](double value) { return detail::shortest_real_text(value); };
    std::string text = "grid " + number(solution.grid.centre.ra) + " " +
                       number(solution.grid.centre.dec) + " " + number(solution.grid.scale) + " " +
                       number(solution.grid.rotation);
    for (const FieldCorrection& field : solution.fields) {
        text += "\nfield " + detail::integer_text(field.box.left) + " " +
                detail::integer_text(field.box.top) + " " + std::to_string(field.box.width) + " " +
                std::to_string(field.box.height) + " " + std::to_string(field.channels.size());
        for (const ChannelCorrection& channel : field.channels) {
            text += " " + number(channel.gain);
            for (const double term : channel.background) {
                text += " " + number(term);
            }
        }
        text += " " + field.name;
    }
    return text;
}

std::optional<FieldSolution> parse_field_solution(std::string_view text, std::string& problem,
                                                  std::size_t* where) {
    FieldSolution solution;
    std::size_t offset = 0;
    bool first = true;
    const auto fail = [&](std::string message) -> std::optional<FieldSolution> {
        problem = std::move(message);
        if (where != nullptr) {
            *where = offset;
        }
        return std::nullopt;
    };
    while (offset <= text.size()) {
        const std::size_t end = std::min(text.find('\n', offset), text.size());
        std::string_view line = text.substr(offset, end - offset);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        // The words of the line, and where the rest begins after each.
        std::size_t at = 0;
        const auto word = [&line, &at]() -> std::string_view {
            while (at < line.size() && line[at] == ' ') {
                ++at;
            }
            const std::size_t start = at;
            while (at < line.size() && line[at] != ' ') {
                ++at;
            }
            return line.substr(start, at - start);
        };
        const auto real = [&]() -> std::optional<double> { return detail::parse_real(word()); };
        if (line.find_first_not_of(' ') == std::string_view::npos) {
            if (end >= text.size()) {
                break;
            }
            offset = end + 1;
            continue;
        }
        const std::string_view kind = word();
        if (first) {
            if (kind != "grid") {
                return fail("The solution begins with its grid: grid <RA> <Dec> <scale> "
                            "<rotation>.");
            }
            const auto ra = real();
            const auto dec = real();
            const auto scale = real();
            const auto rotation = real();
            if (!ra || !dec || !scale || !rotation) {
                return fail("The grid line needs four numbers: RA, Dec, scale and rotation.");
            }
            solution.grid = SkyGrid{{*ra, *dec}, *scale, *rotation};
            if (!solution.grid.valid()) {
                return fail("The grid of the solution is not valid.");
            }
            first = false;
        } else {
            if (kind != "field") {
                return fail("Each line after the grid describes a field: field <left> <top> "
                            "<width> <height> <channels>, the terms, and its name.");
            }
            FieldCorrection field;
            const auto left = detail::parse_integer(word());
            const auto top = detail::parse_integer(word());
            const auto width = detail::parse_integer(word());
            const auto height = detail::parse_integer(word());
            const auto channels = detail::parse_integer(word());
            if (!left || !top || !width || !height || !channels || *width <= 0 || *height <= 0 ||
                *channels <= 0 || *channels > 64) {
                return fail("A field line needs its box (left, top, width, height) and its "
                            "number of channels.");
            }
            field.box = GridBox{*left, *top, static_cast<std::size_t>(*width),
                                static_cast<std::size_t>(*height)};
            for (std::int64_t c = 0; c < *channels; ++c) {
                ChannelCorrection channel;
                const auto gain = real();
                if (!gain || !(*gain > 0.0)) {
                    return fail("A field line needs a gain above 0 and six background terms per "
                                "channel.");
                }
                channel.gain = *gain;
                for (double& term : channel.background) {
                    const auto value = real();
                    if (!value) {
                        return fail("A field line needs a gain and six background terms per "
                                    "channel.");
                    }
                    term = *value;
                }
                field.channels.push_back(channel);
            }
            while (at < line.size() && line[at] == ' ') {
                ++at;
            }
            field.name = std::string(line.substr(at));
            if (solution.find(field.box) != nullptr) {
                return fail("Two fields of the solution have the same box.");
            }
            solution.fields.push_back(std::move(field));
        }
        if (end >= text.size()) {
            break;
        }
        offset = end + 1;
    }
    if (first) {
        offset = 0;
        return fail("The solution is empty: apply Match Fields with Solution set to Solve.");
    }
    return solution;
}

Image correct_field(const Image& field, const FieldSolution& solution,
                    const ExecutionContext& context) {
    const auto placement = sky_grid_placement(field.metadata(), field.width(), field.height());
    if (!placement) {
        throw ProcessError(std::string(match_fields_label) +
                           " corrects a field on a sky grid, and this image lies on none: apply " +
                           std::string(sky_grid_label) +
                           " to it first, with the grid of the other fields.");
    }
    if (!placement->grid.same_as(solution.grid)) {
        throw ProcessError("This image lies on another sky grid than the fields of the solution: "
                           "apply " +
                           std::string(match_fields_label) +
                           " with Solution set to Solve, with the fields of its own mosaic.");
    }
    const FieldCorrection* correction = solution.find(placement->box);
    if (correction == nullptr) {
        throw ProcessError(
            "This image is not one of the fields of the solution (its box on the "
            "grid is " +
            std::to_string(placement->box.width) + " x " + std::to_string(placement->box.height) +
            " px at " + std::to_string(placement->box.left) + ", " +
            std::to_string(placement->box.top) + "): apply " + std::string(match_fields_label) +
            " with Solution set to Solve and this image among the fields.");
    }
    if (correction->channels.size() != field.channels()) {
        throw ProcessError("The solution holds " + std::to_string(correction->channels.size()) +
                           " channel" + (correction->channels.size() == 1 ? "" : "s") + " for " +
                           correction->name + ", and this image has " +
                           std::to_string(field.channels()) + ".");
    }
    Image result = Image::uninitialized(field.width(), field.height(), field.channels());
    const GridBox& box = placement->box;
    for (std::size_t c = 0; c < field.channels(); ++c) {
        const ChannelCorrection& channel = correction->channels[c];
        const auto source = field.plane(c);
        const auto target = result.plane(c);
        const bool identity =
            channel.gain == 1.0 && std::all_of(channel.background.begin(), channel.background.end(),
                                               [](double term) { return term == 0.0; });
        detail::parallel_for(
            field.height(), 16,
            context.part(static_cast<double>(c) / static_cast<double>(field.channels()),
                         static_cast<double>(c + 1) / static_cast<double>(field.channels())),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t j = begin; j < end; ++j) {
                    const std::size_t row = j * field.width();
                    if (identity) {
                        // Copied, so that every bit stays.
                        std::copy(source.begin() + static_cast<std::ptrdiff_t>(row),
                                  source.begin() + static_cast<std::ptrdiff_t>(row + field.width()),
                                  target.begin() + static_cast<std::ptrdiff_t>(row));
                        continue;
                    }
                    const std::int64_t y = box.top + static_cast<std::int64_t>(j);
                    for (std::size_t i = 0; i < field.width(); ++i) {
                        const std::int64_t x = box.left + static_cast<std::int64_t>(i);
                        target[row + i] = corrected_sample(source[row + i], channel.gain,
                                                           field_background(channel, box, x, y));
                    }
                }
            });
    }
    ImageMetadata metadata = field.metadata();
    // The noise of a channel in the units of the samples scales with its gain.
    for (HeaderKeyword& keyword : metadata.keywords) {
        const std::string& name = keyword.name;
        const bool noise = (name.size() == 7 && name.starts_with("NOISE")) ||
                           (name.size() == 8 && name.starts_with("MNOISE"));
        if (!noise) {
            continue;
        }
        const std::string_view digits = std::string_view(name).substr(name.size() - 2);
        if (!detail::is_digit(digits[0]) || !detail::is_digit(digits[1])) {
            continue;
        }
        const auto channel = static_cast<std::size_t>((digits[0] - '0') * 10 + (digits[1] - '0'));
        if (channel >= correction->channels.size()) {
            continue;
        }
        const double gain = correction->channels[channel].gain;
        if (auto* real = std::get_if<double>(&keyword.value)) {
            *real *= gain;
        } else if (auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            keyword.value = static_cast<double>(*integer) * gain;
        }
    }
    metadata.keywords.push_back(
        {"HISTORY", std::monostate{},
         std::string(match_fields_label) + ": " + field_correction_line(*correction)});
    result.metadata() = std::move(metadata);
    return result;
}

std::string field_correction_line(const FieldCorrection& correction) {
    std::string gains;
    std::string offsets;
    std::string slopes;
    for (const ChannelCorrection& channel : correction.channels) {
        gains += (gains.empty() ? "" : ", ") + rounded(channel.gain, 4);
        offsets += (offsets.empty() ? "" : ", ") + significant(channel.background[0]);
        slopes += (slopes.empty() ? "" : "; ") + significant(channel.background[1]) + " " +
                  significant(channel.background[2]);
    }
    return correction.name + " gain " + gains + ", offset " + offsets + ", slope across x and y " +
           slopes;
}

// --- The solution -------------------------------------------------------------------------------

std::string match_fields_problem(std::span<const FieldImage> fields) {
    const auto checked = check_fields(fields);
    if (const auto* problem = std::get_if<std::string>(&checked)) {
        return *problem;
    }
    return {};
}

FieldMatch match_fields(std::span<const FieldImage> inputs, const MatchOptions& options,
                        const ExecutionContext& context) {
    auto checked_or = check_fields(inputs);
    if (const auto* problem = std::get_if<std::string>(&checked_or)) {
        throw ProcessError(*problem);
    }
    const Checked checked = std::get<Checked>(std::move(checked_or));
    const std::size_t channels = checked.channels;
    const std::size_t count = inputs.size();
    if (options.catalogue && options.anchors.size() != count) {
        throw ProcessError(std::string(match_fields_label) +
                           ": the stars of the catalogue were not measured in every field.");
    }
    // The catalogue ties the gains; the backgrounds take the mean gauge.
    const bool mean_gauge = options.mean_gauge || options.catalogue;
    const std::vector<FieldAnchor>* anchors = options.catalogue ? &options.anchors : nullptr;
    std::size_t chosen = count;
    if (!mean_gauge && !options.reference.empty()) {
        for (std::size_t k = 0; k < count; ++k) {
            if (inputs[k].name == options.reference) {
                chosen = k;
            }
        }
        if (chosen == count) {
            throw ProcessError("The reference " + options.reference +
                               " is not among the fields: choose one of them, or the field with "
                               "the most overlaps.");
        }
    }

    // The fields, their noise and the scale of their values.
    std::vector<Field> fields;
    for (std::size_t k = 0; k < count; ++k) {
        Field field;
        field.name = inputs[k].name;
        field.image = inputs[k].image.get();
        field.box = checked.boxes[k];
        field.hx = static_cast<double>(field.box.width) / 2.0;
        field.hy = static_cast<double>(field.box.height) / 2.0;
        field.cx = static_cast<double>(field.box.left) + field.hx;
        field.cy = static_cast<double>(field.box.top) + field.hy;
        const double share = noise_share / static_cast<double>(count);
        field.noise =
            detail::field_noise(*field.image, context.part(share * static_cast<double>(k),
                                                           share * static_cast<double>(k + 1)));
        fields.push_back(std::move(field));
    }

    // The overlaps: where both have data, and their stars.
    std::vector<Overlap> overlaps;
    for (std::size_t a = 0; a < count; ++a) {
        for (std::size_t b = a + 1; b < count; ++b) {
            const GridBox common = intersected(fields[a].box, fields[b].box);
            if (common.empty()) {
                continue;
            }
            Overlap overlap;
            overlap.a = a;
            overlap.b = b;
            overlap.common = common;
            overlap.mask.assign(common.width * common.height, 1);
            for (std::size_t j = 0; j < common.height; ++j) {
                const std::int64_t y = common.top + static_cast<std::int64_t>(j);
                for (std::size_t i = 0; i < common.width; ++i) {
                    const std::int64_t x = common.left + static_cast<std::int64_t>(i);
                    const auto index = [x, y](const Field& field) {
                        return static_cast<std::size_t>(y - field.box.top) * field.box.width +
                               static_cast<std::size_t>(x - field.box.left);
                    };
                    if (detail::field_has_data(*fields[a].image, index(fields[a])) &&
                        detail::field_has_data(*fields[b].image, index(fields[b]))) {
                        overlap.mask[j * common.width + i] = 0;
                        ++overlap.pixels;
                    }
                }
            }
            if (overlap.pixels >= least_overlap_pixels) {
                overlap.cell =
                    std::clamp<std::size_t>(std::min(common.width, common.height) / 4, 8, 64);
                overlaps.push_back(std::move(overlap));
            }
        }
    }
    for (Field& field : fields) {
        // The scale of the priors: the noise, at least a thousandth of the level of the field.
        for (std::size_t c = 0; c < channels; ++c) {
            std::vector<double> sample;
            const auto plane = field.image->plane(c);
            const std::size_t stride = std::max<std::size_t>(1, plane.size() / 65536);
            for (std::size_t i = 0; i < plane.size(); i += stride) {
                if (std::isfinite(plane[i])) {
                    sample.push_back(std::abs(static_cast<double>(plane[i])));
                }
            }
            const double level = sample.empty() ? 0.0 : median_of(std::move(sample));
            field.scale.push_back(std::max({field.noise[c], 1e-3 * level, 1e-9}));
        }
    }
    for (std::size_t o = 0; o < overlaps.size(); ++o) {
        const double begin = noise_share + measure_share * static_cast<double>(o) /
                                               static_cast<double>(overlaps.size());
        const double end = noise_share + measure_share * static_cast<double>(o + 1) /
                                             static_cast<double>(overlaps.size());
        measure_overlap(overlaps[o], fields, options.gains, context.part(begin, end));
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    // The groups and their references.
    const std::vector<std::vector<std::size_t>> groups = groups_of(count, overlaps);
    std::vector<std::size_t> overlap_count(count, 0);
    std::vector<std::size_t> overlap_pixels(count, 0);
    for (const Overlap& overlap : overlaps) {
        for (const std::size_t k : {overlap.a, overlap.b}) {
            ++overlap_count[k];
            overlap_pixels[k] += overlap.pixels;
        }
    }
    std::vector<std::size_t> group_of(count, 0);
    std::vector<std::size_t> reference_of(groups.size(), count);
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const std::size_t k : groups[g]) {
            group_of[k] = g;
        }
        std::size_t best = groups[g].front();
        for (const std::size_t k : groups[g]) {
            if (k == chosen) {
                best = k;
                break;
            }
            if (overlap_count[k] > overlap_count[best] ||
                (overlap_count[k] == overlap_count[best] &&
                 overlap_pixels[k] > overlap_pixels[best])) {
                best = k;
            }
        }
        reference_of[g] = best;
    }
    // Fixed: the references, and with the mean gauge one field per group for the solution, whose
    // gauge is moved afterwards; a field alone in its group is fixed in any case.
    std::vector<bool> fixed(count, false);
    for (std::size_t g = 0; g < groups.size(); ++g) {
        fixed[reference_of[g]] = true;
    }

    FieldMatch match;
    match.solution.grid = checked.grid;
    MatchReport& report = match.report;
    report.grid = checked.grid;
    report.background = options.background;
    report.gains = options.gains;
    report.mean_gauge = mean_gauge;
    report.catalogue = options.catalogue;
    report.anchors = options.anchors;
    report.groups = groups;
    report.fields.resize(count);
    for (std::size_t k = 0; k < count; ++k) {
        MatchedField& matched = report.fields[k];
        matched.name = fields[k].name;
        matched.box = fields[k].box;
        matched.group = group_of[k];
        matched.reference = !mean_gauge && fixed[k];
        matched.noise = fields[k].noise;
    }

    // Per channel: the gains, then the cells and the backgrounds.
    std::vector<std::vector<double>> gains(count, std::vector<double>(channels, 1.0));
    std::vector<std::vector<std::array<double, 6>>> terms(
        count, std::vector<std::array<double, 6>>(channels, std::array<double, 6>{}));
    for (Overlap& overlap : overlaps) {
        overlap.cells.resize(channels);
    }
    std::vector<FreeTerms> free(count, FreeTerms{true, false, false, false, false, false});
    for (std::size_t c = 0; c < channels; ++c) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        // With the catalogue no field keeps its gain: the anchors give the scale, and the mean
        // of the logarithms of all fields' measured gains is 0, so that groups apart stay tied.
        const GainResult gain = solve_gains(
            fields, overlaps, c, options.catalogue ? std::vector<bool>(count, false) : fixed,
            options.gains, anchors);
        std::vector<double> log_gain = gain.log_gain;
        if (options.catalogue) {
            double sum = 0.0;
            std::size_t measured = 0;
            for (std::size_t k = 0; k < count; ++k) {
                if (!gain.held[k]) {
                    sum += log_gain[k];
                    ++measured;
                }
            }
            for (std::size_t k = 0; k < count && measured > 0; ++k) {
                if (!gain.held[k]) {
                    log_gain[k] -= sum / static_cast<double>(measured);
                }
            }
        } else if (options.mean_gauge) {
            for (const auto& group : groups) {
                double sum = 0.0;
                std::size_t measured = 0;
                for (const std::size_t k : group) {
                    if (!gain.held[k]) {
                        sum += log_gain[k];
                        ++measured;
                    }
                }
                if (measured > 1) {
                    for (const std::size_t k : group) {
                        if (!gain.held[k]) {
                            log_gain[k] -= sum / static_cast<double>(measured);
                        }
                    }
                }
            }
        }
        for (std::size_t k = 0; k < count; ++k) {
            gains[k][c] = std::exp(log_gain[k]);
            MatchedField& matched = report.fields[k];
            matched.gain.push_back(gains[k][c]);
            matched.gain_error.push_back(gain.error[k]);
            matched.stars.push_back(gain.stars[k]);
            matched.gain_held.push_back(gain.held[k]);
        }
        for (std::size_t o = 0; o < overlaps.size(); ++o) {
            Overlap& overlap = overlaps[o];
            const double begin =
                noise_share + measure_share +
                cells_share *
                    (static_cast<double>(c) * static_cast<double>(overlaps.size()) +
                     static_cast<double>(o)) /
                    static_cast<double>(channels * overlaps.size());
            const double end =
                begin + cells_share / static_cast<double>(channels * overlaps.size());
            overlap.cells[c] =
                measure_cells(overlap, fields, c, gains[overlap.a][c], gains[overlap.b][c],
                              context.part(begin, std::min(end, 1.0)));
        }
        if (c == 0) {
            for (std::size_t k = 0; k < count; ++k) {
                free[k] = free_terms(fields[k], k, overlaps, options.background);
            }
        }
        const BackgroundResult background = solve_backgrounds(fields, overlaps, c, fixed, free);
        std::vector<std::array<double, 6>> solved = background.terms;
        if (mean_gauge) {
            for (const auto& group : groups) {
                if (group.size() > 1) {
                    centre_backgrounds(fields, group, free, solved);
                }
            }
        }
        for (std::size_t k = 0; k < count; ++k) {
            terms[k][c] = solved[k];
            report.fields[k].background.push_back(solved[k]);
        }
    }
    for (std::size_t k = 0; k < count; ++k) {
        MatchedField& matched = report.fields[k];
        // A slope is held where the field solves its background and the slope is not free: not
        // for the reference, nor for a field alone.
        const bool solves = options.background != FieldBackground::constant &&
                            groups[group_of[k]].size() > 1 && (mean_gauge || !fixed[k]);
        matched.slope_x_held = solves && !free[k][1];
        matched.slope_y_held = solves && !free[k][2];
        if (solves && options.background == FieldBackground::curved) {
            matched.curvature_held = {!free[k][3], !free[k][4], !free[k][5]};
        }
        FieldCorrection correction;
        correction.name = fields[k].name;
        correction.box = fields[k].box;
        for (std::size_t c = 0; c < channels; ++c) {
            correction.channels.push_back(ChannelCorrection{gains[k][c], terms[k][c]});
            matched.corrected_noise.push_back(fields[k].noise[c] * gains[k][c]);
        }
        match.solution.fields.push_back(std::move(correction));
    }

    // The steps before and after, and how well the overlaps agree.
    const double steps_begin = noise_share + measure_share + cells_share;
    std::vector<double> disagreements;
    for (std::size_t o = 0; o < overlaps.size(); ++o) {
        Overlap& overlap = overlaps[o];
        const Field& a = fields[overlap.a];
        const Field& b = fields[overlap.b];
        const double share = (1.0 - steps_begin) / static_cast<double>(overlaps.size());
        const ExecutionContext part =
            context.part(steps_begin + share * static_cast<double>(o),
                         steps_begin + share * static_cast<double>(o + 1));
        const detail::OverlapDifference before =
            detail::overlap_difference(*a.image, a.box, {}, *b.image, b.box, {}, part.part(0, 0.5));
        const detail::OverlapDifference after = detail::overlap_difference(
            *a.image, a.box, match.solution.fields[overlap.a].channels, *b.image, b.box,
            match.solution.fields[overlap.b].channels, part.part(0.5, 1.0));
        std::vector<double> standardised;
        for (std::size_t c = 0; c < channels; ++c) {
            const double noise_before = std::hypot(a.noise[c], b.noise[c]);
            const double noise_after =
                std::hypot(a.noise[c] * gains[overlap.a][c], b.noise[c] * gains[overlap.b][c]);
            overlap.step_before.push_back(noise_before > 0.0 ? before.median[c] / noise_before
                                                             : nan);
            overlap.step_after.push_back(noise_after > 0.0 ? after.median[c] / noise_after : nan);
            for (const Cell& cell : overlap.cells[c]) {
                standardised.push_back(cell.residual / cell.sigma);
            }
        }
        overlap.disagreement = standardised.empty() ? 0.0 : robust_scale(standardised);
        disagreements.push_back(overlap.disagreement);
        double offsets = 0.0;
        for (const StarPair& pair : overlap.stars) {
            offsets += pair.offset * pair.offset;
        }
        MatchedOverlap matched{
            .first = overlap.a,
            .second = overlap.b,
            .pixels = overlap.pixels,
            .cells = overlap.cells.empty() ? 0 : overlap.cells[0].size(),
            .stars = overlap.stars.size(),
            .star_offset = overlap.stars.empty()
                               ? nan
                               : std::sqrt(offsets / static_cast<double>(overlap.stars.size())),
            .step_before = overlap.step_before,
            .step_after = overlap.step_after,
            .disagreement = overlap.disagreement,
            .disagrees = false};
        report.overlaps.push_back(std::move(matched));
    }
    const double typical = disagreements.empty() ? 0.0 : median_of(disagreements);
    std::vector<std::vector<bool>> disagreeing(count);
    std::vector<std::vector<double>> field_disagreements(count);
    for (MatchedOverlap& overlap : report.overlaps) {
        overlap.disagrees = overlap.disagreement > disagreement_least &&
                            overlap.disagreement > disagreement_factor * typical;
        for (const std::size_t k : {overlap.first, overlap.second}) {
            disagreeing[k].push_back(overlap.disagrees);
            field_disagreements[k].push_back(overlap.disagreement);
        }
    }
    for (std::size_t k = 0; k < count; ++k) {
        MatchedField& matched = report.fields[k];
        matched.misfit = field_disagreements[k].empty() ? 0.0 : median_of(field_disagreements[k]);
        matched.fits_no_neighbour =
            disagreeing[k].size() >= 2 &&
            std::all_of(disagreeing[k].begin(), disagreeing[k].end(), [](bool d) { return d; });
    }

    // What a user should not miss.
    for (std::size_t g = 1; g < groups.size(); ++g) {
        if (options.catalogue) {
            report.cautions.push_back(
                number_list(groups[g], fields) +
                (groups[g].size() == 1
                     ? " overlaps no other field: the catalogue sets its gain, and it keeps its "
                       "background."
                     : " overlap each other but none of the other fields: the catalogue ties "
                       "their gains to the rest, and their backgrounds are matched as a group of "
                       "their own, with the mean of the group."));
            continue;
        }
        report.cautions.push_back(
            number_list(groups[g], fields) +
            (groups[g].size() == 1 ? " overlaps no other field: it keeps its values."
                                   : " overlap each other but none of the other fields: they "
                                     "are matched as a group of their own, " +
                                         fields[reference_of[g]].name +
                                         (options.mean_gauge ? " with the mean of the group"
                                                             : " keeping its values") +
                                         ". Their brightness against the rest stays as it was."));
    }
    if (options.gains) {
        std::vector<std::size_t> held_few;
        std::vector<std::size_t> held_loose;
        for (std::size_t k = 0; k < count; ++k) {
            const MatchedField& matched = report.fields[k];
            if (fixed[k] && !mean_gauge) {
                continue;
            }
            if (groups[group_of[k]].size() == 1 && !options.catalogue) {
                continue;
            }
            bool few = false;
            bool loose = false;
            for (std::size_t c = 0; c < channels; ++c) {
                if (matched.gain_held[c]) {
                    (matched.stars[c] < gain_star_minimum ? few : loose) = true;
                }
            }
            if (few) {
                held_few.push_back(k);
            } else if (loose) {
                held_loose.push_back(k);
            }
        }
        if (!held_few.empty()) {
            report.cautions.push_back(
                "The gain of " + number_list(held_few, fields) +
                " stays 1: their overlaps hold fewer than " + std::to_string(gain_star_minimum) +
                " stars that can be measured in both fields (narrowband data, or small "
                "overlaps). Only the background is matched there.");
        }
        if (!held_loose.empty()) {
            report.cautions.push_back("The gain of " + number_list(held_loose, fields) +
                                      " stays 1: the stars of their overlaps do not pin it to " +
                                      rounded(100.0 * gain_error_limit, 0) + " %.");
        }
    }
    for (std::size_t k = 0; k < count; ++k) {
        if (report.fields[k].fits_no_neighbour) {
            report.cautions.push_back(
                fields[k].name + " fits none of its neighbours after the matching (misfit " +
                rounded(report.fields[k].misfit, 1) +
                "): its background has a shape the model does not hold, or the field is "
                "damaged (clouds, a bad flat). Look at it, or leave it out of the mosaic.");
        }
    }
    context.report_progress(1.0);
    return match;
}

std::vector<std::string> match_report_lines(const MatchReport& report) {
    std::vector<std::string> lines;
    std::string gauge;
    if (report.catalogue) {
        gauge = "the stars of the catalogue tie the gains, whose mean is 1, and the mean of the "
                "backgrounds is none";
    } else if (report.mean_gauge) {
        gauge = "no field keeps its values: the mean of the corrections is none";
    } else {
        for (const MatchedField& field : report.fields) {
            if (field.reference && field.group == 0) {
                gauge = field.name + " keeps its values";
            }
        }
    }
    lines.push_back(
        std::string(match_fields_label) + ": " + std::to_string(report.fields.size()) +
        " fields, " + std::to_string(report.overlaps.size()) + " overlap" +
        (report.overlaps.size() == 1 ? "" : "s") + "; " +
        (report.gains ? "gains from the stars of the overlaps, " : "gains held at 1, ") +
        "background " + model_name(report.background) + " per field; " + gauge + ".");
    for (const MatchedField& field : report.fields) {
        std::string line = field.name + ":";
        if (field.reference) {
            line += " the reference;";
        }
        std::vector<double> errors;
        for (std::size_t c = 0; c < field.gain.size(); ++c) {
            errors.push_back(std::isfinite(field.gain_error[c]) ? 100.0 * field.gain_error[c]
                                                                : nan);
        }
        line +=
            " gain " + list_text(field.gain, 4) + " (error " + list_text(errors, 2) + " %, stars ";
        for (std::size_t c = 0; c < field.stars.size(); ++c) {
            line += (c == 0 ? "" : ", ") + std::to_string(field.stars[c]) +
                    (field.gain_held[c] && !field.reference ? " held" : "");
        }
        const auto index = static_cast<std::size_t>(&field - report.fields.data());
        if (report.catalogue && index < report.anchors.size()) {
            line += "; " + std::to_string(report.anchors[index].stars) + " catalogue stars";
        }
        line += ");";
        std::vector<double> offsets;
        std::vector<double> slopes_x;
        std::vector<double> slopes_y;
        for (const auto& terms : field.background) {
            offsets.push_back(terms[0]);
            slopes_x.push_back(terms[1]);
            slopes_y.push_back(terms[2]);
        }
        line += " offset " + list_text(offsets, -1);
        if (report.background != FieldBackground::constant) {
            line += ", slope across x " + list_text(slopes_x, -1) + ", across y " +
                    list_text(slopes_y, -1);
        }
        if (report.background == FieldBackground::curved) {
            std::vector<double> curvature;
            for (const auto& terms : field.background) {
                curvature.push_back(
                    std::max({std::abs(terms[3]), std::abs(terms[4]), std::abs(terms[5])}));
            }
            line += ", curvature up to " + list_text(curvature, -1);
        }
        if (field.slope_x_held || field.slope_y_held) {
            line += std::string("; held at 0 for want of overlaps on both sides: ") +
                    (field.slope_x_held && field.slope_y_held ? "the slopes across x and y"
                     : field.slope_x_held                     ? "the slope across x"
                                                              : "the slope across y");
        }
        std::vector<std::string> bends;
        for (std::size_t t = 0; t < field.curvature_held.size(); ++t) {
            if (field.curvature_held[t]) {
                bends.emplace_back(std::array{"x^2", "x y", "y^2"}[t]);
            }
        }
        for (std::size_t i = 0; i < bends.size(); ++i) {
            line += (i == 0                  ? "; curvature held at 0: "
                     : i + 1 == bends.size() ? " and "
                                             : ", ") +
                    bends[i];
        }
        line += "; noise " + list_text(field.noise, -1) + " before, " +
                list_text(field.corrected_noise, -1) + " after; misfit " +
                rounded(field.misfit, 2) + ".";
        lines.push_back(std::move(line));
    }
    for (const MatchedOverlap& overlap : report.overlaps) {
        std::string line =
            report.fields[overlap.first].name + " and " + report.fields[overlap.second].name +
            ": " + std::to_string(overlap.pixels) + " px, " + std::to_string(overlap.cells) +
            " cells, " + std::to_string(overlap.stars) + " star pairs";
        if (overlap.stars > 0) {
            line += " " + rounded(overlap.star_offset, 3) + " px apart (root mean square)";
        }
        line += "; step " + list_text(overlap.step_before, 2) + " times the noise before, " +
                list_text(overlap.step_after, 2) + " after; disagreement " +
                rounded(overlap.disagreement, 2) +
                (overlap.disagrees ? ": the two fields disagree here." : ".");
        lines.push_back(std::move(line));
    }
    return lines;
}

MatchOptions match_options(const ParameterSet& parameters) {
    MatchOptions options;
    options.gains = parameters.boolean("gains");
    const std::string& model = parameters.choice("background");
    options.background = model == "constant" ? FieldBackground::constant
                         : model == "curved" ? FieldBackground::curved
                                             : FieldBackground::plane;
    const std::string& reference = parameters.choice("reference");
    // The catalogue ties the gains; without gains only its gauge of the backgrounds is left.
    options.catalogue = reference == "catalogue" && options.gains;
    options.mean_gauge = reference == "mean" || (reference == "catalogue" && !options.gains);
    if (reference == "field") {
        options.reference = parameters.text("reference_field");
        // Spaces around a name do not count, as in the list of fields.
        while (!options.reference.empty() && options.reference.back() == ' ') {
            options.reference.pop_back();
        }
        options.reference.erase(0, options.reference.find_first_not_of(' '));
    }
    return options;
}

std::vector<FieldImage> named_field_images(const ParameterSet& parameters,
                                           const ExecutionContext& context) {
    const std::vector<std::string> names = field_names(parameters.text(fields_parameter));
    if (names.empty()) {
        throw ProcessError(std::string(match_fields_label) +
                           ": choose the fields to match, the open images on one sky grid.");
    }
    if (!context.images) {
        throw ProcessError(std::string(match_fields_label) +
                           " reads its fields, and no images were given to read.");
    }
    std::vector<FieldImage> fields;
    for (const std::string& name : names) {
        std::shared_ptr<const Image> image = context.images(name);
        if (!image) {
            throw ProcessError(std::string(match_fields_label) + " reads the image " + name +
                               ", which is not open.");
        }
        std::shared_ptr<const ImageMetadata> header;
        if (context.headers) {
            if (const auto read = context.headers(name)) {
                header = std::shared_ptr<const ImageMetadata>(read, &read->metadata);
            }
        }
        fields.push_back(FieldImage{name, std::move(image), std::move(header)});
    }
    return fields;
}

} // namespace starbench
