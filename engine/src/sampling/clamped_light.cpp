// SPDX-License-Identifier: GPL-3.0-or-later

// The compensated clamp (sampling/clamped_light.h).

#include "sampling/clamped_light.h"

#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

namespace starbench::detail {

namespace {

/// Rows per block of the loops of the second pass.
constexpr std::size_t rows_per_block = 8;

/// The height of a value above a bound, or 0 below it and where the value is not finite.
double height_above(float value, float lower) {
    return value > lower && value <= std::numeric_limits<float>::max()
               ? static_cast<double>(value) - static_cast<double>(lower)
               : 0.0;
}

} // namespace

LightReach light_reach(double radius, double widen_x, double widen_y,
                       const std::array<double, 4>& derivative) {
    const auto& d = derivative;
    const double determinant = d[0] * d[3] - d[1] * d[2];
    const double ax = radius * widen_x;
    const double ay = radius * widen_y;
    const auto rounded = [](double half_width) {
        // A tiny tolerance keeps a reach of exactly whole pixels from rounding up.
        const double up = std::ceil(half_width - 1e-9);
        if (!(up < static_cast<double>(most_light_reach))) {
            return most_light_reach;
        }
        return std::max<std::size_t>(1, static_cast<std::size_t>(std::max(up, 1.0)));
    };
    if (!std::isfinite(determinant) || determinant == 0.0) {
        return {most_light_reach, most_light_reach};
    }
    // The inverse of the derivative maps a step in the source to a step in the result.
    const double xx = d[3] / determinant;
    const double xy = -d[1] / determinant;
    const double yx = -d[2] / determinant;
    const double yy = d[0] / determinant;
    return {rounded(std::abs(xx) * ax + std::abs(xy) * ay),
            rounded(std::abs(yx) * ax + std::abs(yy) * ay)};
}

LightReach mapped_light_reach(double radius, const std::array<double, 4>& derivative) {
    return light_reach(radius, std::max(1.0, std::hypot(derivative[0], derivative[1])),
                       std::max(1.0, std::hypot(derivative[2], derivative[3])), derivative);
}

LightReach projective_light_reach(const std::array<double, 9>& m, double radius, std::size_t width,
                                  std::size_t height) {
    const auto at = [&](double px, double py) {
        const double w = m[6] * px + m[7] * py + m[8];
        const double qx = (m[0] * px + m[1] * py + m[2]) / w;
        const double qy = (m[3] * px + m[4] * py + m[5]) / w;
        const std::array<double, 4> derivative{(m[0] - qx * m[6]) / w, (m[1] - qx * m[7]) / w,
                                               (m[3] - qy * m[6]) / w, (m[4] - qy * m[7]) / w};
        return mapped_light_reach(radius, derivative);
    };
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    LightReach reach = at(w / 2.0, h / 2.0);
    if (m[6] != 0.0 || m[7] != 0.0) {
        for (const auto& [px, py] :
             std::array<std::array<double, 2>, 4>{{{0.0, 0.0}, {w, 0.0}, {0.0, h}, {w, h}}}) {
            reach = wider(reach, at(px, py));
        }
    }
    return reach;
}

ClampedLight::ClampedLight(std::size_t width, std::size_t height, std::size_t channels)
    : width_(width), height_(height), channels_(channels), rows_(height * channels) {}

std::size_t ClampedLight::notes() const noexcept {
    std::size_t count = 0;
    for (const auto& row : rows_) {
        count += row.size();
    }
    return count;
}

void ClampedLight::give_back(std::span<float* const> planes, LightReach reach,
                             const ExecutionContext& context, const float* weights) {
    if (notes() == 0) {
        return;
    }
    const std::size_t width = width_;
    const std::size_t height = height_;
    const auto rx = static_cast<std::ptrdiff_t>(reach.x);
    const auto ry = static_cast<std::ptrdiff_t>(reach.y);
    const auto w = static_cast<std::ptrdiff_t>(width);
    const auto h = static_cast<std::ptrdiff_t>(height);
    const std::size_t rows = channels_ * height;
    // The weight by which a pixel's light counts: its coverage, or 1.
    const auto weight_at = [weights, w](std::ptrdiff_t y, std::ptrdiff_t x) {
        return weights != nullptr ? static_cast<double>(weights[y * w + x]) : 1.0;
    };
    boxes_.assign(rows, {});

    // Step 1: the weight about every note, from the first pass's values alone.
    parallel_for(
        rows, rows_per_block, context.part(0.0, 0.5), [&](std::size_t begin, std::size_t end) {
            // Whether a row and a column of the box hold a pixel with a value.
            std::array<bool, 2 * most_light_reach + 1> row_known{};
            std::array<bool, 2 * most_light_reach + 1> column_known{};
            for (std::size_t index = begin; index < end; ++index) {
                const float* plane = planes[index / height];
                const auto row = static_cast<std::ptrdiff_t>(index % height);
                std::vector<Note>& notes = rows_[index];
                for (std::size_t k = 0; k < notes.size(); ++k) {
                    Note& note = notes[k];
                    const auto column = static_cast<std::ptrdiff_t>(note.column);
                    std::ptrdiff_t top = std::max<std::ptrdiff_t>(0, row - ry);
                    std::ptrdiff_t bottom = std::min(h - 1, row + ry);
                    std::ptrdiff_t left = std::max<std::ptrdiff_t>(0, column - rx);
                    std::ptrdiff_t right = std::min(w - 1, column + rx);
                    const auto sum = [&] {
                        double weight = 0.0;
                        for (std::ptrdiff_t y = top; y <= bottom; ++y) {
                            const float* line = plane + y * w;
                            for (std::ptrdiff_t x = left; x <= right; ++x) {
                                const double above = height_above(line[x], note.lower);
                                if (above > 0.0) {
                                    weight += above * weight_at(y, x);
                                }
                            }
                        }
                        return weight;
                    };
                    row_known.fill(false);
                    column_known.fill(false);
                    double weight = 0.0;
                    for (std::ptrdiff_t y = top; y <= bottom; ++y) {
                        const float* line = plane + y * w;
                        for (std::ptrdiff_t x = left; x <= right; ++x) {
                            if (!std::isfinite(line[x])) {
                                continue;
                            }
                            row_known[static_cast<std::size_t>(y - top)] = true;
                            column_known[static_cast<std::size_t>(x - left)] = true;
                            const double above = height_above(line[x], note.lower);
                            if (above > 0.0) {
                                weight += above * weight_at(y, x);
                            }
                        }
                    }
                    // A row or column of the box without a value (a hole across it) bounds the
                    // box: the pixels beyond it take no part.
                    std::ptrdiff_t up = row;
                    while (up > top && row_known[static_cast<std::size_t>(up - 1 - top)]) {
                        --up;
                    }
                    std::ptrdiff_t down = row;
                    while (down < bottom && row_known[static_cast<std::size_t>(down + 1 - top)]) {
                        ++down;
                    }
                    std::ptrdiff_t before = column;
                    while (before > left &&
                           column_known[static_cast<std::size_t>(before - 1 - left)]) {
                        --before;
                    }
                    std::ptrdiff_t after = column;
                    while (after < right &&
                           column_known[static_cast<std::size_t>(after + 1 - left)]) {
                        ++after;
                    }
                    if (up != top || down != bottom || before != left || after != right) {
                        top = up;
                        bottom = down;
                        left = before;
                        right = after;
                        weight = sum();
                        if (boxes_[index].empty()) {
                            boxes_[index].assign(notes.size(), Box{});
                        }
                        boxes_[index][k] = Box{.left = static_cast<std::uint8_t>(column - left),
                                               .right = static_cast<std::uint8_t>(right - column),
                                               .up = static_cast<std::uint8_t>(row - top),
                                               .down = static_cast<std::uint8_t>(bottom - row),
                                               .cut = true};
                    }
                    if (note.light > 0.0 && !(weight > 0.0)) {
                        // Cut light with nothing above the bound near by (the four nearest
                        // samples equal under the ringing limit, at the peak of a star): it
                        // stays at its own pixel, marked by an infinite bound, above which no
                        // pixel lies.
                        note.lower = std::numeric_limits<float>::infinity();
                        continue;
                    }
                    // The light as the pixel's weight counts it.
                    const double light = note.light * weight_at(row, column);
                    // Made light that would take more than lies above the bound near by (a
                    // star whose core is beyond the result's edge or in a hole) is not taken:
                    // the pixel keeps the clamped value.
                    const bool room = weight > 0.0 && light >= -weight;
                    note.light = room ? light / weight : 0.0;
                }
            }
        });

    // Step 2: every pixel gathers its share of the notes within the reach.
    parallel_for(
        rows, rows_per_block, context.part(0.5, 1.0), [&](std::size_t begin, std::size_t end) {
            std::vector<double> added(width);
            // The lowest bound of the notes that take light from each pixel.
            std::vector<float> lowest(width);
            for (std::size_t index = begin; index < end; ++index) {
                const std::size_t channel = index / height;
                const auto row = static_cast<std::ptrdiff_t>(index % height);
                float* line = planes[channel] + row * w;
                std::fill(added.begin(), added.end(), 0.0);
                std::fill(lowest.begin(), lowest.end(), std::numeric_limits<float>::infinity());
                bool any = false;
                const std::ptrdiff_t top = std::max<std::ptrdiff_t>(0, row - ry);
                const std::ptrdiff_t bottom = std::min(h - 1, row + ry);
                for (std::ptrdiff_t y = top; y <= bottom; ++y) {
                    const std::size_t at_row = channel * height + static_cast<std::size_t>(y);
                    const std::vector<Note>& notes = rows_[at_row];
                    const std::vector<Box>& boxes = boxes_[at_row];
                    for (std::size_t k = 0; k < notes.size(); ++k) {
                        const Note& note = notes[k];
                        const auto column = static_cast<std::ptrdiff_t>(note.column);
                        if (note.light == 0.0) {
                            continue;
                        }
                        if (std::isinf(note.lower)) {
                            if (y == row) {
                                added[note.column] += note.light;
                                any = true;
                            }
                            continue;
                        }
                        std::ptrdiff_t left = std::max<std::ptrdiff_t>(0, column - rx);
                        std::ptrdiff_t right = std::min(w - 1, column + rx);
                        if (!boxes.empty() && boxes[k].bounded()) {
                            const Box& box = boxes[k];
                            if (row < y - box.up || row > y + box.down) {
                                continue;
                            }
                            left = column - box.left;
                            right = column + box.right;
                        }
                        for (std::ptrdiff_t x = left; x <= right; ++x) {
                            const double above = height_above(line[x], note.lower);
                            if (above > 0.0) {
                                const auto at = static_cast<std::size_t>(x);
                                added[at] += note.light * above;
                                if (note.light < 0.0) {
                                    lowest[at] = std::min(lowest[at], note.lower);
                                }
                                any = true;
                            }
                        }
                    }
                }
                if (!any) {
                    continue;
                }
                constexpr double largest = std::numeric_limits<float>::max();
                for (std::size_t x = 0; x < width; ++x) {
                    if (added[x] != 0.0) {
                        // Notes that together would take the pixel below the lowest of their
                        // bounds stop at it; a sum beyond the largest float stops at that.
                        const double value = std::max(
                            static_cast<double>(line[x]) + added[x],
                            std::min(static_cast<double>(lowest[x]), static_cast<double>(line[x])));
                        line[x] = static_cast<float>(std::clamp(value, -largest, largest));
                    }
                }
            }
        });
}

} // namespace starbench::detail
