// SPDX-License-Identifier: GPL-3.0-or-later

// Colour images from one-channel images and back: combining the stacks of a monochrome camera
// (taken through red, green and blue filters, or narrowband filters such as H-alpha, O III and
// S II) into a colour image, by a plain assignment or a weighted mix, with the common palettes as
// presets, or from the components of another colour space (HSV, HSI, CIE XYZ, CIE L*a*b*, CIE
// L*c*h*); taking L* from a separate luminance frame in CIE L*a*b*; and
// taking a colour image apart into its channels or the components of a colour space, its
// lightness or its luminance.
//
// These are not processes (starbench/process.h): a process changes one image, these make new
// images from several or several from one. Each function computes its result into new images
// and leaves its inputs as they are. docs/procedures/channels.md describes them, and
// docs/methods/colour-spaces.md gives the formulas, the colour model and its literature.
//
// Results never depend on the number of threads: every sample is computed from the samples of
// its own pixel alone, in double precision with the operations in a fixed order, and rounded once
// to float.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

// --- Filters ------------------------------------------------------------------------------------

/// The filter a one-channel image was taken through, as far as the presets need to tell sources
/// apart.
enum class ChannelFilter {
    red,
    green,
    blue,
    /// A luminance (clear, or UV/IR-cut) filter.
    luminance,
    /// Hydrogen alpha, 656.3 nm.
    h_alpha,
    /// Doubly ionised oxygen, 500.7 nm.
    o_iii,
    /// Singly ionised sulphur, 671.6 nm.
    s_ii,
    /// Any other filter, or one that is not known.
    other,
};

/// A filter as data: its identifier (for the command line, Python and saved files), its label for
/// the user, and the letter that stands for it in the short name of a mix (see
/// channel_mix_letters).
struct ChannelFilterInfo {
    ChannelFilter filter = ChannelFilter::other;
    std::string_view identifier;
    std::string_view label;
    char letter = 'X';
};

/// Every filter, in the order of the enumeration.
[[nodiscard]] std::span<const ChannelFilterInfo> channel_filters() noexcept;
[[nodiscard]] const ChannelFilterInfo& channel_filter_info(ChannelFilter filter) noexcept;
[[nodiscard]] std::optional<ChannelFilter> channel_filter_from_identifier(std::string_view text);

/// The filter a name stands for, as image headers and the names of filter wheels write it: case,
/// spaces, hyphens and other punctuation do not count, nor does a bandwidth at the end ("Ha 7nm",
/// "OIII-3nm"). Recognised: R, Red; G, Green; B, Blue; L, Lum, Luminance, Clear; H, Ha, H-alpha,
/// Hα, Halpha, Hydrogen alpha; O, O3, OIII; S, S2, SII. Nothing for any other name.
[[nodiscard]] std::optional<ChannelFilter> recognise_channel_filter(std::string_view name);

/// The filter the header records (the keyword FILTER, a string), recognised as above; nothing
/// if the header has no such keyword or a name that is not recognised.
[[nodiscard]] std::optional<ChannelFilter> header_channel_filter(const ImageMetadata& metadata);

// --- Combining channels --------------------------------------------------------------------------

/// The channels of a colour image: red, green and blue.
inline constexpr std::size_t colour_channel_count = 3;

/// The keywords in which a colour image combined from one-channel images records the filter of
/// its red, green and blue channel: the FILTER of the one image that makes the channel.
inline constexpr std::array<std::string_view, colour_channel_count> channel_filter_keywords{
    "FILTER_R", "FILTER_G", "FILTER_B"};

/// "red", "green" or "blue"; and the suffix of the name of a split channel, "R", "G" or "B".
[[nodiscard]] std::string_view colour_channel_name(std::size_t channel);
[[nodiscard]] std::string_view colour_channel_suffix(std::size_t channel);

// --- Colour spaces ------------------------------------------------------------------------------

