// SPDX-License-Identifier: GPL-3.0-or-later

// Drizzle integration (starbench/drizzle.h): the frames of a registration record mapped pixel by
// pixel onto a finer output grid, without interpolation. The method is that of A. S. Fruchter
// and R. N. Hook, "Drizzle: A Method for the Linear Reconstruction of Undersampled Images",
// Publications of the Astronomical Society of the Pacific 114 (2002) 144: a pixel of a frame is
// shrunk about its centre to a drop, the drop is mapped onto the output grid, and every output
// pixel it covers receives its value weighted by the area they share and the frame's weight,
//
//     I(x, y) = sum a_i(x, y) w_i d_i / W(x, y),   W(x, y) = sum a_i(x, y) w_i,
//
// with the paper's factor s^2 left out, so that the result keeps the level of the samples (a sky
// of 0.1 stays 0.1 at every scale) rather than the flux per output pixel. W is the weight map.
// Raw frames of a colour sensor are drizzled straight from their mosaic, each sample into the
// channel of its filter colour, as the paper's method allows for any sampling.
//
// Outliers are found as the drizzle programs of the Space Telescope Science Institute find
// cosmic rays (A. M. Koekemoer et al., "MultiDrizzle: An Integrated Pyraf Script for
// Registering, Cleaning and Combining Images", The 2002 HST Calibration Workshop, 337; the
// AstroDrizzle documentation, step "driz_cr"): a robust first result is made, mapped back into
// every frame ("blotted") and every sample compared with it, with a limit of its noise plus a
// share of the change of the first result across the pixel. Here that share also takes the
// first result's curvature, scaled by the stars' variance, which a change of the stars' width
// between frames and the sampling of undersampled stars move a sample by (reject_outliers).
// The first result is the integration of the frames resampled onto the reference grid (Lanczos-3
// with a ringing limit), with the rejection of integrate_frames in the frames' rejection
// normalisation, in which every sample is judged too, and the noise that of each frame as
// integrate_frames measures it. The limits are never narrower than those the spread of the
// samples that integration kept gives, so that the drizzle keeps what the integration keeps:
// groups of frames that differ by more than their noise, as on the two sides of a meridian flip.
//
// Determinism: every output pixel receives its drops in the order of the frames and, within a
// frame, of its pixels row by row; the output is cut into tiles, each worked on by one thread at
// a time, so neither the number of threads nor the memory budget changes a bit of the result.

#include <starbench/drizzle.h>

#include "frames/acquisition.h"
#include "frames/drizzle_geometry.h"
#include "frames/drizzle_rejection.h"
#include "frames/drizzle_vector.h"
#include "frames/frame_set.h"
#include "frames/integration_frames.h"
#include "frames/integration_pixel.h"
#include "header/pixel_keywords.h"
#include "io/private_directory.h"
#include "process/credits.h"
#include "process/parallel.h"
#include "process/worker_pool.h"
#include "processes/geometry_core.h"

#include <starbench/colour_filter_array.h>
#include <starbench/geometry.h>
#include <starbench/image_io.h>
#include <starbench/registration.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <system_error>
#include <utility>

namespace starbench {

namespace {

struct NamedKernel {
    DrizzleKernel value;
    std::string_view identifier;
};

constexpr std::array<NamedKernel, 4> kernels{{
    {DrizzleKernel::square, "square"},
    {DrizzleKernel::point, "point"},
    {DrizzleKernel::gaussian, "gaussian"},
    {DrizzleKernel::circular, "circular"},
}};

/// Output pixels along each side of a tile that one thread fills at a time.
constexpr std::int64_t tile_side = 128;
/// The Gaussian drop reaches this many standard deviations.
constexpr double gaussian_reach = 3.0;
/// Samples beyond this magnitude as read or normalised (normalised, they are narrowed to float),
/// or whose drop on one output pixel goes beyond it (the sample, at least 1 for the weight it
/// adds, times the frame's weight and the most of the drop one pixel can take: 1 for a point or a
/// square or a disc, which covers at most the pixel, the larger of 1 and the drop's area on the
/// output for a Gaussian, bound_gaussian_drops), count as missing: 2^100, which leaves the output's
/// float sums (largest about 2^128) room for the drops of many frames, where a sample or a weight
/// near the largest float would make them infinite.
constexpr double largest_sample = 1.2676506002282294e30;
/// How much wider than the area of the drop at its centre bound_gaussian_drops takes every drop
/// of a frame under an affine transformation: the rounding of the images of the drops' corners
/// changes their areas by about 1e-12.
constexpr double affine_area_margin = 1e-6;
/// The ringing limit (ResamplingOptions) of the first result's interpolation.
constexpr double first_pass_ringing_limit = 0.3;

/// The fewest frames for which the rejection runs.
constexpr std::size_t least_frames_for_rejection = 3;

using Plane = detail::DrizzlePlane;
using detail::CurvatureScale;
using detail::FrameLayout;
using detail::grow_share;
using detail::PreparedFrame;

const char* status_words(RegisteredFrame::Status status) {
    switch (status) {
    case RegisteredFrame::Status::registered:
        return "registered";
    case RegisteredFrame::Status::failed:
        return "failed";
    case RegisteredFrame::Status::rejected:
        return "left out by the frame acceptance";
    case RegisteredFrame::Status::not_started:
        return "not started";
    }
    return "unknown";
}

/// The context's threads and cancellation without its progress, for loops whose share of the
/// progress is too small to report or that do not run on the caller's thread.
ExecutionContext quiet_context(const ExecutionContext& context) {
    ExecutionContext quiet;
    quiet.cancel = context.cancel;
    quiet.thread_limit = context.thread_limit;
    return quiet;
}

/// A folder of temporary files with a random name, removed with everything in it when the
/// object goes.
class TemporaryFolder {
  public:
    explicit TemporaryFolder(std::filesystem::path base) {
        std::error_code error;
        if (base.empty()) {
            base = std::filesystem::temp_directory_path(error);
            if (error) {
                throw ProcessError("there is no folder for temporary files");
            }
        }
        std::random_device device;
        for (int attempt = 0; attempt < 100; ++attempt) {
            const std::uint64_t value =
                (static_cast<std::uint64_t>(device()) << 32U) ^
                static_cast<std::uint64_t>(device()) ^
                static_cast<std::uint64_t>(
                    std::chrono::steady_clock::now().time_since_epoch().count());
            constexpr std::string_view hex = "0123456789abcdef";
            std::string name = "starbench-drizzle-";
            for (unsigned digit = 0; digit < 16; ++digit) {
                name.push_back(hex[(value >> (4U * digit)) & 0xFU]);
            }
            const std::filesystem::path candidate = base / name;
            if (detail::create_private_directory(candidate, error)) {
                path_ = candidate;
                return;
            }
            if (error && !std::filesystem::exists(base)) {
                throw ProcessError("cannot use the folder " + detail::path_text(base) +
                                   " for temporary files: it does not exist");
            }
        }
        throw ProcessError("cannot create a folder for temporary files in " +
                           detail::path_text(base));
    }
    ~TemporaryFolder() { remove(); }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;
    TemporaryFolder(TemporaryFolder&&) = delete;
    TemporaryFolder& operator=(TemporaryFolder&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    /// The folder, which the object no longer removes.
    [[nodiscard]] std::filesystem::path release() noexcept { return std::exchange(path_, {}); }

    void remove() noexcept {
        if (!path_.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path_, error);
            path_.clear();
        }
    }

