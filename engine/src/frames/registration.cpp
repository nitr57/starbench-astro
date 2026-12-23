// SPDX-License-Identifier: GPL-3.0-or-later

// Resampling frames onto a reference and registering lists of frames (starbench/registration.h).
// See docs/procedures/star_alignment.md for the method.

#include "io/format.h"
#include <starbench/colour_filter_array.h>
#include <starbench/common_area.h>
#include <starbench/flux_scale.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>
#include <starbench/world_coordinates.h>

#include "frames/acquisition.h"
#include "frames/drizzle_geometry.h"
#include "frames/resampling_device.h"
#include "frames/resampling_kernel.h"
#include "frames/thread_shares.h"
#include "header/pixel_keywords.h"
#include "process/parallel.h"
#include "sampling/clamped_light.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// Rows of the result per block of the resampling loop.
constexpr std::size_t rows_per_block = 4;

/// The brightest stars of each frame kept for matching.
constexpr std::size_t kept_stars = 2000;

/// Bytes per pixel that finding the stars of a frame takes besides the frame (stars/
/// star_detection.h: the brightness, the starlet planes, the noise, the masks and the labels).
constexpr std::size_t detection_bytes_per_pixel = 48;

/// The reference is chosen among the frames with at least this share of the most stars.
constexpr double reference_star_share = 0.75;

/// Warnings: fewer stars or pairs than these, a residual above this many pixels, a scale that
/// differs by more than this fraction, stars wider by more than this factor than the
/// reference's.
constexpr std::size_t few_stars = 20;
constexpr std::size_t few_pairs = 10;
constexpr double large_residual = 1.0;
constexpr double scale_warning = 0.01;
constexpr double wide_stars = 1.5;

/// A frame whose scale differs from the reference's by less than this fraction keeps its pixel
/// size and pixel scale keywords. The bound lies above the error of the scale from the stars (in
/// 12,000 simulated matches at most 0.0045, with 8 stars in 300 x 300 pixels and errors of 0.3
/// pixels) and above what refraction and focus change between the frames of one telescope, whose
/// headers have to stay alike.
constexpr double same_pixel_size = 0.005;

/// So does a frame whose scales along its two principal axes differ by more than this fraction:
/// no one number holds for its pixels on the reference's grid. The simulated matches of square
/// pixels came to at most 0.0144.
constexpr double square_pixels = 0.02;

/// A frame left out by the limits of FrameAcceptance.
class FrameRejected : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

std::string file_name(const std::filesystem::path& path) {
    return detail::path_text(path.filename());
}

std::string percent_text(double fraction) {
    return detail::number_text(std::round(fraction * 1000.0) / 10.0) + " %";
}

/// A number rounded to a multiple of step (a power of ten below 1) as text.
std::string rounded_text(double value, double step) {
    const double rounded = std::round(value / step) * step;
    // -0 as 0.
    return detail::number_text(rounded == 0.0 ? 0.0 : rounded);
}

void check_ringing_limit(double limit) {
    if (!(limit >= 0.0 && limit <= 1.0)) {
        throw ParameterError("ringing_limit",
                             detail::number_text(limit) + " is outside the allowed range 0 to 1");
    }
}

void check_acceptance(const FrameAcceptance& acceptance) {
    const auto at_least_one = [](const char* name, double value) {
        if (!(value == 0.0 || (value >= 1.0 && std::isfinite(value)))) {
            throw ParameterError(name, detail::number_text(value) +
                                           " must be 0 (no limit) or a number of 1 or more");
        }
    };
    at_least_one("maximum_fwhm_ratio", acceptance.maximum_fwhm_ratio);
    at_least_one("maximum_elongation", acceptance.maximum_elongation);
    if (!(acceptance.maximum_rms_residual >= 0.0) ||
        !std::isfinite(acceptance.maximum_rms_residual)) {
        throw ParameterError("maximum_rms_residual",
                             "the largest residual must be 0 (no limit) or a number above 0");
    }
}

/// The HISTORY entries of a frame registered with a match, short enough for one card each.
std::vector<std::string> match_history(const StarMatch& match, const TransformSummary& summary,
                                       const ResamplingOptions& resampling) {
    std::vector<std::string> history;
    const auto& m = match.transform.matrix;
    history.push_back(std::string(transform_model_identifier(match.transform.model)) + " fit to " +
                      std::to_string(match.pairs.size()) + " pairs of stars, RMS " +
                      rounded_text(match.rms_residual, 1e-3) + " px, largest " +
                      rounded_text(match.max_residual, 1e-3) + " px");
    history.push_back("shift " + rounded_text(summary.shift_x, 1e-3) + ", " +
                      rounded_text(summary.shift_y, 1e-3) + " px");
    history.push_back("rotation " + rounded_text(summary.rotation, 1e-4) + " deg, scale " +
                      rounded_text(summary.scale, 1e-6) + (summary.mirrored ? ", mirrored" : ""));
    const bool projective = m[6] != 0.0 || m[7] != 0.0;
    for (std::size_t row = 0; row < (projective ? 3U : 2U); ++row) {
        std::string text = "reference to frame, row " + std::to_string(row + 1) + ":";
        for (std::size_t k = 0; k < 3; ++k) {
            text += (k == 0 ? " " : ", ") + detail::number_text(m[row * 3 + k]);
        }
        history.push_back(std::move(text));
    }
    if (match.transform.distortion) {
        history.push_back(
            "distortion: thin-plate spline of " +
            std::to_string(match.transform.distortion->nodes.size()) + " nodes, largest " +
            rounded_text(match.transform.distortion->largest, 1e-3) + " px, RMS without it " +
            rounded_text(match.rms_without_distortion, 1e-3) + " px");
    }
    std::string resampled =
        "resampled with " + std::string(interpolation_identifier(resampling.interpolation));
    if (resampling.ringing_limit < 1.0 && (resampling.interpolation == Interpolation::bicubic ||
                                           resampling.interpolation == Interpolation::lanczos3)) {
        resampled += ", ringing limit " + detail::number_text(resampling.ringing_limit);
    }
    history.push_back(resampled + "; pixels without a source are NaN");
    return history;
}

/// The remarks on a match of the frame called name.
std::vector<std::string> match_warnings(const std::string& name, const StarMatch& match,
                                        const TransformSummary& summary) {
    std::vector<std::string> warnings;
    if (match.pairs.size() < few_pairs) {
        warnings.push_back(name + ": only " + std::to_string(match.pairs.size()) +
                           " pairs of stars carry the transformation");
    }
    if (match.rms_residual > large_residual) {
        warnings.push_back(name + ": the residual of the pairs is large (RMS " +
                           detail::number_text(match.rms_residual) +
                           " px); the frame may be distorted or trailed");
    }
    if (std::abs(summary.scale - 1.0) > scale_warning) {
        warnings.push_back(name + ": its scale differs from the reference's by " +
                           percent_text(summary.scale - 1.0));
    }
    if (summary.mirrored) {
        warnings.push_back(name + ": it is mirrored against the reference");
    }
    return warnings;
}

