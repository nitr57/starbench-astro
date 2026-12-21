// SPDX-License-Identifier: GPL-3.0-or-later

// colour_ranges: turns the hue, and changes the saturation and the lightness, of eight ranges of
// hues round the colour circle and of one free range, each by its own amount, in one step; for
// stretched colour images.
//
// The colour space is that of saturation (saturation.cpp), so that the two agree where they
// overlap:
//
//     Y = (0.2126 R + 0.7152 G) + 0.0722 B                      (ITU-R BT.709-6, item 3.2)
//     a = R - (G + B) / 2,   b = (sqrt(3) / 2) (G - B)           (the chroma plane)
//
// Y the luminance (the luma of a stretched image), (a, b) the projection of the pixel onto the
// plane perpendicular to the grey axis, its angle H the hue (R. C. Gonzalez and R. E. Woods,
// "Digital Image Processing", 3rd ed., Pearson 2008, section 6.2.3, equation 6.2-2) on the circle
// of A. R. Smith, "Color gamut transform pairs", Computer Graphics 12(3) (SIGGRAPH 78), 12-19:
// red 0 degrees, yellow 60, green 120, cyan 180, blue 240, magenta 300. Both a and b vanish on
// greys and a grey has no hue.
//
// The ranges. This is the generally known way of editing colours by range: the circle is shared
// among named ranges, each with its own change. The eight fixed ranges have their centres at red
// 0, orange 30, yellow 60, green 120, cyan 180, blue 240, purple 270 and magenta 300 degrees (the
// colours (1, 0.5, 0) and (0.5, 0, 1) lie at 30 and 270 on this circle). Two neighbours i and j
// meet at a border between their centres: by default halfway, moved out by half of what a range's
// Width exceeds its default and in by half of what the neighbour's does,
//
//     border = (c_i + c_j) / 2 + (W_i - W_i,default) / 2 - (W_j - W_j,default) / 2,
//
// kept between the two centres and at least 1 degree off either, so that no border reaches a
// centre at any width (a border at red's centre would give red's centre the whole change of
// orange, and a step at 0/360). The default widths are the ranges' shares of the circle between
// the borders halfway (45, 30, 45, 60, 60, 45, 30, 45 degrees, adding up to 360), so a range of
// the default width spans its width. At each border the two ranges cross-fade over the mean of
// their Softness, centred on the border and kept between the two centres, so that every range has
// the weight 1 at its centre: the weight of j is the smoothstep s(t) = t^2 (3 - 2 t) (D. S.
// Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2) of the position t
// from 0 to 1 across the fade, that of i is 1 - s(t). The eight weights of every hue therefore
// add up to exactly 1, at most two of them are not 0, and they are smooth functions of the hue
// with no seam at 0/360, where magenta meets red like any other neighbours. The position is
// measured without an angle: with the unit vector (cos B, sin B) of the border, the half width h
// of the fade and the chroma vector (a, b) of the pixel,
//
//     t = (1 + tan(H - B) / tan h) / 2,   tan(H - B) = (b cos B - a sin B) / (a cos B + b sin B),
//
// limited to 0..1, which runs from 0 to 1 across the fade, steadily, close to evenly in the angle
// (the borders lie within 60 degrees of the hues between their centres, where the tangent is
// defined). Which two ranges a hue lies between follows from the signs of b cos c - a sin c at
// the centres c. A Softness of 0 at both sides gives a sharp border.
//
// The settings of a pixel are those of the two ranges mixed by their weights. Since the weights
// add up to 1, a hue between two ranges that are changed alike gets that change once, never
// twice; one changed range fades out across its borders into its unchanged neighbours.
//
// The free range takes the hues from Start to End (round the circle in the direction of rising
// hue, wrapping at 360) fully and fades out over Softness beyond either end, with exactly the hue
// weight of saturation (centre = the middle of Start..End, Hue range = its length, Hue falloff =
// Softness): the ramp of q = s |s| / C^2, s = a cos h0 + b sin h0, between its values at the end
// of the range and of the falloff. It acts on top of the fixed ranges, as a second step after
// them would: hue turns add, the factors of chroma and lightness multiply. With only its
// Saturation set, Protect colours below at 0 (no protection of weak colours, whatever the fade)
// and the brightness limits of saturation, it gives saturation's result bit for bit (the same
// operations in the same order).
//
// Protection: the weight of each pixel is multiplied by P, the product of
//
//     shadows:      1 for Y >= L + F_s, else 0 for Y <= L, the smoothstep between;
//     highlights:   (if on) 1 for Y <= H - F_h, else 0 for Y >= H, the smoothstep between
//                   (without a fade a pixel at the limit changes, as in saturation);
//     weak colours: 0 for max - min <= C_l, else 1 for max - min >= C_l + F_c, the smoothstep
//                   between; with C_l = 0 it is 1 for every pixel that is not grey, whatever
//                   F_c, and with F_c = 0 a pixel at the limit stays,
//
// the first two as in saturation; max - min of the three channels is the chroma of Smith's
// hexcone (its value times its saturation), 0 for a grey. The hue of a nearly grey pixel, such as
// one of the sky background, is set by its noise: unprotected, neighbouring pixels of the sky
// would fall into different ranges and be brightened or turned differently, which makes the
// noise blotchy. With the weights w_i of the fixed ranges, the settings (hue turn theta,
// saturation s, lightness l, as fractions) and the free range's weight r:
//
//     turn       phi = P (sum w_i theta_i) + P r theta_free,
//     chroma     k   = (1 + P sum w_i s_i) (1 + P r s_free),
//     lightness  f   = (1 + P sum w_i l_i) (1 + P r l_free).
//
// The change. The chroma vector is turned by phi and multiplied by k, the luminance stays, and
// then the whole pixel is multiplied by f:
//
//     (a', b') = k (a cos phi - b sin phi, a sin phi + b cos phi),
//     p' = f (Y + D(a', b')),
//
// where D(a', b') is the one difference from grey with the chroma vector (a', b') and luminance
// 0: with m = -(0.2126 a' + (0.7152 - 0.0722) b' / sqrt 3), D = (a' + m, m + b' / sqrt 3,
// m - b' / sqrt 3). Turning a colour about the grey axis with its luminance kept is the idea of
// P. Haeberli, "Matrix operations for image processing", Grafica Obscura (Silicon Graphics,
// 1993); here the turn is made in the chroma plane of saturation, so that the hue measured there
// turns by exactly phi and the chroma C stays. Without a turn (phi = 0) the pixel becomes
// Y + k (c - Y) channel by channel, saturation's extrapolation from grey (P. Haeberli and
// D. Voorhies, "Image processing by linear interpolation and extrapolation", IRIS Universe 28,
// 1994). The lightness is a factor on the whole pixel, so that hue and the chroma relative to the
// brightness stay; it is not clipped, and a pixel brightened beyond 1 stays above 1.
//
// Range. A turn or more chroma can take a channel below 0 or above 1. With Keep within 0 to 1, k
// is lowered for each pixel whose turn is not 0 or whose k exceeds 1 just as far as needed for no
// channel of Y + k D(turned unit chroma) to leave lo = min(0, R, G, B) .. hi = max(1, R, G, B),
// as saturation does: k <- min(k, (hi - Y) / e) for every e > 0 of the direction and
// min(k, (lo - Y) / e) for every e < 0, and the channels are limited to lo..hi, which only
// removes rounding. The colour keeps its luminance and its new hue and gets less chroma than
// asked for. The lightness factor follows the limit; a lightness above 0 can take the pixel above
// 1 on purpose.
//
// Result: the changed image, or the weight of one range as a picture: P times the range's weight
// in every channel (0 for a grey pixel, one without a value or an infinite one, and for every
// pixel of an image with fewer than three channels), to see what a range takes.
//
// Special values. A pixel with a NaN or infinite channel, a grey pixel (R = G = B) and every pixel
// whose turn is 0 and whose factors are 1 stay as they are, bit for bit; with every setting of
// every range 0 the image stays as it is. A mono image and an image with two channels are left
// as they are; channels after the third are left as they are.
//
// Computation. Everything is computed in double precision from the float samples with additions,
// subtractions, multiplications, divisions and comparisons only, and rounded once to float.
// The cosine and sine of the turn come from their power series (M. Abramowitz and I. A. Stegun,
// "Handbook of Mathematical Functions", 1964, 4.3.65 and 4.3.66) after the turn is reduced to
// at most 90 degrees, to x^21 and x^20, whose remainders lie below 10^-16; the cosines, sines and
// tangents of the centres, borders and fades are computed once on the host. So the result does
// not depend on the platform's mathematical library per pixel, and the kernel colour_ranges.comp
// repeats every operation in the same order with the 64-bit arithmetic of the prelude: its
// results are the CPU's bit for bit (tolerance 0).

