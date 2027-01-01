// SPDX-License-Identifier: GPL-3.0-or-later

// The PSF signal of frames (starbench/psf_signal.h) and the integration weights made from it.

#include "star_field_support.h"
#include "star_psf_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/psf_signal.h>
#include <starbench/registration.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::IntegrationOptions;
using starbench::IntegrationWeighting;
using starbench::NoiseSource;
using starbench::PsfSignal;
using starbench::test::FieldStar;
using starbench::test::FrameSettings;

namespace {

using Paths = std::vector<std::filesystem::path>;

constexpr std::size_t side = 384;

/// The stars of every frame.
const std::vector<FieldStar>& stars() {
    static const std::vector<FieldStar> field =
        starbench::test::star_field(side, side, 260, 11, 0.0, 0.4, 12.0);
    return field;
}

/// How a frame differs from the best one.
struct Conditions {
    /// The share of the stars' light that reaches the sensor.
    double transparency = 1.0;
    double fwhm = 3.0;
    double noise = 0.002;
    double sky = 0.1;
    unsigned seed = 1;
};

Image frame(const Conditions& conditions) {
    std::vector<FieldStar> dimmed = stars();
    for (FieldStar& star : dimmed) {
        star.flux *= conditions.transparency;
    }
    FrameSettings settings;
    settings.width = side;
    settings.height = side;
    settings.fwhm = conditions.fwhm;
    settings.noise = conditions.noise;
    settings.sky = conditions.sky;
    settings.seed = conditions.seed;
    return starbench::test::render_frame(dimmed, settings);
}

/// The PSF signal weight of channel 0 with the frame's noise.
double weight(const Image& image, const Conditions& conditions) {
    const PsfSignal signal = starbench::measure_psf_signal(image);
    return starbench::psf_signal_weight(signal.channels.at(0), conditions.noise);
}

/// Sets the keyword PSFSGTYP of the image to profile, or removes it where profile is empty.
void set_profile(Image& image, const std::string& profile) {
    auto& keywords = image.metadata().keywords;
    keywords.erase(std::remove_if(keywords.begin(), keywords.end(),
                                  [](const auto& keyword) { return keyword.name == "PSFSGTYP"; }),
                   keywords.end());
    if (!profile.empty()) {
        keywords.push_back({"PSFSGTYP", profile, ""});
    }
}

Paths save_all(const std::filesystem::path& directory, const std::vector<Image>& images) {
    std::filesystem::create_directories(directory);
    Paths paths;
    for (std::size_t k = 0; k < images.size(); ++k) {
        paths.push_back(directory / ("frame_" + std::to_string(k) + ".fits"));
        starbench::save_image(images[k], paths.back());
    }
    return paths;
}

} // namespace

TEST_CASE("The PSF signal measures the stars' light, its concentration and the background",
          "[psf_signal]") {
    const Conditions best;
    const PsfSignal signal = starbench::measure_psf_signal(frame(best));
    REQUIRE(signal.channels.size() == 1);
    const starbench::PsfSignalChannel& channel = signal.channels[0];
    CHECK(channel.stars > 150);
    // Most of the light of the stars measured lies inside the ellipse at a tenth of the maximum
    // (90 % of a Gaussian, 82 % of a Moffat profile of exponent 4), so the sum is close to the true
    // fluxes of those stars.
    double brightest = 0.0;
    for (const FieldStar& star : stars()) {
        brightest += star.flux;
    }
    CHECK(channel.flux > 0.75 * brightest);
    CHECK(channel.flux < 1.05 * brightest);
    // M*: the median distance below the background of Gaussian noise is 0.674 sigma; N* the
    // noise.
    CHECK_THAT(channel.background, WithinRel(0.6745 * best.noise, 0.1));
    CHECK_THAT(channel.background_noise, WithinRel(best.noise, 0.1));
    CHECK(starbench::psf_signal_weight(channel, best.noise) > 0.0);
    CHECK(starbench::psf_snr(channel, best.noise) > 0.0);
    CHECK(starbench::psf_signal_weight(channel, 0.0) == 0.0);
    CHECK(starbench::psf_signal_weight({}, best.noise) == 0.0);

    CHECK_THROWS_AS(starbench::measure_psf_signal(frame(best), {.most_stars = 0}),
                    starbench::ParameterError);
    CHECK_THROWS_AS(starbench::measure_psf_signal(frame(best), {.saturation_level = 0.0}),
                    starbench::ParameterError);
    CHECK_THROWS_AS(starbench::measure_psf_signal(frame(best), {.growth = 5.0}),
                    starbench::ParameterError);

    SECTION("a frame without stars has none") {
        Conditions starless = best;
        starless.transparency = 0.0;
        const PsfSignal none = starbench::measure_psf_signal(frame(starless));
        CHECK(none.channels[0].stars == 0);
        CHECK(none.channels[0].flux == 0.0);
        CHECK(starbench::psf_signal_weight(none.channels[0], best.noise) == 0.0);
    }
}

