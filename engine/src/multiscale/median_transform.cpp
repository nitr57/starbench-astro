// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/median_transform.h"

#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// Bytes per position of the plane that a block reaches: the sorted key and place (16) and the
/// rank of the place (4).
constexpr std::size_t bytes_per_reached = 20;
/// Bytes per slot of the counts: a count for each of the two discs (4 each) and their share of
/// the second level (a count per 64 slots), rounded up.
constexpr std::size_t bytes_per_slot = 9;
/// Bytes per position of a block's region (the block widened by the radius): its slot.
constexpr std::size_t bytes_per_region = 4;
/// Bytes per column or row of a block's region: where it lies in the plane and its fold lists.
constexpr std::size_t bytes_per_line = 40;

/// Ranks per count of the second level.
constexpr std::size_t group_bits = 6;
constexpr std::size_t group_size = std::size_t{1} << group_bits;

/// The most columns and rows a block may reach.
constexpr std::size_t place_limit = std::size_t{1} << 16U;

/// The rank of a position whose sample is not finite.
constexpr std::uint32_t no_rank = std::numeric_limits<std::uint32_t>::max();

/// The largest whole number whose square is at most value.
std::uint64_t whole_root(std::uint64_t value) {
    auto root = static_cast<std::uint64_t>(std::sqrt(static_cast<double>(value)));
    while (root > 0 && root * root > value) {
        --root;
    }
    while ((root + 1) * (root + 1) <= value) {
        ++root;
    }
    return root;
}

/// The position of sample i (any integer) of a line of n samples, reflected at the borders with
/// the edge sample repeated, with the period 2n of that reflection.
std::size_t reflected(std::ptrdiff_t i, std::size_t n) {
    const auto period = static_cast<std::ptrdiff_t>(2 * n);
    std::ptrdiff_t m = i % period;
    if (m < 0) {
        m += period;
    }
    return m >= static_cast<std::ptrdiff_t>(n) ? static_cast<std::size_t>(period - 1 - m)
                                               : static_cast<std::size_t>(m);
}

/// A key whose order as an unsigned number is the order of the finite doubles, -0 below +0.
std::uint64_t order_key(double value) {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    constexpr std::uint64_t sign = std::uint64_t{1} << 63U;
    return (bits & sign) != 0 ? ~bits : bits | sign;
}

double key_value(std::uint64_t key) {
    constexpr std::uint64_t sign = std::uint64_t{1} << 63U;
    return std::bit_cast<double>((key & sign) != 0 ? key & ~sign : ~key);
}

/// The counts of the samples of one disc over the slots of a block (its ranks, or runs of 2^bits
/// consecutive ranks), and the pointer to its median: below is the number of samples of the
/// disc in the slots under position.
class Counts {
  public:
    void reset(std::size_t slots) {
        counts_.assign(slots, 0);
        groups_.assign((slots + group_size - 1) / group_size, 0);
        position_ = 0;
        below_ = 0;
        total_ = 0;
    }

    // Without a branch on the slot, which falls on either side of the pointer at random.
    void add(std::uint32_t slot) {
        ++counts_[slot];
        ++groups_[slot >> group_bits];
        ++total_;
        below_ += static_cast<std::size_t>(slot < position_);
    }

    void remove(std::uint32_t slot) {
        --counts_[slot];
        --groups_[slot >> group_bits];
        --total_;
        below_ -= static_cast<std::size_t>(slot < position_);
    }

    [[nodiscard]] std::size_t total() const noexcept { return total_; }
    /// The number of samples in the slots under the one at returned last.
    [[nodiscard]] std::size_t below() const noexcept { return below_; }

    /// The slot of the sample at place t (from 0) of the disc's samples in order; t < total().
    std::size_t at(std::size_t t) {
        while (below_ > t) {
            if (position_ % group_size == 0 && position_ >= group_size &&
                below_ - groups_[(position_ >> group_bits) - 1] > t) {
                position_ -= group_size;
                below_ -= groups_[position_ >> group_bits];
                continue;
            }
            --position_;
            below_ -= counts_[position_];
        }
        while (below_ + counts_[position_] <= t) {
            if (position_ % group_size == 0 && below_ + groups_[position_ >> group_bits] <= t) {
                below_ += groups_[position_ >> group_bits];
                position_ += group_size;
                continue;
            }
            below_ += counts_[position_];
            ++position_;
        }
        return position_;
    }

