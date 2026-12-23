// SPDX-License-Identifier: GPL-3.0-or-later

// Continuum Subtraction (starbench/continuum.h) on synthetic fields with known truth:
// the stars of a broadband field appear in the narrowband image at a known scale (or as a known
// blend of several broadband images), on a nebula that only the narrowband image shows. The scale
// and the weights come back within their errors, outliers and refusals are recognised, the
// settled weights give the same result again, the result with and without stars is what the
// documentation says, star removal by the bridges runs through the fake tool, and the result does
// not depend on the number of threads.

#include "external_test_support.h"
#include "star_field_support.h"
#include "statistics_range.h"
#include "test_support.h"

#include <starbench/continuum.h>
#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/spectral_curves.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace {

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::ContinuumReference;
using starbench::ContinuumReport;
using starbench::ContinuumStarFate;
using starbench::ContinuumSubtraction;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::test::FieldStar;
using starbench::test::FrameSettings;

const Process& continuum() {
    return *starbench::find_process(starbench::continuum_subtraction_identifier);
}

constexpr std::size_t width = 512;
constexpr std::size_t height = 384;

/// The nebula only the narrowband image shows: a broad Gaussian glow.
double nebula(double x, double y, std::size_t w = width, std::size_t h = height) {
    const double dx = x - 0.4 * static_cast<double>(w);
    const double dy = y - 0.5 * static_cast<double>(h);
    return 0.03 * std::exp(-(dx * dx + dy * dy) / (2.0 * 90.0 * 90.0));
}

/// A field of stars with fluxes 1 to 8 (peaks up to about 0.8 at a FWHM of 3 pixels).
std::vector<FieldStar> stars_of(std::size_t count, unsigned seed, std::size_t w = width,
                                std::size_t h = height) {
    return starbench::test::star_field(w, h, count, seed, 0.0, 1.0, 8.0);
}

FrameSettings settings_of(double sky, unsigned seed, double fwhm = 3.0, std::size_t w = width,
                          std::size_t h = height) {
    FrameSettings settings;
    settings.width = w;
    settings.height = h;
    settings.fwhm = fwhm;
    settings.sky = sky;
    settings.noise = 0.0005;
    settings.seed = seed;
    return settings;
}

/// The stars with their fluxes multiplied by the factors.
std::vector<FieldStar> scaled(std::vector<FieldStar> stars, const std::vector<double>& factors) {
    for (std::size_t i = 0; i < stars.size(); ++i) {
        stars[i].flux *= factors[i % factors.size()];
    }
    return stars;
}

/// The narrowband image: the stars as given, the sky and the nebula.
Image narrowband_of(const std::vector<FieldStar>& stars, FrameSettings settings,
                    bool with_nebula = true) {
    Image image = starbench::test::render_frame(stars, settings);
    if (with_nebula) {
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                image.at(x, y, 0) += static_cast<float>(nebula(static_cast<double>(x) + 0.5,
                                                               static_cast<double>(y) + 0.5,
                                                               image.width(), image.height()));
            }
        }
    }
    return image;
}

/// A context that reads the images of the map.
ExecutionContext with_images(const std::map<std::string, Image>& images) {
    ExecutionContext context;
    context.images = [&images](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = images.find(std::string(name));
        if (found == images.end()) {
            throw ProcessError("no image " + std::string(name));
        }
        return std::make_shared<const Image>(found->second);
    };
    return context;
}

ParameterSet subtract_with(const std::string& name) {
    ParameterSet parameters = continuum().default_parameters();
    parameters.set("continuum", name);
    return parameters;
}

bool identical(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::equal(a.samples().begin(), a.samples().end(), b.samples().begin(),
                      [](float x, float y) { return x == y || (std::isnan(x) && std::isnan(y)); });
}

/// The root mean square of result - truth over the pixels within the margin of the border.
double rms_difference(const Image& result, const std::function<double(double, double)>& truth,
                      std::size_t margin = 8) {
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t y = margin; y + margin < result.height(); ++y) {
        for (std::size_t x = margin; x + margin < result.width(); ++x) {
            const double difference =
                static_cast<double>(result.at(x, y, 0)) -
                truth(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            sum += difference * difference;
            ++count;
        }
    }
    return std::sqrt(sum / static_cast<double>(count));
}

/// The largest |result - truth| within radius pixels of the stars of the field.
double worst_at_stars(const Image& result, const std::vector<FieldStar>& stars,
                      const std::function<double(double, double)>& truth, double radius = 4.0) {
    double worst = 0.0;
    for (const FieldStar& star : stars) {
        for (double dy = -radius; dy <= radius; dy += 1.0) {
            for (double dx = -radius; dx <= radius; dx += 1.0) {
                const auto x = static_cast<std::ptrdiff_t>(std::floor(star.x + dx));
                const auto y = static_cast<std::ptrdiff_t>(std::floor(star.y + dy));
                if (x < 8 || y < 8 || x >= static_cast<std::ptrdiff_t>(result.width()) - 8 ||
                    y >= static_cast<std::ptrdiff_t>(result.height()) - 8) {
                    continue;
                }
                const double difference =
                    static_cast<double>(
                        result.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), 0)) -
                    truth(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
                worst = std::max(worst, std::abs(difference));
            }
        }
    }
    return worst;
}

/// Collects what a run reports.
struct Reports {
    std::vector<std::string> messages;
    std::vector<std::string> cautions;
    std::shared_ptr<const ContinuumSubtraction> findings;

