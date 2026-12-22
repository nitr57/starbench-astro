// SPDX-License-Identifier: GPL-3.0-or-later

#include "document_test_support.h"

#include "test_support.h"

#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <stdexcept>
#include <utility>
#include <variant>

namespace starbench::test {

namespace {

ProcessDeclaration offset_declaration(std::string identifier, bool keeps_size,
                                      bool reads_metadata = false) {
    ProcessDeclaration declaration;
    declaration.identifier = std::move(identifier);
    declaration.label = reads_metadata ? "Test Header Offset"
                        : keeps_size   ? "Test Offset"
                                       : "Test Widen";
    declaration.summary = "Adds a number to every sample.";
    declaration.description = "A process for the tests of the document model.";
    declaration.keeps_size = keeps_size;
    declaration.reads_metadata = reads_metadata;
    declaration.parameters = {
        ParameterDeclaration{.identifier = "offset",
                             .label = "Offset",
                             .help = "Added to every sample.",
                             .kind = RealParameter{.default_value = 0.125,
                                                   .minimum = -10.0,
                                                   .maximum = 10.0,
                                                   .step = 0.001,
                                                   .scale = ControlScale::linear,
                                                   .unit = "",
                                                   .decimals = 3},
                             .advanced = false},
        ParameterDeclaration{.identifier = "fail",
                             .label = "Fail",
                             .help = "Makes the process fail.",
                             .kind = BooleanParameter{.default_value = false},
                             .advanced = false},
    };
    return declaration;
}

} // namespace

OffsetProcess::OffsetProcess(std::string identifier, bool keeps_size)
    : Process(offset_declaration(std::move(identifier), keeps_size)) {}

ParameterSet OffsetProcess::with_offset(double offset) const {
    ParameterSet set = default_parameters();
    set.set("offset", offset);
    return set;
}

Image OffsetProcess::compute(const Image& input, const ParameterSet& parameters,
                             const ExecutionContext& context) const {
    ++runs_;
    if (parameters.boolean("fail")) {
        throw ProcessError(declaration().label + ": failing as the test asked");
    }
    const auto offset = static_cast<float>(parameters.real("offset"));
    const std::size_t extra = declaration().keeps_size ? 0 : 1;
    Image output(input.width() + extra, input.height(), input.channels());
    output.metadata() = input.metadata();
    last_input_ = input.samples().data();
    last_result_ = output.samples().data();
    if (extra != 0) {
        return output;
    }
    const auto in = input.samples();
    const auto out = output.samples();
    detail::parallel_for(in.size(), 997, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            out[i] = in[i] + offset;
        }
    });
    return output;
}

HeaderOffsetProcess::HeaderOffsetProcess(std::string identifier)
    : Process(offset_declaration(std::move(identifier), true, true)) {}

ParameterSet HeaderOffsetProcess::with_offset(double offset) const {
    ParameterSet set = default_parameters();
    set.set("offset", offset);
    return set;
}

ImageMetadata HeaderOffsetProcess::header(double value) {
    ImageMetadata metadata;
    metadata.keywords.push_back({"OBJECT", std::string("Test field"), ""});
    metadata.keywords.push_back({"TESTOFFS", value, "Added to every sample"});
    return metadata;
}

Image HeaderOffsetProcess::compute(const Image& input, const ParameterSet& parameters,
                                   const ExecutionContext& context) const {
    ++runs_;
    double from_header = 0.0;
    for (const HeaderKeyword& keyword : input.metadata().keywords) {
        if (const auto* value = std::get_if<double>(&keyword.value);
            value != nullptr && keyword.name == "TESTOFFS") {
            from_header = *value;
        }
    }
    const auto offset = static_cast<float>(parameters.real("offset") + from_header);
    Image output(input.width(), input.height(), input.channels());
    output.metadata() = input.metadata();
    const auto in = input.samples();
    const auto out = output.samples();
    detail::parallel_for(in.size(), 997, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            out[i] = in[i] + offset;
        }
    });
    return output;
}

Image weight_image(std::size_t width, std::size_t height, unsigned seed) {
    Image image(width, height, 1);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(0.0F, 1.0F);
    std::uniform_int_distribution<int> special(0, 9);
    const float specials[] = {0.0F, 1.0F, -0.0F, std::bit_cast<float>(std::uint32_t{1}),
                              std::nextafter(1.0F, 0.0F)};
    for (float& sample : image.samples()) {
        const int kind = special(generator);
        sample = kind < 5 ? specials[kind] : distribution(generator);
    }
    return image;
}