  private:
    std::vector<std::uint32_t> counts_;
    std::vector<std::uint32_t> groups_;
    std::size_t position_ = 0;
    std::size_t below_ = 0;
    std::size_t total_ = 0;
};

/// The positions that leave and enter the two discs in one step, as offsets from the centre in
/// a region of the given stride: one of each for each of the 2 r + 1 lines the discs span.
struct Step {
    std::vector<std::ptrdiff_t> inner_out;
    std::vector<std::ptrdiff_t> outer_out;
    std::vector<std::ptrdiff_t> inner_in;
    std::vector<std::ptrdiff_t> outer_in;
};

/// The two discs of a radius in regions of a stride: for each offset d from -r to r (at d + r)
/// the half-widths, the largest dx with dx^2 + d^2 <= r^2 (inner) and <= r^2 + r (outer), and
/// the steps to the right, to the left and down.
struct Discs {
    std::size_t radius = 0;
    std::vector<std::ptrdiff_t> inner;
    std::vector<std::ptrdiff_t> outer;
    /// The bounds of dx^2 + dy^2 of the two discs.
    std::ptrdiff_t inner_limit = 0;
    std::ptrdiff_t outer_limit = 0;
    Step right;
    Step left;
    Step down;

    Discs(std::size_t r, std::ptrdiff_t stride, MedianDiscs choice = MedianDiscs::two_mean)
        : radius(r), inner(2 * r + 1), outer(2 * r + 1) {
        const auto r2 = static_cast<std::uint64_t>(r) * r;
        // With one disc, both discs are the one of r^2 + r / 2.
        const bool one = choice == MedianDiscs::one;
        inner_limit = static_cast<std::ptrdiff_t>(one ? r2 + r / 2 : r2);
        outer_limit = static_cast<std::ptrdiff_t>(one ? r2 + r / 2 : r2 + r);
        for (std::size_t k = 0; k <= 2 * r; ++k) {
            const std::uint64_t d = k > r ? k - r : r - k;
            inner[k] = static_cast<std::ptrdiff_t>(
                whole_root(static_cast<std::uint64_t>(inner_limit) - d * d));
            outer[k] = static_cast<std::ptrdiff_t>(
                whole_root(static_cast<std::uint64_t>(outer_limit) - d * d));
        }
        for (std::size_t k = 0; k <= 2 * r; ++k) {
            const auto d = static_cast<std::ptrdiff_t>(k) - static_cast<std::ptrdiff_t>(r);
            const std::ptrdiff_t wi = inner[k];
            const std::ptrdiff_t wo = outer[k];
            // From x to x + 1 on row d: x - w leaves, x + 1 + w enters.
            right.inner_out.push_back(d * stride - wi);
            right.outer_out.push_back(d * stride - wo);
            right.inner_in.push_back(d * stride + wi + 1);
            right.outer_in.push_back(d * stride + wo + 1);
            // From x to x - 1: x + w leaves, x - 1 - w enters.
            left.inner_out.push_back(d * stride + wi);
            left.outer_out.push_back(d * stride + wo);
            left.inner_in.push_back(d * stride - wi - 1);
            left.outer_in.push_back(d * stride - wo - 1);
            // From y to y + 1 on column d: y - w leaves, y + 1 + w enters.
            down.inner_out.push_back(d - wi * stride);
            down.outer_out.push_back(d - wo * stride);
            down.inner_in.push_back(d + (wi + 1) * stride);
            down.outer_in.push_back(d + (wo + 1) * stride);
        }
    }
};

/// The working memory of one block.
struct Worker {
    /// The values reached, sorted by key, each with its place (column, and row times 2^16) in
    /// the rectangle reached.
    std::vector<std::pair<std::uint64_t, std::uint32_t>> sorted;
    /// The rank of each place reached.
    std::vector<std::uint32_t> ranks;
    /// The slot of each position of the region.
    std::vector<std::uint32_t> region;
    /// For each column and row reached, the columns and rows of the region that fold onto it.
    std::vector<std::size_t> column_starts;
    std::vector<std::ptrdiff_t> column_folds;
    std::vector<std::size_t> row_starts;
    std::vector<std::ptrdiff_t> row_folds;
    Counts inner;
    Counts outer;
};

