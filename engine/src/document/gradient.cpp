// SPDX-License-Identifier: GPL-3.0-or-later

// Gradients (starbench/gradient.h), Document::paint_gradient and Document::fill.

#include "document/document_implementation.h"
#include "document/mixing.h"
#include "process/parallel.h"

#include <starbench/document.h>
#include <starbench/gradient.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// Pixels per block of the loops over the image.
constexpr std::size_t pixels_per_block = std::size_t{1} << 14U;

std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// Checks that the layer at position in state can be painted with the values (one per channel
/// of the pixels, or one grey from 0 to 1 for its mask; what names the values in messages) and
/// returns them as samples. label is the layer's label. Throws DocumentError.
std::vector<float> checked_values(const detail::DocumentState& state, std::size_t position,
                                  const std::string& label, bool on_mask,
                                  std::span<const double> values, const std::string& what) {
    const Layer& layer = *state.layers[position];
    if (!on_mask && layer.kind() != LayerKind::pixel) {
        throw DocumentError("The layer " + label + detail::no_pixels(layer) +
                            " to paint on; paint on its mask instead.");
    }
    if (on_mask && !layer.mask()) {
        throw DocumentError("The layer " + label + " has no mask to paint on.");
    }
    const std::size_t channels = on_mask ? 1 : state.channels;
    if (values.size() != channels) {
        throw DocumentError("The " + what + " for " +
                            (on_mask ? "the mask of " + label : "the pixels of " + label) +
                            " needs " + std::to_string(channels) + " value" +
                            (channels == 1 ? "" : "s") + " (one per channel), but " +
                            std::to_string(values.size()) + " were given.");
    }
    std::vector<float> samples;
    samples.reserve(values.size());
    for (const double value : values) {
        const bool usable =
            on_mask ? value >= 0.0 && value <= 1.0
                    : std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max();
        if (!usable) {
            throw DocumentError(
                on_mask ? "The " + what + " for a mask must be a value from 0 to 1, not " +
                              number_text(value) + "."
                        : "The " + what + " " + number_text(value) + " is not a finite number.");
        }
        samples.push_back(static_cast<float>(value));
    }
    return samples;
}

/// Mixes the values that value(pixel, out) writes for a pixel, one per channel, into the
/// samples of result with the weight opacity x the selection's weight, on the threads of the
/// context. Returns whether any weight is above 0.
template <typename Value>
bool mix_into(Image& result, double opacity, const std::optional<Selection>& selection,
              const ExecutionContext& context, const Value& value) {
    const bool limited = selection && selection->enabled();
    const detail::MixWeights weights{.factor = opacity,
                                     .values =
                                         limited ? selection->image()->samples().data() : nullptr,
                                     .inverted = limited && selection->inverted()};
    const std::size_t plane = result.plane_size();
    const std::size_t channels = result.channels();
    float* samples = result.samples().data();
    std::atomic<bool> any{false};
    detail::parallel_for(plane, pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
        std::vector<float> values(channels);
        bool painted = false;
        for (std::size_t pixel = begin; pixel < end; ++pixel) {
            const double weight = weights.at(pixel);
            if (weight <= 0.0) {
                continue;
            }
            painted = true;
            value(pixel, values.data());
            for (std::size_t channel = 0; channel < channels; ++channel) {
                float& sample = samples[channel * plane + pixel];
                sample = detail::mix(sample, values[channel], weight);
            }
        }
        if (painted) {
            any.store(true, std::memory_order_relaxed);
        }
    });
    return any.load();
}

} // namespace

std::optional<std::string> gradient_problem(const Gradient& gradient) {
    const ShapePoint* points[] = {&gradient.start, &gradient.end};
    for (std::size_t i = 0; i < 2; ++i) {
        for (const double value : {points[i]->x, points[i]->y}) {
            if (!std::isfinite(value) || std::abs(value) > largest_shape_coordinate) {
                return std::string(i == 0 ? "The start" : "The end") +
                       " of the gradient has the coordinate " + number_text(value) +
                       "; coordinates must be finite numbers of pixels from -1e9 to 1e9.";
            }
        }
    }
    if (gradient.start == gradient.end) {
        return std::string("The start and the end of a gradient are the same point, so it has "
                           "no direction; drag from where it starts to where it ends.");
    }
    if (!(gradient.opacity >= 0.0 && gradient.opacity <= 1.0)) {
        return "The gradient's opacity is " + number_text(gradient.opacity) +
               ", but it must be from 0 to 1.";
    }
    return std::nullopt;
}