    void attach(ExecutionContext& context) {
        context.messages = [this](std::string_view text) { messages.emplace_back(text); };
        context.cautions = [this](std::string_view text) { cautions.emplace_back(text); };
        context.findings = [this](const std::any& found) {
            if (const auto* result =
                    std::any_cast<std::shared_ptr<const ContinuumSubtraction>>(&found)) {
                findings = *result;
            }
        };
    }

    [[nodiscard]] bool said(const std::string& part) const {
        return std::any_of(messages.begin(), messages.end(),
                           [&](const std::string& text) { return text.find(part) != text.npos; });
    }
    [[nodiscard]] bool cautioned(const std::string& part) const {
        return std::any_of(cautions.begin(), cautions.end(),
                           [&](const std::string& text) { return text.find(part) != text.npos; });
    }
};

} // namespace

TEST_CASE("continuum_subtraction is declared as a process that reads continuum images",
          "[continuum_subtraction]") {
    const auto& declaration = continuum().declaration();
    CHECK(declaration.label == "Continuum Subtraction");
    CHECK(declaration.uses_images);
    CHECK(declaration.settles_images);
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    CHECK_FALSE(declaration.pointwise);
    // Without a continuum image named it reads none, and refuses for want of one.
    const ParameterSet defaults = continuum().default_parameters();
    CHECK_FALSE(continuum().needs_images(defaults));
    CHECK_THAT(continuum().check_for(defaults, {64, 64, 1}).value_or(""),
               ContainsSubstring("choose the continuum image"));
    // The names it reads: the continuum images, then the starless ones where they are given.
    ParameterSet parameters = subtract_with("R");
    parameters.set("third_continuum", std::string("B"));
    parameters.set("starless_narrowband", std::string("Ha starless"));
    CHECK(continuum().images_read(parameters) == std::vector<std::string>{"R", "B"});
    parameters.set("star_removal", std::string("given"));
    parameters.set("starless_continuum", std::string("R starless"));
    CHECK_THAT(continuum().check_for(parameters, {64, 64, 1}).value_or(""),
               ContainsSubstring("choose the starless image of B"));
    parameters.set("starless_third_continuum", std::string("B starless"));
    CHECK_FALSE(continuum().check_for(parameters, {64, 64, 1}));
    CHECK(continuum().images_read(parameters) ==
          std::vector<std::string>{"R", "B", "Ha starless", "R starless", "B starless"});
}

TEST_CASE("continuum_subtraction recovers a known scale within its error",
          "[continuum_subtraction]") {
    const double k = 0.2;
    const std::vector<FieldStar> stars = stars_of(220, 7);
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1));
    const Image narrowband = narrowband_of(scaled(stars, {k}), settings_of(0.02, 2));

    const std::vector<ContinuumReference> references{
        {.name = "R", .image = std::make_shared<const Image>(broadband), .channels = {}}};
    const ContinuumReport report = starbench::measure_continuum(narrowband, references);
    REQUIRE_FALSE(report.refusal);
    REQUIRE(report.candidates.size() == 1);
    const double weight = report.candidates[0].weight;
    const double error = report.candidates[0].weight_error;
    CHECK(error > 0.0);
    CHECK(error < 0.02 * k);
    CHECK(std::abs(weight - k) <= std::max(3.0 * error, 0.003 * k));
    CHECK(report.used >= 50);
    CHECK(report.candidates[0].share == 1.0);
    REQUIRE(report.alignment.size() == 1);
    CHECK(std::hypot(report.alignment[0].shift_x, report.alignment[0].shift_y) < 0.05);
    CHECK(std::abs(report.alignment[0].fwhm - 3.0) < 0.3);
    CHECK(report.cautions.empty());
    // Every star has a fate, and the counts add up.
    CHECK(report.used + report.rejected + report.faint + report.saturated + report.blended +
              report.edge + report.not_found + report.not_positive ==
          report.stars.size());

    // The result is the narrowband sky and the nebula: the stars are gone.
    std::map<std::string, Image> images{{"R", broadband}};
    ExecutionContext context = with_images(images);
    Reports reports;
    reports.attach(context);
    Image result = narrowband;
    continuum().apply(result, subtract_with("R"), context);
    const auto truth = [](double x, double y) { return 0.02 + nebula(x, y); };
    CHECK(rms_difference(result, truth) < 0.0015);
    CHECK(worst_at_stars(result, stars, truth) < 0.012);
    REQUIRE(reports.findings != nullptr);
    CHECK(reports.findings->report.candidates[0].weight == weight);
    CHECK(reports.said("R 0.05"));
    CHECK(reports.said("R: weight"));
    CHECK(reports.said("stars of the narrowband image measured"));
    CHECK(reports.cautions.empty());
}