float reference_mix(float below, float above, double weight) {
    if (weight == 0.0) {
        return below;
    }
    if (weight == 1.0) {
        return above;
    }
    if (std::isnan(above)) {
        return above;
    }
    if (std::isnan(below)) {
        return below;
    }
    if (std::isinf(above) && std::isinf(below)) {
        return above == below ? above : std::numeric_limits<float>::quiet_NaN();
    }
    if (std::isinf(above)) {
        return above;
    }
    if (std::isinf(below)) {
        return below;
    }
    const double b = below;
    const double a = above;
    return static_cast<float>(b + (a - b) * weight);
}

float reference_blend(BlendMode mode, float below, float layer) {
    if (mode == BlendMode::normal || mode == BlendMode::luminosity) {
        return layer;
    }
    if (mode == BlendMode::colour || mode == BlendMode::hue || mode == BlendMode::saturation) {
        return below;
    }
    if (std::isnan(layer)) {
        return layer;
    }
    if (std::isnan(below)) {
        return below;
    }
    if (mode == BlendMode::darken) {
        return layer < below ? layer : below;
    }
    if (mode == BlendMode::lighten) {
        return layer > below ? layer : below;
    }
    const double b = below;
    const double s = layer;
    // The black and white of the dodge and burn family, and keeping a value between two others
    // (NaN stays NaN).
    const double lo = std::min(0.0, b);
    const double hi = std::max(1.0, b);
    const auto keep = [](double value, double low, double high) {
        if (std::isnan(low) || std::isnan(high)) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return value < low ? low : (value > high ? high : value);
    };
    const auto dodge = [&](double t) {
        if (b == 0.0) {
            return b;
        }
        if (t < 1.0) {
            return keep(b / (1.0 - t), lo, hi);
        }
        return b > 0.0 ? hi : b;
    };
    const auto burn = [&](double t) {
        if (b == 1.0) {
            return b;
        }
        if (t > 0.0) {
            const double value = std::isinf(t) ? 1.0 - (1.0 - b) / t : (b - (1.0 - t)) / t;
            return keep(value, lo, hi);
        }
        // At the burn pole, both +0 and -0 below give +0. On ARM64 the
        // floating-point minimum above can retain the sign of negative zero.
        return b < 0.0 || b >= 1.0 ? b : 0.0;
    };
    double result = 0.0;
    switch (mode) {
    case BlendMode::multiply:
        result = b * s;
        break;
    case BlendMode::screen:
        result = b + s - b * s;
        break;
    case BlendMode::overlay:
        // Hard light with the samples swapped.
        result = b <= 0.5 ? s * (2.0 * b) : s + (2.0 * b - 1.0) - s * (2.0 * b - 1.0);
        break;
    case BlendMode::hard_light:
        result = s <= 0.5 ? b * (2.0 * s) : b + (2.0 * s - 1.0) - b * (2.0 * s - 1.0);
        break;
    case BlendMode::soft_light:
        if (s <= 0.5) {
            result = b - (1.0 - 2.0 * s) * b * (1.0 - b);
        } else {
            const double d = b <= 0.25 ? ((16.0 * b - 12.0) * b + 4.0) * b : std::sqrt(b);
            result = b + (2.0 * s - 1.0) * (d - b);
        }
        break;
    case BlendMode::add:
        result = b + s;
        break;
    case BlendMode::subtract:
        result = b - s;
        break;
    case BlendMode::divide:
        result = b / s;
        break;
    case BlendMode::difference:
        result = std::abs(b - s);
        break;
    case BlendMode::exclusion:
        result = (b + s) - 2.0 * b * s;
        break;
    case BlendMode::linear_burn:
        result = b + (s - 1.0);
        break;
    case BlendMode::linear_light:
        result = b + (2.0 * s - 1.0);
        break;
    case BlendMode::colour_dodge:
        result = dodge(s);
        break;
    case BlendMode::colour_burn:
        result = burn(s);
        break;
    case BlendMode::vivid_light:
        result = s <= 0.5 ? burn(2.0 * s) : dodge(2.0 * s - 1.0);
        break;
    case BlendMode::pin_light: {
        const double d = (2.0 * s - 1.0) * (hi - lo);
        result = std::isnan(d) ? d : keep(b, lo + d, hi + d);
        break;
    }
    default:
        throw std::logic_error("reference_blend: not a computed mode");
    }
    if (std::isnan(result)) {
        return std::numeric_limits<float>::quiet_NaN();
    }
    // Rounded to a float as IEEE 754 does: halfway between the largest float and 2^128 and
    // beyond, the result is infinite; below that, a value above the largest float is the
    // largest float.
    constexpr double largest = static_cast<double>(std::numeric_limits<float>::max());
    constexpr double overflow = 0x1.ffffffp127;
    if (std::abs(result) > largest) {
        const float magnitude = std::abs(result) >= overflow
                                    ? std::numeric_limits<float>::infinity()
                                    : std::numeric_limits<float>::max();
        return result > 0.0 ? magnitude : -magnitude;
    }
    return static_cast<float>(result);
}

