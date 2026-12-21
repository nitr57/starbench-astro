// SPDX-License-Identifier: GPL-3.0-or-later

// Combining channels, replacing the lightness and taking colour images apart
// (starbench/channels.h). docs/architecture.md, section "Channels", gives the formulas and the
// literature; the lightness follows CIE L*a*b* (CIE 1976) as given in G. Wyszecki and W. S.
// Stiles, "Color Science", 2nd edition (Wiley 1982), section 3.3.9, with the sRGB primaries, white
// point and transfer function of IEC 61966-2-1 (1999). The colour spaces of the components and
// their literature are in channels/colour_spaces.h.

#include <starbench/channels.h>
#include <starbench/result_metadata.h>

#include "channels/colour_spaces.h"
#include "channels/lightness.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

/// Pixels per block of the parallel loops. The split depends only on the image size.
constexpr std::size_t pixels_per_block = std::size_t{1} << 15U;

constexpr std::array<ChannelFilterInfo, 8> filter_table{{
    {ChannelFilter::red, "red", "Red", 'R'},
    {ChannelFilter::green, "green", "Green", 'G'},
    {ChannelFilter::blue, "blue", "Blue", 'B'},
    {ChannelFilter::luminance, "luminance", "Luminance", 'L'},
    {ChannelFilter::h_alpha, "h_alpha", "H-alpha", 'H'},
    {ChannelFilter::o_iii, "o_iii", "O III", 'O'},
    {ChannelFilter::s_ii, "s_ii", "S II", 'S'},
    {ChannelFilter::other, "other", "Other", 'X'},
}};

constexpr std::array<LuminanceKindInfo, 2> luminance_kind_table{{
    {LuminanceKind::lightness, "lightness", "Lightness",
     "The grey of the same CIE L* as each pixel, taking the samples as stretched (sRGB-encoded) "
     "values: for stretched images, and what Combine Channels puts back as the lightness."},
    {LuminanceKind::luminance, "luminance", "Luminance",
     "The linear luminance 0.2126 R + 0.7152 G + 0.0722 B of the samples as they are: for "
     "linear images, where it is proportional to the light."},
}};

constexpr std::array<ColourSpaceInfo, 6> colour_space_table{{
    {ColourSpace::rgb,
     "rgb",
     "RGB",
     {{{"red", "Red", "R", "The red sample as it is."},
       {"green", "Green", "G", "The green sample as it is."},
       {"blue", "Blue", "B", "The blue sample as it is."}}},
     std::nullopt},
    {ColourSpace::hsv,
     "hsv",
     "HSV",
     {{{"hue", "Hue", "H",
        "The hue as a fraction of the full turn: 0 red, 1/3 green, 2/3 blue; 0 for a grey."},
       {"saturation", "Saturation", "S", "(V - min) / V: 0 for a grey, 1 for a pure colour."},
       {"value", "Value", "V", "The largest of the red, green and blue samples."}}},
     std::nullopt},
    {ColourSpace::hsi,
     "hsi",
     "HSI",
     {{{"hue", "Hue", "H",
        "The hue as a fraction of the full turn: 0 red, 1/3 green, 2/3 blue; 0 for a grey."},
       {"saturation", "Saturation", "S", "1 - min / I: 0 for a grey, 1 for a pure colour."},
       {"intensity", "Intensity", "I", "The mean of the red, green and blue samples."}}},
     std::nullopt},
    {ColourSpace::xyz,
     "xyz",
     "CIE XYZ",
     {{{"x", "X", "X", "X / Xn of the decoded samples: 1 for white."},
       {"y", "Y", "Y", "Y / Yn, the relative luminance of the decoded samples: 1 for white."},
       {"z", "Z", "Z", "Z / Zn of the decoded samples: 1 for white."}}},
     1},
    {ColourSpace::lab,
     "lab",
     "CIE L*a*b*",
     {{{"lightness", "L*", "L", "L* / 100: 0 for black, 1 for white."},
       {"a", "a*", "a",
        "0.5 + a* / 256: 0.5 for a grey, above it towards red, below towards green."},
       {"b", "b*", "b",
        "0.5 + b* / 256: 0.5 for a grey, above it towards yellow, below towards blue."}}},
     0},
    {ColourSpace::lch,
     "lch",
     "CIE L*c*h*",
     {{{"lightness", "L*", "L", "L* / 100: 0 for black, 1 for white."},
       {"chroma", "c*", "c", "The chroma C* / 200: 0 for a grey."},
       {"hue", "h*", "h",
        "The hue angle atan2(b*, a*) as a fraction of the full turn: 0 towards red (+a*), 1/4 "
        "towards yellow (+b*); 0 for a grey."}}},
     0},
}};

