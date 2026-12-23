// SPDX-License-Identifier: GPL-3.0-or-later

// The process flux_calibration with a catalogue in memory. Invented black-body stars
// (catalogue_test_support.h) on an invented sky of a flat spectrum in frequency are rendered by
// several invented instruments, which differ in their pixel scale, their seeing, their
// throughput (aperture, exposure and gain in one number of samples per jansky), their channels
// and their passbands (ideal red, green and blue; ideal luminance; a narrowband filter). The
// light each star should give is integrated here on a fine grid of its own, independently of the
// synthetic photometry of the engine. The calibration must give each instrument's throughput
// back, and the samples scaled to janskys per square arcsecond must show every instrument the
// same sky. Then: saturated, blended and variable stars; the refusals; stars without a spectrum;
// the history, which replays offline and after a curve was removed; the header keywords through
// FITS and XISF; and the pixel scale after a resample.

#include "catalogue_test_support.h"
#include "io/fits_format.h"
#include "plate_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/header_keywords.h>
#include <starbench/history.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/spectral_curves.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::FluxCalibration;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::SampledSpectrum;
using starbench::test::ColourField;
using starbench::test::ColourFieldSpec;
using starbench::test::MemoryCatalogue;

namespace {

const Process& flux() { return *starbench::find_process(starbench::flux_calibration_identifier); }

constexpr double light_nm_per_second = 2.99792458e17;

using Response = std::function<double(double)>;

Response curve_response(const std::string& identifier) {
    const starbench::Curve curve = *starbench::find_curve(identifier);
    return [curve](double wavelength) { return curve.value_at(wavelength); };
}

/// The photon-weighted mean flux density in janskys of a spectrum through a response:
/// integral F_lambda R lambda / (c integral R / lambda), on a grid of 0.25 nm with the spectrum
/// between its samples on straight lines.
double expected_jansky(const SampledSpectrum& spectrum, const Response& response) {
    double top = 0.0;
    double bottom = 0.0;
    for (double w = SampledSpectrum::first_wavelength; w <= 1020.0; w += 0.25) {
        const double position = (w - SampledSpectrum::first_wavelength) / 2.0;
        const std::size_t k =
            std::min(static_cast<std::size_t>(position), SampledSpectrum::samples - 2);
        const double t = position - static_cast<double>(k);
        const double f = spectrum.flux[k] * (1.0 - t) + spectrum.flux[k + 1] * t;
        const double r = response(w);
        top += f * r * w;
        bottom += r / w;
    }
    return top / (light_nm_per_second * bottom) / 1e-26;
}

/// An instrument: what it sees and how many samples a jansky makes in each channel.
struct Instrument {
    std::size_t width = 480;
    std::size_t height = 360;
    double scale = 3.0;
    double rotation = 20.0;
    std::vector<Response> responses;
    std::vector<double> samples_per_jansky;
    double fwhm = 3.0;
    /// The share of a star's light in a wide halo (a Gaussian three times as wide) around its
    /// core, which the aperture of the fit partly misses.
    double halo = 0.0;
    double noise = 0.0005;
    /// The sky, in janskys per square arcsecond, flat in frequency; 0 for a background taken off.
    double sky = 9e-5;
    /// A level added to every sample, as a background extraction leaves one.
    double pedestal = 0.0;
    /// The sensor clips here.
    double clip = 1.0;
    double power = 1.0;
    bool solved = true;
    unsigned seed = 7;
    /// Stars made brighter by this factor in the image than the catalogue says, by index of the
    /// field's sky (variable stars), and stars not in the catalogue next to these ones (blends).
    std::vector<std::size_t> variable;
    double variable_factor = 1.0;
    std::vector<std::size_t> blended;
};

std::vector<Response> ideal_rgb() {
    return {curve_response("ideal_red"), curve_response("ideal_green"),
            curve_response("ideal_blue")};
}

/// The sky of invented stars: those of the colour field, each a black body whose spectrum the
/// catalogue has where the field's spec says so.
ColourField invented_sky(std::size_t stars = 300, double spectrum_share = 1.0) {
    ColourFieldSpec spec;
    spec.stars = stars;
    spec.spectrum_share = spectrum_share;
    return starbench::test::make_colour_field(spec);
}

/// What a star's spectrum is, with a spectrum in the catalogue or not.
SampledSpectrum spectrum_of(const starbench::CatalogueSource& source) {
    return starbench::test::black_body_spectrum(
        starbench::test::test_star_temperature(source.source_id), source.g);
}

double uniform(std::mt19937_64& random) {
    return (static_cast<double>(random() >> 11) + 0.5) * 0x1.0p-53;
}

double normal(std::mt19937_64& random) {
    return std::sqrt(-2.0 * std::log(uniform(random))) *
           std::cos(2.0 * std::numbers::pi * uniform(random));
}

/// The image an instrument takes of the sky.
Image observe(const ColourField& field, const Instrument& instrument) {
    const std::size_t channels = instrument.responses.size();
    const starbench::WorldCoordinates wcs = starbench::WorldCoordinates::from_pointing(
        ColourFieldSpec{}.centre, instrument.width, instrument.height, instrument.scale,
        instrument.rotation, false);
    struct Star {
        double x = 0.0;
        double y = 0.0;
        std::vector<double> sum;
    };
    std::vector<Star> stars;
    for (std::size_t i = 0; i < field.sky.size(); ++i) {
        const starbench::CatalogueSource& source = field.sky[i];
        const auto pixel = wcs.sky_to_pixel(source.position);
        if (!pixel) {
            continue;
        }
        const SampledSpectrum spectrum = spectrum_of(source);
        double brighter = 1.0;
        if (std::find(instrument.variable.begin(), instrument.variable.end(), i) !=
            instrument.variable.end()) {
            brighter = instrument.variable_factor;
        }
        Star star{pixel->x, pixel->y, {}};
        for (std::size_t c = 0; c < channels; ++c) {
            star.sum.push_back(brighter * expected_jansky(spectrum, instrument.responses[c]) *
                               instrument.samples_per_jansky[c]);
        }
        if (std::find(instrument.blended.begin(), instrument.blended.end(), i) !=
            instrument.blended.end()) {
            // A neighbour as bright, one FWHM away: not in the catalogue.
            Star neighbour = star;
            neighbour.x += instrument.fwhm;
            stars.push_back(neighbour);
        }
        stars.push_back(std::move(star));
    }
    Image image(instrument.width, instrument.height, channels);
    std::mt19937_64 random(instrument.seed);
    const double sigma = instrument.fwhm / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
    const auto share = [](long long pixel, double centre, double width) {
        const double inverse = 1.0 / (width * std::sqrt(2.0));
        return 0.5 * (std::erf((static_cast<double>(pixel) + 1.0 - centre) * inverse) -
                      std::erf((static_cast<double>(pixel) - centre) * inverse));
    };
    const auto width = static_cast<long long>(instrument.width);
    const auto height = static_cast<long long>(instrument.height);
    const auto reach =
        static_cast<long long>(std::ceil((instrument.halo > 0.0 ? 12.0 : 4.0) * instrument.fwhm));
    for (std::size_t c = 0; c < channels; ++c) {
        const double sky =
            instrument.sky * instrument.scale * instrument.scale * instrument.samples_per_jansky[c];
        std::vector<double> values(instrument.width * instrument.height, sky + instrument.pedestal);
        for (const Star& star : stars) {
            const auto cx = static_cast<long long>(std::floor(star.x));
            const auto cy = static_cast<long long>(std::floor(star.y));
            for (long long y = std::max(0LL, cy - reach); y <= std::min(height - 1, cy + reach);
                 ++y) {
                const double gy = share(y, star.y, sigma);
                const double hy = share(y, star.y, 3.0 * sigma);
                for (long long x = std::max(0LL, cx - reach); x <= std::min(width - 1, cx + reach);
                     ++x) {
                    values[static_cast<std::size_t>(y * width + x)] +=
                        star.sum[c] * ((1.0 - instrument.halo) * share(x, star.x, sigma) * gy +
                                       instrument.halo * share(x, star.x, 3.0 * sigma) * hy);
                }
            }
        }
        const std::span<float> plane = image.plane(c);
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double value =
                std::clamp(values[i] + instrument.noise * normal(random), 0.0, instrument.clip);
            plane[i] = static_cast<float>(
                instrument.power == 1.0 ? value : std::pow(value, instrument.power));
        }
    }
    starbench::ImageMetadata& metadata = image.metadata();
    metadata.keywords = {{"DATE-OBS", std::string("2024-03-01T22:00:00"), ""}};
    if (instrument.solved) {
        starbench::write_world_coordinates(metadata, wcs);
    }
    return image;
}

