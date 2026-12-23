// SPDX-License-Identifier: GPL-3.0-or-later

// continuum_subtraction: takes the continuum out of a narrowband image with one or more broadband
// images of the same field (starbench/continuum.h).
//
// The weights come from the stars (measure_continuum, spectra/continuum_fit.cpp), or are given.
// A document settles a step that measures (Process::settle) into one whose weights, star-size
// matching and share of the line are given (as Linear Fit settles its lines), so that the
// history and a replay take the same weights again without measuring. Unlike the lines of Linear
// Fit, the subtraction needs the pixels of the continuum images throughout: the settled step
// still reads them, and the document keeps its result rather than computing it again.
//
// Star removal is part of the step. With "starless images given" the step reads the starless
// narrowband and continuum images the user names; with a bridge (starnet_star_removal,
// rc_astro_star_removal) it runs the bridge's own process on the narrowband image and on every
// continuum image that has a weight above 0, once each, with the starless result and a linear
// image (StarNet2's --linear). The weights are always measured on the images with their stars:
// a starless image has no stars to measure. The subtraction then runs on the starless images;
// with the stars kept, the narrowband image's own stars N - N_starless are added back, unscaled
// and unblurred. Without a star removal the subtraction runs on the images as they are, and the
// stars cancel to the residuals that differences of colour and of shape leave.
//
// The star sizes are matched before the subtraction where the images differ (by default): every
// plane whose stars are sharper than the broadest of the images (narrowband and continuum) is
// blurred by the Gaussian of gaussian_blur with the standard deviation
// sqrt(FWHM_broadest^2 - FWHM^2) / 2.3548, as E. Schinnerer et al., ApJ 887 (2019) 49, section
// 2.2, convolve the sharper image to the broader before they subtract. Differences that would
// need a standard deviation below 0.3 pixels (gaussian_blur's smallest) are left.
//
// The share f of the line in the subtracted continuum (the broadband filter passes the line as
// well): with a flat continuum across the filters, a continuum image j whose filter passes T_j
// at the line, and a narrowband filter of full width W (a rectangle, so that W is its integral
// over its peak), the line in the subtracted continuum is f = sum_j s_j W T_j(line) / integral
// T_j, where s_j is the candidate's share of the fitted continuum of the stars; the unknown
// scales of the images cancel in it. The line image is divided by 1 - f, as P. A. James et al.,
// A&A 414 (2004) 23, section 4.1, correct for the H-alpha that their R filter passes. Off by
// default: the curves of the user's filters are seldom known, and a wrong f scales the line.

#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/camera_description.h"
#include "processes/curve_choices.h"
#include "processes/kept_curves.h"
#include "statistics_range.h"
#include "text/number_text.h"

#include <starbench/continuum.h>
#include <starbench/dual_band.h>
#include <starbench/process.h>
#include <starbench/spectral_curves.h>

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

namespace {

constexpr std::size_t block_size = std::size_t{1} << 16U;

/// FWHM over the standard deviation of a Gaussian, 2 sqrt(2 ln 2).
constexpr double fwhm_per_sigma = 2.3548200450309493;

/// gaussian_blur's smallest radius: smaller differences of star size are left.
constexpr double least_blur = 0.3;

/// The largest blur: a larger given one is refused, a larger measured one is limited to it.
constexpr double largest_blur = 100.0;

/// The clipped background: tolerance in noises, as neutral_background clips.
constexpr double background_tolerance = 3.0;

/// A background above this looks stretched.
constexpr double stretched_background = 0.2;

/// The largest share of the line in the subtracted continuum.
constexpr double largest_line_share = 0.9;

/// The wavelength of [S II] 671.6 nm, in air.
constexpr double sii_wavelength = 671.64;

/// The parameters that name the continuum images and their starless images, in order.
constexpr std::array<const char*, 3> continuum_parameters{"continuum", "second_continuum",
                                                          "third_continuum"};
constexpr std::array<const char*, 3> starless_parameters{
    "starless_continuum", "starless_second_continuum", "starless_third_continuum"};
constexpr std::array<const char*, 3> filter_parameters{
    "continuum_filter", "second_continuum_filter", "third_continuum_filter"};
constexpr std::array<const char*, 3> channel_parameters{"red_channel", "green_channel",
                                                        "blue_channel"};

/// The options of star_removal.
constexpr const char* removal_none = "none";
constexpr const char* removal_given = "given";
constexpr const char* removal_starnet = "starnet";
constexpr const char* removal_starxterminator = "starxterminator";

std::string number(double value, int digits = 4) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(digits) << value;
    return stream.str();
}

std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

std::string trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(first, last - first + 1));
}

/// Numbers separated by semicolons, each at least 0 and at most largest; an empty text gives none.
/// The problem and the byte offset where it lies are set for a text that is not such a list.
std::vector<double> parse_numbers(std::string_view text, std::string_view what,
                                  std::string& problem, std::size_t* where = nullptr,
                                  double largest = std::numeric_limits<double>::max()) {
    std::vector<double> numbers;
    if (trimmed(text).empty()) {
        return numbers;
    }
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(';', start), text.size());
        const std::string piece = trimmed(text.substr(start, end - start));
        const std::optional<double> value = detail::parse_real(piece);
        if (!value || !(*value >= 0.0) || !std::isfinite(*value)) {
            if (where != nullptr) {
                *where = start;
            }
            problem = std::string(what) + ": \"" + piece +
                      "\" is not a number of at least 0. Write the numbers with a semicolon "
                      "between them, such as 0.08; 0; 0.02.";
            return {};
        }
        if (*value > largest) {
            if (where != nullptr) {
                *where = start;
            }
            problem = std::string(what) + ": \"" + piece + "\" is above " +
                      detail::shortest_real_text(largest) + ", the largest value.";
            return {};
        }
        numbers.push_back(*value);
        if (numbers.size() > 16) {
            if (where != nullptr) {
                *where = start;
            }
            problem = std::string(what) + ": too many numbers.";
            return {};
        }
        start = end + 1;
    }
    return numbers;
}

std::string numbers_text(const std::vector<double>& numbers) {
    std::string text;
    for (const double value : numbers) {
        text += (text.empty() ? "" : "; ") + detail::shortest_real_text(value);
    }
    return text;
}

/// The bridge of a star removal option, and the parameters it runs with: the starless image of
/// a linear image.
struct StarRemoval {
    const Process* process = nullptr;
    std::optional<ParameterSet> parameters;
};

StarRemoval star_removal_of(const std::string& option) {
    StarRemoval removal;
    if (option == removal_starnet) {
        removal.process = find_process("starnet_star_removal");
    } else if (option == removal_starxterminator) {
        removal.process = find_process("rc_astro_star_removal");
    }
    if (removal.process != nullptr) {
        ParameterSet parameters = removal.process->default_parameters();
        parameters.set("result", std::string("starless"));
        if (option == removal_starnet) {
            parameters.set("linear", true);
        }
        removal.parameters = std::move(parameters);
    }
    return removal;
}

