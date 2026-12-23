// SPDX-License-Identifier: GPL-3.0-or-later

// The reprojection of a field onto a sky grid (starbench/sky_mosaic.h,
// reproject_to_sky_grid). docs/architecture.md, section "Mosaics", describes the method.
//
// Each pixel centre p of the box goes to the sky by the grid's solution and from there to the
// field's pixel q by the field's solution, its SIP distortion included (sky_to_pixel inverts it
// exactly). That map is computed exactly on a lattice of 16 pixels of the box and bilinearly in
// between, as the resampling of registered frames does with its distortion
// (src/frames/registration.cpp); where a corner of a cell has no image in the field, every pixel
// of the cell is computed exactly. The field is interpolated at q with the kernels of the layer
// transforms (sampling/interpolation.h): Lanczos-3 by default, with the clamp against ringing and
// the ringing limit of ResamplingOptions (0.3), its light given back to the pixels near by
// (sampling/clamped_light.h, with the widest reach of the cells); where the grid is coarser than
// the field the kernel is widened by the local derivative of the map (one value per cell, from
// its corners), so that the result is filtered and not aliased. Samples are interpolated, not
// summed: a value stays a surface brightness. Pixels whose source lies outside the field, or on a
// sample without data, have no data (NaN, or 0 for a mask).
//
// A correction of the placement (PlacementCorrection, from the stars of the overlaps) enters
// the map before the field's solution: the place p of the grid shows what the solution puts at
// q, where q + D(q) = p, so that the field is resampled once with the correction.
//
// The map from the box to the field is the one of the montage reprojection in Siril 1.4
// (GPL-3.0-or-later, src/registration/applyreg.c) and of SWarp (E. Bertin, its user guide), which
// go from the output pixel to the input; no code of either is used.

#include <starbench/flux_scale.h>
#include <starbench/sky_mosaic.h>

#include "mosaic/overlap_step.h"
#include "process/parallel.h"
#include "sampling/clamped_light.h"
#include "sampling/interpolation.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace starbench {

namespace {

/// The spacing in pixels of the lattice on which the map is computed exactly.
constexpr std::size_t lattice_step = 16;

/// Rows of the result per block of the resampling loop.
constexpr std::size_t rows_per_block = 4;

/// A point of the lattice: where it lies in the field, if anywhere.
struct LatticePoint {
    double x = 0.0;
    double y = 0.0;
    bool known = false;
};

std::string rounded(double value, int decimals) {
    const double factor = std::pow(10.0, decimals);
    const double r = std::round(value * factor) / factor;
    return detail::shortest_real_text(r == 0.0 ? 0.0 : r);
}

HeaderKeyword* find_keyword(ImageMetadata& metadata, std::string_view name) {
    for (auto keyword = metadata.keywords.rbegin(); keyword != metadata.keywords.rend();
         ++keyword) {
        if (keyword->name == name) {
            return &*keyword;
        }
    }
    return nullptr;
}

/// Multiplies a numeric keyword by the factor; text and other values stay.
void scale_keyword(HeaderKeyword& keyword, double factor) {
    if (auto* real = std::get_if<double>(&keyword.value)) {
        *real *= factor;
    } else if (auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
        keyword.value = static_cast<double>(*integer) * factor;
    }
}

/// The pixel size and pixel scale keywords of a field whose pixels became factor times as large
/// on the sky.
void scale_pixel_keywords(ImageMetadata& metadata, double factor) {
    for (const std::string_view name :
         {"XPIXSZ", "YPIXSZ", "PIXSIZE1", "PIXSIZE2", "PIXSCALE", "SCALE"}) {
        if (HeaderKeyword* keyword = find_keyword(metadata, name); keyword != nullptr) {
            scale_keyword(*keyword, factor);
        }
    }
}

void check_options(const ReprojectionOptions& options) {
    if (interpolation_identifier(options.interpolation).empty()) {
        throw ParameterError("interpolation",
                             "the interpolation must be nearest, bilinear, bicubic or lanczos3");
    }
    if (!(options.ringing_limit >= 0.0 && options.ringing_limit <= 1.0)) {
        throw ParameterError("ringing_limit", detail::shortest_real_text(options.ringing_limit) +
                                                  " is outside the allowed range 0 to 1");
    }
}

/// Copies a field that lies on the grid already into the box.
void copy_into_box(const Image& field, const GridBox& from, const GridBox& box, float missing,
                   Image& result, const ExecutionContext& context) {
    const std::size_t channels = field.channels();
    detail::parallel_for(
        box.height, rows_per_block * 16, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t j = begin; j < end; ++j) {
                const std::int64_t y = box.top + static_cast<std::int64_t>(j);
                for (std::size_t i = 0; i < box.width; ++i) {
                    const std::int64_t x = box.left + static_cast<std::int64_t>(i);
                    const bool inside =
                        x >= from.left && x < from.right() && y >= from.top && y < from.bottom();
                    const std::size_t source =
                        inside ? static_cast<std::size_t>(y - from.top) * from.width +
                                     static_cast<std::size_t>(x - from.left)
                               : 0;
                    for (std::size_t c = 0; c < channels; ++c) {
                        float value = inside ? field.plane(c)[source] : missing;
                        if (!std::isfinite(value) && missing == 0.0F) {
                            value = 0.0F;
                        }
                        result.plane(c)[j * box.width + i] = value;
                    }
                }
            }
        });
}

