// SPDX-License-Identifier: GPL-3.0-or-later

// Debayering (demosaicing) of the raw frames of one-shot colour sensors.
//
// Sources:
//
// - Superpixel and bilinear interpolation: the textbook methods (B. K. Gunturk, J. Glotzbach,
//   Y. Altunbasak, R. W. Schafer and R. M. Mersereau, "Demosaicking: color filter array
//   interpolation", IEEE Signal Processing Magazine 22 (2005), 44-54). The bilinear weights are
//   the normalised convolution of H. Knutsson and C.-F. Westin (CVPR 1993) with the kernel
//   (1 2 1; 2 4 2; 1 2 1): inside the frame it is the plain bilinear interpolation, at the
//   borders it uses the neighbours there are.
// - VNG: E. Chang, S. Cheung and D. Pan, "Color filter array recovery using a threshold-based
//   variable number of gradients", Proc. SPIE 3650 (1999), 36-43. The tables of the gradients
//   and the way green is found with the two greens of a cell kept apart (four colours), and red
//   and blue by colour differences along the rows, columns and diagonals, are ported from
//   vng4.cc of librtprocess (https://github.com/CarVac/librtprocess), the VNG4 demosaic algorithm
//   optimised for speed by Ingo Weyrich, GNU General Public License version 3 or later, itself
//   after the vng_interpolate of D. Coffin's dcraw; the red and blue rows follow
//   interpolate_row_redblue of its bayerhelper.h. vng4.cc does not name dcraw: that its
//   gradient terms are those of dcraw's vng_interpolate shows in LibRaw's copy of that function
//   (src/demosaic/misc_demosaic.cpp of https://github.com/LibRaw/LibRaw, whose header says that
//   it uses code of dcraw.c, copyright 1997-2018 by Dave Coffin), which holds the same table of
//   64 terms.
// - RCD: "Ratio Corrected Demosaicing" by Luis Sanz Rodríguez, release 2.3 (2017,
//   https://github.com/LuisSR/RCD-Demosaicing), GNU General Public License version 3, ported
//   from rcd.cc of librtprocess (copyright 2017-2018 Luis Sanz Rodríguez and Ingo Weyrich, GNU
//   General Public License version 3 or later). Changes: the arrays have the full resolution
//   instead of half (so frames of any width work and every diagonal is read where it lies),
//   the frame is worked on in bands of rows instead of square tiles, and the samples are taken
//   to 0 to 1 by the smallest and largest finite sample of the frame first, as Siril
//   (https://siril.org, GPL-3.0-or-later) does before it calls librtprocess, so that the method's
//   small constants mean the same for data of any range.
//
// The parts ported from librtprocess were changed for Starbench in December 2026 (rewritten for
// its frames, its threads and the full resolution, as said above); they are not the original
// files. The notices of the files they come from:
//
//   rcd.cc: "This file is part of RawTherapee. Copyright (c) 2017-2018 Luis Sanz Rodriguez
//   (luis.sanz.rodriguez(at)gmail(dot)com) and Ingo Weyrich (heckflosse67@gmx.de)", under the
//   GNU General Public License, "either version 3 of the License, or (at your option) any later
//   version".
//   vng4.cc: "VNG4 demosaic algorithm", "optimized for speed by Ingo Weyrich" (two lines of its
//   header, which has no copyright line and no year and calls the file vng4_interpolate_RT.cc),
//   under the GNU General Public License, "either version 3 of the License, or (at your option)
//   any later version".
//   bayerhelper.h: "This file is part of librtprocess. Copyright (c) 2018 Carlo Vaccari,
//   Copyright (c) 2019 Ingo Weyrich", under the GNU General Public License, "either version 3
//   of the license, or (at your option) any later version".
//   All three are distributed "in the hope that" they "will be useful, but WITHOUT ANY WARRANTY;
//   without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
//   See the GNU General Public License for more details."
//
// See docs/procedures/debayer.md for the rules.

#include "io/format.h"
#include <starbench/debayer.h>
#include <starbench/frame_weight.h>
#include <starbench/psf_signal.h>

#include <starbench/world_coordinates.h>

#include "frames/acquisition.h"
#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <system_error>
#include <utility>
#include <variant>

namespace starbench {

namespace {

template <typename T> struct Named {
    T value;
    std::string_view identifier;
};

constexpr std::array<Named<DebayerMethod>, 4> methods{{
    {DebayerMethod::superpixel, "superpixel"},
    {DebayerMethod::bilinear, "bilinear"},
    {DebayerMethod::vng, "vng"},
    {DebayerMethod::rcd, "rcd"},
}};

constexpr std::array<Named<DebayerOutputKind>, 3> output_kinds{{
    {DebayerOutputKind::colour, "colour"},
    {DebayerOutputKind::channels, "channels"},
    {DebayerOutputKind::both, "both"},
}};

template <typename T, std::size_t N>
std::string_view identifier_of(const std::array<Named<T>, N>& table, T value) {
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.identifier;
        }
    }
    return "unknown";
}

template <typename T, std::size_t N>
std::optional<T> value_of(const std::array<Named<T>, N>& table, std::string_view text) {
    for (const auto& entry : table) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

/// Rows of the result per block of the parallel loops.
constexpr std::size_t rows_per_block = 16;
/// Rows of the result per band of RCD.
constexpr std::size_t rcd_band_rows = 128;
/// RCD reads this many pixels around the pixels it computes; the band is read with this margin
/// and the outermost pixels of the frame are the bilinear ones.
constexpr std::size_t rcd_border = 9;
/// The outermost pixels of the frame that VNG leaves to the bilinear interpolation.
constexpr std::size_t vng_border = 3;

/// The colour (0 red, 1 green, 2 blue) of each place of the cell.
struct Colours {
    std::array<std::size_t, 4> of_place{};

    explicit Colours(const CfaPattern& pattern) {
        for (std::size_t p = 0; p < 4; ++p) {
            of_place[p] = pattern.colour_index(p);
        }
    }
    [[nodiscard]] std::size_t at(std::size_t x, std::size_t y) const {
        return of_place[CfaPattern::place(x, y)];
    }
    /// Four colours, the green of the rows with red (1) told from the green of the rows with
    /// blue (3), as VNG works with them.
    [[nodiscard]] std::size_t four(std::size_t x, std::size_t y) const {
        const std::size_t colour = at(x, y);
        if (colour != 1) {
            return colour;
        }
        // The other place of the row holds red or blue.
        return at(x + 1, y) == 0 ? 1 : 3;
    }
};

/// The mosaic with its non-finite samples replaced for the interpolation, and where they were.
struct Mosaic {
    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<float> samples;
    std::vector<std::uint8_t> missing;
    std::uint64_t missing_count = 0;

    [[nodiscard]] float at(std::size_t x, std::size_t y) const { return samples[y * width + x]; }
};

/// A copy of the mosaic in which each sample that is NaN or infinite takes the mean of the
/// finite samples of its colour within two pixels, or, without any, the median of the finite
/// samples of its colour, so that it takes no part in the interpolation of its neighbours
/// beyond what its neighbours of the same colour say.
Mosaic prepare_mosaic(const Image& image, const Colours& colours, const ExecutionContext& quiet) {
    Mosaic mosaic;
    mosaic.width = image.width();
    mosaic.height = image.height();
    const auto plane = image.plane(0);
    mosaic.samples.assign(plane.begin(), plane.end());
    mosaic.missing.assign(plane.size(), 0);
    std::array<std::vector<float>, 3> finite;
    for (std::size_t y = 0; y < mosaic.height; ++y) {
        for (std::size_t x = 0; x < mosaic.width; ++x) {
            const float value = plane[y * mosaic.width + x];
            if (!std::isfinite(value)) {
                mosaic.missing[y * mosaic.width + x] = 1;
                ++mosaic.missing_count;
            }
        }
    }
    if (mosaic.missing_count == 0) {
        return mosaic;
    }
    for (std::size_t y = 0; y < mosaic.height; ++y) {
        for (std::size_t x = 0; x < mosaic.width; ++x) {
            const float value = plane[y * mosaic.width + x];
            if (std::isfinite(value)) {
                finite[colours.at(x, y)].push_back(value);
            }
        }
    }
    std::array<float, 3> medians{};
    for (std::size_t c = 0; c < 3; ++c) {
        auto& values = finite[c];
        if (values.empty()) {
            continue;
        }
        const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
        std::nth_element(values.begin(), middle, values.end());
        medians[c] = *middle;
    }
    detail::parallel_for(
        mosaic.height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin; y < end; ++y) {
                for (std::size_t x = 0; x < mosaic.width; ++x) {
                    if (mosaic.missing[y * mosaic.width + x] == 0) {
                        continue;
                    }
                    const std::size_t colour = colours.at(x, y);
                    double sum = 0.0;
                    std::size_t count = 0;
                    for (std::ptrdiff_t dy = -2; dy <= 2; ++dy) {
                        for (std::ptrdiff_t dx = -2; dx <= 2; ++dx) {
                            const auto nx = static_cast<std::ptrdiff_t>(x) + dx;
                            const auto ny = static_cast<std::ptrdiff_t>(y) + dy;
                            if (nx < 0 || ny < 0 ||
                                nx >= static_cast<std::ptrdiff_t>(mosaic.width) ||
                                ny >= static_cast<std::ptrdiff_t>(mosaic.height)) {
                                continue;
                            }
                            const auto ux = static_cast<std::size_t>(nx);
                            const auto uy = static_cast<std::size_t>(ny);
                            const float value = plane[uy * mosaic.width + ux];
                            if (colours.at(ux, uy) == colour && std::isfinite(value)) {
                                sum += value;
                                ++count;
                            }
                        }
                    }
                    mosaic.samples[y * mosaic.width + x] =
                        count > 0 ? static_cast<float>(sum / static_cast<double>(count))
                                  : medians[colour];
                }
            }
        });
    return mosaic;
}

