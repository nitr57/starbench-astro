// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the catalogue as the reference of Match Fields (catalogue_anchors and MatchOptions::
// catalogue, starbench/field_matching.h): fields on one grid cut from a truth sky
// (mosaic_test_support.h) whose stars are in a made-up catalogue with black-body spectra as
// bright as the stars (catalogue_test_support.h, plate_test_support.h); no real catalogue data
// and no network.

#include "catalogue_test_support.h"
#include "mosaic_test_support.h"
#include "plate_test_support.h"
#include "test_support.h"

#include <starbench/field_matching.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>
#include <starbench/star_catalogue.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::CatalogueSource;
using starbench::ExecutionContext;
using starbench::FieldImage;
using starbench::GridBox;
using starbench::Image;
using starbench::MatchOptions;
using starbench::ParameterSet;
using starbench::SampledSpectrum;
using starbench::SkyGrid;
using starbench::SkyPosition;
using starbench::test::GridField;
using starbench::test::MemoryCatalogue;
using starbench::test::TruthSky;

namespace {

const SkyPosition sky_centre{83.8, -5.4};
const SkyGrid grid{sky_centre, 2.0, 0.0};

const TruthSky& sky() {
    static const TruthSky truth = starbench::test::truth_sky(sky_centre, 0.42, 2000, 6.0, 31);
    return truth;
}

/// The catalogue of the truth sky: every star with a spectrum of a black body of 5800 K, as
/// bright as its peak says (G 12 at the brightest).
MemoryCatalogue catalogue_of(bool spectra) {
    std::vector<CatalogueSource> stars;
    std::map<std::int64_t, SampledSpectrum> sampled;
    for (std::size_t i = 0; i < sky().stars.size(); ++i) {
        const auto& star = sky().stars[i];
        const double g = 12.0 - 2.5 * std::log10(star.peak / 0.8);
        const auto serial = static_cast<std::int64_t>(i + 1);
        CatalogueSource source =
            starbench::test::make_source(star.position, static_cast<float>(g), serial, spectra);
        if (spectra) {
            sampled.emplace(source.source_id, starbench::test::black_body_spectrum(5800.0, g));
        }
        stars.push_back(source);
    }
    return MemoryCatalogue(std::move(stars), std::move(sampled));
}

/// Two pairs of fields that overlap within the pair but not with the other pair, and a field
/// alone; each with its own gains per channel.
std::vector<GridField> layout() {
    const std::vector<GridBox> boxes{{-600, -300, 300, 300},
                                     {-350, -300, 300, 300},
                                     {50, -300, 300, 300},
                                     {300, -300, 300, 300},
                                     {-150, 100, 300, 300}};
    const std::vector<std::vector<double>> gains{
        {1.0, 1.0, 1.0}, {1.1, 1.05, 0.95}, {0.8, 0.85, 0.9}, {0.9, 0.8, 1.0}, {1.2, 1.15, 1.1}};
    std::vector<GridField> fields;
    for (std::size_t k = 0; k < boxes.size(); ++k) {
        GridField field;
        field.name = "Field " + std::to_string(k + 1);
        field.box = boxes[k];
        field.gain = gains[k];
        field.background = {{0.002 * static_cast<double>(k), 0, 0, 0, 0, 0}};
        field.noise = 0.002;
        field.seed = static_cast<unsigned>(k + 1);
        fields.push_back(field);
    }
    return fields;
}

std::vector<FieldImage> rendered(const std::vector<GridField>& layout, std::size_t channels) {
    std::vector<FieldImage> fields;
    for (const GridField& field : layout) {
        fields.push_back(FieldImage{field.name,
                                    std::make_shared<Image>(starbench::test::render_grid_field(
                                        sky(), grid, field, channels)),
                                    nullptr});
    }
    return fields;
}

ExecutionContext with_images(const std::vector<FieldImage>& fields) {
    auto held = std::make_shared<std::map<std::string, std::shared_ptr<const Image>>>();
    for (const FieldImage& field : fields) {
        held->emplace(field.name, field.image);
    }
    ExecutionContext context;
    context.images = [held](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = held->find(std::string(name));
        return found == held->end() ? nullptr : found->second;
    };
    return context;
}

std::string names_text(const std::vector<FieldImage>& fields) {
    std::vector<std::string> names;
    for (const FieldImage& field : fields) {
        names.push_back(field.name);
    }
    return starbench::field_names_text(names);
}

} // namespace