MemoryCatalogue catalogue_of(const ColourField& field) {
    return MemoryCatalogue(field.sky, field.spectra);
}

/// The zero point of a throughput.
double true_zero_point(double samples_per_jansky) {
    return starbench::ab_magnitude_of_jansky + 2.5 * std::log10(samples_per_jansky);
}

double median(std::span<const float> values) {
    std::vector<float> sorted(values.begin(), values.end());
    std::nth_element(sorted.begin(),
                     sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
    return sorted[sorted.size() / 2];
}

ParameterSet narrowband_settings() {
    ParameterSet settings = flux().default_parameters();
    settings.set("camera", std::string("mono"));
    settings.set("filters", std::string("narrowband"));
    settings.set("line_centre", 656.28);
    settings.set("line_width", 7.0);
    return settings;
}

Response narrowband_response() {
    const starbench::Curve curve = starbench::narrowband_filter(656.28, 7.0);
    return [curve](double wavelength) { return curve.value_at(wavelength); };
}

/// The same size and bit-identical samples; the metadata of a document's layer is its own.
bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::equal(a.samples().begin(), a.samples().end(), b.samples().begin(),
                      [](float x, float y) {
                          return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
                      });
}

} // namespace

TEST_CASE("the calibration gives each instrument's throughput back and the same sky",
          "[flux_calibration]") {
    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);

    struct Case {
        const char* name;
        Instrument instrument;
        ParameterSet settings;
    };
    std::vector<Case> cases;
    {
        Instrument rgb;
        rgb.responses = ideal_rgb();
        rgb.samples_per_jansky = {6.0, 8.0, 4.0};
        cases.push_back({"RGB, 3 arcsec", rgb, flux().default_parameters()});
    }
    {
        // Pixels half as large, worse seeing in pixels, another exposure and gain.
        Instrument fine;
        fine.width = 960;
        fine.height = 720;
        fine.scale = 1.5;
        fine.rotation = -35.0;
        fine.fwhm = 6.0;
        fine.responses = ideal_rgb();
        fine.samples_per_jansky = {12.0, 16.0, 10.0};
        fine.seed = 11;
        cases.push_back({"RGB, 1.5 arcsec", fine, flux().default_parameters()});
    }
    {
        Instrument luminance;
        luminance.width = 720;
        luminance.height = 540;
        luminance.scale = 2.0;
        luminance.fwhm = 4.5;
        luminance.responses = {curve_response("ideal_luminance")};
        luminance.samples_per_jansky = {3.0};
        luminance.noise = 0.0002;
        luminance.seed = 13;
        cases.push_back({"luminance, 2 arcsec", luminance, flux().default_parameters()});
    }
    {
        Instrument line;
        line.responses = {narrowband_response()};
        line.samples_per_jansky = {9.0};
        line.noise = 0.0002;
        line.seed = 17;
        cases.push_back({"H-alpha, 3 arcsec", line, narrowband_settings()});
    }

    std::vector<std::vector<double>> skies;
    std::vector<std::vector<double>> errors;
    for (const Case& test : cases) {
        CAPTURE(test.name);
        const Image image = observe(field, test.instrument);
        const FluxCalibration found =
            starbench::fit_flux_to_catalogue(image, test.settings, catalogue);
        REQUIRE_FALSE(found.refusal);
        CHECK(found.warnings.empty());
        REQUIRE(found.scale.channels.size() == image.channels());
        CHECK(found.report.used > 20);
        for (std::size_t c = 0; c < image.channels(); ++c) {
            CAPTURE(c);
            const starbench::FluxChannel& channel = found.report.channels[c];
            CHECK(std::abs(channel.zero_point -
                           true_zero_point(test.instrument.samples_per_jansky[c])) < 0.01);
            CHECK(channel.zero_point_error < 0.01);
            CHECK(std::abs(channel.slope - 1.0) < 0.02);
            CHECK(std::abs(channel.aperture_correction - 1.0) < 0.02);
            // The sky of 9e-5 Jy/arcsec^2 is 3631 * 10^(-0.4 m): m = 19.01.
            CHECK(std::abs(channel.sky_brightness - 19.014) < 0.02);
            CHECK(std::abs(found.scale.channels[c].factor() -
                           1.0 / test.instrument.samples_per_jansky[c]) <
                  0.01 / test.instrument.samples_per_jansky[c]);
        }
        CHECK(std::abs(found.scale.pixel_scale - test.instrument.scale) < 1e-6);
        CHECK_THAT(starbench::flux_calibration_summary(found), ContainsSubstring("Zero points"));

        // Scaled to janskys per square arcsecond, every instrument shows the same sky.
        ParameterSet scaling = *found.parameters;
        scaling.set("sample_scale", std::string("scale"));
        Image scaled = image;
        flux().apply(scaled, scaling);
        std::vector<double> sky;
        std::vector<double> error;
        for (std::size_t c = 0; c < image.channels(); ++c) {
            sky.push_back(median(scaled.plane(c)));
            error.push_back(found.report.channels[c].factor_error);
            CHECK(std::abs(sky.back() / 9e-5 - 1.0) < 0.02);
        }
        skies.push_back(sky);
        errors.push_back(error);
        const auto read = starbench::read_flux_scale(scaled.metadata(), scaled.channels());
        REQUIRE(read);
        CHECK(read->samples_scaled);
        // A sample of 1 Jy/arcsec^2 is 8.9 mag/arcsec^2.
        CHECK(std::abs(starbench::surface_brightness(1.0, read->channels[0].zero_point,
                                                     read->pixel_scale) -
                       starbench::ab_magnitude_of_jansky) < 1e-9);
    }
    // Within the stated errors (three standard deviations of the two) and the noise of the
    // median of the sky.
    for (std::size_t a = 0; a < skies.size(); ++a) {
        for (std::size_t b = a + 1; b < skies.size(); ++b) {
            const double tolerance = 3.0 * std::hypot(errors[a].front(), errors[b].front()) + 0.005;
            CAPTURE(a, b, skies[a].front(), skies[b].front());
            CHECK(std::abs(std::log(skies[a].front() / skies[b].front())) < tolerance);
        }
    }
}