TEST_CASE("continuum_subtraction fits the weights of several continuum images",
          "[continuum_subtraction]") {
    // Stars of many colours: green fluxes F, blue F c with c from 0.3 to 3; the narrowband
    // continuum is 0.15 green + 0.05 blue.
    const std::vector<FieldStar> stars = stars_of(260, 11);
    std::mt19937 generator(5);
    std::uniform_real_distribution<double> log_colour(std::log(0.3), std::log(3.0));
    std::vector<double> colours;
    std::vector<double> narrow;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        colours.push_back(std::exp(log_colour(generator)));
        narrow.push_back(0.15 + 0.05 * colours.back());
    }
    const Image green = starbench::test::render_frame(stars, settings_of(0.05, 3));
    const Image blue = starbench::test::render_frame(scaled(stars, colours), settings_of(0.04, 4));
    const Image narrowband = narrowband_of(scaled(stars, narrow), settings_of(0.02, 5));
    const auto shared = [](const Image& image) { return std::make_shared<const Image>(image); };

    SECTION("the third filter belongs to the third image even without a second") {
        const std::map<std::string, Image> images{{"G", green}, {"B", blue}};
        ParameterSet parameters = subtract_with("G");
        parameters.set("third_continuum", std::string("B"));
        parameters.set("line_correction", std::string("from_curves"));
        parameters.set("continuum_filter", std::string("ideal_green"));
        parameters.set("third_continuum_filter", std::string("ideal_blue"));
        // Neither filter passes H-alpha. The unused second slot defaults to red.
        const auto settled = continuum().settle(narrowband, parameters, with_images(images));
        CHECK(settled.parameters.real("line_share") == 0.0);
        parameters.set("third_continuum_filter", std::string("ideal_red"));
        const auto red = continuum().settle(narrowband, parameters, with_images(images));
        CHECK(red.parameters.real("line_share") > 0.0);
    }

    SECTION("two grey images") {
        const std::vector<ContinuumReference> references{
            {.name = "G", .image = shared(green), .channels = {}},
            {.name = "B", .image = shared(blue), .channels = {}}};
        const ContinuumReport report = starbench::measure_continuum(narrowband, references);
        REQUIRE_FALSE(report.refusal);
        REQUIRE(report.candidates.size() == 2);
        for (const auto& [k, truth] : {std::pair{0, 0.15}, std::pair{1, 0.05}}) {
            const auto& candidate = report.candidates[static_cast<std::size_t>(k)];
            CHECK(std::abs(candidate.weight - truth) <=
                  std::max(4.0 * candidate.weight_error, 0.005 * truth));
        }
        CHECK(std::abs(report.candidates[0].share + report.candidates[1].share - 1.0) < 1e-9);

        // The result in the program's terms: both subtracted, the nebula left.
        std::map<std::string, Image> images{{"G", green}, {"B", blue}};
        ParameterSet parameters = subtract_with("G");
        parameters.set("second_continuum", std::string("B"));
        Image result = narrowband;
        continuum().apply(result, parameters, with_images(images));
        CHECK(rms_difference(result, [](double x, double y) { return 0.02 + nebula(x, y); }) <
              0.0015);
    }

    SECTION("a colour image whose red channel does not help") {
        // Red: the stars with no relation to the narrowband continuum beyond green and blue.
        std::vector<double> reds;
        std::uniform_real_distribution<double> red_share(0.2, 2.0);
        for (std::size_t i = 0; i < stars.size(); ++i) {
            reds.push_back(red_share(generator));
        }
        const Image red = starbench::test::render_frame(scaled(stars, reds), settings_of(0.06, 6));
        Image colour(width, height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            const Image& plane = c == 0 ? red : (c == 1 ? green : blue);
            std::copy(plane.plane(0).begin(), plane.plane(0).end(), colour.plane(c).begin());
        }
        std::map<std::string, Image> images{{"RGB", colour}};
        ExecutionContext context = with_images(images);
        Reports reports;
        reports.attach(context);
        Image result = narrowband;
        continuum().apply(result, subtract_with("RGB"), context);
        REQUIRE(reports.findings != nullptr);
        const auto& candidates = reports.findings->report.candidates;
        REQUIRE(candidates.size() == 3);
        CHECK(candidates[0].weight < 0.01);
        CHECK(std::abs(candidates[1].weight - 0.15) < 0.01);
        CHECK(std::abs(candidates[2].weight - 0.05) < 0.01);
        CHECK(starbench::continuum_candidate_label(candidates[1]) == "green of RGB");
        CHECK(rms_difference(result, [](double x, double y) { return 0.02 + nebula(x, y); }) <
              0.002);

        // Its channels switched off are no candidates; the colour image's blue alone.
        ParameterSet blue_only = subtract_with("RGB");
        blue_only.set("red_channel", false);
        blue_only.set("green_channel", false);
        Reports blue_reports;
        ExecutionContext blue_context = with_images(images);
        blue_reports.attach(blue_context);
        Image fitted = narrowband;
        continuum().apply(fitted, blue_only, blue_context);
        REQUIRE(blue_reports.findings != nullptr);
        REQUIRE(blue_reports.findings->report.candidates.size() == 1);
        CHECK(blue_reports.findings->report.candidates[0].channel == 2);
    }
}

TEST_CASE("continuum_subtraction rejects stars with an emission line", "[continuum_subtraction]") {
    const double k = 0.25;
    const std::vector<FieldStar> stars = stars_of(220, 13);
    // Every eleventh star shines in the line too: three times its continuum.
    std::vector<double> factors(11, k);
    factors[0] = 3.0 * k;
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1));
    const Image narrowband = narrowband_of(scaled(stars, factors), settings_of(0.02, 2));
    const std::vector<ContinuumReference> references{
        {.name = "R", .image = std::make_shared<const Image>(broadband), .channels = {}}};
    const ContinuumReport report = starbench::measure_continuum(narrowband, references);
    REQUIRE_FALSE(report.refusal);
    CHECK(report.rejected >= 5);
    CHECK(std::abs(report.candidates[0].weight - k) <
          std::max(3.0 * report.candidates[0].weight_error, 0.005 * k));
    // The rejected stars are nearly all those of the line, whose ratio is about three times k;
    // none of those is used.
    std::size_t line_rejected = 0;
    for (const auto& star : report.stars) {
        if (star.fate == ContinuumStarFate::rejected) {
            CHECK(star.weight == 0.0);
            line_rejected += star.residual > 0.5 ? 1 : 0;
        } else if (star.fate == ContinuumStarFate::used) {
            CHECK(star.residual < 0.5);
        }
    }
    CHECK(line_rejected >= 5);
    CHECK(line_rejected + 2 >= report.rejected);
}