#include "gpu/tiled_kernel.h"
#include "kernels/colour_ranges.comp.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "text/number_text.h"

#include <starbench/colour_ranges.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

namespace {

constexpr std::array<ColourRangeInfo, colour_range_count> range_table{{
    {"red", "Red", 0.0, 45.0},
    {"orange", "Orange", 30.0, 30.0},
    {"yellow", "Yellow", 60.0, 45.0},
    {"green", "Green", 120.0, 60.0},
    {"cyan", "Cyan", 180.0, 60.0},
    {"blue", "Blue", 240.0, 45.0},
    {"purple", "Purple", 270.0, 30.0},
    {"magenta", "Magenta", 300.0, 45.0},
    {"free", "Free range", 0.0, 0.0},
}};

} // namespace

std::span<const ColourRangeInfo, colour_range_count> colour_ranges() { return range_table; }

std::string colour_range_parameter(std::size_t range, std::string_view setting) {
    std::string identifier(range_table.at(range).identifier);
    identifier += '_';
    identifier += setting;
    return identifier;
}

namespace processes {

namespace {

constexpr const char* protection_group = "Protection";

/// The help of the settings of a range, the same for every range: its section names it.
ParameterDeclaration hue_shift_parameter(std::size_t range) {
    return ParameterDeclaration{
        .identifier = colour_range_parameter(range, "hue_shift"),
        .label = "Hue shift",
        .help = "Turns the hues of the range round the colour circle, keeping their brightness: "
                "towards yellow and green above 0 (red becomes orange), towards blue and "
                "magenta below. 0 keeps the hue.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = -180.0,
                              .maximum = 180.0,
                              .step = 1.0,
                              .scale = ControlScale::linear,
                              .unit = "°",
                              .decimals = 0},
        .advanced = false,
        .group = std::string(range_table.at(range).label),
    };
}

ParameterDeclaration saturation_parameter(std::size_t range) {
    return ParameterDeclaration{
        .identifier = colour_range_parameter(range, "saturation"),
        .label = "Saturation",
        .help = "Makes the colours of the range stronger (above 0) or weaker (below 0), keeping "
                "their brightness and hue: +100 doubles every distance from grey, -100 makes "
                "them grey. 0 keeps them.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = -100.0,
                              .maximum = 300.0,
                              .step = 1.0,
                              .scale = ControlScale::linear,
                              .unit = "%",
                              .decimals = 0},
        .advanced = false,
        .group = std::string(range_table.at(range).label),
    };
}

ParameterDeclaration lightness_parameter(std::size_t range) {
    return ParameterDeclaration{
        .identifier = colour_range_parameter(range, "lightness"),
        .label = "Lightness",
        .help = "Makes the pixels of the range brighter (above 0) or darker (below 0) by that "
                "share, keeping their hue and saturation: +50 multiplies them by 1.5, -100 "
                "makes them black. Values above 1 are kept, not clipped. 0 keeps them.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = -100.0,
                              .maximum = 100.0,
                              .step = 1.0,
                              .scale = ControlScale::linear,
                              .unit = "%",
                              .decimals = 0},
        .advanced = false,
        .group = std::string(range_table.at(range).label),
    };
}