std::string size_text(const Image& image) {
    return std::to_string(image.width()) + " x " + std::to_string(image.height()) + " pixels";
}

std::string quoted(std::string_view name) { return "'" + std::string(name) + "'"; }

std::string different_size_message(std::string_view name, const Image& image,
                                   std::string_view first_name, const Image& first) {
    return quoted(name) + " is " + size_text(image) + ", but " + quoted(first_name) + " is " +
           size_text(first) +
           ". The images must have the same size: register the frames onto each other first.";
}

void add_history(ImageMetadata& metadata, std::string entry) {
    metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
}

/// The header keywords of a result made from the image alone, of its size: without the ICC
/// profile, which describes the image's own kind of colour.
ImageMetadata keywords_of(const Image& image) { return result_metadata(image); }

/// Lower case ASCII letters and digits of a name; the Greek alpha (UTF-8 CE B1, or CE 91) as
/// "alpha"; everything else left out.
std::string normalised_filter_name(std::string_view name) {
    std::string text;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const auto c = static_cast<unsigned char>(name[i]);
        if (c == 0xCEU && i + 1 < name.size() &&
            (static_cast<unsigned char>(name[i + 1]) == 0xB1U ||
             static_cast<unsigned char>(name[i + 1]) == 0x91U)) {
            text += "alpha";
            ++i;
        } else if (c >= 'A' && c <= 'Z') {
            text.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            text.push_back(static_cast<char>(c));
        }
    }
    // A bandwidth at the end: digits followed by "nm".
    if (text.size() > 2 && text.ends_with("nm")) {
        std::size_t end = text.size() - 2;
        std::size_t begin = end;
        while (begin > 0 && detail::is_digit(text[begin - 1])) {
            --begin;
        }
        if (begin < end && begin > 0) {
            text.erase(begin);
        }
    }
    return text;
}

// --- Lightness: CIE L*a*b* over sRGB (channels/lightness.h)
// ---------------------------------------

/// One pixel of replace_lightness: a* and b* stay.
std::array<float, 3> replaced_pixel(float red, float green, float blue, float luminance,
                                    double strength) noexcept {
    return detail::lightness_replaced_pixel(red, green, blue, luminance, strength,
                                            detail::ChromaRule::keep_chroma);
}

std::string colour_image_problem(const Image& image, std::string_view name) {
    if (image.empty()) {
        return quoted(name) + " is empty.";
    }
    if (image.channels() != colour_channel_count) {
        return quoted(name) + " has " + std::to_string(image.channels()) +
               (image.channels() == 1 ? " channel" : " channels") +
               "; a colour image has three (red, green, blue).";
    }
    return {};
}

} // namespace

// --- Filters ------------------------------------------------------------------------------------

std::span<const ChannelFilterInfo> channel_filters() noexcept { return filter_table; }

const ChannelFilterInfo& channel_filter_info(ChannelFilter filter) noexcept {
    for (const ChannelFilterInfo& info : filter_table) {
        if (info.filter == filter) {
            return info;
        }
    }
    return filter_table.back();
}

std::optional<ChannelFilter> channel_filter_from_identifier(std::string_view text) {
    for (const ChannelFilterInfo& info : filter_table) {
        if (info.identifier == text) {
            return info.filter;
        }
    }
    return std::nullopt;
}

std::optional<ChannelFilter> recognise_channel_filter(std::string_view name) {
    struct Spelling {
        std::string_view text;
        ChannelFilter filter;
    };
    static constexpr std::array<Spelling, 20> spellings{{
        {"r", ChannelFilter::red},
        {"red", ChannelFilter::red},
        {"g", ChannelFilter::green},
        {"green", ChannelFilter::green},
        {"b", ChannelFilter::blue},
        {"blue", ChannelFilter::blue},
        {"l", ChannelFilter::luminance},
        {"lum", ChannelFilter::luminance},
        {"luminance", ChannelFilter::luminance},
        {"clear", ChannelFilter::luminance},
        {"h", ChannelFilter::h_alpha},
        {"ha", ChannelFilter::h_alpha},
        {"halpha", ChannelFilter::h_alpha},
        {"hydrogenalpha", ChannelFilter::h_alpha},
        {"o", ChannelFilter::o_iii},
        {"o3", ChannelFilter::o_iii},
        {"oiii", ChannelFilter::o_iii},
        {"s", ChannelFilter::s_ii},
        {"s2", ChannelFilter::s_ii},
        {"sii", ChannelFilter::s_ii},
    }};
    const std::string text = normalised_filter_name(name);
    for (const Spelling& spelling : spellings) {
        if (spelling.text == text) {
            return spelling.filter;
        }
    }
    return std::nullopt;
}