/// The share of a block's ranks that the slots of its counts gather.
struct Slots {
    unsigned bits = 0;
    std::size_t ranks = 0;
};

/// One disc around a centre at (u, v) of the region: how many of its positions fold onto the
/// place reached, for the place's rank within a slot.
struct Disc {
    const Worker* worker = nullptr;
    std::ptrdiff_t u = 0;
    std::ptrdiff_t v = 0;
    std::ptrdiff_t limit = 0;

    [[nodiscard]] std::size_t positions_at(std::uint32_t place) const {
        const std::size_t column = place & 0xFFFFU;
        const std::size_t row = place >> 16U;
        std::size_t found = 0;
        for (std::size_t a = worker->row_starts[row]; a < worker->row_starts[row + 1]; ++a) {
            const std::ptrdiff_t dy = worker->row_folds[a] - v;
            for (std::size_t b = worker->column_starts[column];
                 b < worker->column_starts[column + 1]; ++b) {
                const std::ptrdiff_t dx = worker->column_folds[b] - u;
                found += static_cast<std::size_t>(dx * dx + dy * dy <= limit);
            }
        }
        return found;
    }
};

/// The rank of the sample at place t (from 0) of a disc's samples in order: the slot by the
/// counts, and within a slot of several ranks the rank by counting the disc's positions there.
std::size_t rank_of_place(Counts& counts, std::size_t t, const Slots& slots, const Disc& disc) {
    const std::size_t slot = counts.at(t);
    if (slots.bits == 0) {
        return slot;
    }
    std::size_t below = counts.below();
    const std::size_t first = slot << slots.bits;
    const std::size_t last = std::min(slots.ranks, first + (std::size_t{1} << slots.bits));
    for (std::size_t k = first; k < last; ++k) {
        below += disc.positions_at(disc.worker->sorted[k].second);
        if (below > t) {
            return k;
        }
    }
    throw std::logic_error("median_scale: the counts of a slot do not match its ranks");
}

/// The median of a disc of n > 0 samples: the middle value, or the mean of the two middle values.
double median_of(Counts& counts, const Slots& slots, const Disc& disc) {
    const std::size_t n = counts.total();
    const std::size_t t = (n - 1) / 2;
    const auto& sorted = disc.worker->sorted;
    const double lower = key_value(sorted[rank_of_place(counts, t, slots, disc)].first);
    if (n % 2 == 1) {
        return lower;
    }
    const double upper = key_value(sorted[rank_of_place(counts, t + 1, slots, disc)].first);
    return (lower + upper) / 2.0;
}

/// Counts of at most this many slots stay in the fast caches: larger blocks gather ranks.
constexpr std::size_t most_slots = std::size_t{1} << 15U;

/// The lists of the region's columns (or rows) that fold onto each column (row) reached: starts
/// for each of the reached ones and one more, and the folds.
void fold_lists(std::span<const std::size_t> reached_of, std::size_t reached_count,
                std::vector<std::size_t>& starts, std::vector<std::ptrdiff_t>& folds) {
    starts.assign(reached_count + 1, 0);
    for (const std::size_t at : reached_of) {
        ++starts[at + 1];
    }
    for (std::size_t k = 0; k < reached_count; ++k) {
        starts[k + 1] += starts[k];
    }
    folds.resize(reached_of.size());
    std::vector<std::size_t> next(starts.begin(), starts.end() - 1);
    for (std::size_t u = 0; u < reached_of.size(); ++u) {
        folds[next[reached_of[u]]++] = static_cast<std::ptrdiff_t>(u);
    }
}

/// The extent of the positions of a line of n samples that the offsets first .. last (any
/// integers) reach after the reflection: the least and the greatest.
std::pair<std::size_t, std::size_t> reached(std::ptrdiff_t first, std::ptrdiff_t last,
                                            std::size_t n) {
    if (last - first + 1 >= static_cast<std::ptrdiff_t>(2 * n)) {
        return {0, n - 1};
    }
    std::size_t low = n;
    std::size_t high = 0;
    for (std::ptrdiff_t i = first; i <= last; ++i) {
        const std::size_t at = reflected(i, n);
        low = std::min(low, at);
        high = std::max(high, at);
    }
    return {low, high};
}