ParameterDeclaration width_parameter(std::size_t range) {
    return ParameterDeclaration{
        .identifier = colour_range_parameter(range, "width"),
        .label = "Width",
        .help = "How much of the colour circle the range takes from its neighbours: each degree "
                "above its default moves both of its borders out by half a degree, into the "
                "neighbouring ranges; less gives them more. A border stays at least 1° away from "
                "the centres of both ranges it divides.",
        .kind = RealParameter{.default_value = range_table.at(range).default_width,
                              .minimum = 0.0,
                              .maximum = 180.0,
                              .step = 1.0,
                              .scale = ControlScale::linear,
                              .unit = "°",
                              .decimals = 0},
        .advanced = false,
        .group = std::string(range_table.at(range).label),
    };
}

ParameterDeclaration softness_parameter(std::size_t range) {
    return ParameterDeclaration{
        .identifier = colour_range_parameter(range, "softness"),
        .label = "Softness",
        .help = "Over how many degrees the range fades into each neighbour at their border: the "
                "fade is the mean of the two ranges' softness wide, at most from centre to "
                "centre. 0 at both gives a sharp border, which can show as a seam where the "
                "hue of a nebula crosses it.",
        .kind = RealParameter{.default_value = 30.0,
                              .minimum = 0.0,
                              .maximum = 60.0,
                              .step = 1.0,
                              .scale = ControlScale::linear,
                              .unit = "°",
                              .decimals = 0},
        .advanced = false,
        .group = std::string(range_table.at(range).label),
    };
}

ParameterDeclaration hue_parameter(std::string identifier, std::string label, std::string help,
                                   double default_value) {
    return ParameterDeclaration{
        .identifier = std::move(identifier),
        .label = std::move(label),
        .help = std::move(help),
        .kind = RealParameter{.default_value = default_value,
                              .minimum = 0.0,
                              .maximum = 360.0,
                              .step = 1.0,
                              .scale = ControlScale::linear,
                              .unit = "°",
                              .decimals = 0},
        .advanced = false,
        .group = std::string(range_table[free_colour_range].label),
    };
}

ParameterDeclaration real_protection(std::string identifier, std::string label, std::string help,
                                     double default_value, double maximum) {
    return ParameterDeclaration{
        .identifier = std::move(identifier),
        .label = std::move(label),
        .help = std::move(help),
        .kind = RealParameter{.default_value = default_value,
                              .minimum = 0.0,
                              .maximum = maximum,
                              .step = 0.01,
                              .scale = ControlScale::linear,
                              .unit = "",
                              .decimals = 3},
        .advanced = true,
        .group = protection_group,
    };
}