/// The place of the grid whose content the correction moves to the place (x, y): the
/// solution q of q + D(q) = (x, y), by a few steps of q = (x, y) - D(q). The displacement
/// changes by far less than a pixel per pixel, so that each step shrinks the error by that
/// factor.
PixelPosition uncorrected(const PlacementCorrection& correction, double x, double y) noexcept {
    PixelPosition q{x, y};
    for (int round = 0; round < 3; ++round) {
        const PixelPosition d = correction.displacement(q.x, q.y);
        q = PixelPosition{x - d.x, y - d.y};
    }
    return q;
}

/// Resamples the field into the box by the map from the grid to the field, with the correction
/// of the placement where there is one.
void resample_into_box(const Image& field, const WorldCoordinates& field_solution,
                       const SkyGrid& grid, const GridBox& box, const ReprojectionOptions& options,
                       float missing, Image& result, const ExecutionContext& context) {
    const WorldCoordinates grid_solution = grid.solution();
    const PlacementCorrection* correction =
        options.correction && !options.correction->none() ? &*options.correction : nullptr;
    const std::size_t width = box.width;
    const std::size_t height = box.height;
    const std::size_t channels = field.channels();
    const std::size_t field_width = field.width();
    const std::size_t field_height = field.height();
    const auto width_d = static_cast<double>(field_width);
    const auto height_d = static_cast<double>(field_height);

    // The map of a position of the box (its own pixel coordinates) into the field, exactly.
    const auto exact = [&](double px, double py) -> std::optional<PixelPosition> {
        PixelPosition place{px + static_cast<double>(box.left), py + static_cast<double>(box.top)};
        if (correction != nullptr) {
            place = uncorrected(*correction, place.x, place.y);
        }
        return field_solution.sky_to_pixel(grid_solution.pixel_to_sky(place));
    };

    const std::size_t columns = width / lattice_step + 2;
    const std::size_t rows = height / lattice_step + 2;
    std::vector<LatticePoint> lattice(columns * rows);
    // Each point alone, so that the threads do not change it.
    detail::parallel_for(rows, 1, context.part(0.0, 0.1), [&](std::size_t begin, std::size_t end) {
        for (std::size_t r = begin; r < end; ++r) {
            for (std::size_t c = 0; c < columns; ++c) {
                const auto q = exact(static_cast<double>(c * lattice_step),
                                     static_cast<double>(r * lattice_step));
                lattice[r * columns + c] =
                    q ? LatticePoint{q->x, q->y, std::isfinite(q->x) && std::isfinite(q->y)}
                      : LatticePoint{};
            }
        }
    });

    const Interpolation interpolation = options.interpolation;
    const bool clamp =
        interpolation == Interpolation::bicubic || interpolation == Interpolation::lanczos3;
    const double limit = options.ringing_limit;
    const bool limited = clamp && limit < 1.0;
    const auto widen = [&](double a, double b) {
        return interpolation == Interpolation::nearest ? 1.0 : std::max(1.0, std::hypot(a, b));
    };
    const auto step = static_cast<double>(lattice_step);

    // The light the clamp changes, given back after the first pass (sampling/clamped_light.h)
    // within the widest reach of the cells of the lattice. Until then a pixel without data is
    // NaN, so that it takes no part. A mask or the selection of a document keeps the plain
    // clamp (ExecutionContext::mask): its values weigh, they are not light.
    std::optional<detail::ClampedLight> clamped;
    detail::LightReach reach{1, 1};
    if (clamp && !context.mask) {
        clamped.emplace(width, height, channels);
        const double radius = detail::kernel_radius(interpolation);
        reach = detail::light_reach(radius, 1.0, 1.0, {1.0, 0.0, 0.0, 1.0});
        for (std::size_t r = 0; r + 1 < rows; ++r) {
            for (std::size_t c = 0; c + 1 < columns; ++c) {
                const LatticePoint& a = lattice[r * columns + c];
                const LatticePoint& b = lattice[r * columns + c + 1];
                const LatticePoint& d = lattice[(r + 1) * columns + c];
                const LatticePoint& e = lattice[(r + 1) * columns + c + 1];
                if (!(a.known && b.known && d.known && e.known)) {
                    continue;
                }
                const std::array<double, 4> derivative{((b.x - a.x) + (e.x - d.x)) / (2.0 * step),
                                                       ((d.x - a.x) + (e.x - b.x)) / (2.0 * step),
                                                       ((b.y - a.y) + (e.y - d.y)) / (2.0 * step),
                                                       ((d.y - a.y) + (e.y - b.y)) / (2.0 * step)};
                reach = detail::wider(
                    reach, detail::light_reach(radius, widen(derivative[0], derivative[1]),
                                               widen(derivative[2], derivative[3]), derivative));
            }
        }
    }
    const float first_missing = clamped ? std::numeric_limits<float>::quiet_NaN() : missing;

    detail::parallel_for(
        height, rows_per_block, context.part(0.1, clamped ? 0.95 : 1.0),
        [&](std::size_t begin, std::size_t end) {
            detail::Taps column_taps;
            detail::Taps row_taps;
            for (std::size_t j = begin; j < end; ++j) {
                const double py = static_cast<double>(j) + 0.5;
                const std::size_t r = std::min(static_cast<std::size_t>(py / step), rows - 2);
                const double fy = py / step - static_cast<double>(r);
                for (std::size_t i = 0; i < width; ++i) {
                    const std::size_t pixel = j * width + i;
                    const double px = static_cast<double>(i) + 0.5;
                    const std::size_t c =
                        std::min(static_cast<std::size_t>(px / step), columns - 2);
                    const double fx = px / step - static_cast<double>(c);
                    const LatticePoint& a = lattice[r * columns + c];
                    const LatticePoint& b = lattice[r * columns + c + 1];
                    const LatticePoint& d = lattice[(r + 1) * columns + c];
                    const LatticePoint& e = lattice[(r + 1) * columns + c + 1];
                    double qx = 0.0;
                    double qy = 0.0;
                    double widen_x = 1.0;
                    double widen_y = 1.0;
                    bool known = false;
                    if (a.known && b.known && d.known && e.known) {
                        qx = (1.0 - fy) * ((1.0 - fx) * a.x + fx * b.x) +
                             fy * ((1.0 - fx) * d.x + fx * e.x);
                        qy = (1.0 - fy) * ((1.0 - fx) * a.y + fx * b.y) +
                             fy * ((1.0 - fx) * d.y + fx * e.y);
                        // The derivative of the map over the cell, from its corners.
                        const double dxdx = ((b.x - a.x) + (e.x - d.x)) / (2.0 * step);
                        const double dxdy = ((d.x - a.x) + (e.x - b.x)) / (2.0 * step);
                        const double dydx = ((b.y - a.y) + (e.y - d.y)) / (2.0 * step);
                        const double dydy = ((d.y - a.y) + (e.y - b.y)) / (2.0 * step);
                        widen_x = widen(dxdx, dxdy);
                        widen_y = widen(dydx, dydy);
                        known = true;
                    } else if (const auto q = exact(px, py)) {
                        qx = q->x;
                        qy = q->y;
                        known = std::isfinite(qx) && std::isfinite(qy);
                    }
                    if (!(known && qx >= 0.0 && qx < width_d && qy >= 0.0 && qy < height_d)) {
                        for (std::size_t k = 0; k < channels; ++k) {
                            result.plane(k)[pixel] = first_missing;
                        }
                        continue;
                    }
                    detail::axis_taps(interpolation, qx, widen_x, field_width, column_taps);
                    detail::axis_taps(interpolation, qy, widen_y, field_height, row_taps);
                    const auto nearest_column = static_cast<std::size_t>(qx);
                    const auto nearest_row = static_cast<std::size_t>(qy);
                    // The samples nearest the source point, for the ringing limit.
                    const detail::RingingBox nearest =
                        limited ? detail::ringing_box(qx, qy, widen_x, widen_y, field_width,
                                                      field_height)
                                : detail::RingingBox{};
                    for (std::size_t k = 0; k < channels; ++k) {
                        const float* source = field.plane(k).data();
                        double value = 0.0;
                        if (interpolation == Interpolation::nearest) {
                            value = source[nearest_row * field_width + nearest_column];
                        } else if (clamp) {
                            std::array<double, 2> range{};
                            const double raw = detail::interpolate_known<false, true>(
                                source, field_width, column_taps, row_taps, nearest_column,
                                nearest_row, range.data());
                            double lower = 0.0;
                            value = detail::ringing_limited(raw, range.data(), limit, source,
                                                            field_width, nearest, lower);
                            if (clamped) {
                                clamped->note(k, j, i, raw, value, std::min(lower, value));
                            }
                        } else {
                            value = detail::interpolate_known<false>(source, field_width,
                                                                     column_taps, row_taps,
                                                                     nearest_column, nearest_row);
                        }
                        auto sample = static_cast<float>(value);
                        if (!std::isfinite(sample)) {
                            sample = first_missing;
                        }
                        result.plane(k)[pixel] = sample;
                    }
                }
            }
        });
    if (!clamped) {
        return;
    }
    std::vector<float*> planes(channels);
    for (std::size_t k = 0; k < channels; ++k) {
        planes[k] = result.plane(k).data();
    }
    clamped->give_back(planes, reach, context.part(0.95, 1.0));
    if (!std::isnan(missing)) {
        for (float* plane : planes) {
            std::replace_if(
                plane, plane + width * height, [](float v) { return std::isnan(v); }, missing);
        }
    }
}

} // namespace

