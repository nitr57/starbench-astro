// SPDX-License-Identifier: GPL-3.0-or-later

// Transforms of layers (starbench/layer_transform.h) and Document::transform_layer.

#include "document/document_implementation.h"
#include "process/parallel.h"
#include "sampling/clamped_light.h"
#include "sampling/interpolation.h"

#include <starbench/document.h>
#include <starbench/layer_transform.h>
#include <starbench/selection_shape.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

namespace {

using detail::axis_taps;
using detail::interpolate;
using detail::Taps;

/// Rows of the result per block of the loop over the image.
constexpr std::size_t rows_per_block = 4;
/// The share of the progress that the coverage of the frame takes.
constexpr double coverage_share = 0.1;
/// "°" in UTF-8, written as bytes so that the source stays ASCII for every compiler.
constexpr const char* degree_sign = "\xC2\xB0";

constexpr Interpolation interpolations[] = {Interpolation::nearest, Interpolation::bilinear,
                                            Interpolation::bicubic, Interpolation::lanczos3};

std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// The cosine and sine of an angle in degrees, exact at multiples of 90 degrees.
struct Turn {
    double cos = 1.0;
    double sin = 0.0;
    /// The angle within 0 (inclusive) to 360 degrees.
    double degrees = 0.0;
    /// The number of quarter turns, if the angle is a multiple of 90 degrees.
    std::optional<int> quarters;
};

Turn turn_of(double degrees) {
    double angle = std::fmod(degrees, 360.0);
    if (angle < 0.0) {
        angle += 360.0;
    }
    if (angle >= 360.0) {
        // A tiny negative angle can round up to a whole turn.
        angle = 0.0;
    }
    Turn turn;
    turn.degrees = angle;
    if (angle == 0.0) {
        turn.quarters = 0;
    } else if (angle == 90.0) {
        turn = Turn{.cos = 0.0, .sin = 1.0, .degrees = angle, .quarters = 1};
    } else if (angle == 180.0) {
        turn = Turn{.cos = -1.0, .sin = 0.0, .degrees = angle, .quarters = 2};
    } else if (angle == 270.0) {
        turn = Turn{.cos = 0.0, .sin = -1.0, .degrees = angle, .quarters = 3};
    } else {
        const double radians = angle * std::numbers::pi / 180.0;
        turn.cos = std::cos(radians);
        turn.sin = std::sin(radians);
    }
    return turn;
}

/// The map of a transform in an image: T(q) = pivot + forward (q - pivot) + d, and its inverse
/// T^-1(p) = pivot + inverse (p - pivot - d) (see the top of starbench/layer_transform.h).
struct Mapping {
    ShapePoint pivot;
    double dx = 0.0;
    double dy = 0.0;
    /// R(a) S, row by row.
    std::array<double, 4> forward{};
    /// S^-1 R(-a), row by row.
    std::array<double, 4> inverse{};
    Turn turn;

    Mapping(const LayerTransform& transform, std::size_t width, std::size_t height)
        : pivot(transform_pivot(transform, width, height)), dx(transform.dx), dy(transform.dy),
          turn(turn_of(transform.rotation)) {
        const double sx = transform.scale_x;
        const double sy = transform.scale_y;
        forward = {turn.cos * sx, -turn.sin * sy, turn.sin * sx, turn.cos * sy};
        inverse = {turn.cos / sx, turn.sin / sx, -turn.sin / sy, turn.cos / sy};
    }

    [[nodiscard]] ShapePoint to(ShapePoint q) const noexcept {
        const double x = q.x - pivot.x;
        const double y = q.y - pivot.y;
        return {pivot.x + (forward[0] * x + forward[1] * y) + dx,
                pivot.y + (forward[2] * x + forward[3] * y) + dy};
    }

