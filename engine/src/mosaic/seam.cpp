// SPDX-License-Identifier: GPL-3.0-or-later

// The seam lines of Join Fields (mosaic/seam.h). docs/architecture.md, section "Mosaics",
// describes the method.
//
// Every pixel of the canvas gets the field it comes from, by flooding from markers. A pixel that
// one field covers alone is that field's. In an overlap, each field's depth is its distance from
// the edge of its data (a distance transform of its data on cells of 8 x 8 pixels, interpolated
// bilinearly); where the deepest field is deeper than the next by more than seam_reach, the pixel
// is the deepest field's. The rest, a corridor of up to twice seam_reach across the middle of
// every overlap, is flooded from those markers in the order of a level: the fronts of the fields
// take the pixels of the lowest level first, a pixel taken by the front that reaches it first
// and only where its field has data. The lines lie where the fronts meet, which the flooding puts
// on the highest levels: the level is high where the two deepest fields agree (the mean of their
// difference over 3 x 3 pixels is small against its noise) and towards the middle of the
// overlap. Stars (discs of 2 FWHM + 2 pixels, twice that for a saturated star, widened by half
// the band, found in both fields of every overlap) are basins: the level rises from 0 at a star
// to star_levels at the rim of its disc, below every level near the middle of the overlap, so as
// a rule the first front to reach a disc, or a group of discs that touch, takes all of it before
// any other front moves on. Far from the middle, where the fields disagree, the level can be as
// low as in a disc, and another front can move first. A group that reaches the parts of two fields
// that one field covers alone is shared, along its lowest ridge between stars. Within seam_band +
// 8 pixels of the edge of the shallower field's data where the deeper one goes on, the level is
// edge_level, just above the discs: the deeper field's front takes that strip first, so no line
// runs along the edge of a field's data. Pixels that no front reaches (a pocket a field's front
// cannot enter for want of data) take the deepest field with data there. Any number of fields meet
// this way, corners of 2 x 2 and 3 x 3 included: every pixel with data gets exactly one field that
// has data there, so there are no holes.
//
// The band: a pixel within seam_band / 2 + 1 of another field's part mixes the fields by shares
// smooth_step((seam_band / 2 + delta) / seam_band), delta the signed distance to the line, which
// sum to 1 across a straight line; Join Fields multiplies them by the noise weights.
//
// The flooding is the watershed by flooding from markers of F. Meyer and S. Beucher,
// "Morphological segmentation", Journal of Visual Communication and Image Representation 1
// (1990), 21-46, with a bucket queue; its use for the seams of a mosaic is that of P. Soille,
// "Morphological image compositing", IEEE Transactions on Pattern Analysis and Machine
// Intelligence 28 (2006), 673-683. The distance transform is that of P. F. Felzenszwalb and D. P.
// Huttenlocher, "Distance transforms of sampled functions", Theory of Computing 8 (2012),
// 415-428.

#include "mosaic/seam.h"

#include <starbench/star_measurement.h>

#include "mosaic/least_squares.h"
#include "mosaic/overlap_step.h"
#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <vector>

namespace starbench::detail {

namespace {

constexpr std::uint16_t star_mark = 0x8000;
constexpr std::uint16_t field_bits = 0x3FFF;
/// The levels of the discs of the stars: from 0 at a star's place to this at the rim.
constexpr double star_levels = 127.0;
/// The level next to the edge of the shallower field's data: above the discs, so that a front
/// that enters a group of touching discs from there takes the whole group.
constexpr std::size_t edge_level = static_cast<std::size_t>(star_levels) + 1;
/// The side of the cells by which the discs of the stars are found.
constexpr std::size_t star_cell = 64;
/// The side of the cells of the distance transform of each field's data.
constexpr std::size_t coarse = 8;
/// The levels of the flooding.
constexpr std::size_t levels = 1024;
/// How close to the edge of the shallower field's data no line runs.
constexpr double edge_room = seam_band + 8.0;
/// The reach of the band in whole pixels.
constexpr std::int64_t band_reach = static_cast<std::int64_t>(seam_band / 2.0) + 1;

/// The cubic Hermite step of D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach",
/// chapter 2.
double smooth_step(double t) { return t * t * (3.0 - 2.0 * t); }

/// A field's depth: the distance from the edge of its data on cells, in pixels.
struct Depth {
    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<float> d;

