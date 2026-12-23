// SPDX-License-Identifier: GPL-3.0-or-later

// The mask is smoothed by the B3 spline of the starlet transform, (1, 4, 6, 4, 1) / 16 along the
// rows and the columns with 2^j - 1 holes in layer j, mirrored at the borders, and compared with
// 1/2. smooth_plane does this for any plane, in doubles that it rounds to floats after the rows
// and after the columns of every layer. For a mask of 0 and 1 the sums after layer j are whole
// multiples of 2^-(8 (j + 1)) between 0 and 1. Up to three layers these are multiples of 2^-24,
// which a float holds exactly: nothing is ever rounded, and the same sums in whole numbers, the
// weights taken as 1, 4 and 6, give the same area. From the fourth layer on the rounding could
// decide a comparison, so there smooth_plane stays.
//
// In whole numbers the rows go through all layers one after another. Each layer keeps the sums
// along the rows of the few rows its column sum reaches, so that the work stays in the
// processor's cache, and the area grows in words of 64 pixels.

#include "frames/large_scale_area.h"

#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "process/parallel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace starbench::detail {

namespace {

/// The most layers whose sums in floats are exact (see the top of this file).
constexpr std::size_t most_exact_layers = 3;

/// Rows that one block of the parallel loop writes: many more than those it computes again
/// because their sums belong to its neighbours (at most 14 + 32 on either side).
constexpr std::size_t rows_per_block = 256;

constexpr std::size_t word_bits = 64;

/// The last rows used of a series of rows, each computed when it is first asked for. The rows
/// asked for together must lie within capacity of each other, and move on to larger numbers.
template <typename Sample> class RowWindow {
  public:
    RowWindow(std::size_t capacity, std::size_t width)
        : width_(width), numbers_(capacity, none), samples_(capacity * width) {}

    template <typename Compute> const Sample* row(std::size_t y, const Compute& compute) {
        const std::size_t slot = y % numbers_.size();
        Sample* samples = samples_.data() + slot * width_;
        if (numbers_[slot] != y) {
            compute(y, samples);
            numbers_[slot] = y;
        }
        return samples;
    }

  private:
    static constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
    std::size_t width_;
    std::vector<std::size_t> numbers_;
    std::vector<Sample> samples_;
};

/// The area before it grows, row by row. Sum holds the sums of all layers, but for the last one
/// along the columns, which may be one more than the largest std::uint16_t for two layers.
template <typename Sum> class SmoothedMask {
  public:
    SmoothedMask(PlaneSize size, std::size_t layers, const ReadMaskRow& read)
        : size_(size), layers_(layers), read_(read), rejected_(size.width) {
        for (std::size_t j = 0; j < layers; ++j) {
            const std::size_t reach = std::size_t{2} << j;
            along_rows_.emplace_back(2 * reach + 1, size.width);
            extended_.emplace_back(size.width + 2 * reach);
        }
    }

    /// Row y of the area: the pixels whose sum is at least half the sum of all weights.
    void area_row(std::size_t y, std::uint64_t* words) {
        const std::size_t last = layers_ - 1;
        const Rows rows = rows_around(last, y);
        // half <= 6 c + 4 (b + d) + a + e, written so that no sum exceeds a std::uint16_t for two
        // layers: a + e is at most 2 x 2^12 and the rest at most 14 x 2^12.
        const auto half = static_cast<Sum>(Sum{1} << (8 * layers_ - 1));
        for (std::size_t x = 0; x < size_.width; ++x) {
            const auto near = static_cast<Sum>(6 * rows.centre[x] +
                                               4 * (rows.before[x] + rows.after[x]));
            const auto far = static_cast<Sum>(rows.far_before[x] + rows.far_after[x]);
            rejected_[x] = near >= static_cast<Sum>(half - far) ? 1 : 0;
        }
        for (std::size_t x = 0; x < size_.width; x += word_bits) {
            const std::size_t n = std::min(word_bits, size_.width - x);
            std::uint64_t word = 0;
            for (std::size_t i = 0; i < n; ++i) {
                word |= std::uint64_t{rejected_[x + i]} << i;
            }
            words[x / word_bits] = word;
        }
    }

  private:
    /// The sums along the rows that a sum of a layer along the columns takes.
    struct Rows {
        const Sum* far_before;
        const Sum* before;
        const Sum* centre;
        const Sum* after;
        const Sum* far_after;
    };

    Rows rows_around(std::size_t layer, std::size_t y) {
        const auto row = [&](std::ptrdiff_t offset) {
            const std::size_t at = mirror_index(
                static_cast<std::ptrdiff_t>(y) + offset * (std::ptrdiff_t{1} << layer),
                size_.height);
            return along_rows_[layer].row(
                at, [&](std::size_t number, Sum* sums) { sum_along_row(layer, number, sums); });
        };
        return Rows{.far_before = row(-2),
                    .before = row(-1),
                    .centre = row(0),
                    .after = row(1),
                    .far_after = row(2)};
    }

    /// The sums of layer along row y of what the layer smooths: the mask or the layer before.
    void sum_along_row(std::size_t layer, std::size_t y, Sum* sums) {
        const std::size_t step = std::size_t{1} << layer;
        const std::size_t reach = 2 * step;
        const std::size_t width = size_.width;
        Sum* line = extended_[layer].data() + reach;
        if (layer == 0) {
            read_(y, rejected_);
            std::copy(rejected_.begin(), rejected_.end(), line);
        } else {
            const Rows rows = rows_around(layer - 1, y);
            for (std::size_t x = 0; x < width; ++x) {
                line[x] = static_cast<Sum>(6 * rows.centre[x] +
                                           4 * (rows.before[x] + rows.after[x]) +
                                           rows.far_before[x] + rows.far_after[x]);
            }
        }
        for (std::size_t i = 1; i <= reach; ++i) {
            const auto distance = static_cast<std::ptrdiff_t>(i);
            *(line - distance) = line[mirror_index(-distance, width)];
            line[width - 1 + i] =
                line[mirror_index(static_cast<std::ptrdiff_t>(width - 1) + distance, width)];
        }
        const Sum* a = line - reach;
        const Sum* b = line - step;
        const Sum* d = line + step;
        const Sum* e = line + reach;
        for (std::size_t x = 0; x < width; ++x) {
            sums[x] = static_cast<Sum>(6 * line[x] + 4 * (b[x] + d[x]) + a[x] + e[x]);
        }
    }

    PlaneSize size_;
    std::size_t layers_;
    const ReadMaskRow& read_;
    std::vector<std::uint8_t> rejected_;
    std::vector<RowWindow<Sum>> along_rows_;
    std::vector<std::vector<Sum>> extended_;
};

/// Sets every bit within radius bits of a set one, in a row of width pixels.
void grow_along_row(std::vector<std::uint64_t>& row, std::vector<std::uint64_t>& other,
                    std::size_t width, std::size_t radius) {
    const std::size_t words = row.size();
    // Each turn joins the row with itself moved by as much as it has grown, or less.
    for (std::size_t grown = 0; grown < radius;) {
        const std::size_t by = std::min({grown + 1, radius - grown, word_bits - 1});
        for (std::size_t i = 0; i < words; ++i) {
            const std::uint64_t before = i > 0 ? row[i - 1] >> (word_bits - by) : 0;
            const std::uint64_t after = i + 1 < words ? row[i + 1] << (word_bits - by) : 0;
            other[i] = row[i] | row[i] << by | row[i] >> by | before | after;
        }
        row.swap(other);
        grown += by;
    }
    if (width % word_bits != 0) {
        row.back() &= (std::uint64_t{1} << (width % word_bits)) - 1;
    }
}

template <typename Sum>
void area_in_whole_numbers(PlaneSize size, std::size_t layers, std::size_t radius,
                           const ReadMaskRow& read, const WriteAreaRow& write,
                           const ExecutionContext& context) {
    const std::size_t words = (size.width + word_bits - 1) / word_bits;
    const std::size_t blocks = (size.height + rows_per_block - 1) / rows_per_block;
    parallel_for(blocks, 1, context, [&](std::size_t begin, std::size_t end) {
        std::vector<std::uint64_t> row(words);
        std::vector<std::uint64_t> other(words);
        for (std::size_t block = begin; block < end; ++block) {
            SmoothedMask<Sum> smoothed(size, layers, read);
            RowWindow<std::uint64_t> grown(2 * radius + 1, words);
            const auto grown_row = [&](std::size_t y, std::uint64_t* out) {
                smoothed.area_row(y, row.data());
                grow_along_row(row, other, size.width, radius);
                std::copy(row.begin(), row.end(), out);
            };
            std::vector<std::uint64_t> area(words);
            const std::size_t last = std::min(size.height, (block + 1) * rows_per_block);
            for (std::size_t y = block * rows_per_block; y < last; ++y) {
                std::fill(area.begin(), area.end(), 0);
                const std::size_t to = std::min(size.height - 1, y + radius);
                for (std::size_t from = y > radius ? y - radius : 0; from <= to; ++from) {
                    const std::uint64_t* near = grown.row(from, grown_row);
                    for (std::size_t i = 0; i < words; ++i) {
                        area[i] |= near[i];
                    }
                }
                write(y, area);
            }
        }
    });
}

/// The area by the filters for planes of floats, for any number of layers.
void area_in_floats(PlaneSize size, std::size_t layers, std::size_t radius,
                    const ReadMaskRow& read, const WriteAreaRow& write,
                    const ExecutionContext& context) {
    std::vector<float> plane(size.count());
    std::vector<std::uint8_t> rejected(size.width);
    for (std::size_t y = 0; y < size.height; ++y) {
        read(y, rejected);
        std::transform(rejected.begin(), rejected.end(), plane.data() + y * size.width,
                       [](std::uint8_t value) { return value != 0 ? 1.0F : 0.0F; });
    }
    std::vector<float> denominators;
    for (std::size_t scale = 0; scale < layers; ++scale) {
        smooth_plane(plane, plane, size, starlet_kernel(scale), {}, denominators, context);
    }
    // The large area as 0 and the rest as 1, so that a minimum over a square grows it.
    for (float& value : plane) {
        value = value >= 0.5F ? 0.0F : 1.0F;
    }
    if (radius > 0) {
        local_minimum(plane, size, radius, {}, context);
    }
    std::vector<std::uint64_t> area((size.width + word_bits - 1) / word_bits);
    for (std::size_t y = 0; y < size.height; ++y) {
        std::fill(area.begin(), area.end(), 0);
        for (std::size_t x = 0; x < size.width; ++x) {
            if (plane[y * size.width + x] == 0.0F) {
                area[x / word_bits] |= std::uint64_t{1} << (x % word_bits);
            }
        }
        write(y, area);
    }
}

} // namespace