std::optional<ChannelFilter> header_channel_filter(const ImageMetadata& metadata) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == "FILTER") {
            if (const auto* text = std::get_if<std::string>(&keyword.value)) {
                return recognise_channel_filter(*text);
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// --- Combining channels -------------------------------------------------------------------------

std::string_view colour_channel_name(std::size_t channel) {
    static constexpr std::array<std::string_view, 3> names{"red", "green", "blue"};
    return names.at(channel);
}

std::string_view colour_channel_suffix(std::size_t channel) {
    static constexpr std::array<std::string_view, 3> suffixes{"R", "G", "B"};
    return suffixes.at(channel);
}

std::span<const ColourSpaceInfo> colour_spaces() noexcept { return colour_space_table; }

const ColourSpaceInfo& colour_space_info(ColourSpace space) noexcept {
    for (const ColourSpaceInfo& info : colour_space_table) {
        if (info.space == space) {
            return info;
        }
    }
    return colour_space_table.front();
}

std::optional<ColourSpace> colour_space_from_identifier(std::string_view text) {
    for (const ColourSpaceInfo& info : colour_space_table) {
        if (info.identifier == text) {
            return info.space;
        }
    }
    return std::nullopt;
}

ChannelMix plain_channel_mix() {
    ChannelMix mix;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        mix.weights[c].assign(colour_channel_count, 0.0);
        mix.weights[c][c] = 1.0;
    }
    return mix;
}

std::vector<ChannelFilter> ChannelPreset::filters() const {
    std::vector<ChannelFilter> found;
    for (const auto& terms : channels) {
        for (const ChannelPresetTerm& term : terms) {
            if (std::find(found.begin(), found.end(), term.filter) == found.end()) {
                found.push_back(term.filter);
            }
        }
    }
    return found;
}

std::span<const ChannelPreset> channel_presets() {
    using F = ChannelFilter;
    static const std::array<ChannelPreset, 6> presets{{
        {"rgb", "Red, green, blue", {{{{F::red, 1.0}}, {{F::green, 1.0}}, {{F::blue, 1.0}}}}},
        {"sho",
         "S II, H-alpha, O III to red, green, blue",
         {{{{F::s_ii, 1.0}}, {{F::h_alpha, 1.0}}, {{F::o_iii, 1.0}}}}},
        {"hso",
         "H-alpha, S II, O III to red, green, blue",
         {{{{F::h_alpha, 1.0}}, {{F::s_ii, 1.0}}, {{F::o_iii, 1.0}}}}},
        {"hoo",
         "H-alpha to red, O III to green and blue",
         {{{{F::h_alpha, 1.0}}, {{F::o_iii, 1.0}}, {{F::o_iii, 1.0}}}}},
        {"h_ho_o",
         "H-alpha to red, half H-alpha and half O III to green, O III to blue",
         {{{{F::h_alpha, 1.0}}, {{F::h_alpha, 0.5}, {F::o_iii, 0.5}}, {{F::o_iii, 1.0}}}}},
        {"hs_o_o",
         "Half H-alpha and half S II to red, O III to green and blue",
         {{{{F::h_alpha, 0.5}, {F::s_ii, 0.5}}, {{F::o_iii, 1.0}}, {{F::o_iii, 1.0}}}}},
    }};
    return presets;
}

const ChannelPreset* find_channel_preset(std::string_view identifier) {
    for (const ChannelPreset& preset : channel_presets()) {
        if (preset.identifier == identifier) {
            return &preset;
        }
    }
    return nullptr;
}

ChannelMix preset_channel_mix(const ChannelPreset& preset,
                              std::span<const ChannelFilter> source_filters) {
    ChannelMix mix;
    for (auto& weights : mix.weights) {
        weights.assign(source_filters.size(), 0.0);
    }
    for (const ChannelFilter filter : preset.filters()) {
        const auto count = std::count(source_filters.begin(), source_filters.end(), filter);
        const std::string label(channel_filter_info(filter).label);
        if (count == 0) {
            throw ParameterError("preset", std::string(preset.identifier) + " needs an image of " +
                                               label + ", and no source is marked " + label);
        }
        if (count > 1) {
            throw ParameterError("preset", std::string(preset.identifier) + " needs one image of " +
                                               label + ", and " + std::to_string(count) +
                                               " sources are marked " + label);
        }
    }
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        for (const ChannelPresetTerm& term : preset.channels[c]) {
            const auto source = static_cast<std::size_t>(
                std::find(source_filters.begin(), source_filters.end(), term.filter) -
                source_filters.begin());
            mix.weights[c][source] += term.weight;
        }
    }
    return mix;
}

// --- Colours of sources --------------------------------------------------------------------------

