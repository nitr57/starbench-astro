// SPDX-License-Identifier: GPL-3.0-or-later

// adaptive_histogram_equalisation: brings out local contrast in a stretched image by
// contrast-limited adaptive histogram equalisation. Every place gets a tone curve of its own, the
// distribution function of the histogram of the square region around it with the height of each
// bin limited, so that the tones common there spread over a wider range, by at most the contrast
// limit.
//
// Sources. Adaptive histogram equalisation and its contrast limiting: S. M. Pizer, E. P. Amburn,
// J. D. Austin, R. Cromartie, A. Geselowitz, T. Greer, B. ter Haar Romeny, J. B. Zimmerman and
// K. Zuiderveld, "Adaptive histogram equalization and its variations", Computer Vision, Graphics,
// and Image Processing 39 (1987) 355-368, DOI 10.1016/S0734-189X(87)80186-X, section 4.2: the
// limit on the slope of the curve as a multiple of the mean bin content (C = S N / n below), the
// height of each bin cut at a level P and the excess spread evenly over all bins, with P chosen
// so that the cut bins end at C after the spreading (P + L(P) = C, L(P) the excess per bin),
// found there by binary search. The name CLAHE comes from K. Zuiderveld, "Contrast Limited
// Adaptive Histogram Equalization", Graphics Gems IV, Academic Press (1994) 474-485, cited here
// for the name only. No code was taken from anywhere. Starbench's own parts: the way P is found
// exactly in doubles (on the CPU in closed form over groups of equal counts in descending order;
// on a device by bisection over whole heights and then one division, which gives the same double,
// equalisation_nodes.comp), the grid of overlapping regions with uniform cubic B-spline weights
// between 4 x 4 nodes, the distribution function linear within a bin and the colour rule below.
//
// The full rule, with the order of every operation, is the docstring of
// tests/make_adaptive_histogram_equalisation_reference.py, an independent NumPy implementation
// that wrote the tests' expected results; this file gives them bit for bit. In short, with the
// region size W (a multiple of 4, 64 to 4096), the contrast limit S (1 to 10) and the amount a:
//
//     n     = the greatest power of two <= W^2 / 16, kept within 256 .. 4096  (bins)
//     D     = W / 4                                    (the spacing of the nodes)
//     node (i, j) at the corner (i D, j D) between pixels, i = -1 .. ceil(width / D) + 1, j alike;
//           its region the pixels in [i D - W/2, i D + W/2) x [j D - W/2, j D + W/2) that lie in
//           the image (no padding or reflection), whose valid samples count in its histogram h
//     c     = clamp(v, 0, 1),  b = min(n - 1, floor(c n)),  f = c n - b   (bin and fraction)
//     C     = S N / n  (N = sum h);  h' = h if max h <= C, else min(h, P) + (C - P) with the P
//             for which no bin exceeds C (Pizer's limit, node_table)
//     m[k]  = (h'[0] + ... + h'[k-1]) / N, m[0] = 0, m[n] = 1, rounded to float (k / n for N = 0)
//     M     = sum over the 4 x 4 nodes around the pixel of w_i v_j (m[b] + f (m[b+1] - m[b])),
//             w and v the uniform cubic B-spline weights of the pixel's place between the nodes
//     J     = v + a (M - v), for 0 < v < 1; every other sample keeps its value bit for bit
//
// Each node's curve rises with a slope of at most S and at least 0, and the weights are positive,
// so the result rises with v within a bin at a slope of at most 1 + a (S - 1) (up to the rounding
// of the tables to float, n 2^-24 at most), and it is continuous: the weights have continuous
// first and second derivatives across the lines of the nodes, so no tile edges appear. Across a
// bin boundary a sample's own count moves to the next bin, which can lower its curve by about
// 1 / N. The noise of the sky grows by about 1 + a (S - 1), S where a = 1, since its tones are
// those most common in their regions; there is no noise threshold. A region of W pixels around a
// bright extended object holds much of the object, so the sky there becomes darker, and local
// maxima (cores of galaxies) can be raised towards white; an area larger than the region gains
// little contrast but can shift in brightness (a bright square larger than the region on a dark
// sky can become darker inside). S = 1 or a = 0 returns the image bit for bit, without computing
// anything, and keeps a linear image linear and a flux calibration in the header; with every
// other setting the result counts as stretched and the calibration is removed
// (changes_linearity_with, changes_flux_scale_with).
//
// Region Automatic takes W = one eighth of the shorter side of the image, rounded to the nearest
// multiple of 4 (halves upwards) and kept within 64 .. 4096. A Region Size that is not a multiple
// of 4 is refused by the check, as Convolution refuses a kernel without a middle: D must be a whole
// number of pixels, and rounding the size silently would compute with another size than the one
// given.
//
// Colour. Each channel, mono images and images with other than three channels treat each plane
// on its own, with its own histograms. Brightness on three channels treats I = (R + G + B) / 3
// (multiscale/opponent_colour.h), valid where all three channels are finite; where I is changed
// with_brightness gives the channels their new values, with the limits 2 sigma and 6 sigma from
// brightness_noise (multiscale/neighbour_noise.h) of the image: the ratios of the channels from
// six widths of the sky noise of I above black, their differences up to two widths, a smooth
// step between. Then Starbench's own rule keeps every channel from rising above 1 through the
// process: with delta_c the proposed change of channel c, the common factor
//     L = min(1, min over delta_c > 0 of (max(1, c) - c) / delta_c)
// scales all three changes (c + L delta_c; the proposed values where L = 1, the input where
// L = 0), capped at max(1, c) against rounding, so that the colour of a bright pixel stays and
// a channel that is above 1 already does not rise further. There is no lower clip. The tests on
// 0 and 1 apply to I, not to single channels: a pixel with a channel above 1 or below 0 is
// changed where its I lies in (0, 1), and kept whole where its I does not change.
//
// The tables are complete before equalised() reads them. Its double operations and the colour
// rule have a fixed order, without fused multiply-adds (-ffp-contract=off), and so has the sum of
// each table, in the order of the bins. That order is part of the rule: a vectorised loop must
// keep it for each sample and each table (vectorise over pixels or nodes, never over the nodes
// of one pixel or the bins of one table), or the device's results would no longer be the CPU's.
// Non-finite samples (whole pixels for Brightness) keep their bits and count in no histogram.
// Values outside (0, 1) keep their bits but count at the nearer end.
//
// On the device, equalisation_buffers builds the same tables from the whole input, and the
// column and row weights. The blocks and nodes belong to the image, never to an output tile.
// Only brightness_noise stays on the CPU. The four stages after the weights count D x D blocks,
// sum up to 16 per node and solve for P, accumulate in bin order, then divide and round in
// parallel. The last two stages share the two words of each sum between the table and a batch
// of scratch space. The device keeps the image and tables for adaptive_histogram_equalisation.comp
// to read in the tile loop. All kernels repeat the CPU's rounding (gpu/float64_way.h).
//
// Where the whole input or the extra working memory does not fit (equalisation_plan), the host
// can still prepare the same constants and upload them for the same sample kernel with tiled
// input. Where even this does not fit (adaptive_histogram_equalisation_on_processor), or the
// device refuses an allocation, the CPU computes the result and the process reports why.
// Neutral settings return the input on the CPU.
//
// Measured on a desktop graphics card with the tables made on the device (native doubles) against a
// CPU of 32 threads, on images of 61 and 150 megapixels with W from 64 to 1024 (S = 2, a = 0.5):
// mono and Each channel take 28 to 41 % less time on the device than on the CPU with 32 threads and
// 67 to 72 % less with 8; Brightness takes between 6 % less and 9 % more with 32 threads and 49
// to 54 % less with 8, as brightness_noise stays on the CPU. Besides that, the CPU checks the
// image and the settings, plans the device memory and the submissions, and copies the image and
// the result. Of the steps of the device's way measured one by one, these copies take the most:
// 264 to 286 ms of the 379 to 645 ms of those steps on 150 megapixels of three channels. The
// memory in use on the device rose by 2.0 to 4.3 times as much as with the tables made on the
// CPU (2.4 to 4.3 times on 150 megapixels), by at most 5.3 GiB (150 megapixels of three channels,
// Each channel, W = 256; the plan, equalisation_plan, gives 5.13 GiB of buffers there).
//
// CPU memory beyond input and result: the bin of each sample (2 bytes per pixel), freed as
// soon as the tables are made, and the tables, (ceil(width / D) + 3) (ceil(height / D) + 3)
// nodes of (n + 1) floats with n <= D^2. On an image much larger than the region that is about
// one node per D^2 pixels, 4 bytes per pixel at most (W = 64, 128, 256), 1 byte from W = 512 on.
// The three extra rows and columns of nodes weigh where a side is short: an image less than D
// high has four rows of nodes per column of blocks, 16 (n + 1) / (D height) bytes per pixel, about
// 100 bytes at W = 256 and a height of 10 pixels and 1 KB at a height of 1 (the width alike).
// While the tables are made, each thread holds the histograms of the blocks of one row of blocks,
// ceil(width / D) n counts of 4 bytes, whatever the height (16 KB per D pixels of width at
// W = 256). With Brightness, the noise measurement (brightness_noise) runs after the tables are
// made and needs up to about 14 bytes per pixel on images with large constant or invalid areas.
// The sizes of the tables and of the histograms of the threads are checked before allocation.
// An unaddressable size throws std::bad_alloc and is reported as a lack of memory. Each channel
// is treated in turn. The parallel loops write every bin and every table entry, including
// entries for invalid samples and empty regions, so none of these arrays is initialised first.
// Results do not depend on the number of threads. The previews are computed on the whole image
// (ReducedPreview::full): the region is a length in pixels that a reduced copy would not show.

