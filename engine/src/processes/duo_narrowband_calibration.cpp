// SPDX-License-Identifier: GPL-3.0-or-later

// A diagonal white balance for OSC nebulae. The white is a pair of lines of equal
// energy flux before the filter. Use the line responses of dual_band_matrix (see
// channels/dual_band.cpp and starbench/dual_band.h), never its inverse. With Gaia, the
// gain of each channel comes from the fixed-slope photometric fit of spectral_calibration.h
// (Bessell & Murphy, PASP 124, 2012, and Gaia DR3, Montegriffo et al., A&A 674, A3, 2023).
// The optional red/cyan balance of extended structures is Starbench's own choice.

#include "processes/calibration_stars.h"
#include "processes/camera_description.h"
#include "processes/kept_curves.h"
#include "text/number_text.h"

#include <starbench/broadband_star_colour.h>
#include <starbench/dual_band.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

using RGB = std::array<double, 3>;
constexpr const char* label = "Duo Narrowband Calibration";

DualBandCurves instrument(const ParameterSet& p, detail::CurveLookup& lookup) {
    DualBandCurves curves;
    curves.sensor = flat_quantum_efficiency();
    curves.channels = lookup.colour_sensor("colour_sensor");
    if (auto glass = lookup.optional_filter("glass")) {
        curves.glass = std::move(*glass);
    }
    if (auto filter = lookup.optional_filter("front_filter")) {
        curves.filter = std::move(*filter);
    } else {
        curves.filter = dual_band_filter(h_alpha_wavelength, p.real("ha_width"), oiii_wavelength,
                                         p.real("oiii_width"));
    }
    return curves;
}

// A very small non-zero value can be leakage outside a passband, for example
// at H-alpha in a filter meant for O III and S II. Compare both lines with the
// actual peak, so the check also works for curves on a relative scale.
bool passes_both(const Curve& curve) {
    const auto points = curve.points();
    if (points.empty()) {
        return false;
    }
    const double peak = std::ranges::max_element(points, {}, &CurvePoint::value)->value;
    return peak > 0 && curve.value_at(h_alpha_wavelength) >= 0.1 * peak &&
           curve.value_at(oiii_wavelength) >= 0.1 * peak;
}

RGB line_reference(const DualBandCurves& curves) {
    const auto& filter = curves.filter;
    if (!passes_both(filter)) {
        throw ProcessError("Choose a dual-band filter that transmits at least 10% of its peak "
                           "at both H-alpha and O III (500.68 nm).");
    }
    const double weaker =
        std::min(filter.value_at(h_alpha_wavelength), filter.value_at(oiii_wavelength));
    // A broadband luminance filter would also pass both lines.
    const bool separated = std::ranges::any_of(filter.points(), [weaker](const CurvePoint& point) {
        return point.wavelength > oiii_wavelength && point.wavelength < h_alpha_wavelength &&
               point.value < weaker * 0.5;
    });
    if (!separated) {
        throw ProcessError("Choose a dual-band filter with separate bands for H-alpha and O III "
                           "at 500.68 nm.");
    }
    if (!curves.glass.empty() && !passes_both(curves.glass)) {
        throw ProcessError("The protective glass must transmit at least 10% of its peak at both "
                           "H-alpha and O III (500.68 nm).");
    }
    const DualBandMatrix matrix = dual_band_matrix(curves);
    RGB white{};
    for (std::size_t c = 0; c < white.size(); ++c) {
        white[c] = matrix.response[c][0] + matrix.response[c][1];
    }
    const auto [low, high] = std::minmax_element(white.begin(), white.end());
    if (!(*low > 0 && *low >= *high * 0.01)) {
        throw ProcessError("A channel has too little response to the lines. Check the sensor, "
                           "glass and filter curves.");
    }
    return white;
}

