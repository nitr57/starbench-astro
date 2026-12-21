// SPDX-License-Identifier: GPL-3.0-or-later

// The judging of a drizzle's samples against its first result (reject_outliers, drizzle.cpp) on
// the CPU for several samples side by side, in the vector registers of the processor: the
// declarations shared by drizzle.cpp, which chooses the path (BlotLanes), and the file that
// compiles drizzle_lanes.h (drizzle_lanes2.cpp). This header holds plain declarations only, as
// calibration_vector.h does.

#pragma once

#include <cstddef>
#include <cstdint>

namespace starbench::detail {

/// What judging a sample needs of the channel of the first result it is judged against: the
/// channel's plane and the statistics of the sample's frame in that channel
/// (IntegratedFrame), sigma being noise times rejection_scale.
struct BlotChannel {
    const float* model;
    double output_reference;
    double output_scale;
    double output_offset;
    double rejection_offset;
    double rejection_scale;
    double rejection_reference;
    double sigma;
};

/// Samples of a frame whose 16 taps of Keys' kernel all lie inside the first result (of width
/// columns), each judged as reject_outliers judges it where those taps are all finite: the first
/// result read at its point, and its deviation from that as a share of the limits of its noise
/// and of the range of the central taps (all 16 in a mosaic) times tolerance. Decided are the
/// samples whose taps weigh less than least_weight (excess 0) and those within grow of those
/// limits (excess the share, or 0 on a side that is not clipped); the others, and those with a
/// tap that is not finite, are left to reject_outliers. Per sample i below count:
struct BlotSamples {
    std::size_t count;
    /// The index in its channel's plane of the tap at (-1, -1) from the point.
    const std::size_t* corner;
    /// The point's place between its taps: fx - floor(fx) and fy - floor(fy).
    const double* tx;
    const double* ty;
    /// The sample as read.
    const float* sample;
    /// Its channel among channels.
    const std::uint32_t* channel;
    const BlotChannel* channels;
    std::size_t width;
    double sigma_low;
    double sigma_high;
    double tolerance;
    double least_weight;
    float grow;
    bool clip_low;
    bool clip_high;
    bool mosaic;
    /// Written: 1 where the sample was decided, with its excess; 0 elsewhere.
    std::uint8_t* decided;
    float* excess;
};

/// The ways the CPU judges such samples: one after the other (scalar, in drizzle.cpp), or two
/// side by side in the vector instructions every processor of the architecture has (SSE2 on
/// x86-64, NEON on AArch64). Both give the same bits. Four side by side with AVX2 were slower
/// than two in measurements: the taps, read from scattered places of the first result, cost
/// more to gather into the wider registers than the arithmetic saves.
enum class BlotLanes {
    scalar,
    lanes2,
};

/// Whether this build offers the path on this processor.
[[nodiscard]] bool blot_lanes_available(BlotLanes path) noexcept;

/// The path of the judging: the fastest available, or the one set by use_blot_lanes.
[[nodiscard]] BlotLanes blot_lanes() noexcept;

/// For tests: the judging takes this path (one that is available) until it is called again; with
/// fastest true, the fastest again. Not for use while a drizzle runs.
void use_blot_lanes(BlotLanes path, bool fastest = false) noexcept;

/// The samples along the path; those after the path's whole groups of lanes (all of them for
/// scalar) are left undecided.
void judge_blots(BlotLanes path, const BlotSamples& samples);

/// The vector path, for an even count. Defined where the compiler has vector extensions on
/// x86-64 or AArch64 (STARBENCH_BLOT_LANES2).
void judge_blots_lanes2(const BlotSamples& samples);

} // namespace starbench::detail