std::array<double, colour_channel_count>
channel_colour_weights(const ChannelColour& colour) noexcept {
    // The hexcone of A. R. Smith (SIGGRAPH 1978) at the value 1; h / 60 and its fraction are exact
    // for the hues of the presets (multiples of 30 degrees), so their weights are exact too.
    double hue = std::fmod(colour.hue, 360.0);
    if (hue < 0.0) {
        hue += 360.0;
    }
    if (!(hue < 360.0)) {
        hue = 0.0;
    }
    const double scaled = hue / 60.0;
    const double sector = std::floor(scaled);
    const double f = scaled - sector;
    std::array<double, colour_channel_count> pure{};
    switch (static_cast<int>(sector)) {
    case 0:
        pure = {1.0, f, 0.0};
        break;
    case 1:
        pure = {1.0 - f, 1.0, 0.0};
        break;
    case 2:
        pure = {0.0, 1.0, f};
        break;
    case 3:
        pure = {0.0, 1.0 - f, 1.0};
        break;
    case 4:
        pure = {f, 0.0, 1.0};
        break;
    default:
        pure = {1.0, 0.0, 1.0 - f};
        break;
    }
    std::array<double, colour_channel_count> weights{};
    const double whiteness = 1.0 - colour.saturation;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        weights[c] = colour.strength * (pure[c] + whiteness * (1.0 - pure[c]));
    }
    return weights;
}

std::optional<ChannelColour>
channel_colour_of_weights(const std::array<double, colour_channel_count>& weights) noexcept {
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0) {
            return std::nullopt;
        }
    }
    const auto [r, g, b] = weights;
    const double largest = std::max({r, g, b});
    const double smallest = std::min({r, g, b});
    if (largest == 0.0) {
        return ChannelColour{.hue = 0.0, .strength = 0.0, .saturation = 1.0};
    }
    const double spread = largest - smallest;
    double hue = 0.0;
    if (spread > 0.0) {
        if (largest == r) {
            hue = 60.0 * ((g - b) / spread);
            if (hue < 0.0) {
                hue += 360.0;
            }
        } else if (largest == g) {
            hue = 60.0 * (2.0 + (b - r) / spread);
        } else {
            hue = 60.0 * (4.0 + (r - g) / spread);
        }
        if (!(hue < 360.0)) {
            hue = 0.0;
        }
    }
    return ChannelColour{.hue = hue, .strength = largest, .saturation = spread / largest};
}

std::string channel_colour_problem(const ChannelColour& colour, std::string_view source_name) {
    const std::string of = " of " + quoted(source_name);
    if (!std::isfinite(colour.hue)) {
        return "The hue" + of + " is not a finite number.";
    }
    if (!std::isfinite(colour.strength) || colour.strength < 0.0) {
        return "The strength" + of + " is " + detail::shortest_real_text(colour.strength) +
               "; it must be a finite number from 0.";
    }
    if (!(colour.saturation >= 0.0 && colour.saturation <= 1.0)) {
        return "The saturation" + of + " is " + detail::shortest_real_text(colour.saturation) +
               "; it must be a number from 0 to 1.";
    }
    return {};
}

ChannelMix colour_channel_mix(std::span<const ChannelColour> colours) {
    ChannelMix mix;
    for (auto& weights : mix.weights) {
        weights.reserve(colours.size());
    }
    for (std::size_t s = 0; s < colours.size(); ++s) {
        if (std::string problem =
                channel_colour_problem(colours[s], "source " + std::to_string(s + 1));
            !problem.empty()) {
            throw ParameterError("colours", problem);
        }
        const std::array<double, colour_channel_count> weights = channel_colour_weights(colours[s]);
        for (std::size_t c = 0; c < colour_channel_count; ++c) {
            mix.weights[c].push_back(weights[c]);
        }
    }
    return mix;
}

std::vector<ChannelColour> preset_channel_colours(const ChannelPreset& preset,
                                                  std::span<const ChannelFilter> source_filters) {
    const ChannelMix mix = preset_channel_mix(preset, source_filters);
    std::vector<ChannelColour> colours;
    for (std::size_t s = 0; s < source_filters.size(); ++s) {
        // The weights of a preset are never negative.
        colours.push_back(
            channel_colour_of_weights({mix.weights[0][s], mix.weights[1][s], mix.weights[2][s]})
                .value_or(ChannelColour{.strength = 0.0}));
    }
    return colours;
}

std::string channel_mix_letters(std::span<const ChannelFilter> source_filters,
                                const ChannelMix& mix) {
    std::string letters;
    for (const auto& weights : mix.weights) {
        std::string channel;
        for (std::size_t s = 0; s < weights.size() && s < source_filters.size(); ++s) {
            if (weights[s] != 0.0) {
                channel.push_back(channel_filter_info(source_filters[s]).letter);
            }
        }
        letters += channel.size() > 1 ? "[" + channel + "]" : channel;
    }
    return letters;
}

