// SPDX-License-Identifier: GPL-3.0-or-later

// The join of fields on one sky grid (starbench/sky_mosaic.h, join_fields).
// docs/processes/field_join.md describes the method.
//
// Each pixel of the result is, per channel, the weighted mean of the fields that have data there:
// sum(w_f v_f) / sum(w_f). The weight of a field is the product of
// - its feather: 3 t^2 - 2 t^3 with t = min(1, d / F), d the Euclidean distance from the pixel
//   to the nearest pixel of the field's box without data (or to the outside of the box), F the
//   feather width; every pixel with data has a weight above 0, so a pixel only one field covers
//   gets that field's value exactly, whatever its weight;
// - with noise weights, the inverse of the variance of the field's noise in the channel (the
//   multiscale noise estimate of its own pixels), divided by the largest among the fields.
// The mean is linear in the samples and keeps the flux: fields that agree give their common value.
//
// Strips. The result is computed in strips of strip_rows rows. For each field that meets a strip,
// a first pass along its columns finds for every pixel of the strip the distance to the nearest
// pixel without data in its column, looking no further than the feather (whatever lies beyond
// gives t = 1); a second pass along each row turns those into exact Euclidean distances by the
// lower envelope of parabolas of P. F. Felzenszwalb and D. P. Huttenlocher, "Distance transforms
// of sampled functions", Theory of Computing 8 (2012), 415-428. Distances capped at the feather
// are exact below it, since every term the cap changes is at least the cap. So the join holds the
// result, its maps and the column distances of one strip besides the fields.
//
// The report. Per field its box, its noise and weight per channel and the share of the result it
// covers; per overlap of two fields the median of their difference over the pixels where both
// have data (every k-th pixel in each direction where the overlap is large, at most about 2^18
// of them) in units of the noise of the difference, sqrt(sigma_a^2 + sigma_b^2): a step that
// shows as a seam after a strong stretch, before the brightness of the fields is matched.
//
// Seam lines (JoinSeam::seam_line, mosaic/seam.cpp) replace the feather: every pixel takes the
// field its label names, and within the band across a line the fields' shares
// (detail::seam_share) times their noise weights. So each star and each pixel away from the lines
// comes from one field; the noise there is that field's, not the lower noise of the mean, which
// costs a factor sqrt(2) in signal to noise ratio where two fields of equal noise overlap, and 2
// where four meet at a corner. The report gives, per overlap, the noise of the result as the
// weights make it (the median over its pixels of sqrt(sum w_f^2 sigma_f^2) / sum w_f, every k-th
// pixel in each direction where the overlap is large), and with seam lines the share of the
// overlap taken from one field alone and the stars the band crosses.
//
// The weighted mean with a feather that rises with the distance from the edge of the data, times
// the inverse noise variance, follows the stacking of Siril 1.4 (GPL-3.0-or-later,
// src/stacking/blending.c and median_and_mean.c). Seti Astro Suite Pro (GPL-3.0, mosaic_master.py),
// read for the study as well, blends its panels by a distance feather without a noise weight. No
// code of either is used; the ramp, its width and the exact distances are Starbench's own. The
// smooth step is the cubic Hermite step of D. S. Ebert et al., "Texturing and Modeling: A
// Procedural Approach", chapter 2.

#include <starbench/history.h>
#include <starbench/result_metadata.h>
#include <starbench/sky_mosaic.h>

#include "mosaic/overlap_step.h"
#include "mosaic/seam.h"
#include "multiscale/plane_filters.h"
#include "process/parallel.h"
#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

/// Rows of the result per strip.
constexpr std::size_t strip_rows = 128;

/// Shares of the progress: the noise of the fields, the overlaps, the strips.
constexpr double noise_share = 0.3;
constexpr double overlap_share = 0.1;
/// With seam lines, where the strips begin.
constexpr double seam_share = 0.6;

/// The most pixels per overlap and channel that the noise of the result is the median of.
constexpr std::size_t noise_samples = std::size_t{1} << 16U;

std::string rounded(double value, int decimals) {
    const double factor = std::pow(10.0, decimals);
    const double r = std::round(value * factor) / factor;
    return detail::shortest_real_text(r == 0.0 ? 0.0 : r);
}

/// A number with about four significant digits.
std::string significant(double value) {
    if (value == 0.0 || !std::isfinite(value)) {
        return detail::shortest_real_text(value == 0.0 ? 0.0 : value);
    }
    const int digits = 3 - static_cast<int>(std::floor(std::log10(std::abs(value))));
    return rounded(value, std::max(digits, 0));
}

