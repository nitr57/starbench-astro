// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/layer.h"

#include "document/mixing.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace starbench {

namespace {

struct BlendModeText {
    BlendMode mode;
    BlendModeGroup group;
    std::string_view identifier;
    std::string_view name;
};

using enum BlendModeGroup;

/// In the order a list for the user shows them.
constexpr std::array<BlendModeText, 23> blend_mode_texts{{
    {BlendMode::normal, normal, "normal", "Normal"},
    {BlendMode::darken, darkening, "darken", "Darken"},
    {BlendMode::multiply, darkening, "multiply", "Multiply"},
    {BlendMode::colour_burn, darkening, "colour_burn", "Colour burn"},
    {BlendMode::linear_burn, darkening, "linear_burn", "Linear burn"},
    {BlendMode::lighten, lightening, "lighten", "Lighten"},
    {BlendMode::screen, lightening, "screen", "Screen"},
    {BlendMode::colour_dodge, lightening, "colour_dodge", "Colour dodge"},
    {BlendMode::add, lightening, "add", "Add"},
    {BlendMode::overlay, contrast, "overlay", "Overlay"},
    {BlendMode::soft_light, contrast, "soft_light", "Soft light"},
    {BlendMode::hard_light, contrast, "hard_light", "Hard light"},
    {BlendMode::vivid_light, contrast, "vivid_light", "Vivid light"},
    {BlendMode::linear_light, contrast, "linear_light", "Linear light"},
    {BlendMode::pin_light, contrast, "pin_light", "Pin light"},
    {BlendMode::difference, difference, "difference", "Difference"},
    {BlendMode::exclusion, difference, "exclusion", "Exclusion"},
    {BlendMode::subtract, difference, "subtract", "Subtract"},
    {BlendMode::divide, difference, "divide", "Divide"},
    {BlendMode::hue, colour, "hue", "Hue"},
    {BlendMode::saturation, colour, "saturation", "Saturation"},
    {BlendMode::colour, colour, "colour", "Colour"},
    {BlendMode::luminosity, colour, "luminosity", "Luminosity"},
}};

constexpr std::array<BlendMode, blend_mode_texts.size()> blend_modes = [] {
    std::array<BlendMode, blend_mode_texts.size()> modes{};
    for (std::size_t i = 0; i < modes.size(); ++i) {
        modes[i] = blend_mode_texts[i].mode;
    }
    return modes;
}();

const BlendModeText* text_of(BlendMode mode) noexcept {
    for (const BlendModeText& text : blend_mode_texts) {
        if (text.mode == mode) {
            return &text;
        }
    }
    return nullptr;
}

} // namespace

std::span<const BlendMode> all_blend_modes() noexcept { return blend_modes; }

BlendModeGroup blend_mode_group(BlendMode mode) noexcept {
    const BlendModeText* text = text_of(mode);
    return text != nullptr ? text->group : BlendModeGroup::normal;
}

std::string_view blend_mode_identifier(BlendMode mode) noexcept {
    const BlendModeText* text = text_of(mode);
    return text != nullptr ? text->identifier : std::string_view{};
}

std::string_view blend_mode_name(BlendMode mode) noexcept {
    const BlendModeText* text = text_of(mode);
    return text != nullptr ? text->name : std::string_view{};
}

std::optional<BlendMode> find_blend_mode(std::string_view identifier) noexcept {
    for (const BlendModeText& text : blend_mode_texts) {
        if (text.identifier == identifier) {
            return text.mode;
        }
    }
    return std::nullopt;
}

double Selection::weight(std::size_t x, std::size_t y) const {
    const float value = image_->at(x, y);
    return detail::MixWeights{.factor = 1.0, .values = &value, .inverted = inverted_}.at(0);
}

Image Selection::weights() const {
    if (!inverted_) {
        Image copy = *image_;
        return copy;
    }
    // Every sample is written below.
    Image result = Image::uninitialized(image_->width(), image_->height(), 1);
    const auto source = image_->samples();
    const auto target = result.samples();
    for (std::size_t i = 0; i < source.size(); ++i) {
        target[i] = static_cast<float>(1.0 - static_cast<double>(source[i]));
    }
    return result;
}

} // namespace starbench