PixelPosition PlacementCorrection::displacement(double grid_x, double grid_y) const noexcept {
    const double hx = static_cast<double>(box.width) / 2.0;
    const double hy = static_cast<double>(box.height) / 2.0;
    const double u = (grid_x - static_cast<double>(box.left) - hx) / (hx > 0.0 ? hx : 1.0);
    const double w = (grid_y - static_cast<double>(box.top) - hy) / (hy > 0.0 ? hy : 1.0);
    const std::array<double, 6> b{1.0, u, w, u * u, u * w, w * w};
    double dx = 0.0;
    double dy = 0.0;
    for (std::size_t t = 0; t < b.size(); ++t) {
        dx += x[t] * b[t];
        dy += y[t] * b[t];
    }
    return PixelPosition{dx, dy};
}

bool PlacementCorrection::none() const noexcept {
    return std::all_of(x.begin(), x.end(), [](double t) { return t == 0.0; }) &&
           std::all_of(y.begin(), y.end(), [](double t) { return t == 0.0; });
}

namespace detail {

Image grid_crop(const Image& field, const FieldOutline& outline, const SkyGrid& grid,
                const GridBox& box, Interpolation interpolation, const ExecutionContext& context) {
    Image result = Image::uninitialized(box.width, box.height, field.channels());
    const float missing = std::numeric_limits<float>::quiet_NaN();
    if (outline.placement && outline.placement->grid.same_as(grid)) {
        copy_into_box(field, outline.placement->box, box, missing, result, context);
    } else {
        ReprojectionOptions options;
        options.interpolation = interpolation;
        resample_into_box(field, outline.solution, grid, box, options, missing, result, context);
    }
    return result;
}

} // namespace detail