TEST_CASE("PSF signal weights order frames by transparency, seeing and noise", "[psf_signal]") {
    // w = c1 (sum f)(sum f / A) / (c2 sigma_n M*): half the light quarters it, stars 1.5 times
    // as wide divide it by 1.5^2, twice the noise (and so twice M*) quarters it. Faint stars
    // that sink into the noise take a little more; the tolerances hold that.
    const Conditions best;
    const double reference = weight(frame(best), best);
    Conditions hazy = best;
    hazy.transparency = 0.5;
    Conditions soft = best;
    soft.fwhm = 4.5;
    Conditions noisy = best;
    noisy.noise = 0.004;
    const double hazy_ratio = weight(frame(hazy), hazy) / reference;
    const double soft_ratio = weight(frame(soft), soft) / reference;
    const double noisy_ratio = weight(frame(noisy), noisy) / reference;
    CAPTURE(hazy_ratio, soft_ratio, noisy_ratio);
    CHECK_THAT(hazy_ratio, WithinRel(0.25, 0.15));
    CHECK_THAT(soft_ratio, WithinRel(1.0 / (1.5 * 1.5), 0.15));
    CHECK_THAT(noisy_ratio, WithinRel(0.25, 0.15));
    // The same conditions with other noise weigh the same within a few percent.
    Conditions again = best;
    again.seed = 2;
    CHECK_THAT(weight(frame(again), again) / reference, WithinRel(1.0, 0.05));
}

TEST_CASE("The PSF signal weights of one scene agree from one noise pattern to the next",
          "[psf_signal]") {
    // Six noise patterns of one field of Moffat stars (beta 4.9) at the faint end, as through
    // haze. With the exponent fitted per star, in pattern 5 the fit of a faint star near bright
    // ones ran wide at a low exponent (FWHM 35 pixels, beta 2), took in their light and gave
    // that frame 2.4 times the PSF signal weight of the others and 5.5 times their PSF signal
    // to noise ratio. With the exponent fixed at 4 the frames agree within 5 and 8 %.
    constexpr std::size_t size = 768;
    constexpr double noise = 0.002;
    const std::vector<FieldStar> field =
        starbench::test::star_field(size, size, 800, 198, 0.0, 0.02, 5.0);
    std::vector<double> weights;
    std::vector<double> ratios;
    for (unsigned seed = 1; seed <= 6; ++seed) {
        starbench::test::ProfileFieldSettings settings;
        settings.width = size;
        settings.height = size;
        settings.moffat = true;
        settings.beta = 4.9;
        settings.noise = noise;
        settings.seed = seed;
        settings.profile = [](double, double) { return starbench::test::ProfileAt{4.75}; };
        const PsfSignal signal =
            starbench::measure_psf_signal(starbench::test::render_profile_field(field, settings));
        CHECK(signal.profile == starbench::psf_signal_profile);
        weights.push_back(starbench::psf_signal_weight(signal.channels.at(0), noise));
        ratios.push_back(starbench::psf_snr(signal.channels.at(0), noise));
    }
    // The weight of each frame against the highest, as integration relates them.
    for (const std::vector<double>* values : {&weights, &ratios}) {
        CAPTURE(*values);
        const double highest = *std::max_element(values->begin(), values->end());
        REQUIRE(highest > 0.0);
        for (const double value : *values) {
            CHECK(value / highest > 1.0 / 1.15);
        }
    }
}