/// The three planes of the result.
struct Planes {
    std::size_t width = 0;
    std::size_t height = 0;
    std::array<std::vector<float>, 3> colour;

    Planes(std::size_t w, std::size_t h) : width(w), height(h) {
        for (auto& plane : colour) {
            plane.resize(w * h);
        }
    }
    float& at(std::size_t c, std::size_t x, std::size_t y) { return colour[c][y * width + x]; }
};

/// The bilinear interpolation of every pixel: each missing colour is the mean of the pixels of
/// that colour among the eight neighbours, the adjacent ones counting twice the diagonal ones.
void bilinear(const Mosaic& mosaic, const Colours& colours, Planes& out,
              const ExecutionContext& context) {
    const std::size_t width = mosaic.width;
    const std::size_t height = mosaic.height;
    detail::parallel_for(height, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t y = begin; y < end; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                std::array<double, 3> sum{};
                std::array<double, 3> weight{};
                for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
                    for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
                        const auto nx = static_cast<std::ptrdiff_t>(x) + dx;
                        const auto ny = static_cast<std::ptrdiff_t>(y) + dy;
                        if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
                            nx >= static_cast<std::ptrdiff_t>(width) ||
                            ny >= static_cast<std::ptrdiff_t>(height)) {
                            continue;
                        }
                        const auto ux = static_cast<std::size_t>(nx);
                        const auto uy = static_cast<std::size_t>(ny);
                        const double w = (dx == 0 || dy == 0) ? 2.0 : 1.0;
                        const std::size_t c = colours.at(ux, uy);
                        sum[c] += w * static_cast<double>(mosaic.at(ux, uy));
                        weight[c] += w;
                    }
                }
                const std::size_t own = colours.at(x, y);
                for (std::size_t c = 0; c < 3; ++c) {
                    // In a frame of at least 2 x 2 pixels every colour lies next to every
                    // pixel.
                    out.at(c, x, y) = c == own          ? mosaic.at(x, y)
                                      : weight[c] > 0.0 ? static_cast<float>(sum[c] / weight[c])
                                                        : 0.0F;
                }
            }
        }
    });
}

// ---------------------------------------------------------------------------------------------
// VNG, ported from vng4.cc of librtprocess (GPL-3.0-or-later; see the top of this file).

/// The gradient terms of VNG: y1, x1, y2, x2, weight (a power of 2), the directions (bits) the
/// term counts for. From vng4.cc of librtprocess, after dcraw.
constexpr std::array<signed char, 64 * 6> vng_terms{
    -2, -2, +0, -1, 0, 0x01, -2, -2, +0, +0, 1, 0x01, -2, -1, -1, +0, 0, 0x01,
    -2, -1, +0, -1, 0, 0x02, -2, -1, +0, +0, 0, 0x03, -2, -1, +0, +1, 1, 0x01,
    -2, +0, +0, -1, 0, 0x06, -2, +0, +0, +0, 1, 0x02, -2, +0, +0, +1, 0, 0x03,
    -2, +1, -1, +0, 0, 0x04, -2, +1, +0, -1, 1, 0x04, -2, +1, +0, +0, 0, 0x06,
    -2, +1, +0, +1, 0, 0x02, -2, +2, +0, +0, 1, 0x04, -2, +2, +0, +1, 0, 0x04,
    -1, -2, -1, +0, 0, -128, -1, -2, +0, -1, 0, 0x01, -1, -2, +1, -1, 0, 0x01,
    -1, -2, +1, +0, 1, 0x01, -1, -1, -1, +1, 0, -120, -1, -1, +1, -2, 0, 0x40,
    -1, -1, +1, -1, 0, 0x22, -1, -1, +1, +0, 0, 0x33, -1, -1, +1, +1, 1, 0x11,
    -1, +0, -1, +2, 0, 0x08, -1, +0, +0, -1, 0, 0x44, -1, +0, +0, +1, 0, 0x11,
    -1, +0, +1, -2, 1, 0x40, -1, +0, +1, -1, 0, 0x66, -1, +0, +1, +0, 1, 0x22,
    -1, +0, +1, +1, 0, 0x33, -1, +0, +1, +2, 1, 0x10, -1, +1, +1, -1, 1, 0x44,
    -1, +1, +1, +0, 0, 0x66, -1, +1, +1, +1, 0, 0x22, -1, +1, +1, +2, 0, 0x10,
    -1, +2, +0, +1, 0, 0x04, -1, +2, +1, +0, 1, 0x04, -1, +2, +1, +1, 0, 0x04,
    +0, -2, +0, +0, 1, -128, +0, -1, +0, +1, 1, -120, +0, -1, +1, -2, 0, 0x40,
    +0, -1, +1, +0, 0, 0x11, +0, -1, +2, -2, 0, 0x40, +0, -1, +2, -1, 0, 0x20,
    +0, -1, +2, +0, 0, 0x30, +0, -1, +2, +1, 1, 0x10, +0, +0, +0, +2, 1, 0x08,
    +0, +0, +2, -2, 1, 0x40, +0, +0, +2, -1, 0, 0x60, +0, +0, +2, +0, 1, 0x20,
    +0, +0, +2, +1, 0, 0x30, +0, +0, +2, +2, 1, 0x10, +0, +1, +1, +0, 0, 0x44,
    +0, +1, +1, +2, 0, 0x10, +0, +1, +2, -1, 1, 0x40, +0, +1, +2, +0, 0, 0x60,
    +0, +1, +2, +1, 0, 0x20, +0, +1, +2, +2, 0, 0x10, +1, -2, +1, +0, 0, -128,
    +1, -1, +1, +1, 0, -120, +1, +0, +1, +2, 0, 0x08, +1, +0, +2, -1, 0, 0x40,
    +1, +0, +2, +1, 0, 0x10};