/// Moves the discs by a step from the centre at region position c; with one_disc only the inner
/// one, which is then the one disc.
template <bool one_disc>
void move(const std::uint32_t* region, std::ptrdiff_t c, const Step& step, Counts& inner,
          Counts& outer) {
    const std::size_t lines = step.inner_out.size();
    if constexpr (one_disc) {
        for (std::size_t k = 0; k < lines; ++k) {
            const std::uint32_t leaving = region[c + step.inner_out[k]];
            const std::uint32_t entering = region[c + step.inner_in[k]];
            if (leaving != no_rank) {
                inner.remove(leaving);
            }
            if (entering != no_rank) {
                inner.add(entering);
            }
        }
        return;
    }
    for (std::size_t k = 0; k < lines; ++k) {
        const std::uint32_t leaving_inner = region[c + step.inner_out[k]];
        const std::uint32_t leaving_outer = region[c + step.outer_out[k]];
        const std::uint32_t entering_inner = region[c + step.inner_in[k]];
        const std::uint32_t entering_outer = region[c + step.outer_in[k]];
        if (leaving_inner != no_rank) {
            inner.remove(leaving_inner);
        }
        if (leaving_outer != no_rank) {
            outer.remove(leaving_outer);
        }
        if (entering_inner != no_rank) {
            inner.add(entering_inner);
        }
        if (entering_outer != no_rank) {
            outer.add(entering_outer);
        }
    }
}

/// Runs body(begin, end) over [0, count): on the threads of parallel in pieces of grain, or at
/// once on the calling thread without parallel.
void for_range(std::size_t count, std::size_t grain, const ExecutionContext* parallel,
               const std::function<void(std::size_t, std::size_t)>& body) {
    if (parallel == nullptr) {
        body(0, count);
    } else {
        parallel_for(count, grain, *parallel, body);
    }
}

/// Buckets of the sort of a block whose threads share it, and rows of the plane per piece of
/// its counting.
constexpr std::size_t sort_buckets = 256;
constexpr std::size_t sort_rows = 16;

/// A block of output samples [x0, x1) x [y0, y1) and what its traversal needs.
struct Block {
    std::size_t x0 = 0;
    std::size_t x1 = 0;
    std::size_t y0 = 0;
    std::size_t y1 = 0;
    Slots slots;
    std::size_t slot_count = 0;
};

