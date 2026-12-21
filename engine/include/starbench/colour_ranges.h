// SPDX-License-Identifier: GPL-3.0-or-later

// The ranges of hues of Colour Ranges (colour_ranges): which hues each range takes and what it
// does to them, computed by the same code the process uses (src/processes/colour_ranges.cpp), for
// a user interface that draws the ranges on a strip of hues, marks the ranges that are changed
// and chooses a range from the colour of a pixel. The method is described at the top of that
// file.

#pragma once

#include <starbench/process.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view colour_ranges_identifier = "colour_ranges";

/// The number of ranges: the eight fixed ones round the hue circle and the free one.
inline constexpr std::size_t colour_range_count = 9;
/// The number of fixed ranges, which share the hue circle among them.
inline constexpr std::size_t fixed_colour_range_count = 8;
/// The index of the free range.
inline constexpr std::size_t free_colour_range = 8;

/// One range: its identifier, which starts the identifiers of its parameters ("red" for
/// red_hue_shift and so on), its label (the group of its parameters), and for a fixed range its
/// centre and its width by default, in degrees of the hue circle (0 red, 60 yellow, 120 green,
/// 180 cyan, 240 blue, 300 magenta); 0 for the free range, which has a start and an end instead.
struct ColourRangeInfo {
    std::string_view identifier;
    std::string_view label;
    double centre = 0.0;
    double default_width = 0.0;
};

/// The nine ranges in their order: red, orange, yellow, green, cyan, blue, purple, magenta, then
/// the free range.
[[nodiscard]] std::span<const ColourRangeInfo, colour_range_count> colour_ranges();

/// The identifier of a setting of a range: "<range>_<setting>", such as "red_hue_shift". The
/// settings of every range are hue_shift, saturation and lightness; a fixed range has width and
/// softness, the free range start, end and softness.
[[nodiscard]] std::string colour_range_parameter(std::size_t range, std::string_view setting);

/// The hue of a colour in degrees, from 0 up to 360, on the chroma plane of Saturation (the angle
/// of a = R - (G + B) / 2, b = (sqrt(3) / 2) (G - B)); nothing for a grey or a colour with a
/// channel that is not finite.
[[nodiscard]] std::optional<double> colour_hue(double red, double green, double blue);

/// How far each range takes a hue in degrees, before the protection of shadows, highlights and
/// weak colours: the eight fixed ranges first, whose weights add up to 1 at every hue, then the
/// free range's weight. The parameters are those of colour_ranges (defaults for those not set).
[[nodiscard]] std::array<double, colour_range_count>
colour_range_weights(const ParameterSet& parameters, double hue);

/// What the settings do to a colour of the hue where nothing protects it: the turn of its hue in
/// degrees and the factors of its chroma and its brightness (1 for no change), before a colour
/// is kept within 0 to 1.
struct ColourRangeChange {
    double hue_shift = 0.0;
    double chroma = 1.0;
    double lightness = 1.0;
};
[[nodiscard]] ColourRangeChange colour_range_change(const ParameterSet& parameters, double hue);

/// The fixed range that takes the hue most (the first of two that take it equally).
[[nodiscard]] std::size_t colour_range_at(const ParameterSet& parameters, double hue);

/// Whether any setting of the range differs from its default.
[[nodiscard]] bool colour_range_changed(const ParameterSet& parameters, std::size_t range);

} // namespace starbench