TEST_CASE("the process records the scale in the header and changes no sample",
          "[flux_calibration]") {
    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument rgb;
    rgb.responses = ideal_rgb();
    rgb.samples_per_jansky = {6.0, 8.0, 4.0};
    const Image image = observe(field, rgb);

    std::vector<std::string> messages;
    std::any findings;
    ExecutionContext context;
    context.catalogue = &catalogue;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    context.findings = [&](const std::any& found) { findings = found; };
    CHECK(flux().needs_catalogue(flux().default_parameters()));
    Image calibrated = image;
    flux().apply(calibrated, flux().default_parameters(), context);
    CHECK(same_samples(calibrated, image));
    using Findings = std::shared_ptr<const FluxCalibration>;
    REQUIRE(std::any_cast<Findings>(&findings) != nullptr);
    const FluxCalibration& found = *std::any_cast<Findings>(findings);
    REQUIRE_FALSE(messages.empty());
    CHECK(messages.back() == starbench::flux_calibration_summary(found));

    const auto keyword = [&](const char* name) {
        for (const auto& entry : calibrated.metadata().keywords) {
            if (entry.name == name) {
                return entry.value;
            }
        }
        return starbench::HeaderValue{};
    };
    CHECK(std::get<std::string>(keyword("PHOTSYS")) == "AB");
    CHECK(std::get<std::string>(keyword("FLUXCAL")) == "ABSOLUTE");
    CHECK(std::get<std::string>(keyword("FLUXCAT")) == "Gaia DR3 XP sampled spectra");
    CHECK(std::get<std::string>(keyword("PHMODE_G")) == "ideal_green");
    CHECK(std::abs(std::get<double>(keyword("PHOTZP_G")) - true_zero_point(8.0)) < 0.01);
    CHECK(std::abs(std::get<double>(keyword("PHPLAM_R")) - 6490.0) < 20.0);
    CHECK(std::abs(std::get<double>(keyword("FLUXPSCL")) - 3.0) < 1e-6);
    CHECK(std::holds_alternative<std::monostate>(keyword("BUNIT")));
    CHECK(std::holds_alternative<std::monostate>(keyword("PHOTZP")));

    // The given scale writes the same keywords without the catalogue.
    CHECK_FALSE(flux().needs_catalogue(*found.parameters));
    Image given = image;
    flux().apply(given, *found.parameters);
    CHECK(starbench::read_flux_scale(given.metadata(), 3)->channels[1].zero_point ==
          starbench::read_flux_scale(calibrated.metadata(), 3)->channels[1].zero_point);

    // Through FITS and XISF and back.
    const auto folder = starbench::test::fresh_directory("flux-calibration-header");
    for (const char* name : {"calibrated.fits", "calibrated.xisf"}) {
        if (std::filesystem::path(name).extension() == ".xisf" &&
            !starbench::format_available(starbench::FileFormat::xisf)) {
            continue;
        }
        CAPTURE(name);
        starbench::save_image(given, folder / name);
        const Image loaded = starbench::load_image(folder / name);
        const auto read = starbench::read_flux_scale(loaded.metadata(), 3);
        REQUIRE(read);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::abs(read->channels[c].zero_point - found.scale.channels[c].zero_point) <
                  1e-9);
            CHECK(read->channels[c].passband == found.scale.channels[c].passband);
        }
        CHECK(read->catalogue == found.scale.catalogue);
        CHECK_FALSE(read->samples_scaled);
    }

    // Calibrated again, the keywords are replaced, not repeated.
    flux().apply(given, *found.parameters);
    CHECK(std::count_if(given.metadata().keywords.begin(), given.metadata().keywords.end(),
                        [](const auto& entry) { return entry.name == "PHOTZP_R"; }) == 1);
    starbench::remove_flux_scale(given.metadata());
    CHECK_FALSE(starbench::read_flux_scale(given.metadata(), 3));
}