double gradient_ramp(const Gradient& gradient, ShapePoint point) noexcept {
    const double dx = gradient.end.x - gradient.start.x;
    const double dy = gradient.end.y - gradient.start.y;
    const double px = point.x - gradient.start.x;
    const double py = point.y - gradient.start.y;
    double t = 0.0;
    if (gradient.shape == GradientShape::linear) {
        t = (px * dx + py * dy) / (dx * dx + dy * dy);
    } else {
        t = std::hypot(px, py) / std::hypot(dx, dy);
    }
    t = std::clamp(t, 0.0, 1.0);
    return gradient.smooth ? t * t * (3.0 - 2.0 * t) : t;
}

bool Document::paint_gradient(const Gradient& gradient, std::span<const double> start_value,
                              std::span<const double> end_value, const Target& target,
                              const ExecutionContext& context) {
    Implementation& self = implementation();
    if (const auto problem = gradient_problem(gradient)) {
        throw DocumentError(*problem);
    }
    detail::DocumentState state = self.current();
    const std::size_t position = self.position_of(target.layer);
    const bool on_mask = target.part == TargetPart::mask;
    const std::string label = self.layer_label(*state.layers[position]);
    const std::vector<float> from =
        checked_values(state, position, label, on_mask, start_value, "start value");
    const std::vector<float> to =
        checked_values(state, position, label, on_mask, end_value, "end value");
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (gradient.opacity <= 0.0) {
        return false;
    }
    const Layer& layer = *state.layers[position];
    Image result = detail::copy_image(on_mask ? *layer.mask() : *layer.pixels(), context);
    const std::size_t width = state.width;
    const bool any = mix_into(
        result, gradient.opacity, state.selection, context, [&](std::size_t pixel, float* out) {
            // The ramp at the pixel's centre, from the gradient alone.
            const ShapePoint centre{static_cast<double>(pixel % width) + 0.5,
                                    static_cast<double>(pixel / width) + 0.5};
            const double s = gradient_ramp(gradient, centre);
            for (std::size_t channel = 0; channel < from.size(); ++channel) {
                const double a = from[channel];
                const double b = to[channel];
                out[channel] =
                    static_cast<float>(std::clamp(a + (b - a) * s, std::min(a, b), std::max(a, b)));
            }
        });
    if (!any) {
        return false;
    }
    std::string description =
        std::string(gradient.shape == GradientShape::linear ? "Linear" : "Radial") +
        " gradient on " + (on_mask ? "the mask of " : "") + label;
    const auto changed = self.changed_copy(layer);
    auto image = std::make_shared<const Image>(std::move(result));
    if (on_mask) {
        detail::DocumentAccess::set_mask(*changed, std::move(image));
    } else {
        detail::DocumentAccess::set_pixels(*changed, std::move(image));
    }
    state.layers[position] = changed;
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::gradient,
                            .description = std::move(description),
                            .target = target,
                            .process = std::nullopt,
                            .replayable = false},
                context);
    return true;
}

bool Document::fill(std::span<const double> value, double opacity, const Target& target,
                    const ExecutionContext& context) {
    Implementation& self = implementation();
    if (!(opacity >= 0.0 && opacity <= 1.0)) {
        throw DocumentError("The opacity of a fill is " + number_text(opacity) +
                            ", but it must be from 0 to 1.");
    }
    detail::DocumentState state = self.current();
    const std::size_t position = self.position_of(target.layer);
    const bool on_mask = target.part == TargetPart::mask;
    const std::string label = self.layer_label(*state.layers[position]);
    const std::vector<float> paint =
        checked_values(state, position, label, on_mask, value, "fill value");
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (opacity <= 0.0) {
        return false;
    }
    const Layer& layer = *state.layers[position];
    Image result = detail::copy_image(on_mask ? *layer.mask() : *layer.pixels(), context);
    const bool any =
        mix_into(result, opacity, state.selection, context, [&](std::size_t /*pixel*/, float* out) {
            std::copy(paint.begin(), paint.end(), out);
        });
    if (!any) {
        return false;
    }
    std::string description = std::string("Fill ") + (on_mask ? "the mask of " : "") + label;
    const auto changed = self.changed_copy(layer);
    auto image = std::make_shared<const Image>(std::move(result));
    if (on_mask) {
        detail::DocumentAccess::set_mask(*changed, std::move(image));
    } else {
        detail::DocumentAccess::set_pixels(*changed, std::move(image));
    }
    state.layers[position] = changed;
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::fill,
                            .description = std::move(description),
                            .target = target,
                            .process = std::nullopt,
                            .replayable = false},
                context);
    return true;
}

} // namespace starbench