    /// The depth at a pixel of the field's box.
    [[nodiscard]] double at(std::size_t i, std::size_t j) const noexcept {
        const double cx = std::clamp((static_cast<double>(i) + 0.5) / coarse - 0.5, 0.0,
                                     static_cast<double>(width - 1));
        const double cy = std::clamp((static_cast<double>(j) + 0.5) / coarse - 0.5, 0.0,
                                     static_cast<double>(height - 1));
        const auto x0 = static_cast<std::size_t>(cx);
        const auto y0 = static_cast<std::size_t>(cy);
        const std::size_t x1 = std::min(x0 + 1, width - 1);
        const std::size_t y1 = std::min(y0 + 1, height - 1);
        const double fx = cx - static_cast<double>(x0);
        const double fy = cy - static_cast<double>(y0);
        const double top = (1.0 - fx) * d[y0 * width + x0] + fx * d[y0 * width + x1];
        const double bottom = (1.0 - fx) * d[y1 * width + x0] + fx * d[y1 * width + x1];
        return (1.0 - fy) * top + fy * bottom;
    }
};

Depth depth_of(const SeamField& field, const ExecutionContext& context) {
    Depth depth;
    const GridBox& box = field.box;
    depth.width = (box.width + coarse - 1) / coarse;
    depth.height = (box.height + coarse - 1) / coarse;
    constexpr float far = 1e12F;
    std::vector<float> f(depth.width * depth.height, far);
    parallel_for(depth.height, 4, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t cy = begin; cy < end; ++cy) {
            for (std::size_t cx = 0; cx < depth.width; ++cx) {
                bool full = true;
                for (std::size_t j = cy * coarse;
                     j < std::min(box.height, (cy + 1) * coarse) && full; ++j) {
                    for (std::size_t i = cx * coarse; i < std::min(box.width, (cx + 1) * coarse);
                         ++i) {
                        if (!field_has_data(*field.image, j * box.width + i)) {
                            full = false;
                            break;
                        }
                    }
                }
                f[cy * depth.width + cx] = full ? far : 0.0F;
            }
        }
    });
    // Columns, then rows.
    std::vector<float> column(depth.height);
    std::vector<float> result(std::max(depth.width, depth.height));
    std::vector<double> work_v;
    std::vector<double> work_z;
    for (std::size_t cx = 0; cx < depth.width; ++cx) {
        for (std::size_t cy = 0; cy < depth.height; ++cy) {
            column[cy] = f[cy * depth.width + cx];
        }
        squared_distance_line(column, std::span(result).first(depth.height), work_v, work_z);
        for (std::size_t cy = 0; cy < depth.height; ++cy) {
            f[cy * depth.width + cx] = result[cy];
        }
    }
    depth.d.resize(f.size());
    for (std::size_t cy = 0; cy < depth.height; ++cy) {
        std::span<const float> row(f.data() + cy * depth.width, depth.width);
        squared_distance_line(row, std::span(result).first(depth.width), work_v, work_z);
        for (std::size_t cx = 0; cx < depth.width; ++cx) {
            depth.d[cy * depth.width + cx] = static_cast<float>(
                std::max(0.0, (std::sqrt(static_cast<double>(result[cx])) - 0.5) * coarse));
        }
    }
    return depth;
}

/// The canvas and the fields with what the labelling asks of them.
class Canvas {
  public:
    Canvas(std::span<const SeamField> fields, const GridBox& canvas, std::vector<Depth> depths)
        : fields_(fields), canvas_(canvas), depths_(std::move(depths)) {
        rows_.resize(canvas.height);
        for (std::size_t f = 0; f < fields.size(); ++f) {
            const GridBox& box = fields[f].box;
            for (std::int64_t y = box.top; y < box.bottom(); ++y) {
                rows_[static_cast<std::size_t>(y - canvas.top)].push_back(f);
            }
        }
    }

    /// Whether field f has data at the pixel (x, y) of the canvas.
    [[nodiscard]] bool has(std::size_t f, std::int64_t x, std::int64_t y) const noexcept {
        const GridBox& box = fields_[f].box;
        const std::int64_t gx = x + canvas_.left;
        const std::int64_t gy = y + canvas_.top;
        if (gx < box.left || gx >= box.right() || gy < box.top || gy >= box.bottom()) {
            return false;
        }
        return field_has_data(*fields_[f].image,
                              static_cast<std::size_t>(gy - box.top) * box.width +
                                  static_cast<std::size_t>(gx - box.left));
    }