TEST_CASE("a resampled image's zero points follow its pixel scale", "[flux_calibration]") {
    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument mono;
    mono.responses = {curve_response("ideal_luminance")};
    mono.samples_per_jansky = {3.0};
    const Image image = observe(field, mono);
    const FluxCalibration found =
        starbench::fit_flux_to_catalogue(image, flux().default_parameters(), catalogue);
    REQUIRE(found.parameters);
    Image calibrated = image;
    flux().apply(calibrated, *found.parameters);
    const double zero_point =
        starbench::read_flux_scale(calibrated.metadata(), 1)->channels[0].zero_point;

    // Resampled to twice the size: the pixels hold a quarter of the light each, the surface
    // brightness of the sky stays.
    const Process& resample = *starbench::find_process("resample");
    ParameterSet twice = resample.default_parameters();
    twice.set("scale", 200.0);
    Image larger = calibrated;
    resample.apply(larger, twice);
    const auto read = starbench::read_flux_scale(larger.metadata(), 1);
    REQUIRE(read);
    CHECK(std::abs(read->pixel_scale - 1.5) < 1e-6);
    CHECK(std::abs(read->channels[0].zero_point - (zero_point + 5.0 * std::log10(2.0))) < 1e-6);
    const double before =
        starbench::surface_brightness(median(calibrated.plane(0)), zero_point, 3.0);
    const double after = starbench::surface_brightness(
        median(larger.plane(0)), read->channels[0].zero_point, read->pixel_scale);
    CHECK(std::abs(before - after) < 0.01);
}

TEST_CASE("saturated, blended and variable stars do not move the factor", "[flux_calibration]") {
    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument rgb;
    rgb.responses = ideal_rgb();
    rgb.samples_per_jansky = {6.0, 8.0, 4.0};
    // The brightest stars clip; a few stars have a neighbour as bright; some vary by half.
    rgb.clip = 0.15;
    for (std::size_t i = 40; i < 200; i += 9) {
        rgb.blended.push_back(i);
    }
    for (std::size_t i = 2; i < 300; i += 5) {
        rgb.variable.push_back(i);
    }
    rgb.variable_factor = 1.5;
    const Image image = observe(field, rgb);
    ParameterSet settings = flux().default_parameters();
    settings.set("saturation_level", 0.15);
    const FluxCalibration found = starbench::fit_flux_to_catalogue(image, settings, catalogue);
    REQUIRE_FALSE(found.refusal);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(std::abs(found.report.channels[c].zero_point -
                       true_zero_point(rgb.samples_per_jansky[c])) < 0.015);
    }
    std::size_t saturated = 0;
    std::size_t blended = 0;
    std::size_t off = 0;
    for (const starbench::FluxStar& star : found.report.stars) {
        saturated += star.left_out == "saturated" ? 1U : 0U;
        blended += star.left_out == "blended" ? 1U : 0U;
        off += star.left_out == "off the relation" ? 1U : 0U;
    }
    CHECK(saturated > 3);
    CHECK(blended > 3);
    CHECK(off > 3);
    CHECK(found.report.rejected == off);
}