std::filesystem::path output_path(const std::filesystem::path& input,
                                  const RegistrationOutput& output, bool snapshot) {
    FileFormat format = FileFormat::fits;
    if (output.format) {
        format = *output.format;
    } else if (const auto from_input = format_from_extension(input);
               from_input && format_keeps_header(*from_input)) {
        format = *from_input;
    }
    // The suffix is UTF-8 text.
    std::u8string suffix;
    for (const char c : output.suffix) {
        suffix.push_back(static_cast<char8_t>(c));
    }
    std::filesystem::path name = snapshot ? input.filename() : input.stem();
    name += std::filesystem::path(suffix);
    name += format == FileFormat::xisf ? ".xisf" : ".fits";
    return output.directory / name;
}

/// Whether two paths name the same file: the same file on disk if both exist, otherwise the same
/// absolute path.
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

void check_detection(const StarDetectionOptions& options) {
    if (!(options.faintest >= 2.0 && options.faintest <= 100.0)) {
        throw ParameterError("faintest", detail::number_text(options.faintest) +
                                             " is outside the allowed range 2 to 100");
    }
    if (!(options.largest >= 4.0 && options.largest <= 128.0)) {
        throw ParameterError("largest", detail::number_text(options.largest) +
                                            " is outside the allowed range 4 to 128");
    }
}

void check_matching(const StarMatchingOptions& options) {
    // match_stars checks its options before it looks at the stars.
    try {
        (void)match_stars(StarMeasurement{}, StarMeasurement{}, options);
    } catch (const ParameterError&) {
        throw;
    } catch (const ProcessError&) {
        // Too few stars: the options themselves are valid.
    }
}

/// The measurement without its list of stars, for the report.
StarMeasurement summary_of(const StarMeasurement& measurement) {
    StarMeasurement summary = measurement;
    summary.stars.clear();
    summary.stars.shrink_to_fit();
    return summary;
}

/// The colour frames whose channels align_channels aligns each by itself, and the channel of
/// the reference they are aligned onto (green).
constexpr std::size_t colour_channels = 3;
constexpr std::size_t target_channel = 1;

/// The stars of one colour of an image, with the number found; the list cut to kept_stars. A
/// colour channel of a colour frame is measured as it is; a colour of a mosaic on the plane of
/// its cells at half the resolution (the mean of the two greens of a cell for green), and the
/// positions taken back to the mosaic's pixels: the sample of cell i stands at the mean of its
/// places 2 i + d, so x = 2 x_cell + mean(d) - 0.5.
std::pair<StarMeasurement, std::size_t>
measure_channel(const Image& image, const std::optional<CfaPattern>& mosaic, std::size_t channel,
                const StarDetectionOptions& options, const ExecutionContext& context) {
    std::array<double, 2> origin{0.0, 0.0};
    Image single;
    if (!mosaic) {
        single = Image::uninitialized(image.width(), image.height(), 1);
        std::copy(image.plane(channel).begin(), image.plane(channel).end(),
                  single.plane(0).begin());
    } else {
        const std::size_t columns = image.width() / 2;
        const std::size_t rows = image.height() / 2;
        std::vector<std::array<std::size_t, 2>> places;
        for (std::size_t dy = 0; dy < 2; ++dy) {
            for (std::size_t dx = 0; dx < 2; ++dx) {
                if (mosaic->colour_index(CfaPattern::place(dx, dy)) == channel) {
                    places.push_back({dx, dy});
                    origin[0] += static_cast<double>(dx);
                    origin[1] += static_cast<double>(dy);
                }
            }
        }
        origin[0] /= static_cast<double>(places.size());
        origin[1] /= static_cast<double>(places.size());
        single = Image::uninitialized(columns, rows, 1);
        const auto plane = image.plane(0);
        for (std::size_t j = 0; j < rows; ++j) {
            for (std::size_t i = 0; i < columns; ++i) {
                double sum = 0.0;
                for (const auto& place : places) {
                    sum += plane[(2 * j + place[1]) * image.width() + 2 * i + place[0]];
                }
                single.plane(0)[j * columns + i] =
                    static_cast<float>(sum / static_cast<double>(places.size()));
            }
        }
    }
    StarMeasurement stars = measure_stars(single, options, context);
    if (mosaic) {
        for (MeasuredStar& star : stars.stars) {
            star.x = 2.0 * star.x + origin[0] - 0.5;
            star.y = 2.0 * star.y + origin[1] - 0.5;
        }
    }
    const std::size_t found = stars.stars.size();
    if (stars.stars.size() > kept_stars) {
        stars.stars.resize(kept_stars);
    }
    return {std::move(stars), found};
}

std::string channel_name(std::size_t channel) {
    constexpr std::array<const char*, colour_channels> names{"red", "green", "blue"};
    return channel < names.size() ? names[channel] : "channel " + std::to_string(channel + 1);
}

/// The HISTORY entry of a channel aligned by itself.
std::string channel_history(std::size_t channel, const ChannelAlignment& alignment) {
    std::string text = channel_name(channel) + ": ";
    if (alignment.fit == ChannelAlignment::Fit::none) {
        return text + "the frame's transformation (" + std::to_string(alignment.pairs) +
               " pairs of " + std::to_string(alignment.stars) + " stars)";
    }
    text += "shift " + rounded_text(alignment.shift_x, 1e-3) + ", " +
            rounded_text(alignment.shift_y, 1e-3) + " px";
    if (alignment.fit == ChannelAlignment::Fit::shift_and_scale) {
        text += ", scale " + rounded_text(alignment.scale, 1e-6);
    }
    return text + " from " + std::to_string(alignment.pairs) + " pairs";
}

} // namespace

void detail::follow_pixel_size(ImageMetadata& metadata, const FrameTransform& transform,
                               const TransformSummary& summary, std::size_t width,
                               std::size_t height) {
    rescale_flux_scale(metadata, summary.scale);
    if (!(std::abs(summary.scale - 1.0) >= same_pixel_size)) {
        return;
    }
    // The principal scales are the singular values of the linear part at the centre: the sum of
    // their squares is that of its elements, their product its determinant, scale^2.
    const double cx = static_cast<double>(width) / 2.0;
    const double cy = static_cast<double>(height) / 2.0;
    const auto centre = transform.apply(cx, cy);
    const auto along_x = transform.apply(cx + 1.0, cy);
    const auto along_y = transform.apply(cx, cy + 1.0);
    const double product = summary.scale * summary.scale;
    const double half_sum =
        (std::pow(along_x[0] - centre[0], 2) + std::pow(along_x[1] - centre[1], 2) +
         std::pow(along_y[0] - centre[0], 2) + std::pow(along_y[1] - centre[1], 2)) /
        2.0;
    const double longest_squared =
        half_sum + std::sqrt(std::max(half_sum * half_sum - product * product, 0.0));
    if (longest_squared <= (1.0 + square_pixels) * product) {
        detail::scale_pixel_keywords(metadata, summary.scale);
    }
}

Image resample_frame(const Image& frame, const FrameTransform& transform, std::size_t width,
                     std::size_t height, Interpolation interpolation,
                     const ExecutionContext& context) {
    return resample_frame(frame, transform, width, height,
                          ResamplingOptions{.interpolation = interpolation}, context);
}