    [[nodiscard]] ShapePoint from(ShapePoint p) const noexcept {
        const double x = p.x - pivot.x - dx;
        const double y = p.y - pivot.y - dy;
        return {pivot.x + (inverse[0] * x + inverse[1] * y),
                pivot.y + (inverse[2] * x + inverse[3] * y)};
    }
};

/// The pixel centres of an exact transform: the source pixel of pixel (i, j) is
/// (x0 + xx i + xy j, y0 + yx i + yy j), with the parts of the inverse as whole numbers.
struct ExactMapping {
    std::int64_t x0 = 0;
    std::int64_t y0 = 0;
    std::int64_t xx = 0;
    std::int64_t xy = 0;
    std::int64_t yx = 0;
    std::int64_t yy = 0;
};

/// The whole-number mapping if the transform takes pixel centres to pixel centres.
std::optional<ExactMapping> exact_mapping(const LayerTransform& transform, std::size_t width,
                                          std::size_t height) {
    if (std::abs(transform.scale_x) != 1.0 || std::abs(transform.scale_y) != 1.0) {
        return std::nullopt;
    }
    const Mapping mapping(transform, width, height);
    if (!mapping.turn.quarters) {
        return std::nullopt;
    }
    const ShapePoint first = mapping.from({0.5, 0.5});
    const double x0 = first.x - 0.5;
    const double y0 = first.y - 0.5;
    // Within the range of the checked numbers, far within that of a 64-bit integer.
    constexpr double limit = 1e15;
    if (x0 != std::floor(x0) || y0 != std::floor(y0) || std::abs(x0) > limit ||
        std::abs(y0) > limit) {
        return std::nullopt;
    }
    const auto whole = [](double value) { return static_cast<std::int64_t>(value); };
    return ExactMapping{.x0 = whole(x0),
                        .y0 = whole(y0),
                        .xx = whole(mapping.inverse[0]),
                        .xy = whole(mapping.inverse[1]),
                        .yx = whole(mapping.inverse[2]),
                        .yy = whole(mapping.inverse[3])};
}

/// The shape of the layer's frame after the transform: a rectangle at multiples of 90 degrees,
/// where its coverage is exact, otherwise the polygon of its corners.
SelectionShape frame_shape(const LayerTransform& transform, std::size_t width, std::size_t height) {
    const std::array<ShapePoint, 4> corners = transformed_frame(transform, width, height);
    if (turn_of(transform.rotation).quarters) {
        double left = corners[0].x;
        double right = corners[0].x;
        double top = corners[0].y;
        double bottom = corners[0].y;
        for (const ShapePoint& corner : corners) {
            left = std::min(left, corner.x);
            right = std::max(right, corner.x);
            top = std::min(top, corner.y);
            bottom = std::max(bottom, corner.y);
        }
        return SelectionShape::rectangle(left, top, right, bottom);
    }
    return SelectionShape::polygon({corners.begin(), corners.end()});
}

/// Whether the layer at the position is the document's only pixel layer: then its pixels are
/// the image's, and the image's astrometric solution moves with them.
bool only_pixel_layer(const detail::DocumentState& state, std::size_t position) {
    for (std::size_t i = 0; i < state.layers.size(); ++i) {
        if (i != position && state.layers[i]->kind() == LayerKind::pixel) {
            return false;
        }
    }
    return true;
}

/// The astrometric solution of the metadata after a transform of a pixel layer. When the layer
/// is the only one with pixels, the whole image moved and the solution moves with it, exactly
/// (with_pixels_moved). Otherwise the layer's pixels no longer lie where the solution says
/// while the others' still do, and a wrong solution is worse than none: it is removed, as are
/// world coordinate keywords that cannot be read and so cannot be moved.
void moved_solution(ImageMetadata& metadata, const Mapping& mapping, bool whole_image) {
    const auto solution = read_world_coordinates(metadata).solution;
    if (!whole_image || !solution) {
        remove_world_coordinates(metadata);
        return;
    }
    const ShapePoint origin = mapping.to({0.0, 0.0});
    write_world_coordinates(metadata,
                            with_pixels_moved(*solution, mapping.forward, {origin.x, origin.y}));
}

} // namespace

std::span<const Interpolation> all_interpolations() noexcept { return interpolations; }

std::string_view interpolation_identifier(Interpolation interpolation) noexcept {
    switch (interpolation) {
    case Interpolation::nearest:
        return "nearest";
    case Interpolation::bilinear:
        return "bilinear";
    case Interpolation::bicubic:
        return "bicubic";
    case Interpolation::lanczos3:
        return "lanczos3";
    }
    return {};
}

std::string_view interpolation_name(Interpolation interpolation) noexcept {
    switch (interpolation) {
    case Interpolation::nearest:
        return "Nearest neighbour";
    case Interpolation::bilinear:
        return "Bilinear";
    case Interpolation::bicubic:
        return "Bicubic";
    case Interpolation::lanczos3:
        return "Lanczos-3";
    }
    return {};
}