TEST_CASE("the light outside the aperture is measured and added", "[flux_calibration]") {
    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument halo;
    halo.responses = {curve_response("ideal_luminance")};
    halo.samples_per_jansky = {3.0};
    halo.noise = 0.0002;
    // A tenth of the light in a halo: the aperture of two FWHMs holds about 97 % of it.
    halo.halo = 0.1;
    const Image image = observe(field, halo);
    const FluxCalibration corrected =
        starbench::fit_flux_to_catalogue(image, flux().default_parameters(), catalogue);
    REQUIRE_FALSE(corrected.refusal);
    const starbench::FluxChannel& channel = corrected.report.channels[0];
    CHECK(channel.aperture_correction > 1.015);
    CHECK(channel.aperture_stars >= 5);
    CHECK(std::abs(channel.zero_point - true_zero_point(3.0)) < 0.015);

    ParameterSet plain = flux().default_parameters();
    plain.set("aperture_correction", false);
    const FluxCalibration uncorrected = starbench::fit_flux_to_catalogue(image, plain, catalogue);
    REQUIRE_FALSE(uncorrected.refusal);
    CHECK(uncorrected.report.channels[0].aperture_correction == 1.0);
    CHECK(true_zero_point(3.0) - uncorrected.report.channels[0].zero_point > 0.02);
}

TEST_CASE("stars without a spectrum take part through their colour index", "[flux_calibration]") {
    const ColourField field = invented_sky(400, 0.5);
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument rgb;
    rgb.responses = ideal_rgb();
    rgb.samples_per_jansky = {6.0, 8.0, 4.0};
    const Image image = observe(field, rgb);
    const FluxCalibration found =
        starbench::fit_flux_to_catalogue(image, flux().default_parameters(), catalogue);
    REQUIRE_FALSE(found.refusal);
    CHECK(found.report.colour_index_used > 20);
    CHECK(found.report.spectrum_used > 20);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::abs(found.report.channels[c].zero_point -
                       true_zero_point(rgb.samples_per_jansky[c])) < 0.015);
    }
    CHECK_THAT(starbench::flux_calibration_summary(found),
               ContainsSubstring("tied through G and BP - RP"));

    ParameterSet spectra_only = flux().default_parameters();
    spectra_only.set("colour_index_stars", false);
    const FluxCalibration spectra =
        starbench::fit_flux_to_catalogue(image, spectra_only, catalogue);
    REQUIRE_FALSE(spectra.refusal);
    CHECK(spectra.report.colour_index_used == 0);
}

TEST_CASE("stars without a spectrum are left out where no star with one has their colour",
          "[flux_calibration]") {
    // Spectra for three of four stars of the middle colours only.
    ColourField field = invented_sky(400);
    std::vector<double> colours;
    for (const starbench::CatalogueSource& source : field.sky) {
        colours.push_back(source.bp - source.rp);
    }
    std::sort(colours.begin(), colours.end());
    const double bluest = colours[colours.size() / 5];
    const double reddest = colours[colours.size() * 4 / 5];
    for (std::size_t i = 0; i < field.sky.size(); ++i) {
        starbench::CatalogueSource& source = field.sky[i];
        const double colour = source.bp - source.rp;
        if (colour < bluest || colour > reddest || i % 4 == 0) {
            source.has_spectrum = false;
            field.spectra.erase(source.source_id);
        }
    }
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument rgb;
    rgb.responses = ideal_rgb();
    rgb.samples_per_jansky = {6.0, 8.0, 4.0};
    const Image image = observe(field, rgb);
    const FluxCalibration found =
        starbench::fit_flux_to_catalogue(image, flux().default_parameters(), catalogue);
    REQUIRE_FALSE(found.refusal);
    const starbench::FluxScaleReport& report = found.report;
    REQUIRE(report.relation.fitted);
    std::size_t outside = 0;
    std::size_t within = 0;
    REQUIRE(found.stars.size() == report.stars.size());
    for (std::size_t i = 0; i < report.stars.size(); ++i) {
        const starbench::FluxStar& star = report.stars[i];
        const double colour = found.stars[i].bp_rp;
        if (star.from == starbench::ExpectedColour::spectrum) {
            continue;
        }
        CAPTURE(i, colour, star.left_out);
        if (colour < report.relation.lowest || colour > report.relation.highest) {
            ++outside;
            CHECK(star.left_out == "colour outside the relation");
            CHECK(std::none_of(star.used.begin(), star.used.end(), [](bool used) { return used; }));
        } else {
            within += star.left_out.empty() ? 1U : 0U;
            CHECK(star.left_out != "colour outside the relation");
        }
    }
    CHECK(outside > 20);
    CHECK(within > 3);
    CHECK(report.colour_index_used == within);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::abs(report.channels[c].zero_point - true_zero_point(rgb.samples_per_jansky[c])) <
              0.015);
    }

    // They do not count for the fewest stars either.
    ParameterSet more = flux().default_parameters();
    more.set("fewest_stars", static_cast<std::int64_t>(report.used + report.rejected + 1));
    const FluxCalibration refused = starbench::fit_flux_to_catalogue(image, more, catalogue);
    REQUIRE(refused.refusal);
    CHECK_THAT(*refused.refusal, ContainsSubstring("could be measured"));
    CHECK_THAT(*refused.refusal, ContainsSubstring("not to be tied to the stars with one"));
}