namespace {

using detail::distortion_step;

/// resample_frame; with give_back, the light the clamp changes is given back, and the first pass
/// runs on on's device where it has one that takes it.
Image resample(const Image& frame, const FrameTransform& transform, std::size_t width,
               std::size_t height, const ResamplingOptions& options, bool give_back,
               const ExecutionContext& context, detail::FrameOnDevice* on = nullptr) {
    const Interpolation interpolation = options.interpolation;
    if (interpolation_identifier(interpolation).empty()) {
        throw ParameterError("interpolation",
                             "the interpolation must be nearest, bilinear, bicubic or lanczos3");
    }
    check_ringing_limit(options.ringing_limit);
    for (const double value : transform.matrix) {
        if (!std::isfinite(value)) {
            throw ProcessError("the transformation of the frame is not finite");
        }
    }
    const std::size_t channels = frame.channels();
    if (transform.matrix == FrameTransform::identity().matrix && !transform.distortion &&
        frame.width() == width && frame.height() == height) {
        return frame;
    }
    Image result = Image::uninitialized(width, height, channels);
    result.metadata() = frame.metadata();
    const std::size_t frame_width = frame.width();
    const std::size_t frame_height = frame.height();
    if (frame_width == 0 || frame_height == 0) {
        for (std::size_t c = 0; c < channels; ++c) {
            const auto plane = result.plane(c);
            std::fill(plane.begin(), plane.end(), std::numeric_limits<float>::quiet_NaN());
        }
        return result;
    }
    const auto& m = transform.matrix;
    const bool perspective = m[6] != 0.0 || m[7] != 0.0;
    const bool clamp =
        interpolation == Interpolation::bicubic || interpolation == Interpolation::lanczos3;
    // From the derivative of the source point by the pixel. Without a perspective it is constant,
    // and the device gets the widening from here; with one both compute it for every pixel.
    const bool widened = interpolation != Interpolation::nearest;
    const double affine_widen_x = widened ? detail::resampling_widening(m[0], m[1]) : 1.0;
    const double affine_widen_y = widened ? detail::resampling_widening(m[3], m[4]) : 1.0;
    const auto width_d = static_cast<double>(frame_width);
    const auto height_d = static_cast<double>(frame_height);
    const double limit = options.ringing_limit;
    const bool limited = clamp && limit < 1.0;

    // The correction of the distortion on a grid of distortion_step pixels of the reference,
    // each point computed alone, so that the threads do not change it.
    const std::size_t grid_columns = width / distortion_step + 2;
    const std::size_t grid_rows = height / distortion_step + 2;
    std::vector<std::array<double, 2>> grid;
    if (transform.distortion) {
        grid.resize(grid_columns * grid_rows);
        detail::parallel_for(grid_rows, 1, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t r = begin; r < end; ++r) {
                for (std::size_t c = 0; c < grid_columns; ++c) {
                    grid[r * grid_columns + c] = transform.distortion->displacement(
                        static_cast<double>(c * distortion_step),
                        static_cast<double>(r * distortion_step));
                }
            }
        });
    }
    const auto correction = [&](double px, double py) {
        const double gx = px / static_cast<double>(distortion_step);
        const double gy = py / static_cast<double>(distortion_step);
        const auto c = std::min(static_cast<std::size_t>(gx), grid_columns - 2);
        const auto r = std::min(static_cast<std::size_t>(gy), grid_rows - 2);
        const double fx = gx - static_cast<double>(c);
        const double fy = gy - static_cast<double>(r);
        const auto& a = grid[r * grid_columns + c];
        const auto& b = grid[r * grid_columns + c + 1];
        const auto& d = grid[(r + 1) * grid_columns + c];
        const auto& e = grid[(r + 1) * grid_columns + c + 1];
        std::array<double, 2> value{};
        for (std::size_t k = 0; k < 2; ++k) {
            value[k] =
                (1.0 - fy) * ((1.0 - fx) * a[k] + fx * b[k]) + fy * ((1.0 - fx) * d[k] + fx * e[k]);
        }
        return value;
    };

    // The light the clamp changes, given back after the first pass (sampling/clamped_light.h).
    std::optional<detail::ClampedLight> clamped;
    detail::LightReach reach;
    if (clamp && give_back) {
        clamped.emplace(width, height, channels);
        const double radius = detail::kernel_radius(interpolation);
        reach = detail::projective_light_reach(m, radius, width, height);
        // With a distortion, the derivative of its correction adds to the matrix's: the widest
        // reach over the cells of its grid, each with the derivative at its centre, so that a
        // map gets the same reach whether the matrix or the distortion expresses it.
        const auto step = static_cast<double>(distortion_step);
        for (std::size_t r = 0; r + 1 < grid.size() / grid_columns; ++r) {
            for (std::size_t c = 0; c + 1 < grid_columns; ++c) {
                const auto& a = grid[r * grid_columns + c];
                const auto& b = grid[r * grid_columns + c + 1];
                const auto& d = grid[(r + 1) * grid_columns + c];
                const auto& e = grid[(r + 1) * grid_columns + c + 1];
                const double px = (static_cast<double>(c) + 0.5) * step;
                const double py = (static_cast<double>(r) + 0.5) * step;
                const double w = m[6] * px + m[7] * py + m[8];
                const double qx = (m[0] * px + m[1] * py + m[2]) / w;
                const double qy = (m[3] * px + m[4] * py + m[5]) / w;
                const std::array<double, 4> derivative{
                    (m[0] - qx * m[6]) / w + ((b[0] - a[0]) + (e[0] - d[0])) / (2.0 * step),
                    (m[1] - qx * m[7]) / w + ((d[0] - a[0]) + (e[0] - b[0])) / (2.0 * step),
                    (m[3] - qy * m[6]) / w + ((b[1] - a[1]) + (e[1] - d[1])) / (2.0 * step),
                    (m[4] - qy * m[7]) / w + ((d[1] - a[1]) + (e[1] - b[1])) / (2.0 * step)};
                reach = detail::wider(reach, detail::mapped_light_reach(radius, derivative));
            }
        }
    }
    const ExecutionContext first_pass = clamped ? context.part(0.0, 0.95) : context;

    bool computed = false;
    if (on != nullptr && on->device != nullptr && width > 0 && height > 0) {
        ++on->passes;
        if (clamped) {
            computed = on->device->first_pass({.frame = &frame,
                                               .interpolation = interpolation,
                                               .ringing_limit = limit,
                                               .matrix = m,
                                               .perspective = perspective,
                                               .widen_x = affine_widen_x,
                                               .widen_y = affine_widen_y,
                                               .grid = grid,
                                               .grid_columns = grid_columns,
                                               .result = &result,
                                               .clamped = &*clamped},
                                              first_pass);
            if (!computed) {
                clamped.emplace(width, height, channels);
            }
        }
        on->left += computed ? 0U : 1U;
    }
    detail::parallel_for(
        computed ? 0 : height, rows_per_block, first_pass, [&](std::size_t begin, std::size_t end) {
            detail::Taps columns;
            detail::Taps rows;
            for (std::size_t j = begin; j < end; ++j) {
                for (std::size_t i = 0; i < width; ++i) {
                    const std::size_t pixel = j * width + i;
                    const double px = static_cast<double>(i) + 0.5;
                    const double py = static_cast<double>(j) + 0.5;
                    const double w = m[6] * px + m[7] * py + m[8];
                    const double matrix_x = (m[0] * px + m[1] * py + m[2]) / w;
                    const double matrix_y = (m[3] * px + m[4] * py + m[5]) / w;
                    double qx = matrix_x;
                    double qy = matrix_y;
                    if (!grid.empty()) {
                        const auto d = correction(px, py);
                        qx += d[0];
                        qy += d[1];
                    }
                    if (!(qx >= 0.0 && qx < width_d && qy >= 0.0 && qy < height_d && w > 0.0)) {
                        for (std::size_t c = 0; c < channels; ++c) {
                            result.plane(c)[pixel] = std::numeric_limits<float>::quiet_NaN();
                        }
                        continue;
                    }
                    double widen_x = affine_widen_x;
                    double widen_y = affine_widen_y;
                    if (perspective && widened) {
                        // Only the matrix widens the kernel, before the distortion shifts it.
                        widen_x = detail::resampling_widening((m[0] - matrix_x * m[6]) / w,
                                                              (m[1] - matrix_x * m[7]) / w);
                        widen_y = detail::resampling_widening((m[3] - matrix_y * m[6]) / w,
                                                              (m[4] - matrix_y * m[7]) / w);
                    }
                    detail::resampling_taps(interpolation, qx, widen_x, frame_width, columns);
                    detail::resampling_taps(interpolation, qy, widen_y, frame_height, rows);
                    const auto nearest_column = static_cast<std::size_t>(qx);
                    const auto nearest_row = static_cast<std::size_t>(qy);
                    // The samples nearest the source point, for the ringing limit.
                    const detail::RingingBox box =
                        limited ? detail::ringing_box(qx, qy, widen_x, widen_y, frame_width,
                                                      frame_height)
                                : detail::RingingBox{};
                    for (std::size_t c = 0; c < channels; ++c) {
                        const float* source = frame.plane(c).data();
                        double value = 0.0;
                        if (interpolation == Interpolation::nearest) {
                            value = source[nearest_row * frame_width + nearest_column];
                        } else if (clamp) {
                            std::array<double, 2> range{};
                            const double raw = detail::interpolate_known<false, true>(
                                source, frame_width, columns, rows, nearest_column, nearest_row,
                                range.data(), detail::least_known_weight);
                            double lower = 0.0;
                            value = detail::ringing_limited(raw, range.data(), limit, source,
                                                            frame_width, box, lower);
                            if (clamped) {
                                clamped->note(c, j, i, raw, value, std::min(lower, value));
                            }
                        } else {
                            value = detail::interpolate_known<false>(
                                source, frame_width, columns, rows, nearest_column, nearest_row,
                                nullptr, detail::least_known_weight);
                        }
                        result.plane(c)[pixel] = static_cast<float>(value);
                    }
                }
            }
        });
    if (clamped) {
        std::vector<float*> planes(channels);
        for (std::size_t c = 0; c < channels; ++c) {
            planes[c] = result.plane(c).data();
        }
        clamped->give_back(planes, reach, context.part(0.95, 1.0));
    }
    return result;
}

} // namespace