#include "processes/adaptive_histogram_equalisation.h"
#include "processes/adaptive_histogram_equalisation_device.h"

#include "gpu/gpu_common.h"
#include "gpu/tiled_kernel.h"
#include "kernels/adaptive_histogram_equalisation.comp.h"
#include "multiscale/neighbour_noise.h"
#include "multiscale/opponent_colour.h"
#include "process/float_result.h"
#include "process/parallel.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

namespace options {
constexpr const char* fixed = "fixed";
constexpr const char* automatic = "automatic";
constexpr const char* brightness = "brightness";
constexpr const char* each_channel = "each_channel";
} // namespace options

/// The range of the region size in pixels; its steps of four keep the node spacing whole.
constexpr std::int64_t least_region = 64;
constexpr std::int64_t largest_region = 4096;
constexpr std::int64_t region_step = 4;
static_assert(detail::automatic_equalisation_region(0) == std::size_t{least_region} &&
              detail::automatic_equalisation_region(std::size_t{1} << 20U) ==
                  std::size_t{largest_region});

/// The fewest and most bins of a histogram.
constexpr std::size_t fewest_bins = 256;
constexpr std::size_t most_bins = 4096;

/// The bin of a sample that counts in no histogram (NaN or infinite).
constexpr std::uint16_t no_bin = 0xFFFF;
static_assert(most_bins <= no_bin);

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