/// The colour space whose three components the sources of combine_channels are, and into whose
/// components split_channels takes a colour image apart. Every space describes the same colours:
/// those of the colour model the program assumes everywhere (docs/methods/colour-spaces.md),
/// sRGB-encoded samples with the primaries and the D65 white of IEC 61966-2-1 (BT.709 luminance
/// weights), with the conversions of replace_lightness.
///
/// Every component is a sample from 0 to 1, as follows (r, g, b the samples of the pixel as they
/// are, R, G, B the samples decoded with the sRGB transfer function, extended to negative values by
/// symmetry):
///
/// - rgb: red, green, blue: the samples themselves.
/// - hsv: hue, saturation, value of the hexcone model of A. R. Smith, "Color gamut transform
///   pairs", SIGGRAPH 1978, on r, g, b: value V = max(r, g, b); saturation S = (V - min) / V,
///   0 where V <= 0; hue the hexcone angle as a fraction of the full turn, 0 red, 1/6 yellow,
///   1/3 green, 1/2 cyan, 2/3 blue, 5/6 magenta, from 0 up to but not including 1.
/// - hsi: hue, saturation, intensity as R. C. Gonzalez and R. E. Woods, "Digital Image
///   Processing", 3rd edition (2008), section 6.2.3, define them on r, g, b: intensity
///   I = (r + g + b) / 3; saturation S = 1 - min(r, g, b) / I, 0 where I <= 0; hue the angle
///   theta of the textbook (0 red, 1/3 green, 2/3 blue) as a fraction of the full turn.
/// - xyz: CIE XYZ (CIE 15:2004) of R, G, B, each relative to the white: X / Xn, Y / Yn, Z / Zn
///   with the white of the sRGB matrix (Xn = 0.9505, Yn = 1, Zn = 1.0890), so that white is
///   (1, 1, 1) and Y / Yn is the relative luminance.
/// - lab: CIE 1976 L*a*b* (CIE 15:2004, 8.2.1) of that XYZ: L* / 100; 0.5 + a* / 256 and
///   0.5 + b* / 256, so that a* and b* from -128 to 128 fill 0 to 1 and a grey is 0.5.
/// - lch: CIE 1976 L*C*h (CIE 15:2004, 8.2.1) of the same: L* / 100; the chroma
///   C* = sqrt(a*^2 + b*^2) / 200; the hue angle h = atan2(b*, a*) as a fraction of the full turn
///   (0 the direction of +a*, 1/4 that of +b*), from 0 up to but not including 1.
///
/// A hue is undefined for a grey (r = g = b, or C* = 0): it is 0 there. A hue given to
/// combine_channels may lie outside 0 to 1: it is taken modulo 1, a full turn.
enum class ColourSpace {
    rgb,
    hsv,
    hsi,
    xyz,
    lab,
    lch,
};

/// A component of a colour space as data: its identifier (for Python and saved files), its label
/// for the user, the suffix of the name of an image split into it ("H" in "M42_H") and how its
/// values map to 0 to 1, for the user.
struct ColourComponentInfo {
    std::string_view identifier;
    std::string_view label;
    std::string_view suffix;
    std::string_view range;
};

/// A colour space as data: identifier, label and its three components, in order.
struct ColourSpaceInfo {
    ColourSpace space = ColourSpace::rgb;
    std::string_view identifier;
    std::string_view label;
    std::array<ColourComponentInfo, colour_channel_count> components;
    /// The component that is itself the brightness replace_lightness puts in (Y of XYZ, L* of
    /// L*a*b* and L*c*h*); none for RGB, HSV and HSI. Where there is one, replacing the
    /// lightness after combining makes no sense: the luminance image is that component.
    std::optional<std::size_t> lightness_component;
};

/// Every colour space, in the order of the enumeration.
[[nodiscard]] std::span<const ColourSpaceInfo> colour_spaces() noexcept;
[[nodiscard]] const ColourSpaceInfo& colour_space_info(ColourSpace space) noexcept;
[[nodiscard]] std::optional<ColourSpace> colour_space_from_identifier(std::string_view text);

/// A one-channel image to combine, with the name messages and HISTORY entries give it.
struct ChannelSource {
    /// Must not be null and must outlive the call.
    const Image* image = nullptr;
    std::string name;
    /// The filter, for presets: what the user assigned, or else header_channel_filter.
    ChannelFilter filter = ChannelFilter::other;
    /// The source's header when it is not the image's own, such as the header of a document
    /// whose render the image is (a render has none); null for the image's own. Must outlive the
    /// call.
    const ImageMetadata* metadata = nullptr;
};