  private:
    std::filesystem::path path_;
};

/// What a drizzle onto a grid uses.
struct DropGeometry {
    /// Output pixels per reference pixel.
    double scale = 1.0;
    /// The side of a drop in frame pixels.
    double drop = 1.0;
    DrizzleKernel kernel = DrizzleKernel::square;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
};

/// The grid's sums: per channel the weighted values and the weights, as images whose storage
/// becomes the result (the sums divided by the weights in place) and the weight map, so that
/// neither is allocated beside them.
struct Accumulators {
    Image sums;
    Image weights;
};

/// Frame pixels of the rectangle of the frame that can reach the output tile [x0, x1) x [y0,
/// y1): the bounding box of the images in the frame of points along the tile's border, widened
/// by margin pixels. Empty (first >= last) if none.
struct PixelBox {
    std::int64_t x0 = 0;
    std::int64_t x1 = 0;
    std::int64_t y0 = 0;
    std::int64_t y1 = 0;
};

PixelBox tile_preimage(const FrameTransform& transform, const DropGeometry& grid,
                       const FrameLayout& layout, std::int64_t x0, std::int64_t x1, std::int64_t y0,
                       std::int64_t y1, double margin) {
    double low_x = std::numeric_limits<double>::infinity();
    double high_x = -low_x;
    double low_y = low_x;
    double high_y = -low_x;
    // Points along the border, so that a distortion that bends the sides stays inside.
    constexpr int steps = 4;
    for (int k = 0; k <= steps; ++k) {
        const double t = static_cast<double>(k) / steps;
        const double x = static_cast<double>(x0) + t * static_cast<double>(x1 - x0);
        const double y = static_cast<double>(y0) + t * static_cast<double>(y1 - y0);
        const std::array<std::array<double, 2>, 4> border{{{x, static_cast<double>(y0)},
                                                           {x, static_cast<double>(y1)},
                                                           {static_cast<double>(x0), y},
                                                           {static_cast<double>(x1), y}}};
        for (const auto& point : border) {
            const auto image = transform.apply(point[0] / grid.scale, point[1] / grid.scale);
            low_x = std::min(low_x, image[0]);
            high_x = std::max(high_x, image[0]);
            low_y = std::min(low_y, image[1]);
            high_y = std::max(high_y, image[1]);
        }
    }
    if (!std::isfinite(low_x) || !std::isfinite(high_x) || !std::isfinite(low_y) ||
        !std::isfinite(high_y)) {
        return {};
    }
    const auto clamp = [](double value, std::size_t size) {
        return static_cast<std::int64_t>(
            std::clamp(std::floor(value), 0.0, static_cast<double>(size)));
    };
    PixelBox box;
    box.x0 = clamp(low_x - margin, layout.width);
    box.x1 = clamp(high_x + margin + 1.0, layout.width);
    box.y0 = clamp(low_y - margin, layout.height);
    box.y1 = clamp(high_y + margin + 1.0, layout.height);
    return box;
}

/// The point of the output grid that the point (x, y) of the frame shows.
detail::DropPoint output_point(const detail::FrameToReference& to_reference,
                               const DropGeometry& grid, double x, double y) noexcept {
    const detail::DropPoint p = to_reference(x, y);
    return detail::DropPoint{p[0] * grid.scale, p[1] * grid.scale};
}

/// The local linear map of the Gaussian drop of the frame pixel centred on (cx, cy), from frame
/// offsets to output offsets, from the images of the drop's corners: the output offsets of a step
/// in x (ex) and in y (ey), and its determinant, so that the drop covers |det| x drop^2 output
/// pixels.
struct GaussianMap {
    double ex_x = 0.0;
    double ex_y = 0.0;
    double ey_x = 0.0;
    double ey_y = 0.0;
    double det = 0.0;
};

GaussianMap gaussian_map(const detail::FrameToReference& to_reference, const DropGeometry& grid,
                         double cx, double cy) noexcept {
    const double half = grid.drop / 2.0;
    const detail::DropPoint a = output_point(to_reference, grid, cx - half, cy - half);
    const detail::DropPoint b = output_point(to_reference, grid, cx + half, cy - half);
    const detail::DropPoint c2 = output_point(to_reference, grid, cx + half, cy + half);
    const detail::DropPoint d = output_point(to_reference, grid, cx - half, cy + half);
    GaussianMap map;
    map.ex_x = ((b[0] - a[0]) + (c2[0] - d[0])) / (2.0 * grid.drop);
    map.ex_y = ((b[1] - a[1]) + (c2[1] - d[1])) / (2.0 * grid.drop);
    map.ey_x = ((d[0] - a[0]) + (c2[0] - b[0])) / (2.0 * grid.drop);
    map.ey_y = ((d[1] - a[1]) + (c2[1] - b[1])) / (2.0 * grid.drop);
    map.det = map.ex_x * map.ey_y - map.ey_x * map.ex_y;
    return map;
}

/// For the Gaussian kernel, whose drop of a frame pixel can lay its whole area on one output
/// pixel: marks as unusable the samples of the prepared frame that count and whose drop would
/// put more than largest_sample on one pixel (the sample, at least 1 for the weight it adds,
/// times the frame's weight and the drop's area on the output, as drop_frame finds it), and
/// returns how many it marked. prepare_frame has bounded the drops with an area of 1. For an
/// affine transformation without a distortion, whose drops all have one area but for rounding,
/// that area at the frame's centre, widened by affine_area_margin, stands for every drop's.
std::uint64_t bound_gaussian_drops(PreparedFrame& frame, const FrameTransform& transform,
                                   const detail::FrameToReference& to_reference,
                                   const DropGeometry& grid, const ExecutionContext& context) {
    const FrameLayout& layout = frame.layout;
    const std::size_t plane = layout.width * layout.height;
    std::optional<double> same_area;
    if (!to_reference.distorted() && transform.matrix[6] == 0.0 && transform.matrix[7] == 0.0) {
        const GaussianMap map =
            gaussian_map(to_reference, grid, 0.5 * static_cast<double>(layout.width),
                         0.5 * static_cast<double>(layout.height));
        same_area = std::abs(map.det) * grid.drop * grid.drop * (1.0 + affine_area_margin);
        if (!(*same_area > 1.0)) {
            return 0;
        }
    }
    std::atomic<std::uint64_t> marked{0};
    detail::parallel_for(layout.height, 16, context, [&](std::size_t begin, std::size_t end) {
        std::uint64_t local = 0;
        for (std::size_t y = begin; y < end; ++y) {
            for (std::size_t x = 0; x < layout.width; ++x) {
                // The largest sample of the pixel that counts, times its weight.
                double largest = 0.0;
                for (std::size_t c = 0; c < layout.channels; ++c) {
                    const std::size_t at = c * plane + y * layout.width + x;
                    if (frame.usable[at] != 0) {
                        const auto value = static_cast<double>(frame.values[at]);
                        largest = std::max(largest, std::max(std::abs(value), 1.0) *
                                                        frame.weight[layout.channel_of(c, x, y)]);
                    }
                }
                if (!(largest > 0.0)) {
                    continue;
                }
                double area = 0.0;
                if (same_area) {
                    area = *same_area;
                } else {
                    const GaussianMap map =
                        gaussian_map(to_reference, grid, static_cast<double>(x) + 0.5,
                                     static_cast<double>(y) + 0.5);
                    area = std::abs(map.det) * grid.drop * grid.drop;
                }
                // A drop of no area, or none that can be computed, drop_frame does not make.
                if (!std::isfinite(area) || !(area > 1.0) || largest * area <= largest_sample) {
                    continue;
                }
                for (std::size_t c = 0; c < layout.channels; ++c) {
                    const std::size_t at = c * plane + y * layout.width + x;
                    const auto value = static_cast<double>(frame.values[at]);
                    if (frame.usable[at] != 0 &&
                        !(std::max(std::abs(value), 1.0) *
                              frame.weight[layout.channel_of(c, x, y)] * area <=
                          largest_sample)) {
                        frame.usable[at] = 0;
                        frame.values[at] = 0.0F;
                        ++local;
                    }
                }
            }
        }
        marked += local;
    });
    return marked.load();
}

/// Drops every sample of the frame that counts onto the grid. The output is cut into tiles of
/// tile_side pixels; each tile visits the frame's pixels that can reach it, row by row, and adds
/// what falls inside it, so every output pixel receives the drops in the same order however the
/// tiles are shared among the threads. Returns the samples whose centre lands on the grid.
std::uint64_t drop_frame(const PreparedFrame& frame, const FrameTransform& transform,
                         const detail::FrameToReference& to_reference, const DropGeometry& grid,
                         Accumulators& out, const ExecutionContext& context) {
    const FrameLayout& layout = frame.layout;
    const auto tiles_x = (static_cast<std::int64_t>(grid.width) + tile_side - 1) / tile_side;
    const auto tiles_y = (static_cast<std::int64_t>(grid.height) + tile_side - 1) / tile_side;
    const double half = grid.drop / 2.0;
    const double sigma = grid.drop / std::sqrt(12.0);
    // The circular drop's radius: a disc of the square drop's area.
    const double radius = grid.drop / std::sqrt(std::numbers::pi);
    // How far a drop reaches from its pixel's centre in frame pixels, plus the bending of a
    // distortion between the points of tile_preimage.
    double margin = 2.0 + half;
    if (transform.distortion) {
        margin += 2.0 * transform.distortion->largest;
    }
    const std::size_t plane = layout.width * layout.height;
    std::vector<std::uint64_t> landed(static_cast<std::size_t>(tiles_x * tiles_y), 0);
    detail::parallel_for(
        static_cast<std::size_t>(tiles_x * tiles_y), 1, context,
        [&](std::size_t begin, std::size_t end) {
            std::vector<std::array<double, 3>> gaussian_cells;
            // The planes of the sums and weights of each output channel, and its frame weight.
            std::vector<float*> sums_of;
            std::vector<float*> weights_of;
            for (std::size_t c = 0; c < grid.channels; ++c) {
                sums_of.push_back(out.sums.plane(c).data());
                weights_of.push_back(out.weights.plane(c).data());
            }
            const std::vector<double>& weights = frame.weight;
            for (std::size_t tile = begin; tile < end; ++tile) {
                const auto tx = static_cast<std::int64_t>(tile) % tiles_x;
                const auto ty = static_cast<std::int64_t>(tile) / tiles_x;
                const std::int64_t x0 = tx * tile_side;
                const std::int64_t y0 = ty * tile_side;
                const std::int64_t x1 =
                    std::min(x0 + tile_side, static_cast<std::int64_t>(grid.width));
                const std::int64_t y1 =
                    std::min(y0 + tile_side, static_cast<std::int64_t>(grid.height));
                const PixelBox box = tile_preimage(transform, grid, layout, x0, x1, y0, y1, margin);
                std::uint64_t count = 0;
                const auto deposit = [&](std::size_t c, std::int64_t x, std::int64_t y, double area,
                                         double value) {
                    const double w = area * weights[c];
                    const std::size_t index =
                        static_cast<std::size_t>(y) * grid.width + static_cast<std::size_t>(x);
                    sums_of[c][index] += static_cast<float>(w * value);
                    weights_of[c][index] += static_cast<float>(w);
                };
                for (std::int64_t j = box.y0; j < box.y1; ++j) {
                    for (std::int64_t i = box.x0; i < box.x1; ++i) {
                        const auto ui = static_cast<std::size_t>(i);
                        const auto uj = static_cast<std::size_t>(j);
                        const std::size_t at = uj * layout.width + ui;
                        // The channels whose sample counts.
                        bool any = false;
                        for (std::size_t c = 0; c < layout.channels; ++c) {
                            any = any || frame.usable[c * plane + at] != 0;
                        }
                        if (!any) {
                            continue;
                        }
                        const double cx = static_cast<double>(i) + 0.5;
                        const double cy = static_cast<double>(j) + 0.5;
                        const auto onto = [&](double x, double y) {
                            return output_point(to_reference, grid, x, y);
                        };
                        const detail::DropPoint centre = onto(cx, cy);
                        if (centre[0] >= static_cast<double>(x0) &&
                            centre[0] < static_cast<double>(x1) &&
                            centre[1] >= static_cast<double>(y0) &&
                            centre[1] < static_cast<double>(y1)) {
                            for (std::size_t c = 0; c < layout.channels; ++c) {
                                count += frame.usable[c * plane + at];
                            }
                        }
                        const auto each_channel = [&](auto&& body) {
                            for (std::size_t c = 0; c < layout.channels; ++c) {
                                if (frame.usable[c * plane + at] != 0) {
                                    body(layout.channel_of(c, ui, uj),
                                         static_cast<double>(frame.values[c * plane + at]));
                                }
                            }
                        };
                        switch (grid.kernel) {
                        case DrizzleKernel::point: {
                            // Inside the tile before it is made a whole number (a centre that
                            // is not finite is not).
                            if (centre[0] >= static_cast<double>(x0) &&
                                centre[0] < static_cast<double>(x1) &&
                                centre[1] >= static_cast<double>(y0) &&
                                centre[1] < static_cast<double>(y1)) {
                                const auto x = static_cast<std::int64_t>(std::floor(centre[0]));
                                const auto y = static_cast<std::int64_t>(std::floor(centre[1]));
                                each_channel([&](std::size_t c, double value) {
                                    deposit(c, x, y, 1.0, value);
                                });
                            }
                            break;
                        }
                        case DrizzleKernel::square: {
                            const detail::DropQuad quad{
                                onto(cx - half, cy - half), onto(cx + half, cy - half),
                                onto(cx + half, cy + half), onto(cx - half, cy + half)};
                            detail::for_each_overlap(
                                quad, x0, x1, y0, y1,
                                [&](std::int64_t x, std::int64_t y, double area) {
                                    each_channel([&](std::size_t c, double value) {
                                        deposit(c, x, y, area, value);
                                    });
                                });
                            break;
                        }
                        case DrizzleKernel::gaussian: {
                            // The local linear map from frame offsets to output offsets, from
                            // the images of the drop's corners.
                            const auto [ex_x, ex_y, ey_x, ey_y, det] =
                                gaussian_map(to_reference, grid, cx, cy);
                            if (!(std::abs(det) > 0.0) || !std::isfinite(det)) {
                                break;
                            }
                            const double area = std::abs(det) * grid.drop * grid.drop;
                            const double reach = gaussian_reach * sigma;
                            const double rx = reach * (std::abs(ex_x) + std::abs(ey_x));
                            const double ry = reach * (std::abs(ex_y) + std::abs(ey_y));
                            // A drop whose cells cannot be numbered (its centre or reach not
                            // finite, or beyond exact whole numbers) drops nothing.
                            if (!(std::abs(centre[0]) + rx < detail::exact_whole_limit) ||
                                !(std::abs(centre[1]) + ry < detail::exact_whole_limit)) {
                                break;
                            }
                            // Every cell of the drop, inside the tile or not, for the sum that
                            // scales the drop to its area.
                            gaussian_cells.clear();
                            double total = 0.0;
                            const auto gx0 = static_cast<std::int64_t>(std::floor(centre[0] - rx));
                            const auto gx1 = static_cast<std::int64_t>(std::floor(centre[0] + rx));
                            const auto gy0 = static_cast<std::int64_t>(std::floor(centre[1] - ry));
                            const auto gy1 = static_cast<std::int64_t>(std::floor(centre[1] + ry));
                            for (std::int64_t y = gy0; y <= gy1; ++y) {
                                for (std::int64_t x = gx0; x <= gx1; ++x) {
                                    const double ox = static_cast<double>(x) + 0.5 - centre[0];
                                    const double oy = static_cast<double>(y) + 0.5 - centre[1];
                                    // The offset in frame pixels.
                                    const double u = (ey_y * ox - ey_x * oy) / det;
                                    const double v = (-ex_y * ox + ex_x * oy) / det;
                                    const double r2 = (u * u + v * v) / (sigma * sigma);
                                    if (r2 > gaussian_reach * gaussian_reach) {
                                        continue;
                                    }
                                    const double g = std::exp(-r2 / 2.0);
                                    total += g;
                                    gaussian_cells.push_back(
                                        {static_cast<double>(x), static_cast<double>(y), g});
                                }
                            }
                            if (total <= 0.0) {
                                // No output centre within reach: the whole drop to the pixel
                                // that holds the centre.
                                gaussian_cells.assign(
                                    1, {std::floor(centre[0]), std::floor(centre[1]), 1.0});
                                total = 1.0;
                            }
                            for (const auto& cell : gaussian_cells) {
                                const auto x = static_cast<std::int64_t>(cell[0]);
                                const auto y = static_cast<std::int64_t>(cell[1]);
                                if (x < x0 || x >= x1 || y < y0 || y >= y1) {
                                    continue;
                                }
                                const double share = area * cell[2] / total;
                                each_channel([&](std::size_t c, double value) {
                                    deposit(c, x, y, share, value);
                                });
                            }
                            break;
                        }
                        case DrizzleKernel::circular: {
                            // The disc in frame offsets; each output pixel's square taken back
                            // into them by the local linear map, where the disc is a circle.
                            const auto [ex_x, ex_y, ey_x, ey_y, det] =
                                gaussian_map(to_reference, grid, cx, cy);
                            if (!(std::abs(det) > 0.0) || !std::isfinite(det)) {
                                break;
                            }
                            const double rx = radius * std::sqrt(ex_x * ex_x + ey_x * ey_x);
                            const double ry = radius * std::sqrt(ex_y * ex_y + ey_y * ey_y);
                            if (!(std::abs(centre[0]) + rx < detail::exact_whole_limit) ||
                                !(std::abs(centre[1]) + ry < detail::exact_whole_limit)) {
                                break;
                            }
                            const auto cx0 =
                                std::max(x0, static_cast<std::int64_t>(std::floor(centre[0] - rx)));
                            const auto cx1 = std::min(
                                x1 - 1, static_cast<std::int64_t>(std::floor(centre[0] + rx)));
                            const auto cy0 =
                                std::max(y0, static_cast<std::int64_t>(std::floor(centre[1] - ry)));
                            const auto cy1 = std::min(
                                y1 - 1, static_cast<std::int64_t>(std::floor(centre[1] + ry)));
                            const double scale = std::abs(det);
                            const auto back = [&](double ox, double oy) {
                                return detail::DropPoint{(ey_y * ox - ey_x * oy) / det,
                                                         (-ex_y * ox + ex_x * oy) / det};
                            };
                            for (std::int64_t y = cy0; y <= cy1; ++y) {
                                const double top = static_cast<double>(y) - centre[1];
                                for (std::int64_t x = cx0; x <= cx1; ++x) {
                                    const double left = static_cast<double>(x) - centre[0];
                                    const std::array<detail::DropPoint, 4> cell{
                                        back(left, top), back(left + 1.0, top),
                                        back(left + 1.0, top + 1.0), back(left, top + 1.0)};
                                    const double share = scale * detail::disc_polygon_overlap(
                                                                     radius, cell.data(), 4);
                                    if (share > 0.0) {
                                        each_channel([&](std::size_t c, double value) {
                                            deposit(c, x, y, share, value);
                                        });
                                    }
                                }
                            }
                            break;
                        }
                        }
                    }
                }
                landed[tile] = count;
            }
        });
    std::uint64_t total = 0;
    for (const std::uint64_t count : landed) {
        total += count;
    }
    return total;
}

/// Working memory of a frame read: the frame and the slices each thread reads it in. Made at the
/// first frame, at the size of a frame, and used again for the frames after it.
struct FrameMemory {
    PreparedFrame prepared;
    std::vector<std::vector<float>> slices;
};

/// Reads every row of a frame of the set into planes (every sample is written), a slice of rows
/// per thread.
void read_frame(const detail::FrameSet& set, std::size_t frame, Plane& values,
                std::vector<std::vector<float>>& slices, const ExecutionContext& context) {
    const std::size_t width = set.width();
    const std::size_t height = set.height();
    const std::size_t channels = set.channels();
    values.resize(width * height * channels);
    constexpr std::size_t rows_per_block = 64;
    slices.resize(
        std::max(slices.size(), detail::parallel_slot_count(height, rows_per_block, context)));
    detail::parallel_for_slots(
        height, rows_per_block, context,
        [&](std::size_t slot, std::size_t first, std::size_t last) {
            // Every sample is read into it.
            std::vector<float>& slice = slices[slot];
            slice.resize((last - first) * width * channels);
            set.read_rows(frame, first, last - first, slice);
            for (std::size_t c = 0; c < channels; ++c) {
                std::copy(
                    slice.begin() + static_cast<std::ptrdiff_t>(c * (last - first) * width),
                    slice.begin() + static_cast<std::ptrdiff_t>((c + 1) * (last - first) * width),
                    values.begin() + static_cast<std::ptrdiff_t>((c * height + first) * width));
            }
        });
}

/// The frame read, its samples marked and, with normalise, normalised for the output (else as
/// read), in the memory's prepared frame (every sample of its values and usable is written).
/// Normalised, a sample counts only where it stays within largest_sample, so that float holds
/// it, and so does its drop on one pixel with the frame's weight, for a drop of which one pixel
/// takes at most the whole (bound_gaussian_drops bounds a larger Gaussian drop).
void prepare_frame(const detail::FrameSet& set, std::size_t frame, const FrameLayout& layout,
                   const IntegratedFrame& statistics, const detail::SampleRange& range,
                   bool normalise, std::uint64_t& unusable, FrameMemory& memory,
                   const ExecutionContext& context) {
    PreparedFrame& prepared = memory.prepared;
    prepared.layout = layout;
    read_frame(set, frame, prepared.values, memory.slices, context);
    prepared.weight = statistics.weight;
    const std::size_t plane = layout.width * layout.height;
    prepared.usable.resize(plane * layout.channels);
    std::atomic<std::uint64_t> bad{0};
    detail::parallel_for(
        layout.height * layout.channels, 16, context, [&](std::size_t begin, std::size_t end) {
            std::uint64_t local = 0;
            for (std::size_t row = begin; row < end; ++row) {
                const std::size_t c = row / layout.height;
                const std::size_t y = row % layout.height;
                for (std::size_t x = 0; x < layout.width; ++x) {
                    const std::size_t at = c * plane + y * layout.width + x;
                    const auto value = static_cast<double>(prepared.values[at]);
                    const std::size_t k = layout.channel_of(c, x, y);
                    const double normalised = normalise ? (value - statistics.output_offset[k]) *
                                                                  statistics.output_scale[k] +
                                                              statistics.output_reference[k]
                                                        : value;
                    // What one drop adds to a pixel's sums: the sample and the weight.
                    const double weight = normalise ? statistics.weight[k] : 1.0;
                    if (!range.keeps(value) || !(std::abs(value) <= largest_sample) ||
                        !(std::abs(normalised) <= largest_sample) ||
                        !(std::max(std::abs(normalised), 1.0) * weight <= largest_sample)) {
                        prepared.usable[at] = 0;
                        prepared.values[at] = 0.0F;
                        ++local;
                        continue;
                    }
                    prepared.usable[at] = 1;
                    prepared.values[at] = static_cast<float>(normalised);
                }
            }
            bad += local;
        });
    unusable = bad.load();
}

/// The frames of a list prepared one after the other (prepare_frame, normalised for the output
/// with normalise), each read on a worker of the pool while the one before it is worked on: two
/// memories used in turn. Reading takes the context's threads and cancellation, but no progress,
/// since it runs on a worker.
class FrameReading {
  public:
    FrameReading(const detail::FrameSet& set, const std::vector<std::size_t>& frames,
                 const std::vector<FrameLayout>& layouts,
                 const std::vector<IntegratedFrame>& statistics, const detail::SampleRange& range,
                 bool normalise, ExecutionContext context)
        : set_(set), frames_(frames), layouts_(layouts), statistics_(statistics), range_(range),
          normalise_(normalise), context_(std::move(context)) {}
    ~FrameReading() = default;
    FrameReading(const FrameReading&) = delete;
    FrameReading& operator=(const FrameReading&) = delete;
    FrameReading(FrameReading&&) = delete;
    FrameReading& operator=(FrameReading&&) = delete;