TEST_CASE("Catalogue anchors: the gains of fields no overlap ties are found, on one scale",
          "[field_match][anchor]") {
    const MemoryCatalogue catalogue = catalogue_of(true);
    for (const std::size_t channels : {1U, 3U}) {
        CAPTURE(channels);
        const std::vector<GridField> cuts = layout();
        const std::vector<FieldImage> fields = rendered(cuts, channels);
        const starbench::CatalogueAnchors anchors = starbench::catalogue_anchors(fields, catalogue);
        REQUIRE_FALSE(anchors.refusal.has_value());
        REQUIRE(anchors.fields.size() == fields.size());
        for (const starbench::FieldAnchor& anchor : anchors.fields) {
            CHECK(anchor.stars >= starbench::anchor_star_minimum);
            CHECK(anchor.log_ratio.size() == channels);
        }
        // Without the catalogue the three groups keep their brightness against each other;
        // with it every corrected field is as bright as the others.
        MatchOptions options;
        options.catalogue = true;
        options.anchors = anchors.fields;
        const starbench::FieldMatch match = starbench::match_fields(fields, options);
        CHECK(match.report.catalogue);
        CHECK(match.report.groups.size() == 3);
        for (std::size_t c = 0; c < channels; ++c) {
            CAPTURE(c);
            double mean_log = 0.0;
            std::vector<double> brightness;
            for (std::size_t k = 0; k < fields.size(); ++k) {
                const double gain = match.solution.fields[k].channels[c].gain;
                mean_log += std::log(gain);
                CHECK_FALSE(match.report.fields[k].gain_held[c]);
                brightness.push_back(gain * cuts[k].gain[c]);
            }
            CHECK_THAT(mean_log / static_cast<double>(fields.size()), WithinAbs(0.0, 1e-9));
            for (std::size_t k = 1; k < fields.size(); ++k) {
                CAPTURE(k, brightness[k], brightness[0]);
                CHECK_THAT(brightness[k] / brightness[0], WithinAbs(1.0, 0.01));
            }
        }
        const std::vector<std::string> lines = starbench::match_report_lines(match.report);
        CHECK_THAT(lines[0], ContainsSubstring("the stars of the catalogue tie the gains"));
        CHECK_THAT(lines[1], ContainsSubstring("catalogue stars"));
        bool tied = false;
        for (const std::string& caution : match.report.cautions) {
            tied = tied ||
                   caution.find("the catalogue ties their gains to the rest") != std::string::npos;
        }
        CHECK(tied);
    }
}

TEST_CASE("Catalogue anchors: refusals, never another reference", "[field_match][anchor]") {
    const std::vector<FieldImage> fields = rendered(layout(), 1);
    SECTION("offline, the stars not stored") {
        MemoryCatalogue catalogue = catalogue_of(true);
        catalogue.before_query = [](const starbench::ConeQuery&) {
            throw starbench::CatalogueError("the archive cannot be reached (offline)");
        };
        const starbench::CatalogueAnchors anchors = starbench::catalogue_anchors(fields, catalogue);
        REQUIRE(anchors.refusal.has_value());
        CHECK_THAT(*anchors.refusal, ContainsSubstring("Field 1: "));
        CHECK_THAT(*anchors.refusal, ContainsSubstring("offline"));
        CHECK_THAT(*anchors.refusal, ContainsSubstring("Choose another Reference"));
    }
    SECTION("no spectra") {
        const MemoryCatalogue catalogue = catalogue_of(false);
        const starbench::CatalogueAnchors anchors = starbench::catalogue_anchors(fields, catalogue);
        REQUIRE(anchors.refusal.has_value());
        CHECK_THAT(*anchors.refusal, ContainsSubstring("Field 1"));
        CHECK_THAT(*anchors.refusal, ContainsSubstring("Choose another Reference"));
    }
    SECTION("a narrowband field") {
        std::vector<FieldImage> narrow = fields;
        auto image = std::make_shared<Image>(*narrow[2].image);
        image->metadata().keywords.push_back({"FILTER", std::string("Ha 7nm"), "filter"});
        narrow[2].image = image;
        const MemoryCatalogue catalogue = catalogue_of(true);
        const starbench::CatalogueAnchors anchors = starbench::catalogue_anchors(narrow, catalogue);
        REQUIRE(anchors.refusal.has_value());
        CHECK_THAT(*anchors.refusal, ContainsSubstring("Field 3 was taken through a narrowband"));
    }
}