ProcessDeclaration adaptive_histogram_equalisation_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "adaptive_histogram_equalisation";
    declaration.label = "Adaptive Histogram Equalisation";
    declaration.summary = "Brings out local contrast by contrast-limited adaptive histogram "
                          "equalisation (CLAHE): every place gets a tone curve from the histogram "
                          "of its surroundings.";
    declaration.description =
        "Gives every place of a stretched image a tone curve of its own, made from the histogram "
        "of the square region around it: the tones that are common there spread over a wider "
        "range, so faint structure in a nebula or in the arms of a galaxy gains contrast "
        "against its surroundings, in bright and dark parts of the image alike. This is "
        "contrast-limited adaptive histogram equalisation (CLAHE). Contrast Limit caps how "
        "steep a curve may become, so that smooth areas are not torn apart. Region Size sets "
        "the size of the surroundings: structures up to about that size gain contrast, larger "
        "ones gain little. The curves of neighbouring regions blend smoothly, without visible "
        "tiles.\n"
        "\n"
        "Use it on a stretched image, after noise reduction: on a linear image almost "
        "everything lies in the darkest tones. It has no noise threshold, so with Amount 1 the "
        "noise of the sky grows by about the contrast limit, as faint detail does. Around "
        "bright extended objects the sky can become darker over about the region size, and "
        "local peaks such as the cores of galaxies can be raised towards white. Where stars or "
        "the sky should stay as they are, protect them with a selection. Amount mixes the "
        "result with the image. With a Contrast Limit above 1 and an Amount above 0 the result "
        "no longer counts as linear data and a flux calibration in the header is removed; "
        "Contrast Limit 1 or Amount 0 change nothing.\n"
        "\n"
        "In a colour image Brightness equalises the mean of red, green and blue and keeps the "
        "colours; no channel is raised above 1 (white). Each channel equalises red, green and "
        "blue on their own and can shift the colour balance locally. Values at or below 0 and "
        "at or above 1 keep their values (with Brightness: pixels whose mean is there); they "
        "count in the histograms as 0 and 1. A sample without a value (NaN) or with an "
        "infinite value keeps it and does not count; with Each channel the other channels of "
        "its pixel are equalised as usual, with Brightness the whole pixel keeps its values and "
        "does not count. Previews are computed on the whole image.";
    declaration.keeps_size = true;
    // A tone curve of its own at every place: a linear image does not stay linear, and one unit
    // of the samples no longer stands for the same light. Only the neutral settings, which
    // return the image as it is, keep both, with the header keywords of a flux calibration.
    declaration.keeps_linearity = true;
    declaration.keeps_flux_scale = true;
    declaration.changes_linearity_with = [](const ParameterSet& parameters) {
        return parameters.real("contrast_limit") != 1.0 && parameters.real("amount") != 0.0;
    };
    declaration.changes_flux_scale_with = declaration.changes_linearity_with;
    // Values from 0 to 1 with 1 white: the histograms span that range.
    declaration.assumes_unit_range = true;
    // The region is a length in pixels with a floor of 64 and steps of four, and the histograms
    // judge single samples; a reduced copy would show another result (top of this file).
    declaration.reduced_preview = ReducedPreview::full;
    // The kernel repeats the CPU's operations on doubles in the same order (top of this file and
    // adaptive_histogram_equalisation.comp).
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    const ParameterCondition when_fixed{.parameter = "region", .options = {options::fixed}};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "region",
            .label = "Region",
            .help = "How the size of the regions is set. Fixed (the default) takes Region Size. "
                    "Automatic takes one eighth of the shorter side of the image, rounded to a "
                    "multiple of 4 pixels and kept within 64 to 4096 pixels.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = options::fixed,
                                                         .label = "Fixed",
                                                         .help = "Region Size gives the size."},
                                            ChoiceOption{.identifier = options::automatic,
                                                         .label = "Automatic",
                                                         .help = "One eighth of the shorter side "
                                                                 "of the image, from 64 to 4096 "
                                                                 "pixels."},
                                        },
                                    .default_value = options::fixed},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "region_size",
            .label = "Region Size",
            .help = "The side of the square region whose histogram sets the tone curve at each "
                    "place, in pixels, a multiple of 4: structures up to about this size gain "
                    "contrast against their surroundings, larger ones gain little. Used with "
                    "Region Fixed.",
            .kind = IntegerParameter{.default_value = 256,
                                     .minimum = least_region,
                                     .maximum = largest_region,
                                     .step = region_step,
                                     .scale = ControlScale::logarithmic,
                                     .unit = "px"},
            .advanced = false,
            .used_when = when_fixed,
        },
        ParameterDeclaration{
            .identifier = "contrast_limit",
            .label = "Contrast Limit",
            .help = "The steepest a tone curve may become, as a factor on the contrast. On the "
                    "sky, whose tones are the most common in their region, the noise grows by "
                    "about this factor with Amount 1, as faint structure does. 1 changes "
                    "nothing, 2 (the default) is moderate, 4 and more are strong.",
            .kind = RealParameter{.default_value = 2.0,
                                  .minimum = 1.0,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How much of the equalised result replaces the image: 1 all of it, 0.5 (the "
                    "default) half, 0 nothing.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "colour",
            .label = "Colour",
            .help = "How a colour image is equalised. Brightness (the default) equalises the "
                    "mean of red, green and blue and keeps the colour: in bright pixels the "
                    "ratios of the channels, near black their differences, so that colour noise "
                    "does not grow; no channel is raised above 1. Each channel equalises red, "
                    "green and blue on their own, which can shift the colour balance locally. "
                    "Mono images and images with other than three channels are always "
                    "equalised channel by channel.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = options::brightness,
                                                         .label = "Brightness",
                                                         .help = "Equalises the mean of red, "
                                                                 "green and blue and keeps the "
                                                                 "colours."},
                                            ChoiceOption{.identifier = options::each_channel,
                                                         .label = "Each channel",
                                                         .help = "Equalises red, green and blue "
                                                                 "each on its own."},
                                        },
                                    .default_value = options::brightness},
            .advanced = true,
        },
    };
    return declaration;
}

/// The settings of a run.
struct Settings {
    /// The region size W and the spacing of the nodes D = W / 4, in pixels.
    std::size_t region = 0;
    std::size_t step = 0;
    /// The number of bins n.
    std::size_t bins = 0;
    /// The contrast limit S and the amount a.
    double limit = 1.0;
    double amount = 0.0;
    bool brightness = true;
};

/// The number of bins n for the region size W: the greatest power of two <= W^2 / 16, kept within
/// fewest_bins .. most_bins.
std::size_t bin_count(std::size_t region) {
    const std::size_t target = region * region / 16;
    std::size_t bins = 1;
    while (bins * 2 <= target) {
        bins *= 2;
    }
    return std::clamp(bins, fewest_bins, most_bins);
}

/// The extent of the image and of the grid of nodes.
struct Grid {
    std::size_t width = 0;
    std::size_t height = 0;
    /// D and n of the settings.
    std::size_t step = 0;
    std::size_t bins = 0;
    /// Blocks of D x D pixels from the origin, the last ones cut short at the edges:
    /// ceil(width / D) and ceil(height / D).
    std::size_t blocks_x = 0;
    std::size_t blocks_y = 0;
    /// Nodes -1 .. blocks + 1 in each direction; array index k stands for node k - 1.
    std::size_t nodes_x = 0;
    std::size_t nodes_y = 0;

    Grid(std::size_t image_width, std::size_t image_height, const Settings& settings)
        : width(image_width), height(image_height), step(settings.step), bins(settings.bins),
          blocks_x((image_width + settings.step - 1) / settings.step),
          blocks_y((image_height + settings.step - 1) / settings.step), nodes_x(blocks_x + 3),
          nodes_y(blocks_y + 3) {}

    /// The floats of the table of one node, n + 1.
    [[nodiscard]] std::size_t stride() const { return bins + 1; }
};

/// The bin b and the fraction f within it of a valid sample value v (top of this file):
/// c = clamp(v, 0, 1), b = min(n - 1, floor(c n)), f = c n - b. c n is exact (n is a power of
/// two), and so is f, which is 1 at c = 1.
struct BinPlace {
    std::size_t bin = 0;
    double fraction = 0.0;
};

BinPlace bin_place(double value, std::size_t bins) {
    const double clamped = std::min(std::max(value, 0.0), 1.0);
    const double scaled = clamped * static_cast<double>(bins);
    const std::size_t bin = std::min(static_cast<std::size_t>(scaled), bins - 1);
    return {.bin = bin, .fraction = scaled - static_cast<double>(bin)};
}

/// The place of a pixel column (or row) between the nodes: the array index of the first of its
/// four nodes and their uniform cubic B-spline weights, from u = (x + 0.5) / D, i = floor(u),
/// t = u - i (nodes i - 1 .. i + 2, array indices i .. i + 3).
struct AxisPlace {
    std::size_t first = 0;
    std::array<double, 4> weights{};
};

std::vector<AxisPlace> axis_places(std::size_t length, std::size_t step) {
    std::vector<AxisPlace> places(length);
    for (std::size_t x = 0; x < length; ++x) {
        const double u = (static_cast<double>(x) + 0.5) / static_cast<double>(step);
        const double whole = std::floor(u);
        const double t = u - whole;
        const double s = 1.0 - t;
        const double t2 = t * t;
        const double t3 = t2 * t;
        places[x].first = static_cast<std::size_t>(whole);
        places[x].weights = {((s * s) * s) / 6.0, (((3.0 * t3) - (6.0 * t2)) + 4.0) / 6.0,
                             ((((-3.0 * t3) + (3.0 * t2)) + (3.0 * t)) + 1.0) / 6.0, t3 / 6.0};
    }
    return places;
}