namespace {

/// The problems of the sources alone (ProcessError), in the order channel_combination_problem
/// names them.
std::string sources_problem(std::span<const ChannelSource> sources) {
    if (sources.empty()) {
        return "There are no images to combine.";
    }
    for (std::size_t s = 0; s < sources.size(); ++s) {
        const ChannelSource& source = sources[s];
        const std::string name =
            source.name.empty() ? "source " + std::to_string(s + 1) : quoted(source.name);
        if (source.image == nullptr || source.image->empty()) {
            return "The image " + name + " is empty.";
        }
        if (source.image->channels() != 1) {
            return name + " has " + std::to_string(source.image->channels()) +
                   " channels; each image to combine must have one.";
        }
    }
    const Image& first = *sources.front().image;
    for (std::size_t s = 1; s < sources.size(); ++s) {
        const Image& image = *sources[s].image;
        if (image.width() != first.width() || image.height() != first.height()) {
            return different_size_message(sources[s].name, image, sources.front().name, first);
        }
    }
    return {};
}

/// A channel of the result in messages and HISTORY entries: "red" in RGB, else the label of the
/// component ("Hue", "L*").
std::string component_text(ColourSpace space, std::size_t channel) {
    if (space == ColourSpace::rgb) {
        return std::string(colour_channel_name(channel));
    }
    return std::string(colour_space_info(space).components.at(channel).label);
}

/// The problems of the mix (ParameterError).
std::string mix_problem(std::span<const ChannelSource> sources, const ChannelMix& mix,
                        ColourSpace space) {
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        const std::vector<double>& weights = mix.weights[c];
        const std::string channel = component_text(space, c);
        if (weights.size() != sources.size()) {
            return "The mix gives " + std::to_string(weights.size()) + " weights for " + channel +
                   ", but there are " + std::to_string(sources.size()) +
                   " images: give one weight per image.";
        }
        for (std::size_t s = 0; s < weights.size(); ++s) {
            if (!std::isfinite(weights[s])) {
                return "The weight of " + quoted(sources[s].name) + " in " + channel +
                       " is not a finite number.";
            }
        }
        if (std::all_of(weights.begin(), weights.end(), [](double w) { return w == 0.0; })) {
            if (space != ColourSpace::rgb) {
                return "No image is chosen for " + channel + ": each component of " +
                       std::string(colour_space_info(space).label) + " takes one image.";
            }
            return "No image contributes to " + channel + ": give it a weight other than 0.";
        }
    }
    if (space == ColourSpace::rgb) {
        return {};
    }
    // A mix of images is defined in RGB only: a sum of hues, or of a* and b*, is no colour of the
    // sources.
    const std::string rule = "in " + std::string(colour_space_info(space).label) +
                             " each component takes one image with the weight 1; weights and "
                             "presets mix images in RGB only.";
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        const std::vector<double>& weights = mix.weights[c];
        const auto count =
            std::count_if(weights.begin(), weights.end(), [](double w) { return w != 0.0; });
        if (count > 1) {
            return component_text(space, c) + " takes " + std::to_string(count) + " images, but " +
                   rule;
        }
        for (std::size_t s = 0; s < weights.size(); ++s) {
            if (weights[s] != 0.0 && weights[s] != 1.0) {
                return quoted(sources[s].name) + " has the weight " +
                       detail::shortest_real_text(weights[s]) + " in " + component_text(space, c) +
                       ", but " + rule;
            }
        }
    }
    return {};
}

std::string strength_problem(double strength) {
    if (!(strength >= lightness_strength_minimum && strength <= lightness_strength_maximum)) {
        return "The strength " + detail::shortest_real_text(strength) +
               " is not a number from 0 to 1.";
    }
    return {};
}

} // namespace

std::string channel_combination_problem(std::span<const ChannelSource> sources,
                                        const ChannelMix& mix) {
    return channel_combination_problem(sources, mix, ColourSpace::rgb);
}

std::string channel_combination_problem(std::span<const ChannelSource> sources,
                                        const ChannelMix& mix, ColourSpace space) {
    if (std::string problem = sources_problem(sources); !problem.empty()) {
        return problem;
    }
    return mix_problem(sources, mix, space);
}

