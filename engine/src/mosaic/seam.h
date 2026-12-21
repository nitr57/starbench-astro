// SPDX-License-Identifier: GPL-3.0-or-later

// The seam lines of Join Fields (starbench/sky_mosaic.h, JoinSeam::seam_line): which field each
// pixel of the mosaic comes from, and the shares of the fields in the narrow band across each
// line. mosaic/seam.cpp describes the method.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace starbench::detail {

/// The squared distance along a line (lower envelope of the parabolas (x - q)^2 + f(q)), with
/// zeros just outside both ends: f holds n values, the result n values. The distances of Join
/// Fields' feather and of the depths of the seam lines.
void squared_distance_line(std::span<const float> f, std::span<float> result,
                           std::vector<double>& work_v, std::vector<double>& work_z);

/// A field as the seam lines see it.
struct SeamField {
    const Image* image = nullptr;
    GridBox box;
    /// The noise of each channel.
    std::vector<double> noise;
};

/// A star found in an overlap, in pixels of the canvas.
struct SeamStar {
    double x = 0.0;
    double y = 0.0;
    double fwhm = 0.0;
};

/// Which field each pixel of the canvas comes from.
struct SeamLabels {
    std::size_t width = 0;
    std::size_t height = 0;
    /// Per pixel of the canvas, row by row: the field + 1, 0 where no field has data.
    std::vector<std::uint16_t> label;
    /// Per overlap (in the order given), the stars found in it.
    std::vector<std::vector<SeamStar>> stars;

    [[nodiscard]] std::uint16_t at(std::int64_t x, std::int64_t y) const noexcept {
        if (x < 0 || y < 0 || x >= static_cast<std::int64_t>(width) ||
            y >= static_cast<std::int64_t>(height)) {
            return 0;
        }
        return label[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
};

/// The fields the seam lines can take: at most this many (the label holds the field and a
/// mark of stars in 16 bits).
inline constexpr std::size_t seam_field_limit = 16000;

/// The labels of the canvas: every pixel with data gets a field that has data there; in each
/// overlap the lines between the fields pass where they agree and round the stars. The
/// overlaps are the pairs of fields (by index) whose boxes meet.
[[nodiscard]] SeamLabels seam_labels(std::span<const SeamField> fields, const GridBox& canvas,
                                     std::span<const std::pair<std::size_t, std::size_t>> overlaps,
                                     const ExecutionContext& context);

/// Whether each pixel of the rows [first, first + rows) of the canvas lies within the reach of
/// the band of a seam line (a pixel within seam_band / 2 + 1 of a pixel of another field's).
[[nodiscard]] std::vector<std::uint8_t> seam_band_rows(const SeamLabels& labels, std::size_t first,
                                                       std::size_t rows);

/// The share of field f (from 0) at the pixel (x, y) of the canvas that lies in the band: the
/// smooth step of (seam_band / 2 + delta) / seam_band, delta the signed distance from the line
/// (positive inside the field's own part).
[[nodiscard]] double seam_share(const SeamLabels& labels, std::size_t f, std::int64_t x,
                                std::int64_t y) noexcept;

} // namespace starbench::detail