std::string bytes_text(std::size_t bytes) {
    return rounded(static_cast<double>(bytes) / 1e9, 2) + " GB";
}

std::string list_text(const std::vector<double>& values, int decimals) {
    std::string text;
    for (const double value : values) {
        text += (text.empty() ? "" : ", ") +
                (decimals < 0 ? significant(value) : rounded(value, decimals));
    }
    return text;
}

/// A field as the join works with it.
struct Field {
    std::string name;
    const Image* image = nullptr;
    GridBox box;
    std::vector<double> noise;
    std::vector<double> weight;
    std::size_t data_pixels = 0;
};

const ImageMetadata& header_of(const FieldImage& field) {
    return field.header ? *field.header : field.image->metadata();
}

/// Whether the field has data at the pixel of its box: every channel finite.
bool has_data(const Image& image, std::size_t index) {
    return detail::field_has_data(image, index);
}

double smooth_step(double t) { return t * t * (3.0 - 2.0 * t); }

/// The noise of every channel of the field and the count of its pixels with data.
void measure_field(Field& field, const ExecutionContext& context) {
    const Image& image = *field.image;
    field.noise = detail::field_noise(image, context);
    std::size_t data = 0;
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        data += has_data(image, i) ? 1U : 0U;
    }
    field.data_pixels = data;
}

/// The overlap of two fields: its pixels and the median step per channel.
FieldOverlap measure_overlap(const std::vector<Field>& fields, std::size_t first,
                             std::size_t second, const ExecutionContext& context) {
    const Field& a = fields[first];
    const Field& b = fields[second];
    const detail::OverlapDifference measured =
        detail::overlap_difference(*a.image, a.box, {}, *b.image, b.box, {}, context);
    FieldOverlap overlap{.first = first,
                         .second = second,
                         .pixels = measured.pixels,
                         .difference = measured.median,
                         .step = {},
                         .result_noise = {},
                         .single_share = 0.0,
                         .stars_in_band = 0};
    for (std::size_t c = 0; c < overlap.difference.size(); ++c) {
        const double noise = std::hypot(a.noise[c], b.noise[c]);
        overlap.step.push_back(noise > 0.0 ? overlap.difference[c] / noise
                                           : std::numeric_limits<double>::quiet_NaN());
    }
    return overlap;
}

std::size_t memory_limit(const JoinOptions& options) {
    if (options.memory_limit != 0) {
        return options.memory_limit;
    }
    const std::size_t physical = physical_memory();
    return physical == 0 ? std::size_t{8} << 30U : physical / 2;
}

struct Checked {
    SkyGrid grid;
    std::vector<GridBox> boxes;
    std::size_t channels = 0;
};

/// The grid, the boxes and the channels of the fields, or the problem.
std::variant<Checked, std::string> check_fields(std::span<const FieldImage> fields) {
    if (fields.empty()) {
        return std::string("Choose the fields to join: at least one image on a sky grid.");
    }
    Checked checked;
    const FieldImage* first = nullptr;
    for (const FieldImage& field : fields) {
        if (!field.image || field.image->empty()) {
            return field.name + " has no pixels to join.";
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
                   " to it first, with the same grid as the other fields (Apply to All Fields, "
                   "or one process icon for all).";
        }
        if (first == nullptr) {
            first = &field;
            checked.grid = placement->grid;
            checked.channels = field.image->channels();
        } else {
            if (!placement->grid.same_as(checked.grid)) {
                return first->name + " and " + field.name +
                       " lie on different sky grids: put them onto one with " +
                       std::string(sky_grid_label) + " (Apply to All Fields, or one process icon " +
                       "for all), then join them.";
            }
            if (field.image->channels() != checked.channels) {
                return first->name + " has " + std::to_string(checked.channels) + " channel" +
                       (checked.channels == 1 ? "" : "s") + " and " + field.name + " " +
                       std::to_string(field.image->channels()) +
                       ": join fields of one kind. For mono data, make one mosaic per filter "
                       "and combine the channels afterwards.";
            }
        }
        checked.boxes.push_back(placement->box);
    }
    return checked;
}

} // namespace