    /// The frame at position n of the list, which follows the one asked for before (0 first),
    /// with the count of its samples that do not count; starts reading the frame after it. The
    /// frame stays until the next call.
    PreparedFrame& next(std::size_t n, std::uint64_t& unusable) {
        if (!task_) {
            start(n);
        }
        task_->wait();
        task_.reset();
        if (n + 1 < frames_.size()) {
            start(n + 1);
        }
        unusable = unusable_[n % 2];
        return memories_[n % 2].prepared;
    }

    /// Waits for a reading under way and releases the memories.
    void release() {
        task_.reset();
        memories_ = {};
    }

  private:
    void start(std::size_t n) {
        task_.emplace([this, n] {
            const std::size_t k = frames_[n];
            prepare_frame(set_, k, layouts_[k], statistics_[k], range_, normalise_,
                          unusable_[n % 2], memories_[n % 2], context_);
        });
    }

    const detail::FrameSet& set_;
    const std::vector<std::size_t>& frames_;
    const std::vector<FrameLayout>& layouts_;
    const std::vector<IntegratedFrame>& statistics_;
    const detail::SampleRange& range_;
    const bool normalise_;
    const ExecutionContext context_;
    std::array<FrameMemory, 2> memories_;
    std::array<std::uint64_t, 2> unusable_{};
    /// Declared last, so that it waits before the memories go.
    std::optional<detail::ParallelTask> task_;
};

/// The samples of a prepared frame as an image for the first result, those that do not count
/// NaN. A mosaic becomes three colour channels by bilinear filling in: a pixel keeps its own
/// sample for its colour and takes for the others the mean of the samples of that colour that
/// count among its eight neighbours; NaN where there are none.
Image first_pass_samples(const PreparedFrame& frame, const ExecutionContext& context) {
    const FrameLayout& layout = frame.layout;
    const std::size_t plane = layout.width * layout.height;
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    if (!layout.mosaic) {
        Image image = Image::uninitialized(layout.width, layout.height, layout.channels);
        detail::parallel_for(
            layout.height * layout.channels, 16, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t row = begin; row < end; ++row) {
                    const std::size_t c = row / layout.height;
                    const std::size_t first = (row % layout.height) * layout.width;
                    auto out = image.plane(c);
                    for (std::size_t i = first; i < first + layout.width; ++i) {
                        out[i] =
                            frame.usable[c * plane + i] != 0 ? frame.values[c * plane + i] : nan;
                    }
                }
            });
        return image;
    }
    Image image = Image::uninitialized(layout.width, layout.height, 3);
    const auto width = static_cast<std::int64_t>(layout.width);
    const auto height = static_cast<std::int64_t>(layout.height);
    detail::parallel_for(layout.height, 16, context, [&](std::size_t begin, std::size_t end) {
        for (auto y = static_cast<std::int64_t>(begin); y < static_cast<std::int64_t>(end); ++y) {
            for (std::int64_t x = 0; x < width; ++x) {
                std::array<double, 3> sums{};
                std::array<int, 3> counts{};
                for (std::int64_t ny = std::max<std::int64_t>(y - 1, 0);
                     ny <= std::min(y + 1, height - 1); ++ny) {
                    for (std::int64_t nx = std::max<std::int64_t>(x - 1, 0);
                         nx <= std::min(x + 1, width - 1); ++nx) {
                        const auto at = static_cast<std::size_t>(ny * width + nx);
                        if (frame.usable[at] == 0) {
                            continue;
                        }
                        const std::size_t c = layout.channel_of(0, static_cast<std::size_t>(nx),
                                                                static_cast<std::size_t>(ny));
                        sums[c] += frame.values[at];
                        ++counts[c];
                    }
                }
                const auto at = static_cast<std::size_t>(y * width + x);
                // A sample that counts stands for its own colour unchanged.
                if (frame.usable[at] != 0) {
                    const std::size_t own = layout.channel_of(0, static_cast<std::size_t>(x),
                                                              static_cast<std::size_t>(y));
                    sums[own] = frame.values[at];
                    counts[own] = 1;
                }
                for (std::size_t c = 0; c < 3; ++c) {
                    image.plane(c)[at] =
                        counts[c] > 0 ? static_cast<float>(sums[c] / counts[c]) : nan;
                }
            }
        }
    });
    return image;
}

/// The path set by use_blot_lanes, or -1 for the fastest.
std::atomic<int> blot_lanes_in_use{-1};

detail::BlotLanes fastest_blot_lanes() noexcept {
#if STARBENCH_BLOT_LANES2
    return detail::BlotLanes::lanes2;
#else
    return detail::BlotLanes::scalar;
#endif
}

} // namespace

bool detail::blot_lanes_available(BlotLanes path) noexcept {
    return path == BlotLanes::scalar || path == fastest_blot_lanes();
}

detail::BlotLanes detail::blot_lanes() noexcept {
    static const BlotLanes fastest = fastest_blot_lanes();
    const int set = blot_lanes_in_use.load();
    return set < 0 ? fastest : static_cast<BlotLanes>(set);
}

void detail::use_blot_lanes(BlotLanes path, bool fastest) noexcept {
    blot_lanes_in_use.store(fastest ? -1 : static_cast<int>(path));
}

void detail::judge_blots(BlotLanes path, const BlotSamples& samples) {
    BlotSamples head = samples;
    head.count = 0;
#if STARBENCH_BLOT_LANES2
    if (path == BlotLanes::lanes2) {
        head.count = samples.count - samples.count % 2;
        judge_blots_lanes2(head);
    }
#else
    static_cast<void>(path);
#endif
    for (std::size_t i = head.count; i < samples.count; ++i) {
        samples.decided[i] = 0;
    }
}