    [[nodiscard]] double depth(std::size_t f, std::int64_t x, std::int64_t y) const noexcept {
        const GridBox& box = fields_[f].box;
        return depths_[f].at(static_cast<std::size_t>(x + canvas_.left - box.left),
                             static_cast<std::size_t>(y + canvas_.top - box.top));
    }

    [[nodiscard]] float sample(std::size_t f, std::size_t c, std::int64_t x,
                               std::int64_t y) const noexcept {
        const GridBox& box = fields_[f].box;
        return fields_[f].image->plane(
            c)[static_cast<std::size_t>(y + canvas_.top - box.top) * box.width +
               static_cast<std::size_t>(x + canvas_.left - box.left)];
    }

    /// The fields with data at the pixel, the two deepest first (deepest, next).
    struct Deepest {
        std::size_t count = 0;
        std::size_t first = 0;
        std::size_t second = 0;
        double first_depth = -1.0;
        double second_depth = -1.0;
    };
    [[nodiscard]] Deepest deepest(std::int64_t x, std::int64_t y) const noexcept {
        Deepest found;
        for (const std::size_t f : rows_[static_cast<std::size_t>(y)]) {
            if (!has(f, x, y)) {
                continue;
            }
            ++found.count;
            const double d = depth(f, x, y);
            if (d > found.first_depth) {
                found.second = found.first;
                found.second_depth = found.first_depth;
                found.first = f;
                found.first_depth = d;
            } else if (d > found.second_depth) {
                found.second = f;
                found.second_depth = d;
            }
        }
        return found;
    }

    /// The level of a pixel of the corridor.
    [[nodiscard]] std::size_t level(std::int64_t x, std::int64_t y) const noexcept {
        const Deepest found = deepest(x, y);
        // Near the edge of the shallower field's data where the deeper field goes on: no line
        // runs along it. (Where both fields end together, at the edge of the mosaic, the line
        // may reach the edge.)
        if (found.count < 2 ||
            (found.second_depth < edge_room && found.first_depth > found.second_depth + coarse)) {
            return edge_level;
        }
        const SeamField& a = fields_[found.first];
        const SeamField& b = fields_[found.second];
        const std::size_t channels = a.image->channels();
        double z = 0.0;
        for (std::size_t c = 0; c < channels; ++c) {
            double sum = 0.0;
            double size = 0.0;
            double scale = 0.0;
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    if (!has(found.first, x + dx, y + dy) || !has(found.second, x + dx, y + dy)) {
                        continue;
                    }
                    const double va = sample(found.first, c, x + dx, y + dy);
                    const double vb = sample(found.second, c, x + dx, y + dy);
                    sum += va - vb;
                    size += 1.0;
                    scale = std::max({scale, std::abs(va), std::abs(vb)});
                }
            }
            if (size == 0.0) {
                continue;
            }
            const double noise = std::hypot(a.noise[c], b.noise[c]) / std::sqrt(size);
            const double sigma = std::max({noise, 1e-4 * scale, 1e-12});
            z += std::abs(sum / size) / sigma;
        }
        z /= static_cast<double>(channels);
        const double agree = 1.0 / (1.0 + z * z / 4.0);
        const double centre =
            1.0 - std::min(1.0, (found.first_depth - found.second_depth) / seam_reach);
        return 1 + static_cast<std::size_t>(
                       std::lround(static_cast<double>(levels - 2) * (0.5 * agree + 0.5 * centre)));
    }

    [[nodiscard]] const GridBox& canvas() const noexcept { return canvas_; }
    [[nodiscard]] std::span<const SeamField> fields() const noexcept { return fields_; }

  private:
    std::span<const SeamField> fields_;
    GridBox canvas_;
    std::vector<Depth> depths_;
    /// Per row of the canvas the fields whose boxes hold it.
    std::vector<std::vector<std::size_t>> rows_;
};

