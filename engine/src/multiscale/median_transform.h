// SPDX-License-Identifier: GPL-3.0-or-later

// One scale of the multiscale median transform with discs, exact at every scale.
//
// The multiscale median transform (J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and
// Data Analysis: The Multiscale Approach", Cambridge University Press (1998), chapter 1)
// smooths an image at a series of scales, each scale the result of the one before filtered with
// a median of the next size, the sizes 3, 5, 9, 17, ... (radius 2^j at scale j) as the scales of
// the wavelet transform double. Starbench's scale of radius r is its own: the mean of two
// medians, one over the disc dx^2 + dy^2 <= r^2 and one over the disc dx^2 + dy^2 <= r^2 + r,
// which holds exactly the offsets closer than r + 1/2, so that the scale stands between the two
// discs and is less tied to the square grid than either. A median of an even
// count is the mean of its two middle values. Values are ordered as numbers, with -0 below +0 so
// that the order is total; the means are (a + b) / 2 in double precision. The borders are
// reflected with the edge sample repeated (... c b a | a b c ...: position -1 is 0, n is n - 1),
// again beyond one length (period 2n), so that every radius is defined on every plane, also one
// smaller than the disc. Samples that are not finite (NaN, infinities) are left out of every
// median and keep their values; every other sample is in both of its discs, so its medians always
// have a value. This is the rule at every scale: the full discs, no resampling, the same for 3
// samples across as for 2049.
//
// The algorithm. Sorting every window would cost about pi r^2 log r per sample. Here the plane is
// cut into square blocks of output samples; for each block the values of the image positions that
// its discs reach (its region, the block widened by r on each side, folded back into the plane by
// the reflection) are sorted once, which ranks them exactly, ties kept as equal values. The
// discs then travel through the block in a serpentine, row by row, and each step updates counts
// over those ranks: one sample leaves and one enters each disc on each of the 2 r + 1 rows (or
// columns) it spans. Two pointers keep the medians of the two discs, the rank below which half of
// each disc lies, and move from one sample to the next by as many places as the counts changed;
// a second level of counts, one per 64 ranks, lets them pass empty stretches of ranks quickly.
// Where a block reaches more than 2^15 values (large radii), so that counts over every rank would
// leave the fast caches, the counts gather runs of 2^k consecutive ranks (slots) and stay within
// 2^15 slots; the pointer then finds the slot of the median, and within it the median by going
// through the run's ranks in order and counting, for each, the positions of the disc that hold
// it (the reflection can fold several positions onto one).
// This is the running median of T. S. Huang, G. J. Yang and G. Y. Tang, "A fast two-dimensional
// median filtering algorithm", IEEE Transactions on Acoustics, Speech, and Signal Processing 27
// (1979), 13-18, over ranks local to a block as J. Suomela, "Median filtering is equivalent to
// sorting", arXiv:1406.1717 (2014), takes them, with counts in two levels as S. Perreault and P.
// Hebert, "Median filtering in constant time", IEEE Transactions on Image Processing 16 (2007),
// 2389-2394, keep their histograms. The two discs share the sorting, the ranks and the
// traversal. Every result is the value of a sample of the window (or the mean of two), found by
// counting, so it is exactly the median the definition gives, whatever the blocks are: the
// result does not depend on the number of threads or on the memory allowed.
//
// Cost per sample of a scale of radius r: about 8 r + 4 count updates (two discs, one sample in
// and one out per row) and the moves of the two pointers, plus the share of the sorting of the
// block's region, about ((b + 2 r) / b)^2 log2((b + 2 r)^2) comparisons for blocks of b samples
// across, and with slots of 2^k ranks the search within the median's slot, up to 2^k ranks per
// median; so it grows with r, not with r^2. Memory, for each block worked on at the same time: 20
// bytes for each position of the plane that the block's region reaches ((b + 2 r)^2 at most and
// never more than the plane), 4 bytes for each position of the region ((b + 2 r)^2), the counts
// (at most 2^15 slots, 9 bytes each) and 80 bytes per column of the region; median_block_bytes
// gives the sum. scratch_bytes bounds the sum over the blocks: the blocks are made smaller and
// fewer run at once where the threads would need more. Where fewer than half of the threads
// would have a block of their own (large radii), all threads share one block at a time instead,
// the largest that fits with their counts: they sort its values by buckets between values of a
// sample of them, each bucket on its own, and traverse it in strips of 8 rows, each with counts
// of its own. One block runs where even one needs more than scratch_bytes. A block may reach at
// most 2^16 columns and rows of the plane, which limits the radius only on planes of more than 2^16
// samples across (to about 2^14 there).
//
// The memory a process allows. A bound in bytes per pixel of the plane is too little on a small
// plane at a large radius: there one block alone reaches more of the plane than the bound gives
// each thread, and the threads share one block at a time, which on a plane of 1024 x 1024 at
// radius 64 took 35 times as long as a block per thread. median_scratch_bytes gives such a bound
// a floor of one block of the smallest side (a quarter of the radius, at least 8) for every
// thread, at most most_median_floor in all: per thread about 0.7 MB at radius 64, 2.4 MB at 128
// and 8.3 MB at 256 (the region of the block, 2.25 r across, sorted), so 530 MB for 64 threads
// at radius 256, which the cap still allows; beyond it the floor stops growing and the threads
// share blocks as before. median_layout says how a scale will run, for the tests.
//
// One disc. A caller can choose instead the median of a single disc, the offsets with
// dx^2 + dy^2 <= r^2 + r / 2: for whole offsets, those at most r^2 plus the whole part of r / 2
// from the centre, a disc between the two above (for r = 1 the inner one, for r = 2 the outer).
// It is a true median, a value of the window, whereas the mean of two medians is none, and beside
// a bright star, where the two discs hold different shares of its wing, that mean overshoots the
// sky more. The same traversal serves it with the counts of one disc, about half the count
// updates of two, and the median of the disc is the result as it is (no mean, which could
// overflow beside the largest doubles). Its memory is reckoned as for two discs.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <span>