namespace {

/// The header of a combination: result_metadata of the sources that contribute, in the order in
/// which they first contribute (by channel, then by source), as a colour image made from
/// channels, and the HISTORY entries. Why a solution was not carried over goes to the messages.
ImageMetadata combination_metadata(std::span<const ChannelSource> sources, const ChannelMix& mix,
                                   ColourSpace space, const ExecutionContext& context) {
    std::vector<MetadataSource> headers;
    std::vector<bool> taken(sources.size(), false);
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        for (std::size_t s = 0; s < sources.size(); ++s) {
            if (mix.weights[c][s] != 0.0 && !taken[s]) {
                taken[s] = true;
                const Image& image = *sources[s].image;
                headers.push_back(
                    {sources[s].metadata != nullptr ? sources[s].metadata : &image.metadata(),
                     sources[s].name, image.width(), image.height()});
            }
        }
    }
    // Every source has the size of the first (channel_combination_problem).
    const Image& front = *sources.front().image;
    ResultMetadata made = result_metadata(headers, front.width(), front.height(), true);
    for (const std::string& note : made.notes) {
        context.report_message(note);
    }
    ImageMetadata metadata = std::move(made.metadata);
    if (space == ColourSpace::rgb) {
        // The filter of each channel that one source makes alone.
        for (std::size_t c = 0; c < colour_channel_count; ++c) {
            std::optional<std::size_t> only;
            std::size_t count = 0;
            for (std::size_t s = 0; s < sources.size(); ++s) {
                if (mix.weights[c][s] != 0.0) {
                    only = s;
                    ++count;
                }
            }
            if (count != 1) {
                continue;
            }
            const ImageMetadata& source = sources[*only].metadata != nullptr
                                              ? *sources[*only].metadata
                                              : sources[*only].image->metadata();
            const auto found =
                std::find_if(source.keywords.begin(), source.keywords.end(),
                             [](const HeaderKeyword& keyword) { return keyword.name == "FILTER"; });
            const auto* text =
                found != source.keywords.end() ? std::get_if<std::string>(&found->value) : nullptr;
            if (text != nullptr && !text->empty()) {
                metadata.keywords.push_back(
                    {std::string(channel_filter_keywords[c]), *text,
                     "filter of the " + std::string(colour_channel_name(c)) + " channel"});
            }
        }
    }
    std::string first = "Starbench combine_channels: a colour image from " +
                        std::to_string(sources.size()) +
                        (sources.size() == 1 ? " image" : " images");
    if (space != ColourSpace::rgb) {
        first += " as the components of " + std::string(colour_space_info(space).label);
    }
    add_history(metadata, std::move(first));
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        std::string entry = component_text(space, c) + " =";
        bool first_term = true;
        for (std::size_t s = 0; s < sources.size(); ++s) {
            const double weight = mix.weights[c][s];
            if (weight == 0.0) {
                continue;
            }
            const bool negative = weight < 0.0;
            entry += first_term ? (negative ? " -" : "") : (negative ? " -" : " +");
            entry += " " + detail::shortest_real_text(std::abs(weight)) + " x " + sources[s].name;
            first_term = false;
        }
        add_history(metadata, std::move(entry));
    }
    return metadata;
}

/// combine_channels for a space other than RGB, whose mix gives each component one source.
Image combine_components(std::span<const ChannelSource> sources, const ChannelMix& mix,
                         ColourSpace space, const ExecutionContext& context) {
    const Image& first = *sources.front().image;
    Image result = Image::uninitialized(first.width(), first.height(), colour_channel_count);
    std::array<const float*, colour_channel_count> components{};
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        for (std::size_t s = 0; s < sources.size(); ++s) {
            if (mix.weights[c][s] != 0.0) {
                components[c] = sources[s].image->plane(0).data();
            }
        }
    }
    float* out_red = result.plane(0).data();
    float* out_green = result.plane(1).data();
    float* out_blue = result.plane(2).data();
    detail::parallel_for(
        first.plane_size(), pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const float c0 = components[0][i];
                const float c1 = components[1][i];
                const float c2 = components[2][i];
                if (!std::isfinite(c0) || !std::isfinite(c1) || !std::isfinite(c2)) {
                    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
                    out_red[i] = nan;
                    out_green[i] = nan;
                    out_blue[i] = nan;
                    continue;
                }
                const detail::ColourTriple rgb = detail::colour_from_components(
                    space, static_cast<double>(c0), static_cast<double>(c1),
                    static_cast<double>(c2));
                out_red[i] = detail::float_result(rgb[0]);
                out_green[i] = detail::float_result(rgb[1]);
                out_blue[i] = detail::float_result(rgb[2]);
            }
        });
    result.metadata() = combination_metadata(sources, mix, space, context);
    return result;
}

} // namespace

Image combine_channels(std::span<const ChannelSource> sources, const ChannelMix& mix,
                       ColourSpace space, const ExecutionContext& context) {
    if (space == ColourSpace::rgb) {
        return combine_channels(sources, mix, context);
    }
    if (std::string problem = sources_problem(sources); !problem.empty()) {
        throw ProcessError(problem);
    }
    if (std::string problem = mix_problem(sources, mix, space); !problem.empty()) {
        throw ParameterError("weights", problem);
    }
    return combine_components(sources, mix, space, context);
}