/// The values of the positions of the plane reached from rows cy0 .. cy1 and columns
/// cx0 .. cx1, sorted by key and place into worker.sorted. Without parallel by one sort; with it
/// by buckets of keys between values of a sample of them, each bucket sorted on its own. The order
/// is the same either way: key, then place.
void sort_reached(std::span<const double> source, PlaneSize size, std::size_t cx0, std::size_t cx1,
                  std::size_t cy0, std::size_t cy1, Worker& worker,
                  const ExecutionContext* parallel) {
    const auto place = [&](std::size_t cx, std::size_t cy) {
        return static_cast<std::uint32_t>(((cy - cy0) << 16U) | (cx - cx0));
    };
    worker.sorted.clear();
    if (parallel == nullptr) {
        for (std::size_t cy = cy0; cy <= cy1; ++cy) {
            const double* line = source.data() + cy * size.width;
            for (std::size_t cx = cx0; cx <= cx1; ++cx) {
                if (std::isfinite(line[cx])) {
                    worker.sorted.emplace_back(order_key(line[cx]), place(cx, cy));
                }
            }
        }
        std::sort(worker.sorted.begin(), worker.sorted.end());
        return;
    }
    // The bounds of the buckets: keys of a sample of the positions, evenly spread.
    const std::size_t width = cx1 - cx0 + 1;
    const std::size_t height = cy1 - cy0 + 1;
    const std::size_t every = std::max<std::size_t>(1, width * height / (sort_buckets * 16));
    std::vector<std::uint64_t> bounds;
    for (std::size_t k = 0; k < width * height; k += every) {
        const double value = source[(cy0 + k / width) * size.width + cx0 + k % width];
        if (std::isfinite(value)) {
            bounds.push_back(order_key(value));
        }
    }
    std::sort(bounds.begin(), bounds.end());
    std::vector<std::uint64_t> splitters;
    for (std::size_t b = 1; b < sort_buckets && !bounds.empty(); ++b) {
        splitters.push_back(bounds[b * bounds.size() / sort_buckets]);
    }
    const auto bucket_of = [&](std::uint64_t key) {
        return static_cast<std::size_t>(std::upper_bound(splitters.begin(), splitters.end(), key) -
                                        splitters.begin());
    };
    // Counted for pieces of rows, then written where each piece's share of each bucket starts.
    const std::size_t pieces = (height + sort_rows - 1) / sort_rows;
    std::vector<std::size_t> starts(pieces * sort_buckets, 0);
    const auto rows_of = [&](std::size_t piece) {
        return std::pair{cy0 + piece * sort_rows, std::min(cy1 + 1, cy0 + (piece + 1) * sort_rows)};
    };
    parallel_for(pieces, 1, *parallel, [&](std::size_t begin, std::size_t end) {
        for (std::size_t piece = begin; piece < end; ++piece) {
            std::size_t* counts = starts.data() + piece * sort_buckets;
            const auto [first, last] = rows_of(piece);
            for (std::size_t cy = first; cy < last; ++cy) {
                const double* line = source.data() + cy * size.width;
                for (std::size_t cx = cx0; cx <= cx1; ++cx) {
                    if (std::isfinite(line[cx])) {
                        ++counts[bucket_of(order_key(line[cx]))];
                    }
                }
            }
        }
    });
    std::vector<std::size_t> bucket_starts(sort_buckets + 1, 0);
    std::size_t total = 0;
    for (std::size_t b = 0; b < sort_buckets; ++b) {
        bucket_starts[b] = total;
        for (std::size_t piece = 0; piece < pieces; ++piece) {
            const std::size_t count = starts[piece * sort_buckets + b];
            starts[piece * sort_buckets + b] = total;
            total += count;
        }
    }
    bucket_starts[sort_buckets] = total;
    worker.sorted.resize(total);
    parallel_for(pieces, 1, *parallel, [&](std::size_t begin, std::size_t end) {
        for (std::size_t piece = begin; piece < end; ++piece) {
            std::size_t* next = starts.data() + piece * sort_buckets;
            const auto [first, last] = rows_of(piece);
            for (std::size_t cy = first; cy < last; ++cy) {
                const double* line = source.data() + cy * size.width;
                for (std::size_t cx = cx0; cx <= cx1; ++cx) {
                    if (std::isfinite(line[cx])) {
                        const std::uint64_t key = order_key(line[cx]);
                        worker.sorted[next[bucket_of(key)]++] = {key, place(cx, cy)};
                    }
                }
            }
        }
    });
    parallel_for(sort_buckets, 1, *parallel, [&](std::size_t begin, std::size_t end) {
        for (std::size_t b = begin; b < end; ++b) {
            const auto first = static_cast<std::ptrdiff_t>(bucket_starts[b]);
            const auto last = static_cast<std::ptrdiff_t>(bucket_starts[b + 1]);
            std::sort(worker.sorted.begin() + first, worker.sorted.begin() + last);
        }
    });
}