TEST_CASE("the calibration refuses with what to do", "[flux_calibration]") {
    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument rgb;
    rgb.responses = ideal_rgb();
    rgb.samples_per_jansky = {6.0, 8.0, 4.0};
    const ParameterSet settings = flux().default_parameters();

    SECTION("without a solution") {
        Instrument unsolved = rgb;
        unsolved.solved = false;
        const FluxCalibration found =
            starbench::fit_flux_to_catalogue(observe(field, unsolved), settings, catalogue);
        REQUIRE(found.refusal);
        CHECK_THAT(*found.refusal, ContainsSubstring("no astrometric solution"));
        Image image = observe(field, unsolved);
        ExecutionContext context;
        context.catalogue = &catalogue;
        CHECK_THROWS_WITH(flux().apply(image, settings, context),
                          ContainsSubstring("Flux Calibration: The image has no astrometric"));
    }
    SECTION("a stretched image") {
        Instrument stretched = rgb;
        stretched.power = 0.5;
        const FluxCalibration found =
            starbench::fit_flux_to_catalogue(observe(field, stretched), settings, catalogue);
        REQUIRE(found.refusal);
        CHECK_THAT(*found.refusal, ContainsSubstring("the image is not linear"));
    }
    SECTION("too few stars") {
        ParameterSet many = settings;
        many.set("fewest_stars", std::int64_t{1000});
        const FluxCalibration found =
            starbench::fit_flux_to_catalogue(observe(field, rgb), many, catalogue);
        REQUIRE(found.refusal);
        CHECK_THAT(*found.refusal, ContainsSubstring("the fit needs at least 1000"));
    }
    SECTION("an uncertain factor") {
        ParameterSet strict = settings;
        strict.set("largest_factor_error", 0.1);
        const FluxCalibration found =
            starbench::fit_flux_to_catalogue(observe(field, rgb), strict, catalogue);
        REQUIRE(found.refusal);
        CHECK_THAT(*found.refusal, ContainsSubstring("is too uncertain"));
    }
    SECTION("channels the camera cannot give") {
        ParameterSet colour = settings;
        colour.set("camera", std::string("colour"));
        CHECK_THAT(flux().check_for(settings, {40, 30, 2}).value_or(""),
                   ContainsSubstring("this image has 2 channels"));
        Instrument mono = rgb;
        mono.responses = {curve_response("ideal_luminance")};
        mono.samples_per_jansky = {3.0};
        const Image one = observe(field, mono);
        CHECK_THAT(flux().check_for(colour, {one.width(), one.height(), 1}).value_or(""),
                   ContainsSubstring("A colour camera gives three channels"));
    }
    SECTION("a given scale that does not fit") {
        ParameterSet given = settings;
        given.set("measurement", std::string("given"));
        given.set("measured_scale", std::string("channel 21 0.01 550 x\npixel_scale 3"));
        CHECK_THAT(flux().check_for(given, {480, 360, 3}).value_or(""),
                   ContainsSubstring("has 1 channel, but the image has 3"));
        given.set("measured_scale", std::string("channel 21 0.01\npixel_scale 3"));
        CHECK_THAT(flux().check(given).value_or(""),
                   ContainsSubstring("Measured scale: line 1: a channel needs"));
        given.set("measured_scale", std::string("channel 21 0.01 550 x"));
        CHECK_THAT(flux().check(given).value_or(""), ContainsSubstring("'pixel_scale' is missing"));
    }
    SECTION("a background taken off warns, and the factor stays") {
        Instrument dark = rgb;
        dark.sky = 0.0;
        dark.pedestal = 0.001;
        dark.seed = 3;
        const FluxCalibration found =
            starbench::fit_flux_to_catalogue(observe(field, dark), settings, catalogue);
        CAPTURE(found.refusal.value_or(""));
        REQUIRE_FALSE(found.refusal);
        CHECK(std::any_of(found.warnings.begin(), found.warnings.end(), [](const auto& warning) {
            return warning.find("within 3 noise widths of 0") != std::string::npos;
        }));
        CHECK(std::isnan(found.report.channels[1].sky_brightness));
        CHECK(std::abs(found.report.channels[1].zero_point - true_zero_point(8.0)) < 0.01);
    }
}

TEST_CASE("The keywords of a flux calibration fit into their records and can be edited",
          "[flux_calibration]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        starbench::FluxScale scale;
        scale.channels.resize(channels);
        for (starbench::FluxChannelScale& channel : scale.channels) {
            channel.zero_point = 21.123456789012345;
            channel.zero_point_error = 0.012345678901234567;
            channel.pivot_wavelength = 612.3456789;
            channel.passband = "invented";
        }
        scale.pixel_scale = 1.2345678901234567;
        scale.catalogue = "invented";
        scale.samples_scaled = true;
        starbench::ImageMetadata metadata;
        starbench::write_flux_scale(metadata, scale);
        for (const starbench::HeaderKeyword& keyword : metadata.keywords) {
            INFO(keyword.name << " / " << keyword.comment);
            const auto back = starbench::detail::read_fits_keyword_records(
                starbench::detail::fits_keyword_records(keyword));
            REQUIRE(back.size() == 1);
            CHECK(back.front().comment == keyword.comment);
        }
        const std::string name = channels == 1 ? "PHOTZP" : "PHOTZP_G";
        const auto edits = starbench::read_header_edits("set " + name + " = 21.0");
        REQUIRE_FALSE(edits.problem);
        const auto result = starbench::apply_header_edits(metadata, edits.edits);
        INFO(result.problem.value_or(""));
        CHECK_FALSE(result.problem);
    }
}