Image resample_frame(const Image& frame, const FrameTransform& transform, std::size_t width,
                     std::size_t height, const ResamplingOptions& options,
                     const ExecutionContext& context) {
    return resample(frame, transform, width, height, options, true, context);
}

namespace detail {

Image resample_frame_plain_clamp(const Image& frame, const FrameTransform& transform,
                                 std::size_t width, std::size_t height,
                                 const ResamplingOptions& options,
                                 const ExecutionContext& context) {
    return resample(frame, transform, width, height, options, false, context);
}

Image resample_frame_shared(const Image& frame, const FrameTransform& transform, std::size_t width,
                            std::size_t height, const ResamplingOptions& options,
                            const ExecutionContext& context, FrameOnDevice& on) {
    return resample(frame, transform, width, height, options, true, context, &on);
}

} // namespace detail

std::optional<std::string> undersampled_warning(double median_fwhm) {
    if (!(median_fwhm < undersampled_fwhm)) {
        return std::nullopt;
    }
    return "the reference's stars are undersampled: their median FWHM is " +
           rounded_text(median_fwhm, 1e-2) + " px, below " +
           detail::number_text(undersampled_fwhm) +
           " px. Resampling widens such stars and lowers their peaks, though it keeps their "
           "light; Drizzle Integration works from the frames without resampling them.";
}

namespace {

/// Takes the colour pattern out of the header of a registered mosaic, whose pixels no longer
/// stand behind the filters it names; whether there was one. The reference, which is not resampled,
/// loses it too: a stack takes over its header.
bool drop_colour_pattern(Image& image) {
    if (image.channels() != 1) {
        return false;
    }
    auto& keywords = image.metadata().keywords;
    const bool mosaic = std::any_of(keywords.begin(), keywords.end(),
                                    [](const HeaderKeyword& k) { return k.name == "BAYERPAT"; });
    if (mosaic) {
        std::erase_if(keywords, [](const HeaderKeyword& k) {
            return k.name == "BAYERPAT" || k.name == "XBAYROFF" || k.name == "YBAYROFF";
        });
    }
    return mosaic;
}

constexpr const char* mosaic_warning =
    "the colours of a colour filter mosaic are mixed by registration: the results are grey and "
    "name no colour pattern. Debayer the frames first; Drizzle Integration takes the colours from "
    "the frames themselves.";

} // namespace

std::optional<std::size_t> choose_reference(std::span<const ReferenceCandidate> candidates) {
    std::size_t most = 0;
    for (const ReferenceCandidate& candidate : candidates) {
        most = std::max(most, candidate.stars);
    }
    if (most == 0) {
        return std::nullopt;
    }
    std::optional<std::size_t> best;
    const auto key = [&](std::size_t i) {
        const auto finite_or_worst = [](double value) {
            return std::isfinite(value) ? value : std::numeric_limits<double>::infinity();
        };
        return std::pair{finite_or_worst(candidates[i].median_fwhm),
                         finite_or_worst(candidates[i].median_elongation)};
    };
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (static_cast<double>(candidates[i].stars) <
            reference_star_share * static_cast<double>(most)) {
            continue;
        }
        if (!best || key(i) < key(*best)) {
            best = i;
        }
    }
    return best;
}