std::optional<Interpolation> find_interpolation(std::string_view identifier) noexcept {
    for (const Interpolation interpolation : interpolations) {
        if (interpolation_identifier(interpolation) == identifier) {
            return interpolation;
        }
    }
    return std::nullopt;
}

LayerTransform LayerTransform::translation(double x, double y) {
    LayerTransform transform;
    transform.dx = x;
    transform.dy = y;
    return transform;
}

LayerTransform LayerTransform::flip(bool horizontally) {
    LayerTransform transform;
    (horizontally ? transform.scale_x : transform.scale_y) = -1.0;
    return transform;
}

LayerTransform LayerTransform::rotation_by(double degrees) {
    LayerTransform transform;
    transform.rotation = degrees;
    return transform;
}

std::optional<std::string> layer_transform_problem(const LayerTransform& transform) {
    const struct {
        const char* name;
        double value;
    } offsets[] = {{"horizontal move", transform.dx},
                   {"vertical move", transform.dy},
                   {"pivot's x", transform.pivot ? transform.pivot->x : 0.0},
                   {"pivot's y", transform.pivot ? transform.pivot->y : 0.0}};
    for (const auto& offset : offsets) {
        if (!std::isfinite(offset.value) || std::abs(offset.value) > largest_shape_coordinate) {
            return "The " + std::string(offset.name) + " of the transform is " +
                   number_text(offset.value) +
                   "; it must be a finite number of pixels from -1e9 to 1e9.";
        }
    }
    const struct {
        const char* name;
        double value;
    } scales[] = {{"width", transform.scale_x}, {"height", transform.scale_y}};
    for (const auto& scale : scales) {
        const double magnitude = std::abs(scale.value);
        if (!(magnitude >= smallest_layer_scale && magnitude <= largest_layer_scale)) {
            return "The scale of the " + std::string(scale.name) + " is " +
                   number_text(scale.value * 100.0) +
                   " %; it must be from 1 % to 10000 %, or from -1 % to -10000 % to flip the "
                   "layer.";
        }
    }
    if (!std::isfinite(transform.rotation)) {
        return "The rotation of the transform is " + number_text(transform.rotation) +
               "; it must be a finite number of degrees.";
    }
    return std::nullopt;
}

bool is_identity(const LayerTransform& transform) noexcept {
    return transform.dx == 0.0 && transform.dy == 0.0 && transform.scale_x == 1.0 &&
           transform.scale_y == 1.0 && std::isfinite(transform.rotation) &&
           turn_of(transform.rotation).quarters == 0;
}

ShapePoint transform_pivot(const LayerTransform& transform, std::size_t width,
                           std::size_t height) noexcept {
    if (transform.pivot) {
        return *transform.pivot;
    }
    const std::optional<int> quarters =
        std::isfinite(transform.rotation) ? turn_of(transform.rotation).quarters : std::nullopt;
    if (quarters && *quarters % 2 == 1 && width % 2 != height % 2) {
        return {static_cast<double>(width / 2), static_cast<double>(height / 2)};
    }
    return {static_cast<double>(width) / 2.0, static_cast<double>(height) / 2.0};
}

ShapePoint transform_point(const LayerTransform& transform, ShapePoint point, std::size_t width,
                           std::size_t height) noexcept {
    return Mapping(transform, width, height).to(point);
}

std::array<ShapePoint, 4> transformed_frame(const LayerTransform& transform, std::size_t width,
                                            std::size_t height) noexcept {
    const Mapping mapping(transform, width, height);
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    return {mapping.to({0.0, 0.0}), mapping.to({w, 0.0}), mapping.to({w, h}), mapping.to({0.0, h})};
}

bool transform_is_exact(const LayerTransform& transform, std::size_t width,
                        std::size_t height) noexcept {
    return exact_mapping(transform, width, height).has_value();
}