TEST_CASE("a step that changes the scale of the samples removes the calibration and says so",
          "[flux_calibration][document]") {
    Image image(48, 32, 3);
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        image.samples()[i] = 0.05F + 0.001F * static_cast<float>(i % 97);
    }
    starbench::FluxScale scale;
    scale.channels.resize(3);
    for (starbench::FluxChannelScale& channel : scale.channels) {
        channel.zero_point = 22.0;
        channel.zero_point_error = 0.02;
        channel.pivot_wavelength = 600.0;
        channel.passband = "invented";
    }
    scale.pixel_scale = 1.5;
    scale.catalogue = "invented";
    starbench::write_flux_scale(image.metadata(), scale);

    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&cautions](std::string_view text) { cautions.emplace_back(text); };
    const Process& blur = *starbench::find_process("gaussian_blur");
    const Process& balance = *starbench::find_process("colour_balance");
    const Process& curves = *starbench::find_process("curves");

    SECTION("a process on the pixels") {
        starbench::Document document(image);
        // Blurring keeps what a sample unit stands for.
        document.apply(blur, blur.default_parameters(), context);
        CHECK(starbench::read_flux_scale(document.metadata(), 3));
        CHECK(cautions.empty());
        // A colour balance does not: the keywords go, the console is told once, and the rest
        // of the header stays.
        ParameterSet redder = balance.default_parameters();
        redder.set("red", 1.5);
        document.apply(balance, redder, context);
        CHECK_FALSE(starbench::holds_flux_scale(document.metadata()));
        REQUIRE(cautions.size() == 1);
        CHECK(cautions[0] == starbench::flux_scale_removed_message("Colour Balance"));
        CHECK_THAT(cautions[0], Catch::Matchers::ContainsSubstring("was removed"));
        // Undo brings the calibration back with the samples it holds for.
        document.undo();
        CHECK(starbench::read_flux_scale(document.metadata(), 3));
        document.redo();
        CHECK_FALSE(starbench::holds_flux_scale(document.metadata()));
        // A step on an image without a calibration says nothing.
        document.apply(balance, redder, context);
        CHECK(cautions.size() == 1);
    }

    SECTION("an adjustment layer") {
        starbench::Document document(image);
        // What the document shows runs through the layer's process from now on.
        const starbench::LayerId blurred = document.add_adjustment_layer(
            blur, blur.default_parameters(), "Blur", document.layer_count());
        CHECK(starbench::holds_flux_scale(document.metadata()));
        document.add_adjustment_layer(curves, curves.default_parameters(), "Curves",
                                      document.layer_count());
        CHECK_FALSE(starbench::holds_flux_scale(document.metadata()));
        document.undo();
        CHECK(starbench::holds_flux_scale(document.metadata()));
        // Changing the settings of a layer that keeps the scale changes nothing in the header.
        ParameterSet wider = blur.default_parameters();
        wider.set("radius", 3.0);
        document.set_adjustment_parameters(blurred, wider);
        CHECK(starbench::holds_flux_scale(document.metadata()));
    }

    SECTION("the process alone, as the command line and Python run it") {
        Image stretched = image;
        const bool held = starbench::holds_flux_scale(stretched.metadata());
        curves.apply(stretched, curves.default_parameters(), context);
        // Process::apply removes and says nothing by itself; whoever runs the step reports.
        CHECK_FALSE(starbench::holds_flux_scale(stretched.metadata()));
        CHECK(cautions.empty());
        starbench::report_flux_scale_removed(held, stretched.metadata(), "Curves", context);
        CHECK(cautions.size() == 1);
        Image blurred = image;
        blur.apply(blurred, blur.default_parameters(), context);
        CHECK(starbench::read_flux_scale(blurred.metadata(), 3));
        starbench::report_flux_scale_removed(true, blurred.metadata(), "Gaussian Blur", context);
        CHECK(cautions.size() == 1);
    }
}