RegistrationReport register_frames(std::span<const std::filesystem::path> frames,
                                   const RegistrationOptions& options,
                                   const RegistrationOutput& output,
                                   const ExecutionContext& context) {
    if (frames.empty()) {
        throw ProcessError("the list of frames is empty");
    }
    const auto& io = options.io;
    const auto& snapshots = io.images;
    const bool write = output.write_images && io.write_files;
    const bool make_images = write || output.return_images || io.receive;
    const bool files = write || !output.record.empty();
    if (!io.write_files && !output.record.empty()) {
        throw ProcessError("a registration record requires file output");
    }
    const auto mosaic_pattern = [&](const Image& image, const std::filesystem::path& path)
        -> std::optional<CfaPattern> {
        if (image.channels() != 1) {
            return std::nullopt;
        }
        if (const auto it = snapshots.find(path); it != snapshots.end()) {
            return read_cfa_pattern(it->second.metadata, 1, image.height()).pattern;
        }
        const ImageFileInfo info = inspect_image(path);
        return read_cfa_pattern(image.metadata(), 1, image.height(), &info).pattern;
    };
    if (output.suffix.empty() || output.suffix.find_first_of("/\\") != std::string::npos) {
        throw ProcessError("the suffix of the results must not be empty and must not contain a "
                           "path separator");
    }
    if (output.format && !format_keeps_header(*output.format)) {
        throw ProcessError("results are written as FITS or XISF, not " +
                           std::string(format_name(*output.format)));
    }
    if (files && output.directory.empty()) {
        throw ProcessError("no folder for the results is given");
    }
    if (interpolation_identifier(options.interpolation).empty()) {
        throw ParameterError("interpolation",
                             "the interpolation must be nearest, bilinear, bicubic or lanczos3");
    }
    check_detection(options.detection);
    check_matching(options.matching);
    check_ringing_limit(options.ringing_limit);
    check_acceptance(options.acceptance);
    if (!make_images && output.record.empty()) {
        throw ParameterError("without registered frames to write, the transformations must be kept "
                             "in a registration record; give its file");
    }
    const std::filesystem::path record_path = output.record.empty() || output.record.is_absolute()
                                                  ? output.record
                                                  : output.directory / output.record;
    const auto check_record = [&](const std::filesystem::path& other) {
        if (!record_path.empty() && same_file(record_path, other)) {
            throw ProcessError("the registration record " + detail::path_text(record_path) +
                               " would be written over " + detail::path_text(other) +
                               "; choose another name for it");
        }
    };
    for (const auto& input : frames) {
        if (!record_path.empty() && snapshots.contains(input)) {
            throw ProcessError("a registration record requires frame files");
        }
        check_record(input);
    }
    if (options.reference && !snapshots.contains(*options.reference)) {
        check_record(*options.reference);
    }
    if (std::error_code error;
        !record_path.empty() && !output.overwrite && std::filesystem::exists(record_path, error)) {
        throw ProcessError("the registration record " + detail::path_text(record_path) +
                           " exists already; it is replaced only when results may be replaced");
    }

    RegistrationReport report;
    report.frames.resize(frames.size());
    if (output.return_images) {
        report.images.resize(frames.size());
    }
    for (std::size_t i = 0; i < frames.size(); ++i) {
        report.frames[i].input = frames[i];
        if (write) {
            report.frames[i].output = output_path(frames[i], output, snapshots.contains(frames[i]));
        }
    }
    // No result may replace an input, the reference or the result of another input.
    std::map<std::filesystem::path, std::size_t> outputs;
    for (std::size_t i = 0; i < frames.size() && write; ++i) {
        check_record(report.frames[i].output);
        const auto& result = report.frames[i].output;
        const auto [entry, inserted] = outputs.emplace(result.lexically_normal(), i);
        if (!inserted) {
            throw ProcessError("the inputs " + detail::path_text(frames[entry->second]) + " and " +
                               detail::path_text(frames[i]) + " would both be written to " +
                               detail::path_text(result));
        }
        for (const auto& input : frames) {
            if (!snapshots.contains(input) && same_file(result, input)) {
                throw ProcessError("the result of " + detail::path_text(frames[i]) +
                                   " would be written over the input " + detail::path_text(input) +
                                   "; choose another folder or suffix");
            }
        }
        if (options.reference && !snapshots.contains(*options.reference) &&
            same_file(result, *options.reference)) {
            throw ProcessError("the result of " + detail::path_text(frames[i]) +
                               " would be written over the reference " +
                               detail::path_text(*options.reference) +
                               "; choose another folder or suffix");
        }
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    // Frames at once: each needs the frame, the planes of the star detection and the result.
    const std::filesystem::path& first = options.reference ? *options.reference : frames.front();
    std::size_t frame_bytes = 0;
    try {
        const ImageFileInfo info = io.inspect(first);
        frame_bytes = info.width * info.height *
                      (2 * info.channels * sizeof(float) + detection_bytes_per_pixel);
        if (options.align_channels) {
            // The channel measured, and the channel and its result while it is resampled.
            frame_bytes += info.width * info.height * 2 * sizeof(float);
        }
    } catch (const ImageIoError&) {
        // Reported with the frame or the reference; the budget then allows one frame per thread.
    }
    const unsigned threads = context.thread_count();
    const std::size_t at_once = std::clamp<std::size_t>(
        output.memory_budget / std::max<std::size_t>(frame_bytes, 1), 1, threads);
    // The context of a step on one image, with that many of the threads.
    const auto on_threads = [&](unsigned limit) {
        ExecutionContext inner;
        inner.cancel = context.cancel;
        inner.thread_limit = limit;
        return inner;
    };
    std::atomic<bool> stop{false};

    // The measurement of each frame, with its list of stars cut to the brightest kept_stars, and
    // the number of stars found.
    std::vector<StarMeasurement> measured(frames.size());
    const auto measure = [&](std::size_t i, const Image& image, const ExecutionContext& part) {
        measured[i] = measure_stars(image, options.detection, part);
        report.frames[i].star_count = measured[i].stars.size();
        if (measured[i].stars.size() > kept_stars) {
            measured[i].stars.resize(kept_stars);
        }
        report.frames[i].measured = true;
    };
    const auto fail = [&](RegisteredFrame& frame, std::string message) {
        frame.status = RegisteredFrame::Status::failed;
        frame.error = std::move(message);
        if (output.stop_on_error) {
            stop.store(true);
        }
    };
    const auto finish = [&] {
        for (std::size_t i = 0; i < frames.size(); ++i) {
            RegisteredFrame& frame = report.frames[i];
            if (frame.measured) {
                frame.stars = summary_of(measured[i]);
            }
            report.registered += frame.status == RegisteredFrame::Status::registered ? 1U : 0U;
            report.failed += frame.status == RegisteredFrame::Status::failed ? 1U : 0U;
            report.rejected += frame.status == RegisteredFrame::Status::rejected ? 1U : 0U;
        }
        if (!record_path.empty()) {
            std::error_code made;
            std::filesystem::create_directories(output.directory, made);
            RegistrationRecord record = registration_record(report);
            if (const auto it = snapshots.find(report.reference); it != snapshots.end()) {
                record.reference_image =
                    output.reference_image.empty() ? file_name(report.reference)
                                                   : output.reference_image;
                record.reference_keywords = it->second.metadata.keywords;
                record.reference.clear();
            } else if (!output.reference_image.empty()) {
                // The file goes after the run: the record names the image and keeps its header.
                record.reference_image = output.reference_image;
                try {
                    if (!report.reference.empty()) {
                        record.reference_keywords =
                            inspect_image(report.reference).metadata.keywords;
                    }
                } catch (const ImageIoError&) {
                    // A reference that could not be read: the record keeps no header of it.
                }
                record.reference.clear();
            }
            write_registration_record(record, record_path, output.before_publish, output.overwrite);
            report.record = record_path;
        }
        return report;
    };
    // Runs work on each frame that has not failed or been left out, several at once, each on its
    // share of the threads, with the failures of single frames recorded in their entries.
    const auto for_each_frame = [&](const ExecutionContext& part, const auto& work) {
        ExecutionContext outer = part;
        outer.thread_limit = static_cast<unsigned>(at_once);
        detail::ThreadShares shares(threads, frames.size(), at_once);
        detail::parallel_for(frames.size(), 1, outer, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                RegisteredFrame& frame = report.frames[i];
                detail::ThreadShares::Place place(shares);
                if (stop.load() || frame.status == RegisteredFrame::Status::failed ||
                    frame.status == RegisteredFrame::Status::rejected) {
                    continue;
                }
                try {
                    work(i, frame, place);
                } catch (const ProcessCancelled&) {
                    throw;
                } catch (const FrameRejected& rejection) {
                    frame.status = RegisteredFrame::Status::rejected;
                    frame.error = rejection.what();
                } catch (const std::bad_alloc&) {
                    fail(frame, detail::path_text(frame.input) + ": not enough memory");
                } catch (const std::exception& failure) {
                    fail(frame, failure.what());
                }
            }
        });
    };

    StarMeasurement reference_stars;
    std::size_t reference_width = 0;
    std::size_t reference_height = 0;
    ImageMetadata reference_metadata;
    double registration_start = 0.0;
    context.report_progress(0.0);
    if (options.reference) {
        report.reference = *options.reference;
        // A second name for the same file must not displace the requested input in the
        // registration record. Only fall back to file identity for an external name.
        auto reference = std::find(frames.begin(), frames.end(), *options.reference);
        if (reference == frames.end() && !snapshots.contains(*options.reference)) {
            reference = std::find_if(frames.begin(), frames.end(), [&](const auto& file) {
                return !snapshots.contains(file) && same_file(file, *options.reference);
            });
        }
        if (reference != frames.end()) {
            report.reference_index = static_cast<std::size_t>(reference - frames.begin());
        }
        report.reference_reason = "given";
        Image storage;
        const ExecutionContext all = on_threads(threads);
        const Image& image = io.read(*options.reference, storage, all);
        reference_stars = measure_stars(image, options.detection, all);
        report.reference_star_count = reference_stars.stars.size();
        if (reference_stars.stars.size() > kept_stars) {
            reference_stars.stars.resize(kept_stars);
        }
        if (reference_stars.stars.empty()) {
            throw ProcessError(detail::path_text(report.reference) +
                               ": no stars were found in it, so it cannot serve as the reference");
        }
        reference_width = image.width();
        reference_height = image.height();
        reference_metadata = snapshots.contains(report.reference)
                                 ? snapshots.at(report.reference).metadata
                                 : image.metadata();
        if (report.reference_index) {
            measured[*report.reference_index] = reference_stars;
            report.frames[*report.reference_index].star_count = report.reference_star_count;
            report.frames[*report.reference_index].measured = true;
        }
    } else {
        // Every frame is measured first, and the reference chosen from the measurements.
        registration_start = 0.4;
        for_each_frame(context.part(0.0, registration_start),
                       [&](std::size_t i, RegisteredFrame& frame,
                           detail::ThreadShares::Place& place) {
                           const ExecutionContext inner = on_threads(place.renew());
                           Image storage;
                           measure(i, io.read(frame.input, storage, inner), inner);
                       });
        if (stop.load()) {
            return finish();
        }
        std::vector<ReferenceCandidate> candidates(frames.size());
        for (std::size_t i = 0; i < frames.size(); ++i) {
            if (report.frames[i].measured) {
                candidates[i] = {report.frames[i].star_count, measured[i].median_fwhm,
                                 measured[i].median_elongation};
            }
        }
        const std::optional<std::size_t> chosen = choose_reference(candidates);
        if (!chosen) {
            for (RegisteredFrame& frame : report.frames) {
                if (frame.measured) {
                    fail(frame, detail::path_text(frame.input) +
                                    ": no stars were found, and no frame has stars to serve as "
                                    "the reference");
                }
            }
            return finish();
        }
        report.reference_index = *chosen;
        report.reference = frames[*chosen];
        reference_stars = measured[*chosen];
        report.reference_star_count = report.frames[*chosen].star_count;
        std::size_t most = 0;
        for (const ReferenceCandidate& candidate : candidates) {
            most = std::max(most, candidate.stars);
        }
        report.reference_reason =
            "chosen: the smallest median FWHM (" +
            detail::number_text(reference_stars.median_fwhm) +
            " pixels) of the frames with at least three quarters of the most stars (" +
            std::to_string(most) + ")";
        ImageFileInfo info = io.inspect(frames[*chosen]);
        reference_width = info.width;
        reference_height = info.height;
        reference_metadata = std::move(info.metadata);
    }
    report.reference_stars = summary_of(reference_stars);
    // With align_channels, the stars the channels of colour frames are aligned onto: those of
    // the reference's green (a channel, or the greens of a colour mosaic), or all of a reference
    // that is neither.
    StarMeasurement target_stars;
    std::size_t target_found = 0;
    bool target_is_green = false;
    if (options.align_channels) {
        Image storage;
        const ExecutionContext all = on_threads(threads);
        const Image& image = io.read(report.reference, storage, all);
        const std::optional<CfaPattern> mosaic = mosaic_pattern(image, report.reference);
        target_is_green = image.channels() == colour_channels || mosaic.has_value();
        if (target_is_green) {
            std::tie(target_stars, target_found) =
                measure_channel(image, mosaic, target_channel, options.detection, all);
        } else {
            target_stars = reference_stars;
            target_found = report.reference_star_count;
        }
    }
    // The channels of a colour frame or a colour mosaic against its transformation, measured
    // and fitted; the reference's green is the target itself.
    const auto align_channels_of = [&](const Image& image, RegisteredFrame& frame,
                                       const ExecutionContext& inner) {
        if (!options.align_channels) {
            return;
        }
        const std::optional<CfaPattern> mosaic = mosaic_pattern(image, frame.input);
        if (image.channels() != colour_channels && !mosaic) {
            return;
        }
        frame.channels.resize(colour_channels);
        for (std::size_t c = 0; c < colour_channels; ++c) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            std::pair<StarMeasurement, std::size_t> stars;
            if (frame.is_reference && target_is_green && c == target_channel) {
                stars = {target_stars, target_found};
            } else {
                stars = measure_channel(image, mosaic, c, options.detection, inner);
            }
            frame.channels[c] = fit_channel(target_stars, stars.first, frame.transform,
                                            image.width(), image.height(), options.matching);
            frame.channels[c].stars = stars.second;
            if (frame.is_reference && target_is_green && c == target_channel) {
                // The target itself, which the fit finds up to rounding: kept exactly.
                frame.channels[c].shift_x = 0.0;
                frame.channels[c].shift_y = 0.0;
                frame.channels[c].scale = 1.0;
                frame.channels[c].shift_error = 0.0;
                frame.channels[c].scale_error = 0.0;
                frame.channels[c].rms_residual = 0.0;
            }
            if (frame.channels[c].fit == ChannelAlignment::Fit::none) {
                frame.warnings.push_back(
                    detail::path_text(frame.input) + ": its " + channel_name(c) + " channel has " +
                    std::to_string(stars.second) + " stars, too few to align it by itself (" +
                    std::to_string(frame.channels[c].pairs) +
                    " pairs); it keeps the frame's transformation");
            }
        }
    };
    const auto channel_transforms = [&](const RegisteredFrame& frame, const Image& image) {
        std::vector<FrameTransform> transforms;
        for (const ChannelAlignment& channel : frame.channels) {
            transforms.push_back(
                channel_transform(frame.transform, channel, image.width(), image.height()));
        }
        return transforms;
    };
    std::vector<HeaderKeyword> reference_coordinates;
    for (const HeaderKeyword& keyword : reference_metadata.keywords) {
        if (is_world_coordinate_keyword(keyword.name)) {
            reference_coordinates.push_back(keyword);
        }
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    report.reference_width = reference_width;
    report.reference_height = reference_height;

    if (files) {
        std::error_code error;
        std::filesystem::create_directories(output.directory, error);
        if (error || !std::filesystem::is_directory(output.directory)) {
            throw ProcessError("cannot make the folder " + detail::path_text(output.directory) +
                               " for the results" +
                               (error ? ": " + error.message() : std::string()));
        }
    }

    SaveOptions save_options;
    save_options.replace_existing = output.overwrite;
    save_options.sample_format = SampleFormat::float32;
    const std::string reference_name = file_name(report.reference);
    const ResamplingOptions resampling{options.interpolation, options.ringing_limit};
    const FrameAcceptance& acceptance = options.acceptance;
    // Whether a frame was resampled, for the warning about undersampled stars.
    std::atomic<bool> resampled{false};
    std::atomic<bool> mosaics{false};
    // The device, if the context names one, for the frames that are resampled: its memory is
    // reserved for frames of the reference's size.
    std::optional<detail::DeviceResampling> device;
    std::atomic<std::size_t> device_frames{0};
    if (context.gpu.device != nullptr && make_images) {
        std::size_t channels = 1;
        try {
            channels = options.align_channels ? 1 : io.inspect(first).channels;
        } catch (const ImageIoError&) {
            // Reported with the frame.
        }
        device.emplace(context, options.interpolation, reference_width, reference_height, channels,
                       std::min(at_once, frames.size()));
    }
    const auto on_device = [&](const auto& resample_on) {
        detail::FrameOnDevice on{.device = device ? &*device : nullptr};
        Image image = resample_on(on);
        if (on.passes > 0 && on.left == 0) {
            ++device_frames;
        }
        resampled.store(true);
        return image;
    };
    for_each_frame(context.part(registration_start, 1.0), [&](std::size_t i,
                                                              RegisteredFrame& frame,
                                                              detail::ThreadShares::Place& place) {
        if (write && !output.overwrite && std::filesystem::exists(frame.output)) {
            throw ProcessError("the result " + detail::path_text(frame.output) +
                               " exists already; allow overwriting to replace it");
        }
        ExecutionContext inner = on_threads(place.renew());
        // Without results to write, a frame measured already is not read again.
        Image storage;
        const Image& image = make_images || !frame.measured || options.align_channels
                                 ? io.read(frame.input, storage, inner)
                                 : storage;
        const auto snapshot = snapshots.find(frame.input);
        if (!frame.measured) {
            measure(i, image, inner);
        }
        frame.is_reference = report.reference_index && *report.reference_index == i;
        const std::string name = detail::path_text(frame.input);
        std::vector<std::string> history{"Starbench register: onto " + reference_name};
        Image result;
        if (frame.is_reference) {
            frame.transform = FrameTransform::identity(options.matching.model);
            frame.summary = summarise_transform(frame.transform, reference_width, reference_height);
            frame.pairs = frame.star_count;
            inner.thread_limit = place.renew();
            align_channels_of(image, frame, inner);
            if (frame.channels.empty() || image.channels() != frame.channels.size()) {
                // A colour mosaic keeps its channels' shifts and scales for drizzle only.
                history.emplace_back("the reference itself, written as it is");
                for (std::size_t c = 0; c < frame.channels.size(); ++c) {
                    history.push_back("mosaic " + channel_history(c, frame.channels[c]));
                }
                if (make_images) {
                    result = snapshot == snapshots.end() ? std::move(storage) : Image(image);
                }
            } else {
                history.emplace_back("the reference, its channels aligned each by itself onto "
                                     "its green channel");
                for (std::size_t c = 0; c < frame.channels.size(); ++c) {
                    history.push_back(channel_history(c, frame.channels[c]));
                }
                if (make_images) {
                    result = on_device([&](detail::FrameOnDevice& on) {
                        return detail::resample_channels_shared(
                            image, channel_transforms(frame, image), reference_width,
                            reference_height, resampling, inner, on);
                    });
                }
                storage = Image();
            }
        } else {
            // The limits on the frame's stars, before the matching.
            if (acceptance.minimum_stars > 0 && frame.star_count < acceptance.minimum_stars) {
                throw FrameRejected(name + ": left out, " + std::to_string(frame.star_count) +
                                    " stars were found and at least " +
                                    std::to_string(acceptance.minimum_stars) + " are asked for");
            }
            const double fwhm = measured[i].median_fwhm;
            if (acceptance.maximum_fwhm_ratio > 0.0 && std::isfinite(fwhm) &&
                std::isfinite(reference_stars.median_fwhm) &&
                fwhm > acceptance.maximum_fwhm_ratio * reference_stars.median_fwhm) {
                throw FrameRejected(
                    name + ": left out, its stars are " +
                    rounded_text(fwhm / reference_stars.median_fwhm, 1e-3) +
                    " times as wide as the reference's, more than the largest ratio " +
                    detail::number_text(acceptance.maximum_fwhm_ratio));
            }
            const double elongation = measured[i].median_elongation;
            if (acceptance.maximum_elongation > 0.0 && std::isfinite(elongation) &&
                elongation > acceptance.maximum_elongation) {
                throw FrameRejected(name + ": left out, the median elongation of its stars " +
                                    rounded_text(elongation, 1e-3) + " is above the largest " +
                                    detail::number_text(acceptance.maximum_elongation));
            }
            StarMatch match;
            try {
                match = match_stars(reference_stars, measured[i], options.matching);
            } catch (const ParameterError&) {
                throw;
            } catch (const ProcessError& failure) {
                throw ProcessError(name + ": " + failure.what());
            }
            frame.transform = match.transform;
            frame.summary = summarise_transform(match.transform, reference_width, reference_height);
            frame.pairs = match.pairs.size();
            frame.rms_residual = match.rms_residual;
            frame.max_residual = match.max_residual;
            frame.rms_without_distortion = match.rms_without_distortion;
            if (acceptance.maximum_rms_residual > 0.0 &&
                match.rms_residual > acceptance.maximum_rms_residual) {
                throw FrameRejected(name + ": left out, the residual of its pairs (RMS " +
                                    rounded_text(match.rms_residual, 1e-3) +
                                    " px) is above the largest " +
                                    detail::number_text(acceptance.maximum_rms_residual) + " px");
            }
            // Threads may have become free since the measurement.
            inner.thread_limit = place.renew();
            align_channels_of(image, frame, inner);
            if (make_images) {
                // A colour mosaic is resampled as a whole; its channels' shifts and scales are
                // for drizzle, which drops each colour by itself.
                result = on_device([&](detail::FrameOnDevice& on) {
                    return frame.channels.empty() || image.channels() != frame.channels.size()
                               ? detail::resample_frame_shared(image, match.transform,
                                                               reference_width, reference_height,
                                                               resampling, inner, on)
                               : detail::resample_channels_shared(
                                     image, channel_transforms(frame, image), reference_width,
                                     reference_height, resampling, inner, on);
                });
            }
            const bool mosaic = !frame.channels.empty() && image.channels() == 1;
            storage = Image();
            for (std::string& entry : match_history(match, frame.summary, resampling)) {
                history.push_back(std::move(entry));
            }
            if (!frame.channels.empty()) {
                history.emplace_back(
                    std::string(mosaic ? "colours of the mosaic measured each by itself (the "
                                         "frame resampled as a whole)"
                                       : "channels aligned each by itself") +
                    " onto the reference's " + std::string(target_is_green ? "green" : "stars"));
                for (std::size_t c = 0; c < frame.channels.size(); ++c) {
                    history.push_back(channel_history(c, frame.channels[c]));
                }
            }
            if (make_images && snapshot != snapshots.end()) {
                result.metadata() = snapshot->second.metadata;
            }
            // The record of the area all frames cover of a stack registered onto another grid
            // no longer holds.
            std::erase_if(result.metadata().keywords, [](const HeaderKeyword& keyword) {
                return is_world_coordinate_keyword(keyword.name) ||
                       is_common_area_keyword(keyword.name);
            });
            for (const HeaderKeyword& keyword : reference_coordinates) {
                result.metadata().keywords.push_back(keyword);
            }
            detail::follow_pixel_size(result.metadata(), match.transform, frame.summary,
                                      reference_width, reference_height);
            for (std::string& warning : match_warnings(name, match, frame.summary)) {
                frame.warnings.push_back(std::move(warning));
            }
        }
        if (frame.star_count < few_stars) {
            frame.warnings.push_back(detail::path_text(frame.input) + ": only " +
                                     std::to_string(frame.star_count) + " stars were found");
        }
        if (std::isfinite(measured[i].median_fwhm) && std::isfinite(reference_stars.median_fwhm) &&
            measured[i].median_fwhm > wide_stars * reference_stars.median_fwhm) {
            frame.warnings.push_back(
                detail::path_text(frame.input) + ": its stars are " +
                detail::number_text(measured[i].median_fwhm / reference_stars.median_fwhm) +
                " times as wide as the reference's");
        }
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        if (make_images) {
            if (frame.is_reference && snapshot != snapshots.end()) {
                result.metadata() = snapshot->second.metadata;
            }
            for (std::string& entry : history) {
                result.metadata().keywords.push_back(
                    {"HISTORY", std::monostate{}, std::move(entry)});
            }
        }
        if (make_images && drop_colour_pattern(result)) {
            mosaics.store(true);
        }
        if (write) {
            SaveOptions options_for_frame = save_options;
            options_for_frame.format =
                frame.output.extension() == ".xisf" ? FileFormat::xisf : FileFormat::fits;
            detail::save_frame(output.before_publish, result, frame.output, options_for_frame);
        }
        if (io.receive) {
            const auto target = write ? frame.output
                                    : output_path(frame.input, output, snapshot != snapshots.end());
            io.receive(i, target, output.return_images ? Image(result) : std::move(result));
        }
        if (output.return_images) {
            report.images[i] = std::make_shared<Image>(std::move(result));
        }
        frame.status = RegisteredFrame::Status::registered;
    });
    if (device) {
        report.device_frames = device_frames.load();
        if (report.device_frames > 0) {
            report.device = context.gpu.device->info().name;
        }
        if (resampled.load()) {
            report.device_note = device->note();
        }
        device.reset();
    }
    if (resampled.load()) {
        if (auto warning = undersampled_warning(reference_stars.median_fwhm)) {
            report.warnings.push_back(std::move(*warning));
        }
    }
    report.mosaics = mosaics.load();
    if (report.mosaics) {
        report.warnings.emplace_back(mosaic_warning);
    }
    return finish();
}