/// The eight directions of VNG in the order of the bits of the terms.
constexpr std::array<std::array<int, 2>, 8> vng_directions{
    {{-1, -1}, {-1, 0}, {-1, +1}, {0, +1}, {+1, +1}, {+1, 0}, {+1, -1}, {0, -1}}};

/// One gradient term of a pixel's place: the two samples it compares (offsets), its weight and
/// the directions it counts for.
struct VngTerm {
    int y1;
    int x1;
    int y2;
    int x2;
    std::size_t colour;
    float weight;
    std::uint8_t directions;
};

/// VNG for the green plane and red and blue by colour differences, over the pixels at least
/// vng_border from the edges; out holds the bilinear result, which stays at the borders and
/// provides the four-colour estimates VNG starts from.
void vng(const Mosaic& mosaic, const Colours& colours, Planes& out,
         const ExecutionContext& context) {
    const std::size_t width = mosaic.width;
    const std::size_t height = mosaic.height;
    if (width < 2 * vng_border + 1 || height < 2 * vng_border + 1) {
        return;
    }
    // The four-colour image: each pixel's own colour, and the bilinear estimate of the other
    // three, with the two greens apart (vng4.cc's "first linear interpolation").
    std::vector<std::array<float, 4>> four(width * height);
    detail::parallel_for(height, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t y = begin; y < end; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                std::array<float, 4> sum{};
                std::array<float, 4> weight{};
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        const auto nx = static_cast<std::ptrdiff_t>(x) + dx;
                        const auto ny = static_cast<std::ptrdiff_t>(y) + dy;
                        if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(width) ||
                            ny >= static_cast<std::ptrdiff_t>(height)) {
                            continue;
                        }
                        const auto ux = static_cast<std::size_t>(nx);
                        const auto uy = static_cast<std::size_t>(ny);
                        const float w = (dx == 0 || dy == 0) ? 2.0F : 1.0F;
                        const std::size_t c = colours.four(ux, uy);
                        sum[c] += mosaic.at(ux, uy) * w;
                        weight[c] += w;
                    }
                }
                auto& pixel = four[y * width + x];
                const std::size_t own = colours.four(x, y);
                for (std::size_t c = 0; c < 4; ++c) {
                    pixel[c] = c == own           ? mosaic.at(x, y)
                               : weight[c] > 0.0F ? sum[c] / weight[c]
                                                  : 0.0F;
                }
            }
        }
    });

    // The terms that apply to each place of the cell (vng4.cc's "code" tables).
    std::array<std::vector<VngTerm>, 4> place_terms;
    for (std::size_t py = 0; py < 2; ++py) {
        for (std::size_t px = 0; px < 2; ++px) {
            // A place's colours are those of the pixel at (px + 2, py + 2), so that offsets of
            // -2 stay positive.
            const std::size_t row = py + 2;
            const std::size_t col = px + 2;
            auto& terms = place_terms[py * 2 + px];
            for (std::size_t t = 0; t < 64; ++t) {
                const signed char* entry = &vng_terms[t * 6];
                const int y1 = entry[0];
                const int x1 = entry[1];
                const int y2 = entry[2];
                const int x2 = entry[3];
                const int weight = entry[4];
                const auto directions = static_cast<std::uint8_t>(entry[5]);
                const auto at = [&](int dx, int dy) {
                    return colours.four(static_cast<std::size_t>(static_cast<int>(col) + dx),
                                        static_cast<std::size_t>(static_cast<int>(row) + dy));
                };
                const std::size_t colour = at(x1, y1);
                if (at(x2, y2) != colour) {
                    continue;
                }
                const int diagonal =
                    colours.four(col + 1, row) == colour && colours.four(col, row + 1) == colour
                        ? 2
                        : 1;
                if (std::abs(y1 - y2) == diagonal && std::abs(x1 - x2) == diagonal) {
                    continue;
                }
                terms.push_back(
                    {y1, x1, y2, x2, colour, static_cast<float>(1 << weight), directions});
            }
        }
    }

    // Green by VNG (vng4.cc's "Do VNG interpolation").
    std::vector<float> green(width * height);
    for (std::size_t i = 0; i < green.size(); ++i) {
        green[i] = out.colour[1][i];
    }
    const auto sample4 = [&](std::size_t x, std::size_t y, int dx, int dy, std::size_t c) {
        return four[static_cast<std::size_t>(static_cast<std::ptrdiff_t>(y) + dy) * width +
                    static_cast<std::size_t>(static_cast<std::ptrdiff_t>(x) + dx)][c];
    };
    detail::parallel_for(
        height - 4, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin + 2; y < end + 2; ++y) {
                for (std::size_t x = 2; x < width - 2; ++x) {
                    const auto& terms = place_terms[CfaPattern::place(x, y)];
                    std::array<float, 8> gradient{};
                    for (const VngTerm& term : terms) {
                        const float difference =
                            std::fabs(sample4(x, y, term.x1, term.y1, term.colour) -
                                      sample4(x, y, term.x2, term.y2, term.colour)) *
                            term.weight;
                        for (std::size_t g = 0; g < 8; ++g) {
                            if ((term.directions & (1U << g)) != 0) {
                                gradient[g] += difference;
                            }
                        }
                    }
                    const float lowest = *std::min_element(gradient.begin(), gradient.end());
                    const float highest = *std::max_element(gradient.begin(), gradient.end());
                    const float threshold = lowest + highest * 0.5F;
                    const std::size_t colour = colours.four(x, y);
                    const float own = sample4(x, y, 0, 0, colour);
                    float sum0 = 0.0F;
                    float sum1 = 0.0F;
                    int count = 0;
                    const bool is_green = (colour & 1U) != 0;
                    for (std::size_t g = 0; g < 8; ++g) {
                        if (gradient[g] > threshold) {
                            continue;
                        }
                        const int dy = vng_directions[g][0];
                        const int dx = vng_directions[g][1];
                        const std::size_t near = colours.four(
                            static_cast<std::size_t>(static_cast<std::ptrdiff_t>(x) + dx),
                            static_cast<std::size_t>(static_cast<std::ptrdiff_t>(y) + dy));
                        const std::size_t far = colours.four(
                            static_cast<std::size_t>(static_cast<std::ptrdiff_t>(x) + 2 * dx),
                            static_cast<std::size_t>(static_cast<std::ptrdiff_t>(y) + 2 * dy));
                        if (near != colour && far == colour) {
                            sum0 += own + sample4(x, y, 2 * dx, 2 * dy, colour);
                        }
                        sum1 += is_green ? sample4(x, y, dx, dy, colour ^ 2U)
                                         : sample4(x, y, dx, dy, 1) + sample4(x, y, dx, dy, 3);
                        ++count;
                    }
                    if (is_green) {
                        sum0 *= 0.5F;
                    }
                    green[y * width + x] =
                        count > 0 ? own + (sum1 - sum0) / static_cast<float>(2 * count) : own;
                }
            }
        });

    // Red and blue from the colour differences to green (interpolate_row_redblue of
    // librtprocess's bayerhelper.h): at a red or blue pixel the other of the two from the four
    // diagonals, at a green pixel each from its two neighbours along the row or the column.
    detail::parallel_for(
        height - 2 * vng_border, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t y = begin + vng_border; y < end + vng_border; ++y) {
                for (std::size_t x = vng_border; x < width - vng_border; ++x) {
                    const auto g = [&](std::size_t gx, std::size_t gy) {
                        return green[gy * width + gx];
                    };
                    const std::size_t own = colours.at(x, y);
                    const float gc = g(x, y);
                    out.at(1, x, y) = gc;
                    if (own != 1) {
                        const float rb = (mosaic.at(x - 1, y - 1) - g(x - 1, y - 1)) +
                                         (mosaic.at(x + 1, y - 1) - g(x + 1, y - 1)) +
                                         (mosaic.at(x - 1, y + 1) - g(x - 1, y + 1)) +
                                         (mosaic.at(x + 1, y + 1) - g(x + 1, y + 1));
                        out.at(own, x, y) = mosaic.at(x, y);
                        out.at(2 - own, x, y) = gc + rb * 0.25F;
                    } else {
                        const float row = gc + ((mosaic.at(x - 1, y) - g(x - 1, y)) +
                                                (mosaic.at(x + 1, y) - g(x + 1, y))) /
                                                   2.0F;
                        const float column = gc + ((mosaic.at(x, y - 1) - g(x, y - 1)) +
                                                   (mosaic.at(x, y + 1) - g(x, y + 1))) /
                                                      2.0F;
                        const std::size_t row_colour = colours.at(x + 1, y);
                        out.at(row_colour, x, y) = row;
                        out.at(2 - row_colour, x, y) = column;
                    }
                }
            }
        });
}