/// The number of elements of a buffer of count x per elements of size bytes each, which an
/// allocation can address; std::bad_alloc, as for an allocation that fails, where it cannot.
/// Checked before the buffer is allocated, so that no product wraps around.
std::size_t buffer_elements(std::size_t count, std::size_t per, std::size_t size) {
    constexpr auto most_bytes =
        static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
    if (count != 0 && per > most_bytes / size / count) {
        throw std::bad_alloc();
    }
    return count * per;
}

/// The CPU keeps one plane of tables. Both paths store the bits of the same floats.
struct Tables {
    std::size_t nodes_x;
    std::size_t bins;
    std::size_t size;
    std::unique_ptr<std::uint32_t[]> values;

    explicit Tables(const Grid& grid)
        : nodes_x(grid.nodes_x), bins(grid.bins),
          size(buffer_elements(buffer_elements(nodes_x, grid.nodes_y, sizeof(std::uint32_t)),
                               grid.stride(), sizeof(std::uint32_t))),
          values(std::make_unique_for_overwrite<std::uint32_t[]>(size)) {}

    std::span<std::uint32_t> words() { return {values.get(), size}; }
};

/// The equalised value J of a valid sample value v with 0 < v < 1 at the place (column, row),
/// from the node tables, with the amount a (top of this file). Every operation is written out in
/// the order of the rule, so that a kernel that repeats them gets the same result bit for bit.
double equalised(double value, double amount, const Tables& tables, const AxisPlace& column,
                 const AxisPlace& row) {
    const BinPlace place = bin_place(value, tables.bins);
    const std::size_t stride = tables.bins + 1;
    const auto node_value = [&](std::size_t node_row, std::size_t node_column) {
        const std::uint32_t* table =
            tables.values.get() + ((node_row * tables.nodes_x) + node_column) * stride;
        const auto left = static_cast<double>(std::bit_cast<float>(table[place.bin]));
        const auto right = static_cast<double>(std::bit_cast<float>(table[place.bin + 1]));
        return left + (place.fraction * (right - left));
    };
    const auto row_sum = [&](std::size_t node_row) {
        const std::array<double, 4>& w = column.weights;
        const std::size_t i = column.first;
        return (((w[0] * node_value(node_row, i)) + (w[1] * node_value(node_row, i + 1))) +
                (w[2] * node_value(node_row, i + 2))) +
               (w[3] * node_value(node_row, i + 3));
    };
    const std::array<double, 4>& v = row.weights;
    const std::size_t j = row.first;
    const double mapped = (((v[0] * row_sum(j)) + (v[1] * row_sum(j + 1))) +
                           (v[2] * row_sum(j + 2))) +
                          (v[3] * row_sum(j + 3));
    return value + (amount * (mapped - value));
}

/// Working memory of a thread while it makes tables.
struct TableScratch {
    /// The histograms of the blocks of a row of blocks over the rows of a row of regions, n per
    /// block, and their totals.
    std::vector<std::int32_t> strips;
    std::vector<std::int64_t> strip_totals;
    /// The histogram of the region of a node.
    std::vector<std::int32_t> window;
    /// Number of bins at each height up to C. At most 40961 entries since W <= 4096,
    /// n = 4096 for W >= 256 and S <= 10.
    std::vector<std::int32_t> frequencies;
};

/// The table m[0 .. n] of a node from the histogram counts of its region, total their sum,
/// rounded to float into table (top of this file; Pizer's limit, section 4.2).
void node_table(std::span<const std::int32_t> counts, std::int64_t total, double limit,
                std::span<std::uint32_t> table, std::vector<std::int32_t>& frequencies) {
    const auto word = [](double value) {
        return std::bit_cast<std::uint32_t>(static_cast<float>(value));
    };
    const std::size_t n = counts.size();
    const auto bins = static_cast<double>(n);
    if (total == 0) {
        // No valid sample: the identity. It cannot affect any result, since every valid pixel
        // lies in all 16 regions used for it.
        for (std::size_t k = 0; k <= n; ++k) {
            table[k] = word(static_cast<double>(k) / bins);
        }
        return;
    }
    const auto count = static_cast<double>(total);
    const double scaled_total = limit * count;
    const double cap = scaled_total / bins;
    const std::int32_t largest = *std::max_element(counts.begin(), counts.end());
    table[0] = word(0.0);
    if (static_cast<double>(largest) <= cap) {
        // No bin above the limit: full equalisation. The sums of whole counts are exact.
        std::int64_t sum = 0;
        for (std::size_t k = 0; k < n; ++k) {
            sum += counts[k];
            table[k + 1] = word(static_cast<double>(sum) / count);
        }
        table[n] = word(1.0);
        return;
    }
    // In descending order of h, remove the first k counts until the next is at most
    // P_k = (S N - prefix) / (n - k). Removing a count h > P_k lowers the quotient, and no P_k
    // exceeds P_0 = C, so all heights above C go at once and then all occurrences of each
    // remaining height together, as one by one. The rounding does not change that: the integer
    // prefix is exact, and so is its difference from S N, the dividend (non-negative, no larger,
    // with no finer spacing). And once a count of at least h is removed, a quotient below the
    // height h cannot round up to h: (n - k) h less the dividend is a positive multiple of the
    // spacing u of S N, and u / (n - k) is more than half the spacing of the doubles below h,
    // since S N exceeds (n - k) h for a quotient that close. At least the smallest count
    // remains since S >= 1.
    const auto top = static_cast<std::size_t>(cap);
    frequencies.assign(top + 1, 0);
    std::size_t remaining = n;
    std::int64_t prefix = 0;
    for (const std::int32_t h : counts) {
        const auto height = static_cast<std::size_t>(h);
        if (height > top) {
            --remaining;
            prefix += h;
        } else if (height != 0) {
            ++frequencies[height];
        }
    }
    const auto level = [&] {
        return (scaled_total - static_cast<double>(prefix)) / static_cast<double>(remaining);
    };
    double threshold = level();
    for (std::size_t h = top; static_cast<double>(h) > threshold; --h) {
        if (frequencies[h] != 0) {
            remaining -= static_cast<std::size_t>(frequencies[h]);
            prefix += static_cast<std::int64_t>(h) * frequencies[h];
            threshold = level();
        }
    }
    const double clip = std::min(cap, std::max(0.0, threshold));
    const double raise = cap - clip;
    double sum = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
        sum += std::min(static_cast<double>(counts[k]), clip) + raise;
        table[k + 1] = word(sum / count);
    }
    table[n] = word(1.0);
}