TEST_CASE("continuum_subtraction matches the star sizes", "[continuum_subtraction]") {
    const double k = 0.2;
    const std::vector<FieldStar> stars = stars_of(150, 17);
    // The continuum's stars are broader: seeing of another night.
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1, 4.5));
    const Image narrowband = narrowband_of(scaled(stars, {k}), settings_of(0.02, 2, 3.0));
    std::map<std::string, Image> images{{"R", broadband}};
    ExecutionContext context = with_images(images);
    Reports reports;
    reports.attach(context);
    Image matched = narrowband;
    continuum().apply(matched, subtract_with("R"), context);
    REQUIRE(reports.findings != nullptr);
    // The scale does not depend on the star sizes: the apertures follow each image's stars.
    CHECK(std::abs(reports.findings->report.candidates[0].weight - k) < 0.004);
    // The narrowband image, the sharper one, is blurred to the continuum's size.
    const double sigma = std::sqrt(4.5 * 4.5 - 3.0 * 3.0) / 2.3548200450309493;
    CHECK(std::abs(reports.findings->narrowband_blur - sigma) < 0.2);
    CHECK(reports.findings->blur == std::vector<double>{0.0});

    ParameterSet unmatched_parameters = subtract_with("R");
    unmatched_parameters.set("match_star_sizes", false);
    Image unmatched = narrowband;
    continuum().apply(unmatched, unmatched_parameters, with_images(images));
    // Without matching the stars leave rings; with it they cancel far better.
    const auto truth = [](double x, double y) { return 0.02 + nebula(x, y); };
    const double rings = worst_at_stars(unmatched, stars, truth);
    const double residuals = worst_at_stars(matched, stars, truth);
    CHECK(rings > 0.02);
    CHECK(residuals < 0.5 * rings);
}

TEST_CASE("continuum_subtraction refuses what it cannot measure, and cautions",
          "[continuum_subtraction]") {
    const std::vector<FieldStar> stars = stars_of(200, 19);
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1));
    const Image narrowband = narrowband_of(scaled(stars, {0.2}), settings_of(0.02, 2));

    SECTION("too few stars") {
        const std::vector<FieldStar> few(stars.begin(), stars.begin() + 6);
        const Image sparse = starbench::test::render_frame(few, settings_of(0.05, 1));
        const Image sparse_narrowband = narrowband_of(scaled(few, {0.2}), settings_of(0.02, 2));
        std::map<std::string, Image> images{{"R", sparse}};
        Image image = sparse_narrowband;
        CHECK_THROWS_MATCHES(continuum().apply(image, subtract_with("R"), with_images(images)),
                             ProcessError, MessageMatches(ContainsSubstring("fewer than 10")));
        CHECK(identical(image, sparse_narrowband));
    }

    SECTION("a continuum image that is not registered") {
        FrameSettings shifted = settings_of(0.05, 1);
        shifted.transform = [](double x, double y) { return std::array<double, 2>{x + 6.0, y}; };
        std::map<std::string, Image> images{{"R", starbench::test::render_frame(stars, shifted)}};
        Image image = narrowband;
        CHECK_THROWS_MATCHES(continuum().apply(image, subtract_with("R"), with_images(images)),
                             ProcessError,
                             MessageMatches(ContainsSubstring("Register the images onto each "
                                                              "other")));
    }

    SECTION("a shift of a pixel is said") {
        FrameSettings shifted = settings_of(0.05, 1);
        shifted.transform = [](double x, double y) { return std::array<double, 2>{x + 1.0, y}; };
        std::map<std::string, Image> images{{"R", starbench::test::render_frame(stars, shifted)}};
        ExecutionContext context = with_images(images);
        Reports reports;
        reports.attach(context);
        Image image = narrowband;
        continuum().apply(image, subtract_with("R"), context);
        CHECK(reports.cautioned("lie 1.0"));
        REQUIRE(reports.findings != nullptr);
        CHECK(std::abs(reports.findings->report.alignment[0].shift_x - 1.0) < 0.1);
    }

    SECTION("the spread is the scatter of the shifts along one axis") {
        // Every star of the continuum image moved by a normal error along each axis.
        const auto moved_by = [&stars](double sigma) {
            std::mt19937 generator(23);
            std::normal_distribution<double> error(0.0, sigma);
            std::vector<FieldStar> moved = stars;
            for (FieldStar& star : moved) {
                star.x += error(generator);
                star.y += error(generator);
            }
            return starbench::test::render_frame(moved, settings_of(0.05, 1));
        };
        for (const double sigma : {0.35, 0.7}) {
            CAPTURE(sigma);
            const std::vector<ContinuumReference> references{
                {.name = "R",
                 .image = std::make_shared<const Image>(moved_by(sigma)),
                 .channels = {}}};
            const ContinuumReport report = starbench::measure_continuum(narrowband, references);
            REQUIRE(report.alignment.size() == 1);
            CHECK(report.alignment[0].spread > 0.8 * sigma);
            CHECK(report.alignment[0].spread < 1.2 * sigma);
            // A spread above half a pixel is a caution.
            CHECK(std::any_of(report.cautions.begin(), report.cautions.end(),
                              [](const std::string& text) {
                                  return text.find("in different directions") != text.npos;
                              }) == (sigma > 0.5));
        }
    }

    SECTION("images that do not fit") {
        const ParameterSet parameters = subtract_with("R");
        const starbench::NamedImageSize smaller{.name = "R", .size = {width, height - 1, 1}};
        CHECK_THAT(continuum()
                       .check_images(parameters, {width, height, 1}, std::span(&smaller, 1))
                       .value_or(""),
                   ContainsSubstring("R"));
        const starbench::NamedImageSize four{.name = "R", .size = {width, height, 4}};
        CHECK_THAT(continuum()
                       .check_images(parameters, {width, height, 1}, std::span(&four, 1))
                       .value_or(""),
                   ContainsSubstring("a continuum image has one, or three"));
        CHECK_THAT(continuum().check_for(parameters, {width, height, 3}).value_or(""),
                   ContainsSubstring("Extract the channel of the line first"));
        ParameterSet without = parameters;
        without.set("stars", std::string("without"));
        CHECK_THAT(continuum().check(without).value_or(""),
                   ContainsSubstring("Without stars needs a star removal"));
        ParameterSet curves = parameters;
        curves.set("weights", std::string("given"));
        curves.set("line_correction", std::string("from_curves"));
        CHECK(continuum().check(curves).has_value());
        ParameterSet wrong = parameters;
        wrong.set("weights", std::string("given"));
        wrong.set("given_weights", std::string("0.1; x"));
        const auto problem = continuum().check_problem(wrong);
        REQUIRE(problem);
        REQUIRE(problem->position);
        CHECK(problem->position->parameter == "given_weights");
        CHECK(problem->position->offset == 4);
        // Given weights for another number of candidates.
        wrong.set("given_weights", std::string("0.1; 0.2"));
        std::map<std::string, Image> images{{"R", broadband}};
        Image image = narrowband;
        CHECK_THROWS_MATCHES(continuum().apply(image, wrong, with_images(images)), ProcessError,
                             MessageMatches(ContainsSubstring("Given weights holds 2 weights")));
    }

    SECTION("a stretched image is said") {
        Image stretched = narrowband;
        for (float& sample : stretched.samples()) {
            sample = std::pow(std::max(sample, 0.0F), 0.3F);
        }
        std::map<std::string, Image> images{{"R", broadband}};
        ExecutionContext context = with_images(images);
        Reports reports;
        reports.attach(context);
        Image image = stretched;
        try {
            continuum().apply(image, subtract_with("R"), context);
        } catch (const ProcessError&) {
            // The stars of a stretched image may also be too few to fit; the caution is the
            // point here.
        }
        CHECK((reports.cautioned("looks stretched") || reports.cautioned("changes with")));
    }
}