TEST_CASE("The PSF signal weights agree beside bright pairs and on a sloping sky", "[psf_signal]") {
    // Noise patterns of two fields of faint Moffat stars (beta 4.9): one with a faint star beside
    // the wings of a bright pair that the detection does not take as stars, one on a sky that
    // rises by half across the frame. A star fit that ran out to the widest profile allowed with
    // its background below the sky summed the sky over its wide ellipse: it gave pattern 5 of the
    // first field 2.3 times the PSF signal of the others, and each pattern of the second 1.6 to
    // 8 times its own. Such fits fail now (star_measurement.cpp), and the weights agree.
    struct Field {
        unsigned scene;
        double fwhm;
        double noise;
        double sky;
        double rise;
        unsigned patterns;
    };
    for (const Field& field :
         {Field{35, 4.75, 0.002, 0.1, 0.0, 6}, Field{102, 4.0, 0.005, 0.5, 0.25, 4}}) {
        constexpr std::size_t size = 768;
        const std::vector<FieldStar> stars =
            starbench::test::star_field(size, size, 800, field.scene, 0.0, 0.02, 5.0);
        std::vector<double> weights;
        std::vector<double> ratios;
        for (unsigned seed = 1; seed <= field.patterns; ++seed) {
            starbench::test::ProfileFieldSettings settings;
            settings.width = size;
            settings.height = size;
            settings.moffat = true;
            settings.beta = 4.9;
            settings.noise = field.noise;
            settings.sky = field.sky;
            settings.seed = seed;
            const double fwhm = field.fwhm;
            settings.profile = [fwhm](double, double) { return starbench::test::ProfileAt{fwhm}; };
            Image image = starbench::test::render_profile_field(stars, settings);
            starbench::test::add_sky_slope(image, field.rise);
            const PsfSignal signal = starbench::measure_psf_signal(image);
            weights.push_back(starbench::psf_signal_weight(signal.channels.at(0), field.noise));
            ratios.push_back(starbench::psf_snr(signal.channels.at(0), field.noise));
        }
        CAPTURE(field.scene, weights, ratios);
        const double highest_weight = *std::max_element(weights.begin(), weights.end());
        const double highest_ratio = *std::max_element(ratios.begin(), ratios.end());
        REQUIRE(highest_weight > 0.0);
        for (std::size_t k = 0; k < weights.size(); ++k) {
            CHECK(weights[k] / highest_weight > 1.0 / 1.15);
            CHECK(ratios[k] / highest_ratio > 1.0 / 1.3);
        }
    }
}

TEST_CASE("The lights of an aircraft do not raise the PSF signal weight", "[psf_signal]") {
    // Flashes along a straight path, each like a bright star: they are in one frame of a night
    // only. Counted as stars they give it 1.7 to 7 times its weight.
    const Conditions conditions;
    const double plain = weight(frame(conditions), conditions);
    const auto with_flashes = [&](double flux, double blink) {
        std::vector<FieldStar> field = stars();
        for (double x = 8.0; x < static_cast<double>(side) - 8.0; x += blink) {
            field.push_back({x, 40.0 + 0.7 * x, flux});
        }
        FrameSettings settings;
        settings.width = side;
        settings.height = side;
        settings.fwhm = conditions.fwhm;
        settings.noise = conditions.noise;
        settings.sky = conditions.sky;
        settings.seed = conditions.seed;
        return weight(starbench::test::render_frame(field, settings), conditions);
    };
    for (const double flux : {6.0, 20.0}) {
        for (const double blink : {12.0, 20.0}) {
            CAPTURE(flux, blink, plain);
            // The field stars near the path do not count either, so a little less is right.
            CHECK_THAT(with_flashes(flux, blink), WithinRel(plain, 0.15));
        }
    }
}

TEST_CASE("The PSF signal is the same with any number of threads", "[psf_signal]") {
    const Image image = frame({});
    ExecutionContext one;
    one.thread_limit = 1;
    const PsfSignal single = starbench::measure_psf_signal(image, {}, one);
    const PsfSignal many = starbench::measure_psf_signal(image);
    REQUIRE(single.channels.size() == many.channels.size());
    CHECK(single.channels[0].flux == many.channels[0].flux);
    CHECK(single.channels[0].mean_flux == many.channels[0].mean_flux);
    CHECK(single.channels[0].background == many.channels[0].background);
    CHECK(single.channels[0].background_noise == many.channels[0].background_noise);
    CHECK(single.channels[0].stars == many.channels[0].stars);
}