ImageAlignment align_image(const Image& reference, const Image& image,
                           const RegistrationOptions& options, const ExecutionContext& context) {
    if (interpolation_identifier(options.interpolation).empty()) {
        throw ParameterError("interpolation",
                             "the interpolation must be nearest, bilinear, bicubic or lanczos3");
    }
    check_detection(options.detection);
    check_matching(options.matching);
    check_ringing_limit(options.ringing_limit);
    ImageAlignment alignment;
    StarMeasurement reference_stars =
        measure_stars(reference, options.detection, context.part(0.0, 0.3));
    StarMeasurement image_stars = measure_stars(image, options.detection, context.part(0.3, 0.6));
    alignment.reference_star_count = reference_stars.stars.size();
    alignment.image_star_count = image_stars.stars.size();
    for (StarMeasurement* stars : {&reference_stars, &image_stars}) {
        if (stars->stars.size() > kept_stars) {
            stars->stars.resize(kept_stars);
        }
    }
    try {
        alignment.match = match_stars(reference_stars, image_stars, options.matching);
    } catch (const ParameterError&) {
        throw;
    } catch (const ProcessError& failure) {
        throw ProcessError(std::string("the image cannot be aligned onto the reference: ") +
                           failure.what());
    }
    alignment.reference_stars = summary_of(reference_stars);
    alignment.image_stars = summary_of(image_stars);
    alignment.summary =
        summarise_transform(alignment.match.transform, reference.width(), reference.height());
    const ResamplingOptions resampling{options.interpolation, options.ringing_limit};
    alignment.image = resample_frame(image, alignment.match.transform, reference.width(),
                                     reference.height(), resampling, context.part(0.6, 1.0));
    auto& keywords = alignment.image.metadata().keywords;
    std::erase_if(keywords, [](const HeaderKeyword& keyword) {
        return is_world_coordinate_keyword(keyword.name) || is_common_area_keyword(keyword.name);
    });
    for (const HeaderKeyword& keyword : reference.metadata().keywords) {
        if (is_world_coordinate_keyword(keyword.name)) {
            keywords.push_back(keyword);
        }
    }
    detail::follow_pixel_size(alignment.image.metadata(), alignment.match.transform,
                              alignment.summary, reference.width(), reference.height());
    keywords.push_back({"HISTORY", std::monostate{}, "Starbench align: onto a reference image"});
    for (std::string& entry : match_history(alignment.match, alignment.summary, resampling)) {
        keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    alignment.warnings = match_warnings("the image", alignment.match, alignment.summary);
    if (drop_colour_pattern(alignment.image)) {
        alignment.warnings.emplace_back(mosaic_warning);
    }
    if (auto warning = undersampled_warning(reference_stars.median_fwhm)) {
        alignment.warnings.push_back(std::move(*warning));
    }
    if (std::isfinite(image_stars.median_fwhm) && std::isfinite(reference_stars.median_fwhm) &&
        image_stars.median_fwhm > wide_stars * reference_stars.median_fwhm) {
        alignment.warnings.push_back(
            "the image: its stars are " +
            detail::number_text(image_stars.median_fwhm / reference_stars.median_fwhm) +
            " times as wide as the reference's");
    }
    context.report_progress(1.0);
    return alignment;
}

} // namespace starbench
