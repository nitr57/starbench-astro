// SPDX-License-Identifier: GPL-3.0-or-later

#include "process/tone_range.h"

#include "multiscale/plane_filters.h"
#include "process/parallel.h"

#include <starbench/mask_brush.h>
#include <starbench/process.h>
#include <starbench/tone_range.h>

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace starbench::detail {

std::vector<ChoiceOption> range_source_options() {
    const auto option = [](const char* identifier, const char* label, const char* help) {
        return ChoiceOption{.identifier = identifier, .label = label, .help = help};
    };
    return {
        option("luminance", "Luminance",
               "The brightness of the pixel: red, green and blue weighted as the eye sees them."),
        option("lightness", "Lightness",
               "The CIE lightness L* of the pixel, from 0 for black to 1 for white: brightness on "
               "a scale even to the eye."),
        option("red", "Red", "The red channel."),
        option("green", "Green", "The green channel."),
        option("blue", "Blue", "The blue channel."),
        option("maximum", "Brightest channel",
               "The largest of red, green and blue: a saturated colour counts as bright as its "
               "strongest channel."),
        option("minimum", "Darkest channel", "The smallest of red, green and blue."),
        option("saturation", "Saturation",
               "How coloured the pixel is: 0 for grey, 1 for a pure colour ((largest - smallest) "
               "/ largest of red, green and blue)."),
    };
}

void finish_range_mask(Image& mask, double blur, bool invert, const ExecutionContext& context) {
    auto values = mask.plane(0);
    if (blur > 0.0) {
        std::vector<float> denominators;
        smooth_plane(values, values, {.width = mask.width(), .height = mask.height()},
                     gaussian_kernel(blur), {}, denominators, context.part(0.0, 0.95));
    }
    parallel_for(values.size(), std::size_t{1} << 15U, context.part(blur > 0.0 ? 0.95 : 0.0, 1.0),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t i = begin; i < end; ++i) {
                         values[i] = finished_weight(values[i], invert);
                     }
                 });
}

void apply_tone_range(const Image& input, Image& result, RangeSource source, const ToneRange& range,
                      const ExecutionContext& context, std::string_view strokes) {
    if (!range.limits() && strokes.empty()) {
        return;
    }
    constexpr std::size_t pixels_per_block = std::size_t{1} << 15U;
    const std::size_t plane = input.plane_size();
    const std::size_t channels = input.channels();
    const auto from = input.samples();
    const auto to = result.samples();
    const auto automatic = [&](std::size_t i) {
        return range.limits() ? range_weight(range, range_value_at(source, input, i)) : 1.0F;
    };
    Image mask;
    const bool blur = range.limits() && range.blur > 0.0;
    if (blur || !strokes.empty()) {
        const ToneBand band{.lower = range.lower, .upper = range.upper, .softness = range.softness};
        mask = Image::uninitialized(input.width(), input.height(), 1);
        auto values = mask.plane(0);
        parallel_for(plane, pixels_per_block, context.part(0.0, blur ? 0.15 : 0.4),
                     [&](std::size_t begin, std::size_t end) {
                         for (std::size_t i = begin; i < end; ++i) {
                             values[i] =
                                 blur ? band(range_value_at(source, input, i)) : automatic(i);
                         }
                     });
        if (blur) {
            finish_range_mask(mask, range.blur, range.invert,
                              context.part(0.15, strokes.empty() ? 0.65 : 0.5));
        }
        if (!strokes.empty()) {
            paint_mask_strokes(mask, read_mask_strokes(strokes),
                               context.part(blur ? 0.5 : 0.4, 0.65));
        }
    }
    const auto mix_context = mask.empty() ? context : context.part(0.65, 1.0);
    parallel_for(plane, pixels_per_block, mix_context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const float weight = mask.empty() ? automatic(i) : mask.samples()[i];
            if (weight == 1.0F) {
                continue;
            }
            for (std::size_t c = 0; c < channels; ++c) {
                const std::size_t at = c * plane + i;
                to[at] = range_mix(from[at], to[at], weight);
            }
        }
    });
}

} // namespace starbench::detail

namespace starbench {

ToneRange ToneRange::effective() const noexcept {
    if (!inward || lower > upper) {
        return *this;
    }
    ToneRange result = *this;
    result.inward = false;
    // In a narrow range the ramps meet at full weight in the middle.
    result.softness = std::min(softness, (upper - lower) * 0.5);
    const double centre = std::midpoint(lower, upper);
    result.lower = std::min(centre, lower + result.softness);
    result.upper = std::max(centre, upper - result.softness);
    return result;
}

ToneRange tone_range_of(const PointRange& names, const ParameterSet& parameters) {
    return ToneRange{.lower = parameters.real(names.lower),
                     .upper = parameters.real(names.upper),
                     .softness = parameters.real(names.softness),
                     .invert = parameters.boolean(names.invert),
                     .inward = !names.inward.empty() && parameters.boolean(names.inward),
                     .blur = names.blur.empty() ? 0.0 : parameters.real(names.blur)};
}

std::vector<double> tone_range_weights(const ToneRange& range, std::span<const double> values) {
    std::vector<double> weights;
    weights.reserve(values.size());
    const auto effective = range.effective();
    for (const double value : values) {
        weights.push_back(static_cast<double>(detail::range_weight(effective, value)));
    }
    return weights;
}

ParameterSet range_selection_of(const PointRange& names, const ParameterSet& parameters) {
    const Process* selection = find_process("brightness_selection");
    if (selection == nullptr) {
        throw std::logic_error("Range Selection is not registered");
    }
    const ToneRange range = tone_range_of(names, parameters).effective();
    ParameterSet set = selection->default_parameters();
    if (parameters.declaration().find_parameter(mask_strokes_key)) {
        set.set(mask_strokes_key, parameters.text(mask_strokes_key));
    }
    set.set("source", parameters.choice(names.source));
    set.set("lower", range.lower);
    set.set("upper", range.upper);
    set.set("softness", range.softness);
    set.set("invert", range.invert);
    set.set("screening", false);
    set.set("blur", range.blur);
    set.set("brightness", std::string("samples"));
    return set;
}

} // namespace starbench