/// The names of the continuum images the parameters give, in their order, without empty ones.
std::vector<std::string> continuum_names(const ParameterSet& parameters) {
    std::vector<std::string> names;
    for (const char* parameter : continuum_parameters) {
        if (const std::string& name = parameters.text(parameter); !name.empty()) {
            names.push_back(name);
        }
    }
    return names;
}

/// The index of each named continuum image among the three parameters.
std::vector<std::size_t> continuum_slots(const ParameterSet& parameters) {
    std::vector<std::size_t> slots;
    for (std::size_t k = 0; k < continuum_parameters.size(); ++k) {
        if (!parameters.text(continuum_parameters[k]).empty()) {
            slots.push_back(k);
        }
    }
    return slots;
}

/// What is wrong with a colour continuum image none of whose channels is switched on.
constexpr std::string_view no_channel_problem =
    "Continuum Subtraction: switch on at least one channel for a colour continuum image.";

/// The channels of a colour continuum image that are candidates.
std::vector<std::size_t> colour_channels(const ParameterSet& parameters) {
    std::vector<std::size_t> channels;
    for (std::size_t c = 0; c < 3; ++c) {
        if (parameters.boolean(channel_parameters[c])) {
            channels.push_back(c);
        }
    }
    return channels;
}

ProcessDeclaration continuum_subtraction_declaration() {
    using detail::shown_with;
    using detail::used_with;
    ProcessDeclaration declaration;
    declaration.identifier = std::string(continuum_subtraction_identifier);
    declaration.label = "Continuum Subtraction";
    declaration.summary = "Takes the starlight and the rest of the continuum out of a narrowband "
                          "image (H-alpha, O III, S II) with broadband images of the same field, "
                          "at a scale measured from the stars.";
    declaration.description =
        "Apply it to a linear narrowband image (H-alpha, O III or S II), registered onto one or "
        "more linear broadband images of the same field, to keep only the emission line: the "
        "stars, the galaxies and the dust that shine in all colours go, and the gas that shines "
        "in the line stays. Such a line image can then be added to the red channel of an RGB "
        "image, for example, without changing its stars and galaxies.\n"
        "\n"
        "Stars shine in a continuum and hardly in the emission lines, so a star gives the "
        "narrowband image and a broadband image fluxes whose ratio is the scale at which the "
        "continuum has to be subtracted. The process finds the brightest stars of the narrowband "
        "image, measures them by aperture photometry at the same places in every continuum "
        "image, and fits the weights of the continuum images to them, each at least 0. A grey "
        "continuum image is one candidate; a colour one gives each channel switched on under "
        "Colour Continuum as a candidate, so that for O III both green and blue can carry the "
        "continuum. A candidate that does not help gets the weight 0, and the console says so. "
        "Stars with an emission line of their own, variable stars and saturated, blended or "
        "faint stars do not count. The panel below the settings shows the weights with their "
        "errors, the stars used and left out, the scatter, the alignment and a plot of the "
        "narrowband flux of the stars against the fitted continuum.\n"
        "\n"
        "The result keeps the narrowband image's background level: from each continuum image "
        "its own background level is taken before it is subtracted. Nothing is clipped, so "
        "values below the background stay, as noise needs them to in a linear image.\n"
        "\n"
        "Star removal chooses what the subtraction runs on. None subtracts the images as they "
        "are; the stars then cancel to small residuals where their colours or shapes differ. "
        "Starless images given takes the starless narrowband and continuum images you name, "
        "made by any program. StarNet and StarXTerminator run that star removal on the "
        "narrowband image and on each continuum image with a weight above 0 in the same step: "
        "each run takes as long as the program needs for one image. The weights are always "
        "measured on the images with their stars.\n"
        "\n"
        "Stars: Without stars gives the starless line image, for adding to other images. Keep "
        "stars gives the starless line image with the narrowband image's own stars added back, "
        "as round and as sharp as they were. Without a star removal there is no starless image: "
        "keeping the stars then gives the subtraction of the images as they are, and Without "
        "stars is refused.\n"
        "\n"
        "Match star sizes blurs the images with the sharper stars to the size of the broadest "
        "before subtracting, which avoids dark rings or bright halos around the stars; switch it "
        "off to keep the narrowband image as sharp as it is when its stars are the smaller ones.\n"
        "\n"
        "A broadband filter passes the emission line too (red passes H-alpha, green O III), so "
        "the subtracted continuum takes a little of the line with it. Under Line in the "
        "Continuum the line image can be divided by 1 - f, with the share f computed from the "
        "filter curves or given. A colour continuum image whose channel passes another line "
        "(blue passes H-beta) subtracts that line's shape as well: switch that channel off.\n"
        "\n"
        "The images must be linear and registered onto each other: a shift of more than half a "
        "pixel is said, and the process refuses when too few stars of the narrowband image are "
        "found in a continuum image. A stretched image is said too: its stars no longer keep "
        "the ratio the weights are measured by.\n"
        "\n"
        "The history stores the weights, the blur and the share of the line it measured "
        "(Recorded Weights), so that the step can be applied again with them without measuring; "
        "it still reads the continuum images, and the starless ones where they are used.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it reads other images and measures stars.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    declaration.uses_images = true;
    declaration.folded_groups = {"Colour Continuum"};

    // Names such as the images of a field might have, as examples.
    const auto example = [](std::string_view identifier) {
        const std::string filter = identifier.find("second") != std::string_view::npos       ? "G"
                                   : identifier.find("third") != std::string_view::npos      ? "B"
                                   : identifier.find("narrowband") != std::string_view::npos ? "Ha"
                                                                                             : "R";
        return identifier.starts_with("starless") ? filter + " starless" : filter;
    };
    const auto image_parameter = [&](const char* identifier, const char* label, const char* help,
                                     bool optional) {
        return ParameterDeclaration{
            .identifier = identifier,
            .label = label,
            .help = help,
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {example(identifier)},
                                  .names_image = true,
                                  .image_optional = optional},
            .advanced = false,
            .of_image = true,
        };
    };
    const auto starless_parameter = [&](const char* identifier, const char* label, const char* help,
                                        bool optional) {
        return ParameterDeclaration{
            .identifier = identifier,
            .label = label,
            .help = help,
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {example(identifier)},
                                  .names_image = true,
                                  .image_optional = optional},
            .advanced = false,
            .used_when = shown_with("star_removal", {removal_given}),
            .of_image = true,
        };
    };
    const auto channel_parameter = [](const char* identifier, const char* label, const char* help) {
        return ParameterDeclaration{.identifier = identifier,
                                    .label = label,
                                    .help = help,
                                    .kind = BooleanParameter{.default_value = true},
                                    .advanced = false,
                                    .group = "Colour Continuum"};
    };
    const auto filter_parameter = [&](const char* identifier, const char* label, const char* help) {
        return ParameterDeclaration{
            .identifier = identifier,
            .label = label,
            .help = help,
            .kind = detail::keepable_curve_choice(detail::CurveList::broadband, "ideal_red"),
            .advanced = true,
            .used_when = used_with("line_correction", {"from_curves"}),
            .group = "Line in the Continuum",
        };
    };

    declaration.parameters = {
        image_parameter("continuum", "Continuum image",
                        "The broadband image of the same field whose continuum is subtracted: in "
                        "the program the name of an open image, on the command line the path of "
                        "a file. A grey image (a red filter for H-alpha and S II, green for O "
                        "III) or a colour image whose channels are used. Its width and height "
                        "must be those of the narrowband image.",
                        false),
        image_parameter("second_continuum", "Second continuum image",
                        "A further broadband image, if the continuum lies in two filters (green "
                        "and blue for O III). Its weight is measured from the stars with the "
                        "others; none by default.",
                        true),
        image_parameter("third_continuum", "Third continuum image",
                        "A third broadband image, as the second; none by default.", true),
        ParameterDeclaration{
            .identifier = "star_removal",
            .label = "Star removal",
            .help = "What the subtraction runs on: the images as they are, or starless images, "
                    "given or made in this step by a star removal program. The weights are "
                    "always measured on the images with their stars.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = removal_none,
                                 .label = "None",
                                 .help = "Subtracts the images as they are; the stars cancel to "
                                         "small residuals."},
                                {.identifier = removal_given,
                                 .label = "Starless images given",
                                 .help = "Subtracts the starless images named below, made by any "
                                         "program from the same images."},
                                {.identifier = removal_starnet,
                                 .label = "StarNet",
                                 .help = "Runs Star Removal (StarNet) on the narrowband image and "
                                         "on each continuum image with a weight above 0. StarNet2 "
                                         "is a separate program that you install."},
                                {.identifier = removal_starxterminator,
                                 .label = "StarXTerminator",
                                 .help = "Runs Star Removal (StarXTerminator) on the narrowband "
                                         "image and on each continuum image with a weight above "
                                         "0. StarXTerminator is a separate, commercial program "
                                         "that you install and license."}},
                    .default_value = removal_none},
            .advanced = false,
        },
        starless_parameter("starless_narrowband", "Starless narrowband image",
                           "The narrowband image without its stars, made from the image this "
                           "process acts on.",
                           false),
        starless_parameter("starless_continuum", "Starless continuum image",
                           "The continuum image without its stars, with the same channels.", false),
        starless_parameter("starless_second_continuum", "Starless second continuum",
                           "The second continuum image without its stars; needed when a second "
                           "continuum image is named.",
                           true),
        starless_parameter("starless_third_continuum", "Starless third continuum",
                           "The third continuum image without its stars; needed when a third "
                           "continuum image is named.",
                           true),
        ParameterDeclaration{
            .identifier = "stars",
            .label = "Stars",
            .help = "Keep stars: the line image with the narrowband image's own stars, or, "
                    "without a star removal, the subtraction of the images as they are. Without "
                    "stars: the starless line image, which needs a star removal.",
            .kind = ChoiceParameter{.options = {{.identifier = "keep",
                                                 .label = "Keep stars",
                                                 .help = "The narrowband image's stars stay as "
                                                         "they were."},
                                                {.identifier = "without",
                                                 .label = "Without stars",
                                                 .help = "The starless line image."}},
                                    .default_value = "keep"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "match_star_sizes",
            .label = "Match star sizes",
            .help = "On: the images whose stars are sharper are blurred to the size of the "
                    "broadest before subtracting, which avoids rings around the stars. Off "
                    "keeps every image as sharp as it is.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = false,
        },
        channel_parameter("red_channel", "Red channel",
                          "On: the red channel of a colour continuum image is a candidate for "
                          "the continuum. It passes H-alpha and S II."),
        channel_parameter("green_channel", "Green channel",
                          "On: the green channel of a colour continuum image is a candidate for "
                          "the continuum. It passes O III."),
        channel_parameter("blue_channel", "Blue channel",
                          "On: the blue channel of a colour continuum image is a candidate. It "
                          "passes H-beta, whose shape follows H-alpha: switch it off for an O "
                          "III image of a nebula bright in H-alpha."),
        ParameterDeclaration{
            .identifier = "weights",
            .label = "Weights",
            .help = "Measure takes the weights from the stars. Given takes them from Given "
                    "weights; the history stores every measurement in this form.",
            .kind = ChoiceParameter{.options = {{.identifier = "measure",
                                                 .label = "Measure",
                                                 .help = "Measures the weights from the stars."},
                                                {.identifier = "given",
                                                 .label = "Given",
                                                 .help = "Uses Given weights and Given blur; "
                                                         "nothing is measured."}},
                                    .default_value = "measure"},
            .advanced = true,
            .group = "Recorded Weights",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "given_weights",
            .label = "Given weights",
            .help = "One weight per candidate, at least 0, separated by semicolons: per "
                    "continuum image in order, one for a grey image and one per channel switched "
                    "on for a colour image. A single grey continuum image takes one number, the "
                    "scale.",
            .kind = TextParameter{.default_value = "0",
                                  .maximum_length = 400,
                                  .examples = {"0.085", "0.05; 0.02"}},
            .advanced = true,
            .used_when = used_with("weights", {"given"}),
            .group = "Recorded Weights",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "given_blur",
            .label = "Given blur",
            .help = "With Match star sizes: the standard deviation in pixels of the Gaussian that "
                    "blurs the narrowband image, then each continuum image, separated by "
                    "semicolons; empty for no blur. A value below 0.3 blurs nothing, and the "
                    "largest is 100.",
            .kind =
                TextParameter{.default_value = "", .maximum_length = 200, .examples = {"0; 0.8"}},
            .advanced = true,
            .used_when =
                ParameterCondition{.parameter = "weights",
                                   .options = {"given"},
                                   .all = {ParameterCondition{.parameter = "match_star_sizes"}}},
            .group = "Recorded Weights",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "faintest_snr",
            .label = "Faintest star (S/N)",
            .help = "A star takes part when its signal to noise ratio reaches this in the "
                    "narrowband image and in a continuum image. Lower it for a field with few "
                    "bright stars; 20 by default.",
            .kind = RealParameter{.default_value = 20.0,
                                  .minimum = 1.0,
                                  .maximum = 1000.0,
                                  .step = 1.0,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = true,
            .used_when = used_with("weights", {"measure"}),
        },
        ParameterDeclaration{
            .identifier = "most_stars",
            .label = "Most stars",
            .help = "The brightest stars of the narrowband image that are measured, at most.",
            .kind = IntegerParameter{.default_value = 500,
                                     .minimum = 10,
                                     .maximum = 100000,
                                     .step = 10,
                                     .scale = ControlScale::logarithmic,
                                     .unit = ""},
            .advanced = true,
            .used_when = used_with("weights", {"measure"}),
        },
        ParameterDeclaration{
            .identifier = "rejection",
            .label = "Rejection",
            .help = "How far from the fit a star is rejected (Tukey's biweight), in units of its "
                    "own uncertainty: its measurement error and the scatter of the stars together; "
                    "4.685 by default. Lower rejects more.",
            .kind = RealParameter{.default_value = 4.685,
                                  .minimum = 2.0,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
            .used_when = used_with("weights", {"measure"}),
        },
        ParameterDeclaration{
            .identifier = "fewest_stars",
            .label = "Fewest stars",
            .help = "The process refuses when fewer stars can be used, or when fewer stars of the "
                    "narrowband image are found in a continuum image.",
            .kind = IntegerParameter{.default_value = 10,
                                     .minimum = 3,
                                     .maximum = 10000,
                                     .step = 1,
                                     .scale = ControlScale::logarithmic,
                                     .unit = ""},
            .advanced = true,
            .used_when = used_with("weights", {"measure"}),
        },
        ParameterDeclaration{
            .identifier = "line_correction",
            .label = "Line correction",
            .help = "Whether the line image is divided by 1 - f for the share f of the line that "
                    "the broadband filters pass and the subtraction takes away.",
            .kind = ChoiceParameter{.options = {{.identifier = "none",
                                                 .label = "None",
                                                 .help = "No correction (f = 0)."},
                                                {.identifier = "from_curves",
                                                 .label = "From the filter curves",
                                                 .help = "f from the narrowband width and the "
                                                         "curves of the continuum filters, with "
                                                         "the weights measured from the stars."},
                                                {.identifier = "given",
                                                 .label = "Given",
                                                 .help = "f as given in Line share."}},
                                    .default_value = "none"},
            .advanced = true,
            .group = "Line in the Continuum",
        },
        ParameterDeclaration{
            .identifier = "emission_line",
            .label = "Emission line",
            .help = "The line of the narrowband image.",
            .kind = ChoiceParameter{.options = {{.identifier = "h_alpha",
                                                 .label = "H-alpha 656.3 nm",
                                                 .help = "Hydrogen-alpha."},
                                                {.identifier = "oiii",
                                                 .label = "O III 500.7 nm",
                                                 .help = "Doubly ionised oxygen."},
                                                {.identifier = "sii",
                                                 .label = "S II 671.6 nm",
                                                 .help = "Singly ionised sulphur."}},
                                    .default_value = "h_alpha"},
            .advanced = true,
            .used_when = used_with("line_correction", {"from_curves"}),
            .group = "Line in the Continuum",
        },
        ParameterDeclaration{
            .identifier = "narrowband_width",
            .label = "Narrowband width",
            .help = "The full width of the narrowband filter, in nanometres.",
            .kind = detail::bandwidth_parameter(),
            .advanced = true,
            .used_when = used_with("line_correction", {"from_curves"}),
            .group = "Line in the Continuum",
        },
        filter_parameter("continuum_filter", "Continuum filter",
                         "The filter of a grey continuum image."),
        filter_parameter("second_continuum_filter", "Second continuum filter",
                         "The filter of a grey second continuum image."),
        filter_parameter("third_continuum_filter", "Third continuum filter",
                         "The filter of a grey third continuum image."),
        ParameterDeclaration{
            .identifier = "colour_sensor",
            .label = "Colour sensor",
            .help = "The sensor of a colour continuum image, whose curves give its channels' "
                    "response to the line.",
            .kind = detail::keepable_colour_sensor_choice(),
            .advanced = true,
            .used_when = used_with("line_correction", {"from_curves"}),
            .group = "Line in the Continuum",
        },
        ParameterDeclaration{
            .identifier = "line_share",
            .label = "Line share",
            .help = "The share f of the line in the subtracted continuum, from 0 to 0.9; the line "
                    "image is divided by 1 - f.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = largest_line_share,
                                  .step = 0.005,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 4},
            .advanced = true,
            .used_when = used_with("line_correction", {"given"}),
            .group = "Line in the Continuum",
        },
    };
    return declaration;
}