/// How much each source contributes to each channel of the colour image: weights[c][s] is the
/// weight of source s in channel c (0 red, 1 green, 2 blue). Each channel is the weighted sum of
/// the sources, as the weights stand: they are not normalised. A weight of 0 leaves the source
/// out of that channel entirely (its NaN samples do not reach it either).
struct ChannelMix {
    std::array<std::vector<double>, colour_channel_count> weights;

    friend bool operator==(const ChannelMix&, const ChannelMix&) = default;
};

/// The plain case: three sources, the first red, the second green, the third blue, each channel
/// a copy of its source, bit for bit.
[[nodiscard]] ChannelMix plain_channel_mix();

/// One term of a preset: a filter and its weight.
struct ChannelPresetTerm {
    ChannelFilter filter = ChannelFilter::other;
    double weight = 1.0;
};

/// A common palette: which filters make red, green and blue, and with what weights.
struct ChannelPreset {
    /// "rgb", "sho", ...: the letters of the sources of red, green and blue (channel_filter_info),
    /// with an underscore between the channels where a channel mixes several.
    std::string_view identifier;
    /// What it maps, for the user, such as "S II, H-alpha, O III to red, green, blue".
    std::string_view label;
    std::array<std::vector<ChannelPresetTerm>, colour_channel_count> channels;

    /// The filters the preset uses, each once, in the order they first appear in red, green and
    /// blue.
    [[nodiscard]] std::vector<ChannelFilter> filters() const;
};

/// The presets: rgb (red, green, blue), sho (S II, H-alpha, O III to red, green, blue), hso
/// (H-alpha, S II, O III), hoo (H-alpha to red, O III to green and blue), h_ho_o (as hoo with
/// green half H-alpha, half O III) and hs_o_o (red half H-alpha, half S II, O III to green and
/// blue).
[[nodiscard]] std::span<const ChannelPreset> channel_presets();
/// The preset with that identifier, or null.
[[nodiscard]] const ChannelPreset* find_channel_preset(std::string_view identifier);

/// The mix of a preset for sources with the given filters: each term goes to the one source of
/// its filter. Throws ParameterError (parameter "preset") naming the filter if no source or more
/// than one has a filter the preset needs. Sources whose filter the preset does not use get the
/// weight 0.
[[nodiscard]] ChannelMix preset_channel_mix(const ChannelPreset& preset,
                                            std::span<const ChannelFilter> source_filters);

// --- Colours of sources ----------------------------------------------------------------------

/// A colour for a one-channel source: another way to state its weights in red, green and blue,
/// not a second arithmetic. The weights are strength x (r, g, b) of the colour of the hexcone of
/// A. R. Smith, "Color gamut transform pairs", SIGGRAPH 1978, at the value 1 with this hue and
/// saturation:
///
///     h = hue modulo 360, sector i = floor(h / 60), f = h / 60 - i
///     pure colour p: i = 0 (1, f, 0), 1 (1 - f, 1, 0), 2 (0, 1, f), 3 (0, 1 - f, 1),
///                    4 (f, 0, 1), 5 (1, 0, 1 - f)
///     colour c = p + (1 - saturation) (1 - p),   weights = strength x c
///
/// so that 0 is red, 60 yellow, 120 green, 180 cyan, 240 blue and 300 magenta, and a saturation of
/// 1 gives the pure colour exactly. The largest weight is the strength: the weights are not scaled
/// to equal brightness (a yellow source weighs in red and green with the strength each), so that
/// every preset is a set of colours whose weights are the preset's bit for bit
/// (preset_channel_colours).
struct ChannelColour {
    /// Degrees, taken modulo 360.
    double hue = 0.0;
    /// The largest of the weights, from 0.
    double strength = 1.0;
    /// From 0 (white: equal weights in all three channels) to 1 (the pure colour of the hue).
    double saturation = 1.0;

    friend bool operator==(const ChannelColour&, const ChannelColour&) = default;
};