/// Prepares the block of output samples [x0, x1) x [y0, y1): sorts the values its region reaches
/// and lays out their slots over the region with the given stride. With parallel, on its
/// threads.
Block prepare_block(std::span<const double> source, PlaneSize size, const Discs& discs,
                    std::size_t stride, std::size_t x0, std::size_t x1, std::size_t y0,
                    std::size_t y1, Worker& worker, const ExecutionContext* parallel) {
    const auto r = static_cast<std::ptrdiff_t>(discs.radius);
    const auto left = static_cast<std::ptrdiff_t>(x0) - r;
    const auto top = static_cast<std::ptrdiff_t>(y0) - r;
    const auto right = static_cast<std::ptrdiff_t>(x1) - 1 + r;
    const auto bottom = static_cast<std::ptrdiff_t>(y1) - 1 + r;
    // The positions of the plane that the region reaches, a rectangle.
    const auto [cx0, cx1] = reached(left, right, size.width);
    const auto [cy0, cy1] = reached(top, bottom, size.height);
    const std::size_t reached_width = cx1 - cx0 + 1;
    // Their values sorted: the ranks.
    sort_reached(source, size, cx0, cx1, cy0, cy1, worker, parallel);
    Block block{.x0 = x0, .x1 = x1, .y0 = y0, .y1 = y1, .slots = {}, .slot_count = 0};
    block.slots.ranks = worker.sorted.size();
    while ((block.slots.ranks >> block.slots.bits) > most_slots) {
        ++block.slots.bits;
    }
    block.slot_count =
        (block.slots.ranks + (std::size_t{1} << block.slots.bits) - 1) >> block.slots.bits;
    worker.ranks.assign(reached_width * (cy1 - cy0 + 1), no_rank);
    for_range(worker.sorted.size(), std::size_t{1} << 16U, parallel,
              [&](std::size_t begin, std::size_t end) {
                  for (std::size_t k = begin; k < end; ++k) {
                      const std::uint32_t place = worker.sorted[k].second;
                      worker.ranks[(place >> 16U) * reached_width + (place & 0xFFFFU)] =
                          static_cast<std::uint32_t>(k);
                  }
              });
    // The slots laid out over the region, the reflection unfolded.
    const auto region_width = static_cast<std::size_t>(right - left + 1);
    const auto region_height = static_cast<std::size_t>(bottom - top + 1);
    std::vector<std::size_t> columns(region_width);
    for (std::size_t u = 0; u < region_width; ++u) {
        columns[u] = reflected(left + static_cast<std::ptrdiff_t>(u), size.width) - cx0;
    }
    std::vector<std::size_t> rows(region_height);
    for (std::size_t v = 0; v < region_height; ++v) {
        rows[v] = reflected(top + static_cast<std::ptrdiff_t>(v), size.height) - cy0;
    }
    worker.region.resize(stride * region_height);
    const unsigned bits = block.slots.bits;
    for_range(region_height, 64, parallel, [&](std::size_t begin, std::size_t end) {
        for (std::size_t v = begin; v < end; ++v) {
            const std::uint32_t* line = worker.ranks.data() + rows[v] * reached_width;
            std::uint32_t* out = worker.region.data() + v * stride;
            for (std::size_t u = 0; u < region_width; ++u) {
                const std::uint32_t rank = line[columns[u]];
                out[u] = rank == no_rank ? no_rank : rank >> bits;
            }
        }
    });
    if (bits > 0) {
        fold_lists(columns, reached_width, worker.column_starts, worker.column_folds);
        fold_lists(rows, cy1 - cy0 + 1, worker.row_starts, worker.row_folds);
    }
    return block;
}