TEST_CASE("continuum_subtraction needs a colour channel only for a colour continuum image",
          "[continuum_subtraction]") {
    const std::vector<FieldStar> stars = stars_of(200, 19);
    const Image grey = starbench::test::render_frame(stars, settings_of(0.05, 1));
    const Image narrowband = narrowband_of(scaled(stars, {0.2}), settings_of(0.02, 2));
    Image colour(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(grey.plane(0).begin(), grey.plane(0).end(), colour.plane(c).begin());
    }
    const std::map<std::string, Image> images{{"R", grey}, {"RGB", colour}};
    const auto without_channels = [](const std::string& name) {
        ParameterSet parameters = subtract_with(name);
        for (const char* channel : {"red_channel", "green_channel", "blue_channel"}) {
            parameters.set(channel, false);
        }
        return parameters;
    };

    // A grey continuum image has no colour channels to choose from.
    CHECK_FALSE(continuum().check(without_channels("R")));
    Image expected = narrowband;
    continuum().apply(expected, subtract_with("R"), with_images(images));
    Image result = narrowband;
    continuum().apply(result, without_channels("R"), with_images(images));
    CHECK(identical(result, expected));

    const starbench::NamedImageSize size{.name = "RGB", .size = {width, height, 3}};
    CHECK_THAT(continuum()
                   .check_images(without_channels("RGB"), {width, height, 1}, std::span(&size, 1))
                   .value_or(""),
               ContainsSubstring("switch on at least one channel"));
    for (const char* weights : {"measure", "given"}) {
        ParameterSet parameters = without_channels("RGB");
        parameters.set("weights", std::string(weights));
        Image refused = narrowband;
        CHECK_THROWS_MATCHES(continuum().apply(refused, parameters, with_images(images)),
                             ProcessError,
                             MessageMatches(ContainsSubstring("switch on at least one channel")));
        CHECK(identical(refused, narrowband));
    }
}

TEST_CASE("continuum_subtraction takes a given blur as a measured one", "[continuum_subtraction]") {
    const std::vector<FieldStar> stars = stars_of(60, 27);
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1, 3.6));
    const Image narrowband = narrowband_of(scaled(stars, {0.3}), settings_of(0.02, 2, 3.0));
    const std::map<std::string, Image> images{{"R", broadband}};
    const auto with_blur = [](const std::string& blur) {
        ParameterSet parameters = subtract_with("R");
        parameters.set("weights", std::string("given"));
        parameters.set("given_weights", std::string("0.3"));
        parameters.set("given_blur", blur);
        return parameters;
    };
    const auto subtracted = [&](const std::string& blur) {
        Image result = narrowband;
        continuum().apply(result, with_blur(blur), with_images(images));
        return result;
    };
    // Below 0.3 pixels nothing is blurred, as where the sizes are measured; from 0.3 on it is.
    const Image unblurred = subtracted("");
    CHECK(identical(subtracted("0; 0"), unblurred));
    CHECK(identical(subtracted("0.29; 0.1"), unblurred));
    CHECK_FALSE(identical(subtracted("0.3; 0"), unblurred));
    CHECK_FALSE(identical(subtracted("0; 0.3"), unblurred));
    CHECK_FALSE(continuum().check(with_blur("100; 0")));

    // Above 100 the value is refused at its place in the text.
    const auto problem = continuum().check_problem(with_blur("0; 100.5"));
    REQUIRE(problem);
    CHECK_THAT(problem->message, ContainsSubstring("Given blur: \"100.5\" is above 100"));
    REQUIRE(problem->position);
    CHECK(problem->position->parameter == "given_blur");
    CHECK(problem->position->offset == 2);
    Image refused = narrowband;
    CHECK_THROWS_AS(continuum().apply(refused, with_blur("0; 100.5"), with_images(images)),
                    std::exception);
    CHECK(identical(refused, narrowband));
}