Image reproject_to_sky_grid(const Image& field, std::string_view name, const SkyGrid& grid,
                            const ReprojectionOptions& options, const ExecutionContext& context) {
    check_options(options);
    if (!grid.valid()) {
        throw ParameterError("the sky grid is not valid: its centre, scale or rotation is out of "
                             "range");
    }
    if (field.empty()) {
        throw ProcessError(std::string(name) + " has no pixels to reproject.");
    }
    for (const HeaderKeyword& keyword : field.metadata().keywords) {
        if (keyword.name == "BAYERPAT" && field.channels() == 1) {
            throw ProcessError(std::string(name) +
                               " is raw data of a colour filter array (its header names the "
                               "pattern): resampling would mix its colours. Debayer it first.");
        }
    }
    const FieldOutline outline =
        field_outline(name, field.metadata(), field.width(), field.height());
    if (const std::string note = read_world_coordinates(field.metadata()).note; !note.empty()) {
        context.report_caution(std::string(name) + ": " + note + ".");
    }
    const bool on_grid = outline.placement && outline.placement->grid.same_as(grid);
    const PlacementCorrection* correction =
        options.correction && !options.correction->none() ? &*options.correction : nullptr;
    if (on_grid && correction != nullptr) {
        throw ProcessError(std::string(name) +
                           " lies on this sky grid already, and a correction of its placement "
                           "would resample it a second time. Undo its reprojection and "
                           "reproject it from its own pixels with the correction.");
    }
    const GridBox box = options.box ? *options.box : field_box(grid, outline, correction);
    if (box.empty()) {
        throw ProcessError("The box of " + std::string(name) + " on the sky grid is empty.");
    }
    if (!on_grid && outline.solution.mirrored()) {
        context.report_caution(std::string(name) +
                               " is mirrored against the sky; the sky grid never is, so the "
                               "field came onto it the right way round.");
    }
    const float missing =
        options.zero_without_data ? 0.0F : std::numeric_limits<float>::quiet_NaN();
    Image result = Image::uninitialized(box.width, box.height, field.channels());
    if (on_grid) {
        copy_into_box(field, outline.placement->box, box, missing, result, context);
    } else {
        resample_into_box(field, outline.solution, grid, box, options, missing, result, context);
    }

    // The header: the solution of the box, the record of the grid, the pixel size.
    ImageMetadata metadata = field.metadata();
    const double field_scale = on_grid ? grid.scale : outline.solution.pixel_scale();
    const double factor = grid.scale / field_scale;
    if (!on_grid) {
        scale_pixel_keywords(metadata, factor);
        rescale_flux_scale(metadata, factor);
    }
    write_sky_grid(metadata, grid, box);
    const auto history = [&metadata](std::string text) {
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(text)});
    };
    history("Reproject to Sky Grid: centre RA " + rounded(grid.centre.ra, 6) + ", Dec " +
            rounded(grid.centre.dec, 6) + " deg, " + rounded(grid.scale, 4) +
            " arcsec/px, rotation " + rounded(grid.rotation, 4) + " deg");
    history("box at " + std::to_string(box.left) + ", " + std::to_string(box.top) + ", " +
            std::to_string(box.width) + " x " + std::to_string(box.height) + " px of the grid");
    if (on_grid) {
        history("copied: the field lay on this grid already");
    } else {
        std::string resampled =
            "resampled with " + std::string(interpolation_identifier(options.interpolation));
        if (options.ringing_limit < 1.0 && (options.interpolation == Interpolation::bicubic ||
                                            options.interpolation == Interpolation::lanczos3)) {
            resampled += ", ringing limit " + detail::shortest_real_text(options.ringing_limit);
        }
        history(resampled + " from " + rounded(field_scale, 4) +
                " arcsec/px; values are surface "
                "brightness");
        if (correction != nullptr) {
            const PixelPosition centre =
                correction->displacement(static_cast<double>(correction->box.left) +
                                             static_cast<double>(correction->box.width) / 2.0,
                                         static_cast<double>(correction->box.top) +
                                             static_cast<double>(correction->box.height) / 2.0);
            history("placement refined from the stars of the overlaps: moved by " +
                    rounded(centre.x, 3) + ", " + rounded(centre.y, 3) +
                    " px of the grid at the centre");
        }
        if (std::abs(factor - 1.0) > 1e-9) {
            history("a sum over an area is " + rounded(1.0 / (factor * factor), 6) +
                    " times that of the field");
        }
    }
    result.metadata() = std::move(metadata);
    return result;
}

} // namespace starbench