/// The tables of all nodes for the plane of bins (no_bin where a sample counts in none): for each
/// row of nodes, the histograms of its rows of blocks per column of blocks, summed over the four
/// columns of blocks of each node's region as the row is crossed.
void node_tables(std::span<const std::uint16_t> bins, const Grid& grid, double limit,
                 std::span<std::uint32_t> words, const ExecutionContext& context) {
    const std::size_t n = grid.bins;
    const std::size_t stride = grid.stride();
    const std::size_t strip_counts = buffer_elements(grid.blocks_x, n, sizeof(std::int32_t));
    std::vector<TableScratch> scratch(detail::parallel_slot_count(grid.nodes_y, 1, context));
    detail::parallel_for_slots(
        grid.nodes_y, 1, context, [&](std::size_t slot, std::size_t begin, std::size_t end) {
            TableScratch& s = scratch[slot];
            s.strips.resize(strip_counts);
            s.strip_totals.resize(grid.blocks_x);
            s.window.resize(n);
            for (std::size_t node_row = begin; node_row < end; ++node_row) {
                // Node j = node_row - 1 counts the rows [(j - 2) D, (j + 2) D) in the image.
                const std::size_t y_begin = node_row >= 3 ? (node_row - 3) * grid.step : 0;
                const std::size_t y_end = std::min(grid.height, (node_row + 1) * grid.step);
                std::fill(s.strips.begin(), s.strips.end(), 0);
                std::fill(s.strip_totals.begin(), s.strip_totals.end(), 0);
                for (std::size_t y = y_begin; y < y_end; ++y) {
                    const std::uint16_t* line = bins.data() + y * grid.width;
                    for (std::size_t block = 0; block < grid.blocks_x; ++block) {
                        std::int32_t* strip = s.strips.data() + block * n;
                        const std::size_t x_end = std::min(grid.width, (block + 1) * grid.step);
                        std::int64_t counted = 0;
                        for (std::size_t x = block * grid.step; x < x_end; ++x) {
                            if (line[x] != no_bin) {
                                ++strip[line[x]];
                                ++counted;
                            }
                        }
                        s.strip_totals[block] += counted;
                    }
                }
                // Node i = node_column - 1 sums the columns of blocks max(0, i - 2) ..
                // min(blocks - 1, i + 1): moving to the next node adds the block node_column
                // and drops the block node_column - 4.
                std::fill(s.window.begin(), s.window.end(), 0);
                std::int64_t total = 0;
                for (std::size_t node_column = 0; node_column < grid.nodes_x; ++node_column) {
                    if (node_column < grid.blocks_x) {
                        const std::int32_t* strip = s.strips.data() + node_column * n;
                        for (std::size_t k = 0; k < n; ++k) {
                            s.window[k] += strip[k];
                        }
                        total += s.strip_totals[node_column];
                    }
                    if (node_column >= 4 && node_column - 4 < grid.blocks_x) {
                        const std::int32_t* strip = s.strips.data() + (node_column - 4) * n;
                        for (std::size_t k = 0; k < n; ++k) {
                            s.window[k] -= strip[k];
                        }
                        total -= s.strip_totals[node_column - 4];
                    }
                    const auto table = words.subspan(
                        (node_row * grid.nodes_x + node_column) * stride, stride);
                    node_table(s.window, total, limit, table, s.frequencies);
                }
            }
        });
}

/// The bin of each sample of a plane given by value_of(i), which gives the value of sample i or
/// nothing where it counts in no histogram.
template <typename ValueOf>
std::unique_ptr<std::uint16_t[]> bins_of(std::size_t count, std::size_t bin_total,
                                         const ValueOf& value_of, const ExecutionContext& context) {
    auto bins = std::make_unique_for_overwrite<std::uint16_t[]>(count);
    detail::parallel_for(count, samples_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 const std::optional<double> value = value_of(i);
                                 bins[i] = value ? static_cast<std::uint16_t>(
                                                       bin_place(*value, bin_total).bin)
                                                 : no_bin;
                             }
                         });
    return bins;
}

/// The rows per block of the loops over the rows of a plane of this width.
std::size_t rows_per_block(std::size_t width) {
    return std::max<std::size_t>(1, samples_per_block / std::max<std::size_t>(1, width));
}

/// Channels of a pixel after Starbench's colour rule (top of this file): the proposed values
/// scaled back towards the input by one factor so that no channel rises above max(1, input).
detail::Rgb kept_below_white(const std::array<double, 3>& original,
                             const std::array<double, 3>& proposed) {
    std::array<double, 3> delta{};
    double factor = 1.0;
    for (std::size_t c = 0; c < 3; ++c) {
        delta[c] = proposed[c] - original[c];
        if (delta[c] > 0.0) {
            factor = std::min(factor, (std::max(1.0, original[c]) - original[c]) / delta[c]);
        }
    }
    std::array<double, 3> result{};
    for (std::size_t c = 0; c < 3; ++c) {
        double value = original[c];
        if (factor == 1.0) {
            value = proposed[c];
        } else if (factor > 0.0) {
            value = original[c] + (factor * delta[c]);
        }
        result[c] = std::min(value, std::max(1.0, original[c]));
    }
    return detail::Rgb{.r = result[0], .g = result[1], .b = result[2]};
}

/// The tables of a plane on its own: its finite samples count. The bins take bins_part of the
/// work and are freed as soon as the tables are made, which take tables_part.
void plane_tables(std::span<const float> plane, const Grid& grid, double limit,
                  std::span<std::uint32_t> words, const ExecutionContext& bins_part,
                  const ExecutionContext& tables_part) {
    const auto bins = bins_of(
        plane.size(), grid.bins,
        [&](std::size_t i) -> std::optional<double> {
            const float value = plane[i];
            return std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
        },
        bins_part);
    node_tables({bins.get(), grid.width * grid.height}, grid, limit, words, tables_part);
}

/// I of pixel i of three planes whose samples there are finite, else nothing.
std::optional<double> brightness_at(std::span<const float> r, std::span<const float> g,
                                    std::span<const float> b, std::size_t i) {
    if (!std::isfinite(r[i]) || !std::isfinite(g[i]) || !std::isfinite(b[i])) {
        return std::nullopt;
    }
    return detail::to_opponent(r[i], g[i], b[i]).i1;
}

/// The tables of I of an image of three channels, as plane_tables makes them.
void brightness_tables(const Image& input, const Grid& grid, double limit,
                       std::span<std::uint32_t> words, const ExecutionContext& bins_part,
                       const ExecutionContext& tables_part) {
    const auto r = input.plane(0);
    const auto g = input.plane(1);
    const auto b = input.plane(2);
    const auto bins = bins_of(
        r.size(), grid.bins, [&](std::size_t i) { return brightness_at(r, g, b, i); }, bins_part);
    node_tables({bins.get(), grid.width * grid.height}, grid, limit, words, tables_part);
}

// --- On a GPU device (top of this file) --------------------------------------------------------