std::array<float, 3> reference_colour_blend(BlendMode mode, const std::array<float, 3>& below,
                                            const std::array<float, 3>& layer) {
    for (std::size_t c = 0; c < 3; ++c) {
        if (!std::isfinite(below[c]) || !std::isfinite(layer[c])) {
            return mode == BlendMode::luminosity ? layer : below;
        }
    }
    const auto luminance = [](const std::array<double, 3>& p) {
        return 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
    };
    const auto saturation = [](const std::array<double, 3>& p) {
        return std::max(p[0], std::max(p[1], p[2])) - std::min(p[0], std::min(p[1], p[2]));
    };
    // The specification's SetSat: the brightest channel becomes t, the darkest 0, the middle one
    // keeps its place between them; a grey pixel becomes black.
    const auto set_saturation = [](const std::array<double, 3>& p, double t) {
        const double n = std::min(p[0], std::min(p[1], p[2]));
        const double x = std::max(p[0], std::max(p[1], p[2]));
        std::array<double, 3> q{};
        if (x > n) {
            for (std::size_t c = 0; c < 3; ++c) {
                q[c] = p[c] == x ? t : (p[c] == n ? 0.0 : (p[c] - n) * t / (x - n));
            }
        }
        return q;
    };
    double low = 0.0;
    double high = 1.0;
    for (std::size_t c = 0; c < 3; ++c) {
        low = std::min(low, static_cast<double>(std::min(below[c], layer[c])));
        high = std::max(high, static_cast<double>(std::max(below[c], layer[c])));
    }
    const std::array<double, 3> b{below[0], below[1], below[2]};
    const std::array<double, 3> s{layer[0], layer[1], layer[2]};
    std::array<double, 3> source = s;
    double l = luminance(b);
    if (mode == BlendMode::luminosity) {
        source = b;
        l = luminance(s);
    } else if (mode == BlendMode::hue) {
        source = set_saturation(s, saturation(b));
    } else if (mode == BlendMode::saturation) {
        source = set_saturation(b, saturation(s));
    }
    const double d = l - luminance(source);
    std::array<double, 3> c{source[0] + d, source[1] + d, source[2] + d};
    const double n = std::min(c[0], std::min(c[1], c[2]));
    const double x = std::max(c[0], std::max(c[1], c[2]));
    if (n < low) {
        const double f = l > low ? (l - low) / (l - n) : 0.0;
        for (double& v : c) {
            v = std::min(std::max(l + (v - l) * f, low), high);
        }
    } else if (x > high) {
        const double f = l < high ? (high - l) / (x - l) : 0.0;
        for (double& v : c) {
            v = std::min(std::max(l + (v - l) * f, low), high);
        }
    }
    return {static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])};
}

bool blends_whole_pixels(BlendMode mode, std::size_t channels) {
    return channels == 3 && (mode == BlendMode::colour || mode == BlendMode::luminosity ||
                             mode == BlendMode::hue || mode == BlendMode::saturation);
}