// Only the instrument response is fixed by a sensor-only history step. Replaying
// on another image must still measure that image's contrast. Store three numbers
// rather than embedding data from the optional curve database. The key prevents
// an edited recipe from silently reusing the response of the previous instrument.
std::string response_key(const ParameterSet& p) {
    std::string key = "1 " + p.choice("colour_sensor") + " " + p.choice("glass") + " " +
                      p.choice("front_filter") + " ";
    if (p.choice("front_filter") == detail::no_filter) {
        key += detail::shortest_real_text(p.real("ha_width")) + " " +
               detail::shortest_real_text(p.real("oiii_width")) + " ";
    }
    return key;
}

std::optional<RGB> kept_response(const ParameterSet& p) {
    std::string_view text = p.text("kept_response");
    if (text.empty()) {
        return std::nullopt;
    }
    const std::string key = response_key(p);
    if (!text.starts_with(key)) {
        return std::nullopt;
    }
    text.remove_prefix(key.size());
    RGB factors{};
    for (double& factor : factors) {
        const auto end = text.find(' ');
        const auto value = detail::parse_real(text.substr(0, end));
        if (!value || *value < 0.01 || *value > 1.0) {
            throw ParameterError("kept_response", "invalid stored channel factor");
        }
        factor = *value;
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    if (!text.empty() || std::ranges::max(factors) != 1.0) {
        throw ParameterError("kept_response", "expected three factors with the largest equal to 1");
    }
    return factors;
}

RGB response_factors(const ParameterSet& p, detail::CurveLookup& lookup) {
    RGB white = line_reference(instrument(p, lookup));
    const double least = std::ranges::min(white);
    for (double& channel : white) {
        channel = least / channel;
    }
    return white;
}

ProcessDeclaration declaration_of_duo() {
    ProcessDeclaration d;
    d.identifier = std::string(duo_narrowband_identifier);
    d.label = label;
    d.summary = "Calibrates H-alpha and O III nebulae directly in linear OSC colour images "
                "(DuoNarrowband), keeping red, green and blue separate.";
    d.description =
        "Use a linear, debayered colour image through an H-alpha and O III filter, after "
        "gradient removal and before a stretch. Select the colour sensor, protective glass "
        "and filter. If the filter curve is missing, enter both bandwidths. This assumes "
        "rectangular bands with equal peak transmission.\n\n"
        "Physical uses the response to equal energy flux in H-alpha and O III at 500.68 nm "
        "as neutral. It also accounts for the weaker O III line and any H-beta passed by the "
        "filter. Each RGB channel keeps its own data. Overlap remains, so the result gives "
        "relative colours, not separate line fluxes. Aesthetically balanced also brings out "
        "the weaker colour in extended nebulosity.\n\n"
        "Gaia measures the relative channel gains on stars through the same curves. It needs "
        "a plate solution and catalogue access. Narrow stellar absorption lines are blurred "
        "in Gaia spectra. For data with equal channel gains, including starless images, "
        "choose Sensor and filter only. Each channel is multiplied by one positive factor. "
        "The largest is 1. No background is subtracted and no samples are clipped.";
    d.keeps_size = true;
    d.keeps_linearity = true;
    d.uses_catalogue = true;
    d.reads_metadata = true;
    d.defaults_incomplete = true;
    d.reduced_preview = ReducedPreview::full;
    const auto measuring = detail::shown_with("factors", {"fit", "response"});
    const auto fitting = detail::shown_with("factors", {"fit"});
    const auto bands = detail::shown_with("front_filter", {"none"});
    d.parameters = {
        {.identifier = "factors",
         .label = "Calibration",
         .help = "Gaia steps keep the final factors. Sensor-only steps keep the physical response "
                 "and measure the balance again.",
         .kind =
             ChoiceParameter{
                 .options = {{.identifier = "fit",
                              .label = "Gaia photometry",
                              .help = "Fit the channel gains on catalogue stars."},
                             {.identifier = "response",
                              .label = "Sensor and filter only",
                              .help =
                                  "Assume equal gains. Works without stars or a plate solution."},
                             {.identifier = "given",
                              .label = "Given factors",
                              .help = "Apply final factors directly, including any balance."}},
                 .default_value = "fit"},
         .of_image_when =
             [](const ParameterValue& value) { return std::get<std::string>(value) == "given"; }},
        {.identifier = "mode",
         .label = "Mode",
         .help = "Choose a physical line reference or also balance the nebula's colours.",
         .kind =
             ChoiceParameter{
                 .options = {{.identifier = "physical",
                              .label = "Physical",
                              .help = "Equal H-alpha and O III 500.68 nm energy flux gives grey."},
                             {.identifier = "balanced",
                              .label = "Aesthetically balanced",
                              .help = "Also bring the red and cyan contrasts closer together."}},
                 .default_value = "physical"},
         .used_when = measuring},
        {.identifier = "strength",
         .label = "Balance strength",
         .help = "At 0 keep the physical result. At 1 match the contrasts of extended red and "
                 "cyan structures, with at most a fourfold relative change.",
         .kind = RealParameter{.default_value = 0.6,
                               .minimum = 0.0,
                               .maximum = 1.0,
                               .step = 0.01,
                               .scale = ControlScale::linear,
                               .unit = "",
                               .decimals = 2},
         .used_when = detail::shown_with("mode", {"balanced"})},
        {.identifier = "colour_sensor",
         .label = "Colour sensor",
         .help = "Select the OSC sensor with its three response curves. Import missing curves "
                 "or download the optional database under Import Curve.",
         .kind = detail::keepable_colour_sensor_choice(),
         .used_when = measuring,
         .group = "Camera"},
        {.identifier = "glass",
         .label = "Protective glass",
         .help = "The window or built-in filter in front of the sensor.",
         .kind = detail::keepable_curve_choice(detail::CurveList::glass, detail::no_filter),
         .used_when = measuring,
         .group = "Camera"},
        {.identifier = "front_filter",
         .label = "Filter curve",
         .help = "Choose the dual-band transmission curve. None uses the two widths below.",
         .kind = detail::keepable_curve_choice(detail::CurveList::front_filter, detail::no_filter),
         .used_when = measuring,
         .group = "Camera"},
        {.identifier = "ha_width",
         .label = "H-alpha width",
         .help = "Full width of the band centred at 656.28 nm.",
         .kind = detail::bandwidth_parameter(),
         .used_when = bands,
         .group = "Camera"},
        {.identifier = "oiii_width",
         .label = "O III width",
         .help = "Full width of the band centred at 500.68 nm.",
         .kind = detail::bandwidth_parameter(),
         .used_when = bands,
         .group = "Camera"}};
    auto limit = detail::star_limit_parameter();
    for (auto& option : std::get<ChoiceParameter>(limit.kind).options) {
        option.help = option.identifier == "automatic"
                          ? "Use up to 600 stars with spectra down to G = 15 or as deep as the "
                            "catalogue goes."
                          : "Use up to 600 stars with spectra down to the chosen magnitude limit.";
    }
    for (auto parameter :
         {detail::solve_first_parameter(), limit, detail::magnitude_limit_parameter(),
          detail::saturation_level_parameter(), detail::search_radius_parameter(),
          detail::aperture_parameter()}) {
        if (!parameter.used_when) {
            parameter.used_when = fitting;
        }
        d.parameters.push_back(std::move(parameter));
    }
    for (const auto& [name, title] :
         {std::pair{"red_factor", "Red factor"}, std::pair{"green_factor", "Green factor"},
          std::pair{"blue_factor", "Blue factor"}}) {
        d.parameters.push_back({.identifier = name,
                                .label = title,
                                .help = "Final multiplier of this channel.",
                                .kind = RealParameter{.default_value = 1.0,
                                                      .minimum = 0.01,
                                                      .maximum = 100.0,
                                                      .step = 0.001,
                                                      .scale = ControlScale::logarithmic,
                                                      .unit = "",
                                                      .decimals = 6},
                                .advanced = true,
                                .used_when = detail::shown_with("factors", {"given"}),
                                .of_image = true});
    }
    d.parameters.push_back(detail::kept_curves_parameter());
    d.parameters.push_back({.identifier = "kept_response",
                            .label = "Kept sensor response",
                            .help = "Physical factors saved for this sensor, glass and filter. "
                                    "A step can use them without the optional curve database.",
                            .kind = TextParameter{.default_value = "",
                                                  .maximum_length = 512,
                                                  .examples = {},
                                                  .settled = true},
                            .advanced = true});
    d.settle_files = [](const ParameterSet& p, const ImageMetadata&) {
        const auto& source = p.choice("factors");
        if (source == "given" || (source == "response" && kept_response(p))) {
            return p;
        }
        detail::CurveLookup lookup(p);
        if (source == "fit") {
            // Keep the curves for a later refit. Only sensor-only steps use stored gains.
            (void)line_reference(instrument(p, lookup));
            return lookup.settled();
        }
        const auto factors = response_factors(p, lookup);
        auto settled = lookup.settled();
        settled.set("kept_response", response_key(p) + detail::shortest_real_text(factors[0]) +
                                         " " + detail::shortest_real_text(factors[1]) + " " +
                                         detail::shortest_real_text(factors[2]));
        return settled;
    };
    return d;
}

// Medians of small patches suppress hot pixels and most stars. Sample on a bounded grid,
// measuring red and cyan in the very same patches. Cyan is used only for this statistic.
constexpr std::size_t side = 9;
constexpr std::size_t max_patches = 256;

// Place the patches in mirrored pairs. An unpaired central patch is possible
// only when the image and patch have the same parity. This makes the sampled
// pixels invariant under rotations by a right angle, including at the edges.
std::vector<std::size_t> patch_starts(std::size_t size) {
    std::size_t count = std::min(max_patches, size / side);
    if (count % 2 != 0 && size % 2 != side % 2) {
        --count;
    }
    std::vector<std::size_t> starts(count);
    for (std::size_t i = 0; i < count / 2; ++i) {
        starts[i] = ((2 * i + 1) * size / count - side) / 2;
        starts[count - i - 1] = size - side - starts[i];
    }
    if (count % 2 != 0) {
        starts[count / 2] = (size - side) / 2;
    }
    return starts;
}

struct Contrast {
    std::vector<double> levels;
    std::vector<double> differences;
    std::array<std::optional<double>, max_patches> above{};
    std::optional<double> left;

    void add(std::size_t column, std::optional<double> value) {
        if (value) {
            if (column > 0 && left) {
                differences.push_back(std::abs(*value - *left));
            }
            if (above[column]) {
                differences.push_back(std::abs(*value - *above[column]));
            }
            levels.push_back(*value);
        }
        // An invalid patch breaks the chain in both directions.
        above[column] = left = value;
    }

    // Reject a spread consistent with sky noise. For independent Gaussian noise,
    // median absolute neighbour difference is about 0.954 sigma.
    double measure() {
        if (levels.size() < 32 || differences.size() < 16) {
            return 0;
        }
        std::sort(levels.begin(), levels.end());
        const double spread = levels[levels.size() * 95 / 100] - levels[levels.size() / 5];
        if (spread == 0) {
            return 0;
        }
        auto mid = differences.begin() + static_cast<std::ptrdiff_t>(differences.size() / 2);
        std::nth_element(differences.begin(), mid, differences.end());
        if (*mid > 0) {
            return spread > 4 * *mid ? spread : 0;
        }
        // Quantisation can leave most neighbours identical even in pure noise.
        // A real step has smaller local changes than deviations across the field.
        // Cap both at the measured contrast so a few bright patches cannot decide
        // the test. Sum in sorted order for the same result after a quarter turn.
        std::sort(mid, differences.end());
        double changes = 0;
        for (auto it = mid; it != differences.end(); ++it) {
            changes += std::min(*it, spread);
        }
        const double local = changes / static_cast<double>(differences.size());
        const double median = levels[levels.size() / 2];
        double deviations = 0;
        for (double level : levels) {
            deviations += std::min(std::abs(level - median), spread);
        }
        const double field = deviations / static_cast<double>(levels.size());
        return spread > 4 * local && field > local ? spread : 0;
    }
};

std::array<double, 2> contrasts(const Image& image, const RGB& gains,
                                const ExecutionContext& context) {
    const std::size_t w = image.width();
    const auto columns = patch_starts(w);
    const auto rows = patch_starts(image.height());
    const auto r = image.plane(0);
    const auto g = image.plane(1);
    const auto b = image.plane(2);
    Contrast red;
    Contrast cyan;
    for (const std::size_t y : rows) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        for (std::size_t column = 0; column < columns.size(); ++column) {
            const std::size_t x = columns[column];
            std::array<double, side * side> reds;
            std::array<double, side * side> cyans;
            std::size_t count = 0;
            for (std::size_t row = y; row < y + side; ++row) {
                for (std::size_t i = row * w + x; i < row * w + x + side; ++i) {
                    if (std::isfinite(r[i]) && std::isfinite(g[i]) && std::isfinite(b[i])) {
                        reds[count] = r[i] * gains[0];
                        cyans[count] = (g[i] * gains[1] + b[i] * gains[2]) * 0.5;
                        ++count;
                    }
                }
            }
            if (count < (side * side + 1) / 2) {
                red.add(column, std::nullopt);
                cyan.add(column, std::nullopt);
                continue;
            }
            const auto median = [count](auto& samples) {
                auto mid = samples.begin() + static_cast<std::ptrdiff_t>(count / 2);
                std::nth_element(samples.begin(), mid,
                                 samples.begin() + static_cast<std::ptrdiff_t>(count));
                return *mid;
            };
            red.add(column, median(reds));
            cyan.add(column, median(cyans));
        }
    }
    return {red.measure(), cyan.measure()};
}

