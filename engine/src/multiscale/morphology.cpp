// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/morphology.h"

#include "process/parallel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace starbench::detail {

namespace {

/// Rows per block of the parallel loops over rows.
constexpr std::size_t rows_per_block = 8;

/// Columns per block of the column pass of the distances.
constexpr std::size_t columns_per_block = 64;

constexpr std::uint32_t no_distance = std::numeric_limits<std::uint32_t>::max();

/// Working memory of one line maximum: the padded line and its prefix and suffix extremes within
/// blocks.
struct LineBuffers {
    std::vector<float> padded;
    std::vector<float> prefix;
    std::vector<float> suffix;
};

/// The extreme of line (unusable samples already replaced by empty) over the window of half
/// width half around each sample, combined into accumulated by the same extreme (van Herk 1992,
/// Gil and Werman 1993: within blocks of the window's length, the extreme of the window is that
/// of a suffix of one block and a prefix of the next).
template <bool maximum>
void accumulate_line(std::span<const float> line, std::size_t half, float empty,
                     LineBuffers& buffers, std::span<float> accumulated) {
    const auto better = [](float a, float b) { return maximum ? std::max(a, b) : std::min(a, b); };
    const std::size_t width = line.size();
    if (half == 0) {
        for (std::size_t x = 0; x < width; ++x) {
            accumulated[x] = better(accumulated[x], line[x]);
        }
        return;
    }
    const std::size_t length = 2 * half + 1;
    const std::size_t n = width + 2 * half;
    buffers.padded.assign(n, empty);
    std::copy(line.begin(), line.end(), buffers.padded.begin() + static_cast<std::ptrdiff_t>(half));
    buffers.prefix.resize(n);
    buffers.suffix.resize(n);
    const std::vector<float>& p = buffers.padded;
    for (std::size_t j = 0; j < n; ++j) {
        buffers.prefix[j] = j % length == 0 ? p[j] : better(buffers.prefix[j - 1], p[j]);
    }
    for (std::size_t j = n; j-- > 0;) {
        buffers.suffix[j] =
            (j % length == length - 1 || j == n - 1) ? p[j] : better(buffers.suffix[j + 1], p[j]);
    }
    for (std::size_t x = 0; x < width; ++x) {
        // The window p[x .. x + 2 half] spans at most two blocks.
        accumulated[x] =
            better(accumulated[x], better(buffers.suffix[x], buffers.prefix[x + 2 * half]));
    }
}

template <bool maximum>
void disk_extreme_rows(std::span<const float> source, std::span<float> target, PlaneSize size,
                       const std::vector<std::size_t>& half_widths,
                       std::span<const std::uint8_t> usable, const ExecutionContext& context) {
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    const auto reach = static_cast<std::ptrdiff_t>(half_widths.size() - 1);
    const float empty =
        maximum ? -std::numeric_limits<float>::infinity() : std::numeric_limits<float>::infinity();
    parallel_for(height, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
        LineBuffers buffers;
        std::vector<float> line(width);
        std::vector<float> accumulated(width);
        for (std::size_t y = begin; y < end; ++y) {
            std::fill(accumulated.begin(), accumulated.end(), empty);
            for (std::ptrdiff_t dy = -reach; dy <= reach; ++dy) {
                const std::ptrdiff_t row = static_cast<std::ptrdiff_t>(y) + dy;
                if (row < 0 || row >= static_cast<std::ptrdiff_t>(height)) {
                    continue;
                }
                const std::size_t offset = static_cast<std::size_t>(row) * width;
                for (std::size_t x = 0; x < width; ++x) {
                    const bool use = usable.empty() || usable[offset + x] != 0;
                    line[x] = use ? source[offset + x] : empty;
                }
                accumulate_line<maximum>(line,
                                         half_widths[static_cast<std::size_t>(dy < 0 ? -dy : dy)],
                                         empty, buffers, accumulated);
            }
            const std::size_t offset = y * width;
            for (std::size_t x = 0; x < width; ++x) {
                const bool use = usable.empty() || usable[offset + x] != 0;
                // A disk without a usable sample keeps the source sample.
                target[offset + x] =
                    use && accumulated[x] != empty ? accumulated[x] : source[offset + x];
            }
        }
    });
}