namespace {

/// Whether the layer's mask weighs it: it has one and it is switched on.
bool shows_mask(const Layer& layer) { return layer.mask() && layer.mask_enabled(); }

/// Blends the layer's samples above (its pixels, or its process's result) with the composite by
/// its blend mode and mixes the result in by its opacity and mask, in place.
void reference_layer(const Layer& layer, const Image& above, Image& composite) {
    const std::size_t plane = composite.plane_size();
    const std::size_t channels = composite.channels();
    const BlendMode mode = layer.blend_mode();
    const bool by_pixel = blends_whole_pixels(mode, channels);
    Image blended = above;
    for (std::size_t pixel = 0; pixel < plane; ++pixel) {
        if (by_pixel) {
            const auto at = [&](const Image& image) {
                return std::array<float, 3>{image.samples()[pixel], image.samples()[plane + pixel],
                                            image.samples()[2 * plane + pixel]};
            };
            const std::array<float, 3> result =
                reference_colour_blend(mode, at(composite), at(above));
            for (std::size_t c = 0; c < 3; ++c) {
                blended.samples()[c * plane + pixel] = result[c];
            }
            continue;
        }
        for (std::size_t c = 0; c < channels; ++c) {
            const std::size_t i = c * plane + pixel;
            blended.samples()[i] =
                reference_blend(mode, composite.samples()[i], above.samples()[i]);
        }
    }
    for (std::size_t i = 0; i < composite.sample_count(); ++i) {
        const double mask =
            shows_mask(layer) ? static_cast<double>(layer.mask()->samples()[i % plane]) : 1.0;
        composite.samples()[i] =
            reference_mix(composite.samples()[i], blended.samples()[i], layer.opacity() * mask);
    }
}

/// The samples a layer gives over the composite: its pixels, or its process on a copy.
Image reference_samples(const Document& document, const Layer& layer, const Image& composite) {
    if (layer.kind() == LayerKind::pixel) {
        return *layer.pixels();
    }
    Image above = composite;
    above.metadata() = document.metadata();
    // As an adjustment layer, the process takes the composite as it is.
    starbench::ExecutionContext context;
    context.composite = true;
    layer.process()->apply(above, *layer.parameters(), context);
    above.metadata() = {};
    return above;
}

/// The layers directly in a group (LayerId{} for the top level), from the bottom, over the
/// composite; a group computes its layers on a copy of the composite and mixes the result. A
/// base with clipped layers starts the content from its own samples, the visible clipped
/// layers act on it in turn, and the base mixes the content in as it would its samples.
void reference_entries(const Document& document, LayerId group, Image& composite) {
    const std::size_t plane = composite.plane_size();
    for (const LayerId id : document.children(group)) {
        const Layer& layer = document.layer(id);
        if (!layer.visible() || layer.clipped()) {
            continue;
        }
        if (layer.kind() == LayerKind::group) {
            Image inside = composite;
            reference_entries(document, id, inside);
            for (std::size_t i = 0; i < composite.sample_count(); ++i) {
                const double mask = shows_mask(layer)
                                        ? static_cast<double>(layer.mask()->samples()[i % plane])
                                        : 1.0;
                composite.samples()[i] = reference_mix(composite.samples()[i], inside.samples()[i],
                                                       layer.opacity() * mask);
            }
            continue;
        }
        Image content = reference_samples(document, layer, composite);
        for (const LayerId clipped_id : document.clipped_layers(id)) {
            const Layer& clipped = document.layer(clipped_id);
            if (clipped.visible()) {
                const Image above = reference_samples(document, clipped, content);
                reference_layer(clipped, above, content);
            }
        }
        reference_layer(layer, content, composite);
    }
}

} // namespace

Image reference_composite(const Document& document) {
    Image composite(document.width(), document.height(), document.channels());
    reference_entries(document, LayerId{}, composite);
    return composite;
}

DocumentSnapshot snapshot(const Document& document) {
    DocumentSnapshot result;
    result.width = document.width();
    result.height = document.height();
    result.channels = document.channels();
    for (std::size_t position = 0; position < document.layer_count(); ++position) {
        const Layer& layer = document.layer_at(position);
        LayerSnapshot copy;
        copy.id = layer.id();
        copy.name = layer.name();
        copy.kind = layer.kind();
        copy.parent = layer.parent();
        copy.visible = layer.visible();
        copy.mask_enabled = layer.mask_enabled();
        copy.opacity = layer.opacity();
        copy.blend_mode = layer.blend_mode();
        copy.clipped = layer.clipped();
        if (layer.mask()) {
            copy.mask = *layer.mask();
        }
        if (layer.pixels()) {
            copy.pixels = *layer.pixels();
        }
        copy.process = layer.process();
        copy.parameters = layer.parameters();
        result.layers.push_back(std::move(copy));
    }
    if (document.selection()) {
        result.selection = *document.selection()->image();
        result.selection_inverted = document.selection()->inverted();
        result.selection_enabled = document.selection()->enabled();
    }
    result.metadata = document.metadata();
    result.active = document.active_layer();
    result.mask_selected = document.mask_selected();
    return result;
}

namespace {

bool same_image(const std::optional<Image>& a, const std::optional<Image>& b) {
    return a.has_value() == b.has_value() && (!a || identical(*a, *b));
}

} // namespace

bool same_state(const DocumentSnapshot& a, const DocumentSnapshot& b) {
    if (a.width != b.width || a.height != b.height || a.channels != b.channels ||
        a.layers.size() != b.layers.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.layers.size(); ++i) {
        const LayerSnapshot& x = a.layers[i];
        const LayerSnapshot& y = b.layers[i];
        if (x.id != y.id || x.name != y.name || x.kind != y.kind || x.parent != y.parent ||
            x.visible != y.visible || x.mask_enabled != y.mask_enabled ||
            std::bit_cast<std::uint64_t>(x.opacity) != std::bit_cast<std::uint64_t>(y.opacity) ||
            x.blend_mode != y.blend_mode || x.clipped != y.clipped || !same_image(x.mask, y.mask) ||
            !same_image(x.pixels, y.pixels) || x.process != y.process ||
            x.parameters != y.parameters) {
            return false;
        }
    }
    return same_image(a.selection, b.selection) && a.selection_inverted == b.selection_inverted &&
           a.selection_enabled == b.selection_enabled && a.metadata == b.metadata &&
           a.active == b.active && a.mask_selected == b.mask_selected;
}

} // namespace starbench::test