class DuoNarrowbandCalibration final : public Process {
  public:
    DuoNarrowbandCalibration() : Process(declaration_of_duo()) {}

  private:
    std::optional<std::string> check_combination(const ParameterSet& p) const override {
        if (p.choice("factors") == "given") {
            return std::nullopt;
        }
        if (p.choice("colour_sensor") == detail::ideal_colour_sensor) {
            // Report an unavailable curve by name even while the sensor is still unset.
            constexpr std::array<std::string_view, 2> filters{"glass", "front_filter"};
            if (auto missing = detail::missing_curve(p, filters, {})) {
                return missing;
            }
            return "Choose the colour sensor. Ideal RGB bands cannot describe a dual-band OSC "
                   "exposure.";
        }
        try {
            detail::CurveLookup lookup(p);
            if (p.choice("factors") != "response" || !kept_response(p)) {
                (void)line_reference(instrument(p, lookup));
            }
        } catch (const ProcessError& error) {
            return error.what();
        } catch (const CurveError& error) {
            return error.what();
        }
        return std::nullopt;
    }

    std::optional<std::string> check_size(const ParameterSet&,
                                          const ImageSize& size) const override {
        if (size.channels != 3) {
            return "Duo Narrowband Calibration needs a debayered colour image of three channels.";
        }
        return std::nullopt;
    }