TEST_CASE("The PSF signal of a frame at the end of the number range has no NaN", "[psf_signal]") {
    // Cells of the largest number among cells without enough samples for a median: the background
    // between them rises above the largest number, and lies infinitely far above most of the
    // samples below it.
    constexpr float largest = std::numeric_limits<float>::max();
    Image image(256, 256, 1);
    for (std::size_t y = 0; y < 256; ++y) {
        for (std::size_t x = 0; x < 256; ++x) {
            float value = std::numeric_limits<float>::quiet_NaN();
            if (x < 128) {
                value = -largest;
            } else if ((x / 32) % 2 == 0 && (y / 32) % 2 == 0) {
                value = largest;
            } else if (x >= 224 && (x + 3 * y) % 5 < 2) {
                value = 1.0F;
            }
            image.at(x, y) = value;
        }
    }
    const PsfSignal signal = starbench::measure_psf_signal(image);
    const auto& channel = signal.channels.at(0);
    CAPTURE(channel.background, channel.background_noise);
    REQUIRE(std::isinf(channel.background));
    CHECK_FALSE(std::isnan(channel.background_noise));
    CHECK(starbench::psf_signal_weight(channel, 0.01) == 0.0);
}

TEST_CASE("The PSF signal goes into header keywords and back", "[psf_signal]") {
    PsfSignal signal;
    signal.channels.resize(3);
    for (std::size_t c = 0; c < 3; ++c) {
        signal.channels[c] = {.flux = 1.5 + static_cast<double>(c),
                              .mean_flux = 0.25,
                              .background = 0.001,
                              .background_noise = 0.0015,
                              .stars = 40 + c};
    }
    starbench::ImageMetadata metadata;
    metadata.keywords = starbench::psf_signal_keywords(signal);
    CHECK(metadata.keywords.size() == 16);
    for (const starbench::HeaderKeyword& keyword : metadata.keywords) {
        CHECK(starbench::is_psf_signal_keyword(keyword.name));
    }
    // PSFSGTYP names the profile measure_psf_signal fits: Moffat of exponent 4.
    CHECK(starbench::psf_signal_profile == "Moffat4");
    CHECK(starbench::measure_psf_signal(frame({})).profile == "Moffat4");
    CHECK(metadata.keywords.back().name == "PSFSGTYP");
    CHECK(metadata.keywords.back().value == starbench::HeaderValue{std::string("Moffat4")});
    CHECK_FALSE(starbench::is_psf_signal_keyword("PSFFLX"));
    CHECK_FALSE(starbench::is_psf_signal_keyword("NOISE00"));
    const auto read = starbench::read_psf_signal(metadata, 3);
    REQUIRE(read);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(read->channels[c].flux == signal.channels[c].flux);
        CHECK(read->channels[c].mean_flux == signal.channels[c].mean_flux);
        CHECK(read->channels[c].background == signal.channels[c].background);
        CHECK(read->channels[c].background_noise == signal.channels[c].background_noise);
        CHECK(read->channels[c].stars == signal.channels[c].stars);
    }
    CHECK(read->profile == "Moffat4");
    // A channel without its keywords: nothing.
    CHECK_FALSE(starbench::read_psf_signal(metadata, 4));

    // The profile as the header names it, empty where it names none; an empty profile is not
    // written.
    metadata.keywords.back().value = std::string("Moffat ");
    CHECK(starbench::read_psf_signal(metadata, 3)->profile == "Moffat");
    metadata.keywords.pop_back();
    const auto unnamed = starbench::read_psf_signal(metadata, 3);
    REQUIRE(unnamed);
    CHECK(unnamed->profile.empty());
    CHECK(starbench::psf_signal_keywords(*unnamed).size() == 15);
}