std::size_t join_memory(const GridBox& canvas, std::size_t channels, bool maps, double feather,
                        JoinSeam seam) {
    const auto pixels = static_cast<double>(canvas.width) * static_cast<double>(canvas.height);
    double bytes = pixels * static_cast<double>(channels) * sizeof(float);
    if (maps) {
        bytes += 2.0 * pixels * sizeof(float);
    }
    const double strip = static_cast<double>(strip_rows) * static_cast<double>(canvas.width);
    if (seam == JoinSeam::seam_line) {
        // The label of every pixel, the queue of the flooding (at most a pixel in four of the
        // canvas lies in a corridor), and the band of a strip.
        bytes += pixels * (sizeof(std::uint16_t) + sizeof(std::uint64_t) / 4.0);
        bytes += 2.0 * strip;
    } else if (feather > 0.0) {
        // The column distances of a strip for a few fields at once.
        bytes += 4.0 * strip * sizeof(float);
    }
    // A row of sums per thread.
    bytes += 64.0 * static_cast<double>(canvas.width) *
             (2.0 * static_cast<double>(channels) + 4.0) * sizeof(double);
    return static_cast<std::size_t>(std::min(bytes, 1.8e19));
}

std::string join_fields_problem(std::span<const FieldImage> fields) {
    const auto checked = check_fields(fields);
    if (const auto* problem = std::get_if<std::string>(&checked)) {
        return *problem;
    }
    return {};
}

