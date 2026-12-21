// SPDX-License-Identifier: GPL-3.0-or-later

// The sky measurement of Masked Stretch, Neutral Background and SPCC. Only the measurement
// is restricted to the rectangle. The correction still acts on the entire input.

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace starbench::detail {

/// Largest value of the coordinates of the background rectangle: larger than any image the
/// engine can hold in practice (a million pixels on a side), as for crop.
inline constexpr std::int64_t largest_coordinate = 1'000'000;

inline ParameterDeclaration area_coordinate(const char* identifier, const char* label,
                                            const char* help) {
    return ParameterDeclaration{
        .identifier = identifier,
        .label = label,
        .help = help,
        .kind = IntegerParameter{.default_value = 0,
                                 .minimum = 0,
                                 .maximum = largest_coordinate,
                                 .step = 1,
                                 .scale = ControlScale::linear,
                                 .unit = "px"},
        .advanced = true,
        .used_when = ParameterCondition{.parameter = "background_area", .options = {"rectangle"}},
        .group = "Background",
    };
}

inline std::vector<ParameterDeclaration> background_area_parameters() {
    return {
        ParameterDeclaration{
            .identifier = "background_area",
            .label = "Measured on",
            .help = "Which pixels the sky's median is taken from. Choose Rectangle when a large "
                    "object would raise the median of the whole image.",
            .kind = ChoiceParameter{.options = {ChoiceOption{.identifier = "whole",
                                                             .label = "Whole image",
                                                             .help = "All pixels."},
                                                ChoiceOption{.identifier = "rectangle",
                                                             .label = "Rectangle",
                                                             .help = "The pixels inside Left, Top, "
                                                                     "Width and Height."}},
                                    .default_value = "whole"},
            .advanced = true,
            .group = "Background",
        },
        of_one_image(area_coordinate(
            "area_left", "Left",
            "Column where the rectangle starts, counted from 0 at the left edge of the "
            "image. Only for Measured on Rectangle.")),
        of_one_image(
            area_coordinate("area_top", "Top",
                            "Row where the rectangle starts, counted from 0 at the top edge of the "
                            "image. Only for Measured on Rectangle.")),
        of_one_image(
            area_coordinate("area_width", "Width",
                            "How many columns the rectangle spans; 0 takes every column up to the "
                            "right edge. Only for Measured on Rectangle.")),
        of_one_image(area_coordinate(
            "area_height", "Height",
            "How many rows the rectangle spans; 0 takes every row down to the bottom "
            "edge. Only for Measured on Rectangle.")),
    };
}

inline std::string background_size_text(const ImageSize& size) {
    return std::to_string(size.width) + " x " + std::to_string(size.height) + " pixels";
}

/// The background rectangle in pixels.
struct BackgroundArea {
    std::size_t left = 0;
    std::size_t top = 0;
    std::size_t width = 0;
    std::size_t height = 0;
};

/// The background area for an image of this size, or the message that says why the rectangle
/// does not lie inside the image.
inline std::variant<BackgroundArea, std::string>
background_area_in(const ImageSize& size, const ParameterSet& parameters, const char* process) {
    if (parameters.choice("background_area") != "rectangle") {
        return BackgroundArea{.left = 0, .top = 0, .width = size.width, .height = size.height};
    }
    // The parameters lie from 0 to largest_coordinate, so these conversions keep their values.
    const auto left = static_cast<std::size_t>(parameters.integer("area_left"));
    const auto top = static_cast<std::size_t>(parameters.integer("area_top"));
    const auto width = static_cast<std::size_t>(parameters.integer("area_width"));
    const auto height = static_cast<std::size_t>(parameters.integer("area_height"));
    const std::string prefix =
        std::string(process) + ": the image is " + background_size_text(size) + ", ";
    if (left >= size.width) {
        return prefix + "so the Left edge of the background rectangle (" + std::to_string(left) +
               ") must be below its width, " + std::to_string(size.width) + ".";
    }
    if (top >= size.height) {
        return prefix + "so the Top edge of the background rectangle (" + std::to_string(top) +
               ") must be below its height, " + std::to_string(size.height) + ".";
    }
    const BackgroundArea area{.left = left,
                              .top = top,
                              .width = width == 0 ? size.width - left : width,
                              .height = height == 0 ? size.height - top : height};
    if (area.width > size.width - left) {
        return prefix + "but the background rectangle's Left " + std::to_string(left) +
               " plus Width " + std::to_string(width) + " reaches beyond its right edge. From " +
               "Left " + std::to_string(left) + " the width can be at most " +
               std::to_string(size.width - left) + ".";
    }
    if (area.height > size.height - top) {
        return prefix + "but the background rectangle's Top " + std::to_string(top) +
               " plus Height " + std::to_string(height) + " reaches beyond its bottom edge. " +
               "From Top " + std::to_string(top) + " the height can be at most " +
               std::to_string(size.height - top) + ".";
    }
    return area;
}

/// The samples of one channel inside the area: the plane itself for the whole image, otherwise
/// copied into storage.
inline std::span<const float> area_samples(const Image& image, std::size_t channel,
                                           const BackgroundArea& area,
                                           std::vector<float>& storage) {
    if (area.width == image.width() && area.height == image.height()) {
        return image.plane(channel);
    }
    storage.clear();
    storage.reserve(area.width * area.height);
    const std::span<const float> plane = image.plane(channel);
    for (std::size_t y = area.top; y < area.top + area.height; ++y) {
        const auto row = plane.subspan(y * image.width() + area.left, area.width);
        storage.insert(storage.end(), row.begin(), row.end());
    }
    return storage;
}

} // namespace starbench::detail