/// The range of a colour's strength as the program offers it, in Combine Channels and in Add
/// Narrowband alike: up to 4, the range of the weights of Combine Channels' table; the engine
/// takes any finite strength from 0.
inline constexpr double channel_colour_strength_maximum = 4.0;

/// The weights of a colour in red, green and blue, as stated at ChannelColour.
[[nodiscard]] std::array<double, colour_channel_count>
channel_colour_weights(const ChannelColour& colour) noexcept;

/// The colour whose weights these are, the inverse of channel_colour_weights: the strength is the
/// largest weight, the saturation (largest - smallest) / largest, the hue that of the hexcone (0
/// for a grey); weights all 0 give the strength 0 with the hue 0 and the saturation 1. Nothing for
/// a weight that is negative or not finite, which no colour has. channel_colour_weights of the
/// result gives the weights back within rounding, and exactly for the weights of the presets.
[[nodiscard]] std::optional<ChannelColour>
channel_colour_of_weights(const std::array<double, colour_channel_count>& weights) noexcept;

/// Why a colour cannot be used, for the user, naming the source; empty if it can: a hue that is not
/// finite, a strength that is not a finite number from 0, a saturation that is not a number from
/// 0 to 1.
[[nodiscard]] std::string channel_colour_problem(const ChannelColour& colour,
                                                 std::string_view source_name);

/// The mix in which each source has the weights of its colour (channel_colour_weights): weights[c]
/// [s] is the weight of colour s in channel c. Throws ParameterError (parameter "colours") with
/// channel_colour_problem's message for a colour that cannot be used, naming the source by its
/// number.
[[nodiscard]] ChannelMix colour_channel_mix(std::span<const ChannelColour> colours);

/// The colours of the sources with the given filters in a preset: the colour of each source's
/// weights in preset_channel_mix (channel_colour_of_weights), so that colour_channel_mix of them
/// is that mix bit for bit; a source the preset does not use has the strength 0. Throws as
/// preset_channel_mix.
[[nodiscard]] std::vector<ChannelColour>
preset_channel_colours(const ChannelPreset& preset, std::span<const ChannelFilter> source_filters);

/// The short name of a mix: per channel the letters of its sources with a weight other than 0,
/// in the order of the sources, in brackets where there are several: "RGB", "SHO", "H[HO]O".
[[nodiscard]] std::string channel_mix_letters(std::span<const ChannelFilter> source_filters,
                                              const ChannelMix& mix);

/// Why the sources cannot be combined with the mix, for the user; empty if they can. In this
/// order: no sources; a source that is null or empty, or has other than one channel; sources of
/// different sizes (naming the source that differs from the first and the sizes, and saying that
/// frames must be registered onto each other first); a mix with other than one weight per source
/// in a channel, a weight that is not finite, or a channel without a weight other than 0.
[[nodiscard]] std::string channel_combination_problem(std::span<const ChannelSource> sources,
                                                      const ChannelMix& mix);

/// The same for sources that are the components of a colour space: the channels of the mix are
/// the components of the space, in order. In a space other than RGB, after the problems above,
/// each component must take exactly one source, with the weight 1 (weights and presets mix in
/// RGB only); the message names the component and says so.
[[nodiscard]] std::string channel_combination_problem(std::span<const ChannelSource> sources,
                                                      const ChannelMix& mix, ColourSpace space);

/// Combines one-channel images into a colour image: channel c at pixel i is the sum over the
/// sources s with weights[c][s] != 0, in the order of the sources, of weights[c][s] x source_s[i],
/// in double precision, rounded once to float (a sum too large for a float becomes infinite). A
/// channel with a single weight of 1 is a copy of its source, bit for bit. NaN and infinities
/// follow IEEE 754: a sample without a value in a source makes the channels it contributes to
/// NaN at that pixel.
///
/// The header is that of result_metadata (starbench/result_metadata.h) for the sources that
/// contribute, in the order in which they first contribute (by channel, then by source), as a
/// colour image made from channels: the astrometric solution when the sources' solutions agree
/// (or some sources have one and all have the same size), the keywords on which they agree,
/// without FILTER and NCOMBINE; then, for each channel that a single source makes, that source's
/// FILTER as the channel's (channel_filter_keywords), so that the colour calibration can suggest
/// the filters (starbench/camera_suggestions.h); then HISTORY entries that name every channel's
/// sources and weights. No ICC profile (a profile of a one-channel image does not describe a colour
/// image). Why the sources' solution was not carried over goes to the context's messages.
///
/// Throws ProcessError with channel_combination_problem's message (ParameterError, parameter
/// "weights", for problems of the mix) and ProcessCancelled.
[[nodiscard]] Image combine_channels(std::span<const ChannelSource> sources, const ChannelMix& mix,
                                     const ExecutionContext& context = {});