TEST_CASE("Catalogue anchors: without gains the process does not ask the catalogue",
          "[field_match][anchor]") {
    const starbench::Process& match = *starbench::find_process(starbench::match_fields_identifier);
    const std::vector<FieldImage> fields = rendered(layout(), 1);
    ParameterSet parameters = match.default_parameters();
    parameters.set(std::string(starbench::fields_parameter), names_text(fields));
    parameters.set("gains", false);
    parameters.set("reference", std::string("catalogue"));
    CHECK_FALSE(match.needs_catalogue(parameters));
    // No catalogue is given. Every gain is 1, and the backgrounds are 0 on average, as with the
    // mean of all as the reference.
    Image image = *fields[1].image;
    REQUIRE_NOTHROW(match.apply(image, parameters, with_images(fields)));
    parameters.set("reference", std::string("mean"));
    Image mean = *fields[1].image;
    match.apply(mean, parameters, with_images(fields));
    CHECK(starbench::test::identical(image, mean));
}

TEST_CASE("Catalogue anchors: the process asks the catalogue, settles, and replays without it",
          "[field_match][anchor]") {
    const starbench::Process& match = *starbench::find_process(starbench::match_fields_identifier);
    const std::vector<FieldImage> fields = rendered(layout(), 1);
    ParameterSet parameters = match.default_parameters();
    parameters.set(std::string(starbench::fields_parameter), names_text(fields));
    parameters.set("reference", std::string("catalogue"));
    CHECK(match.needs_catalogue(parameters));
    ExecutionContext context = with_images(fields);
    context.target_name = "Field 5";
    {
        // Without a catalogue: refused, not matched otherwise.
        Image image = *fields[4].image;
        CHECK_THROWS_AS(match.apply(image, parameters, context), starbench::ProcessError);
    }
    const MemoryCatalogue catalogue = catalogue_of(true);
    context.catalogue = &catalogue;
    const starbench::Settlement settled = match.settle(*fields[4].image, parameters, context);
    CHECK(settled.parameters.choice("solution") == "given");
    CHECK_FALSE(match.needs_catalogue(settled.parameters));
    Image direct = *fields[4].image;
    match.apply(direct, parameters, context);
    Image replayed = *fields[4].image;
    match.apply(replayed, settled.parameters, ExecutionContext{});
    CHECK(starbench::test::identical(direct, replayed));
    // The field alone keeps no gain of 1: the catalogue gives it one, about 1 / 1.2 of the
    // others' scale.
    std::string problem;
    const auto solution =
        starbench::parse_field_solution(settled.parameters.text("given_solution"), problem);
    REQUIRE(solution.has_value());
    const double alone = solution->fields[4].channels[0].gain;
    const double first = solution->fields[0].channels[0].gain;
    CHECK_THAT(alone * 1.2 / first, WithinAbs(1.0, 0.01));
    // With Solution "given" the settings of the solve are not used.
    for (const char* name : {"gains", "background", "reference", "reference_field"}) {
        CAPTURE(name);
        CHECK_FALSE(starbench::parameter_used(*match.declaration().find_parameter(name),
                                              settled.parameters));
    }
}