ProcessDeclaration colour_ranges_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(colour_ranges_identifier);
    declaration.label = "Colour Ranges";
    declaration.summary = "Turns the hue and changes the saturation and lightness of eight ranges "
                          "of colours and a free one, each on its own, in one step.";
    declaration.description =
        "Changes colours by their hue, for stretched colour images: the reds of hydrogen clouds "
        "stronger and a little towards orange, the teal of oxygen brighter, the green of noise "
        "weaker, all in one step. The colour circle is shared among eight ranges, Red, Orange, "
        "Yellow, Green, Cyan, Blue, Purple and Magenta, and each has its own Hue shift, "
        "Saturation and Lightness. Hue shift turns the colours round the circle, keeping their "
        "brightness; Saturation makes them stronger or weaker, keeping brightness and hue; "
        "Lightness makes them brighter or darker, keeping hue and saturation. With every "
        "setting 0 the image stays as it is.\n"
        "\n"
        "Hues are measured on the colour circle with red at 0 degrees, yellow at 60, green at "
        "120, cyan at 180, blue at 240 and magenta at 300; orange lies at 30 and purple at 270. "
        "Neighbouring ranges meet at a border halfway between their centres and fade into each "
        "other there, so that every hue belongs to the two ranges round it by shares that add up "
        "to one: a hue between two ranges changed alike gets that change once, and a changed "
        "range fades out into unchanged neighbours without a seam. Width moves a range's borders "
        "into its neighbours or back; Softness sets how wide the fade at its borders is.\n"
        "\n"
        "The Free range takes the hues from Start to End, going round the circle with rising "
        "hue, and fades out over its Softness beyond either end, as the hue range of Saturation "
        "does. It acts on top of the eight ranges, as a second step would: for a narrow band of "
        "hues, such as the teal of oxygen, that the eight ranges do not separate.\n"
        "\n"
        "The hue of a nearly grey pixel is set by its noise, so the sky would turn blotchy if "
        "its pixels were changed by the range their noise falls into. Pixels whose colour is "
        "weaker than Protect colours below are therefore left as they are, and the change grows "
        "to its full strength over Colour fade above it. Shadows and highlights are protected "
        "as Saturation protects them. Stars are no concern of the ranges: to keep them as they "
        "are, apply the process through a mask that leaves them out, such as an inverted star "
        "selection, or as an adjustment layer with such a mask.\n"
        "\n"
        "A turn of the hue or stronger colours can push a channel above 1 or below 0. With Keep "
        "within 0 to 1 on, each such pixel gets only as much colour as fits, keeping its "
        "brightness and its new hue. Lightness is not limited: a pixel made brighter than 1 "
        "stays so. Result: Weight of a range shows, instead of the image, how far the range "
        "chosen in Range shown takes each pixel, white fully and black not at all, protection "
        "included. Pixels without a value or with infinite values stay as they are. A mono image "
        "has no colour and is left as it is; in an image with more than three channels, the "
        "channels after the third are left as they are.";
    declaration.keeps_size = true;
    declaration.reduced_preview = ReducedPreview::exact;
    declaration.pointwise = true;
    // The lightness of each range scales the brightness by a factor that depends on the colour
    // and the brightness of the pixel: a linear image does not stay linear.
    declaration.keeps_linearity = false;
    // The limits of shadows, highlights and colours are on the scale of 0 to 1.
    declaration.assumes_unit_range = true;
    // Bit-identical results; see colour_ranges.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};

    // The result first: rows without a section come before the sections.
    std::vector<ChoiceOption> shown;
    for (std::size_t range = 0; range < colour_range_count; ++range) {
        shown.push_back(ChoiceOption{.identifier = std::string(range_table[range].identifier),
                                     .label = std::string(range_table[range].label),
                                     .help = range == free_colour_range
                                                 ? "The free range, from Start to End."
                                                 : "The range of that name."});
    }
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "result",
        .label = "Result",
        .help = "The changed image (the default), or the weight of the range chosen in Range "
                "shown as a grey picture in place of the image: white where the range acts "
                "fully, black where not at all, the protection included.",
        .kind =
            ChoiceParameter{
                .options = {ChoiceOption{.identifier = "image",
                                         .label = "Changed image",
                                         .help = "The image with the ranges changed."},
                            ChoiceOption{.identifier = "weight",
                                         .label = "Weight of a range",
                                         .help =
                                             "How far the range chosen in Range shown takes each "
                                             "pixel, from 0 to 1 in every channel, in place of "
                                             "the image."}},
                .default_value = "image"},
        .advanced = false,
    });
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "shown_range",
        .label = "Range shown",
        .help = "The range whose weight Result: Weight of a range shows. Used only for that "
                "result.",
        .kind = ChoiceParameter{.options = shown, .default_value = "red"},
        .advanced = false,
        .used_when = ParameterCondition{.parameter = "result", .options = {"weight"}},
    });

    for (std::size_t range = 0; range < fixed_colour_range_count; ++range) {
        declaration.parameters.push_back(hue_shift_parameter(range));
        declaration.parameters.push_back(saturation_parameter(range));
        declaration.parameters.push_back(lightness_parameter(range));
        declaration.parameters.push_back(width_parameter(range));
        declaration.parameters.push_back(softness_parameter(range));
    }
    declaration.parameters.push_back(hue_shift_parameter(free_colour_range));
    declaration.parameters.push_back(saturation_parameter(free_colour_range));
    declaration.parameters.push_back(lightness_parameter(free_colour_range));
    declaration.parameters.push_back(
        hue_parameter(colour_range_parameter(free_colour_range, "start"), "Start",
                      "Where the free range begins on the colour circle: from here up to End it "
                      "takes the hues fully, going round with rising hue (0 red, 60 yellow, 120 "
                      "green, 180 cyan, 240 blue, 300 magenta).",
                      180.0));
    declaration.parameters.push_back(
        hue_parameter(colour_range_parameter(free_colour_range, "end"), "End",
                      "Where the free range ends on the colour circle. Below Start, the range "
                      "goes on past 360 (red): Start 330 and End 30 take the reds on both sides "
                      "of 0. End equal to Start takes a single hue.",
                      220.0));
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = colour_range_parameter(free_colour_range, "softness"),
        .label = "Softness",
        .help = "Over how many degrees beyond Start and End the free range fades out smoothly. "
                "0 gives a sharp edge, which can show as a seam where the hue of a nebula passes "
                "it.",
        .kind = RealParameter{.default_value = 20.0,
                              .minimum = 0.0,
                              .maximum = 180.0,
                              .step = 1.0,
                              .scale = ControlScale::linear,
                              .unit = "°",
                              .decimals = 0},
        .advanced = false,
        .group = std::string(range_table[free_colour_range].label),
    });

    declaration.parameters.push_back(real_protection(
        "colour_limit", "Protect colours below",
        "Pixels whose colour is this weak or weaker stay as they are: the difference between "
        "their strongest and weakest channel. Their hue is mostly noise, as in the sky "
        "background; set it to about the colour noise of the background. 0 turns this "
        "protection off: every pixel that is not exactly grey changes, whatever the colour "
        "fade.",
        0.02, 0.5));
    declaration.parameters.push_back(real_protection(
        "colour_fade", "Colour fade",
        "Over how much more colour above the limit the change grows smoothly to its full "
        "strength. 0 gives a sharp step. Without effect while Protect colours below is 0.",
        0.04, 0.5));
    declaration.parameters.push_back(real_protection(
        "shadow_limit", "Protect shadows below",
        "Pixels with a luminance below this stay as they are, so that the colour noise of "
        "the background does not grow. Set it to about the brightness of the background; 0 "
        "changes everything brighter than black.",
        0.25, 1.0));
    declaration.parameters.push_back(
        real_protection("shadow_fade", "Shadow fade",
                        "Over how wide a range of luminance above the shadow limit the change "
                        "grows smoothly to its full strength. 0 gives a sharp step.",
                        0.25, 1.0));
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "protect_highlights",
        .label = "Protect highlights",
        .help = "On: the brightest pixels, such as the cores of stars, stay as they are; the "
                "change fades out towards the highlight limit. Off: they change like the rest.",
        .kind = BooleanParameter{.default_value = true},
        .advanced = true,
        .group = protection_group,
    });
    declaration.parameters.push_back(real_protection(
        "highlight_limit", "Protect highlights above",
        "With Protect highlights on, pixels with a luminance above this stay as they are.", 1.0,
        1.0));
    declaration.parameters.push_back(
        real_protection("highlight_fade", "Highlight fade",
                        "Over how wide a range of luminance below the highlight limit the change "
                        "fades out smoothly. 0 gives a sharp step.",
                        0.2, 1.0));
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "keep_in_range",
        .label = "Keep within 0 to 1",
        .help = "On: a pixel whose turned or stronger colour would take a channel above 1 or "
                "below 0 gets only as much colour as fits, with its brightness and new hue kept. "
                "Off: such values are kept as they come. Lightness is never limited.",
        .kind = BooleanParameter{.default_value = true},
        .advanced = true,
        .group = protection_group,
    });

    return declaration;
}