std::string layer_transform_description(const LayerTransform& transform, std::string_view label) {
    const std::string layer = "the layer " + std::string(label);
    const Turn turn = turn_of(transform.rotation);
    // The angle from -180 (exclusive) to 180 degrees.
    const double angle = turn.degrees > 180.0 ? turn.degrees - 360.0 : turn.degrees;
    const bool moved = transform.dx != 0.0 || transform.dy != 0.0;
    const bool scaled = std::abs(transform.scale_x) != 1.0 || std::abs(transform.scale_y) != 1.0;
    const bool flipped_x = transform.scale_x < 0.0;
    const bool flipped_y = transform.scale_y < 0.0;
    const bool rotated = turn.quarters != 0;
    const std::string by = "(" + number_text(transform.dx) + ", " + number_text(transform.dy) + ")";
    if (!scaled && !flipped_x && !flipped_y && !rotated) {
        return "Move " + layer + " by " + by;
    }
    if (!moved && !scaled && !rotated && flipped_x != flipped_y) {
        return "Flip " + layer + (flipped_x ? " horizontally" : " vertically");
    }
    if (!moved && !scaled && !flipped_x && !flipped_y) {
        if (angle == 180.0) {
            return "Rotate " + layer + " by 180" + degree_sign;
        }
        return "Rotate " + layer + " by " + number_text(std::abs(angle)) + degree_sign +
               (angle > 0.0 ? " clockwise" : " anticlockwise");
    }
    const auto percent = [](double scale) { return number_text(std::abs(scale) * 100.0) + " %"; };
    std::vector<std::string> parts;
    if (scaled) {
        if (std::abs(transform.scale_x) == std::abs(transform.scale_y)) {
            parts.push_back("scale " + percent(transform.scale_x));
        } else {
            parts.push_back("width " + percent(transform.scale_x));
            parts.push_back("height " + percent(transform.scale_y));
        }
    }
    if (flipped_x && flipped_y) {
        parts.emplace_back("flipped horizontally and vertically");
    } else if (flipped_x) {
        parts.emplace_back("flipped horizontally");
    } else if (flipped_y) {
        parts.emplace_back("flipped vertically");
    }
    if (rotated) {
        parts.push_back("rotation " + number_text(angle) + degree_sign);
    }
    if (moved) {
        parts.push_back("moved by " + by);
    }
    std::string description = "Transform " + layer + " (";
    for (std::size_t i = 0; i < parts.size(); ++i) {
        description += (i > 0 ? ", " : "") + parts[i];
    }
    return description + ")";
}