TEST_CASE("an edit of the header that changes a part of the flux calibration warns",
          "[flux_calibration][document]") {
    Image image(24, 16, 3);
    starbench::FluxScale scale;
    scale.channels.resize(3);
    for (starbench::FluxChannelScale& channel : scale.channels) {
        channel.zero_point = 22.0;
        channel.zero_point_error = 0.02;
        channel.pivot_wavelength = 600.0;
        channel.passband = "invented";
    }
    scale.pixel_scale = 1.5;
    scale.catalogue = "invented";
    starbench::write_flux_scale(image.metadata(), scale);
    image.metadata().keywords.push_back({"OBJECT", std::string("Field"), "made up"});

    // The warnings of a step of Image Header with these edits, in a document.
    const Process& editor = *starbench::find_process("image_header");
    const auto warnings_of = [&](const Image& edited, const std::string& edits) {
        std::vector<std::string> cautions;
        ExecutionContext context;
        context.cautions = [&cautions](std::string_view text) { cautions.emplace_back(text); };
        starbench::Document document(edited);
        ParameterSet parameters = editor.default_parameters();
        parameters.set("edits", edits);
        document.apply(editor, parameters, context);
        // The edit is made all the same.
        CHECK(document.history_position() == 1);
        CHECK(document.metadata() != edited.metadata());
        return cautions;
    };
    // Values changed, keywords removed, renamed or added: the warning names them.
    for (const auto& [edits, names] : std::vector<std::pair<std::string, std::string>>{
             {"set PHOTZP_G = 21.0 / by hand", "(PHOTZP_G)"},
             {"remove PHOTZP_R", "(PHOTZP_R)"},
             {"remove PHOTZP_R\nset FLUXPSCL = 2.0\nset OBJECT = 'X'", "(PHOTZP_R, FLUXPSCL)"},
             {"rename PHPLAM_B to OLDPIVOT", "(PHPLAM_B)"},
             {"set BUNIT = 'Jy/arcsec**2'", "(BUNIT)"}}) {
        CAPTURE(edits);
        const std::vector<std::string> cautions = warnings_of(image, edits);
        REQUIRE(cautions.size() == 1);
        CHECK_THAT(cautions[0], ContainsSubstring("Image Header changed a part of the flux "
                                                  "calibration in the header " +
                                                  names));
    }
    // Other keywords, comments and the order say nothing about the samples; without any of its
    // keywords the image has no calibration.
    std::string all;
    for (const starbench::HeaderKeyword& keyword : image.metadata().keywords) {
        if (keyword.name != "OBJECT") {
            all += "remove " + keyword.name + "\n";
        }
    }
    for (const std::string& edits :
         {std::string("set OBJECT = 'Other'"), std::string("set PHOTZP_G / measured"),
          std::string("set PHOTZP_G = 22 / measured"), std::string("move PHOTZP_B at start"),
          std::string("set BUNIT = 'adu'"), all}) {
        CAPTURE(edits);
        CHECK(warnings_of(image, edits).empty());
    }
    // An image without a calibration.
    Image plain = image;
    starbench::remove_flux_scale(plain.metadata());
    CHECK(warnings_of(plain, "set PHOTZP = 20.0").empty());
}

TEST_CASE("the history keeps the scale and replays it without the catalogue",
          "[flux_calibration][document]") {
    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument rgb;
    rgb.responses = ideal_rgb();
    rgb.samples_per_jansky = {6.0, 8.0, 4.0};
    const Image image = observe(field, rgb);

    starbench::Document document(image);
    ExecutionContext context;
    context.catalogue = &catalogue;
    ParameterSet scaling = flux().default_parameters();
    scaling.set("sample_scale", std::string("scale"));
    document.apply(flux(), scaling, context);
    const Image after = *document.layer_at(0).pixels();
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    const ParameterSet recorded = sequence.steps[0].parameter_set(flux());
    CHECK(recorded.choice("measurement") == "given");
    CHECK_FALSE(recorded.text("measured_scale").empty());
    CHECK_FALSE(flux().needs_catalogue(recorded));

    starbench::Document other(image);
    other.replay(sequence);
    CHECK(same_samples(*other.layer_at(0).pixels(), after));
    const auto here = starbench::read_flux_scale(document.metadata(), 3);
    const auto there = starbench::read_flux_scale(other.metadata(), 3);
    REQUIRE(here);
    REQUIRE(there);
    CHECK(here->channels[2].zero_point == there->channels[2].zero_point);
    CHECK(here->samples_scaled);
}

TEST_CASE("a step that measured through an imported filter replays after it was removed",
          "[flux_calibration][document][kept_curves]") {
    const auto folder = starbench::test::fresh_directory("flux-calibration-curves");
    starbench::set_curve_folder(folder / "store");
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    const std::filesystem::path file = folder / "my_green.csv";
    {
        std::ofstream out(file);
        out << "wavelength_nm,transmission\n";
        for (int w = 340; w <= 900; w += 5) {
            const double t = std::exp(-0.5 * (w - 530.0) * (w - 530.0) / (40.0 * 40.0));
            out << w << ',' << (t < 1e-4 ? 0.0 : 0.9 * t) << '\n';
        }
    }
    starbench::CurveImportOptions options;
    options.kind = starbench::CurveKind::filter;
    const starbench::Curve curve = starbench::import_curve_file(file, options, true);

    const ColourField field = invented_sky();
    const MemoryCatalogue catalogue = catalogue_of(field);
    Instrument mono;
    mono.responses = {[curve](double w) { return curve.value_at(w); }};
    mono.samples_per_jansky = {5.0};
    const Image image = observe(field, mono);
    ParameterSet settings = flux().default_parameters();
    settings.set("camera", std::string("mono"));
    settings.set("filter", std::string("my_green"));
    starbench::Document document(image);
    ExecutionContext context;
    context.catalogue = &catalogue;
    document.apply(flux(), settings, context);
    const auto measured = starbench::read_flux_scale(document.metadata(), 1);
    REQUIRE(measured);
    CHECK(std::abs(measured->channels[0].zero_point - true_zero_point(5.0)) < 0.01);
    CHECK(measured->channels[0].passband == "my_green");
    const starbench::ProcessSequence sequence = document.process_sequence();

    REQUIRE(starbench::remove_imported_curve("my_green"));
    CHECK_THAT(flux().check(settings).value_or(""), ContainsSubstring("my_green"));
    starbench::Document other(image);
    other.replay(sequence);
    const auto replayed = starbench::read_flux_scale(other.metadata(), 1);
    REQUIRE(replayed);
    CHECK(replayed->channels[0].zero_point == measured->channels[0].zero_point);
}