void large_scale_area_rows(PlaneSize size, std::size_t layers, std::size_t growth,
                           const ReadMaskRow& read, const WriteAreaRow& write,
                           const ExecutionContext& context) {
    if (size.count() == 0) {
        return;
    }
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    const std::size_t radius = growth << (layers - 1);
    if (layers > most_exact_layers) {
        area_in_floats(size, layers, radius, read, write, quiet);
    } else if (layers > 2) {
        area_in_whole_numbers<std::uint32_t>(size, layers, radius, read, write, quiet);
    } else {
        area_in_whole_numbers<std::uint16_t>(size, layers, radius, read, write, quiet);
    }
}

std::vector<std::uint8_t> large_scale_area(std::span<const std::uint8_t> rejected, PlaneSize size,
                                           std::size_t layers, std::size_t growth,
                                           const ExecutionContext& context) {
    std::vector<std::uint8_t> area(size.count());
    large_scale_area_rows(
        size, layers, growth,
        [&](std::size_t y, std::span<std::uint8_t> row) {
            std::transform(rejected.begin() + static_cast<std::ptrdiff_t>(y * size.width),
                           rejected.begin() + static_cast<std::ptrdiff_t>((y + 1) * size.width),
                           row.begin(), [](std::uint8_t value) { return value != 0 ? 1 : 0; });
        },
        [&](std::size_t y, std::span<const std::uint64_t> row) {
            for (std::size_t x = 0; x < size.width; ++x) {
                area[y * size.width + x] =
                    static_cast<std::uint8_t>((row[x / word_bits] >> (x % word_bits)) & 1U);
            }
        },
        context);
    return area;
}

} // namespace starbench::detail