std::size_t find_root(std::vector<std::uint32_t>& parent, std::size_t label) {
    std::size_t root = label;
    while (parent[root] != root) {
        root = parent[root];
    }
    // Path compression.
    while (parent[label] != root) {
        const std::size_t next = parent[label];
        parent[label] = static_cast<std::uint32_t>(root);
        label = next;
    }
    return root;
}

void unite(std::vector<std::uint32_t>& parent, std::size_t a, std::size_t b) {
    const std::size_t root_a = find_root(parent, a);
    const std::size_t root_b = find_root(parent, b);
    // The smaller label stays the root: the label of the part's first pixel.
    if (root_a < root_b) {
        parent[root_b] = static_cast<std::uint32_t>(root_a);
    } else if (root_b < root_a) {
        parent[root_a] = static_cast<std::uint32_t>(root_b);
    }
}

void check_index_range(PlaneSize size) {
    if (size.count() >= no_distance) {
        throw ProcessError("The image has more than 4294967294 pixels per channel, more than "
                           "this computation can number.");
    }
}

} // namespace

void disk_extreme(std::span<const float> source, std::span<float> target, PlaneSize size,
                  double radius, bool maximum, std::span<const std::uint8_t> usable,
                  const ExecutionContext& context) {
    if (!(radius >= 1.0)) {
        std::copy(source.begin(), source.end(), target.begin());
        context.report_progress(1.0);
        return;
    }
    const auto reach = static_cast<std::size_t>(std::floor(radius));
    std::vector<std::size_t> half_widths(reach + 1);
    const double squared = radius * radius;
    for (std::size_t dy = 0; dy <= reach; ++dy) {
        const auto d = static_cast<double>(dy);
        half_widths[dy] = static_cast<std::size_t>(std::floor(std::sqrt(squared - d * d)));
    }
    if (maximum) {
        disk_extreme_rows<true>(source, target, size, half_widths, usable, context);
    } else {
        disk_extreme_rows<false>(source, target, size, half_widths, usable, context);
    }
}

std::size_t connected_parts(std::span<const std::uint8_t> set, PlaneSize size,
                            std::vector<std::uint32_t>& labels, const ExecutionContext& context) {
    check_index_range(size);
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    labels.assign(size.count(), 0);
    // parent[0] is unused; provisional labels start at 1.
    std::vector<std::uint32_t> parent{0};
    for (std::size_t y = 0; y < height; ++y) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const std::size_t offset = y * width;
        for (std::size_t x = 0; x < width; ++x) {
            if (set[offset + x] == 0) {
                continue;
            }
            // The neighbours already visited: left, and the three above.
            std::uint32_t label = 0;
            const auto join = [&](std::uint32_t neighbour) {
                if (neighbour == 0) {
                    return;
                }
                if (label == 0) {
                    label = neighbour;
                } else if (neighbour != label) {
                    unite(parent, label, neighbour);
                }
            };
            if (x > 0) {
                join(labels[offset + x - 1]);
            }
            if (y > 0) {
                const std::size_t above = offset - width;
                if (x > 0) {
                    join(labels[above + x - 1]);
                }
                join(labels[above + x]);
                if (x + 1 < width) {
                    join(labels[above + x + 1]);
                }
            }
            if (label == 0) {
                label = static_cast<std::uint32_t>(parent.size());
                parent.push_back(label);
            }
            labels[offset + x] = label;
        }
    }
    // The roots in the order of their first pixel get the numbers 1, 2, ...
    std::vector<std::uint32_t> number(parent.size(), 0);
    std::uint32_t parts = 0;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (labels[i] == 0) {
            continue;
        }
        const std::size_t root = find_root(parent, labels[i]);
        if (number[root] == 0) {
            number[root] = ++parts;
        }
        labels[i] = number[root];
    }
    context.report_progress(1.0);
    return parts;
}