/// A box of a field on the grid, with the samples without data filled with its median.
Image filled_crop(const SeamField& field, const GridBox& common) {
    const std::size_t channels = field.image->channels();
    Image crop = Image::uninitialized(common.width, common.height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        std::vector<double> sample;
        std::span<float> target = crop.plane(c);
        for (std::size_t j = 0; j < common.height; ++j) {
            const auto row = static_cast<std::size_t>(common.top - field.box.top) + j;
            const auto column = static_cast<std::size_t>(common.left - field.box.left);
            const float* source = field.image->plane(c).data() + row * field.box.width + column;
            std::copy(source, source + common.width,
                      target.begin() + static_cast<std::ptrdiff_t>(j * common.width));
            for (std::size_t i = 0; i < common.width; i += 7) {
                if (std::isfinite(source[i])) {
                    sample.push_back(source[i]);
                }
            }
        }
        const auto level =
            static_cast<float>(sample.empty() ? 0.0 : solve::median_of(std::move(sample)));
        for (float& value : target) {
            if (!std::isfinite(value)) {
                value = level;
            }
        }
    }
    return crop;
}

} // namespace

void squared_distance_line(std::span<const float> f, std::span<float> result,
                           std::vector<double>& work_v, std::vector<double>& work_z) {
    const std::size_t n = f.size();
    const auto value = [&](std::ptrdiff_t q) {
        return q < 0 || q >= static_cast<std::ptrdiff_t>(n)
                   ? 0.0
                   : static_cast<double>(f[static_cast<std::size_t>(q)]);
    };
    work_v.assign(n + 2, 0.0);
    work_z.assign(n + 3, 0.0);
    std::size_t k = 0;
    work_v[0] = -1.0;
    work_z[0] = -std::numeric_limits<double>::infinity();
    work_z[1] = std::numeric_limits<double>::infinity();
    for (std::ptrdiff_t q = 0; q <= static_cast<std::ptrdiff_t>(n); ++q) {
        const double fq = value(q);
        const auto qd = static_cast<double>(q);
        double s = 0.0;
        while (true) {
            const double v = work_v[k];
            s = ((fq + qd * qd) - (value(static_cast<std::ptrdiff_t>(v)) + v * v)) /
                (2.0 * qd - 2.0 * v);
            if (s <= work_z[k] && k > 0) {
                --k;
                continue;
            }
            break;
        }
        ++k;
        work_v[k] = qd;
        work_z[k] = s;
        work_z[k + 1] = std::numeric_limits<double>::infinity();
    }
    k = 0;
    for (std::size_t x = 0; x < n; ++x) {
        const auto xd = static_cast<double>(x);
        while (work_z[k + 1] < xd) {
            ++k;
        }
        const double v = work_v[k];
        const double d = xd - v;
        result[x] = static_cast<float>(d * d + value(static_cast<std::ptrdiff_t>(v)));
    }
}