// ---------------------------------------------------------------------------------------------
// RCD, ported from rcd.cc of librtprocess (GPL-3.0-or-later) after RCD 2.3 of L. Sanz Rodríguez
// (GPL-3.0); see the top of this file.

float square(float value) { return value * value; }

/// Linear interpolation: a times b plus (1 - a) times c.
float interpolate(float a, float b, float c) { return a * (b - c) + c; }

/// RCD for the rows [first, last) of the frame, which the band reads with rcd_border rows
/// around them; writes the pixels at least rcd_border from every edge of the frame. scale and
/// offset take the samples to 0 to 1.
void rcd_band(const Mosaic& mosaic, const Colours& colours, Planes& out, std::size_t first,
              std::size_t last, float offset, float scale) {
    const std::size_t width = mosaic.width;
    const std::size_t top = first >= rcd_border ? first - rcd_border : 0;
    const std::size_t bottom = std::min(mosaic.height, last + rcd_border);
    const std::size_t rows = bottom - top;
    const std::size_t w1 = width;
    const std::size_t w2 = 2 * width;
    const std::size_t w3 = 3 * width;
    const std::size_t w4 = 4 * width;
    constexpr float eps = 1e-5F;
    constexpr float epssq = 1e-10F;
    const std::size_t size = rows * width;
    std::vector<float> cfa(size);
    std::array<std::vector<float>, 3> rgb{std::vector<float>(size), std::vector<float>(size),
                                          std::vector<float>(size)};
    std::vector<float> vh_dir(size, 0.0F);
    std::vector<float> pq_dir(size, 0.0F);
    std::vector<float> lpf(size, 0.0F);
    std::vector<float> p_hpf(size, 0.0F);
    std::vector<float> q_hpf(size, 0.0F);
    const auto colour = [&](std::size_t row, std::size_t col) {
        return colours.at(col, row + top);
    };
    for (std::size_t row = 0; row < rows; ++row) {
        for (std::size_t col = 0; col < width; ++col) {
            const float value =
                std::clamp((mosaic.at(col, row + top) - offset) * scale, 0.0F, 1.0F);
            const std::size_t i = row * width + col;
            // As rcd.cc does: both colours of the row hold the raw samples at first.
            cfa[i] = value;
            rgb[colour(row, 0)][i] = value;
            rgb[colour(row, 1)][i] = value;
        }
    }
    if (rows < 9 || width < 9) {
        return;
    }
    // Rows and columns of red and blue in a row start at this column parity.
    const auto first_rb = [&](std::size_t row, std::size_t start) {
        return start + (colour(row, start) == 1 ? 1U : 0U);
    };

    // Step 1: the vertical and horizontal discrimination from the squared high-pass filter of
    // the colour differences, summed over three pixels.
    {
        std::vector<float> vertical(size, 0.0F);
        std::vector<float> horizontal(size, 0.0F);
        for (std::size_t row = 3; row + 3 < rows; ++row) {
            for (std::size_t col = 3; col + 3 < width; ++col) {
                const std::size_t i = row * width + col;
                vertical[i] = square((cfa[i - w3] - cfa[i - w1] - cfa[i + w1] + cfa[i + w3]) -
                                     3.0F * (cfa[i - w2] + cfa[i + w2]) + 6.0F * cfa[i]);
                horizontal[i] = square((cfa[i - 3] - cfa[i - 1] - cfa[i + 1] + cfa[i + 3]) -
                                       3.0F * (cfa[i - 2] + cfa[i + 2]) + 6.0F * cfa[i]);
            }
        }
        for (std::size_t row = 4; row + 4 < rows; ++row) {
            for (std::size_t col = 4; col + 4 < width; ++col) {
                const std::size_t i = row * width + col;
                const float v = std::max(epssq, vertical[i - w1] + vertical[i] + vertical[i + w1]);
                const float h =
                    std::max(epssq, horizontal[i - 1] + horizontal[i] + horizontal[i + 1]);
                vh_dir[i] = v / (v + h);
            }
        }
    }

    // Step 2: a low-pass filter of the raw samples at the red and blue pixels.
    for (std::size_t row = 2; row + 2 < rows; ++row) {
        for (std::size_t col = first_rb(row, 2); col + 2 < width; col += 2) {
            const std::size_t i = row * width + col;
            lpf[i] =
                cfa[i] + 0.5F * (cfa[i - w1] + cfa[i + w1] + cfa[i - 1] + cfa[i + 1]) +
                0.25F * (cfa[i - w1 - 1] + cfa[i - w1 + 1] + cfa[i + w1 - 1] + cfa[i + w1 + 1]);
        }
    }

    // Step 3: green at the red and blue pixels.
    for (std::size_t row = 4; row + 4 < rows; ++row) {
        for (std::size_t col = first_rb(row, 4); col + 4 < width; col += 2) {
            const std::size_t i = row * width + col;
            const float c = cfa[i];
            const float n_grad =
                eps + (std::fabs(cfa[i - w1] - cfa[i + w1]) + std::fabs(c - cfa[i - w2])) +
                (std::fabs(cfa[i - w1] - cfa[i - w3]) + std::fabs(cfa[i - w2] - cfa[i - w4]));
            const float s_grad =
                eps + (std::fabs(cfa[i - w1] - cfa[i + w1]) + std::fabs(c - cfa[i + w2])) +
                (std::fabs(cfa[i + w1] - cfa[i + w3]) + std::fabs(cfa[i + w2] - cfa[i + w4]));
            const float w_grad =
                eps + (std::fabs(cfa[i - 1] - cfa[i + 1]) + std::fabs(c - cfa[i - 2])) +
                (std::fabs(cfa[i - 1] - cfa[i - 3]) + std::fabs(cfa[i - 2] - cfa[i - 4]));
            const float e_grad =
                eps + (std::fabs(cfa[i - 1] - cfa[i + 1]) + std::fabs(c - cfa[i + 2])) +
                (std::fabs(cfa[i + 1] - cfa[i + 3]) + std::fabs(cfa[i + 2] - cfa[i + 4]));
            const float l = lpf[i];
            const float n_est = cfa[i - w1] * (l + l) / (eps + l + lpf[i - w2]);
            const float s_est = cfa[i + w1] * (l + l) / (eps + l + lpf[i + w2]);
            const float w_est = cfa[i - 1] * (l + l) / (eps + l + lpf[i - 2]);
            const float e_est = cfa[i + 1] * (l + l) / (eps + l + lpf[i + 2]);
            const float v_est = (s_grad * n_est + n_grad * s_est) / (n_grad + s_grad);
            const float h_est = (w_grad * e_est + e_grad * w_est) / (e_grad + w_grad);
            const float central = vh_dir[i];
            const float around = 0.25F * ((vh_dir[i - w1 - 1] + vh_dir[i - w1 + 1]) +
                                          (vh_dir[i + w1 - 1] + vh_dir[i + w1 + 1]));
            const float disc =
                std::fabs(0.5F - central) < std::fabs(0.5F - around) ? around : central;
            rgb[1][i] = interpolate(disc, h_est, v_est);
        }
    }

    // Step 4.0: the squared high-pass filters along the diagonals P (north-west to south-east)
    // and Q (north-east to south-west) at the red and blue pixels.
    for (std::size_t row = 3; row + 3 < rows; ++row) {
        for (std::size_t col = first_rb(row, 3); col + 3 < width; col += 2) {
            const std::size_t i = row * width + col;
            p_hpf[i] =
                square((cfa[i - w3 - 3] - cfa[i - w1 - 1] - cfa[i + w1 + 1] + cfa[i + w3 + 3]) -
                       3.0F * (cfa[i - w2 - 2] + cfa[i + w2 + 2]) + 6.0F * cfa[i]);
            q_hpf[i] =
                square((cfa[i - w3 + 3] - cfa[i - w1 + 1] - cfa[i + w1 - 1] + cfa[i + w3 - 3]) -
                       3.0F * (cfa[i - w2 + 2] + cfa[i + w2 - 2]) + 6.0F * cfa[i]);
        }
    }

    // Step 4.1: the diagonal discrimination, summed over three pixels along each diagonal.
    for (std::size_t row = 4; row + 4 < rows; ++row) {
        for (std::size_t col = first_rb(row, 4); col + 4 < width; col += 2) {
            const std::size_t i = row * width + col;
            const float p = std::max(epssq, p_hpf[i - w1 - 1] + p_hpf[i] + p_hpf[i + w1 + 1]);
            const float q = std::max(epssq, q_hpf[i - w1 + 1] + q_hpf[i] + q_hpf[i + w1 - 1]);
            pq_dir[i] = p / (p + q);
        }
    }

    // Step 4.2: red at the blue pixels and blue at the red ones.
    for (std::size_t row = 4; row + 4 < rows; ++row) {
        for (std::size_t col = first_rb(row, 4); col + 4 < width; col += 2) {
            const std::size_t i = row * width + col;
            const std::size_t c = 2 - colour(row, col);
            const float central = pq_dir[i];
            const float around = 0.25F * (pq_dir[i - w1 - 1] + pq_dir[i - w1 + 1] +
                                          pq_dir[i + w1 - 1] + pq_dir[i + w1 + 1]);
            const float disc =
                std::fabs(0.5F - central) < std::fabs(0.5F - around) ? around : central;
            const auto& v = rgb[c];
            const auto& g = rgb[1];
            const float nw_grad = eps + std::fabs(v[i - w1 - 1] - v[i + w1 + 1]) +
                                  std::fabs(v[i - w1 - 1] - v[i - w3 - 3]) +
                                  std::fabs(g[i] - g[i - w2 - 2]);
            const float ne_grad = eps + std::fabs(v[i - w1 + 1] - v[i + w1 - 1]) +
                                  std::fabs(v[i - w1 + 1] - v[i - w3 + 3]) +
                                  std::fabs(g[i] - g[i - w2 + 2]);
            const float sw_grad = eps + std::fabs(v[i - w1 + 1] - v[i + w1 - 1]) +
                                  std::fabs(v[i + w1 - 1] - v[i + w3 - 3]) +
                                  std::fabs(g[i] - g[i + w2 - 2]);
            const float se_grad = eps + std::fabs(v[i - w1 - 1] - v[i + w1 + 1]) +
                                  std::fabs(v[i + w1 + 1] - v[i + w3 + 3]) +
                                  std::fabs(g[i] - g[i + w2 + 2]);
            const float nw_est = v[i - w1 - 1] - g[i - w1 - 1];
            const float ne_est = v[i - w1 + 1] - g[i - w1 + 1];
            const float sw_est = v[i + w1 - 1] - g[i + w1 - 1];
            const float se_est = v[i + w1 + 1] - g[i + w1 + 1];
            const float p_est = (nw_grad * se_est + se_grad * nw_est) / (nw_grad + se_grad);
            const float q_est = (ne_grad * sw_est + sw_grad * ne_est) / (ne_grad + sw_grad);
            rgb[c][i] = g[i] + interpolate(disc, q_est, p_est);
        }
    }

    // Step 4.3: red and blue at the green pixels.
    for (std::size_t row = 4; row + 4 < rows; ++row) {
        const std::size_t start = colour(row, 4) == 1 ? 4 : 5;
        for (std::size_t col = start; col + 4 < width; col += 2) {
            const std::size_t i = row * width + col;
            const float central = vh_dir[i];
            const float around = 0.25F * ((vh_dir[i - w1 - 1] + vh_dir[i - w1 + 1]) +
                                          (vh_dir[i + w1 - 1] + vh_dir[i + w1 + 1]));
            const float disc =
                std::fabs(0.5F - central) < std::fabs(0.5F - around) ? around : central;
            const auto& g = rgb[1];
            const float g0 = g[i];
            const float n1 = eps + std::fabs(g0 - g[i - w2]);
            const float s1 = eps + std::fabs(g0 - g[i + w2]);
            const float w1g = eps + std::fabs(g0 - g[i - 2]);
            const float e1 = eps + std::fabs(g0 - g[i + 2]);
            for (std::size_t c = 0; c <= 2; c += 2) {
                auto& v = rgb[c];
                const float sn = std::fabs(v[i - w1] - v[i + w1]);
                const float ew = std::fabs(v[i - 1] - v[i + 1]);
                const float n_grad = n1 + sn + std::fabs(v[i - w1] - v[i - w3]);
                const float s_grad = s1 + sn + std::fabs(v[i + w1] - v[i + w3]);
                const float w_grad = w1g + ew + std::fabs(v[i - 1] - v[i - 3]);
                const float e_grad = e1 + ew + std::fabs(v[i + 1] - v[i + 3]);
                const float n_est = v[i - w1] - g[i - w1];
                const float s_est = v[i + w1] - g[i + w1];
                const float w_est = v[i - 1] - g[i - 1];
                const float e_est = v[i + 1] - g[i + 1];
                const float v_est = (n_grad * s_est + s_grad * n_est) / (n_grad + s_grad);
                const float h_est = (e_grad * w_est + w_grad * e_est) / (e_grad + w_grad);
                v[i] = g0 + interpolate(disc, h_est, v_est);
            }
        }
    }

    // The band's own rows, inside the border of the frame, back to the samples' range.
    const std::size_t from = std::max(first, rcd_border);
    const std::size_t to = std::min(last, mosaic.height - rcd_border);
    for (std::size_t y = from; y < to; ++y) {
        const std::size_t row = y - top;
        for (std::size_t x = rcd_border; x + rcd_border < width; ++x) {
            const std::size_t i = row * width + x;
            for (std::size_t c = 0; c < 3; ++c) {
                out.at(c, x, y) = std::max(0.0F, rgb[c][i]) / scale + offset;
            }
        }
    }
}