JoinedFields join_fields(std::span<const FieldImage> inputs, const JoinOptions& options,
                         const ExecutionContext& context) {
    if (!(options.feather >= 0.0 && std::isfinite(options.feather))) {
        throw ParameterError("feather", "the feather must be 0 or more pixels");
    }
    auto checked_or = check_fields(inputs);
    if (const auto* problem = std::get_if<std::string>(&checked_or)) {
        throw ProcessError(*problem);
    }
    const Checked checked = std::get<Checked>(std::move(checked_or));
    const std::size_t channels = checked.channels;
    GridBox canvas;
    for (const GridBox& box : checked.boxes) {
        canvas = united(canvas, box);
    }
    const bool seam = options.seam == JoinSeam::seam_line;
    const std::size_t needed =
        join_memory(canvas, channels, options.maps, options.feather, options.seam);
    if (const std::size_t limit = memory_limit(options); needed > limit) {
        throw ProcessError("The mosaic would be " + std::to_string(canvas.width) + " x " +
                           std::to_string(canvas.height) + " pixels in " +
                           std::to_string(channels) + " channel" + (channels == 1 ? "" : "s") +
                           " and need about " + bytes_text(needed) +
                           " besides the fields, more than the " + bytes_text(limit) +
                           " it may take. Join fewer fields at a time, or put them onto a "
                           "coarser grid.");
    }
    if (canvas.width > 1'000'000 || canvas.height > 1'000'000) {
        throw ProcessError("The mosaic would be " + std::to_string(canvas.width) + " x " +
                           std::to_string(canvas.height) +
                           " pixels, more than Starbench makes (a million on a side).");
    }

    std::vector<Field> fields;
    for (std::size_t f = 0; f < inputs.size(); ++f) {
        fields.push_back(Field{.name = inputs[f].name,
                               .image = inputs[f].image.get(),
                               .box = checked.boxes[f],
                               .noise = {},
                               .weight = {},
                               .data_pixels = 0});
    }
    // The noise of every field, and the weights it gives.
    for (std::size_t f = 0; f < fields.size(); ++f) {
        const double share = noise_share / static_cast<double>(fields.size());
        measure_field(fields[f], context.part(share * static_cast<double>(f),
                                              share * static_cast<double>(f + 1)));
    }
    for (std::size_t c = 0; c < channels; ++c) {
        double least = std::numeric_limits<double>::infinity();
        bool usable = options.noise_weights;
        for (const Field& field : fields) {
            if (!(field.noise[c] > 0.0) || !std::isfinite(field.noise[c])) {
                usable = false;
            }
            least = std::min(least, field.noise[c]);
        }
        if (options.noise_weights && !usable) {
            context.report_caution("Join Fields: the noise of a field could not be measured in "
                                   "channel " +
                                   std::to_string(c + 1) +
                                   ", so the fields count alike there instead of by their noise.");
        }
        for (Field& field : fields) {
            const double ratio = usable ? least / field.noise[c] : 1.0;
            field.weight.push_back(ratio * ratio);
        }
    }

    // The overlaps.
    std::vector<FieldOverlap> overlaps;
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    for (std::size_t a = 0; a < fields.size(); ++a) {
        for (std::size_t b = a + 1; b < fields.size(); ++b) {
            if (!intersected(fields[a].box, fields[b].box).empty()) {
                pairs.emplace_back(a, b);
            }
        }
    }
    for (std::size_t p = 0; p < pairs.size(); ++p) {
        const double share = overlap_share / static_cast<double>(pairs.size());
        FieldOverlap overlap =
            measure_overlap(fields, pairs[p].first, pairs[p].second,
                            context.part(noise_share + share * static_cast<double>(p),
                                         noise_share + share * static_cast<double>(p + 1)));
        if (overlap.pixels > 0) {
            overlaps.push_back(std::move(overlap));
        }
    }

    // With seam lines, the field of every pixel.
    detail::SeamLabels labels;
    if (seam) {
        std::vector<detail::SeamField> seam_fields;
        for (const Field& field : fields) {
            seam_fields.push_back(detail::SeamField{field.image, field.box, field.noise});
        }
        labels = detail::seam_labels(seam_fields, canvas, pairs,
                                     context.part(noise_share + overlap_share, seam_share));
    }
    // Per overlap with pixels, its number; the samples of the noise of the result over it, and
    // its pixels from one field alone.
    std::vector<std::size_t> overlap_of(fields.size() * fields.size(), overlaps.size());
    std::vector<std::size_t> sample_step(overlaps.size(), 1);
    for (std::size_t o = 0; o < overlaps.size(); ++o) {
        overlap_of[overlaps[o].first * fields.size() + overlaps[o].second] = o;
        sample_step[o] = std::max<std::size_t>(
            1, static_cast<std::size_t>(std::sqrt(static_cast<double>(overlaps[o].pixels) /
                                                  static_cast<double>(noise_samples))));
    }
    std::mutex gathered;
    std::vector<std::vector<std::vector<double>>> noise_samples_of(
        overlaps.size(), std::vector<std::vector<double>>(channels));
    std::vector<std::size_t> single_pixels(overlaps.size(), 0);
    std::vector<std::size_t> overlap_pixels(overlaps.size(), 0);

    // The strips.
    const std::size_t width = canvas.width;
    const std::size_t height = canvas.height;
    Image mosaic = Image::uninitialized(width, height, channels);
    Image coverage;
    Image index;
    if (options.maps) {
        coverage = Image::uninitialized(width, height, 1);
        index = Image::uninitialized(width, height, 1);
    }
    const double feather = options.feather;
    // The distance at which the feather reaches 1, in whole pixels, and its square.
    const auto reach = static_cast<std::int64_t>(std::ceil(feather));
    const auto cap = static_cast<float>(static_cast<double>(reach) * static_cast<double>(reach));
    std::vector<std::size_t> covered_rows(height, 0);
    const std::size_t strips = (height + strip_rows - 1) / strip_rows;
    const ExecutionContext strip_context =
        context.part(seam ? seam_share : noise_share + overlap_share, 1.0);
    // The column passes report no progress: the rows of each strip report it.
    ExecutionContext column_context = context;
    column_context.progress = {};
    for (std::size_t s = 0; s < strips; ++s) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const std::int64_t top = canvas.top + static_cast<std::int64_t>(s * strip_rows);
        const std::int64_t bottom =
            std::min(canvas.bottom(), top + static_cast<std::int64_t>(strip_rows));
        const auto rows = static_cast<std::size_t>(bottom - top);
        // The fields that meet the strip, with the squared distance along their columns to the
        // nearest pixel without data, capped, for the rows of the strip in their box.
        struct Met {
            std::size_t field = 0;
            std::int64_t first_row = 0;
            std::size_t row_count = 0;
            std::vector<float> column;
        };
        std::vector<Met> met;
        for (std::size_t f = 0; f < fields.size(); ++f) {
            const GridBox& box = fields[f].box;
            const std::int64_t first = std::max(top, box.top);
            const std::int64_t last = std::min(bottom, box.bottom());
            if (first < last) {
                met.push_back(Met{f, first, static_cast<std::size_t>(last - first), {}});
            }
        }
        if (feather > 0.0 && !seam) {
            for (Met& m : met) {
                const Field& field = fields[m.field];
                const GridBox& box = field.box;
                m.column.assign(m.row_count * box.width, cap);
                // The rows looked at: the strip's, widened by the reach, within the box.
                const std::int64_t look_top = std::max(box.top, m.first_row - reach);
                const std::int64_t look_bottom = std::min(
                    box.bottom(), m.first_row + static_cast<std::int64_t>(m.row_count) + reach);
                detail::parallel_for(
                    box.width, 64, column_context, [&](std::size_t begin, std::size_t end) {
                        for (std::size_t x = begin; x < end; ++x) {
                            // Downwards: the last row without data above (the edge of the box
                            // counts), then upwards.
                            const auto pass = [&](bool down) {
                                std::int64_t last_missing =
                                    down ? (look_top == box.top
                                                ? box.top - 1
                                                : std::numeric_limits<std::int64_t>::min())
                                         : (look_bottom == box.bottom()
                                                ? box.bottom()
                                                : std::numeric_limits<std::int64_t>::max());
                                const std::int64_t start = down ? look_top : look_bottom - 1;
                                const std::int64_t stop = down ? look_bottom : look_top - 1;
                                for (std::int64_t y = start; y != stop; y += down ? 1 : -1) {
                                    const std::size_t at =
                                        static_cast<std::size_t>(y - box.top) * box.width + x;
                                    if (!has_data(*field.image, at)) {
                                        last_missing = y;
                                    }
                                    if (y < m.first_row ||
                                        y >= m.first_row + static_cast<std::int64_t>(m.row_count)) {
                                        continue;
                                    }
                                    const bool none =
                                        last_missing == std::numeric_limits<std::int64_t>::min() ||
                                        last_missing == std::numeric_limits<std::int64_t>::max();
                                    const double gap =
                                        none ? std::numeric_limits<double>::infinity()
                                             : static_cast<double>(std::abs(y - last_missing));
                                    float& value =
                                        m.column[static_cast<std::size_t>(y - m.first_row) *
                                                     box.width +
                                                 x];
                                    value =
                                        std::min(value, static_cast<float>(std::min(
                                                            gap * gap, static_cast<double>(cap))));
                                }
                            };
                            pass(true);
                            pass(false);
                        }
                    });
            }
        }
        // With seam lines, the pixels near a line.
        const std::vector<std::uint8_t> band =
            seam ? detail::seam_band_rows(labels, static_cast<std::size_t>(top - canvas.top), rows)
                 : std::vector<std::uint8_t>{};
        // The rows of the strip, each from the fields alone.
        detail::parallel_for(
            rows, 2,
            strip_context.part(static_cast<double>(s) / static_cast<double>(strips),
                               static_cast<double>(s + 1) / static_cast<double>(strips)),
            [&](std::size_t begin, std::size_t end) {
                std::vector<double> sums(channels * width);
                std::vector<double> weights(channels * width);
                std::vector<float> count(width);
                std::vector<float> best(width);
                std::vector<double> best_weight(width);
                std::vector<float> distance;
                std::vector<double> work_v;
                std::vector<double> work_z;
                // Per pixel of the row: the sums of w^2 sigma^2, the fields with a weight above
                // 0, and per overlap what was gathered.
                std::vector<double> variance(channels * width);
                std::vector<std::uint16_t> weighted(width);
                std::vector<std::vector<std::vector<double>>> noise_found(
                    overlaps.size(), std::vector<std::vector<double>>(channels));
                std::vector<std::size_t> single_found(overlaps.size(), 0);
                std::vector<std::size_t> pixels_found(overlaps.size(), 0);
                std::vector<std::size_t> present;
                for (std::size_t j = begin; j < end; ++j) {
                    const std::int64_t y = top + static_cast<std::int64_t>(j);
                    std::fill(sums.begin(), sums.end(), 0.0);
                    std::fill(weights.begin(), weights.end(), 0.0);
                    std::fill(count.begin(), count.end(), 0.0F);
                    std::fill(best.begin(), best.end(), 0.0F);
                    std::fill(best_weight.begin(), best_weight.end(), -1.0);
                    std::fill(variance.begin(), variance.end(), 0.0);
                    std::fill(weighted.begin(), weighted.end(), std::uint16_t{0});
                    const std::size_t strip_row = j;
                    for (const Met& m : met) {
                        if (y < m.first_row ||
                            y >= m.first_row + static_cast<std::int64_t>(m.row_count)) {
                            continue;
                        }
                        const Field& field = fields[m.field];
                        const GridBox& box = field.box;
                        const std::size_t row = static_cast<std::size_t>(y - box.top) * box.width;
                        if (feather > 0.0 && !seam) {
                            distance.resize(box.width);
                            detail::squared_distance_line(
                                std::span<const float>(m.column).subspan(
                                    static_cast<std::size_t>(y - m.first_row) * box.width,
                                    box.width),
                                distance, work_v, work_z);
                        }
                        const auto offset = static_cast<std::size_t>(box.left - canvas.left);
                        for (std::size_t i = 0; i < box.width; ++i) {
                            if (!has_data(*field.image, row + i)) {
                                continue;
                            }
                            const std::size_t x = offset + i;
                            double feathered = 1.0;
                            if (seam) {
                                const auto cx = static_cast<std::int64_t>(x);
                                const auto cy = y - canvas.top;
                                feathered = band[strip_row * width + x] != 0
                                                ? detail::seam_share(labels, m.field, cx, cy)
                                                : (labels.at(cx, cy) == m.field + 1 ? 1.0 : 0.0);
                            } else if (feather > 0.0) {
                                const double d =
                                    std::sqrt(static_cast<double>(std::min(distance[i], cap)));
                                feathered = smooth_step(std::min(1.0, d / feather));
                            }
                            count[x] += 1.0F;
                            if (feathered > 0.0) {
                                ++weighted[x];
                            }
                            const double first_weight = feathered * field.weight[0];
                            if (first_weight > best_weight[x]) {
                                best_weight[x] = first_weight;
                                best[x] = static_cast<float>(m.field + 1);
                            }
                            for (std::size_t c = 0; c < channels; ++c) {
                                const double w = feathered * field.weight[c];
                                sums[c * width + x] +=
                                    w * static_cast<double>(field.image->plane(c)[row + i]);
                                weights[c * width + x] += w;
                                variance[c * width + x] += w * w * field.noise[c] * field.noise[c];
                            }
                        }
                    }
                    const std::size_t out = j + static_cast<std::size_t>(top - canvas.top);
                    std::size_t covered = 0;
                    for (std::size_t x = 0; x < width; ++x) {
                        covered += count[x] > 0.0F ? 1U : 0U;
                    }
                    covered_rows[out] = covered;
                    // The overlaps the pixels of the row lie in.
                    for (std::size_t x = 0; x < width && !overlaps.empty(); ++x) {
                        if (count[x] < 2.0F) {
                            continue;
                        }
                        present.clear();
                        for (const Met& m : met) {
                            const GridBox& box = fields[m.field].box;
                            const std::int64_t gx = canvas.left + static_cast<std::int64_t>(x);
                            if (y >= m.first_row &&
                                y < m.first_row + static_cast<std::int64_t>(m.row_count) &&
                                gx >= box.left && gx < box.right() &&
                                has_data(*fields[m.field].image,
                                         static_cast<std::size_t>(y - box.top) * box.width +
                                             static_cast<std::size_t>(gx - box.left))) {
                                present.push_back(m.field);
                            }
                        }
                        for (std::size_t p = 0; p < present.size(); ++p) {
                            for (std::size_t q = p + 1; q < present.size(); ++q) {
                                const std::size_t a = std::min(present[p], present[q]);
                                const std::size_t b = std::max(present[p], present[q]);
                                const std::size_t o = overlap_of[a * fields.size() + b];
                                if (o == overlaps.size()) {
                                    continue;
                                }
                                ++pixels_found[o];
                                single_found[o] += weighted[x] == 1 ? 1U : 0U;
                                const auto row_index = static_cast<std::size_t>(y - canvas.top);
                                if (row_index % sample_step[o] != 0 || x % sample_step[o] != 0) {
                                    continue;
                                }
                                for (std::size_t c = 0; c < channels; ++c) {
                                    const double w = weights[c * width + x];
                                    if (w > 0.0) {
                                        noise_found[o][c].push_back(
                                            std::sqrt(variance[c * width + x]) / w);
                                    }
                                }
                            }
                        }
                    }
                    for (std::size_t c = 0; c < channels; ++c) {
                        float* target = mosaic.plane(c).data() + out * width;
                        for (std::size_t x = 0; x < width; ++x) {
                            const double w = weights[c * width + x];
                            target[x] = w > 0.0 ? static_cast<float>(sums[c * width + x] / w)
                                                : std::numeric_limits<float>::quiet_NaN();
                        }
                    }
                    if (seam) {
                        for (std::size_t x = 0; x < width; ++x) {
                            best[x] = static_cast<float>(
                                labels.at(static_cast<std::int64_t>(x), y - canvas.top));
                        }
                    }
                    if (options.maps) {
                        std::copy(count.begin(), count.end(),
                                  coverage.plane(0).begin() +
                                      static_cast<std::ptrdiff_t>(out * width));
                        std::copy(best.begin(), best.end(),
                                  index.plane(0).begin() +
                                      static_cast<std::ptrdiff_t>(out * width));
                    }
                }
                const std::lock_guard lock(gathered);
                for (std::size_t o = 0; o < overlaps.size(); ++o) {
                    single_pixels[o] += single_found[o];
                    overlap_pixels[o] += pixels_found[o];
                    for (std::size_t c = 0; c < channels; ++c) {
                        noise_samples_of[o][c].insert(noise_samples_of[o][c].end(),
                                                      noise_found[o][c].begin(),
                                                      noise_found[o][c].end());
                    }
                }
            });
    }
    // The noise of the result over each overlap, its share from one field, and the stars the
    // band of a seam line crosses.
    std::size_t seam_stars = 0;
    std::size_t seam_stars_in_band = 0;
    for (std::size_t o = 0; o < overlaps.size(); ++o) {
        FieldOverlap& overlap = overlaps[o];
        for (std::size_t c = 0; c < channels; ++c) {
            std::vector<double>& found = noise_samples_of[o][c];
            if (found.empty()) {
                overlap.result_noise.push_back(std::numeric_limits<double>::quiet_NaN());
                continue;
            }
            const auto middle = found.begin() + static_cast<std::ptrdiff_t>(found.size() / 2);
            std::nth_element(found.begin(), middle, found.end());
            overlap.result_noise.push_back(*middle);
        }
        overlap.single_share = overlap_pixels[o] == 0 ? 0.0
                                                      : static_cast<double>(single_pixels[o]) /
                                                            static_cast<double>(overlap_pixels[o]);
        if (seam) {
            const auto pair =
                std::find(pairs.begin(), pairs.end(), std::pair{overlap.first, overlap.second});
            const auto& stars =
                labels.stars[static_cast<std::size_t>(std::distance(pairs.begin(), pair))];
            for (const detail::SeamStar& star : stars) {
                const auto cx = static_cast<std::int64_t>(std::floor(star.x));
                const auto cy = static_cast<std::int64_t>(std::floor(star.y));
                const std::uint16_t own = labels.at(cx, cy);
                const auto around =
                    static_cast<std::int64_t>(std::ceil(seam_band / 2.0 + 1.5 * star.fwhm));
                bool crossed = false;
                for (std::int64_t dy = -around; dy <= around && !crossed; ++dy) {
                    for (std::int64_t dx = -around; dx <= around && !crossed; ++dx) {
                        if (dx * dx + dy * dy > around * around) {
                            continue;
                        }
                        const std::uint16_t other = labels.at(cx + dx, cy + dy);
                        crossed = other != 0 && other != own;
                    }
                }
                overlap.stars_in_band += crossed ? 1U : 0U;
            }
            seam_stars += stars.size();
            seam_stars_in_band += overlap.stars_in_band;
        }
    }

    JoinReport report;
    report.grid = checked.grid;
    report.canvas = canvas;
    report.feather = feather;
    report.noise_weights = options.noise_weights;
    report.seam = options.seam;
    report.seam_stars = seam_stars;
    report.seam_stars_in_band = seam_stars_in_band;
    for (const std::size_t covered : covered_rows) {
        report.covered += covered;
    }
    for (const Field& field : fields) {
        report.fields.push_back(
            JoinedField{.name = field.name,
                        .box = field.box,
                        .noise = field.noise,
                        .weight = field.weight,
                        .share = report.covered == 0 ? 0.0
                                                     : static_cast<double>(field.data_pixels) /
                                                           static_cast<double>(report.covered)});
    }
    report.overlaps = std::move(overlaps);

    // The header: what the fields have in common, the solution of the canvas, the record of the
    // grid and what was joined.
    std::vector<MetadataSource> sources;
    for (std::size_t f = 0; f < inputs.size(); ++f) {
        sources.push_back(MetadataSource{&header_of(inputs[f]), inputs[f].name,
                                         inputs[f].image->width(), inputs[f].image->height()});
    }
    ImageMetadata metadata = result_metadata(sources, width, height).metadata;
    write_sky_grid(metadata, checked.grid, canvas);
    const auto history = [&metadata](std::string text) {
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(text)});
    };
    history("Join Fields: " + std::to_string(fields.size()) + " field" +
            (fields.size() == 1 ? "" : "s") +
            (seam ? ", seam lines with a band of " + rounded(seam_band, 1) + " px"
                  : ", feather " + rounded(feather, 2) + " px") +
            (options.noise_weights ? ", weighted by their noise" : ""));
    for (const Field& field : fields) {
        history("field " + field.name + " at " + std::to_string(field.box.left) + ", " +
                std::to_string(field.box.top) + ", " + std::to_string(field.box.width) + " x " +
                std::to_string(field.box.height) + " px");
    }
    mosaic.metadata() = metadata;
    JoinedFields joined;
    if (options.maps) {
        ImageMetadata map_metadata = metadata;
        map_metadata.keywords.push_back(
            {"HISTORY", std::monostate{}, "coverage map: the number of fields with data"});
        coverage.metadata() = map_metadata;
        map_metadata.keywords.back().comment =
            seam ? "field index map: the field each pixel comes from, 1 for the first, 0 for none"
                 : "field index map: the field of the largest weight, 1 for the first, 0 for none";
        index.metadata() = std::move(map_metadata);
    }
    joined.mosaic = std::move(mosaic);
    joined.coverage = std::move(coverage);
    joined.field_index = std::move(index);
    joined.report = std::move(report);
    context.report_progress(1.0);
    return joined;
}