/// Compares every sample that counts with the first result at its point and marks the outliers
/// as not counting. Counts the samples rejected per output channel. The samples of the frame
/// are normalised for the output by statistics, and the first result is in the frames'
/// rejection normalisation, in which the samples are judged.
///
/// A sample is rejected where it differs from the first result F, read at its point with a Keys
/// cubic over the 4 x 4 nearest pixels, by more than sigma_low or sigma_high times its noise plus
/// rejection_tolerance times what F's shape there allows: the change of F across the pixel (the
/// largest minus the smallest of the central 2 x 2 pixels, of all 16 for a mosaic; what a shift
/// by a share of a pixel changes) plus its curvature, the Laplacian of F times an area. A frame
/// whose stars are wider or narrower by a variance dv than those of F differs from F by dv / 2
/// times the Laplacian (a Gaussian's change with its variance), and so does a frame that samples
/// an undersampled star at another offset of its pixels than the interpolation of F does, by a
/// share of a pixel's area. The area is therefore the larger of the square of the samples'
/// spacing (1, a mosaic 4) and the stars' variance (CurvatureScale), and the tolerance allows a
/// change of the variance of 2 x rejection_tolerance times it, 4 x for a mosaic (mosaic_slack). The
/// Laplacian is the sum of the second differences of F along each axis at the sample's point, less
/// what the noise of F gives by itself (laplacian_noise times a sample's noise over the root of the
/// number of samples F is made of there), so that the limits on the sky stay those of the noise,
/// and less what the sample makes of it by itself among those samples. That number is the fewest
/// samples that any pixel of F whose weight is not 0 kept (below), as the integration of F combined
/// only those.
///
/// The limits are never narrower than sigma_low or sigma_high times the spread the integration of
/// the first result let stand at the sample's point (kept_spread, integrate_frames_with_spread):
/// the standard deviation of the samples its rejection kept, read at the point as F is, less this
/// sample's own share of it (spread_without, with the sample standing for its frame's sample
/// there). That share is that of the sample's deviation from the mean the spread is about: F
/// plus the offset of that mean from F (KeptSpread::offset), read at the point as F is, since F
/// is that mean rounded to a float, or weighted, or a median. It is taken out with the number of
/// samples the spread was made from: the fewest that any pixel of F whose weight is not 0 kept,
/// so that where frames end (an edge of the registration, a hole, samples the integration
/// rejected) the share is not made smaller by samples that are not in the spread; with fewer
/// than three nothing is left to widen a limit, and nothing either where what is left is within
/// what the rounding of the spread and the offset to floats can make of it (spread_without): two
/// samples left that are equal leave no spread.
/// The count is not interpolated: a count read between pixels is no count of samples, and the
/// fewest makes the share no smaller than at any pixel the point reads. A sample whose frame's
/// sample there the integration rejected has its share taken out too, though it is not in that
/// spread: which frame a pixel's rejection took is not kept, and that only narrows the limits
/// of a sample the integration rejected. integrate_frames measures the
/// spread of every pixel from its samples, so where the frames fall into groups that differ by
/// more than their noise and the integration keeps both, as a glow that differs between the two
/// sides of a meridian flip, the drizzle keeps them too, where the noise alone would reject the
/// smaller group, or both. A lone outlier that the integration of few frames kept makes that
/// spread by itself and is judged against the noise; samples the integration rejected, trails
/// and hot pixels, are not in it.
void detail::reject_outliers(PreparedFrame& frame, Plane& excess,
                             const detail::FrameToReference& to_reference, const Image& first,
                             const KeptSpread& kept_spread, const IntegratedFrame& statistics,
                             const DrizzleOptions& options, const CurvatureScale& curvature_scale,
                             std::vector<std::uint64_t>& low, std::vector<std::uint64_t>& high,
                             const ExecutionContext& context) {
    const FrameLayout& layout = frame.layout;
    const IntegrationOptions& integration = options.integration;
    const std::size_t plane = layout.width * layout.height;
    const double curvature_area = std::max(layout.mosaic ? mosaic_sample_area : mono_sample_area,
                                           curvature_scale.star_variance);
    // The curvature the noise of the first result gives by itself, for one sample; the first
    // result of N samples has the root of N less (the N its integration kept, which may be fewer
    // than the frames: a frame's edge, a hole, a sample rejected).
    const double curvature_noise_unit =
        laplacian_noise * (layout.mosaic ? mosaic_noise_share : 1.0);
    // The first result holds the sample's own frame too: a sample that stands out by d from it
    // stands out by d N / (N - 1) from the other N - 1 samples kept and raises the first result
    // by d / (N - 1) at its place at most, a spike whose five-point Laplacian is 4 times that
    // (mono_own_curvature); in a mosaic the missing samples of its colour about it are filled
    // with a share of it, which leaves 3 times that for a green sample (its four neighbours a
    // quarter) and 2 for red and blue (a half; mosaic_own_curvature). The curvature a sample can
    // make by itself does not count for it.
    // The deviation of each sample as a share of its limit: above 1 (below -1) beyond the high
    // (low) limit; 0 where it is not compared (every sample is written).
    excess.resize(plane * layout.channels);
    const auto first_width = static_cast<std::int64_t>(first.width());
    const auto first_height = static_cast<std::int64_t>(first.height());
    // Samples of one channel whose taps all lie inside the first result go through their early
    // decision side by side (detail::judge_blots, the same bits); the others, and those it leaves
    // undecided, one after the other here.
    const detail::BlotLanes lanes =
        layout.channels == 1 ? detail::blot_lanes() : detail::BlotLanes::scalar;
    std::vector<detail::BlotChannel> blot_channels;
    for (std::size_t k = 0; k < first.channels(); ++k) {
        blot_channels.push_back({first.plane(k).data(), statistics.output_reference[k],
                                 statistics.output_scale[k], statistics.output_offset[k],
                                 statistics.rejection_offset[k], statistics.rejection_scale[k],
                                 statistics.rejection_reference[k],
                                 statistics.noise[k] * statistics.rejection_scale[k]});
    }
    detail::parallel_for(
        layout.height, 16, context.part(0.0, 0.8), [&](std::size_t begin, std::size_t end) {
            // A row's samples for judge_blots: where they lie, and what it found.
            std::vector<std::size_t> places;
            std::vector<std::size_t> corners;
            std::vector<double> txs;
            std::vector<double> tys;
            std::vector<float> values;
            std::vector<std::uint32_t> channels;
            std::vector<std::uint8_t> decided;
            std::vector<float> shares;
            // The sample at (x, y), in every channel.
            const auto judge = [&](std::size_t x, std::size_t y) {
                const detail::DropPoint point =
                    to_reference(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
                const double fx = point[0] - 0.5;
                const double fy = point[1] - 0.5;
                // A point that is not finite (a projective transformation sends the points of
                // its horizon to infinity) or that lies so far off that it reads no tap is not
                // compared; it is tested before it is made a whole number.
                if (!(std::abs(fx) < detail::exact_whole_limit) ||
                    !(std::abs(fy) < detail::exact_whole_limit)) {
                    for (std::size_t c = 0; c < layout.channels; ++c) {
                        excess[c * plane + y * layout.width + x] = 0.0F;
                    }
                    return;
                }
                const double floor_x = std::floor(fx);
                const double floor_y = std::floor(fy);
                const auto ix = static_cast<std::int64_t>(floor_x);
                const auto iy = static_cast<std::int64_t>(floor_y);
                const double tx = fx - floor_x;
                const double ty = fy - floor_y;
                // The kernel's weights along each axis, made at the first sample that is
                // compared: those of the taps at -1, 0, 1 and 2.
                std::array<double, 4> kx{};
                std::array<double, 4> ky{};
                bool weighed = false;
                for (std::size_t c = 0; c < layout.channels; ++c) {
                    const std::size_t at = c * plane + y * layout.width + x;
                    excess[at] = 0.0F;
                    if (frame.usable[at] == 0) {
                        continue;
                    }
                    if (!weighed) {
                        for (int d = -1; d < 3; ++d) {
                            kx[static_cast<std::size_t>(d + 1)] = keys(static_cast<double>(d) - tx);
                            ky[static_cast<std::size_t>(d + 1)] = keys(static_cast<double>(d) - ty);
                        }
                        weighed = true;
                    }
                    const std::size_t k = layout.channel_of(c, x, y);
                    const auto model = first.plane(k);
                    double sum = 0.0;
                    double weights = 0.0;
                    double reach = 0.0;
                    double lowest = std::numeric_limits<double>::infinity();
                    double highest = -lowest;
                    // All 16 taps, for the curvature.
                    std::array<double, 16> taps{};
                    std::size_t finite = 0;
                    // Every tap inside the first result needs no test of its place.
                    const bool inside =
                        ix >= 1 && iy >= 1 && ix + 2 < first_width && iy + 2 < first_height;
                    // The taps in the order dy, dx: whether one counts, and its place.
                    const auto counts = [&](int dy, int dx, std::size_t& tap) {
                        const std::int64_t sx = ix + dx;
                        const std::int64_t sy = iy + dy;
                        if (!inside &&
                            (sx < 0 || sy < 0 || sx >= first_width || sy >= first_height)) {
                            return false;
                        }
                        tap = static_cast<std::size_t>(sy * first_width + sx);
                        return std::isfinite(model[tap]);
                    };
                    const auto central = [&](std::size_t n) {
                        return layout.mosaic || ((n & 3U) - 1U < 2U && (n >> 2U) - 1U < 2U);
                    };
                    if (inside) {
                        // Where all 16 count, without a test for each: the same sums in the
                        // same order.
                        const std::size_t corner = static_cast<std::size_t>(iy - 1) *
                                                       static_cast<std::size_t>(first_width) +
                                                   static_cast<std::size_t>(ix - 1);
                        bool all = true;
                        for (std::size_t n = 0; n < taps.size(); ++n) {
                            taps[n] = static_cast<double>(
                                model[corner + (n >> 2U) * static_cast<std::size_t>(first_width) +
                                      (n & 3U)]);
                            all = all & std::isfinite(taps[n]);
                        }
                        if (all) {
                            for (std::size_t n = 0; n < taps.size(); ++n) {
                                const double w = kx[n & 3U] * ky[n >> 2U];
                                sum += w * taps[n];
                                weights += w;
                                reach += std::abs(w);
                                if (central(n)) {
                                    lowest = std::min(lowest, taps[n]);
                                    highest = std::max(highest, taps[n]);
                                }
                            }
                            finite = taps.size();
                        } else {
                            taps = {};
                        }
                    }
                    if (finite == 0) {
                        for (int dy = -1; dy < 3; ++dy) {
                            for (int dx = -1; dx < 3; ++dx) {
                                std::size_t tap = 0;
                                if (!counts(dy, dx, tap)) {
                                    continue;
                                }
                                const auto value = static_cast<double>(model[tap]);
                                const double w = kx[static_cast<std::size_t>(dx + 1)] *
                                                 ky[static_cast<std::size_t>(dy + 1)];
                                sum += w * value;
                                weights += w;
                                reach += std::abs(w);
                                const auto n = static_cast<std::size_t>((dy + 1) * 4 + dx + 1);
                                taps[n] = value;
                                ++finite;
                                if (central(n)) {
                                    lowest = std::min(lowest, value);
                                    highest = std::max(highest, value);
                                }
                            }
                        }
                    }
                    if (reach < least_blot_weight || weights < least_blot_weight ||
                        !std::isfinite(lowest)) {
                        continue;
                    }
                    const double expected = sum / weights;
                    // The sample as read, then normalised for the rejection; its noise in
                    // those units.
                    const double own =
                        (static_cast<double>(frame.values[at]) - statistics.output_reference[k]) /
                            statistics.output_scale[k] +
                        statistics.output_offset[k];
                    const double value =
                        (own - statistics.rejection_offset[k]) * statistics.rejection_scale[k] +
                        statistics.rejection_reference[k];
                    const double sigma = statistics.noise[k] * statistics.rejection_scale[k];
                    const double deviation = value - expected;
                    const double tolerance =
                        (layout.mosaic ? mosaic_slack : 1.0) * options.rejection_tolerance;
                    // The curvature and the spread only widen the limits: a sample within
                    // grow_share of the limits without them is within it with them, so
                    // that neither its verdict nor its neighbours' depend on them, and its
                    // share of those narrower limits serves.
                    {
                        const double narrowest =
                            deviation > 0.0
                                ? integration.sigma_high * sigma + tolerance * (highest - lowest)
                                : integration.sigma_low * sigma + tolerance * (highest - lowest);
                        if (narrowest > 0.0) {
                            const auto share = static_cast<float>(deviation / narrowest);
                            if (std::abs(share) <= static_cast<float>(grow_share)) {
                                const bool clipped =
                                    deviation > 0.0 ? integration.clip_high : integration.clip_low;
                                excess[at] = clipped ? share : 0.0F;
                                continue;
                            }
                        }
                    }
                    // The spread the first result's integration kept about the point and the
                    // offset of the mean it is about from the first result, read with the same
                    // weights, and the fewest samples a pixel that weighs in kept: the samples
                    // the first result there was made of. The largest magnitude of the
                    // offsets of those pixels bounds what their rounding to floats can do.
                    const auto spread = kept_spread.spread.plane(k);
                    const auto kept = kept_spread.kept_plane(k);
                    const auto offset = kept_spread.offset.plane(k);
                    double spread_sum = 0.0;
                    double offset_sum = 0.0;
                    double largest = 0.0;
                    std::uint16_t fewest = most_kept_samples;
                    for (int dy = -1; dy < 3; ++dy) {
                        for (int dx = -1; dx < 3; ++dx) {
                            std::size_t tap = 0;
                            if (counts(dy, dx, tap)) {
                                const double w = kx[static_cast<std::size_t>(dx + 1)] *
                                                 ky[static_cast<std::size_t>(dy + 1)];
                                spread_sum += w * static_cast<double>(spread[tap]);
                                offset_sum += w * static_cast<double>(offset[tap]);
                                if (w != 0.0) {
                                    fewest = std::min(fewest, kept[tap]);
                                    largest = std::max(largest,
                                                       std::abs(static_cast<double>(offset[tap])));
                                }
                            }
                        }
                    }
                    // The curvature: the second differences of the rows of taps read at
                    // the sample's height (and of the columns at its place along x), at the
                    // two taps about the point and interpolated linearly between them, less
                    // the noise's and the sample's own share, both of the fewest samples
                    // kept. Where a tap is missing (an edge, a hole), none is taken.
                    double curvature = 0.0;
                    if (finite == taps.size()) {
                        const double curvature_noise =
                            curvature_noise_unit /
                            std::sqrt(static_cast<double>(std::max<std::uint16_t>(fewest, 1)));
                        const double own_curvature =
                            (layout.mosaic ? mosaic_own_curvature[k] : mono_own_curvature) /
                            static_cast<double>(std::max<std::uint16_t>(fewest, 2) - 1);
                        std::array<double, 4> rows{};
                        std::array<double, 4> columns{};
                        for (std::size_t j = 0; j < 4; ++j) {
                            for (std::size_t i = 0; i < 4; ++i) {
                                rows[i] += ky[j] * taps[j * 4 + i];
                                columns[j] += kx[i] * taps[j * 4 + i];
                            }
                        }
                        const double along_x = (1.0 - tx) * (rows[0] - 2.0 * rows[1] + rows[2]) +
                                               tx * (rows[1] - 2.0 * rows[2] + rows[3]);
                        const double along_y =
                            (1.0 - ty) * (columns[0] - 2.0 * columns[1] + columns[2]) +
                            ty * (columns[1] - 2.0 * columns[2] + columns[3]);
                        curvature =
                            curvature_area *
                            std::max(0.0, std::abs(along_x + along_y) - curvature_noise * sigma -
                                              own_curvature * std::abs(deviation));
                    }
                    const double slack = tolerance * (highest - lowest + curvature);
                    // The spread without the share of it this sample would make by itself
                    // among the fewest samples kept, from its deviation from the mean the
                    // spread is about: the first result plus the offset, which holds what the
                    // first result's rounding to a float (or its weights, or its median) made
                    // of that mean. The offset was rounded to a float too: spread_without
                    // allows for that.
                    const double rounding = float_rounding * largest * reach / weights;
                    const double others =
                        spread_without(std::max(0.0, spread_sum / weights),
                                       deviation - offset_sum / weights, fewest, rounding);
                    if (deviation > 0.0) {
                        const double limit = std::max(integration.sigma_high * sigma + slack,
                                                      integration.sigma_high * others);
                        excess[at] = integration.clip_high && limit > 0.0
                                         ? static_cast<float>(deviation / limit)
                                         : 0.0F;
                    } else {
                        const double limit = std::max(integration.sigma_low * sigma + slack,
                                                      integration.sigma_low * others);
                        excess[at] = integration.clip_low && limit > 0.0
                                         ? static_cast<float>(deviation / limit)
                                         : 0.0F;
                    }
                }
            };
            for (std::size_t y = begin; y < end; ++y) {
                if (lanes == detail::BlotLanes::scalar) {
                    for (std::size_t x = 0; x < layout.width; ++x) {
                        judge(x, y);
                    }
                    continue;
                }
                places.clear();
                corners.clear();
                txs.clear();
                tys.clear();
                values.clear();
                channels.clear();
                for (std::size_t x = 0; x < layout.width; ++x) {
                    const std::size_t at = y * layout.width + x;
                    const detail::DropPoint point =
                        to_reference(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
                    const double fx = point[0] - 0.5;
                    const double fy = point[1] - 0.5;
                    // As judge finds them (floor_of is std::floor there).
                    if (frame.usable[at] == 0 || !(std::abs(fx) < detail::exact_whole_limit) ||
                        !(std::abs(fy) < detail::exact_whole_limit)) {
                        judge(x, y);
                        continue;
                    }
                    const double floor_x = detail::floor_of(fx);
                    const double floor_y = detail::floor_of(fy);
                    const auto ix = static_cast<std::int64_t>(floor_x);
                    const auto iy = static_cast<std::int64_t>(floor_y);
                    if (!(ix >= 1 && iy >= 1 && ix + 2 < first_width && iy + 2 < first_height)) {
                        judge(x, y);
                        continue;
                    }
                    places.push_back(x);
                    corners.push_back(static_cast<std::size_t>(iy - 1) *
                                          static_cast<std::size_t>(first_width) +
                                      static_cast<std::size_t>(ix - 1));
                    txs.push_back(fx - floor_x);
                    tys.push_back(fy - floor_y);
                    values.push_back(frame.values[at]);
                    channels.push_back(static_cast<std::uint32_t>(layout.channel_of(0, x, y)));
                }
                decided.assign(places.size(), 0);
                shares.resize(places.size());
                detail::BlotSamples blots{};
                blots.count = places.size();
                blots.corner = corners.data();
                blots.tx = txs.data();
                blots.ty = tys.data();
                blots.sample = values.data();
                blots.channel = channels.data();
                blots.channels = blot_channels.data();
                blots.width = static_cast<std::size_t>(first_width);
                blots.sigma_low = integration.sigma_low;
                blots.sigma_high = integration.sigma_high;
                blots.tolerance =
                    (layout.mosaic ? mosaic_slack : 1.0) * options.rejection_tolerance;
                blots.least_weight = least_blot_weight;
                blots.grow = static_cast<float>(grow_share);
                blots.clip_low = integration.clip_low;
                blots.clip_high = integration.clip_high;
                blots.mosaic = layout.mosaic;
                blots.decided = decided.data();
                blots.excess = shares.data();
                detail::judge_blots(lanes, blots);
                for (std::size_t n = 0; n < places.size(); ++n) {
                    if (decided[n] != 0) {
                        excess[y * layout.width + places[n]] = shares[n];
                    } else {
                        judge(places[n], y);
                    }
                }
            }
        });
    // The samples beyond their limits, and with grow_rejection their neighbours beyond half of
    // theirs on the same side, no longer count. The verdicts read only the excess, so each sample
    // is marked as its verdict is found.
    const auto width = static_cast<std::int64_t>(layout.width);
    const auto height = static_cast<std::int64_t>(layout.height);
    std::mutex counts_mutex;
    detail::parallel_for(
        layout.height * layout.channels, 16, context.part(0.8, 1.0),
        [&](std::size_t begin, std::size_t end) {
            std::vector<std::uint64_t> lows(low.size(), 0);
            std::vector<std::uint64_t> highs(high.size(), 0);
            for (std::size_t row = begin; row < end; ++row) {
                const std::size_t c = row / layout.height;
                const auto y = static_cast<std::int64_t>(row % layout.height);
                const float* e = excess.data() + c * plane;
                for (std::int64_t x = 0; x < width; ++x) {
                    const float own = e[y * width + x];
                    std::uint8_t verdict = own > 1.0F ? 2 : (own < -1.0F ? 1 : 0);
                    if (verdict == 0 && options.grow_rejection &&
                        std::abs(own) > static_cast<float>(grow_share)) {
                        for (std::int64_t ny = std::max<std::int64_t>(y - 1, 0);
                             ny <= std::min(y + 1, height - 1) && verdict == 0; ++ny) {
                            for (std::int64_t nx = std::max<std::int64_t>(x - 1, 0);
                                 nx <= std::min(x + 1, width - 1); ++nx) {
                                const float other = e[ny * width + nx];
                                if (own > 0.0F && other > 1.0F) {
                                    verdict = 2;
                                    break;
                                }
                                if (own < 0.0F && other < -1.0F) {
                                    verdict = 1;
                                    break;
                                }
                            }
                        }
                    }
                    if (verdict == 0) {
                        continue;
                    }
                    frame.usable[c * plane + static_cast<std::size_t>(y * width + x)] = 0;
                    const std::size_t k = layout.channel_of(c, static_cast<std::size_t>(x),
                                                            static_cast<std::size_t>(y));
                    ++(verdict == 2 ? highs : lows)[k];
                }
            }
            const std::scoped_lock lock(counts_mutex);
            for (std::size_t k = 0; k < low.size(); ++k) {
                low[k] += lows[k];
                high[k] += highs[k];
            }
        });
}

namespace {

/// The options of the first result's integration of the frames resampled onto the reference
/// grid and written to files (their paths, in the order of frames; reference_width x
/// reference_height pixels of channels channels): the rejection, its limits, the scale estimator,
/// the sensor and the memory of the options, without range rejection (the samples it leaves out
/// are NaN in the files), weights or reports. Each frame's rejection normalisation, measured on
/// the frame as read (frames, with the frame of reference at reference), a sample v becoming
/// (v - offset) x scale + reference, is handed to the integration in the form in which it takes
/// a normalisation of each frame: as local normalisation data k (v - C) + B with B the same
/// everywhere, for the rejection and the result. So the rejection judges the samples as
/// integrate_frames judges them in that normalisation, sensor noise clipping maps them back to
/// each frame's own units, and the first result is in the same units as the samples compared
/// with it. Without rejection normalisation the frames are integrated as they are.
IntegrationOptions first_pass_options(const IntegrationOptions& options,
                                      const std::vector<IntegratedFrame>& frames,
                                      std::size_t reference,
                                      const std::vector<std::filesystem::path>& files,
                                      std::size_t reference_width, std::size_t reference_height,
                                      std::size_t channels) {
    IntegrationOptions first = options;
    // Unweighted: the noise of a frame resampled by a fraction of a pixel is smoothed, so a
    // weight measured on it would follow its shift.
    first.weighting = IntegrationWeighting::none;
    first.minimum_weight = 0.0;
    first.reference_frame = reference;
    first.reference_highest_weight = false;
    first.range_low = false;
    first.range_high = false;
    first.rejection_maps = false;
    first.evaluate_noise = false;
    first.region.reset();
    first.crop_to_common_area = false;
    first.local_normalisation.clear();
    if (options.rejection_normalisation == IntegrationNormalisation::none) {
        first.output_normalisation = IntegrationNormalisation::none;
        return first;
    }
    first.rejection_normalisation = IntegrationNormalisation::local;
    first.output_normalisation = IntegrationNormalisation::local;
    first.local_fallback = false;
    for (std::size_t n = 0; n < frames.size(); ++n) {
        const IntegratedFrame& frame = frames[n];
        auto data = std::make_shared<LocalNormalisationData>();
        data->frame = detail::path_text(files[n].filename());
        data->width = reference_width;
        data->height = reference_height;
        data->channels = channels;
        data->reference = "the drizzle's reference frame";
        data->reference_identity = "drizzle";
        data->columns = 1;
        data->rows = 1;
        data->brightness = frame.rejection_scale;
        data->bias = frame.rejection_offset;
        data->stars.assign(channels, 0);
        for (std::size_t c = 0; c < channels; ++c) {
            data->offsets.push_back({frame.rejection_reference[c]});
        }
        first.local_normalisation.push_back(std::move(data));
    }
    return first;
}

/// Side of the blocks of the reference in which the sky every frame sees is found.
constexpr std::size_t common_block = 8;
/// The fewest samples per channel the common sky must give a frame; with fewer the frame's
/// statistics take all the samples of its rows.
constexpr std::size_t least_common_samples = 1000;

/// Blocks of common_block x common_block pixels of the reference (row by row, as many as
/// cover it) that every frame sees whole, a margin of the largest distortion and a pixel kept
/// from its edges; 1 for such a block.
std::vector<std::uint8_t> common_sky(const std::vector<FrameTransform>& transforms,
                                     const std::vector<FrameLayout>& layouts,
                                     std::size_t reference_width, std::size_t reference_height,
                                     std::size_t& columns) {
    columns = (reference_width + common_block - 1) / common_block;
    const std::size_t rows = (reference_height + common_block - 1) / common_block;
    std::vector<std::uint8_t> common(columns * rows, 1);
    for (std::size_t k = 0; k < transforms.size(); ++k) {
        FrameTransform matrix = transforms[k];
        const double margin = 1.0 + (matrix.distortion ? matrix.distortion->largest : 0.0);
        matrix.distortion.reset();
        const auto inside = [&](double x, double y) {
            const auto p = matrix.apply(x, y);
            return std::isfinite(p[0]) && std::isfinite(p[1]) && p[0] >= margin && p[1] >= margin &&
                   p[0] <= static_cast<double>(layouts[k].width) - margin &&
                   p[1] <= static_cast<double>(layouts[k].height) - margin;
        };
        for (std::size_t by = 0; by < rows; ++by) {
            for (std::size_t bx = 0; bx < columns; ++bx) {
                std::uint8_t& block = common[by * columns + bx];
                if (block == 0) {
                    continue;
                }
                const auto x0 = static_cast<double>(bx * common_block);
                const auto y0 = static_cast<double>(by * common_block);
                const double x1 =
                    static_cast<double>(std::min((bx + 1) * common_block, reference_width));
                const double y1 =
                    static_cast<double>(std::min((by + 1) * common_block, reference_height));
                if (!inside(x0, y0) || !inside(x1, y0) || !inside(x0, y1) || !inside(x1, y1)) {
                    block = 0;
                }
            }
        }
    }
    return common;
}

/// The location and scale of every channel (every colour of a mosaic) of every frame, as
/// integrate_frames measures them (detail::integration_frame_statistics: the scale without the
/// frame's smooth background), from the samples of its statistics rows whose centre shows sky
/// that every frame sees. integrate_frames measures registered frames, which all show the same
/// sky; frames as they were taken show it shifted and turned, and their statistics would follow
/// what enters and leaves the field. If the common sky gives any frame fewer than
/// least_common_samples samples in a channel, every frame is measured on all the samples of its
/// rows, as integrate_frames measures it.
void measure_common_sky(const detail::FrameSet& set, const std::vector<FrameLayout>& layouts,
                        const std::vector<FrameTransform>& transforms, std::size_t reference_width,
                        std::size_t reference_height, std::size_t channels,
                        const detail::SampleRange& range, ScaleEstimator estimator,
                        std::size_t memory_budget, std::vector<IntegratedFrame>& results,
                        const ExecutionContext& context) {
    std::size_t columns = 0;
    const std::vector<std::uint8_t> common =
        common_sky(transforms, layouts, reference_width, reference_height, columns);
    const std::size_t width = set.width();
    const std::size_t height = set.height();
    const std::size_t file_channels = set.channels();
    std::vector<std::size_t> rows = detail::integration_statistics_rows(width, height);
    if (std::any_of(layouts.begin(), layouts.end(),
                    [](const FrameLayout& l) { return l.mosaic; })) {
        // A mosaic has two of its colours on the even rows and two on the odd ones, and evenly
        // spaced rows can all be of one kind: the rows are taken in pairs of a cell's two.
        std::vector<std::size_t> pairs;
        for (std::size_t k = 0; k < rows.size(); k += 2) {
            const std::size_t even = rows[k] - rows[k] % 2;
            if (pairs.empty() || pairs.back() < even) {
                pairs.push_back(even);
                if (even + 1 < height) {
                    pairs.push_back(even + 1);
                }
            }
        }
        rows = std::move(pairs);
    }
    const std::size_t samples = rows.size() * width;
    // Per sample of the statistics rows of a frame (row k of rows at k x width): 1 where its
    // centre shows the common sky.
    const auto mark_common = [&](std::size_t frame, std::vector<std::uint8_t>& seen) {
        FrameTransform matrix = transforms[frame];
        matrix.distortion.reset();
        const detail::FrameToReference to_reference(matrix, width, height, {});
        seen.resize(samples);
        for (std::size_t k = 0; k < rows.size(); ++k) {
            for (std::size_t x = 0; x < width; ++x) {
                const detail::DropPoint point =
                    to_reference(static_cast<double>(x) + 0.5, static_cast<double>(rows[k]) + 0.5);
                bool inside = false;
                if (point[0] >= 0.0 && point[1] >= 0.0 &&
                    point[0] < static_cast<double>(reference_width) &&
                    point[1] < static_cast<double>(reference_height)) {
                    const auto bx = static_cast<std::size_t>(point[0]) / common_block;
                    const auto by = static_cast<std::size_t>(point[1]) / common_block;
                    inside = common[by * columns + bx] != 0;
                }
                seen[k * width + x] = inside ? 1 : 0;
            }
        }
    };
    // Whether the common sky gives every frame enough samples in every channel: a question of
    // the geometry alone, answered before a sample is read.
    std::vector<std::uint8_t> enough(set.count(), 1);
    detail::parallel_for(set.count(), 1, quiet_context(context),
                         [&](std::size_t begin, std::size_t end) {
                             std::vector<std::uint8_t> seen;
                             for (std::size_t frame = begin; frame < end; ++frame) {
                                 mark_common(frame, seen);
                                 std::vector<std::size_t> counts(channels, 0);
                                 for (std::size_t k = 0; k < rows.size(); ++k) {
                                     for (std::size_t x = 0; x < width; ++x) {
                                         if (seen[k * width + x] == 0) {
                                             continue;
                                         }
                                         for (std::size_t fc = 0; fc < file_channels; ++fc) {
                                             ++counts[layouts[frame].channel_of(fc, x, rows[k])];
                                         }
                                     }
                                 }
                                 for (const std::size_t count : counts) {
                                     if (count < least_common_samples) {
                                         enough[frame] = 0;
                                     }
                                 }
                             }
                         });
    const bool every = std::find(enough.begin(), enough.end(), 0) == enough.end();
    // Frames measured at once, as many as the threads and the memory budget allow (the rows
    // read, the plane of one channel, the marks, and two lists of doubles for the statistics),
    // and the threads that work on each.
    const std::size_t per_frame =
        samples * ((file_channels + 1) * sizeof(float) + 1 + 2 * sizeof(double));
    const unsigned threads = std::max(context.thread_count(), 1U);
    const auto at_once = static_cast<unsigned>(std::clamp<std::size_t>(
        std::min(memory_budget / std::max<std::size_t>(per_frame, 1), set.count()), 1, threads));
    ExecutionContext outer = context;
    outer.thread_limit = at_once;
    ExecutionContext inner = quiet_context(context);
    inner.thread_limit = std::max(threads / at_once, 1U);
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    detail::parallel_for(set.count(), 1, outer, [&](std::size_t begin, std::size_t end) {
        // The rows read, channel after channel (channel c of row k at (c x rows + k) x width).
        std::vector<float> read(samples * file_channels);
        std::vector<float> row(width * file_channels);
        std::vector<float> plane;
        std::vector<std::uint8_t> seen;
        std::vector<double> values;
        std::vector<double> deviations;
        for (std::size_t frame = begin; frame < end; ++frame) {
            for (std::size_t k = 0; k < rows.size(); ++k) {
                set.read_rows(frame, rows[k], 1, row);
                for (std::size_t fc = 0; fc < file_channels; ++fc) {
                    std::copy_n(row.begin() + static_cast<std::ptrdiff_t>(fc * width), width,
                                read.begin() +
                                    static_cast<std::ptrdiff_t>((fc * rows.size() + k) * width));
                }
            }
            if (every) {
                mark_common(frame, seen);
            }
            const FrameLayout& layout = layouts[frame];
            for (std::size_t c = 0; c < channels; ++c) {
                // The samples of the channel (of the colour), NaN for those of other colours and,
                // with the common sky, those outside it; the rows of a channel of a frame that is
                // no mosaic as they are, without the common sky.
                std::span<const float> measured;
                if (!layout.mosaic && !every) {
                    measured = std::span<const float>(read).subspan(c * samples, samples);
                } else {
                    plane.resize(samples);
                    for (std::size_t k = 0; k < rows.size(); ++k) {
                        for (std::size_t x = 0; x < width; ++x) {
                            const std::size_t at = k * width + x;
                            const std::size_t fc = layout.mosaic ? 0 : c;
                            const bool kept =
                                layout.channel_of(fc, x, rows[k]) == c && (!every || seen[at] != 0);
                            plane[at] = kept ? read[fc * samples + at] : nan;
                        }
                    }
                    measured = plane;
                }
                std::tie(results[frame].location[c], results[frame].scale[c]) =
                    detail::integration_frame_statistics(measured, rows, width, height, range,
                                                         estimator, values, deviations, inner);
            }
        }
    });
}

/// The noise of the colours of mosaic frames: integrate_frames' estimate on the band of rows in
/// the middle, on the plane of one place of each colour (the first green place for green).
void measure_mosaic_noise(const detail::FrameSet& set, const std::vector<FrameLayout>& layouts,
                          const std::vector<std::size_t>& which, const detail::SampleRange& range,
                          std::vector<IntegratedFrame>& results, const ExecutionContext& context) {
    const std::size_t width = set.width();
    const auto [first_row, rows] = detail::integration_noise_band(width, set.height());
    std::vector<float> band(rows * width);
    for (std::size_t n = 0; n < which.size(); ++n) {
        const std::size_t frame = which[n];
        const auto part =
            context.part(static_cast<double>(n) / static_cast<double>(which.size()),
                         static_cast<double>(n + 1) / static_cast<double>(which.size()));
        set.read_rows(frame, first_row, rows, band);
        for (std::size_t c = 0; c < 3; ++c) {
            std::size_t place = 0;
            while (layouts[frame].place_channel[place] != c) {
                ++place;
            }
            const std::size_t px = place % 2;
            const std::size_t py = place / 2;
            const std::size_t start_y = (first_row % 2 == py) ? 0 : 1;
            const std::size_t sub_width = (width - px + 1) / 2;
            const std::size_t sub_height = rows > start_y ? (rows - start_y + 1) / 2 : 0;
            std::vector<float> sub(sub_width * sub_height);
            for (std::size_t sy = 0; sy < sub_height; ++sy) {
                const float* source = band.data() + (start_y + 2 * sy) * width;
                for (std::size_t sx = 0; sx < sub_width; ++sx) {
                    sub[sy * sub_width + sx] = source[px + 2 * sx];
                }
            }
            results[frame].noise[c] =
                sub.empty() ? 0.0
                            : detail::integration_plane_noise(sub, sub_width, sub_height, range,
                                                              part.part(0.0, 1.0));
        }
        results[frame].noise_source = NoiseSource::measured;
    }
}

/// The value at position count / 2 of the positive weights in ascending order (count of them),
/// as std::nth_element finds it; 0 without any. Positive floats order as their bits do, so the
/// upper half of the value's bits is found from the counts of the upper halves of all positive
/// weights, and the lower half from those of the weights that share the upper half: two passes
/// that every thread takes part in.
double middle_positive(std::span<const float> weights, std::size_t count,
                       const ExecutionContext& context) {
    if (count == 0) {
        return 0.0;
    }
    constexpr std::size_t bins = std::size_t{1} << 16U;
    constexpr std::size_t block = std::size_t{1} << 18U;
    const std::size_t slots = detail::parallel_slot_count(weights.size(), block, context);
    std::vector<std::uint64_t> counts(slots * bins);
    std::uint64_t rank = count / 2;
    std::uint32_t upper = 0;
    for (const bool lower_half : {false, true}) {
        std::fill(counts.begin(), counts.end(), 0);
        detail::parallel_for_slots(weights.size(), block, context,
                                   [&](std::size_t slot, std::size_t begin, std::size_t end) {
                                       std::uint64_t* own = counts.data() + slot * bins;
                                       for (std::size_t i = begin; i < end; ++i) {
                                           if (!(weights[i] > 0.0F)) {
                                               continue;
                                           }
                                           const auto bits =
                                               std::bit_cast<std::uint32_t>(weights[i]);
                                           if (!lower_half) {
                                               ++own[bits >> 16U];
                                           } else if ((bits >> 16U) == upper) {
                                               ++own[bits & 0xFFFFU];
                                           }
                                       }
                                   });
        std::uint32_t found = 0;
        for (std::size_t bin = 0; bin < bins; ++bin) {
            std::uint64_t in_bin = 0;
            for (std::size_t slot = 0; slot < slots; ++slot) {
                in_bin += counts[slot * bins + bin];
            }
            if (rank < in_bin) {
                found = static_cast<std::uint32_t>(bin);
                break;
            }
            rank -= in_bin;
        }
        if (!lower_half) {
            upper = found;
        } else {
            return static_cast<double>(std::bit_cast<float>((upper << 16U) | found));
        }
    }
    return 0.0;
}

void check_options(const DrizzleOptions& options) {
    if (!std::isfinite(options.scale) || options.scale < least_drizzle_scale ||
        options.scale > largest_drizzle_scale) {
        throw ParameterError("scale", detail::number_text(options.scale) + " is not from " +
                                          detail::number_text(least_drizzle_scale) + " to " +
                                          detail::number_text(largest_drizzle_scale));
    }
    if (!std::isfinite(options.drop_shrink) || !(options.drop_shrink > 0.0) ||
        options.drop_shrink > 1.0) {
        throw ParameterError("drop_shrink", detail::number_text(options.drop_shrink) +
                                                " is not above 0 and at most 1");
    }
    if (!std::isfinite(options.rejection_tolerance) || options.rejection_tolerance < 0.0) {
        throw ParameterError("rejection_tolerance",
                             detail::number_text(options.rejection_tolerance) +
                                 " is not 0 or more");
    }
    if (options.integration.combination != IntegrationCombination::average) {
        throw ParameterError("combination",
                             "a drizzle integration is a weighted average; " +
                                 std::string(identifier(options.integration.combination)) +
                                 " does not apply");
    }
    if (options.integration.region) {
        throw ParameterError("region", "a drizzle integration covers the whole reference");
    }
}

std::size_t output_side(std::size_t side, double scale) {
    return std::max<std::size_t>(
        1, static_cast<std::size_t>(std::llround(static_cast<double>(side) * scale)));
}

/// HISTORY entries of the result.
std::vector<std::string> history(const DrizzleReport& report, std::size_t left_out) {
    const DrizzleOptions& options = report.options;
    std::vector<std::string> entries;
    entries.push_back("Starbench drizzle_frames: " + std::string(identifier(options.kernel)) +
                      " drizzle of " + std::to_string(report.included) + " frames, scale " +
                      detail::number_text(options.scale) + ", drop shrink " +
                      detail::number_text(options.drop_shrink));
    if (left_out > 0) {
        entries.push_back(std::to_string(left_out) + " frames of the record left out");
    }
    entries.push_back("reference frame " +
                      detail::path_text(report.frames[report.reference].recorded.filename()));
    if (report.colour_mosaic) {
        entries.push_back("drizzled from the colour mosaics, each sample into its filter's "
                          "channel");
    }
    IntegrationOptions method = options.integration;
    // Without a first pass no gain was read from the frames.
    method.sensor_gain_from_header = method.sensor_gain_from_header && report.first_pass;
    for (std::string& entry : detail::integration_method_history(method)) {
        if (entry.rfind("rejection ", 0) == 0 && report.first_pass) {
            entry += "; samples compared with the first result mapped back, tolerance " +
                     detail::number_text(options.rejection_tolerance) +
                     (std::isfinite(report.rejection_fwhm)
                          ? ", curvature scaled to stars of FWHM " +
                                detail::number_text(report.rejection_fwhm) + " px"
                          : std::string()) +
                     (options.grow_rejection ? ", grown to neighbours" : "") +
                     ", limits at least those of the spread its integration kept";
        } else if (entry.rfind("rejection ", 0) == 0 &&
                   options.integration.rejection != IntegrationRejection::none) {
            entry += " (not applied: fewer than " + std::to_string(least_frames_for_rejection) +
                     " frames)";
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

} // namespace

std::string_view identifier(DrizzleKernel kernel) noexcept {
    for (const NamedKernel& entry : kernels) {
        if (entry.value == kernel) {
            return entry.identifier;
        }
    }
    return "unknown";
}

std::optional<DrizzleKernel> drizzle_kernel_from(std::string_view text) {
    for (const NamedKernel& entry : kernels) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

std::vector<std::string_view> drizzle_kernel_identifiers() {
    std::vector<std::string_view> names;
    for (const NamedKernel& entry : kernels) {
        names.push_back(entry.identifier);
    }
    return names;
}

std::vector<Credit> drizzle_credits() {
    return {detail::seti_astro_suite_pro_credit(
                CreditKind::idea, "Stacking Suite",
                "area a share of the frames covers, as the largest rectangle of a count per pixel, "
                "and of the drizzled result cropped to it"),
            detail::seti_astro_suite_pro_credit(
                CreditKind::idea, "Stacking Suite",
                "ordinary integration run first for the rejection and each raw frame's own colour "
                "pattern")};
}

std::size_t drizzle_memory(std::size_t reference_width, std::size_t reference_height,
                           std::size_t frame_width, std::size_t frame_height,
                           std::size_t frame_channels, bool mosaic, const DrizzleOptions& options) {
    const std::size_t channels = mosaic ? 3 : frame_channels;
    const std::size_t out = output_side(reference_width, options.scale) *
                            output_side(reference_height, options.scale) * channels;
    const std::size_t reference = reference_width * reference_height * channels;
    const std::size_t frame = frame_width * frame_height * frame_channels;
    // The sums and weights of the output (whose storage becomes the result and the weight map,
    // drizzle_frames allocating neither beside them); the first
    // result with the spread of its kept samples, their number and their mean's offset and,
    // while it is made, a frame
    // resampled onto the reference grid and the one before it being written; two frames read
    // with their masks (one worked on, the next being read) and the deviations of the samples.
    const bool rejection = options.integration.rejection != IntegrationRejection::none;
    return out * 2 * sizeof(float) +
           (rejection ? reference * (5 * sizeof(float) + sizeof(std::uint16_t)) : 0) +
           frame * (3 * sizeof(float) + 2);
}

std::filesystem::path find_recorded_frame(const std::filesystem::path& recorded,
                                          const std::filesystem::path& folder) {
    std::error_code error;
    if (recorded.empty()) {
        return {};
    }
    if (std::filesystem::is_regular_file(recorded, error)) {
        return recorded;
    }
    if (recorded.is_relative() && !folder.empty()) {
        const std::filesystem::path beside = folder / recorded;
        if (std::filesystem::is_regular_file(beside, error)) {
            return beside;
        }
    }
    return {};
}

Drizzle drizzle_frames(const std::filesystem::path& record_file, const DrizzleOptions& options,
                       const ExecutionContext& context) {
    const RegistrationRecord record = read_registration_record(record_file);
    return drizzle_frames(record, record_file.parent_path(), options, context);
}

Drizzle drizzle_frames(const RegistrationRecord& record, const std::filesystem::path& record_folder,
                       const DrizzleOptions& options, const ExecutionContext& context) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    check_options(options);
    if (record.frames.empty()) {
        throw ProcessError("the registration record names no frames");
    }
    if (record.reference_width == 0 || record.reference_height == 0) {
        throw ProcessError("the registration record gives no size of its reference");
    }

    Drizzle drizzle;
    DrizzleReport& report = drizzle.report;
    const auto& io = options.integration.io;
    report.options = options;
    report.options.integration.io = {};
    report.reference_path = record.reference;
    report.reference_image = record.reference_image;
    report.reference_width = record.reference_width;
    report.reference_height = record.reference_height;
    report.frames.resize(record.frames.size());

    // The frames that can be drizzled: registered, present, readable and of the size the record
    // gives; then of the reference's kind.
    struct Usable {
        std::size_t index = 0;
        ImageFileInfo info;
        FrameLayout layout;
    };
    std::vector<Usable> usable;
    for (std::size_t i = 0; i < record.frames.size(); ++i) {
        const RecordedFrame& recorded = record.frames[i];
        DrizzledFrame& frame = report.frames[i];
        frame.recorded = recorded.input;
        frame.is_reference = recorded.is_reference;
        if (recorded.status != RegisteredFrame::Status::registered) {
            frame.reason = std::string("the record marks it as ") + status_words(recorded.status) +
                           (recorded.error.empty() ? std::string() : " (" + recorded.error + ")");
            continue;
        }
        frame.path = io.images.contains(recorded.input)
                         ? recorded.input
                         : find_recorded_frame(recorded.input, record_folder);
        if (frame.path.empty()) {
            frame.reason = "the file is not there";
            continue;
        }
        Usable candidate;
        candidate.index = i;
        try {
            candidate.info = io.inspect(frame.path);
        } catch (const ImageIoError& error) {
            frame.reason = error.what();
            continue;
        }
        const ImageFileInfo& info = candidate.info;
        if (recorded.width != 0 &&
            (info.width != recorded.width || info.height != recorded.height)) {
            frame.reason = "the file has " + std::to_string(info.width) + " x " +
                           std::to_string(info.height) + " pixels, the record says " +
                           std::to_string(recorded.width) + " x " + std::to_string(recorded.height);
            continue;
        }
        FrameLayout& layout = candidate.layout;
        layout.width = info.width;
        layout.height = info.height;
        layout.channels = info.channels;
        if (info.channels == 1) {
            const CfaReading cfa =
                read_cfa_pattern(info.metadata, info.channels, info.height, &info);
            if (cfa.unrecognised) {
                frame.reason = "its colour filter array is not a Bayer pattern of 2 x 2 pixels, "
                               "which drizzle cannot sort into colours";
                continue;
            }
            if (cfa.pattern) {
                layout.mosaic = true;
                for (std::size_t place = 0; place < 4; ++place) {
                    layout.place_channel[place] = cfa.pattern->colour_index(place);
                }
                frame.mosaic = true;
                frame.pattern = cfa.pattern->text();
            }
        }
        usable.push_back(std::move(candidate));
    }
    if (usable.empty()) {
        std::string reasons;
        for (const DrizzledFrame& frame : report.frames) {
            reasons += "; " + detail::path_text(frame.recorded) + ": " + frame.reason;
        }
        throw ProcessError("no frame of the registration record can be drizzled" + reasons);
    }
    // The kind and size of the reference frame, or of the first frame that can be used.
    std::size_t model = 0;
    for (std::size_t k = 0; k < usable.size(); ++k) {
        if (report.frames[usable[k].index].is_reference) {
            model = k;
            break;
        }
    }
    const FrameLayout kind = usable[model].layout;
    {
        std::vector<Usable> fitting;
        for (Usable& candidate : usable) {
            DrizzledFrame& frame = report.frames[candidate.index];
            const FrameLayout& layout = candidate.layout;
            if (layout.width != kind.width || layout.height != kind.height) {
                frame.reason = "it has " + std::to_string(layout.width) + " x " +
                               std::to_string(layout.height) + " pixels, the frame " +
                               detail::path_text(report.frames[usable[model].index].recorded) +
                               " " + std::to_string(kind.width) + " x " +
                               std::to_string(kind.height);
            } else if (layout.mosaic != kind.mosaic) {
                frame.reason = layout.mosaic ? "it is a colour mosaic, the other frames are not"
                                             : "it is no colour mosaic, the other frames are";
            } else if (layout.channels != kind.channels) {
                frame.reason = "it has " + std::to_string(layout.channels) +
                               " channels, the other frames " + std::to_string(kind.channels);
            } else {
                fitting.push_back(std::move(candidate));
            }
        }
        usable = std::move(fitting);
    }
    for (const Usable& candidate : usable) {
        try {
            const detail::FrameToReference check(record.frames[candidate.index].transform,
                                                 candidate.layout.width, candidate.layout.height,
                                                 ExecutionContext{});
        } catch (const ProcessError& error) {
            report.frames[candidate.index].reason = error.what();
        }
    }
    std::erase_if(usable, [&](const Usable& candidate) {
        return !report.frames[candidate.index].reason.empty();
    });
    if (usable.empty()) {
        throw ProcessError("no frame of the registration record can be drizzled");
    }

    const bool mosaic = kind.mosaic;
    const std::size_t channels = mosaic ? 3 : kind.channels;
    const bool formula_psf = options.integration.weighting == IntegrationWeighting::formula &&
                             WeightFormula(options.integration.weight_formula).needs_psf();
    const bool weights_need_psf =
        formula_psf || detail::integration_weights_need_psf_signal(options.integration.weighting);
    if (mosaic && weights_need_psf) {
        throw ProcessError("the PSF signal weights need mono or debayered frames, not colour "
                           "filter array mosaics");
    }
    report.colour_mosaic = mosaic;
    report.channels = channels;
    report.width = output_side(record.reference_width, options.scale);
    report.height = output_side(record.reference_height, options.scale);

    std::vector<std::filesystem::path> paths;
    std::vector<FrameLayout> layouts;
    std::size_t reference_position = 0;
    bool reference_usable = false;
    for (std::size_t k = 0; k < usable.size(); ++k) {
        paths.push_back(report.frames[usable[k].index].path);
        layouts.push_back(usable[k].layout);
        if (report.frames[usable[k].index].is_reference) {
            reference_position = k;
            reference_usable = true;
        }
    }
    detail::FrameSet set(paths, io);
    const std::size_t count = set.count();
    IntegrationOptions weighing_options = options.integration;
    weighing_options.reference_frame = reference_position;
    detail::check_integration_options(weighing_options, count, set.width(), set.height());
    for (const IntegrationNormalisation normalisation :
         {options.integration.output_normalisation, options.integration.rejection_normalisation}) {
        if (normalisation == IntegrationNormalisation::local) {
            throw ParameterError("normalisation", "drizzle integration takes no local "
                                                  "normalisation; choose a global one");
        }
    }
    if (!options.integration.local_normalisation.empty()) {
        throw ParameterError("local_normalisation", "drizzle integration takes no local "
                                                    "normalisation data");
    }
    if (options.integration.large_scale_low || options.integration.large_scale_high) {
        throw ParameterError("large_scale", "drizzle integration takes no large-scale "
                                            "rejection");
    }
    const detail::SampleRange range = detail::sample_range(options.integration);
    // The frames' statistics leave out what the drops leave out as read: samples beyond
    // largest_sample too.
    detail::SampleRange measured_range = range;
    const double below = std::nextafter(-largest_sample, -std::numeric_limits<double>::infinity());
    const double above = std::nextafter(largest_sample, std::numeric_limits<double>::infinity());
    measured_range.low_limit = range.low ? std::max(range.low_limit, below) : below;
    measured_range.high_limit = range.high ? std::min(range.high_limit, above) : above;
    measured_range.low = true;
    measured_range.high = true;

    // Progress: decoding (if any frame needs it), statistics, noise, the first result, the frames
    // dropped, the result.
    bool rejection = options.integration.rejection != IntegrationRejection::none &&
                     count >= least_frames_for_rejection;
    const double decoding_end = set.rows_read_directly() ? 0.0 : 0.1;
    const double statistics_end = decoding_end + 0.04;
    const double noise_end = decoding_end + 0.08;
    const double first_end = rejection ? 0.4 : noise_end;
    const double drop_end = 0.98;

    std::vector<IntegratedFrame> statistics(count);
    for (std::size_t k = 0; k < count; ++k) {
        IntegratedFrame& s = statistics[k];
        s.path = paths[k];
        s.location.assign(channels, 0.0);
        s.scale.assign(channels, 0.0);
        s.noise.assign(channels, std::numeric_limits<double>::quiet_NaN());
        s.weight.assign(channels, 1.0);
    }
    std::vector<FrameTransform> transforms;
    for (std::size_t k = 0; k < count; ++k) {
        transforms.push_back(record.frames[usable[k].index].transform);
    }
    // The passes read each frame in many parts: one that can only be decoded whole is decoded once.
    set.decode_indirect_frames(options.integration.temporary_directory,
                               options.integration.memory_budget, context.part(0.0, decoding_end));
    measure_common_sky(set, layouts, transforms, record.reference_width, record.reference_height,
                       channels, measured_range, options.integration.scale_estimator,
                       options.integration.memory_budget, statistics,
                       context.part(decoding_end, statistics_end));
    if (!mosaic) {
        for (std::size_t k = 0; k < count; ++k) {
            const ImageMetadata& metadata = set.reader(k).info().metadata;
            std::vector<double> noise;
            for (std::size_t c = 0; c < channels; ++c) {
                if (const auto value = detail::integration_noise_keyword(metadata, c)) {
                    noise.push_back(*value);
                }
            }
            if (noise.size() == channels) {
                statistics[k].noise = std::move(noise);
                statistics[k].noise_source = NoiseSource::keyword;
            }
        }
    }
    // The noise, then the PSF signal, each in its half of their share of the progress.
    const double noise_middle = 0.5 * (statistics_end + noise_end);
    const bool weights_need_noise =
        formula_psf || detail::integration_weights_need_noise(options.integration.weighting);
    if (weights_need_noise || rejection) {
        std::vector<std::size_t> which;
        for (std::size_t k = 0; k < count; ++k) {
            if (statistics[k].noise_source == NoiseSource::none) {
                which.push_back(k);
            }
        }
        if (mosaic) {
            measure_mosaic_noise(set, layouts, which, measured_range, statistics,
                                 context.part(statistics_end, noise_middle));
        } else {
            detail::measure_integration_noise(set, which, measured_range,
                                              options.integration.memory_budget, statistics,
                                              context.part(statistics_end, noise_middle));
        }
    }
    // The PSF signal of the frames as they are, before resampling: from the headers, else
    // measured where the weights need it.
    if (!mosaic) {
        detail::read_integration_psf_signal(set, statistics);
    }
    if (weights_need_psf) {
        std::vector<std::size_t> which;
        for (std::size_t k = 0; k < count; ++k) {
            if (statistics[k].psf_signal_source == NoiseSource::none) {
                which.push_back(k);
            }
        }
        detail::measure_integration_psf_signal(set, which, options.integration.memory_budget,
                                               statistics, context.part(noise_middle, noise_end));
    }
    detail::set_integration_psf_weights(statistics);
    detail::prepare_formula_weights(weighing_options, set, statistics, context);
    const detail::FrameWeighing weighing =
        detail::weigh_integration_frames(weighing_options, statistics, set);
    const std::vector<std::size_t>& used = weighing.used;
    report.reference = usable[weighing.reference].index;
    report.included = used.size();
    for (std::size_t k = 0; k < count; ++k) {
        DrizzledFrame& frame = report.frames[usable[k].index];
        const IntegratedFrame& s = statistics[k];
        frame.location = s.location;
        frame.scale = s.scale;
        frame.noise = s.noise;
        frame.noise_source = s.noise_source;
        frame.weight = s.weight;
        frame.output_offset = s.output_offset;
        frame.output_scale = s.output_scale;
        frame.output_reference = s.output_reference;
        frame.rejected_low.assign(channels, 0);
        frame.rejected_high.assign(channels, 0);
        frame.included = s.included;
        if (!s.included) {
            frame.reason =
                s.weight_overshoot &&
                        options.integration.weight_overshoot == WeightOvershoot::leave_out
                    ? "its weight is more than " +
                          detail::number_text(options.integration.weight_overshoot_limit) +
                          " times the upper quartile of the weights of the frames"
                    : std::string("its weight is below the minimum weight");
        } else if (s.weight_overshoot) {
            report.warnings.push_back(
                detail::path_text(frame.recorded) + ": its weight is more than " +
                detail::number_text(options.integration.weight_overshoot_limit) +
                " times the upper quartile of the weights of the frames, so it counts with the "
                "median weight instead");
        }
    }

    // Remarks: a replaced reference, frames that dominate, an earlier PSF profile, frames left
    // out, settings that differ from the reference's. Without the record's reference among the
    // frames none was asked for, unless it is the frame of the highest weight.
    if (reference_usable || options.integration.reference_highest_weight) {
        if (const auto warning = detail::replaced_reference_warning(options.integration, statistics,
                                                                    weighing, paths)) {
            report.warnings.push_back(*warning);
        }
    }
    for (std::string& warning : detail::dominant_weight_warnings(
             options.integration.weighting, statistics, used, channels, paths)) {
        report.warnings.push_back(std::move(warning));
    }
    if (weights_need_psf) {
        if (const auto warning = detail::earlier_profile_warning(statistics, used)) {
            report.warnings.push_back(*warning);
        }
    }
    {
        std::size_t left_out = 0;
        for (const DrizzledFrame& frame : report.frames) {
            if (!frame.included) {
                ++left_out;
                report.warnings.push_back(detail::path_text(frame.recorded) + ": left out, " +
                                          frame.reason);
            }
        }
        detail::SettingsToCompare which;
        which.exposure = options.integration.weighting == IntegrationWeighting::none ||
                         options.integration.weighting == IntegrationWeighting::keyword;
        const detail::AcquisitionSettings reference_settings =
            detail::acquisition_settings(set.reader(weighing.reference).info().metadata);
        std::set<std::filesystem::path> seen;
        for (const std::size_t k : used) {
            if (!seen.insert(paths[k].lexically_normal()).second) {
                report.warnings.push_back(detail::path_text(paths[k]) +
                                          ": the file is in the record more than once");
            }
            if (k != weighing.reference) {
                for (std::string& remark : detail::compare_settings(
                         detail::acquisition_settings(set.reader(k).info().metadata),
                         reference_settings, detail::path_text(paths[k]),
                         "the reference frame (" + detail::path_text(paths[weighing.reference]) +
                             ")",
                         which)) {
                    report.warnings.push_back(std::move(remark));
                }
            }
        }
        (void)left_out;
    }
    // The frames that take part count, not those given: two frames left after the minimum
    // weight would reject each other's samples against a model of the two.
    rejection = rejection && used.size() >= least_frames_for_rejection;
    if (options.integration.rejection != IntegrationRejection::none && !rejection) {
        report.warnings.push_back("the rejection needs at least " +
                                  std::to_string(least_frames_for_rejection) +
                                  " frames; nothing was rejected");
    }

    // The first result for the rejection: every frame as read registered as Star Alignment
    // registers (interpolated with Lanczos-3, which keeps the cores of the stars about as sharp
    // as the samples see them; a whole-pixel drop would widen them; detail::resample_first_pass),
    // a mosaic first filled in colour by colour, and the resampled frames
    // integrated with the rejection of the options, judged in the frames' rejection
    // normalisation as integrate_frames judges them (first_pass_options). The first result is
    // in that normalisation too, since every sample is judged against it; the drizzle combines
    // the samples in the output normalisation.
    std::optional<Image> first;
    // Per pixel of the first result the standard deviation of the samples its rejection kept, and
    // their number.
    detail::KeptSpread spread;
    // Work that need not hold up the drizzle: the removal of the temporary files.
    detail::BackgroundTasks background;
    if (rejection) {
        report.first_pass = true;
        // Leave at least half the budget for integration strips. Divide before multiplying
        // so even a large reference grid or frame count cannot overflow the size check.
        const std::size_t budget = options.integration.memory_budget;
        const std::size_t max_pixels = budget / 2 / sizeof(float) / channels / used.size();
        const bool keep_in_memory = (!io.images.empty() || !io.write_files) &&
                                    record.reference_width <= max_pixels / record.reference_height;
        std::optional<TemporaryFolder> folder;
        FrameIO first_io;
        if (!keep_in_memory) {
            folder.emplace(options.integration.temporary_directory);
        }
        std::vector<std::filesystem::path> singles;
        const ExecutionContext registering =
            context.part(noise_end, noise_end + 0.7 * (first_end - noise_end));
        FrameReading reading(set, used, layouts, statistics, range, false, quiet_context(context));
        // The frame resampled before is written on a worker while the next is read and
        // resampled (the task waits in its destructor, before the folder is removed).
        Image writing;
        std::optional<detail::ParallelTask> saving;
        const auto saved = [&] {
            if (saving) {
                saving->wait();
                saving.reset();
                std::error_code error;
                const auto bytes = std::filesystem::file_size(singles.back(), error);
                report.temporary_bytes += error ? 0 : bytes;
            }
        };
        for (std::size_t n = 0; n < used.size(); ++n) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            const std::size_t k = used[n];
            const ExecutionContext part =
                registering.part(static_cast<double>(n) / static_cast<double>(used.size()),
                                 static_cast<double>(n + 1) / static_cast<double>(used.size()));
            std::uint64_t unusable = 0;
            const PreparedFrame& frame = reading.next(n, unusable);
            // Channels aligned each by itself: each with its own transformation.
            std::vector<FrameTransform> own = channel_transforms(record.frames[usable[k].index]);
            if (own.size() != channels) {
                own.assign(1, record.frames[usable[k].index].transform);
            }
            const Image samples_image = first_pass_samples(frame, part.part(0.3, 0.35));
            Image image = detail::resample_first_pass(
                samples_image, own, record.reference_width, record.reference_height,
                first_pass_ringing_limit, part.part(0.35, 1.0));
            if (options.integration.sensor_gain_from_header) {
                // The integration of the first pass reads the gain from these images.
                if (const auto gain =
                        detail::find_numeric_keyword(usable[k].info.metadata, "EGAIN")) {
                    image.metadata().keywords.push_back(*gain->keyword);
                }
            }
            saved();
            const auto name = "frame-" + std::to_string(n) + ".fits";
            if (folder) {
                writing = std::move(image);
                singles.push_back(folder->path() / name);
                saving.emplace([&writing, file = singles.back()] { save_image(writing, file); });
            } else {
                singles.emplace_back(name);
                auto& snapshot = first_io.images[singles.back()];
                snapshot.metadata = image.metadata();
                snapshot.pixels = std::make_shared<Image>(std::move(image));
            }
        }
        saved();
        writing = Image();
        // The integration of the first pass needs none of it.
        reading.release();
        std::vector<IntegratedFrame> judged;
        for (const std::size_t k : used) {
            judged.push_back(statistics[k]);
        }
        IntegrationOptions first_options = first_pass_options(
            options.integration, judged,
            static_cast<std::size_t>(std::find(used.begin(), used.end(), weighing.reference) -
                                     used.begin()),
            singles, record.reference_width, record.reference_height, channels);
        first_options.io = std::move(first_io);
        if (keep_in_memory) {
            first_options.memory_budget -= used.size() * record.reference_width *
                                           record.reference_height * channels * sizeof(float);
        }
        // The frames' statistics are those measured above, handed over with the
        // normalisations; the integration need not measure them again.
        Integration integration = detail::integrate_frames_with_spread(
            singles, first_options, spread, false,
            context.part(noise_end + 0.7 * (first_end - noise_end), first_end));
        first = std::move(integration.image);
        report.device = std::move(integration.report.device);
        report.device_rows = integration.report.device_rows;
        report.device_cpu_pixels = integration.report.device_cpu_pixels;
        report.device_note = std::move(integration.report.device_note);
        // What the first result's integration found about the sensor's noise model holds for
        // the drizzle too.
        const IntegrationOptions& resolved = integration.report.options;
        report.options.integration.sensor_gain = resolved.sensor_gain;
        report.options.integration.sensor_gain_from_header = resolved.sensor_gain_from_header;
        report.options.integration.sensor_read_noise = resolved.sensor_read_noise;
        for (std::string& warning : integration.report.warnings) {
            if (warning.starts_with("sensor noise clipping:")) {
                report.warnings.push_back(std::move(warning));
            }
        }
        if (folder) {
            background.run([path = folder->release()] {
                std::error_code error;
                std::filesystem::remove_all(path, error);
            });
        }
    }

    // The curvature term of the rejection scaled by the stars' variance, from the median FWHM
    // of the frames as the record has them (Star Alignment measures them).
    CurvatureScale curvature_scale;
    {
        std::vector<double> widths;
        for (const std::size_t k : used) {
            const double fwhm = record.frames[usable[k].index].median_fwhm;
            if (std::isfinite(fwhm) && fwhm > 0.0) {
                widths.push_back(fwhm);
            }
        }
        if (rejection && !widths.empty()) {
            // The median, of an even count the mean of the two middle ones.
            report.rejection_fwhm = detail::median_in_place(widths);
            const double sigma = report.rejection_fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0)));
            curvature_scale.star_variance = sigma * sigma;
        }
    }

    // The frames dropped onto the output grid, one after the other.
    DropGeometry grid;
    grid.scale = options.scale;
    grid.drop = options.drop_shrink;
    grid.kernel = options.kernel;
    grid.width = report.width;
    grid.height = report.height;
    grid.channels = channels;
    Accumulators accumulators;
    accumulators.sums = Image::uninitialized(grid.width, grid.height, channels);
    accumulators.weights = Image::uninitialized(grid.width, grid.height, channels);
    // Zeros written by all threads, which also share the work of making the pages.
    detail::parallel_for(2 * channels * grid.height, 16, quiet_context(context),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t row = begin; row < end; ++row) {
                                 const std::size_t c = row / (2 * grid.height);
                                 const std::size_t y = row % grid.height;
                                 const std::span<float> plane = (row / grid.height) % 2 == 0
                                                                    ? accumulators.sums.plane(c)
                                                                    : accumulators.weights.plane(c);
                                 std::fill_n(plane.begin() +
                                                 static_cast<std::ptrdiff_t>(y * grid.width),
                                             grid.width, 0.0F);
                             }
                         });
    const ExecutionContext dropping = context.part(first_end, drop_end);
    FrameReading reading(set, used, layouts, statistics, range, true, quiet_context(context));
    // The outliers' excess (reject_outliers).
    Plane excess;
    for (std::size_t n = 0; n < used.size(); ++n) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const std::size_t k = used[n];
        DrizzledFrame& frame = report.frames[usable[k].index];
        const ExecutionContext part =
            dropping.part(static_cast<double>(n) / static_cast<double>(used.size()),
                          static_cast<double>(n + 1) / static_cast<double>(used.size()));
        PreparedFrame& prepared = reading.next(n, frame.unusable_samples);
        const FrameTransform& transform = record.frames[usable[k].index].transform;
        // Channels aligned each by itself: each output channel dropped with its own
        // transformation, the samples of the others masked.
        if (const auto own = channel_transforms(record.frames[usable[k].index]);
            own.size() == channels) {
            const std::vector<std::uint8_t> all = prepared.usable;
            const FrameLayout& layout = layouts[k];
            const std::size_t plane = layout.width * layout.height;
            for (std::size_t c = 0; c < channels; ++c) {
                const ExecutionContext piece = part.part(
                    0.2 + 0.8 * static_cast<double>(c) / static_cast<double>(channels),
                    0.2 + 0.8 * static_cast<double>(c + 1) / static_cast<double>(channels));
                detail::parallel_for(layout.height * layout.channels, 16, piece.part(0.0, 0.05),
                                     [&](std::size_t begin, std::size_t end) {
                                         for (std::size_t row = begin; row < end; ++row) {
                                             const std::size_t file_channel = row / layout.height;
                                             const std::size_t y = row % layout.height;
                                             for (std::size_t x = 0; x < layout.width; ++x) {
                                                 const std::size_t at =
                                                     file_channel * plane + y * layout.width + x;
                                                 prepared.usable[at] =
                                                     layout.channel_of(file_channel, x, y) == c
                                                         ? all[at]
                                                         : std::uint8_t{0};
                                             }
                                         }
                                     });
                const detail::FrameToReference to_channel(own[c], layouts[k].width,
                                                          layouts[k].height, piece.part(0.0, 0.1));
                if (grid.kernel == DrizzleKernel::gaussian) {
                    frame.unusable_samples += bound_gaussian_drops(prepared, own[c], to_channel,
                                                                   grid, quiet_context(piece));
                }
                if (first) {
                    detail::reject_outliers(prepared, excess, to_channel, *first, spread,
                                            statistics[k], options, curvature_scale,
                                            frame.rejected_low, frame.rejected_high,
                                            piece.part(0.1, 0.3));
                }
                frame.dropped_samples += drop_frame(prepared, own[c], to_channel, grid,
                                                    accumulators, piece.part(0.3, 1.0));
            }
            continue;
        }
        const detail::FrameToReference to_reference(transform, layouts[k].width, layouts[k].height,
                                                    part.part(0.2, 0.25));
        if (grid.kernel == DrizzleKernel::gaussian) {
            frame.unusable_samples +=
                bound_gaussian_drops(prepared, transform, to_reference, grid, quiet_context(part));
        }
        if (first) {
            detail::reject_outliers(prepared, excess, to_reference, *first, spread, statistics[k],
                                    options, curvature_scale, frame.rejected_low,
                                    frame.rejected_high, part.part(0.25, 0.4));
        }
        frame.dropped_samples =
            drop_frame(prepared, transform, to_reference, grid, accumulators, part.part(0.4, 1.0));
    }
    reading.release();
    excess = Plane();
    first.reset();
    spread = detail::KeptSpread();

    // The area all frames cover (starbench/common_area.h), from the frames' transformations: the
    // output pixels whose centre lies within the drops of a frame.
    {
        // A circular drop reaches drop / sqrt(pi) from its centre, at most a little beyond the
        // pixel's edge: that edge then counts.
        const double margin =
            options.kernel == DrizzleKernel::point ? 0.5
            : options.kernel == DrizzleKernel::circular
                ? std::max(0.0, 0.5 - options.drop_shrink / std::sqrt(std::numbers::pi))
                : 0.5 * (1.0 - options.drop_shrink);
        std::vector<FrameFootprint> footprints;
        for (const std::size_t k : used) {
            footprints.push_back(frame_footprint(record.frames[usable[k].index].transform,
                                                 layouts[k].width, layouts[k].height, grid.width,
                                                 grid.height, options.scale, margin));
        }
        report.common_area = find_common_area(footprints, grid.width, grid.height,
                                              options.integration.common_area_share);
        for (LimitingFrame& frame : report.common_area.limiting) {
            frame.frame = usable[used[frame.frame]].index;
        }
        if (!report.common_area.found()) {
            report.warnings.push_back(common_area_text(report.common_area, {}));
        }
    }

    // The result: the sums divided by the weights, in their place; the weights as the weight
    // map.
    Image result = std::move(accumulators.sums);
    report.empty_pixels.assign(channels, 0);
    report.empty_share.assign(channels, 0.0);
    report.median_weight.assign(channels, 0.0);
    report.rejected_low.assign(channels, 0);
    report.rejected_high.assign(channels, 0);
    for (const DrizzledFrame& frame : report.frames) {
        for (std::size_t c = 0; c < frame.rejected_low.size(); ++c) {
            report.rejected_low[c] += frame.rejected_low[c];
            report.rejected_high[c] += frame.rejected_high[c];
        }
    }
    const std::size_t out_plane = grid.width * grid.height;
    for (std::size_t c = 0; c < channels; ++c) {
        const std::span<float> out = result.plane(c);
        const std::span<const float> weights = std::as_const(accumulators.weights).plane(c);
        std::atomic<std::uint64_t> empty{0};
        const ExecutionContext quiet = quiet_context(context);
        detail::parallel_for(out_plane, std::size_t{1} << 16U, quiet,
                             [&](std::size_t begin, std::size_t end) {
                                 std::uint64_t local = 0;
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (weights[i] > 0.0F) {
                                         out[i] /= weights[i];
                                     } else {
                                         out[i] = std::numeric_limits<float>::quiet_NaN();
                                         ++local;
                                     }
                                 }
                                 empty += local;
                             });
        report.empty_pixels[c] = empty.load();
        report.empty_share[c] =
            static_cast<double>(report.empty_pixels[c]) / static_cast<double>(out_plane);
        report.median_weight[c] =
            middle_positive(weights, out_plane - report.empty_pixels[c], quiet);
    }
    {
        static constexpr std::array<const char*, 3> colour_names{"red", "green", "blue"};
        for (std::size_t c = 0; c < channels; ++c) {
            if (report.empty_pixels[c] == 0) {
                continue;
            }
            const std::string where =
                mosaic ? std::string(" of the ") + colour_names[c] + " channel"
                       : (channels == 1 ? std::string() : " of channel " + std::to_string(c + 1));
            report.warnings.push_back(
                detail::number_text(100.0 * report.empty_share[c]) + " % of the output pixels" +
                where + " (" + std::to_string(report.empty_pixels[c]) +
                ") received no drop: too few frames or dithers for the scale " +
                detail::number_text(options.scale) + " and the drop shrink " +
                detail::number_text(options.drop_shrink) +
                ". They are NaN with weight 0; a lower scale or larger drops fill them.");
        }
    }

    // The header: the reference frame's, its solution and pixel size following the output grid.
    ImageMetadata metadata;
    if (reference_usable) {
        metadata = set.reader(reference_position).info().metadata;
    } else if (!record.reference_image.empty() && !record.reference_keywords.empty()) {
        // An open image of a program, in no file: the header the record keeps of it.
        metadata = set.reader(weighing.reference).info().metadata;
        metadata.keywords = record.reference_keywords;
        report.warnings.push_back(
            "the record's reference is the open image " + record.reference_image +
            ", which is in no file, so the header and its astrometric solution are those the "
            "record keeps of it");
    } else {
        metadata = set.reader(weighing.reference).info().metadata;
        remove_world_coordinates(metadata);
        // The output grid is that of the reference, whose pixels can have another size.
        const FrameTransform& transform = record.frames[usable[weighing.reference].index].transform;
        detail::follow_pixel_size(
            metadata, transform,
            summarise_transform(transform, record.reference_width, record.reference_height),
            record.reference_width, record.reference_height);
        const std::string reference =
            record.reference_image.empty()
                ? "frame " + detail::path_text(record.reference)
                : "open image " + record.reference_image + ", which is in no file,";
        report.warnings.push_back(
            "the record's reference " + reference + " was not drizzled, so the header is that of " +
            detail::path_text(paths[weighing.reference]) + " without its astrometric solution");
    }
    GeometryPlan plan;
    plan.width = grid.width;
    plan.height = grid.height;
    plan.to_result.matrix = {options.scale, 0.0, 0.0, options.scale};
    plan.to_source.matrix = {1.0 / options.scale, 0.0, 0.0, 1.0 / options.scale};
    plan.method = GeometryMethod::interpolate;
    plan.reduction_x = 1.0 / options.scale;
    plan.reduction_y = 1.0 / options.scale;
    if (options.scale != 1.0) {
        detail::move_header(metadata, record.reference_width, record.reference_height, plan,
                            "Drizzle integration", context);
    }
    if (auto note = detail::remove_frame_flux_scale(metadata)) {
        report.warnings.push_back(std::move(*note));
    }
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return is_weight_keyword(keyword.name) || keyword.name == "NCOMBINE" ||
               detail::is_integration_noise_keyword(keyword.name) || keyword.name == "BAYERPAT" ||
               keyword.name == "XBAYROFF" || keyword.name == "YBAYROFF";
    });
    metadata.keywords.push_back(
        {"NCOMBINE", static_cast<std::int64_t>(used.size()), "number of frames combined"});
    std::vector<const ImageMetadata*> observations;
    for (const std::size_t k : used) {
        observations.push_back(&set.reader(k).info().metadata);
    }
    detail::write_integration_observation(metadata, observations);
    write_common_area(metadata, report.common_area);
    std::size_t left_out = 0;
    for (const DrizzledFrame& frame : report.frames) {
        left_out += frame.included ? 0U : 1U;
    }
    ImageMetadata map_metadata = metadata;
    for (std::string& entry : history(report, left_out)) {
        map_metadata.keywords.push_back({"HISTORY", std::monostate{}, entry});
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    if (options.weight_map) {
        Image weights = std::move(accumulators.weights);
        map_metadata.keywords.push_back(
            {"HISTORY", std::monostate{},
             "weight map: per pixel the sum of the frames' weights times the share covered"});
        weights.metadata() = std::move(map_metadata);
        drizzle.weight_map = std::move(weights);
    }
    result.metadata() = std::move(metadata);
    drizzle.image = std::move(result);
    if (options.integration.crop_to_common_area && report.common_area.found()) {
        std::vector<Image*> images{&drizzle.image};
        if (drizzle.weight_map) {
            images.push_back(&*drizzle.weight_map);
        }
        crop_to_area(images, report.common_area.rectangle, context);
        report.cropped_to_common_area = true;
    }
    context.report_progress(1.0);
    return drizzle;
}

} // namespace starbench