    bool asks_catalogue(const ParameterSet& p) const override {
        return p.choice("factors") == "fit";
    }

    Settlement settle_with_catalogue(const Image& image, const ParameterSet& p,
                                     const ExecutionContext& context) const override {
        auto fit = std::make_shared<CatalogueColourCalibration>(
            fit_colour_to_catalogue(image, p, *context.catalogue, context));
        if (fit->refusal) {
            throw ProcessError(std::string(label) + ": " + *fit->refusal);
        }
        Settlement result{.parameters = *fit->parameters, .metadata = std::nullopt};
        if (fit->solved) {
            result.metadata = image.metadata();
            apply_plate_solution(*result.metadata, *fit->solved);
        }
        context.report_findings(std::shared_ptr<const CatalogueColourCalibration>(std::move(fit)));
        return result;
    }

    Image compute(const Image& input, const ParameterSet& p,
                  const ExecutionContext& context) const override {
        RGB gains{};
        std::optional<ImageMetadata> metadata;
        const auto& source = p.choice("factors");
        if (source == "response") {
            if (const auto kept = kept_response(p)) {
                gains = *kept;
            } else {
                detail::CurveLookup lookup(p);
                gains = response_factors(p, lookup);
            }
            auto warning = detail::balance_duo(input, p, gains, context);
            if (warning) {
                context.report_caution(*warning);
            }
            context.report_message(
                "Duo Narrowband RGB factors: " + detail::shortest_real_text(gains[0]) + ", " +
                detail::shortest_real_text(gains[1]) + ", " + detail::shortest_real_text(gains[2]));
            context.report_findings(DuoNarrowbandFactors{gains, std::move(warning)});
        } else {
            std::optional<Settlement> settled;
            if (source == "fit") {
                settled = settle_with_catalogue(input, p, context.part(0, 0.9));
                metadata = std::move(settled->metadata);
            }
            const auto& values = settled ? settled->parameters : p;
            gains = {values.real("red_factor"), values.real("green_factor"),
                     values.real("blue_factor")};
        }
        // Run the same linear multiplication as the broadband fit. Write directly
        // into the result image to avoid a second full-size copy of the input.
        auto applying = context.part(source == "fit" ? 0.9 : 0.0, 1.0);
        applying.gpu = {};
        const auto& balance = *find_process("colour_balance");
        auto scale = balance.default_parameters();
        scale.set("red", gains[0]);
        scale.set("green", gains[1]);
        scale.set("blue", gains[2]);
        scale.set("keep_brightness", false);
        Image output = balance.result_for(input, scale, applying);
        if (metadata) {
            output.metadata() = std::move(*metadata);
        }
        // A previous broadband calibration no longer describes the channel balance.
        std::erase_if(output.metadata().keywords, [](const HeaderKeyword& k) {
            return k.name == calibration_glass_keyword ||
                   std::find(calibration_keywords.begin(), calibration_keywords.end(), k.name) !=
                       calibration_keywords.end();
        });
        return output;
    }
};

} // namespace