/// Pixels per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 15U;
/// How close, in degrees, a border between two fixed ranges may come to either centre.
constexpr double border_margin = 1.0;

/// sqrt(3) / 2, rounded to the nearest double: the factor of b in the chroma plane.
constexpr double half_root_three = 0.8660254037844386;
/// 1 / sqrt(3), rounded to the nearest double.
constexpr double inverse_root_three = 0.5773502691896258;
/// pi / 180, rounded to the nearest double.
constexpr double degree = std::numbers::pi / 180.0;

/// The terms of the power series of sine and cosine: 1 / n! with the sign of the term, from the
/// third (sine) and second (cosine) power on, computed once by repeated division.
struct Series {
    std::array<double, 10> sine{};
    std::array<double, 10> cosine{};
};

Series series() {
    Series terms;
    double sine = 1.0;
    double cosine = 1.0;
    for (std::size_t i = 0; i < terms.sine.size(); ++i) {
        const auto n = static_cast<double>(2 * i + 2);
        cosine = -cosine / ((n - 1.0) * n);
        sine = -sine / (n * (n + 1.0));
        terms.cosine[i] = cosine;
        terms.sine[i] = sine;
    }
    return terms;
}

const Series& series_terms() {
    static const Series terms = series();
    return terms;
}

/// The settings of a fixed range as fractions: turn in degrees, chroma, lightness.
struct Change {
    double turn = 0.0;
    double chroma = 0.0;
    double lightness = 0.0;
};

/// The border between fixed range i and i + 1 (7: magenta and red).
struct Border {
    double cos_border = 1.0;
    double sin_border = 0.0;
    /// tan of half the fade's width; 0 for a sharp border.
    double tan_half = 0.0;
    bool sharp = true;
};

/// The settings of one run, from the parameters, as the CPU and the kernel use them.
struct Settings {
    /// Result: the weight of a range.
    bool weight = false;
    std::size_t shown = 0;
    /// Whether any setting of the fixed ranges, or of the free range, changes anything.
    bool fixed_active = false;
    bool free_active = false;
    std::array<double, fixed_colour_range_count> centre_cos{};
    std::array<double, fixed_colour_range_count> centre_sin{};
    std::array<Border, fixed_colour_range_count> borders{};
    std::array<Change, colour_range_count> changes{};
    /// The free range's centre and its q at the end of the range and of the fade.
    double free_cos = 1.0;
    double free_sin = 0.0;
    double free_inner = 1.0;
    double free_outer = 1.0;
    double colour_low = 0.0;
    double colour_high = 0.0;
    double shadow_low = 0.0;
    double shadow_high = 0.0;
    bool protect_highlights = false;
    double highlight_low = 0.0;
    double highlight_high = 0.0;
    bool keep_in_range = true;
};

Settings settings_for(const ParameterSet& parameters) {
    Settings settings;
    settings.weight = parameters.choice("result") == "weight";
    const std::string& shown = parameters.choice("shown_range");
    for (std::size_t range = 0; range < colour_range_count; ++range) {
        if (range_table[range].identifier == shown) {
            settings.shown = range;
        }
        Change& change = settings.changes[range];
        change.turn = parameters.real(colour_range_parameter(range, "hue_shift"));
        change.chroma = parameters.real(colour_range_parameter(range, "saturation")) / 100.0;
        change.lightness = parameters.real(colour_range_parameter(range, "lightness")) / 100.0;
        const bool active = change.turn != 0.0 || change.chroma != 0.0 || change.lightness != 0.0;
        if (range == free_colour_range) {
            settings.free_active = active;
        } else {
            settings.fixed_active = settings.fixed_active || active;
        }
    }
    for (std::size_t i = 0; i < fixed_colour_range_count; ++i) {
        const double centre = range_table[i].centre;
        settings.centre_cos[i] = std::cos(centre * degree);
        settings.centre_sin[i] = std::sin(centre * degree);
        const std::size_t j = (i + 1) % fixed_colour_range_count;
        const double next = j == 0 ? 360.0 : range_table[j].centre;
        const double grown_i =
            parameters.real(colour_range_parameter(i, "width")) - range_table[i].default_width;
        const double grown_j =
            parameters.real(colour_range_parameter(j, "width")) - range_table[j].default_width;
        // Kept off both centres, so that a centre has the weight 1 for its own range also at
        // the widths that push the border there.
        const double border = std::clamp((centre + next) / 2.0 + grown_i / 2.0 - grown_j / 2.0,
                                         centre + border_margin, next - border_margin);
        const double room = std::min(border - centre, next - border);
        const double half = std::min((parameters.real(colour_range_parameter(i, "softness")) +
                                      parameters.real(colour_range_parameter(j, "softness"))) /
                                         4.0,
                                     room);
        Border& edge = settings.borders[i];
        edge.cos_border = std::cos(border * degree);
        edge.sin_border = std::sin(border * degree);
        edge.sharp = !(half > 0.0);
        edge.tan_half = edge.sharp ? 0.0 : std::tan(half * degree);
    }
    // The free range as saturation's hue range: its middle, its length and the falloff.
    const double start = parameters.real(colour_range_parameter(free_colour_range, "start"));
    const double end = parameters.real(colour_range_parameter(free_colour_range, "end"));
    double length = end - start;
    if (length < 0.0) {
        length += 360.0;
    }
    const double middle = start + length / 2.0;
    settings.free_cos = std::cos(middle * degree);
    settings.free_sin = std::sin(middle * degree);
    const double inner = length / 2.0;
    const double outer = std::min(
        inner + parameters.real(colour_range_parameter(free_colour_range, "softness")), 180.0);
    const double cos_inner = std::cos(inner * degree);
    const double cos_outer = std::cos(outer * degree);
    settings.free_inner = cos_inner * std::abs(cos_inner);
    settings.free_outer = cos_outer * std::abs(cos_outer);
    // A limit of 0 protects no colour, whatever the fade: the ramp is then 1 for every pixel
    // that is not grey.
    const double colour = parameters.real("colour_limit");
    settings.colour_low = colour;
    settings.colour_high = colour > 0.0 ? colour + parameters.real("colour_fade") : colour;
    const double shadow = parameters.real("shadow_limit");
    settings.shadow_low = shadow;
    settings.shadow_high = shadow + parameters.real("shadow_fade");
    settings.protect_highlights = parameters.boolean("protect_highlights");
    const double highlight = parameters.real("highlight_limit");
    settings.highlight_low = -highlight;
    settings.highlight_high = -(highlight - parameters.real("highlight_fade"));
    settings.keep_in_range = parameters.boolean("keep_in_range");
    return settings;
}