void rcd(const Mosaic& mosaic, const Colours& colours, Planes& out,
         const ExecutionContext& context) {
    if (mosaic.width < 2 * rcd_border + 1 || mosaic.height < 2 * rcd_border + 1) {
        return;
    }
    float lowest = std::numeric_limits<float>::infinity();
    float highest = -std::numeric_limits<float>::infinity();
    for (const float value : mosaic.samples) {
        lowest = std::min(lowest, value);
        highest = std::max(highest, value);
    }
    if (!(highest > lowest)) {
        return; // a flat frame: the bilinear result is exact
    }
    const float scale = 1.0F / (highest - lowest);
    if (!std::isfinite(scale)) {
        return;
    }
    const std::size_t bands = (mosaic.height + rcd_band_rows - 1) / rcd_band_rows;
    detail::parallel_for(bands, 1, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t band = begin; band < end; ++band) {
            const std::size_t first = band * rcd_band_rows;
            const std::size_t last = std::min(mosaic.height, first + rcd_band_rows);
            rcd_band(mosaic, colours, out, first, last, lowest, scale);
        }
    });
}

// ---------------------------------------------------------------------------------------------

/// The noise of a plane from its multiresolution support (multiscale/noise_estimate.h), as
/// calibration measures it.
double plane_noise(std::span<const float> plane, detail::PlaneSize size,
                   const ExecutionContext& context) {
    if (size.count() == 0) {
        return 0.0;
    }
    const std::array<std::span<const float>, 1> planes{plane};
    const std::vector<std::uint8_t> usable = detail::finite_mask(planes, context);
    if (!usable.empty() &&
        std::find(usable.begin(), usable.end(), std::uint8_t{1}) == usable.end()) {
        return 0.0;
    }
    return detail::noise_sigma(plane, size, usable, context);
}