bool Document::transform_layer(LayerId id, const LayerTransform& transform,
                               Interpolation interpolation, const ExecutionContext& context) {
    Implementation& self = implementation();
    if (const auto problem = layer_transform_problem(transform)) {
        throw DocumentError(*problem);
    }
    if (interpolation_identifier(interpolation).empty()) {
        throw DocumentError("The interpolation of a transform must be nearest, bilinear, bicubic "
                            "or lanczos3.");
    }
    detail::DocumentState state = self.current();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *state.layers[position];
    const std::string label = self.layer_label(layer);
    const bool pixel_layer = layer.kind() == LayerKind::pixel;
    if (layer.kind() == LayerKind::group) {
        throw DocumentError("The layer " + label +
                            " is a group: a transform acts on one layer, and moving the layers "
                            "of a group together is not possible. Transform the layers in it one "
                            "by one.");
    }
    if (!pixel_layer && !layer.mask()) {
        throw DocumentError("The layer " + label +
                            " is an adjustment layer without a mask: it has no pixels of its own, "
                            "so moving it would change nothing. Add a mask to it to move the "
                            "area where it acts.");
    }
    if (is_identity(transform)) {
        return false;
    }
    const std::size_t width = state.width;
    const std::size_t height = state.height;
    const SelectionShape frame = frame_shape(transform, width, height);
    if (shape_problem(frame)) {
        throw DocumentError("The transform takes the layer " + label +
                            " too far: the corners of its frame must stay within 1e9 pixels of "
                            "the image.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    auto coverage = std::make_shared<Image>(
        shape_coverage(frame, width, height, context.part(0.0, coverage_share)));
    const Mapping mapping(transform, width, height);
    const std::optional<ExactMapping> exact = exact_mapping(transform, width, height);
    const bool bottom_without_mask = pixel_layer && position == 0 && !layer.mask();
    const std::size_t channels = state.channels;
    const std::size_t plane = width * height;

    std::optional<Image> pixels;
    if (pixel_layer) {
        pixels = Image::uninitialized(width, height, channels);
    }
    std::optional<Image> mask;
    if (layer.mask()) {
        mask = Image::uninitialized(width, height, 1);
    }
    const float* source_pixels = pixel_layer ? layer.pixels()->samples().data() : nullptr;
    const float* source_mask = layer.mask() ? layer.mask()->samples().data() : nullptr;
    float* result_pixels = pixels ? pixels->samples().data() : nullptr;
    float* result_mask = mask ? mask->samples().data() : nullptr;
    const float* cover = coverage->samples().data();
    const double widen_x = interpolation == Interpolation::nearest
                               ? 1.0
                               : std::max(1.0, 1.0 / std::abs(transform.scale_x));
    const double widen_y = interpolation == Interpolation::nearest
                               ? 1.0
                               : std::max(1.0, 1.0 / std::abs(transform.scale_y));
    const bool clamp =
        interpolation == Interpolation::bicubic || interpolation == Interpolation::lanczos3;
    const auto value_at = [clamp, width](const float* source, const Taps& columns,
                                         const Taps& rows) {
        return clamp ? interpolate<true>(source, width, columns, rows)
                     : interpolate<false>(source, width, columns, rows);
    };
    std::atomic<bool> uncovered{false};
    // The light the clamp changes at the pixels, given back after the first pass (sampling/
    // clamped_light.h); the exact cases copy every sample. Until then the pixels the layer no
    // longer covers are NaN and the bottom layer's are not yet mixed with black, so that the
    // light is given back among the interpolated values alone. The mask is a weight, not light,
    // and keeps the plain clamp.
    std::optional<detail::ClampedLight> clamped;
    if (clamp && !exact && pixel_layer) {
        clamped.emplace(width, height, channels);
    }
    const double interpolated_end = clamped ? 0.95 : 1.0;

    detail::parallel_for(
        height, rows_per_block, context.part(coverage_share, interpolated_end),
        [&](std::size_t begin, std::size_t end) {
            Taps columns;
            Taps rows;
            bool any_uncovered = false;
            for (std::size_t j = begin; j < end; ++j) {
                for (std::size_t i = 0; i < width; ++i) {
                    const std::size_t pixel = j * width + i;
                    double c = cover[pixel];
                    std::optional<std::size_t> from;
                    if (exact && c > 0.0) {
                        const auto ii = static_cast<std::int64_t>(i);
                        const auto jj = static_cast<std::int64_t>(j);
                        const std::int64_t x = exact->x0 + exact->xx * ii + exact->xy * jj;
                        const std::int64_t y = exact->y0 + exact->yx * ii + exact->yy * jj;
                        if (x >= 0 && y >= 0 && static_cast<std::uint64_t>(x) < width &&
                            static_cast<std::uint64_t>(y) < height) {
                            from =
                                static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x);
                        } else {
                            c = 0.0;
                        }
                    }
                    if (c < 1.0) {
                        any_uncovered = true;
                    }
                    if (c <= 0.0) {
                        const float none = clamped ? std::numeric_limits<float>::quiet_NaN() : 0.0F;
                        for (std::size_t channel = 0;
                             result_pixels != nullptr && channel < channels; ++channel) {
                            result_pixels[channel * plane + pixel] = none;
                        }
                        if (result_mask != nullptr) {
                            result_mask[pixel] = 0.0F;
                        }
                        continue;
                    }
                    if (from) {
                        // Exact: c is 1, the samples are copied as they are.
                        for (std::size_t channel = 0;
                             result_pixels != nullptr && channel < channels; ++channel) {
                            result_pixels[channel * plane + pixel] =
                                source_pixels[channel * plane + *from];
                        }
                        if (result_mask != nullptr) {
                            result_mask[pixel] = source_mask[*from];
                        }
                        continue;
                    }
                    const ShapePoint q =
                        mapping.from({static_cast<double>(i) + 0.5, static_cast<double>(j) + 0.5});
                    axis_taps(interpolation, q.x, widen_x, width, columns);
                    axis_taps(interpolation, q.y, widen_y, height, rows);
                    if (interpolation == Interpolation::nearest) {
                        // The sample as it is, NaN payloads too, where nothing is mixed.
                        const std::size_t at = rows.index.front() * width + columns.index.front();
                        for (std::size_t channel = 0;
                             result_pixels != nullptr && channel < channels; ++channel) {
                            const float sample = source_pixels[channel * plane + at];
                            result_pixels[channel * plane + pixel] =
                                bottom_without_mask && c < 1.0
                                    ? static_cast<float>(static_cast<double>(sample) * c)
                                    : sample;
                        }
                        if (result_mask != nullptr) {
                            result_mask[pixel] =
                                static_cast<float>(static_cast<double>(source_mask[at]) * c);
                        }
                        continue;
                    }
                    for (std::size_t channel = 0; result_pixels != nullptr && channel < channels;
                         ++channel) {
                        if (clamped) {
                            std::array<double, 2> range{};
                            const double raw =
                                interpolate<false, true>(source_pixels + channel * plane, width,
                                                         columns, rows, range.data());
                            // Infinities and NaN come out as they are, unclamped.
                            const double value =
                                std::isfinite(raw) ? std::clamp(raw, range[0], range[1]) : raw;
                            clamped->note(channel, j, i, raw, value, range[0]);
                            result_pixels[channel * plane + pixel] = static_cast<float>(value);
                            continue;
                        }
                        const double value =
                            value_at(source_pixels + channel * plane, columns, rows);
                        result_pixels[channel * plane + pixel] =
                            static_cast<float>(bottom_without_mask ? value * c : value);
                    }
                    if (result_mask != nullptr) {
                        const double weight =
                            std::clamp(value_at(source_mask, columns, rows), 0.0, 1.0);
                        result_mask[pixel] = static_cast<float>(weight * c);
                    }
                }
            }
            if (any_uncovered) {
                uncovered.store(true, std::memory_order_relaxed);
            }
        });
    if (clamped) {
        std::vector<float*> planes(channels);
        for (std::size_t channel = 0; channel < channels; ++channel) {
            planes[channel] = result_pixels + channel * plane;
        }
        // The bottom layer without a mask is mixed with black by its coverage below, so the
        // light is given back by the coverage too: the layer keeps the coverage-weighted sum
        // of the unclamped kernel.
        clamped->give_back(planes,
                           detail::light_reach(detail::kernel_radius(interpolation), widen_x,
                                               widen_y, mapping.inverse),
                           context.part(0.95, 0.99), bottom_without_mask ? cover : nullptr);
        // Where the layer no longer covers, 0; the bottom layer's pixels mixed with black.
        detail::parallel_for(
            height, rows_per_block, context.part(0.99, 1.0),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t pixel = begin * width; pixel < end * width; ++pixel) {
                    const double c = cover[pixel];
                    if (c > 0.0 && (c >= 1.0 || !bottom_without_mask)) {
                        continue;
                    }
                    for (std::size_t channel = 0; channel < channels; ++channel) {
                        float& value = result_pixels[channel * plane + pixel];
                        value =
                            c <= 0.0 ? 0.0F : static_cast<float>(static_cast<double>(value) * c);
                    }
                }
            });
    }

    const auto changed = self.changed_copy(layer);
    if (pixels) {
        if (!layer.pixels()->metadata().keywords.empty()) {
            pixels->metadata() = layer.pixels()->metadata();
            moved_solution(pixels->metadata(), mapping, true);
        }
        detail::DocumentAccess::set_pixels(*changed,
                                           std::make_shared<const Image>(std::move(*pixels)));
    }
    if (mask) {
        detail::DocumentAccess::set_mask(*changed, std::make_shared<const Image>(std::move(*mask)));
    } else if (pixel_layer && !bottom_without_mask && uncovered.load()) {
        // The layer stops covering where it has left: its coverage becomes its mask, switched on
        // whatever switch the layer kept without one.
        detail::DocumentAccess::set_mask_on(*changed, std::move(coverage));
    }
    state.layers[position] = changed;
    if (pixel_layer && changed->pixels()->metadata().keywords.empty()) {
        ImageMetadata metadata = *state.metadata;
        moved_solution(metadata, mapping, only_pixel_layer(state, position));
        if (metadata != *state.metadata) {
            state.metadata = std::make_shared<const ImageMetadata>(std::move(metadata));
        }
    }
    self.record(
        std::move(state),
        HistoryStep{.kind = StepKind::transform_layer,
                    .description = layer_transform_description(transform, label),
                    .target = Target{id, pixel_layer ? TargetPart::pixels : TargetPart::mask},
                    .process = std::nullopt,
                    .replayable = false},
        context);
    return true;
}

} // namespace starbench