/// 1 at or above high, else 0 at or below low (so 1 at low = high), and the smoothstep
/// t^2 (3 - 2 t) of t = (v - low) / (high - low) between (saturation.cpp).
double ramp(double v, double low, double high) {
    if (v >= high) {
        return 1.0;
    }
    if (v <= low) {
        return 0.0;
    }
    const double t = (v - low) / (high - low);
    return t * t * (3.0 - 2.0 * t);
}

/// 0 at or below low, 1 at or above high, and the smoothstep between: ramp with the test of low
/// first, so that a protection limit holds also without a fade (low = high).
double ramp_from_low(double v, double low, double high) {
    if (v <= low) {
        return 0.0;
    }
    if (v >= high) {
        return 1.0;
    }
    const double t = (v - low) / (high - low);
    return t * t * (3.0 - 2.0 * t);
}

/// The fixed ranges that take a hue: the first of the two, and the weight of the second (that of
/// the first is 1 minus it). (a, b) is the chroma vector, not zero.
struct FixedWeights {
    std::size_t first = 0;
    double second = 0.0;
};

FixedWeights fixed_weights(const Settings& settings, double a, double b) {
    // The hue lies at or after centre i and before centre i + 1: b cos c - a sin c, which has the
    // sign of sin(H - c), is not negative at i and negative at i + 1.
    std::array<bool, fixed_colour_range_count> after{};
    for (std::size_t i = 0; i < fixed_colour_range_count; ++i) {
        after[i] = b * settings.centre_cos[i] - a * settings.centre_sin[i] >= 0.0;
    }
    FixedWeights weights;
    for (std::size_t i = 0; i < fixed_colour_range_count; ++i) {
        if (after[i] && !after[(i + 1) % fixed_colour_range_count]) {
            weights.first = i;
            break;
        }
    }
    const Border& border = settings.borders[weights.first];
    const double across = b * border.cos_border - a * border.sin_border;
    if (border.sharp) {
        weights.second = across >= 0.0 ? 1.0 : 0.0;
        return weights;
    }
    const double along = a * border.cos_border + b * border.sin_border;
    // tan(H - B) / tan h: -1 at the start of the fade, 1 at its end.
    const double position = across / (along * border.tan_half);
    weights.second = ramp(position, -1.0, 1.0);
    return weights;
}

/// The free range's weight: saturation's hue_weight. (a, b) is not zero.
double free_weight(const Settings& settings, double a, double b) {
    const double chroma_squared = a * a + b * b;
    const double along = a * settings.free_cos + b * settings.free_sin;
    const double q = along * std::abs(along) / chroma_squared;
    return ramp(q, settings.free_outer, settings.free_inner);
}

/// The cosine and sine of an angle in degrees from -360 to 360.
std::pair<double, double> cos_sin_degrees(double turn) {
    if (turn > 180.0) {
        turn = turn - 360.0;
    } else if (turn < -180.0) {
        turn = turn + 360.0;
    }
    // cos(x - 180) = -cos x, sin(x - 180) = -sin x: within -90..90.
    bool negate = false;
    if (turn > 90.0) {
        turn = turn - 180.0;
        negate = true;
    } else if (turn < -90.0) {
        turn = turn + 180.0;
        negate = true;
    }
    const double x = turn * degree;
    const double z = x * x;
    const Series& terms = series_terms();
    double sine = terms.sine.back();
    double cosine = terms.cosine.back();
    for (std::size_t i = terms.sine.size() - 1; i-- > 0;) {
        sine = terms.sine[i] + z * sine;
        cosine = terms.cosine[i] + z * cosine;
    }
    sine = x + x * (z * sine);
    cosine = 1.0 + z * cosine;
    if (negate) {
        return {-cosine, -sine};
    }
    return {cosine, sine};
}

/// The protection P of a pixel with finite channels and luminance y.
double protection(const Settings& settings, double y, double r, double g, double b) {
    double weight = ramp(y, settings.shadow_low, settings.shadow_high);
    if (settings.protect_highlights) {
        weight = weight * ramp(-y, settings.highlight_low, settings.highlight_high);
    }
    const double colour = std::max({r, g, b}) - std::min({r, g, b});
    return weight * ramp_from_low(colour, settings.colour_low, settings.colour_high);
}

/// Whether the pixel has a colour: finite channels that are not all equal.
bool coloured(double r, double g, double b) {
    return std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && !(r == g && g == b);
}

double luminance(double r, double g, double b) {
    return detail::luminance_red * r + detail::luminance_green * g + detail::luminance_blue * b;
}