SeamLabels seam_labels(std::span<const SeamField> fields, const GridBox& canvas,
                       std::span<const std::pair<std::size_t, std::size_t>> overlaps,
                       const ExecutionContext& context) {
    if (fields.size() > seam_field_limit) {
        throw ProcessError("Seam lines join at most " + std::to_string(seam_field_limit) +
                           " fields at once.");
    }
    SeamLabels labels;
    labels.width = canvas.width;
    labels.height = canvas.height;
    labels.label.assign(canvas.width * canvas.height, 0);
    labels.stars.resize(overlaps.size());
    std::vector<Depth> depths;
    for (std::size_t f = 0; f < fields.size(); ++f) {
        const double share = 0.2 / static_cast<double>(fields.size());
        depths.push_back(depth_of(fields[f], context.part(share * static_cast<double>(f),
                                                          share * static_cast<double>(f + 1))));
    }
    const Canvas board(fields, canvas, std::move(depths));
    const auto index = [&canvas](std::int64_t x, std::int64_t y) {
        return static_cast<std::size_t>(y) * canvas.width + static_cast<std::size_t>(x);
    };

    // The stars of every overlap, marked as discs, and the discs by cells of the canvas.
    struct Disc {
        double x = 0.0;
        double y = 0.0;
        double radius = 0.0;
    };
    std::vector<Disc> discs;
    const std::size_t cells_across = (canvas.width + star_cell - 1) / star_cell;
    std::vector<std::vector<std::uint32_t>> cells(cells_across *
                                                  ((canvas.height + star_cell - 1) / star_cell));
    for (std::size_t o = 0; o < overlaps.size(); ++o) {
        const GridBox common =
            intersected(fields[overlaps[o].first].box, fields[overlaps[o].second].box);
        if (common.width < 8 || common.height < 8) {
            continue;
        }
        std::vector<SeamStar>& found = labels.stars[o];
        const double share = 0.4 / static_cast<double>(overlaps.size());
        const ExecutionContext part = context.part(0.2 + share * static_cast<double>(o),
                                                   0.2 + share * static_cast<double>(o + 1));
        for (const std::size_t f : {overlaps[o].first, overlaps[o].second}) {
            const Image crop = filled_crop(fields[f], common);
            const StarMeasurement measured = measure_stars(crop, {}, part);
            for (const MeasuredStar& star : measured.stars) {
                const double fwhm = star.fwhm > 0.0 ? star.fwhm : measured.median_fwhm;
                if (!(fwhm > 0.0) || !std::isfinite(fwhm)) {
                    continue;
                }
                const double x = star.x + static_cast<double>(common.left - canvas.left);
                const double y = star.y + static_cast<double>(common.top - canvas.top);
                const double radius =
                    (2.0 * fwhm + 2.0) * (star.saturated ? 2.0 : 1.0) + seam_band / 2.0;
                const auto left = static_cast<std::int64_t>(std::floor(x - radius));
                const auto right = static_cast<std::int64_t>(std::ceil(x + radius));
                const auto top = static_cast<std::int64_t>(std::floor(y - radius));
                const auto bottom = static_cast<std::int64_t>(std::ceil(y + radius));
                if (right <= 0 || bottom <= 0 || left >= static_cast<std::int64_t>(canvas.width) ||
                    top >= static_cast<std::int64_t>(canvas.height)) {
                    continue;
                }
                const auto disc = static_cast<std::uint32_t>(discs.size());
                discs.push_back(Disc{x, y, radius});
                const auto cell_of = [](std::int64_t v, std::size_t size) {
                    return std::min(static_cast<std::size_t>(std::max<std::int64_t>(0, v)),
                                    size - 1) /
                           star_cell;
                };
                for (std::size_t cy = cell_of(top, canvas.height);
                     cy <= cell_of(bottom, canvas.height); ++cy) {
                    for (std::size_t cx = cell_of(left, canvas.width);
                         cx <= cell_of(right, canvas.width); ++cx) {
                        cells[cy * cells_across + cx].push_back(disc);
                    }
                }
                for (std::int64_t j = std::max<std::int64_t>(0, top);
                     j < std::min(bottom, static_cast<std::int64_t>(canvas.height)); ++j) {
                    for (std::int64_t i = std::max<std::int64_t>(0, left);
                         i < std::min(right, static_cast<std::int64_t>(canvas.width)); ++i) {
                        const double dx = static_cast<double>(i) + 0.5 - x;
                        const double dy = static_cast<double>(j) + 0.5 - y;
                        if (dx * dx + dy * dy <= radius * radius) {
                            labels.label[index(i, j)] |= star_mark;
                        }
                    }
                }
                const bool known = std::any_of(found.begin(), found.end(), [&](const SeamStar& s) {
                    return std::hypot(s.x - x, s.y - y) < std::max(2.0, fwhm);
                });
                if (!known) {
                    found.push_back(SeamStar{x, y, fwhm});
                }
            }
        }
    }
    context.report_progress(0.6);

    // The markers: a pixel one field covers alone, or where the deepest field is far deeper.
    parallel_for(
        canvas.height, 4, context.part(0.6, 0.75), [&](std::size_t begin, std::size_t end) {
            for (std::size_t j = begin; j < end; ++j) {
                const auto y = static_cast<std::int64_t>(j);
                for (std::size_t i = 0; i < canvas.width; ++i) {
                    const auto x = static_cast<std::int64_t>(i);
                    std::uint16_t& label = labels.label[j * canvas.width + i];
                    const Canvas::Deepest found = board.deepest(x, y);
                    if (found.count == 0) {
                        label = 0;
                    } else if (found.count == 1 ||
                               found.first_depth - found.second_depth > seam_reach) {
                        label = static_cast<std::uint16_t>((label & star_mark) | (found.first + 1));
                    }
                }
            }
        });

    // The level in the discs: the least of the distances to the stars over their radii.
    const auto star_level = [&](std::int64_t x, std::int64_t y) {
        const double px = static_cast<double>(x) + 0.5;
        const double py = static_cast<double>(y) + 0.5;
        double nearest = 1.0;
        for (const std::uint32_t d : cells[static_cast<std::size_t>(y) / star_cell * cells_across +
                                           static_cast<std::size_t>(x) / star_cell]) {
            const Disc& disc = discs[d];
            nearest = std::min(nearest, std::hypot(px - disc.x, py - disc.y) / disc.radius);
        }
        return static_cast<std::size_t>(std::lround(star_levels * nearest));
    };

    // The fronts: every pixel of a corridor next to a marker whose field has data there.
    std::vector<std::vector<std::uint64_t>> buckets(levels);
    std::vector<std::size_t> read(levels, 0);
    std::size_t lowest = levels;
    const auto push = [&](std::int64_t x, std::int64_t y, std::uint16_t field) {
        std::uint16_t& label = labels.label[index(x, y)];
        const bool star = (label & star_mark) != 0;
        label = static_cast<std::uint16_t>((label & star_mark) | field);
        const std::size_t level = star ? star_level(x, y) : board.level(x, y);
        buckets[level].push_back(index(x, y));
        lowest = std::min(lowest, level);
    };
    constexpr std::array<std::array<std::int64_t, 2>, 4> neighbours{
        {{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
    struct Seed {
        std::int64_t x = 0;
        std::int64_t y = 0;
        std::uint16_t field = 0;
    };
    std::vector<Seed> seeds;
    for (const auto& [a, b] : overlaps) {
        const GridBox common = intersected(fields[a].box, fields[b].box);
        for (std::int64_t gy = common.top; gy < common.bottom(); ++gy) {
            const std::int64_t y = gy - canvas.top;
            for (std::int64_t gx = common.left; gx < common.right(); ++gx) {
                const std::int64_t x = gx - canvas.left;
                if ((labels.label[index(x, y)] & field_bits) != 0 ||
                    (!board.has(a, x, y) && !board.has(b, x, y))) {
                    continue;
                }
                for (const auto& [dx, dy] : neighbours) {
                    const std::uint16_t next =
                        static_cast<std::uint16_t>(labels.at(x + dx, y + dy) & field_bits);
                    if (next != 0 && board.has(next - 1U, x, y)) {
                        seeds.push_back(Seed{x, y, next});
                        break;
                    }
                }
            }
        }
    }
    for (const Seed& seed : seeds) {
        if ((labels.label[index(seed.x, seed.y)] & field_bits) == 0) {
            push(seed.x, seed.y, seed.field);
        }
    }
    seeds = {};

    // The flooding.
    std::size_t popped = 0;
    while (lowest < levels) {
        std::vector<std::uint64_t>& bucket = buckets[lowest];
        if (read[lowest] == bucket.size()) {
            bucket = {};
            read[lowest] = 0;
            ++lowest;
            continue;
        }
        const std::uint64_t at = bucket[read[lowest]++];
        if (++popped % (1U << 20U) == 0 && context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const auto x = static_cast<std::int64_t>(at % canvas.width);
        const auto y = static_cast<std::int64_t>(at / canvas.width);
        const auto field = static_cast<std::uint16_t>(labels.label[at] & field_bits);
        for (const auto& [dx, dy] : neighbours) {
            const std::int64_t nx = x + dx;
            const std::int64_t ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= static_cast<std::int64_t>(canvas.width) ||
                ny >= static_cast<std::int64_t>(canvas.height) ||
                (labels.label[index(nx, ny)] & field_bits) != 0 || !board.has(field - 1U, nx, ny)) {
                continue;
            }
            push(nx, ny, field);
        }
    }
    context.report_progress(0.9);

    // What no front reached takes the deepest field; the marks of the stars go.
    parallel_for(canvas.height, 4, context.part(0.9, 1.0), [&](std::size_t begin, std::size_t end) {
        for (std::size_t j = begin; j < end; ++j) {
            for (std::size_t i = 0; i < canvas.width; ++i) {
                std::uint16_t& label = labels.label[j * canvas.width + i];
                label = static_cast<std::uint16_t>(label & field_bits);
                if (label == 0) {
                    const Canvas::Deepest found =
                        board.deepest(static_cast<std::int64_t>(i), static_cast<std::int64_t>(j));
                    if (found.count > 0) {
                        label = static_cast<std::uint16_t>(found.first + 1);
                    }
                }
            }
        }
    });
    return labels;
}

std::vector<std::uint8_t> seam_band_rows(const SeamLabels& labels, std::size_t first,
                                         std::size_t rows) {
    const std::int64_t reach = band_reach;
    const std::size_t width = labels.width;
    const std::int64_t top = std::max<std::int64_t>(0, static_cast<std::int64_t>(first) - reach);
    const std::int64_t bottom = std::min<std::int64_t>(
        static_cast<std::int64_t>(labels.height), static_cast<std::int64_t>(first + rows) + reach);
    // Per row looked at: whether a pixel of a line (next to another field's pixel) lies within
    // the reach along the row.
    std::vector<std::uint8_t> near(static_cast<std::size_t>(bottom - top) * width, 0);
    std::vector<std::int64_t> line(width);
    for (std::int64_t y = top; y < bottom; ++y) {
        std::int64_t last = std::numeric_limits<std::int64_t>::min() / 2;
        // Distance to the latest pixel of a line to the left, then to the right.
        for (std::size_t i = 0; i < width; ++i) {
            const auto x = static_cast<std::int64_t>(i);
            const std::uint16_t own = labels.at(x, y);
            bool edge = false;
            if (own != 0) {
                for (const auto& [dx, dy] : std::array<std::array<std::int64_t, 2>, 4>{
                         {{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
                    const std::uint16_t other = labels.at(x + dx, y + dy);
                    edge = edge || (other != 0 && other != own);
                }
            }
            line[i] = edge ? 1 : 0;
        }
        std::uint8_t* target = near.data() + static_cast<std::size_t>(y - top) * width;
        for (std::size_t i = 0; i < width; ++i) {
            if (line[i] != 0) {
                last = static_cast<std::int64_t>(i);
            }
            target[i] = static_cast<std::int64_t>(i) - last <= reach ? 1 : 0;
        }
        last = std::numeric_limits<std::int64_t>::max() / 2;
        for (std::size_t i = width; i-- > 0;) {
            if (line[i] != 0) {
                last = static_cast<std::int64_t>(i);
            }
            if (last - static_cast<std::int64_t>(i) <= reach) {
                target[i] = 1;
            }
        }
    }
    std::vector<std::uint8_t> band(rows * width, 0);
    for (std::size_t j = 0; j < rows; ++j) {
        const auto y = static_cast<std::int64_t>(first + j);
        for (std::int64_t k = std::max(top, y - reach); k <= std::min(bottom - 1, y + reach); ++k) {
            const std::uint8_t* source = near.data() + static_cast<std::size_t>(k - top) * width;
            std::uint8_t* target = band.data() + j * width;
            for (std::size_t i = 0; i < width; ++i) {
                target[i] = static_cast<std::uint8_t>(target[i] | source[i]);
            }
        }
    }
    return band;
}

double seam_share(const SeamLabels& labels, std::size_t f, std::int64_t x,
                  std::int64_t y) noexcept {
    const auto field = static_cast<std::uint16_t>(f + 1);
    const bool own = labels.at(x, y) == field;
    const std::int64_t reach = band_reach;
    double best = std::numeric_limits<double>::infinity();
    for (std::int64_t dy = -reach; dy <= reach; ++dy) {
        for (std::int64_t dx = -reach; dx <= reach; ++dx) {
            const std::uint16_t other = labels.at(x + dx, y + dy);
            const bool counts = own ? (other != 0 && other != field) : other == field;
            if (counts) {
                best = std::min(best, std::hypot(static_cast<double>(dx), static_cast<double>(dy)));
            }
        }
    }
    const double far = static_cast<double>(reach) + 0.5;
    const double delta =
        own ? (std::isfinite(best) ? best - 0.5 : far) : -(std::isfinite(best) ? best - 0.5 : far);
    return smooth_step(std::clamp((seam_band / 2.0 + delta) / seam_band, 0.0, 1.0));
}

} // namespace starbench::detail