Image combine_channels(std::span<const ChannelSource> sources, const ChannelMix& mix,
                       const ExecutionContext& context) {
    if (std::string problem = sources_problem(sources); !problem.empty()) {
        throw ProcessError(problem);
    }
    if (std::string problem = mix_problem(sources, mix, ColourSpace::rgb); !problem.empty()) {
        throw ParameterError("weights", problem);
    }
    const Image& first = *sources.front().image;
    const std::size_t plane_size = first.plane_size();
    Image result = Image::uninitialized(first.width(), first.height(), colour_channel_count);

    // Per channel the sources that contribute, in order.
    struct Term {
        const float* samples;
        double weight;
    };
    std::array<std::vector<Term>, colour_channel_count> terms;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        for (std::size_t s = 0; s < sources.size(); ++s) {
            if (mix.weights[c][s] != 0.0) {
                terms[c].push_back({sources[s].image->plane(0).data(), mix.weights[c][s]});
            }
        }
    }
    detail::parallel_for(
        plane_size, pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t c = 0; c < colour_channel_count; ++c) {
                float* out = result.plane(c).data();
                const std::vector<Term>& channel = terms[c];
                if (channel.size() == 1 && channel.front().weight == 1.0) {
                    std::copy(channel.front().samples + begin, channel.front().samples + end,
                              out + begin);
                    continue;
                }
                for (std::size_t i = begin; i < end; ++i) {
                    double sum =
                        channel.front().weight * static_cast<double>(channel.front().samples[i]);
                    for (std::size_t t = 1; t < channel.size(); ++t) {
                        sum += channel[t].weight * static_cast<double>(channel[t].samples[i]);
                    }
                    out[i] = detail::float_result(sum);
                }
            }
        });

    result.metadata() = combination_metadata(sources, mix, ColourSpace::rgb, context);
    return result;
}

// --- Lightness ----------------------------------------------------------------------------------

double sample_lightness(double sample) noexcept {
    return 116.0 * detail::lab_f(detail::srgb_decode(sample)) - 16.0;
}

std::string lightness_replacement_problem(const Image& colour, std::string_view colour_name,
                                          const Image& luminance, std::string_view luminance_name,
                                          double strength) {
    if (std::string problem = colour_image_problem(colour, colour_name); !problem.empty()) {
        return problem;
    }
    if (luminance.empty()) {
        return quoted(luminance_name) + " is empty.";
    }
    if (luminance.channels() != 1) {
        return quoted(luminance_name) + " has " + std::to_string(luminance.channels()) +
               " channels; the luminance image must have one.";
    }
    if (luminance.width() != colour.width() || luminance.height() != colour.height()) {
        return different_size_message(luminance_name, luminance, colour_name, colour);
    }
    return strength_problem(strength);
}

Image replace_lightness(const Image& colour, std::string_view colour_name, const Image& luminance,
                        std::string_view luminance_name, double strength,
                        const ExecutionContext& context, const ImageMetadata* luminance_metadata) {
    if (std::string problem =
            lightness_replacement_problem(colour, colour_name, luminance, luminance_name, 1.0);
        !problem.empty()) {
        throw ProcessError(problem);
    }
    if (std::string problem = strength_problem(strength); !problem.empty()) {
        throw ParameterError("strength", problem);
    }
    const std::size_t plane_size = colour.plane_size();
    Image result = Image::uninitialized(colour.width(), colour.height(), colour_channel_count);
    const float* red = colour.plane(0).data();
    const float* green = colour.plane(1).data();
    const float* blue = colour.plane(2).data();
    const float* light = luminance.plane(0).data();
    float* out_red = result.plane(0).data();
    float* out_green = result.plane(1).data();
    float* out_blue = result.plane(2).data();
    detail::parallel_for(plane_size, pixels_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 const std::array<float, 3> pixel =
                                     replaced_pixel(red[i], green[i], blue[i], light[i], strength);
                                 out_red[i] = pixel[0];
                                 out_green[i] = pixel[1];
                                 out_blue[i] = pixel[2];
                             }
                         });
    // The luminance first, as in the order luminance, red, green, blue of the sources.
    const std::array<MetadataSource, 2> headers{
        {{luminance_metadata != nullptr ? luminance_metadata : &luminance.metadata(),
          std::string(luminance_name), luminance.width(), luminance.height()},
         {&colour.metadata(), std::string(colour_name), colour.width(), colour.height()}}};
    ResultMetadata made = result_metadata(headers, colour.width(), colour.height(), true);
    for (const std::string& note : made.notes) {
        context.report_message(note);
    }
    result.metadata() = std::move(made.metadata);
    result.metadata().icc_profile = colour.metadata().icc_profile;
    add_history(result.metadata(), "Starbench replace_lightness: CIE L* from " +
                                       std::string(luminance_name) + ", strength " +
                                       detail::shortest_real_text(strength));
    return result;
}