/// The pixel after the process, or nothing if it stays as it is.
std::optional<std::array<double, 3>> changed(const Settings& settings, double r, double g,
                                             double b) {
    if (!coloured(r, g, b)) {
        return std::nullopt;
    }
    const double y = luminance(r, g, b);
    const double weight = protection(settings, y, r, g, b);
    if (weight == 0.0) {
        return std::nullopt;
    }
    const double a = r - 0.5 * (g + b);
    const double c = half_root_three * (g - b);
    double turn = 0.0;
    double k = 1.0;
    double f = 1.0;
    if (settings.fixed_active) {
        const FixedWeights fixed = fixed_weights(settings, a, c);
        const Change& first = settings.changes[fixed.first];
        const Change& second = settings.changes[(fixed.first + 1) % fixed_colour_range_count];
        const double keep = 1.0 - fixed.second;
        turn = (first.turn * keep + second.turn * fixed.second) * weight;
        k = 1.0 + (first.chroma * keep + second.chroma * fixed.second) * weight;
        f = 1.0 + (first.lightness * keep + second.lightness * fixed.second) * weight;
    }
    if (settings.free_active) {
        const double free = weight * free_weight(settings, a, c);
        const Change& change = settings.changes[free_colour_range];
        turn = turn + change.turn * free;
        k = k * (1.0 + change.chroma * free);
        f = f * (1.0 + change.lightness * free);
    }
    // The direction of the change from grey: the pixel's own, or its chroma turned.
    std::array<double, 3> direction{r - y, g - y, b - y};
    if (turn != 0.0) {
        const auto [cosine, sine] = cos_sin_degrees(turn);
        const double a_turned = a * cosine - c * sine;
        const double c_turned = a * sine + c * cosine;
        const double grey =
            -(detail::luminance_red * a_turned +
              (detail::luminance_green - detail::luminance_blue) * (inverse_root_three * c_turned));
        direction = {a_turned + grey, grey + inverse_root_three * c_turned,
                     grey - inverse_root_three * c_turned};
    }
    const bool limited = settings.keep_in_range && (k > 1.0 || turn != 0.0);
    double low = 0.0;
    double high = 1.0;
    if (limited) {
        low = std::min({0.0, r, g, b});
        high = std::max({1.0, r, g, b});
        for (const double d : direction) {
            if (d > 0.0) {
                k = std::min(k, (high - y) / d);
            } else if (d < 0.0) {
                k = std::min(k, (low - y) / d);
            }
        }
    }
    if (turn == 0.0 && k == 1.0 && f == 1.0) {
        return std::nullopt;
    }
    std::array<double, 3> result{y + k * direction[0], y + k * direction[1], y + k * direction[2]};
    if (limited) {
        // Only the rounding can take a channel beyond its limit, by a few units in the last
        // place; such a channel gets the limit itself.
        for (double& channel : result) {
            channel = std::clamp(channel, low, high);
        }
    }
    if (f != 1.0) {
        for (double& channel : result) {
            channel = f * channel;
        }
    }
    return result;
}

/// The weight with which the shown range takes the pixel, protection included.
double shown_weight(const Settings& settings, double r, double g, double b) {
    if (!coloured(r, g, b)) {
        return 0.0;
    }
    const double y = luminance(r, g, b);
    const double weight = protection(settings, y, r, g, b);
    if (weight == 0.0) {
        return 0.0;
    }
    const double a = r - 0.5 * (g + b);
    const double c = half_root_three * (g - b);
    if (settings.shown == free_colour_range) {
        return weight * free_weight(settings, a, c);
    }
    const FixedWeights fixed = fixed_weights(settings, a, c);
    if (fixed.first == settings.shown) {
        return weight * (1.0 - fixed.second);
    }
    if ((fixed.first + 1) % fixed_colour_range_count == settings.shown) {
        return weight * fixed.second;
    }
    return 0.0;
}