TEST_CASE("continuum_subtraction settles to given weights that give the same result",
          "[continuum_subtraction][document]") {
    const std::vector<FieldStar> stars = stars_of(200, 23);
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1, 3.6));
    const Image narrowband = narrowband_of(scaled(stars, {0.3}), settings_of(0.02, 2, 3.0));
    std::map<std::string, Image> images{{"R", broadband}};
    ParameterSet parameters = subtract_with("R");
    parameters.set("line_correction", std::string("from_curves"));

    Image applied = narrowband;
    continuum().apply(applied, parameters, with_images(images));

    const starbench::Settlement settlement =
        continuum().settle(narrowband, parameters, with_images(images));
    const ParameterSet& settled = settlement.parameters;
    CHECK(settled.choice("weights") == "given");
    CHECK(settled.choice("line_correction") == "given");
    CHECK(settled.real("line_share") > 0.0);
    CHECK_FALSE(settled.text("given_blur").empty());
    // The settled step still reads the continuum image, and gives the same result bit for bit.
    CHECK(continuum().images_read(settled) == std::vector<std::string>{"R"});
    Image again = narrowband;
    continuum().apply(again, settled, with_images(images));
    CHECK(identical(again, applied));
    CHECK_FALSE(continuum().change_summary(settled).empty());

    // In a document: the history keeps the settled parameters, the step reads the image, and
    // undo takes it back. The step is kept, not computed again, since it reads the continuum
    // image throughout.
    starbench::HistorySettings history;
    // Nothing stays in memory: every image is computed again or written to disk.
    history.memory_budget = 0;
    history.recompute_limit = 1000.0;
    history.directory = starbench::test::fresh_directory("continuum-subtraction-history");
    starbench::HistoryStorage storage(history);
    starbench::Document document(narrowband, storage);
    Reports reports;
    ExecutionContext context = with_images(images);
    reports.attach(context);
    document.apply(continuum(), parameters, context);
    CHECK(identical(*document.layer_at(0).pixels(), applied));
    REQUIRE(reports.findings != nullptr);
    CHECK(reports.findings->report.candidates[0].weight > 0.29);
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    const ParameterSet recorded = sequence.steps[0].parameter_set(continuum());
    CHECK(recorded == settled);
    const ParameterSet invert = starbench::find_process("invert")->default_parameters();
    document.apply(*starbench::find_process("invert"), invert);
    storage.wait_until_idle();
    CHECK(document.state_info(1).location == starbench::StateLocation::disk);
    document.undo();
    CHECK(identical(*document.layer_at(0).pixels(), applied));
    document.undo();
    CHECK(identical(*document.layer_at(0).pixels(), narrowband));
    document.redo();
    CHECK(identical(*document.layer_at(0).pixels(), applied));
    document.redo();

    // Replayed on the same image with the continuum given, without measuring again.
    starbench::Document replayed(narrowband);
    replayed.replay(sequence, with_images(images));
    CHECK(identical(*replayed.layer_at(0).pixels(), applied));
    // Not an adjustment layer.
    CHECK_THROWS_WITH(document.add_adjustment_layer(continuum(), settled, "Line", 1),
                      ContainsSubstring("cannot be an adjustment layer"));
}