/// The noise of red, green and blue on the samples of each colour of the mosaic: each of the four
/// places of the cell as a plane of its own, the two greens combined as the root of the mean of
/// their squares.
std::vector<double> mosaic_noise(const Image& mosaic, const Colours& colours,
                                 const ExecutionContext& quiet) {
    const std::size_t width = mosaic.width();
    const std::size_t height = mosaic.height();
    const auto plane = mosaic.plane(0);
    std::array<double, 3> sum{};
    std::array<int, 3> count{};
    std::vector<float> part;
    for (std::size_t place = 0; place < 4; ++place) {
        const std::size_t px = place % 2;
        const std::size_t py = place / 2;
        const detail::PlaneSize size{(width - px + 1) / 2, (height - py + 1) / 2};
        part.resize(size.count());
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                part[y * size.width + x] = plane[(2 * y + py) * width + 2 * x + px];
            }
        }
        const double sigma = plane_noise(part, size, quiet);
        const std::size_t c = colours.of_place[place];
        sum[c] += sigma * sigma;
        ++count[c];
    }
    std::vector<double> noise;
    for (std::size_t c = 0; c < 3; ++c) {
        noise.push_back(count[c] > 0 ? std::sqrt(sum[c] / count[c]) : 0.0);
    }
    return noise;
}

bool is_noise_keyword(std::string_view name) {
    return name.size() == 7 && name.substr(0, 5) == "NOISE" &&
           std::isdigit(static_cast<unsigned char>(name[5])) != 0 &&
           std::isdigit(static_cast<unsigned char>(name[6])) != 0;
}

std::string two_digits(std::size_t value) {
    return (value < 10 ? "0" : "") + std::to_string(value);
}

/// Doubles the pixel sizes and the pixel scales of the header, if it records them as numbers.
void double_pixel_size(ImageMetadata& metadata) {
    for (HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name != "XPIXSZ" && keyword.name != "YPIXSZ" && keyword.name != "PIXSIZE1" &&
            keyword.name != "PIXSIZE2" && keyword.name != "PIXSCALE" && keyword.name != "SCALE") {
            continue;
        }
        if (auto* real = std::get_if<double>(&keyword.value)) {
            *real *= 2.0;
        } else if (auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            keyword.value = static_cast<double>(*integer) * 2.0;
        }
    }
}

std::string pattern_source_text(Debayering::PatternSource source) {
    switch (source) {
    case Debayering::PatternSource::bayerpat:
        return "from BAYERPAT";
    case Debayering::PatternSource::xisf:
        return "from the XISF colour filter array";
    default:
        return "as given";
    }
}

std::string method_text(DebayerMethod method) {
    switch (method) {
    case DebayerMethod::superpixel:
        return "superpixel";
    case DebayerMethod::bilinear:
        return "bilinear interpolation";
    case DebayerMethod::vng:
        return "VNG";
    default:
        return "RCD";
    }
}

} // namespace

std::string_view debayer_method_identifier(DebayerMethod method) noexcept {
    return identifier_of(methods, method);
}

std::optional<DebayerMethod> debayer_method_from_identifier(std::string_view text) {
    return value_of(methods, text);
}

std::vector<Credit> debayer_credits() {
    // The notices of every package carry the authors and the licence (entry "demosaicing").
    const auto librtprocess = [](std::string work, std::string author) {
        return Credit{.kind = CreditKind::code,
                      .work = std::move(work),
                      .program = "librtprocess",
                      .author = std::move(author),
                      .licence = "GPL-3.0-or-later",
                      .address = "https://github.com/CarVac/librtprocess"};
    };
    return {librtprocess("RCD", "Luis Sanz Rodríguez and Ingo Weyrich"),
            librtprocess("VNG", "Ingo Weyrich, after dcraw by Dave Coffin")};
}

std::string_view debayer_output_identifier(DebayerOutputKind kind) noexcept {
    return identifier_of(output_kinds, kind);
}

std::optional<DebayerOutputKind> debayer_output_from_identifier(std::string_view text) {
    return value_of(output_kinds, text);
}

std::pair<CfaPattern, Debayering::PatternSource>
debayer_pattern(const Image& mosaic, const std::optional<CfaPattern>& given,
                std::string_view image_name, const ImageFileInfo* file) {
    const std::string name(image_name.empty() ? "the image" : image_name);
    if (mosaic.channels() != 1) {
        throw ProcessError(name + " has " + std::to_string(mosaic.channels()) +
                           " channels; only the single channel of a raw colour frame (a mosaic) "
                           "is debayered");
    }
    if (mosaic.width() < 2 || mosaic.height() < 2) {
        throw ProcessError(name + " is smaller than one cell of 2 x 2 pixels");
    }
    if (given) {
        return {*given, Debayering::PatternSource::given};
    }
    const CfaReading reading =
        read_cfa_pattern(mosaic.metadata(), mosaic.channels(), mosaic.height(), file);
    if (reading.pattern) {
        return {*reading.pattern, reading.source == CfaSource::xisf
                                      ? Debayering::PatternSource::xisf
                                      : Debayering::PatternSource::bayerpat};
    }
    if (reading.unrecognised) {
        throw ProcessError(name + " names a colour filter array that is not one of the Bayer "
                                  "patterns RGGB, BGGR, GRBG and GBRG (such as X-Trans), which "
                                  "cannot be debayered here");
    }
    throw ProcessError(name + " records no colour filter pattern (BAYERPAT, or the colour filter "
                              "array of an XISF file); choose the pattern of its top left pixel");
}