// --- Taking a colour image apart -----------------------------------------------------------------

std::vector<Image> split_channels(const Image& colour, std::string_view name,
                                  const ExecutionContext& context) {
    if (std::string problem = colour_image_problem(colour, name); !problem.empty()) {
        throw ProcessError(problem);
    }
    std::vector<Image> channels;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        Image channel = Image::uninitialized(colour.width(), colour.height(), 1);
        const std::span<const float> plane = colour.plane(c);
        std::copy(plane.begin(), plane.end(), channel.plane(0).begin());
        channel.metadata() = keywords_of(colour);
        add_history(channel.metadata(), "Starbench split_channels: the " +
                                            std::string(colour_channel_name(c)) + " channel of " +
                                            std::string(name));
        channels.push_back(std::move(channel));
        context.report_progress(static_cast<double>(c + 1) / colour_channel_count);
    }
    return channels;
}

std::vector<Image> split_channels(const Image& colour, std::string_view name, ColourSpace space,
                                  const ExecutionContext& context) {
    if (space == ColourSpace::rgb) {
        return split_channels(colour, name, context);
    }
    if (std::string problem = colour_image_problem(colour, name); !problem.empty()) {
        throw ProcessError(problem);
    }
    std::vector<Image> components;
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        components.push_back(Image::uninitialized(colour.width(), colour.height(), 1));
    }
    const float* red = colour.plane(0).data();
    const float* green = colour.plane(1).data();
    const float* blue = colour.plane(2).data();
    const std::array<float*, colour_channel_count> out{components[0].plane(0).data(),
                                                       components[1].plane(0).data(),
                                                       components[2].plane(0).data()};
    const std::optional<std::size_t> hue = detail::hue_component(space);
    detail::parallel_for(
        colour.plane_size(), pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                if (!std::isfinite(red[i]) || !std::isfinite(green[i]) || !std::isfinite(blue[i])) {
                    for (float* plane : out) {
                        plane[i] = std::numeric_limits<float>::quiet_NaN();
                    }
                    continue;
                }
                const detail::ColourTriple values = detail::colour_components(
                    space, static_cast<double>(red[i]), static_cast<double>(green[i]),
                    static_cast<double>(blue[i]));
                for (std::size_t c = 0; c < colour_channel_count; ++c) {
                    out[c][i] = detail::float_result(values[c]);
                }
                // A hue just below a full turn may round to 1, which is the turn: 0.
                if (hue && out[*hue][i] >= 1.0F) {
                    out[*hue][i] = 0.0F;
                }
            }
        });
    const ColourSpaceInfo& info = colour_space_info(space);
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        components[c].metadata() = keywords_of(colour);
        add_history(components[c].metadata(),
                    "Starbench split_channels: " + std::string(info.components[c].label) + " of " +
                        std::string(name) + " in " + std::string(info.label));
    }
    return components;
}

std::span<const LuminanceKindInfo> luminance_kinds() noexcept { return luminance_kind_table; }

const LuminanceKindInfo& luminance_kind_info(LuminanceKind kind) noexcept {
    return kind == LuminanceKind::lightness ? luminance_kind_table[0] : luminance_kind_table[1];
}

std::optional<LuminanceKind> luminance_kind_from_identifier(std::string_view text) {
    for (const LuminanceKindInfo& info : luminance_kind_table) {
        if (info.identifier == text) {
            return info.kind;
        }
    }
    return std::nullopt;
}

Image extract_luminance(const Image& colour, std::string_view name, LuminanceKind kind,
                        const ExecutionContext& context) {
    if (std::string problem = colour_image_problem(colour, name); !problem.empty()) {
        throw ProcessError(problem);
    }
    Image result = Image::uninitialized(colour.width(), colour.height(), 1);
    if (kind == LuminanceKind::luminance) {
        const std::vector<float> plane = detail::brightness_plane(colour, context);
        std::copy(plane.begin(), plane.end(), result.plane(0).begin());
    } else {
        const float* red = colour.plane(0).data();
        const float* green = colour.plane(1).data();
        const float* blue = colour.plane(2).data();
        float* out = result.plane(0).data();
        detail::parallel_for(colour.plane_size(), pixels_per_block, context,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     out[i] = detail::float_result(
                                         detail::pixel_lightness(red[i], green[i], blue[i]));
                                 }
                             });
    }
    result.metadata() = keywords_of(colour);
    add_history(result.metadata(), "Starbench extract_luminance: the " +
                                       std::string(luminance_kind_info(kind).identifier) + " of " +
                                       std::string(name));
    return result;
}

} // namespace starbench