TEST_CASE("continuum_subtraction with and without stars, starless images given",
          "[continuum_subtraction]") {
    const double k = 0.2;
    const std::vector<FieldStar> stars = stars_of(200, 29);
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1));
    const Image narrowband = narrowband_of(scaled(stars, {k}), settings_of(0.02, 2));
    // The starless images: the same skies, noise and nebula without the stars.
    const Image starless_broadband = starbench::test::render_frame({}, settings_of(0.05, 1));
    const Image starless_narrowband = narrowband_of({}, settings_of(0.02, 2));
    std::map<std::string, Image> images{
        {"R", broadband}, {"Ha starless", starless_narrowband}, {"R starless", starless_broadband}};
    ParameterSet parameters = subtract_with("R");
    parameters.set("star_removal", std::string("given"));
    parameters.set("starless_narrowband", std::string("Ha starless"));
    parameters.set("starless_continuum", std::string("R starless"));
    parameters.set("match_star_sizes", false);

    ExecutionContext context = with_images(images);
    Reports reports;
    reports.attach(context);
    parameters.set("stars", std::string("without"));
    Image without = narrowband;
    continuum().apply(without, parameters, context);
    REQUIRE(reports.findings != nullptr);
    const double weight = reports.findings->report.candidates[0].weight;
    // The background levels, found as the process finds them.
    const auto background_of = [](const Image& image) {
        return starbench::detail::clipped_background(image.plane(0), 3.0,
                                                     std::numeric_limits<double>::max(), {})
            ->level;
    };
    const double background = background_of(starless_broadband);
    const double narrowband_background = background_of(starless_narrowband);
    CHECK(reports.findings->star_removal == "given");
    CHECK_FALSE(reports.findings->with_stars);
    // Without stars: the starless subtraction, exactly as the formula says.
    for (std::size_t i = 0; i < without.samples().size(); i += 97) {
        const double expected =
            narrowband_background +
            (static_cast<double>(starless_narrowband.samples()[i]) - narrowband_background -
             weight * (static_cast<double>(starless_broadband.samples()[i]) - background));
        CHECK(without.samples()[i] == static_cast<float>(expected));
    }

    // Keep stars: the same plus the narrowband image's own stars, N - N_starless.
    parameters.set("stars", std::string("keep"));
    Image with = narrowband;
    continuum().apply(with, parameters, with_images(images));
    double largest = 0.0;
    for (std::size_t i = 0; i < with.samples().size(); ++i) {
        const double stars_back = static_cast<double>(narrowband.samples()[i]) -
                                  static_cast<double>(starless_narrowband.samples()[i]);
        largest =
            std::max(largest, std::abs(static_cast<double>(with.samples()[i]) -
                                       static_cast<double>(without.samples()[i]) - stars_back));
    }
    CHECK(largest < 1e-6);

    // Without a star removal, keeping the stars is the subtraction of the images as they are.
    ParameterSet plain = subtract_with("R");
    plain.set("match_star_sizes", false);
    Image as_they_are = narrowband;
    continuum().apply(as_they_are, plain, with_images(images));
    CHECK(rms_difference(as_they_are, [](double x, double y) { return 0.02 + nebula(x, y); }) <
          0.0015);

    // A starless image of another size is refused.
    images["R starless"] = starbench::test::render_frame({}, settings_of(0.05, 1, 3.0, width, 64));
    Image refused = narrowband;
    CHECK_THROWS_MATCHES(continuum().apply(refused, parameters, with_images(images)), ProcessError,
                         MessageMatches(ContainsSubstring("must be made from it")));
}

TEST_CASE("continuum_subtraction removes the stars with a bridge in the same step",
          "[continuum_subtraction][external]") {
    constexpr std::size_t side = 512;
    const std::vector<FieldStar> stars = stars_of(250, 31, side, side);
    const Image broadband =
        starbench::test::render_frame(stars, settings_of(0.05, 1, 3.0, side, side));
    const Image narrowband =
        narrowband_of(scaled(stars, {0.2}), settings_of(0.02, 2, 3.0, side, side));
    // A second continuum image that does not help: it is not given to the star removal.
    std::vector<double> noise_colours;
    std::mt19937 generator(3);
    std::uniform_real_distribution<double> any(0.1, 3.0);
    for (std::size_t i = 0; i < stars.size(); ++i) {
        noise_colours.push_back(any(generator));
    }
    const Image other = starbench::test::render_frame(scaled(stars, noise_colours),
                                                      settings_of(0.05, 9, 3.0, side, side));
    std::map<std::string, Image> images{{"R", broadband}, {"X", other}};
    ParameterSet parameters = subtract_with("R");
    parameters.set("match_star_sizes", false);
    parameters.set("star_removal", std::string("starnet"));
    parameters.set("stars", std::string("without"));

    SECTION("a star removal that is not set up is said as the bridge says it") {
        Image image = narrowband;
        CHECK_THROWS_MATCHES(continuum().apply(image, parameters, with_images(images)),
                             ProcessError,
                             MessageMatches(ContainsSubstring("Star Removal (StarNet) cannot "
                                                              "run") &&
                                            ContainsSubstring("StarNet2")));
        CHECK(identical(image, narrowband));
    }

    SECTION("StarNet on the narrowband image and the continuum image with a weight") {
        starbench::test::FakeTool fake("starnet", "continuum-starnet");
        fake.set_options("count=" + (fake.notes_directory() / "count").string());
        parameters.set("second_continuum", std::string("X"));
        ExecutionContext context = with_images(images);
        Reports reports;
        reports.attach(context);
        Image result = narrowband;
        continuum().apply(result, parameters, context);
        REQUIRE(reports.findings != nullptr);
        CHECK(reports.findings->star_removal == "starnet_star_removal");
        // Two runs: the narrowband image and R; X got the weight 0.
        const auto& candidates = reports.findings->report.candidates;
        REQUIRE(candidates.size() == 2);
        REQUIRE(candidates[1].weight == 0.0);
        CHECK(starbench::test::file_lines(fake.notes_directory() / "count").size() == 2);
        CHECK(reports.said("removed with Star Removal (StarNet)"));

        // The same as the starless images made by the bridge and given.
        const Process& bridge = *starbench::find_process("starnet_star_removal");
        ParameterSet starless_parameters = bridge.default_parameters();
        starless_parameters.set("linear", true);
        Image starless_narrowband = narrowband;
        bridge.apply(starless_narrowband, starless_parameters);
        Image starless_broadband = broadband;
        bridge.apply(starless_broadband, starless_parameters);
        images["Ha starless"] = starless_narrowband;
        images["R starless"] = starless_broadband;
        images["X starless"] = other;
        ParameterSet given = parameters;
        given.set("star_removal", std::string("given"));
        given.set("starless_narrowband", std::string("Ha starless"));
        given.set("starless_continuum", std::string("R starless"));
        given.set("starless_second_continuum", std::string("X starless"));
        Image expected = narrowband;
        continuum().apply(expected, given, with_images(images));
        CHECK(identical(result, expected));
    }

    SECTION("StarXTerminator, and a licence not accepted") {
        starbench::test::FakeTool fake("rc_astro", "continuum-sxt");
        parameters.set("star_removal", std::string("starxterminator"));
        Image result = narrowband;
        continuum().apply(result, parameters, with_images(images));
        CHECK_FALSE(identical(result, narrowband));

        starbench::test::FakeTool unaccepted("starnet", "continuum-licence", {},
                                             starbench::test::FakeLicence::not_accepted);
        parameters.set("star_removal", std::string("starnet"));
        Image image = narrowband;
        CHECK_THROWS_MATCHES(continuum().apply(image, parameters, with_images(images)),
                             ProcessError, MessageMatches(ContainsSubstring("licence")));
    }

    SECTION("an image too small for StarNet is refused before anything runs") {
        CHECK_THAT(continuum().check_for(parameters, {256, 256, 1}).value_or(""),
                   ContainsSubstring("at least 512 x 512"));
    }
}