Image debayer_image(const Image& mosaic, const CfaPattern& pattern, DebayerMethod method,
                    Debayering& report, bool measure_noise, const ExecutionContext& context) {
    if (mosaic.channels() != 1) {
        throw ProcessError("a mosaic to debayer has one channel, but this image has " +
                           std::to_string(mosaic.channels()));
    }
    if (mosaic.width() < 2 || mosaic.height() < 2) {
        throw ProcessError("a mosaic to debayer has at least 2 x 2 pixels");
    }
    report.pattern = pattern;
    report.method = method;
    const Colours colours(pattern);
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    context.report_progress(0.0);
    if (measure_noise) {
        report.noise = mosaic_noise(mosaic, colours, quiet);
        if (method == DebayerMethod::superpixel) {
            report.noise[1] /= std::sqrt(2.0);
        }
    } else {
        report.noise.clear();
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    context.report_progress(0.1);

    const std::size_t width = mosaic.width();
    const std::size_t height = mosaic.height();
    const auto raw = mosaic.plane(0);
    std::uint64_t missing = 0;
    Image result;
    if (method == DebayerMethod::superpixel) {
        const std::size_t out_width = width / 2;
        const std::size_t out_height = height / 2;
        result = Image(out_width, out_height, 3);
        std::array<std::span<float>, 3> planes{result.plane(0), result.plane(1), result.plane(2)};
        detail::parallel_for(
            out_height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    for (std::size_t x = 0; x < out_width; ++x) {
                        std::array<double, 3> sum{};
                        std::array<int, 3> count{};
                        for (std::size_t place = 0; place < 4; ++place) {
                            const float value =
                                raw[(2 * y + place / 2) * width + 2 * x + place % 2];
                            const std::size_t c = colours.of_place[place];
                            if (std::isfinite(value)) {
                                sum[c] += value;
                                ++count[c];
                            }
                        }
                        for (std::size_t c = 0; c < 3; ++c) {
                            planes[c][y * out_width + x] =
                                count[c] > 0 ? static_cast<float>(sum[c] / count[c])
                                             : std::numeric_limits<float>::quiet_NaN();
                        }
                    }
                }
            });
        for (const float value : raw) {
            missing += std::isfinite(value) ? 0U : 1U;
        }
    } else {
        const Mosaic prepared = prepare_mosaic(mosaic, colours, quiet);
        missing = prepared.missing_count;
        Planes planes(width, height);
        const ExecutionContext interpolation = context.part(0.1, 1.0);
        bilinear(prepared, colours, planes,
                 method == DebayerMethod::bilinear ? interpolation : quiet);
        if (method == DebayerMethod::vng) {
            vng(prepared, colours, planes, interpolation);
        } else if (method == DebayerMethod::rcd) {
            rcd(prepared, colours, planes, interpolation);
        }
        result = Image(width, height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            auto target = result.plane(c);
            std::copy(planes.colour[c].begin(), planes.colour[c].end(), target.begin());
        }
        // The samples the sensor measured stay as they were; a pixel whose sample is unknown is
        // unknown in every colour.
        detail::parallel_for(
            height, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    for (std::size_t x = 0; x < width; ++x) {
                        const std::size_t i = y * width + x;
                        if (prepared.missing[i] != 0) {
                            for (std::size_t c = 0; c < 3; ++c) {
                                result.plane(c)[i] = std::numeric_limits<float>::quiet_NaN();
                            }
                        } else {
                            result.plane(colours.at(x, y))[i] = raw[i];
                        }
                    }
                }
            });
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    report.non_finite = missing;

    ImageMetadata metadata = mosaic.metadata();
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return keyword.name == "BAYERPAT" || keyword.name == "XBAYROFF" ||
               keyword.name == "YBAYROFF" || is_noise_keyword(keyword.name) ||
               is_psf_signal_keyword(keyword.name);
    });
    // The weight of the mosaic is that of each colour made from it.
    if (const auto weight = image_weights(metadata, 1, false); !weight.empty()) {
        set_image_weights(metadata, std::array{weight[0], weight[0], weight[0]});
    }
    std::vector<std::string> history{"Starbench debayer: " + method_text(method) + ", pattern " +
                                     pattern.text() + " of the top left pixel " +
                                     pattern_source_text(report.pattern_source)};
    if (method == DebayerMethod::superpixel) {
        history.emplace_back("superpixel: half the width and height, pixel size doubled");
        const bool solved = std::any_of(
            metadata.keywords.begin(), metadata.keywords.end(),
            [](const HeaderKeyword& keyword) { return is_world_coordinate_keyword(keyword.name); });
        if (solved) {
            remove_world_coordinates(metadata);
            history.emplace_back("astrometric solution removed: it does not fit the superpixels");
            report.warnings.emplace_back("superpixel halves the size: the astrometric solution "
                                         "was removed, solve the result again");
        }
        double_pixel_size(metadata);
        if (width % 2 != 0 || height % 2 != 0) {
            history.emplace_back("the last column or row of an odd size left out");
        }
    }
    if (missing > 0) {
        // A superpixel has a colour as long as one sample of it in the cell has a value.
        history.push_back(std::to_string(missing) +
                          (method == DebayerMethod::superpixel
                               ? " samples without a value: NaN where a cell has none of "
                                 "a colour"
                               : " samples without a value: their pixels are NaN in every "
                                 "channel"));
    }
    for (std::size_t c = 0; c < report.noise.size(); ++c) {
        metadata.keywords.push_back({"NOISE" + two_digits(c), report.noise[c],
                                     std::string("noise of ") +
                                         (c == 0   ? "red"
                                          : c == 1 ? "green"
                                                   : "blue") +
                                         " on its own samples"});
    }
    // With the noise, the PSF signal of the colour image (starbench/psf_signal.h).
    if (measure_noise) {
        for (HeaderKeyword& keyword : psf_signal_keywords(measure_psf_signal(result, {}, quiet))) {
            metadata.keywords.push_back(std::move(keyword));
        }
        history.emplace_back("PSF signal PSFFLXnn, PSFMFLnn, PSFMSTnn, PSFNSTnn, PSFSGNnn");
    }
    for (std::string& entry : history) {
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    result.metadata() = std::move(metadata);
    context.report_progress(1.0);
    return result;
}

std::vector<std::filesystem::path> debayer_output_paths(const std::filesystem::path& input,
                                                        const DebayerOutput& output) {
    FileFormat format = FileFormat::fits;
    if (output.format) {
        format = *output.format;
    } else if (const auto from_input = format_from_extension(input);
               from_input && format_keeps_header(*from_input)) {
        format = *from_input;
    }
    std::u8string suffix;
    for (const char c : output.suffix) {
        suffix.push_back(static_cast<char8_t>(c));
    }
    const char* extension = format == FileFormat::xisf ? ".xisf" : ".fits";
    std::vector<std::filesystem::path> paths;
    const auto add = [&](std::string_view channel) {
        std::filesystem::path name = input.stem();
        name += std::filesystem::path(suffix);
        name += std::string(channel);
        name += extension;
        paths.push_back(output.directory / name);
    };
    if (output.kind != DebayerOutputKind::channels) {
        add("");
    }
    if (output.kind != DebayerOutputKind::colour) {
        add("_R");
        add("_G");
        add("_B");
    }
    return paths;
}

namespace {

/// A message about a frame, with its name unless it names it already.
std::string frame_message(const std::filesystem::path& input, const std::string& message) {
    const std::string name = detail::path_text(input);
    return message.find(name) != std::string::npos ? message : name + ": " + message;
}

bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    if (std::filesystem::exists(a, error) && std::filesystem::exists(b, error)) {
        const bool equivalent = std::filesystem::equivalent(a, b, error);
        if (!error) {
            return equivalent;
        }
    }
    const auto absolute_a = std::filesystem::absolute(a, error).lexically_normal();
    const auto absolute_b = std::filesystem::absolute(b, error).lexically_normal();
    return absolute_a == absolute_b;
}