/// Combines one-channel images that are the components of a colour space (ColourSpace, in its
/// order, each from 0 to 1 as stated there) into the colour image they describe. With
/// ColourSpace::rgb this is the function above, bit for bit. In another space each component
/// takes one source with the weight 1 (channel_combination_problem); presets, which map filters
/// to red, green and blue, mean nothing there. The conversion is computed per pixel in double
/// precision and rounded once to float.
///
/// A colour the components describe may lie outside the range 0 to 1 (an HSI saturation too
/// large for its intensity, a* and b* outside the colours of sRGB, a luminance above white). As
/// replace_lightness treats such colours, it moves in linear RGB towards the grey of its
/// luminance just far enough, and what rounding leaves outside is clamped: luminance and dominant
/// wavelength stay, the saturation drops. The range is 0 to 1, widened to that grey where the
/// luminance itself lies outside it (a Y or L* above white gives that grey), so that the
/// luminance is never cut. A sample outside the range by no more than 2^-18, as the rounding of
/// the components to float leaves the colours on the edge of the range, is put on the limit
/// without moving the colour. HSV and HSI results inside the range are the formulas' samples as
/// they stand. A pixel with a component that is not finite is NaN in all three channels.
///
/// The header is made as by the function above, with HISTORY entries that name the space and
/// each component's source. Throws as the function above.
[[nodiscard]] Image combine_channels(std::span<const ChannelSource> sources, const ChannelMix& mix,
                                     ColourSpace space, const ExecutionContext& context = {});

// --- Lightness
// ------------------------------------------------------------------------------------

/// The range and the default of the strength of replace_lightness.
inline constexpr double lightness_strength_minimum = 0.0;
inline constexpr double lightness_strength_maximum = 1.0;
inline constexpr double lightness_strength_default = 1.0;

/// The CIE 1976 lightness L* (0 to 100) of a sample as the program takes a stretched sample: the
/// value of an sRGB-encoded grey, decoded with the sRGB transfer function (extended to negative
/// values by symmetry) and taken as the relative luminance Y with the white Yn = 1.
[[nodiscard]] double sample_lightness(double sample) noexcept;

/// Why the lightness of the colour image cannot be replaced by the luminance image with the
/// strength, for the user; empty if it can: an image that is empty, a colour image without three
/// channels, a luminance image without one, images of different sizes (named, with the sizes and
/// the advice to register them onto each other first), a strength that is not a number from 0 to
/// 1.
[[nodiscard]] std::string lightness_replacement_problem(const Image& colour,
                                                        std::string_view colour_name,
                                                        const Image& luminance,
                                                        std::string_view luminance_name,
                                                        double strength);