/// The medians of the rows ya .. yb - 1 of a prepared block, with the counts given; with
/// one_disc (MedianDiscs::one, whose two discs are the same) only the inner counts are kept, and
/// the median of that disc is the result.
template <bool one_disc>
void traverse(std::span<const double> source, PlaneSize size, const Discs& discs,
              std::size_t stride, const Block& block, std::size_t ya, std::size_t yb,
              const Worker& worker, Counts& inner, Counts& outer, std::span<double> target,
              const ExecutionContext& context) {
    const auto r = static_cast<std::ptrdiff_t>(discs.radius);
    const std::size_t x0 = block.x0;
    const std::size_t x1 = block.x1;
    const std::size_t y0 = block.y0;
    inner.reset(block.slot_count);
    if constexpr (!one_disc) {
        outer.reset(block.slot_count);
    }
    const std::uint32_t* region = worker.region.data();
    const auto at = [&](std::size_t x, std::size_t y) {
        return static_cast<std::ptrdiff_t>((y - y0) * stride + (x - x0)) +
               r * static_cast<std::ptrdiff_t>(stride + 1);
    };

    // The discs around the first sample.
    {
        const std::ptrdiff_t c = at(x0, ya);
        const std::ptrdiff_t* wi = discs.inner.data() + r;
        const std::ptrdiff_t* wo = discs.outer.data() + r;
        for (std::ptrdiff_t dy = -r; dy <= r; ++dy) {
            if constexpr (one_disc) {
                for (std::ptrdiff_t dx = -wi[dy]; dx <= wi[dy]; ++dx) {
                    const std::uint32_t k =
                        region[c + dy * static_cast<std::ptrdiff_t>(stride) + dx];
                    if (k != no_rank) {
                        inner.add(k);
                    }
                }
                continue;
            }
            for (std::ptrdiff_t dx = -wo[dy]; dx <= wo[dy]; ++dx) {
                const std::uint32_t k = region[c + dy * static_cast<std::ptrdiff_t>(stride) + dx];
                if (k == no_rank) {
                    continue;
                }
                outer.add(k);
                if (dx >= -wi[dy] && dx <= wi[dy]) {
                    inner.add(k);
                }
            }
        }
    }
    const auto result = [&](std::size_t x, std::size_t y) {
        const std::size_t i = y * size.width + x;
        const double value = source[i];
        if (!std::isfinite(value)) {
            target[i] = value;
            return;
        }
        const auto u = static_cast<std::ptrdiff_t>(x - x0) + r;
        const auto v = static_cast<std::ptrdiff_t>(y - y0) + r;
        const Disc inside{.worker = &worker, .u = u, .v = v, .limit = discs.inner_limit};
        if constexpr (one_disc) {
            target[i] = median_of(inner, block.slots, inside);
        } else {
            const Disc outside{.worker = &worker, .u = u, .v = v, .limit = discs.outer_limit};
            target[i] =
                (median_of(inner, block.slots, inside) + median_of(outer, block.slots, outside)) /
                2.0;
        }
    };
    // The serpentine: rows of even place from left to right, the others back.
    for (std::size_t y = ya; y < yb; ++y) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        if ((y - ya) % 2 == 0) {
            for (std::size_t x = x0; x < x1; ++x) {
                result(x, y);
                if (x + 1 < x1) {
                    move<one_disc>(region, at(x, y), discs.right, inner, outer);
                }
            }
            if (y + 1 < yb) {
                move<one_disc>(region, at(x1 - 1, y), discs.down, inner, outer);
            }
        } else {
            for (std::size_t x = x1; x-- > x0;) {
                result(x, y);
                if (x > x0) {
                    move<one_disc>(region, at(x, y), discs.left, inner, outer);
                }
            }
            if (y + 1 < yb) {
                move<one_disc>(region, at(x0, y), discs.down, inner, outer);
            }
        }
    }
}

/// Rows of output per piece of a block whose threads share it.
constexpr std::size_t strip_rows = 8;

/// The smallest side of a block for a radius: a quarter of it, at least 8.
std::size_t smallest_block(std::size_t radius) { return std::max<std::size_t>(8, radius / 4); }

} // namespace

MedianLayout median_layout(PlaneSize size, std::size_t radius, std::size_t scratch_bytes,
                           unsigned threads) noexcept {
    // Blocks of about twice the radius keep the sorting at a few comparisons per sample; smaller
    // ones, down to a quarter of the radius, let more threads work within the memory allowed.
    const std::size_t largest = std::max<std::size_t>(32, 2 * radius);
    const std::size_t smallest = smallest_block(radius);
    threads = std::max(threads, 1U);
    MedianLayout layout;
    for (std::size_t block = largest;; block /= 2) {
        block = std::max(block, smallest);
        const std::size_t bytes = std::max<std::size_t>(1, median_block_bytes(size, radius, block));
        layout.block = block;
        layout.workers =
            static_cast<unsigned>(std::clamp<std::size_t>(scratch_bytes / bytes, 1, threads));
        if (layout.workers >= threads || block == smallest) {
            break;
        }
    }
    if (2 * layout.workers > threads) {
        return layout;
    }
    // Where fewer than half of the threads would have a block of their own, they share one
    // block at a time, the largest that the memory allows with their counts.
    layout.shared = true;
    layout.workers = 1;
    const std::size_t counts = bytes_per_slot * most_slots * threads;
    for (std::size_t block = largest;; block /= 2) {
        block = std::max(block, smallest);
        layout.block = block;
        if (median_block_bytes(size, radius, block) + counts <= scratch_bytes ||
            block == smallest) {
            return layout;
        }
    }
}

std::size_t median_block_bytes(PlaneSize size, std::size_t radius, std::size_t block) noexcept {
    const std::size_t side = block + 2 * radius;
    const std::size_t reached = std::min(side, size.width) * std::min(side, size.height);
    return bytes_per_reached * reached + bytes_per_slot * std::min(reached, most_slots) +
           bytes_per_region * side * side + bytes_per_line * 2 * side;
}