/// What the subtraction uses: the weights of the candidates, the blur of the narrowband and of
/// each continuum image, and the share of the line.
struct Plan {
    std::vector<ContinuumCandidate> candidates;
    double narrowband_blur = 0.0;
    std::vector<double> blur;
    double line_share = 0.0;
    /// With weights measured: the report.
    std::optional<ContinuumReport> report;
};

class ContinuumSubtractionProcess final : public Process {
  public:
    ContinuumSubtractionProcess() : Process(continuum_subtraction_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        const auto plain = [](std::string message) {
            return ParameterProblem{.message = std::move(message), .position = std::nullopt};
        };
        if (parameters.choice("star_removal") == removal_none &&
            parameters.choice("stars") == "without") {
            return plain("Continuum Subtraction: Without stars needs a star removal, which makes "
                         "the starless images: choose one under Star removal, or keep the "
                         "stars.");
        }
        const bool given = parameters.choice("weights") == "given";
        if (given && parameters.choice("line_correction") == "from_curves") {
            return plain("Continuum Subtraction: the share of the line from the filter curves "
                         "needs the weights measured from the stars. With given weights, give "
                         "the share (Line correction Given).");
        }
        // The curves are read only for the share of the line: a settled step, whose share is
        // given, may name a curve removed since.
        if (parameters.choice("line_correction") == "from_curves") {
            constexpr std::array<std::string_view, 3> curves{
                "continuum_filter", "second_continuum_filter", "third_continuum_filter"};
            constexpr std::array<std::string_view, 1> sensors{"colour_sensor"};
            if (auto problem = detail::unavailable_curve(parameters, curves, sensors)) {
                return plain(std::move(*problem));
            }
        }
        // A mistake in the given weights or blur is shown at its place in the text, also while
        // they are not used.
        for (const char* parameter : {"given_weights", "given_blur"}) {
            std::string problem;
            std::size_t where = 0;
            const bool weights = std::string_view(parameter) == "given_weights";
            const std::vector<double> numbers = parse_numbers(
                parameters.text(parameter), weights ? "Given weights" : "Given blur", problem,
                &where, weights ? std::numeric_limits<double>::max() : largest_blur);
            if (!problem.empty()) {
                return ParameterProblem{.message = std::move(problem),
                                        .position = ParameterProblem::TextPosition{
                                            .parameter = parameter, .offset = where}};
            }
            if (given && weights && numbers.empty()) {
                return ParameterProblem{
                    .message = "Given weights: write one weight per candidate, such as 0.085.",
                    .position =
                        ParameterProblem::TextPosition{.parameter = parameter, .offset = 0}};
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        if (size.channels != 1) {
            return "Continuum Subtraction: the narrowband image has " +
                   std::to_string(size.channels) +
                   " channels; it needs one. Extract the channel of the line first (Split "
                   "Channels).";
        }
        if (parameters.text("continuum").empty()) {
            return std::string("Continuum Subtraction: choose the continuum image, the broadband "
                               "image of the same field whose continuum is subtracted.");
        }
        const std::string& removal = parameters.choice("star_removal");
        if (removal == removal_given) {
            if (parameters.text("starless_narrowband").empty()) {
                return std::string("Continuum Subtraction: choose the starless narrowband "
                                   "image, or another star removal.");
            }
            for (std::size_t k = 0; k < 3; ++k) {
                if (!parameters.text(continuum_parameters[k]).empty() &&
                    parameters.text(starless_parameters[k]).empty()) {
                    return "Continuum Subtraction: choose the starless image of " +
                           parameters.text(continuum_parameters[k]) + ", or another star removal.";
                }
            }
        }
        const StarRemoval bridge = star_removal_of(removal);
        if (bridge.process != nullptr) {
            if (auto problem = bridge.process->check_for(*bridge.parameters, size)) {
                return "Continuum Subtraction: " + *problem;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string>
    check_read_image(const ParameterSet& parameters, const NamedImageSize& image,
                     const ImageSize& /*size*/) const override {
        if (image.size.channels != 1 && image.size.channels != 3) {
            return "Continuum Subtraction: the image " + image.name + " has " +
                   std::to_string(image.size.channels) +
                   " channels; a continuum image has one, or three (red, green and blue).";
        }
        if (image.size.channels == 3 && colour_channels(parameters).empty()) {
            return std::string(no_channel_problem);
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        std::vector<std::string> names = continuum_names(parameters);
        if (parameters.choice("star_removal") == removal_given) {
            if (const std::string& name = parameters.text("starless_narrowband"); !name.empty()) {
                names.push_back(name);
            }
            for (std::size_t k = 0; k < 3; ++k) {
                if (!parameters.text(continuum_parameters[k]).empty()) {
                    if (const std::string& name = parameters.text(starless_parameters[k]);
                        !name.empty()) {
                        names.push_back(name);
                    }
                }
            }
        }
        return names;
    }

    [[nodiscard]] Settlement settle_with_images(const Image& image, const ParameterSet& parameters,
                                                const ExecutionContext& context) const override {
        if (parameters.choice("weights") == "given") {
            return Settlement{.parameters = parameters, .metadata = std::nullopt};
        }
        const std::vector<std::shared_ptr<const Image>> references =
            read_continuum(parameters, context);
        const Plan plan = measured_plan(image, parameters, references, context);
        report_found(plan, parameters, &context);
        context.report_findings(findings_of(plan, parameters));
        return Settlement{.parameters = settled(parameters, plan), .metadata = std::nullopt};
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        std::string text;
        if (parameters.choice("weights") == "given") {
            std::string problem;
            const std::vector<double> weights =
                parse_numbers(parameters.text("given_weights"), "", problem);
            text = (weights.size() == 1 ? "scale " : "weights ") + numbers_text(weights);
        } else {
            text = "weights measured";
        }
        const std::vector<std::string> names = continuum_names(parameters);
        if (!names.empty()) {
            std::string joined;
            for (const std::string& name : names) {
                joined += (joined.empty() ? "" : ", ") + name;
            }
            text += " of " + joined;
        }
        const std::string& removal = parameters.choice("star_removal");
        if (removal == removal_given) {
            text += ", starless images given";
        } else if (removal == removal_starnet) {
            text += ", starless by StarNet";
        } else if (removal == removal_starxterminator) {
            text += ", starless by StarXTerminator";
        }
        if (parameters.choice("stars") == "without") {
            text += ", without stars";
        }
        return text;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::string& removal = parameters.choice("star_removal");
        const bool measuring = parameters.choice("weights") == "measure";
        const bool bridge_runs = removal == removal_starnet || removal == removal_starxterminator;
        // Shares of the progress: measuring, removing the stars, subtracting.
        const double measured_end = measuring ? (bridge_runs ? 0.3 : 0.7) : 0.0;
        const double removed_end = bridge_runs ? 0.9 : measured_end;

        const std::vector<std::shared_ptr<const Image>> references =
            read_continuum(parameters, context);
        Plan plan = measuring ? measured_plan(input, parameters, references,
                                              context.part(0.0, measured_end))
                              : given_plan(parameters, references);
        if (measuring) {
            report_found(plan, parameters, &context);
        }

        // What is subtracted: the images as they are, or starless ones.
        std::shared_ptr<const Image> narrowband;
        std::vector<std::shared_ptr<const Image>> planes = references;
        if (removal == removal_given) {
            narrowband = read_image(context, parameters.text("starless_narrowband"));
            check_starless(*narrowband, input, parameters.text("starless_narrowband"),
                           "the "
                           "narrowband"
                           " image");
            const std::vector<std::size_t> slots = continuum_slots(parameters);
            for (std::size_t r = 0; r < slots.size(); ++r) {
                const std::string& name = parameters.text(starless_parameters[slots[r]]);
                planes[r] = read_image(context, name);
                check_starless(*planes[r], *references[r], name,
                               parameters.text(continuum_parameters[slots[r]]));
            }
        } else if (bridge_runs) {
            const StarRemoval bridge = star_removal_of(removal);
            if (bridge.process == nullptr) {
                throw ProcessError("Continuum Subtraction: the star removal " + removal +
                                   " is not available in this build.");
            }
            if (auto reason = bridge.process->unavailable_reason()) {
                throw ProcessError("Continuum Subtraction: " + bridge.process->declaration().label +
                                   " cannot run: " + *reason);
            }
            // The narrowband image, and the continuum images that are subtracted at all.
            std::vector<std::size_t> runs;
            for (std::size_t r = 0; r < references.size(); ++r) {
                if (std::any_of(plan.candidates.begin(), plan.candidates.end(),
                                [r](const ContinuumCandidate& candidate) {
                                    return candidate.reference == r && candidate.weight > 0.0;
                                })) {
                    runs.push_back(r);
                }
            }
            const double share =
                (removed_end - measured_end) / static_cast<double>(runs.size() + 1);
            const auto remove_stars = [&](const Image& image, double begin) {
                Image starless = image;
                bridge.process->apply(starless, *bridge.parameters,
                                      context.part(begin, begin + share));
                return std::make_shared<const Image>(std::move(starless));
            };
            narrowband = remove_stars(input, measured_end);
            for (std::size_t k = 0; k < runs.size(); ++k) {
                planes[runs[k]] = remove_stars(*references[runs[k]],
                                               measured_end + share * static_cast<double>(k + 1));
            }
            context.report_message("Continuum Subtraction: the stars were removed with " +
                                   bridge.process->declaration().label +
                                   " from the narrowband "
                                   "image and from " +
                                   std::to_string(runs.size()) + " continuum image" +
                                   (runs.size() == 1 ? "" : "s") + ".");
        }
        const ExecutionContext rest = context.part(removed_end, 1.0);

        // Matched star sizes.
        const Image& subtracted_from = narrowband ? *narrowband : input;
        const std::optional<Image> blurred_narrowband =
            blurred(subtracted_from, plan.narrowband_blur, rest.part(0.0, 0.2));
        const Image& line_source = blurred_narrowband ? *blurred_narrowband : subtracted_from;
        std::vector<std::optional<Image>> blurred_planes;
        const double plane_share = 0.2 / static_cast<double>(planes.size());
        for (std::size_t r = 0; r < planes.size(); ++r) {
            const double begin = 0.2 + plane_share * static_cast<double>(r);
            blurred_planes.push_back(blurred(*planes[r], r < plan.blur.size() ? plan.blur[r] : 0.0,
                                             rest.part(begin, begin + plane_share)));
        }
        const auto plane_of = [&](std::size_t r) -> const Image& {
            return blurred_planes[r] ? *blurred_planes[r] : *planes[r];
        };

        // The backgrounds.
        const double narrowband_background =
            background(line_source.plane(0), rest.part(0.4, 0.5), "the narrowband image");
        std::vector<double> backgrounds;
        const double candidate_share = 0.1 / static_cast<double>(plan.candidates.size());
        for (std::size_t k = 0; k < plan.candidates.size(); ++k) {
            const ContinuumCandidate& candidate = plan.candidates[k];
            const double begin = 0.5 + candidate_share * static_cast<double>(k);
            backgrounds.push_back(
                candidate.weight > 0.0
                    ? background(plane_of(candidate.reference).plane(candidate.channel),
                                 rest.part(begin, begin + candidate_share),
                                 "the continuum image " + candidate.image)
                    : 0.0);
        }
        report_backgrounds(plan, input, references, narrowband_background, backgrounds, context);

        // The subtraction.
        const bool add_stars = removal != removal_none && parameters.choice("stars") == "keep";
        const double divisor = 1.0 - plan.line_share;
        Image output = Image::uninitialized(input.width(), input.height(), 1);
        output.metadata() = input.metadata();
        const std::span<const float> line_plane = line_source.plane(0);
        const std::span<const float> original = input.plane(0);
        const std::span<const float> starless = subtracted_from.plane(0);
        std::vector<std::span<const float>> continuum_planes;
        std::vector<double> weights;
        std::vector<double> offsets;
        for (std::size_t k = 0; k < plan.candidates.size(); ++k) {
            const ContinuumCandidate& candidate = plan.candidates[k];
            if (candidate.weight > 0.0) {
                continuum_planes.push_back(plane_of(candidate.reference).plane(candidate.channel));
                weights.push_back(candidate.weight);
                offsets.push_back(backgrounds[k]);
            }
        }
        const std::span<float> target = output.plane(0);
        detail::parallel_for(
            target.size(), block_size, rest.part(0.6, 1.0),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    double continuum = 0.0;
                    for (std::size_t k = 0; k < continuum_planes.size(); ++k) {
                        continuum +=
                            weights[k] * (static_cast<double>(continuum_planes[k][i]) - offsets[k]);
                    }
                    double value = narrowband_background + (static_cast<double>(line_plane[i]) -
                                                            narrowband_background - continuum) /
                                                               divisor;
                    if (add_stars) {
                        value +=
                            static_cast<double>(original[i]) - static_cast<double>(starless[i]);
                    }
                    target[i] = detail::float_result(value);
                }
            });
        if (measuring) {
            context.report_findings(findings_of(plan, parameters));
        }
        return output;
    }

  private:
    static std::shared_ptr<const Image> read_image(const ExecutionContext& context,
                                                   const std::string& name) {
        if (!context.images) {
            throw ProcessError("Continuum Subtraction: the image " + name +
                               " cannot be read here; give the continuum images to read.");
        }
        std::shared_ptr<const Image> image = context.images(name);
        if (image == nullptr) {
            throw ProcessError("Continuum Subtraction: there is no image " + name + " to read.");
        }
        return image;
    }

    static std::vector<std::shared_ptr<const Image>>
    read_continuum(const ParameterSet& parameters, const ExecutionContext& context) {
        std::vector<std::shared_ptr<const Image>> images;
        for (const std::string& name : continuum_names(parameters)) {
            images.push_back(read_image(context, name));
            if (images.back()->channels() == 3 && colour_channels(parameters).empty()) {
                throw ProcessError(std::string(no_channel_problem));
            }
        }
        if (images.empty()) {
            throw ProcessError("Continuum Subtraction: choose the continuum image, the broadband "
                               "image of the same field whose continuum is subtracted.");
        }
        return images;
    }

    static void check_starless(const Image& starless, const Image& original,
                               const std::string& name, const std::string& of) {
        if (starless.width() != original.width() || starless.height() != original.height() ||
            starless.channels() != original.channels()) {
            throw ProcessError("Continuum Subtraction: the starless image " + name +
                               " does not have the size and channels of " + of +
                               "; it must be made from it.");
        }
    }

    /// The references with the channels that are candidates.
    static std::vector<ContinuumReference>
    references_of(const ParameterSet& parameters,
                  const std::vector<std::shared_ptr<const Image>>& images) {
        const std::vector<std::string> names = continuum_names(parameters);
        std::vector<ContinuumReference> references;
        for (std::size_t r = 0; r < images.size(); ++r) {
            ContinuumReference reference{.name = names[r], .image = images[r], .channels = {}};
            if (images[r]->channels() == 3) {
                reference.channels = colour_channels(parameters);
            }
            references.push_back(std::move(reference));
        }
        return references;
    }

    static ContinuumFitOptions fit_options(const ParameterSet& parameters) {
        ContinuumFitOptions options;
        options.faintest_snr = parameters.real("faintest_snr");
        options.most_stars = static_cast<std::size_t>(parameters.integer("most_stars"));
        options.rejection = parameters.real("rejection");
        options.fewest_stars = static_cast<std::size_t>(parameters.integer("fewest_stars"));
        return options;
    }

    static Plan measured_plan(const Image& input, const ParameterSet& parameters,
                              const std::vector<std::shared_ptr<const Image>>& images,
                              const ExecutionContext& context) {
        const std::vector<ContinuumReference> references = references_of(parameters, images);
        ContinuumReport report =
            measure_continuum(input, references, fit_options(parameters), context);
        if (report.refusal) {
            // What else the measurement found may say why: a stretched image, a shift.
            for (const std::string& caution : report.cautions) {
                context.report_caution("Continuum Subtraction: " + caution);
            }
            throw ProcessError(*report.refusal);
        }
        Plan plan;
        plan.candidates = report.candidates;
        plan.blur.assign(images.size(), 0.0);
        if (parameters.boolean("match_star_sizes")) {
            double broadest = report.narrowband_fwhm;
            for (const ContinuumAlignment& alignment : report.alignment) {
                broadest = std::max(broadest, alignment.fwhm);
            }
            const auto blur_for = [broadest](double fwhm) {
                if (!(fwhm > 0.0)) {
                    return 0.0;
                }
                const double sigma =
                    std::sqrt(std::max(0.0, broadest * broadest - fwhm * fwhm)) / fwhm_per_sigma;
                return sigma >= least_blur ? std::min(sigma, largest_blur) : 0.0;
            };
            plan.narrowband_blur = blur_for(report.narrowband_fwhm);
            for (std::size_t r = 0; r < report.alignment.size(); ++r) {
                plan.blur[r] = blur_for(report.alignment[r].fwhm);
            }
        }
        const std::string& correction = parameters.choice("line_correction");
        if (correction == "given") {
            plan.line_share = parameters.real("line_share");
        } else if (correction == "from_curves") {
            plan.line_share = line_share_from_curves(parameters, report.candidates);
        }
        plan.report = std::move(report);
        return plan;
    }

    static Plan given_plan(const ParameterSet& parameters,
                           const std::vector<std::shared_ptr<const Image>>& images) {
        Plan plan;
        const std::vector<std::string> names = continuum_names(parameters);
        const std::vector<std::size_t> channels = colour_channels(parameters);
        for (std::size_t r = 0; r < images.size(); ++r) {
            if (images[r]->channels() == 1) {
                plan.candidates.push_back(ContinuumCandidate{
                    .image = names[r], .reference = r, .channel = 0, .channels = 1});
            } else {
                for (const std::size_t c : channels) {
                    plan.candidates.push_back(ContinuumCandidate{
                        .image = names[r], .reference = r, .channel = c, .channels = 3});
                }
            }
        }
        std::string problem;
        const std::vector<double> weights =
            parse_numbers(parameters.text("given_weights"), "Given weights", problem);
        if (weights.size() != plan.candidates.size()) {
            throw ProcessError(
                "Continuum Subtraction: Given weights holds " + std::to_string(weights.size()) +
                " weight" + (weights.size() == 1 ? "" : "s") + ", but the continuum images give " +
                std::to_string(plan.candidates.size()) + " candidate" +
                (plan.candidates.size() == 1 ? "" : "s") +
                " (one per grey image, one per channel switched on for a colour "
                "image).");
        }
        for (std::size_t k = 0; k < weights.size(); ++k) {
            plan.candidates[k].weight = weights[k];
        }
        plan.blur.assign(images.size(), 0.0);
        if (parameters.boolean("match_star_sizes")) {
            const std::vector<double> blur =
                parse_numbers(parameters.text("given_blur"), "Given blur", problem);
            if (!blur.empty()) {
                if (blur.size() != images.size() + 1) {
                    throw ProcessError("Continuum Subtraction: Given blur holds " +
                                       std::to_string(blur.size()) +
                                       " numbers; it needs one for the narrowband image and one "
                                       "for each continuum image, " +
                                       std::to_string(images.size() + 1) + " in all.");
                }
                // As where the sizes are measured: below the smallest blur, none.
                const auto taken = [](double sigma) { return sigma >= least_blur ? sigma : 0.0; };
                plan.narrowband_blur = taken(blur[0]);
                for (std::size_t r = 0; r < images.size(); ++r) {
                    plan.blur[r] = taken(blur[r + 1]);
                }
            }
        }
        if (parameters.choice("line_correction") == "given") {
            plan.line_share = parameters.real("line_share");
        }
        return plan;
    }

    /// f = sum_j s_j W T_j(line) / integral T_j; see the top of this file.
    static double line_share_from_curves(const ParameterSet& parameters,
                                         const std::vector<ContinuumCandidate>& candidates) {
        const std::string& line = parameters.choice("emission_line");
        const double wavelength = line == "oiii"  ? oiii_wavelength
                                  : line == "sii" ? sii_wavelength
                                                  : h_alpha_wavelength;
        const double width = parameters.real("narrowband_width");
        const auto slots = continuum_slots(parameters);
        double share = 0.0;
        std::optional<std::array<Curve, 3>> sensor;
        for (const ContinuumCandidate& candidate : candidates) {
            if (!(candidate.share > 0.0)) {
                continue;
            }
            Curve curve;
            if (candidate.channels == 1) {
                curve = detail::chosen_curve(
                    parameters, filter_parameters[slots[candidate.reference]], CurveKind::filter);
            } else {
                if (!sensor) {
                    sensor = detail::chosen_colour_sensor(parameters, "colour_sensor");
                }
                curve = (*sensor)[candidate.channel];
            }
            const double integral = curve.integral();
            if (integral > 0.0) {
                share += candidate.share * width * curve.value_at(wavelength) / integral;
            }
        }
        if (!(share < largest_line_share)) {
            throw ProcessError("Continuum Subtraction: the filter curves give a share of the line "
                               "in the subtracted continuum of " +
                               fixed(share, 3) +
                               ", at or above 0.9: the continuum filters pass the line almost as "
                               "the narrowband filter does. Check the curves and the narrowband "
                               "width.");
        }
        return share;
    }

    /// The parameters with which apply gives the same result without measuring.
    static ParameterSet settled(const ParameterSet& parameters, const Plan& plan) {
        ParameterSet result = parameters;
        std::vector<double> weights;
        for (const ContinuumCandidate& candidate : plan.candidates) {
            weights.push_back(candidate.weight);
        }
        result.set("weights", std::string("given"));
        result.set("given_weights", numbers_text(weights));
        if (parameters.boolean("match_star_sizes")) {
            std::vector<double> blur{plan.narrowband_blur};
            blur.insert(blur.end(), plan.blur.begin(), plan.blur.end());
            const bool any =
                std::any_of(blur.begin(), blur.end(), [](double sigma) { return sigma > 0.0; });
            result.set("given_blur", any ? numbers_text(blur) : std::string());
        }
        if (parameters.choice("line_correction") == "from_curves") {
            result.set("line_correction", std::string("given"));
            result.set("line_share", plan.line_share);
        }
        return result;
    }

    static std::optional<Image> blurred(const Image& image, double sigma,
                                        const ExecutionContext& context) {
        if (!(sigma > 0.0)) {
            return std::nullopt;
        }
        const Process* blur = find_process("gaussian_blur");
        ParameterSet parameters = blur->default_parameters();
        parameters.set("radius", sigma);
        Image result = image;
        ExecutionContext quiet = context;
        quiet.gpu = {};
        blur->apply(result, parameters, quiet);
        return result;
    }

    static double background(std::span<const float> samples, const ExecutionContext& context,
                             const std::string& of) {
        const auto found = detail::clipped_background(samples, background_tolerance,
                                                      std::numeric_limits<double>::max(), context);
        if (!found) {
            throw ProcessError("Continuum Subtraction: " + of +
                               " has no pixel with a value, so it has no background.");
        }
        return found->level;
    }

    /// The messages of a measurement, and its cautions; to the context, if given.
    static void report_found(const Plan& plan, const ParameterSet& parameters,
                             const ExecutionContext* context) {
        if (context == nullptr || !plan.report) {
            return;
        }
        const ContinuumReport& report = *plan.report;
        const std::size_t left_out = report.faint + report.saturated + report.blended +
                                     report.edge + report.not_found + report.not_positive;
        context->report_message(
            "Continuum Subtraction: " + std::to_string(report.stars.size()) +
            " stars of the narrowband image measured: " + std::to_string(report.used) + " used, " +
            std::to_string(report.rejected) + " rejected as outliers, " + std::to_string(left_out) +
            " left out before the fit (" + std::to_string(report.faint) + " too faint, " +
            std::to_string(report.saturated) + " saturated, " + std::to_string(report.blended) +
            " blended, " + std::to_string(report.edge) + " at the edge, " +
            std::to_string(report.not_found) + " not found in a continuum image).");
        for (const ContinuumCandidate& candidate : report.candidates) {
            const std::string label = continuum_candidate_label(candidate);
            if (candidate.weight > 0.0) {
                context->report_message(
                    "Continuum Subtraction: " + label + ": weight " + number(candidate.weight, 5) +
                    " +- " + number(candidate.weight_error, 2) + ", " +
                    fixed(100.0 * candidate.share, 1) + " % of the stars' continuum.");
            } else {
                context->report_message("Continuum Subtraction: " + label +
                                        ": weight 0; it does not help to describe the stars' "
                                        "continuum and is not subtracted.");
            }
        }
        context->report_message("Continuum Subtraction: scatter of the stars around the fit " +
                                fixed(100.0 * report.scatter, 1) +
                                " % (beyond their "
                                "measurement errors " +
                                fixed(100.0 * report.intrinsic_scatter, 1) + " %).");
        for (std::size_t r = 0; r < report.alignment.size(); ++r) {
            const ContinuumAlignment& alignment = report.alignment[r];
            context->report_message(
                "Continuum Subtraction: " + alignment.image + ": " +
                std::to_string(alignment.matched) + " stars matched, shift " +
                fixed(alignment.shift_x, 2) + ", " + fixed(alignment.shift_y, 2) +
                " pixels (spread " + fixed(alignment.spread, 2) + "), star size " +
                fixed(alignment.fwhm, 2) + " pixels against " + fixed(report.narrowband_fwhm, 2) +
                " of the narrowband image" +
                (r < plan.blur.size() && plan.blur[r] > 0.0
                     ? "; blurred by a Gaussian of " + fixed(plan.blur[r], 2) + " pixels"
                     : "") +
                ".");
        }
        if (plan.narrowband_blur > 0.0) {
            context->report_message("Continuum Subtraction: the narrowband image blurred by a "
                                    "Gaussian of " +
                                    fixed(plan.narrowband_blur, 2) +
                                    " pixels to the size of the broader stars.");
        }
        if (parameters.choice("line_correction") == "from_curves") {
            context->report_message("Continuum Subtraction: share of the line in the subtracted "
                                    "continuum from the filter curves: " +
                                    fixed(plan.line_share, 4) + ".");
        }
        for (const std::string& caution : report.cautions) {
            context->report_caution("Continuum Subtraction: " + caution);
        }
    }

    static void report_backgrounds(const Plan& plan, const Image& input,
                                   const std::vector<std::shared_ptr<const Image>>& references,
                                   double narrowband_background,
                                   const std::vector<double>& backgrounds,
                                   const ExecutionContext& context) {
        std::string text = "Continuum Subtraction: background " + number(narrowband_background, 5) +
                           " of the narrowband image kept";
        for (std::size_t k = 0; k < plan.candidates.size(); ++k) {
            if (plan.candidates[k].weight > 0.0) {
                text += "; " + continuum_candidate_label(plan.candidates[k]) + " " +
                        number(backgrounds[k], 5);
            }
        }
        if (plan.line_share > 0.0) {
            text += "; line image divided by " + number(1.0 - plan.line_share, 5);
        }
        context.report_message(text + ".");
        // A stretched image: the background of the images with their stars.
        const auto looks_stretched = [&](std::span<const float> samples, const std::string& of) {
            ExecutionContext quiet = context;
            quiet.progress = nullptr;
            const auto found = detail::clipped_background(
                samples, background_tolerance, std::numeric_limits<double>::max(), quiet);
            if (found && found->level >= stretched_background && found->level <= 1.0) {
                context.report_caution(
                    "Continuum Subtraction: " + of + " looks stretched: its background lies at " +
                    number(found->level, 3) +
                    ". The process expects linear images, whose stars keep the ratio of the "
                    "continuum that the weights describe; the result is computed all the same, "
                    "but the continuum of a stretched image does not follow the weights.");
            }
        };
        looks_stretched(input.plane(0), "the narrowband image");
        for (std::size_t r = 0; r < references.size(); ++r) {
            for (const ContinuumCandidate& candidate : plan.candidates) {
                if (candidate.reference == r && candidate.weight > 0.0) {
                    looks_stretched(references[r]->plane(candidate.channel),
                                    "the continuum image " + candidate.image);
                    break;
                }
            }
        }
    }

    static std::any findings_of(const Plan& plan, const ParameterSet& parameters) {
        auto findings = std::make_shared<ContinuumSubtraction>();
        if (plan.report) {
            findings->report = *plan.report;
        }
        findings->report.candidates = plan.candidates;
        const std::string& removal = parameters.choice("star_removal");
        const StarRemoval bridge = star_removal_of(removal);
        findings->star_removal =
            bridge.process != nullptr ? bridge.process->declaration().identifier : removal;
        findings->with_stars = parameters.choice("stars") == "keep";
        findings->line_share = plan.line_share;
        findings->narrowband_blur = plan.narrowband_blur;
        findings->blur = plan.blur;
        return std::shared_ptr<const ContinuumSubtraction>(std::move(findings));
    }
};

} // namespace

namespace processes {

std::unique_ptr<Process> make_continuum_subtraction() {
    return std::make_unique<ContinuumSubtractionProcess>();
}

} // namespace processes

} // namespace starbench