NearestPixels nearest_set_pixels(std::span<const std::uint8_t> set, PlaneSize size,
                                 const ExecutionContext& context) {
    check_index_range(size);
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    // Along the columns: the squared distance to the nearest pixel of the set in the same
    // column, and its row.
    std::vector<std::uint32_t> column_distance(size.count());
    std::vector<std::uint32_t> column_row(size.count());
    const std::size_t column_blocks = (width + columns_per_block - 1) / columns_per_block;
    parallel_for(
        column_blocks, 1, context.part(0.0, 0.4), [&](std::size_t first, std::size_t last) {
            for (std::size_t block = first; block < last; ++block) {
                const std::size_t x0 = block * columns_per_block;
                const std::size_t x1 = std::min(width, x0 + columns_per_block);
                std::vector<std::int64_t> previous(x1 - x0, -1);
                for (std::size_t y = 0; y < height; ++y) {
                    for (std::size_t x = x0; x < x1; ++x) {
                        const std::size_t i = y * width + x;
                        if (set[i] != 0) {
                            previous[x - x0] = static_cast<std::int64_t>(y);
                        }
                        const std::int64_t row = previous[x - x0];
                        if (row < 0) {
                            column_distance[i] = no_distance;
                            column_row[i] = 0;
                        } else {
                            const auto d =
                                static_cast<std::uint64_t>(static_cast<std::int64_t>(y) - row);
                            column_distance[i] = static_cast<std::uint32_t>(
                                std::min<std::uint64_t>(d * d, no_distance - 1));
                            column_row[i] = static_cast<std::uint32_t>(row);
                        }
                    }
                }
                std::vector<std::int64_t> next(x1 - x0, -1);
                for (std::size_t y = height; y-- > 0;) {
                    for (std::size_t x = x0; x < x1; ++x) {
                        const std::size_t i = y * width + x;
                        if (set[i] != 0) {
                            next[x - x0] = static_cast<std::int64_t>(y);
                        }
                        const std::int64_t row = next[x - x0];
                        if (row < 0) {
                            continue;
                        }
                        const auto d =
                            static_cast<std::uint64_t>(row - static_cast<std::int64_t>(y));
                        const auto squared = static_cast<std::uint32_t>(
                            std::min<std::uint64_t>(d * d, no_distance - 1));
                        if (squared < column_distance[i]) {
                            column_distance[i] = squared;
                            column_row[i] = static_cast<std::uint32_t>(row);
                        }
                    }
                }
            }
        });

    // Along the rows: the lower envelope of the parabolas (x - q)^2 + f(q) of the columns q that
    // have a pixel of the set (Felzenszwalb and Huttenlocher 2012, algorithm DT(f)).
    NearestPixels result;
    result.squared_distance.resize(size.count());
    result.nearest.resize(size.count());
    parallel_for(
        height, rows_per_block, context.part(0.4, 1.0), [&](std::size_t begin, std::size_t end) {
            std::vector<std::size_t> vertex(width);
            std::vector<double> boundary(width + 1);
            for (std::size_t y = begin; y < end; ++y) {
                const std::size_t offset = y * width;
                const auto f = [&](std::size_t q) {
                    return static_cast<double>(column_distance[offset + q]);
                };
                std::size_t count = 0;
                for (std::size_t q = 0; q < width; ++q) {
                    if (column_distance[offset + q] == no_distance) {
                        continue;
                    }
                    const auto qd = static_cast<double>(q);
                    if (count == 0) {
                        vertex[0] = q;
                        boundary[0] = -std::numeric_limits<double>::infinity();
                        boundary[1] = std::numeric_limits<double>::infinity();
                        count = 1;
                        continue;
                    }
                    double s = 0.0;
                    while (true) {
                        const std::size_t v = vertex[count - 1];
                        const auto vd = static_cast<double>(v);
                        s = ((f(q) + qd * qd) - (f(v) + vd * vd)) / (2.0 * qd - 2.0 * vd);
                        if (s > boundary[count - 1]) {
                            break;
                        }
                        // boundary[0] is -infinity, so count stays at least 1.
                        --count;
                    }
                    vertex[count] = q;
                    boundary[count] = s;
                    boundary[count + 1] = std::numeric_limits<double>::infinity();
                    ++count;
                }
                if (count == 0) {
                    for (std::size_t x = 0; x < width; ++x) {
                        result.squared_distance[offset + x] =
                            std::numeric_limits<float>::infinity();
                        result.nearest[offset + x] = static_cast<std::uint32_t>(offset + x);
                    }
                    continue;
                }
                std::size_t j = 0;
                for (std::size_t x = 0; x < width; ++x) {
                    const auto xd = static_cast<double>(x);
                    while (boundary[j + 1] < xd) {
                        ++j;
                    }
                    const std::size_t q = vertex[j];
                    const double dx = xd - static_cast<double>(q);
                    result.squared_distance[offset + x] = static_cast<float>(dx * dx + f(q));
                    result.nearest[offset + x] =
                        static_cast<std::uint32_t>(column_row[offset + q] * width + q);
                }
            }
        });
    return result;
}

} // namespace starbench::detail