std::size_t median_scratch_bytes(PlaneSize size, std::size_t radius, std::size_t bytes_per_pixel,
                                 unsigned threads) noexcept {
    const std::size_t floor =
        std::min(most_median_floor, static_cast<std::size_t>(std::max(threads, 1U)) *
                                        median_block_bytes(size, radius, smallest_block(radius)));
    return std::max(bytes_per_pixel * size.count(), floor);
}

void median_scale(std::span<const double> source, PlaneSize size, std::size_t radius,
                  std::span<double> target, std::size_t scratch_bytes,
                  const ExecutionContext& context, MedianDiscs disc_choice) {
    if (radius == 0) {
        throw std::invalid_argument("median_scale: the radius must be at least 1");
    }
    if (source.size() != size.count() || target.size() != size.count()) {
        throw std::invalid_argument("median_scale: the planes do not have the size given");
    }
    if (size.count() == 0) {
        return;
    }
    if (size.count() >= no_rank) {
        throw std::invalid_argument("median_scale: the plane has too many samples");
    }
    const MedianLayout layout = median_layout(size, radius, scratch_bytes, context.thread_count());
    const std::size_t stride = layout.block + 2 * radius;
    // A place reached is kept as its column and row in 16 bits each.
    if (std::min(stride, size.width) > place_limit || std::min(stride, size.height) > place_limit) {
        throw std::invalid_argument("median_scale: the radius is too large for this plane");
    }
    const Discs discs(radius, static_cast<std::ptrdiff_t>(stride), disc_choice);
    const auto traverse_block = disc_choice == MedianDiscs::one ? traverse<true> : traverse<false>;
    const std::size_t across = (size.width + layout.block - 1) / layout.block;
    const std::size_t blocks = across * ((size.height + layout.block - 1) / layout.block);
    const auto block_at = [&](std::size_t b) {
        const std::size_t x0 = (b % across) * layout.block;
        const std::size_t y0 = (b / across) * layout.block;
        return std::array<std::size_t, 4>{x0, std::min(x0 + layout.block, size.width), y0,
                                          std::min(y0 + layout.block, size.height)};
    };

    if (layout.shared) {
        // One block at a time, its sort and its strips of rows on all threads.
        ExecutionContext quiet = context;
        quiet.progress = nullptr;
        Worker worker;
        for (std::size_t b = 0; b < blocks; ++b) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            const auto [x0, x1, y0, y1] = block_at(b);
            const Block block =
                prepare_block(source, size, discs, stride, x0, x1, y0, y1, worker, &quiet);
            const std::size_t strips = (y1 - y0 + strip_rows - 1) / strip_rows;
            parallel_for(strips, 1, quiet, [&](std::size_t begin, std::size_t end) {
                Counts inner;
                Counts outer;
                for (std::size_t s = begin; s < end; ++s) {
                    traverse_block(source, size, discs, stride, block, y0 + s * strip_rows,
                                   std::min(y1, y0 + (s + 1) * strip_rows), worker, inner, outer,
                                   target, quiet);
                }
            });
            if (context.progress) {
                context.progress(static_cast<double>(b + 1) / static_cast<double>(blocks));
            }
        }
        return;
    }

    ExecutionContext limited = context;
    limited.thread_limit = layout.workers;
    // The working memory of the blocks, one for each block that runs at a time.
    std::mutex mutex;
    std::vector<std::unique_ptr<Worker>> free;
    const auto take = [&] {
        const std::lock_guard<std::mutex> lock(mutex);
        if (free.empty()) {
            return std::make_unique<Worker>();
        }
        std::unique_ptr<Worker> worker = std::move(free.back());
        free.pop_back();
        return worker;
    };
    const auto give_back = [&](std::unique_ptr<Worker> worker) {
        const std::lock_guard<std::mutex> lock(mutex);
        free.push_back(std::move(worker));
    };
    parallel_for(blocks, 1, limited, [&](std::size_t begin, std::size_t end) {
        std::unique_ptr<Worker> worker = take();
        for (std::size_t b = begin; b < end; ++b) {
            const auto [x0, x1, y0, y1] = block_at(b);
            const Block block =
                prepare_block(source, size, discs, stride, x0, x1, y0, y1, *worker, nullptr);
            traverse_block(source, size, discs, stride, block, y0, y1, *worker, worker->inner,
                           worker->outer, target, context);
        }
        give_back(std::move(worker));
    });
}

} // namespace starbench::detail