TEST_CASE("continuum_subtraction does not depend on the number of threads",
          "[continuum_subtraction]") {
    const std::vector<FieldStar> stars = stars_of(200, 37);
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1, 3.5));
    const Image narrowband = narrowband_of(scaled(stars, {0.2}), settings_of(0.02, 2, 3.0));
    std::map<std::string, Image> images{{"R", broadband}};
    std::vector<Image> results;
    for (const unsigned threads : {1U, 3U, 8U}) {
        ExecutionContext context = with_images(images);
        context.thread_limit = threads;
        std::vector<double> fractions;
        context.progress = [&fractions](double fraction) { fractions.push_back(fraction); };
        Image result = narrowband;
        continuum().apply(result, subtract_with("R"), context);
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        REQUIRE_FALSE(fractions.empty());
        CHECK(fractions.back() == 1.0);
        results.push_back(std::move(result));
    }
    CHECK(identical(results[0], results[1]));
    CHECK(identical(results[0], results[2]));
}

TEST_CASE("continuum_subtraction settles an imported filter curve into the share of the line",
          "[continuum_subtraction][document][kept_curves]") {
    // The share of the line from the filter curves is measured when the step settles; the step
    // keeps the share and reads no curve afterwards, and the history keeps its result (it reads
    // the continuum image), so neither undo nor a replay reads the curve imported since.
    const std::filesystem::path root =
        starbench::test::fresh_directory("continuum-subtraction-imported-curve");
    starbench::set_curve_folder(root / "imported");
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    int files = 0;
    const auto import = [&](int low, int high) {
        const std::filesystem::path file =
            root / ("my_continuum_" + std::to_string(files++) + ".csv");
        {
            std::ofstream out(file);
            out << "wavelength_nm,value\n";
            for (int nm = 380; nm <= 720; nm += 2) {
                out << nm << "," << (nm >= low && nm <= high ? 0.95 : 0.0) << "\n";
            }
        }
        starbench::CurveImportOptions options;
        options.identifier = "my_continuum";
        (void)starbench::import_curve_file(file, options, true);
    };
    import(560, 700);

    const std::vector<FieldStar> stars = stars_of(200, 29);
    const Image broadband = starbench::test::render_frame(stars, settings_of(0.05, 1, 3.6));
    const Image narrowband = narrowband_of(scaled(stars, {0.3}), settings_of(0.02, 2, 3.0));
    const std::map<std::string, Image> images{{"R", broadband}};
    ParameterSet parameters = subtract_with("R");
    parameters.set("line_correction", std::string("from_curves"));
    parameters.set("continuum_filter", std::string("my_continuum"));

    starbench::HistorySettings history;
    history.memory_budget = 0;
    history.recompute_limit = 1000.0;
    history.directory = starbench::test::fresh_directory("continuum-subtraction-curve-history");
    starbench::HistoryStorage storage(history);
    starbench::Document document(narrowband, storage);
    document.apply(continuum(), parameters, with_images(images));
    const Image subtracted = *document.layer_at(0).pixels();
    const starbench::ProcessSequence sequence = document.process_sequence();
    const ParameterSet recorded = sequence.steps[0].parameter_set(continuum());
    CHECK(recorded.choice("line_correction") == "given");
    const double share = recorded.real("line_share");
    CHECK(share > 0.0);
    document.apply(*starbench::find_process("invert"),
                   starbench::find_process("invert")->default_parameters());
    storage.wait_until_idle();
    CHECK(document.state_info(1).location == starbench::StateLocation::disk);

    // Imported again with another band: a new measurement gives another share; the step does not.
    import(600, 700);
    const starbench::Settlement now =
        continuum().settle(narrowband, parameters, with_images(images));
    REQUIRE(now.parameters.real("line_share") != share);
    document.undo();
    CHECK(identical(*document.layer_at(0).pixels(), subtracted));
    starbench::Document replayed(narrowband);
    replayed.replay(sequence, with_images(images));
    CHECK(identical(*replayed.layer_at(0).pixels(), subtracted));

    // The curve removed: the settled step still names it, and still reads and replays; a new
    // measurement, which would read the curve, is refused with what to do.
    REQUIRE(starbench::remove_imported_curve("my_continuum"));
    starbench::Document without(narrowband);
    REQUIRE_NOTHROW(without.replay(sequence, with_images(images)));
    CHECK(identical(*without.layer_at(0).pixels(), subtracted));
    const std::optional<std::string> refused = continuum().check(parameters);
    REQUIRE(refused);
    CHECK_THAT(*refused, ContainsSubstring("'my_continuum' of continuum_filter is not available"));
}