/// Words of the place of a column or a row in the constant buffer of the kernel: the array index
/// of its first node, then its four weights as doubles, low word first.
constexpr std::size_t place_words = 9;

/// The words of the constant buffer before the tables, and the offset of the tables of a plane.
struct ConstantLayout {
    std::size_t rows_offset = 0;
    std::size_t tables_offset = 0;
    std::size_t plane_words = 0;
};

ConstantLayout constant_layout(const Grid& grid) {
    return {.rows_offset = place_words * grid.width,
            .tables_offset = place_words * (grid.width + grid.height),
            .plane_words = grid.nodes_x * grid.nodes_y * grid.stride()};
}

/// Writes the places of the columns (or rows) into words from word first.
void put_places(std::span<std::uint32_t> words, std::size_t first,
                std::span<const AxisPlace> places) {
    for (std::size_t k = 0; k < places.size(); ++k) {
        const std::span<std::uint32_t> place = words.subspan(first + k * place_words, place_words);
        place[0] = static_cast<std::uint32_t>(places[k].first);
        for (std::size_t i = 0; i < 4; ++i) {
            const detail::Float64Words weight = detail::float64_words(places[k].weights[i]);
            place[1 + 2 * i] = weight.low;
            place[2 + 2 * i] = weight.high;
        }
    }
}

/// The low-memory device path and the word comparisons use the CPU's node_tables.
void host_tables(const Image& input, const Grid& grid, double limit, bool brightness,
                 std::span<std::uint32_t> words, const ExecutionContext& context) {
    if (brightness) {
        brightness_tables(input, grid, limit, words, context.part(0.0, 0.1),
                          context.part(0.1, 1.0));
        return;
    }
    const auto plane_words = constant_layout(grid).plane_words;
    const auto planes = static_cast<double>(input.channels());
    for (std::size_t c = 0; c < input.channels(); ++c) {
        const auto plane =
            context.part(static_cast<double>(c) / planes, static_cast<double>(c + 1) / planes);
        plane_tables(input.plane(c), grid, limit, words.subspan(c * plane_words, plane_words),
                     plane.part(0.0, 0.1), plane.part(0.1, 1.0));
    }
}

/// The kernel's own parameters, member for member as in adaptive_histogram_equalisation.comp.
struct KernelParameters {
    std::uint32_t brightness = 0;
    std::uint32_t nodes_x = 0;
    std::uint32_t stride = 0;
    std::uint32_t plane_words = 0;
    std::uint32_t rows_offset = 0;
    std::uint32_t tables_offset = 0;
    detail::Float64Words bins;
    detail::Float64Words amount;
    detail::Float64Words guard_low;
    detail::Float64Words guard_high;
};
static_assert(sizeof(KernelParameters) == 14 * sizeof(std::uint32_t) &&
              sizeof(KernelParameters) <= detail::max_tile_parameter_size);

/// The name of the kernel and of its file, as float64_declarations knows it.
constexpr const char* kernel_name = "adaptive_histogram_equalisation";