/// One channel of a colour image as an image of its own, with the colour image's metadata; its
/// noise and its PSF signal are those of the channel, as channel 0.
Image channel_image(const Image& colour, std::size_t channel) {
    Image result(colour.width(), colour.height(), 1);
    const auto source = colour.plane(channel);
    std::copy(source.begin(), source.end(), result.plane(0).begin());
    result.metadata() = colour.metadata();
    std::erase_if(result.metadata().keywords, [](const HeaderKeyword& keyword) {
        return is_noise_keyword(keyword.name) || is_psf_signal_keyword(keyword.name);
    });
    const char* names[] = {"red", "green", "blue"};
    const std::string noise_name = "NOISE" + two_digits(channel);
    for (const HeaderKeyword& keyword : colour.metadata().keywords) {
        if (keyword.name == noise_name) {
            HeaderKeyword copy = keyword;
            copy.name = "NOISE00";
            result.metadata().keywords.push_back(copy);
        }
    }
    if (std::optional<PsfSignal> signal = read_psf_signal(colour.metadata(), colour.channels())) {
        signal->channels = {signal->channels[channel]};
        for (HeaderKeyword& keyword : psf_signal_keywords(*signal)) {
            result.metadata().keywords.push_back(std::move(keyword));
        }
    }
    result.metadata().keywords.push_back(
        {"HISTORY", std::monostate{}, std::string("the ") + names[channel] + " channel"});
    return result;
}

} // namespace

DebayerReport debayer_frames(std::span<const std::filesystem::path> frames,
                             const DebayerOptions& options, const DebayerOutput& output,
                             const ExecutionContext& context) {
    if (frames.empty()) {
        throw ProcessError("the list of frames is empty");
    }
    if (output.suffix.empty() || output.suffix.find_first_of("/\\") != std::string::npos) {
        throw ProcessError("the suffix of the results must not be empty and must not contain a "
                           "path separator");
    }
    if (output.format && !format_keeps_header(*output.format)) {
        throw ProcessError("results are written as FITS or XISF, not " +
                           std::string(format_name(*output.format)));
    }
    if (output.sample_format != SampleFormat::float32 &&
        output.sample_format != SampleFormat::uint16 &&
        output.sample_format != SampleFormat::uint32) {
        throw ProcessError("results are written as 32-bit floating point or as 16-bit or 32-bit "
                           "unsigned integers, not as " +
                           std::string(sample_format_name(output.sample_format)));
    }
    const FrameIO& io = options.io;
    io.check_destination();
    if (io.write_files && output.directory.empty()) {
        throw ProcessError("no folder for the results is given");
    }

    DebayerReport report;
    report.frames.resize(frames.size());
    std::map<std::filesystem::path, std::size_t> outputs;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        report.frames[i].input = frames[i];
        report.frames[i].outputs = debayer_output_paths(frames[i], output);
        if (!io.write_files) {
            continue;
        }
        for (const auto& result : report.frames[i].outputs) {
            const auto [entry, inserted] = outputs.emplace(result.lexically_normal(), i);
            if (!inserted) {
                throw ProcessError("the inputs " + detail::path_text(frames[entry->second]) +
                                   " and " + detail::path_text(frames[i]) +
                                   " would both be written to " + detail::path_text(result));
            }
            for (const auto& input : frames) {
                if (!io.images.contains(input) && same_file(result, input)) {
                    throw ProcessError("the result of " + detail::path_text(frames[i]) +
                                       " would be written over the input " +
                                       detail::path_text(input) +
                                       "; choose another folder or suffix");
                }
            }
        }
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (io.write_files) {
        std::error_code error;
        std::filesystem::create_directories(output.directory, error);
        if (error || !std::filesystem::is_directory(output.directory)) {
            throw ProcessError("cannot make the folder " + detail::path_text(output.directory) +
                               " for the results" + (error ? ": " + error.message() : std::string()));
        }
    }

    // Frames at once: the mosaic, its prepared copy, the three planes of the result and those of
    // its copy into the image, and the four-colour image of VNG: about twelve times the mosaic.
    std::size_t frame_bytes = 0;
    try {
        const ImageFileInfo info = io.inspect(frames.front());
        frame_bytes = info.width * info.height * sizeof(float);
    } catch (const ImageIoError&) {
        // Reported with the frame.
    }
    const std::size_t bytes_each = std::max<std::size_t>(12 * frame_bytes, 1);
    const unsigned threads = context.thread_count();
    const std::size_t at_once = std::clamp<std::size_t>(
        output.memory_budget / bytes_each, 1, std::min<std::size_t>(threads, frames.size()));
    ExecutionContext outer = context;
    outer.thread_limit = static_cast<unsigned>(at_once);
    ExecutionContext inner;
    inner.cancel = context.cancel;
    inner.thread_limit = std::max(1U, threads / static_cast<unsigned>(at_once));

    SaveOptions save_options;
    save_options.replace_existing = output.overwrite;
    save_options.sample_format = output.sample_format;
    const bool integer_output = io.write_files && output.sample_format != SampleFormat::float32;
    std::atomic<bool> stop{false};
    context.report_progress(0.0);
    detail::parallel_for(frames.size(), 1, outer, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            DebayeredFrame& frame = report.frames[i];
            // The files planned; frame.outputs gets those written, one by one, so that a frame
            // whose later file fails names the files that are there and what they limited.
            const std::vector<std::filesystem::path> planned = std::move(frame.outputs);
            frame.outputs.clear();
            if (stop.load()) {
                continue;
            }
            try {
                if (io.write_files && !output.overwrite) {
                    for (const auto& path : planned) {
                        if (std::filesystem::exists(path)) {
                            throw ProcessError("the result " + detail::path_text(path) +
                                               " exists already; allow overwriting to replace "
                                               "it");
                        }
                    }
                }
                const ImageFileInfo info = io.inspect(frame.input);
                const Image mosaic = io.load(frame.input, inner);
                const auto [pattern, source] =
                    debayer_pattern(mosaic, options.pattern, detail::path_text(frame.input), &info);
                frame.debayering.pattern_source = source;
                Image colour = debayer_image(mosaic, pattern, options.method, frame.debayering,
                                             options.measure_noise, inner);
                if (integer_output) {
                    colour.metadata().keywords.push_back(
                        {"HISTORY", std::monostate{},
                         std::string("stored as integers: values limited to 0 to 1, NaN "
                                     "stored as 0")});
                }
                if (context.cancel_requested()) {
                    throw ProcessCancelled();
                }
                std::size_t next = 0;
                const auto save = [&](Image image) {
                    const auto& path = planned[next++];
                    if (io.write_files) {
                        SaveOptions for_file = save_options;
                        for_file.format =
                            path.extension() == ".xisf" ? FileFormat::xisf : FileFormat::fits;
                        frame.limited.add(detail::save_frame(output.before_publish, image, path,
                                                             for_file).limited);
                        frame.outputs.push_back(path);
                    }
                    if (io.receive) {
                        io.receive(i, path, std::move(image));
                    }
                };
                if (output.kind != DebayerOutputKind::channels) {
                    save(output.kind == DebayerOutputKind::colour ? std::move(colour)
                                                                  : Image(colour));
                }
                if (output.kind != DebayerOutputKind::colour) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        save(channel_image(colour, c));
                    }
                }
                frame.status = DebayeredFrame::Status::debayered;
            } catch (const ProcessCancelled&) {
                throw;
            } catch (const std::bad_alloc&) {
                frame.status = DebayeredFrame::Status::failed;
                frame.error = detail::path_text(frame.input) + ": not enough memory";
                if (output.stop_on_error) {
                    stop.store(true);
                }
            } catch (const std::exception& failure) {
                frame.status = DebayeredFrame::Status::failed;
                frame.error = frame_message(frame.input, failure.what());
                if (output.stop_on_error) {
                    stop.store(true);
                }
            }
        }
    });
    for (const DebayeredFrame& frame : report.frames) {
        report.debayered += frame.status == DebayeredFrame::Status::debayered ? 1U : 0U;
        report.failed += frame.status == DebayeredFrame::Status::failed ? 1U : 0U;
    }
    return report;
}

} // namespace starbench