TEST_CASE("Integration weighs a cloudy frame down by its PSF signal", "[psf_signal][integration]") {
    // Five frames, one through thin cloud: a third of the stars' light, the same sky and noise.
    // The noise weights see no difference; the PSF signal weight of the cloudy frame is about a
    // ninth of the others'.
    const auto directory = starbench::test::fresh_directory("psf_signal_cloud");
    std::vector<Image> images;
    for (unsigned k = 0; k < 5; ++k) {
        Conditions conditions;
        conditions.seed = 20 + k;
        conditions.transparency = k == 3 ? 1.0 / 3.0 : 1.0;
        images.push_back(frame(conditions));
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options;
    options.weighting = IntegrationWeighting::noise;
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&](std::string_view text) { cautions.emplace_back(text); };
    const starbench::Integration by_noise = starbench::integrate_frames(paths, options, context);
    CHECK_THAT(by_noise.report.frames[3].weight[0], WithinRel(1.0, 0.05));
    // Without the weights needing it, the PSF signal is not measured.
    CHECK(by_noise.report.frames[3].psf_signal_source == NoiseSource::none);
    CHECK(by_noise.report.frames[3].psf_signal_weight.empty());

    options.weighting = IntegrationWeighting::psf_signal;
    cautions.clear();
    // The progress comes on the calling thread only and never goes back, also while the PSF
    // signal of several frames is measured at once.
    const auto caller = std::this_thread::get_id();
    std::atomic<int> elsewhere{0};
    std::atomic<int> backwards{0};
    std::atomic<double> last{0.0};
    context.progress = [&](double fraction) {
        if (std::this_thread::get_id() != caller) {
            ++elsewhere;
        }
        if (fraction < last.exchange(fraction)) {
            ++backwards;
        }
    };
    const starbench::Integration by_signal = starbench::integrate_frames(paths, options, context);
    context.progress = {};
    CHECK(elsewhere == 0);
    CHECK(backwards == 0);
    const auto& frames = by_signal.report.frames;
    CHECK(frames[3].psf_signal_source == NoiseSource::measured);
    CHECK_THAT(frames[3].weight[0], WithinRel(1.0 / 9.0, 0.2));
    for (const std::size_t k : {0U, 1U, 2U, 4U}) {
        CHECK_THAT(frames[k].weight[0], WithinRel(1.0, 0.1));
        CHECK(frames[k].psf_signal_weight.size() == 1);
        CHECK(frames[k].psf_snr.size() == 1);
    }
    REQUIRE(cautions.size() == 2);
    CHECK_THAT(cautions[1], ContainsSubstring("no PSF signal in their headers (PSFFLX00"));
    CHECK_THAT(cautions[0], ContainsSubstring("the PSF signal weights and the noise"));

    SECTION("the PSF signal to noise ratio by the light squared") {
        options.weighting = IntegrationWeighting::psf_snr;
        const starbench::Integration by_snr = starbench::integrate_frames(paths, options);
        CHECK_THAT(by_snr.report.frames[3].weight[0], WithinRel(1.0 / 9.0, 0.2));
    }

    SECTION("keywords are read instead of measuring") {
        // Each frame with its PSF signal and noise in its header, as calibration writes them.
        std::vector<Image> marked = images;
        for (std::size_t k = 0; k < marked.size(); ++k) {
            const PsfSignal signal = starbench::measure_psf_signal(marked[k]);
            marked[k].metadata().keywords = starbench::psf_signal_keywords(signal);
            marked[k].metadata().keywords.push_back(
                {"NOISE00", by_signal.report.frames[k].noise[0], ""});
        }
        const Paths marked_paths = save_all(directory / "marked", marked);
        cautions.clear();
        const starbench::Integration read =
            starbench::integrate_frames(marked_paths, options, context);
        CHECK(cautions.empty());
        for (std::size_t k = 0; k < 5; ++k) {
            CHECK(read.report.frames[k].psf_signal_source == NoiseSource::keyword);
            CHECK_THAT(read.report.frames[k].weight[0],
                       WithinRel(by_signal.report.frames[k].weight[0], 1e-9));
        }
    }

    SECTION("PSF signals of another profile are measured anew where the profiles differ") {
        // The keywords as calibration writes them; frame 1 then names the profile with the
        // exponent fitted per star, frame 2 none.
        std::vector<Image> marked = images;
        for (std::size_t k = 0; k < marked.size(); ++k) {
            const PsfSignal signal = starbench::measure_psf_signal(marked[k]);
            marked[k].metadata().keywords = starbench::psf_signal_keywords(signal);
            marked[k].metadata().keywords.push_back(
                {"NOISE00", by_signal.report.frames[k].noise[0], ""});
        }
        set_profile(marked[1], "Moffat");
        set_profile(marked[2], "");
        // What the two headers hold differs from what is measured: only values measured anew
        // give the weights of the run that measured every frame.
        for (const std::size_t k : {std::size_t{1}, std::size_t{2}}) {
            for (auto& keyword : marked[k].metadata().keywords) {
                if (keyword.name == "PSFFLX00" || keyword.name == "PSFMFL00") {
                    keyword.value = 3.0 * std::get<double>(keyword.value);
                }
            }
        }
        {
            // A file format that keeps the spelling of names may hold the profile's in small
            // letters: it is found as the numbers are.
            starbench::ImageMetadata small = marked[1].metadata();
            for (auto& keyword : small.keywords) {
                if (keyword.name == "PSFSGTYP") {
                    keyword.name = "psfsgtyp";
                }
            }
            const auto read = starbench::read_psf_signal(small, 1);
            REQUIRE(read.has_value());
            CHECK(read->profile == "Moffat");
            CHECK(starbench::is_psf_signal_keyword("psfsgtyp"));
            CHECK(starbench::is_psf_signal_keyword("psfflx00"));
        }
        cautions.clear();
        const starbench::Integration mixed =
            starbench::integrate_frames(save_all(directory / "mixed", marked), options, context);
        for (std::size_t k = 0; k < 5; ++k) {
            CAPTURE(k);
            CHECK(mixed.report.frames[k].psf_signal_source ==
                  (k == 1 || k == 2 ? NoiseSource::measured : NoiseSource::keyword));
            CHECK(mixed.report.frames[k].psf_signal.profile == "Moffat4");
            CHECK_THAT(mixed.report.frames[k].weight[0],
                       WithinRel(by_signal.report.frames[k].weight[0], 1e-9));
        }
        REQUIRE(cautions.size() == 1);
        CHECK_THAT(cautions[0], ContainsSubstring("2 of the 5 frames have a PSF signal of another "
                                                  "profile in their headers (PSFSGTYP not "
                                                  "Moffat4)"));

        // A frame without the keywords is measured with Moffat4, so frame 1's is set aside too.
        marked[2].metadata().keywords = {{"NOISE00", by_signal.report.frames[2].noise[0], ""}};
        cautions.clear();
        const starbench::Integration missing =
            starbench::integrate_frames(save_all(directory / "missing", marked), options, context);
        CHECK(missing.report.frames[1].psf_signal_source == NoiseSource::measured);
        CHECK(missing.report.frames[2].psf_signal_source == NoiseSource::measured);
        REQUIRE(cautions.size() == 1);
        CHECK_THAT(cautions[0], ContainsSubstring("1 of the 5 frames have no PSF signal in their "
                                                  "headers (PSFFLX00, ...) and 1 has a PSF "
                                                  "signal of another profile in its header"));

        // Frames that all name one other profile keep theirs: their weights are of one method.
        for (Image& image : marked) {
            image.metadata().keywords =
                starbench::psf_signal_keywords(starbench::measure_psf_signal(image));
            set_profile(image, "Moffat");
        }
        for (std::size_t k = 0; k < marked.size(); ++k) {
            marked[k].metadata().keywords.push_back(
                {"NOISE00", by_signal.report.frames[k].noise[0], ""});
        }
        cautions.clear();
        const starbench::Integration older =
            starbench::integrate_frames(save_all(directory / "older", marked), options, context);
        // The values stay, with the advice to calibrate again for the present profile.
        REQUIRE(cautions.size() == 1);
        CHECK_THAT(cautions[0], ContainsSubstring("measured with an earlier profile (PSFSGTYP "
                                                  "not Moffat4)"));
        CHECK_THAT(cautions[0], ContainsSubstring("Calibrating mono frames again"));
        for (std::size_t k = 0; k < 5; ++k) {
            CHECK(older.report.frames[k].psf_signal_source == NoiseSource::keyword);
            CHECK(older.report.frames[k].psf_signal.profile == "Moffat");
        }

        // One of them without the keywords is measured with Moffat4, which the others do not
        // name: all five are measured.
        marked[2].metadata().keywords = {{"NOISE00", by_signal.report.frames[2].noise[0], ""}};
        const starbench::Integration one_missing = starbench::integrate_frames(
            save_all(directory / "one_missing", marked), options, context);
        for (std::size_t k = 0; k < 5; ++k) {
            CAPTURE(k);
            CHECK(one_missing.report.frames[k].psf_signal_source == NoiseSource::measured);
            CHECK(one_missing.report.frames[k].psf_signal.profile == "Moffat4");
        }
    }

    SECTION("a frame without stars is left out; frames without any are an error") {
        Conditions starless;
        starless.transparency = 0.0;
        std::vector<Image> with_empty = images;
        with_empty.push_back(frame(starless));
        const Paths more = save_all(directory / "empty", with_empty);
        const starbench::Integration result = starbench::integrate_frames(more, options);
        CHECK_FALSE(result.report.frames[5].included);
        CHECK(result.report.included == 5);
        const Paths none =
            save_all(directory / "none", {frame(starless), frame(starless), frame(starless)});
        CHECK_THROWS_WITH(starbench::integrate_frames(none, options),
                          ContainsSubstring("no frame has a PSF signal"));
    }
}