CatalogueColourSettings detail::duo_settings(const ParameterSet& p) {
    CurveLookup lookup(p);
    const auto curves = instrument(p, lookup);
    CatalogueColourSettings settings;
    settings.options.line_reference = line_reference(curves);
    settings.camera =
        camera_of(curves.channels, curves.filter,
                  curves.glass.empty() ? std::nullopt : std::optional(curves.glass), curves.sensor);
    // In a narrow passband, G and B may have almost identical predicted colours.
    // Fit only relative channel gains, never a slope over that tiny baseline.
    settings.options.fit.free_slope = false;
    settings.options.fit.normalisation = FactorNormalisation::largest;
    settings.options.colour_index_stars = false;
    settings.neutralise_background = false;
    return settings;
}

std::optional<std::string> detail::balance_duo(const Image& image, const ParameterSet& p,
                                               RGB& factors, const ExecutionContext& context) {
    if (p.choice("mode") != "balanced" || p.real("strength") == 0) {
        return std::nullopt;
    }
    const auto [red, cyan] = contrasts(image, factors, context);
    if (!(red > 0 && cyan > 0)) {
        return "Too little extended signal above noise in red or cyan. Kept the physical balance.";
    }
    RGB adjusted = factors;
    adjusted[0] *= std::pow(std::clamp(cyan / red, 0.25, 4.0), p.real("strength"));
    const double largest = *std::max_element(adjusted.begin(), adjusted.end());
    for (double& value : adjusted) {
        value /= largest;
        if (!(value >= 0.01)) {
            return "Balancing would require too large a correction. Kept the physical balance.";
        }
    }
    factors = adjusted;
    return std::nullopt;
}

namespace processes {

std::unique_ptr<Process> make_duo_narrowband_calibration() {
    return std::make_unique<DuoNarrowbandCalibration>();
}

} // namespace processes
} // namespace starbench