class ColourRanges final : public Process {
  public:
    ColourRanges() : Process(colour_ranges_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const double shadow = parameters.real("shadow_limit");
        const double highlight = parameters.real("highlight_limit");
        if (parameters.boolean("protect_highlights") && !(shadow < highlight)) {
            return "The shadow limit (" + detail::shortest_real_text(shadow) +
                   ") must be below the highlight limit (" + detail::shortest_real_text(highlight) +
                   "), otherwise no pixel changes. Lower the shadow limit, raise the highlight "
                   "limit or switch Protect highlights off.";
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Settings settings = settings_for(parameters);
        // Every sample is written by the loops below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane = input.plane_size();
        const std::size_t channels = input.channels();
        const auto copy = [&](std::size_t begin, std::size_t end) {
            // Copied, so that every bit stays (the payload of NaN included).
            std::copy(source.begin() + static_cast<std::ptrdiff_t>(begin),
                      source.begin() + static_cast<std::ptrdiff_t>(end),
                      target.begin() + static_cast<std::ptrdiff_t>(begin));
        };
        if (settings.weight) {
            detail::parallel_for(
                plane, block_size, context, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        const float weight = channels < 3
                                                 ? 0.0F
                                                 : detail::float_result(shown_weight(
                                                       settings, static_cast<double>(source[i]),
                                                       static_cast<double>(source[plane + i]),
                                                       static_cast<double>(source[2 * plane + i])));
                        for (std::size_t c = 0; c < channels; ++c) {
                            target[c * plane + i] = weight;
                        }
                    }
                });
            return output;
        }
        if (channels < 3 || !(settings.fixed_active || settings.free_active)) {
            detail::parallel_for(source.size(), block_size, context, copy);
            return output;
        }
        detail::parallel_for(plane, block_size, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const auto result = changed(settings, static_cast<double>(source[i]),
                                            static_cast<double>(source[plane + i]),
                                            static_cast<double>(source[2 * plane + i]));
                for (std::size_t c = 0; c < 3; ++c) {
                    target[c * plane + i] =
                        result ? detail::float_result((*result)[c]) : source[c * plane + i];
                }
            }
            // The channels after the third stay as they are.
            for (std::size_t c = 3; c < channels; ++c) {
                copy(c * plane + begin, c * plane + end);
            }
        });
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const Settings settings = settings_for(parameters);
        // The kernel's own parameters, member for member as in colour_ranges.comp.
        struct KernelParameters {
            std::uint32_t form;
            std::uint32_t fixed_active;
            std::uint32_t free_active;
            std::uint32_t protect_highlights;
            std::uint32_t keep_in_range;
            std::uint32_t shown;
            std::uint32_t sharp;
        };
        std::uint32_t form = 0U;
        if (settings.weight) {
            form = input.channels() >= 3 ? 3U : 2U;
        } else if (input.channels() >= 3 && (settings.fixed_active || settings.free_active)) {
            form = 1U;
        }
        std::uint32_t sharp = 0U;
        for (std::size_t i = 0; i < fixed_colour_range_count; ++i) {
            if (settings.borders[i].sharp) {
                sharp |= 1U << i;
            }
        }
        const KernelParameters kernel_parameters{
            .form = form,
            .fixed_active = settings.fixed_active ? 1U : 0U,
            .free_active = settings.free_active ? 1U : 0U,
            .protect_highlights = settings.protect_highlights ? 1U : 0U,
            .keep_in_range = settings.keep_in_range ? 1U : 0U,
            .shown = static_cast<std::uint32_t>(settings.shown),
            .sharp = sharp};
        // The doubles at the word offsets of colour_ranges.comp.
        std::vector<double> values{detail::luminance_red,
                                   detail::luminance_green,
                                   detail::luminance_blue,
                                   half_root_three,
                                   inverse_root_three,
                                   detail::luminance_green - detail::luminance_blue,
                                   degree,
                                   settings.free_cos,
                                   settings.free_sin,
                                   settings.free_inner,
                                   settings.free_outer,
                                   settings.colour_low,
                                   settings.colour_high,
                                   settings.shadow_low,
                                   settings.shadow_high,
                                   settings.highlight_low,
                                   settings.highlight_high};
        for (std::size_t i = 0; i < fixed_colour_range_count; ++i) {
            values.push_back(settings.centre_cos[i]);
            values.push_back(settings.centre_sin[i]);
            values.push_back(settings.borders[i].cos_border);
            values.push_back(settings.borders[i].sin_border);
            values.push_back(settings.borders[i].tan_half);
        }
        for (const Change& change : settings.changes) {
            values.push_back(change.turn);
            values.push_back(change.chroma);
            values.push_back(change.lightness);
        }
        const Series& terms = series_terms();
        values.insert(values.end(), terms.sine.begin(), terms.sine.end());
        values.insert(values.end(), terms.cosine.begin(), terms.cosine.end());
        std::vector<std::uint32_t> constants;
        for (const double value : values) {
            const detail::Float64Words words = detail::float64_words(value);
            constants.push_back(words.low);
            constants.push_back(words.high);
        }
        const std::vector<std::vector<std::byte>> blocks{
            detail::tile_parameters(kernel_parameters)};
        const detail::TileKernel kernel{.name = "colour_ranges",
                                        .source = kernels::colour_ranges,
                                        .margin = 0,
                                        .passes = 1,
                                        .scratch_planes = 0,
                                        .constants = constants};
        return detail::run_tile_kernel(input, kernel, blocks, context);
    }
};

} // namespace

std::unique_ptr<Process> make_colour_ranges() { return std::make_unique<ColourRanges>(); }

} // namespace processes

std::optional<double> colour_hue(double red, double green, double blue) {
    if (!processes::coloured(red, green, blue)) {
        return std::nullopt;
    }
    const double a = red - 0.5 * (green + blue);
    const double b = processes::half_root_three * (green - blue);
    double hue = std::atan2(b, a) / processes::degree;
    if (hue < 0.0) {
        hue += 360.0;
    }
    return hue >= 360.0 ? 0.0 : hue;
}

namespace {

/// The chroma vector of a pure colour of the hue.
std::pair<double, double> chroma_of_hue(double hue) {
    return {std::cos(hue * processes::degree), std::sin(hue * processes::degree)};
}

} // namespace

std::array<double, colour_range_count> colour_range_weights(const ParameterSet& parameters,
                                                            double hue) {
    const processes::Settings settings = processes::settings_for(parameters);
    const auto [a, b] = chroma_of_hue(hue);
    std::array<double, colour_range_count> weights{};
    const processes::FixedWeights fixed = processes::fixed_weights(settings, a, b);
    weights[fixed.first] = 1.0 - fixed.second;
    weights[(fixed.first + 1) % fixed_colour_range_count] += fixed.second;
    weights[free_colour_range] = processes::free_weight(settings, a, b);
    return weights;
}

ColourRangeChange colour_range_change(const ParameterSet& parameters, double hue) {
    const processes::Settings settings = processes::settings_for(parameters);
    const std::array<double, colour_range_count> weights = colour_range_weights(parameters, hue);
    ColourRangeChange change;
    double chroma = 0.0;
    double lightness = 0.0;
    for (std::size_t range = 0; range < fixed_colour_range_count; ++range) {
        change.hue_shift += weights[range] * settings.changes[range].turn;
        chroma += weights[range] * settings.changes[range].chroma;
        lightness += weights[range] * settings.changes[range].lightness;
    }
    const processes::Change& free = settings.changes[free_colour_range];
    const double free_weight = weights[free_colour_range];
    change.hue_shift += free.turn * free_weight;
    change.chroma = (1.0 + chroma) * (1.0 + free.chroma * free_weight);
    change.lightness = (1.0 + lightness) * (1.0 + free.lightness * free_weight);
    return change;
}

std::size_t colour_range_at(const ParameterSet& parameters, double hue) {
    const std::array<double, colour_range_count> weights = colour_range_weights(parameters, hue);
    const auto first = weights.begin();
    return static_cast<std::size_t>(
        std::max_element(first, first + static_cast<std::ptrdiff_t>(fixed_colour_range_count)) -
        first);
}

bool colour_range_changed(const ParameterSet& parameters, std::size_t range) {
    const ProcessDeclaration& declaration = parameters.declaration();
    const std::string prefix = std::string(range_table.at(range).identifier) + '_';
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        if (parameter.identifier.starts_with(prefix) &&
            parameters.value(parameter.identifier) != parameter.default_value()) {
            return true;
        }
    }
    return false;
}

} // namespace starbench