TEST_CASE("Calibration writes the PSF signal of mono frames", "[psf_signal][calibration]") {
    const auto directory = starbench::test::fresh_directory("psf_signal_calibration");
    Image light = frame({});
    light.metadata().keywords.push_back({"PSFFLX00", 99.0, "stale"});
    const std::filesystem::path path = directory / "light.fits";
    starbench::save_image(light, path);
    const starbench::CalibrationOptions options;
    starbench::CalibrationOutput output;
    output.directory = directory / "out";
    const std::vector<std::filesystem::path> lights{path};
    const starbench::CalibrationReport report =
        starbench::calibrate_frames(lights, options, output);
    REQUIRE(report.frames.size() == 1);
    const Image calibrated = starbench::load_image(report.frames[0].output);
    const auto read = starbench::read_psf_signal(calibrated.metadata(), 1);
    REQUIRE(read);
    CHECK(read->channels[0].flux != 99.0);
    CHECK(read->channels[0].stars > 150);
}

TEST_CASE("integration reads monochrome measurements into the correct rows", "[integration][psf]") {
    const auto directory = starbench::test::fresh_directory("integration_mono_rows");
    std::vector<Image> mono;
    std::vector<Image> rgb;
    // The last PSF block is short, and the sky and stars differ from row to row.
    for (unsigned k = 0; k < 4; ++k) {
        const auto source = frame(Conditions{.seed = 23 + k});
        Image cropped(side - 3, side - 5, 1);
        Image repeated(cropped.width(), cropped.height(), 3);
        for (std::size_t y = 0; y < cropped.height(); ++y) {
            std::copy_n(source.plane(0).data() + y * side, cropped.width(),
                        cropped.plane(0).data() + y * cropped.width());
        }
        for (std::size_t c = 0; c < 3; ++c) {
            std::copy(cropped.samples().begin(), cropped.samples().end(),
                      repeated.plane(c).begin());
        }
        mono.push_back(std::move(cropped));
        rgb.push_back(std::move(repeated));
    }
    IntegrationOptions options;
    options.weighting = IntegrationWeighting::psf_signal;
    const auto one = starbench::integrate_frames(save_all(directory / "mono", mono), options);
    const auto three = starbench::integrate_frames(save_all(directory / "rgb", rgb), options);
    for (std::size_t i = 0; i < mono.size(); ++i) {
        const auto& a = one.report.frames.at(i);
        const auto& b = three.report.frames.at(i);
        REQUIRE(a.psf_signal_source == NoiseSource::measured);
        CHECK(a.psf_signal.channels.at(0).flux == b.psf_signal.channels.at(0).flux);
        CHECK(a.noise.at(0) == b.noise.at(0));
        CHECK(a.location.at(0) == b.location.at(0));
        CHECK(a.scale.at(0) == b.scale.at(0));
    }
    CHECK(std::equal(one.image.samples().begin(), one.image.samples().end(),
                     three.image.plane(0).begin()));
}