class AdaptiveHistogramEqualisation final : public Process {
  public:
    AdaptiveHistogramEqualisation() : Process(adaptive_histogram_equalisation_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (parameters.choice("region") == options::fixed) {
            const std::int64_t size = parameters.integer("region_size");
            if (size % region_step != 0) {
                const std::int64_t below = size - size % region_step;
                return "Region Size (" + std::to_string(size) +
                       " px) must be a multiple of 4, such as " + std::to_string(below) + " or " +
                       std::to_string(below + region_step) + " px.";
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Settings settings = settings_of(parameters, input);
        if (neutral(settings.limit, settings.amount)) {
            // Neutral: the image bit for bit, nothing computed.
            context.report_progress(1.0);
            return input;
        }
        if (on_brightness(settings, input)) {
            return brightness_result(input, settings, context);
        }
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const double share = 1.0 / static_cast<double>(input.channels());
        for (std::size_t c = 0; c < input.channels(); ++c) {
            equalise_plane(input.plane(c), output.plane(c), input.width(), input.height(),
                           settings,
                           context.part(share * static_cast<double>(c),
                                        share * static_cast<double>(c + 1)));
        }
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        if (!on_gpu_with(parameters)) {
            // Neutral settings return the image as it is, which the CPU path does at once.
            context.report_processor();
            return compute(input, parameters, context);
        }
        const Settings settings = settings_of(parameters, input);
        const GpuDevice& device = *context.gpu.device;
        const std::size_t planes = on_brightness(settings, input) ? 1 : input.channels();
        const auto allowance = detail::gpu_memory_allowance(device);
        if (const std::optional<std::string> message =
                detail::adaptive_histogram_equalisation_on_processor(
                    device.info(), allowance, input.width(), input.height(), input.channels(),
                    planes, settings.region)) {
            context.report_caution(*message);
            context.report_processor();
            return compute(input, parameters, context);
        }
        ExecutionContext running = context;
        running.gpu.max_tile_pixels =
            detail::adaptive_histogram_equalisation_tile_limit(planes, context.gpu.max_tile_pixels);
        const auto plan =
            detail::equalisation_plan(input.width(), input.height(), input.channels(), planes,
                                      settings.region, running.gpu.max_tile_pixels);
        detail::GpuMemoryReservation memory;
        if (plan.fits(device.info(), allowance)) {
            memory = detail::reserve_gpu_memory(running, plan.least, plan.wanted);
        }
        return on_device(input, settings, running, plan, memory);
    }

  private:
    // Neutral settings leave the image to the CPU, which returns it as it is.
    [[nodiscard]] bool on_gpu_with(const ParameterSet& parameters) const override {
        return !neutral(parameters.real("contrast_limit"), parameters.real("amount"));
    }

    /// Whether a contrast limit and an amount return the image as it is (top of this file).
    static bool neutral(double limit, double amount) { return limit == 1.0 || amount == 0.0; }

    /// Whether the image is equalised by its brightness I rather than channel by channel.
    static bool on_brightness(const Settings& settings, const Image& input) {
        return settings.brightness && input.channels() == 3;
    }

    /// Both ways feed the same sample kernel. Preparation takes 0.6 of the progress.
    static Image on_device(const Image& input, const Settings& settings,
                           const ExecutionContext& context, const detail::EqualisationPlan& plan,
                           const detail::GpuMemoryReservation& memory) {
        const bool brightness = on_brightness(settings, input);
        const std::size_t planes = brightness ? 1 : input.channels();
        const Grid grid(input.width(), input.height(), settings);
        const ConstantLayout layout = constant_layout(grid);
        constexpr double tables_end = 0.6;
        // compute_on_gpu checked that the words fit one buffer, which is below 2^32 bytes (the
        // range of a storage buffer is a 32-bit limit), so every index into them fits 32 bits.
        KernelParameters own{.brightness = brightness ? 1U : 0U,
                             .nodes_x = static_cast<std::uint32_t>(grid.nodes_x),
                             .stride = static_cast<std::uint32_t>(grid.stride()),
                             .plane_words = static_cast<std::uint32_t>(layout.plane_words),
                             .rows_offset = static_cast<std::uint32_t>(layout.rows_offset),
                             .tables_offset = static_cast<std::uint32_t>(layout.tables_offset),
                             .bins = detail::float64_words(static_cast<double>(grid.bins)),
                             .amount = detail::float64_words(settings.amount),
                             .guard_low = detail::float64_words(0.0),
                             .guard_high = detail::float64_words(0.0)};
        detail::TileKernel kernel{.name = kernel_name,
                                  .source = kernels::adaptive_histogram_equalisation};
        std::optional<detail::EqualisationBuffers> buffers;
        std::optional<detail::ResidentTileInput> resident;
        std::unique_ptr<std::uint32_t[]> storage;
        const double prepared = brightness ? 0.55 : tables_end;
        if (memory.granted()) {
            try {
                buffers.emplace(detail::equalisation_buffers(
                    input, plan, planes, grid.step, grid.bins, settings.limit, layout.tables_offset,
                    context.part(0.0, prepared)));
            } catch (const GpuMemoryError&) {
                // Preparation has ended. Process::apply uses the rest for the CPU retry.
                context.report_progress(tables_end);
                throw;
            }
            resident.emplace(detail::ResidentTileInput{
                .image = buffers->image, .constants = buffers->tables, .reservation = memory});
        } else {
            const std::size_t count = layout.tables_offset + planes * layout.plane_words;
            storage = std::make_unique_for_overwrite<std::uint32_t[]>(count);
            const std::span<std::uint32_t> words(storage.get(), count);
            put_places(words, 0, axis_places(grid.width, grid.step));
            put_places(words, layout.rows_offset, axis_places(grid.height, grid.step));
            host_tables(input, grid, settings.limit, brightness,
                        words.subspan(layout.tables_offset), context.part(0.0, prepared));
            kernel.constants = words;
        }
        if (brightness) {
            const detail::BrightnessGuard guard(
                detail::brightness_noise(input, context.part(prepared, tables_end)));
            own.guard_low = detail::float64_words(guard.low);
            own.guard_high = detail::float64_words(guard.high);
        }
        const std::vector<std::vector<std::byte>> blocks{detail::tile_parameters(own)};
        return detail::run_tile_kernel(input, kernel, blocks, context.part(tables_end, 1.0),
                                       {.resident = resident ? &*resident : nullptr});
    }

    static Settings settings_of(const ParameterSet& parameters, const Image& input) {
        Settings settings;
        settings.region =
            parameters.choice("region") == options::automatic
                ? detail::automatic_equalisation_region(std::min(input.width(), input.height()))
                : static_cast<std::size_t>(parameters.integer("region_size"));
        settings.step = settings.region / 4;
        settings.bins = bin_count(settings.region);
        settings.limit = parameters.real("contrast_limit");
        settings.amount = parameters.real("amount");
        settings.brightness = parameters.choice("colour") == options::brightness;
        return settings;
    }

    /// One plane on its own, into target.
    static void equalise_plane(std::span<const float> plane, std::span<float> target,
                               std::size_t width, std::size_t height, const Settings& settings,
                               const ExecutionContext& context) {
        const Grid grid(width, height, settings);
        Tables tables(grid);
        plane_tables(plane, grid, settings.limit, tables.words(), context.part(0.0, 0.05),
                     context.part(0.05, 0.6));
        const std::vector<AxisPlace> columns = axis_places(width, grid.step);
        const std::vector<AxisPlace> rows = axis_places(height, grid.step);
        detail::parallel_for(height, rows_per_block(width), context.part(0.6, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t y = begin; y < end; ++y) {
                                     for (std::size_t x = 0; x < width; ++x) {
                                         const std::size_t i = y * width + x;
                                         const float value = plane[i];
                                         // Outside (0, 1), NaN and infinities included.
                                         if (!(value > 0.0F && value < 1.0F)) {
                                             target[i] = value;
                                             continue;
                                         }
                                         target[i] = detail::float_result(
                                             equalised(value, settings.amount, tables,
                                                       columns[x], rows[y]));
                                     }
                                 }
                             });
    }

    /// Brightness on three channels (top of this file).
    static Image brightness_result(const Image& input, const Settings& settings,
                                   const ExecutionContext& context) {
        const std::size_t width = input.width();
        const std::size_t height = input.height();
        const auto r = input.plane(0);
        const auto g = input.plane(1);
        const auto b = input.plane(2);
        const Grid grid(width, height, settings);
        // The bins are freed as soon as the tables are made, before the noise is measured.
        Tables tables(grid);
        brightness_tables(input, grid, settings.limit, tables.words(), context.part(0.0, 0.05),
                          context.part(0.05, 0.55));
        const detail::BrightnessGuard guard(
            detail::brightness_noise(input, context.part(0.55, 0.6)));
        const std::vector<AxisPlace> columns = axis_places(width, grid.step);
        const std::vector<AxisPlace> rows = axis_places(height, grid.step);
        Image output = Image::uninitialized(width, height, 3);
        output.metadata() = input.metadata();
        const auto o0 = output.plane(0);
        const auto o1 = output.plane(1);
        const auto o2 = output.plane(2);
        detail::parallel_for(
            height, rows_per_block(width), context.part(0.6, 1.0),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    for (std::size_t x = 0; x < width; ++x) {
                        const std::size_t i = y * width + x;
                        o0[i] = r[i];
                        o1[i] = g[i];
                        o2[i] = b[i];
                        const std::optional<double> brightness = brightness_at(r, g, b, i);
                        // The tests on 0 and 1 apply to I; the whole pixel stays where I is
                        // outside (0, 1) or does not change.
                        if (!brightness || !(*brightness > 0.0 && *brightness < 1.0)) {
                            continue;
                        }
                        const double changed = equalised(*brightness, settings.amount, tables,
                                                         columns[x], rows[y]);
                        if (changed == *brightness) {
                            continue;
                        }
                        const detail::Rgb proposed =
                            detail::with_brightness(r[i], g[i], b[i], *brightness, changed, guard);
                        const detail::Rgb kept = kept_below_white(
                            {static_cast<double>(r[i]), static_cast<double>(g[i]),
                             static_cast<double>(b[i])},
                            {proposed.r, proposed.g, proposed.b});
                        o0[i] = detail::float_result(kept.r);
                        o1[i] = detail::float_result(kept.g);
                        o2[i] = detail::float_result(kept.b);
                    }
                }
            });
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_adaptive_histogram_equalisation() {
    return std::make_unique<AdaptiveHistogramEqualisation>();
}

} // namespace starbench::processes