std::vector<std::string> join_report_lines(const JoinReport& report) {
    std::vector<std::string> lines;
    const auto pixels =
        static_cast<double>(report.canvas.width) * static_cast<double>(report.canvas.height);
    lines.push_back(
        "Join Fields: " + std::to_string(report.fields.size()) + " field" +
        (report.fields.size() == 1 ? "" : "s") + " on the sky grid at RA " +
        rounded(report.grid.centre.ra, 5) + ", Dec " + rounded(report.grid.centre.dec, 5) +
        " deg, " + rounded(report.grid.scale, 3) + " arcsec/px, rotation " +
        rounded(report.grid.rotation, 2) + " deg; the result is " +
        std::to_string(report.canvas.width) + " x " + std::to_string(report.canvas.height) +
        " px from " + std::to_string(report.canvas.left) + ", " +
        std::to_string(report.canvas.top) + ", " +
        rounded(pixels > 0.0 ? 100.0 * static_cast<double>(report.covered) / pixels : 0.0, 1) +
        " % of it with data; " +
        (report.seam == JoinSeam::seam_line
             ? "seam lines with a band of " + rounded(seam_band, 1) + " px (" +
                   std::to_string(report.seam_stars_in_band) + " of the " +
                   std::to_string(report.seam_stars) + " stars of the overlaps in a band)"
             : "feather " + rounded(report.feather, 1) + " px") +
        (report.noise_weights ? ", weights by noise." : ", no weights by noise."));
    for (const JoinedField& field : report.fields) {
        lines.push_back(field.name + ": box at " + std::to_string(field.box.left) + ", " +
                        std::to_string(field.box.top) + ", " + std::to_string(field.box.width) +
                        " x " + std::to_string(field.box.height) + " px; noise " +
                        list_text(field.noise, -1) + ", weight " + list_text(field.weight, 3) +
                        "; covers " + rounded(100.0 * field.share, 1) + " % of the result.");
    }
    for (const FieldOverlap& overlap : report.overlaps) {
        std::vector<double> steps = overlap.step;
        double largest = 0.0;
        for (const double step : steps) {
            if (std::isfinite(step)) {
                largest = std::max(largest, std::abs(step));
            }
        }
        std::string line = report.fields[overlap.first].name + " and " +
                           report.fields[overlap.second].name + " overlap in " +
                           std::to_string(overlap.pixels) + " px: the first minus the second " +
                           list_text(overlap.difference, -1) + " (median), " + list_text(steps, 2) +
                           " times the noise; the noise of the result there " +
                           list_text(overlap.result_noise, -1);
        if (report.seam == JoinSeam::seam_line) {
            line += ", " + rounded(100.0 * overlap.single_share, 1) + " % from one field alone, " +
                    std::to_string(overlap.stars_in_band) + " of its stars in a band";
        }
        if (largest > 0.5) {
            line += "; they do not match: the step shows as a seam. Bring them to one "
                    "brightness with Match Fields before joining.";
        } else if (largest > 0.1) {
            line += "; a strong stretch may show the step.";
        } else {
            line += ".";
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

JoinOptions join_options(const ParameterSet& parameters) {
    JoinOptions options;
    options.feather = parameters.real("feather");
    options.seam =
        parameters.choice("seam") == "seam_line" ? JoinSeam::seam_line : JoinSeam::feathered_mean;
    options.noise_weights = parameters.boolean("noise_weights");
    options.maps = parameters.boolean("maps");
    return options;
}

JoinedFields join_named_fields(const ParameterSet& parameters, const ExecutionContext& context) {
    const std::vector<std::string> names = field_names(parameters.text(fields_parameter));
    if (names.empty()) {
        throw ProcessError("Choose the fields to join: the open images on one sky grid.");
    }
    if (!context.images) {
        throw ProcessError("Join Fields reads its fields, and no images were given to read.");
    }
    std::vector<FieldImage> fields;
    for (const std::string& name : names) {
        std::shared_ptr<const Image> image = context.images(name);
        if (!image) {
            throw ProcessError("Join Fields reads the image " + name + ", which is not open.");
        }
        std::shared_ptr<const ImageMetadata> header;
        if (context.headers) {
            if (const auto read = context.headers(name)) {
                header = std::shared_ptr<const ImageMetadata>(read, &read->metadata);
            }
        }
        fields.push_back(FieldImage{name, std::move(image), std::move(header)});
    }
    JoinedFields joined = join_fields(fields, join_options(parameters), context);
    for (const std::string& line : join_report_lines(joined.report)) {
        context.report_message(line);
    }
    return joined;
}

} // namespace starbench