namespace starbench::detail {

/// The radius of scale j of the multiscale median transform: 2^j (window sizes 3, 5, 9, 17, ...).
[[nodiscard]] constexpr std::size_t median_scale_radius(std::size_t scale) noexcept {
    return std::size_t{1} << scale;
}

/// The discs of a scale (see the top of this file).
enum class MedianDiscs {
    /// The mean of the medians of the discs r^2 and r^2 + r.
    two_mean,
    /// The median of the one disc r^2 + r / 2.
    one,
};

/// One scale of radius radius (at least 1) of source into target, as the top of this file
/// describes: at every finite sample the mean of the medians of the finite samples of its two
/// discs (or with MedianDiscs::one the median of its one disc); every sample that is not finite is
/// copied. target must not overlap source; both hold
/// size.count() samples. At most scratch_bytes of working memory, or what one block needs where
/// that is more (see the top of this file). Honours the context's thread limit and cancellation
/// (ProcessCancelled). Throws std::invalid_argument for radius 0, planes of another size, and a
/// block that would reach more than 2^16 columns or rows.
void median_scale(std::span<const double> source, PlaneSize size, std::size_t radius,
                  std::span<double> target, std::size_t scratch_bytes,
                  const ExecutionContext& context, MedianDiscs disc_choice = MedianDiscs::two_mean);

/// The working memory of one block of block samples across for a scale of radius radius on a
/// plane of the size (see the top of this file).
[[nodiscard]] std::size_t median_block_bytes(PlaneSize size, std::size_t radius,
                                             std::size_t block) noexcept;

/// The most working memory that the floor of median_scratch_bytes gives: 512 MiB.
inline constexpr std::size_t most_median_floor = std::size_t{512} << 20U;

/// The working memory for a scale of radius radius on a plane of the size, for a process that
/// allows bytes_per_pixel per sample: that bound, or where it is less, a block of the smallest
/// side for each of threads (at least 1), at most most_median_floor (see the top of this file).
[[nodiscard]] std::size_t median_scratch_bytes(PlaneSize size, std::size_t radius,
                                               std::size_t bytes_per_pixel,
                                               unsigned threads) noexcept;

/// How median_scale runs a scale of radius radius on a plane of the size with scratch_bytes and
/// threads (at least 1): the side of its blocks, how many run at once, and whether the threads
/// share one block at a time instead (see the top of this file).
struct MedianLayout {
    std::size_t block = 1;
    unsigned workers = 1;
    bool shared = false;
};
[[nodiscard]] MedianLayout median_layout(PlaneSize size, std::size_t radius,
                                         std::size_t scratch_bytes, unsigned threads) noexcept;

} // namespace starbench::detail