/// Transfers L* from a mono frame to an RGB image in CIE L*a*b*. Each
/// pixel's L* becomes (1 - strength) L* + strength L*_luminance, its a* and b* stay. The samples
/// of both images are taken as sRGB-encoded (stretched) values with the primaries and the D65
/// white of IEC 61966-2-1, which the program assumes everywhere (BT.709 luminance weights). Meant
/// for stretched images: in a linear one the lightness of a dark sky is very small. Where the new
/// colour lies outside the range of the pixel (0 to 1, widened to its samples), it moves in linear
/// RGB towards the grey of its luminance just far enough: lightness and dominant wavelength stay,
/// the saturation drops. Strength 1 gives each pixel the lightness of the luminance image
/// (within the rounding to float); strength 0 gives the colour image back (each sample within
/// one unit in the last place of a float, or within 1e-14 near 0). A grey pixel stays grey, bit
/// for bit. A pixel with a sample that is
/// not finite, in the colour or the luminance image, is NaN in all three channels.
///
/// The header is that of result_metadata for the luminance image and the colour image, in this
/// order, as a colour image made from channels (the solution when theirs agree, the keywords on
/// which they agree), with a HISTORY entry with the luminance image's name and the strength; the
/// ICC profile is the colour image's. luminance_metadata, if given, is the luminance image's
/// header when it is not the image's own (as ChannelSource::metadata). Why a solution was not
/// carried over goes to the context's messages. Throws ProcessError (ParameterError for the
/// strength) with the message of lightness_replacement_problem, and ProcessCancelled.
[[nodiscard]] Image replace_lightness(const Image& colour, std::string_view colour_name,
                                      const Image& luminance, std::string_view luminance_name,
                                      double strength = lightness_strength_default,
                                      const ExecutionContext& context = {},
                                      const ImageMetadata* luminance_metadata = nullptr);

// --- Taking a colour image apart
// ------------------------------------------------------------------

/// The three channels of a colour image as one-channel images, red, green and blue, each a copy
/// of its channel bit for bit, with the image's header keywords (result_metadata of the image:
/// all of them, the astrometric solution too, since the pixels stay where they are) and a
/// HISTORY entry that names the channel and the image (name); without the ICC profile. Throws
/// ProcessError for an image without three channels.
[[nodiscard]] std::vector<Image> split_channels(const Image& colour, std::string_view name,
                                                const ExecutionContext& context = {});

/// The three components of a colour image in a colour space (ColourSpace, each from 0 to 1 as
/// stated there) as one-channel images, in the order of the space, with the image's header
/// keywords and a HISTORY entry that names the component, the space and the image; without the
/// ICC profile. With ColourSpace::rgb this is the function above, bit for bit. Otherwise each
/// component is computed per pixel in double precision and rounded once to float; a pixel with a
/// sample that is not finite is NaN in all three. Combining the components again in the same space
/// gives an image with samples from 0 to 1 back within the rounding to float
/// (docs/methods/colour-spaces.md gives the errors measured). Throws ProcessError for an image
/// without three channels, and ProcessCancelled.
[[nodiscard]] std::vector<Image> split_channels(const Image& colour, std::string_view name,
                                                ColourSpace space,
                                                const ExecutionContext& context = {});

/// What extract_luminance measures.
enum class LuminanceKind {
    /// The sample of the grey that has the pixel's CIE L*, in the terms of replace_lightness: for
    /// stretched images, and the counterpart of replace_lightness (replacing the lightness by the
    /// extracted one at strength 1 gives the image back within rounding).
    lightness,
    /// The linear luminance Y = 0.2126 R + 0.7152 G + 0.0722 B of the samples as they are (ITU-R
    /// BT.709), as curves, the selections and the blend modes of layers measure brightness: for
    /// linear images, where it is proportional to the light.
    luminance,
};

/// A kind as data: identifier, label and help for the user.
struct LuminanceKindInfo {
    LuminanceKind kind = LuminanceKind::lightness;
    std::string_view identifier;
    std::string_view label;
    std::string_view help;
};
[[nodiscard]] std::span<const LuminanceKindInfo> luminance_kinds() noexcept;
[[nodiscard]] const LuminanceKindInfo& luminance_kind_info(LuminanceKind kind) noexcept;
[[nodiscard]] std::optional<LuminanceKind> luminance_kind_from_identifier(std::string_view text);

/// The lightness or the luminance of a colour image as a one-channel image, with the image's
/// header keywords and a HISTORY entry; without the ICC profile. NaN and infinities follow IEEE
/// 754 (a NaN in any channel gives NaN). Throws ProcessError for an image without three channels,
/// and ProcessCancelled.
[[nodiscard]] Image extract_luminance(const Image& colour, std::string_view name,
                                      LuminanceKind kind = LuminanceKind::lightness,
                                      const ExecutionContext& context = {});

} // namespace starbench