namespace starbench::detail {

namespace {

/// a b, or the largest number where that does not fit 64 bits.
std::uint64_t saturated_product(std::uint64_t a, std::uint64_t b) {
    constexpr std::uint64_t largest = std::numeric_limits<std::uint64_t>::max();
    return a != 0 && b > largest / a ? largest : a * b;
}

/// a + b, or the largest number where that does not fit 64 bits.
std::uint64_t saturated_sum(std::uint64_t a, std::uint64_t b) {
    constexpr std::uint64_t largest = std::numeric_limits<std::uint64_t>::max();
    return b > largest - a ? largest : a + b;
}

/// The nodes along a side of length pixels: ceil(length / step) + 3.
std::uint64_t nodes_along(std::uint64_t length, std::uint64_t step) {
    return saturated_sum(length / step + (length % step != 0 ? 1 : 0), 3);
}

} // namespace

std::uint64_t adaptive_histogram_equalisation_device_bytes(std::size_t width, std::size_t height,
                                                          std::size_t planes,
                                                          std::size_t region) {
    const std::uint64_t step = region / 4;
    const std::uint64_t stride = processes::bin_count(region) + 1;
    const std::uint64_t places =
        saturated_product(processes::place_words, saturated_sum(width, height));
    const std::uint64_t tables = saturated_product(
        saturated_product(saturated_product(nodes_along(width, step), nodes_along(height, step)),
                          stride),
        planes);
    return saturated_product(saturated_sum(places, tables), sizeof(std::uint32_t));
}

std::vector<std::uint32_t> equalisation_cpu_tables(const Image& input, std::size_t region,
                                                   double limit, bool brightness) {
    const processes::Settings settings{
        .region = region, .step = region / 4, .bins = processes::bin_count(region)};
    const processes::Grid grid(input.width(), input.height(), settings);
    const bool intensity = brightness && input.channels() == 3;
    const std::size_t planes = intensity ? 1 : input.channels();
    std::vector<std::uint32_t> words(processes::constant_layout(grid).plane_words * planes);
    processes::host_tables(input, grid, limit, intensity, words, {});
    return words;
}

std::vector<std::uint32_t> equalisation_cpu_constants(const Image& input, std::size_t region,
                                                      double limit, bool brightness) {
    const processes::Settings settings{
        .region = region, .step = region / 4, .bins = processes::bin_count(region)};
    const processes::Grid grid(input.width(), input.height(), settings);
    const bool intensity = brightness && input.channels() == 3;
    const std::size_t planes = intensity ? 1 : input.channels();
    const processes::ConstantLayout layout = processes::constant_layout(grid);
    std::vector<std::uint32_t> words(layout.tables_offset + layout.plane_words * planes);
    const std::span<std::uint32_t> all(words);
    processes::put_places(all, 0, processes::axis_places(grid.width, grid.step));
    processes::put_places(all, layout.rows_offset, processes::axis_places(grid.height, grid.step));
    processes::host_tables(input, grid, limit, intensity, all.subspan(layout.tables_offset), {});
    return words;
}

EqualisationPlan equalisation_plan(std::size_t width, std::size_t height, std::size_t channels,
                                   std::size_t planes, std::size_t region, std::size_t tile_limit) {
    const auto step = region / 4;
    const auto bins = processes::bin_count(region);
    const auto nx = nodes_along(width, step);
    const auto ny = nodes_along(height, step);
    const auto nodes = saturated_product(saturated_product(nx, ny), planes);
    const auto blocks = saturated_product(saturated_product(nx - 3, ny - 3), planes);
    // Even a constant block, where all atomics contend, has at most 2^20 samples. Bound the
    // total at 2^22 samples per submission. A node batch has at most 2^22 bins, hence at most
    // 2^26 block reads or bisection terms, and at most 2^22 emulated divisions in the last pass.
    // The columns and rows go 2^18 per submission, each about 25 operations on doubles. All
    // three group counts are below the guaranteed 65535.
    constexpr std::size_t work = 1U << 22U;
    const auto block_batch = work / (step * step);
    const auto node_batch = work / bins;
    constexpr std::size_t place_batch = 1U << 18U;
    const auto pixel = saturated_product(channels, sizeof(float));
    const auto pixels = saturated_product(width, height);
    const auto image = saturated_product(pixels, pixel);
    const auto tables = adaptive_histogram_equalisation_device_bytes(width, height, planes, region);
    const auto counts = saturated_product(blocks, bins * sizeof(float));
    const auto scratch =
        saturated_product(std::min<std::uint64_t>(nodes, node_batch), (bins + 4) * sizeof(float));
    const auto fixed = saturated_sum(image, tables);
    const auto temporary = saturated_sum(counts, scratch);
    const auto limit = tile_limit == 0 ? preferred_tile_pixels : tile_limit;
    const auto output = saturated_product(std::min<std::uint64_t>(pixels, limit), pixel);
    return {image,
            tables,
            counts,
            scratch,
            saturated_sum(fixed, std::max(temporary, pixel)),
            saturated_sum(fixed, std::max(temporary, output)),
            block_batch,
            node_batch,
            place_batch};
}

bool EqualisationPlan::fits(const GpuDeviceInfo& device,
                            const GpuMemoryAllowance& allowance) const {
    return std::max({image, tables, blocks, scratch}) <= device.max_buffer_size &&
           least != std::numeric_limits<std::uint64_t>::max() && least <= allowance.bytes;
}

std::optional<std::string> adaptive_histogram_equalisation_on_processor(
    const GpuDeviceInfo& info, const GpuMemoryAllowance& allowance, std::size_t width,
    std::size_t height, std::size_t channels, std::size_t planes, std::size_t region) {
    const std::uint64_t bytes =
        adaptive_histogram_equalisation_device_bytes(width, height, planes, region);
    const std::string start =
        "Adaptive Histogram Equalisation ran on the processor: the GPU device " + info.name;
    const std::string tables = ", and the tables of an image of " + std::to_string(width) +
                               " x " + std::to_string(height) + " pixels with a region of " +
                               std::to_string(region) + " pixels need ";
    if (bytes > info.max_buffer_size) {
        return start + " allows buffers of at most " + byte_size_text(info.max_buffer_size) +
               tables + byte_size_text(bytes) + ".";
    }
    // The buffers of a tile of one pixel, in and out: what the tile loop needs at the least.
    const std::uint64_t least =
        saturated_sum(bytes, saturated_product(channels, 2 * sizeof(float)));
    if (least > allowance.bytes) {
        return start + " " + gpu_memory_allowance_text(allowance) + tables +
               byte_size_text(bytes) + ".";
    }
    return std::nullopt;
}

std::size_t adaptive_histogram_equalisation_tile_limit(std::size_t planes, std::size_t requested) {
    const std::uint64_t by_work =
        std::max<std::uint64_t>(adaptive_histogram_equalisation_tile_samples /
                                    std::max<std::uint64_t>(planes, 1),
                                1);
    if (requested != 0 ? requested > by_work : by_work < preferred_tile_pixels) {
        return static_cast<std::size_t>(by_work);
    }
    return requested;
}

} // namespace starbench::detail
