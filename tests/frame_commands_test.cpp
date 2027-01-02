// SPDX-License-Identifier: GPL-3.0-or-later

// The declarations of the commands that work on frame files (starbench/frame_commands.h). The
// defaults of each declaration convert into the engine's default options field by field; where a
// command has always had defaults of its own, the difference is named. Each parameter, changed
// once from its default, reaches its field of the engine's options, and every parameter of every
// declaration is changed, or named as one the caller reads itself.

#include <starbench/frame_commands.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace starbench;
using Catch::Matchers::WithinRel;

ParameterValue choice_of(const char* value) { return std::string(value); }

/// A parameter set to a value other than its default, and the test that the conversion shows
/// it; with sets the parameters it needs first (the cosmetic correction on, say).
template <typename Converted> struct Change {
    std::string parameter;
    ParameterValue value;
    std::function<bool(const Converted&)> reached;
    std::vector<std::pair<std::string, ParameterValue>> with = {};
};

/// Every parameter of the declaration is among the changes or among those the caller reads
/// itself; each change is not shown before it is made and shown after.
template <typename Converted, typename Convert>
void check_changes(const ProcessDeclaration& declaration, Convert convert,
                   const std::vector<Change<Converted>>& changes,
                   const std::set<std::string, std::less<>>& callers = {}) {
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        INFO(declaration.identifier << ": " << parameter.identifier);
        const bool changed =
            std::any_of(changes.begin(), changes.end(), [&](const Change<Converted>& change) {
                return change.parameter == parameter.identifier;
            });
        CHECK((changed || callers.contains(parameter.identifier)));
    }
    for (const Change<Converted>& change : changes) {
        INFO(declaration.identifier << ": " << change.parameter);
        ParameterSet parameters(declaration);
        for (const auto& [identifier, value] : change.with) {
            parameters.set(identifier, value);
        }
        CHECK_FALSE(change.reached(convert(parameters)));
        parameters.set(change.parameter, change.value);
        CHECK(change.reached(convert(parameters)));
    }
}

const std::filesystem::path master_dark = "master_dark.xisf";
const std::filesystem::path defect_map = "defects.xisf";
const std::filesystem::path defect_list = "defects.txt";

struct Calibrated {
    CalibrationOptions options;
    CalibrationOutput output;
};

Calibrated calibrated(const ParameterSet& parameters) {
    CalibrationFiles files;
    files.master_dark = master_dark;
    files.defect_map = defect_map;
    files.defect_list = defect_list;
    return {calibration_options(parameters, files), calibration_output(parameters)};
}

template <typename Options, typename Output> struct Written {
    Options options;
    Output output;
};

} // namespace

TEST_CASE("the frame commands declare the least width of the sharpest stars", "[frame_commands]") {
    for (const auto& [declaration, identifier] :
         {std::pair{&starbench::calibration_declaration(), "star_fwhm"},
          std::pair{&starbench::calibration_declaration(), "cosmetic_star_fwhm"},
          std::pair{&starbench::cosmetic_correction_declaration(), "star_fwhm"}}) {
        CAPTURE(declaration->identifier, identifier);
        ParameterSet set(*declaration);
        // 0 is Automatic; a run refuses any other width below half a pixel.
        CHECK_THROWS_AS(set.set(identifier, 0.4), starbench::ParameterError);
        set.set(identifier, 0.5);
        set.set(identifier, 0.0);
    }
}

TEST_CASE("frame commands: the declarations in their order", "[frame_commands]") {
    std::vector<std::string> identifiers;
    for (const ProcessDeclaration* declaration : frame_command_declarations()) {
        identifiers.push_back(declaration->identifier);
    }
    CHECK(identifiers == std::vector<std::string>{"calibration", "cosmetic_correction", "debayer",
                                                  "star_alignment", "local_normalisation",
                                                  "integration", "drizzle_integration",
                                                  "plate_solve", "masters"});
    CHECK(&calibration_declaration() == frame_command_declarations()[0]);
    CHECK(&masters_declaration() == frame_command_declarations()[8]);
}

TEST_CASE("frame commands: cutoff and ratio limits allow zero or at least one",
          "[frame_commands]") {
    const auto check = [](const ProcessDeclaration& declaration, const char* name) {
        CAPTURE(name);
        ParameterSet parameters(declaration);
        CHECK_THROWS_AS(parameters.set(name, 0.5), ParameterError);
        for (const double value : {0.0, 1.0, 1.5}) {
            parameters.set(name, value);
            CHECK(parameters.real(name) == value);
        }
    };
    check(integration_declaration(), "winsorisation_cutoff");
    check(star_alignment_declaration(), "maximum_fwhm_ratio");
    check(star_alignment_declaration(), "maximum_elongation");
}

TEST_CASE("frame commands: translated with the command each text belongs to", "[frame_commands]") {
    const DeclarationTranslator mark = [](std::string_view process, std::string_view text) {
        return std::string(process) + ":" + std::string(text);
    };
    const ProcessDeclaration calibration =
        translated_frame_command(calibration_declaration(), mark);
    CHECK(calibration.label == "calibration:Calibration");
    CHECK(calibration.folded_groups ==
          std::vector<std::string>{"calibration:Flat", "calibration:Pedestals"});

    // Drizzle's own Scale and the scale estimator it takes over from Integration are different
    // words in a translation: each is asked for under its own command.
    const ProcessDeclaration drizzle =
        translated_frame_command(drizzle_integration_declaration(), mark);
    CHECK(drizzle.label == "drizzle_integration:Drizzle Integration");
    CHECK(drizzle.find_parameter("scale")->label == "drizzle_integration:Scale");
    CHECK(drizzle.find_parameter("scale")->group == "drizzle_integration:Drizzle");
    CHECK(drizzle.find_parameter("scale_estimator")->label == "integration:Scale");
    CHECK(drizzle.find_parameter("scale_estimator")->group == "integration:Normalisation");
    CHECK(drizzle.find_parameter("reference")->label == "drizzle_integration:Reference");
    CHECK(drizzle.find_parameter("reference")->group == "integration:Normalisation");
    CHECK(drizzle.find_parameter("crop_to_common_area")->label ==
          "integration:Crop to the area all frames cover");
    CHECK(drizzle.find_parameter("crop_to_common_area")->group == "drizzle_integration:Output");
    CHECK(drizzle.find_parameter("crop_to_common_area")->help.starts_with("drizzle_integration:"));

    // The same structure as the English one.
    const ProcessDeclaration& english = drizzle_integration_declaration();
    REQUIRE(drizzle.parameters.size() == english.parameters.size());
    for (std::size_t index = 0; index < english.parameters.size(); ++index) {
        CHECK(drizzle.parameters[index].identifier == english.parameters[index].identifier);
        CHECK(drizzle.parameters[index].default_value() ==
              english.parameters[index].default_value());
    }
}

TEST_CASE("frame commands: Calibration", "[frame_commands]") {
    const Calibrated converted = calibrated(ParameterSet(calibration_declaration()));
    const CalibrationOptions& options = converted.options;
    const CalibrationOptions engine;
    CHECK(options.master_dark == master_dark);
    CHECK(options.defect_map == defect_map);
    CHECK(options.dark_includes_bias == engine.dark_includes_bias);
    // Contains the bias is Automatic in the window: the engine's default takes the dark as it
    // is told.
    CHECK(options.detect_dark_bias);
    CHECK_FALSE(engine.detect_dark_bias);
    CHECK(options.dark_scaling == engine.dark_scaling);
    CHECK(options.dark_optimisation_threshold == engine.dark_optimisation_threshold);
    CHECK(options.dark_optimisation_window == engine.dark_optimisation_window);
    CHECK(options.overscan.has_value() == engine.overscan.has_value());
    CHECK(options.flat_normalisation == engine.flat_normalisation);
    CHECK_THAT(options.flat_trim, WithinRel(engine.flat_trim, 1e-12));
    CHECK(options.minimum_flat == engine.minimum_flat);
    CHECK(options.input_pedestal == engine.input_pedestal);
    CHECK(options.input_pedestal_keyword == engine.input_pedestal_keyword);
    CHECK(options.input_pedestal_value == engine.input_pedestal_value);
    CHECK(options.output_pedestal_mode == engine.output_pedestal_mode);
    CHECK(options.output_pedestal == engine.output_pedestal);
    CHECK_THAT(options.automatic_pedestal_limit, WithinRel(engine.automatic_pedestal_limit, 1e-12));
    CHECK(options.clip == engine.clip);
    CHECK(options.detect_data_numbers == engine.detect_data_numbers);
    CHECK(options.skip_empty_frames == engine.skip_empty_frames);
    CHECK(options.measure_noise == engine.measure_noise);
    CHECK(options.detect_defects == engine.detect_defects);
    CHECK(options.defect_detection.hot_sigma == engine.defect_detection.hot_sigma);
    CHECK(options.defect_detection.cold_sigma == engine.defect_detection.cold_sigma);
    CHECK(options.defect_detection.star_fwhm == engine.defect_detection.star_fwhm);
    CHECK(options.cosmetic_correction.has_value() == engine.cosmetic_correction.has_value());
    const CalibrationOutput& output = converted.output;
    const CalibrationOutput engine_output;
    CHECK(output.format == engine_output.format);
    CHECK(output.sample_format == engine_output.sample_format);
    // A second run skips the lights calibrated already; the engine's default fails them.
    CHECK(output.existing == ExistingResults::skip);
    CHECK(engine_output.existing == ExistingResults::fail);
    CHECK(output.stop_on_error == engine_output.stop_on_error);

    // The cosmetic correction within the run with its defaults is Cosmetic Correction's.
    ParameterSet cosmetic_on(calibration_declaration());
    cosmetic_on.set("cosmetic_correction", true);
    const CalibrationOptions with_cosmetic = calibrated(cosmetic_on).options;
    REQUIRE(with_cosmetic.cosmetic_correction);
    const CosmeticCorrectionOptions& cosmetic = *with_cosmetic.cosmetic_correction;
    const CosmeticCorrectionOptions cosmetic_engine;
    CHECK(cosmetic.dark.hot_sigma == cosmetic_engine.dark.hot_sigma);
    CHECK(cosmetic.dark.cold_sigma == cosmetic_engine.dark.cold_sigma);
    CHECK(cosmetic.dark.hot_share == cosmetic_engine.dark.hot_share);
    CHECK(cosmetic.dark.cold_share == cosmetic_engine.dark.cold_share);
    CHECK(cosmetic.dark.column_sigma == cosmetic_engine.dark.column_sigma);
    CHECK(cosmetic.detect == cosmetic_engine.detect);
    CHECK(cosmetic.series == cosmetic_engine.series);
    CHECK(cosmetic.detection.hot_sigma == cosmetic_engine.detection.hot_sigma);
    CHECK(cosmetic.detection.cold_sigma == cosmetic_engine.detection.cold_sigma);
    CHECK(cosmetic.detection.star_fwhm == cosmetic_engine.detection.star_fwhm);
    CHECK(cosmetic.detection.cfa_star_test == cosmetic_engine.detection.cfa_star_test);
    CHECK(cosmetic.neighbours == cosmetic_engine.neighbours);

    const auto with = [](std::vector<std::pair<std::string, ParameterValue>> first) {
        first.emplace_back("cosmetic_correction", true);
        return first;
    };
    const auto cosmetic_of = [](const Calibrated& c) -> const CosmeticCorrectionOptions& {
        return *c.options.cosmetic_correction;
    };
    using C = Calibrated;
    const std::vector<Change<C>> changes{
        {"dark_includes_bias", choice_of("no"),
         [](const C& c) { return !c.options.dark_includes_bias && !c.options.detect_dark_bias; }},
        {"dark_includes_bias", choice_of("yes"),
         [](const C& c) { return c.options.dark_includes_bias && !c.options.detect_dark_bias; }},
        {"dark_optimisation", choice_of("never"),
         [](const C& c) { return c.options.dark_scaling == DarkScaling::none; }},
        {"dark_optimisation", choice_of("always"),
         [](const C& c) { return c.options.dark_scaling == DarkScaling::optimise; }},
        {"dark_optimisation_threshold", 5.0,
         [](const C& c) { return c.options.dark_optimisation_threshold == 5.0; }},
        {"dark_optimisation_window", std::int64_t{512},
         [](const C& c) { return c.options.dark_optimisation_window == 512; }},
        {"scale_dark",
         true,
         [](const C& c) { return c.options.dark_scaling == DarkScaling::exposure_time; },
         {{"dark_optimisation", choice_of("never")}}},
        {"flat_normalisation",
         std::string(flat_normalisation_identifier(FlatNormalisation::per_cfa_site)),
         [](const C& c) {
             return c.options.flat_normalisation == FlatNormalisation::per_cfa_site;
         }},
        {"flat_trim", 10.0, [](const C& c) { return c.options.flat_trim == 10.0 / 100.0; }},
        {"minimum_flat", 0.01, [](const C& c) { return c.options.minimum_flat == 0.01; }},
        {"input_pedestal", std::string(input_pedestal_identifier(InputPedestal::literal)),
         [](const C& c) { return c.options.input_pedestal == InputPedestal::literal; }},
        {"input_pedestal_value", 100.0,
         [](const C& c) { return c.options.input_pedestal_value == 100.0; }},
        {"output_pedestal_mode", std::string(output_pedestal_identifier(OutputPedestal::automatic)),
         [](const C& c) { return c.options.output_pedestal_mode == OutputPedestal::automatic; }},
        {"output_pedestal", 200.0, [](const C& c) { return c.options.output_pedestal == 200.0; }},
        {"automatic_pedestal_limit", 0.5,
         [](const C& c) { return c.options.automatic_pedestal_limit == 0.5 / 100.0; }},
        {"file_format", choice_of("xisf"),
         [](const C& c) { return c.output.format == FileFormat::xisf; }},
        {"file_format", choice_of("fits"),
         [](const C& c) { return c.output.format == FileFormat::fits; }},
        {"sample_format", choice_of("uint16"),
         [](const C& c) { return c.output.sample_format == SampleFormat::uint16; }},
        {"sample_format", choice_of("uint32"),
         [](const C& c) { return c.output.sample_format == SampleFormat::uint32; }},
        {"clip", false, [](const C& c) { return !c.options.clip; }},
        {"overwrite", choice_of("replace"),
         [](const C& c) { return c.output.existing == ExistingResults::replace; }},
        {"overwrite", choice_of("fail"),
         [](const C& c) { return c.output.existing == ExistingResults::fail; }},
        {"overscan", choice_of("8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000"),
         [](const C& c) { return c.options.overscan.has_value(); }},
        {"detect_data_numbers", false, [](const C& c) { return !c.options.detect_data_numbers; }},
        {"skip_empty_frames", false, [](const C& c) { return !c.options.skip_empty_frames; }},
        {"measure_noise", false, [](const C& c) { return !c.options.measure_noise; }},
        {"stop_on_error", true, [](const C& c) { return c.output.stop_on_error; }},
        // The cosmetic correction takes the master dark, the defect map and the defect list as
        // its sources, and the defects of the earlier settings are not found.
        {"cosmetic_correction",
         true,
         [](const C& c) {
             return c.options.cosmetic_correction && !c.options.detect_defects &&
                    !c.options.defect_map &&
                    c.options.cosmetic_correction->master_dark == master_dark &&
                    c.options.cosmetic_correction->defect_map == defect_map &&
                    c.options.cosmetic_correction->defect_list == defect_list;
         },
         {{"detect_defects", true}}},
        {"cosmetic_from_dark", false, [&](const C& c) { return !cosmetic_of(c).master_dark; },
         with({})},
        {"cosmetic_dark_hot_sigma", 30.0,
         [&](const C& c) { return cosmetic_of(c).dark.hot_sigma == 30.0; }, with({})},
        {"cosmetic_dark_cold_sigma", 30.0,
         [&](const C& c) { return cosmetic_of(c).dark.cold_sigma == 30.0; }, with({})},
        {"cosmetic_dark_hot_share", 1.0,
         [&](const C& c) { return cosmetic_of(c).dark.hot_share == 1.0 / 100.0; }, with({})},
        {"cosmetic_dark_cold_share", 1.0,
         [&](const C& c) { return cosmetic_of(c).dark.cold_share == 1.0 / 100.0; }, with({})},
        {"cosmetic_dark_column_sigma", 8.0,
         [&](const C& c) { return cosmetic_of(c).dark.column_sigma == 8.0; }, with({})},
        {"cosmetic_detect", false, [&](const C& c) { return !cosmetic_of(c).detect; }, with({})},
        {"cosmetic_series", false, [&](const C& c) { return !cosmetic_of(c).series; }, with({})},
        {"cosmetic_hot_sigma", 7.0,
         [&](const C& c) { return cosmetic_of(c).detection.hot_sigma == 7.0; }, with({})},
        {"cosmetic_cold_sigma", 7.0,
         [&](const C& c) { return cosmetic_of(c).detection.cold_sigma == 7.0; }, with({})},
        {"cosmetic_star_fwhm", 1.5,
         [&](const C& c) { return cosmetic_of(c).detection.star_fwhm == 1.5; }, with({})},
        {"cosmetic_cfa_star_test", false,
         [&](const C& c) { return !cosmetic_of(c).detection.cfa_star_test; }, with({})},
        {"cosmetic_neighbours",
         std::string(defect_neighbours_identifier(DefectNeighbours::adjacent)),
         [&](const C& c) { return cosmetic_of(c).neighbours == DefectNeighbours::adjacent; },
         with({})},
        {"detect_defects", true, [](const C& c) { return c.options.detect_defects; }},
        {"hot_sigma", 7.0, [](const C& c) { return c.options.defect_detection.hot_sigma == 7.0; }},
        {"cold_sigma", 7.0,
         [](const C& c) { return c.options.defect_detection.cold_sigma == 7.0; }},
        {"star_fwhm", 1.5, [](const C& c) { return c.options.defect_detection.star_fwhm == 1.5; }},
    };
    check_changes(calibration_declaration(), calibrated, changes);
}

TEST_CASE("frame commands: Cosmetic Correction", "[frame_commands]") {
    using C = Written<CosmeticCorrectionOptions, CosmeticOutput>;
    const auto convert = [](const ParameterSet& parameters) {
        return C{cosmetic_correction_options(parameters), cosmetic_correction_output(parameters)};
    };
    ParameterSet defaults(cosmetic_correction_declaration());
    const C converted = convert(defaults);
    const CosmeticCorrectionOptions engine;
    CHECK(converted.options.detect == engine.detect);
    CHECK(converted.options.series == engine.series);
    CHECK(converted.options.detection.hot_sigma == engine.detection.hot_sigma);
    CHECK(converted.options.detection.cold_sigma == engine.detection.cold_sigma);
    CHECK(converted.options.detection.star_fwhm == engine.detection.star_fwhm);
    CHECK(converted.options.detection.cfa_star_test == engine.detection.cfa_star_test);
    CHECK(converted.options.neighbours == engine.neighbours);
    CHECK(converted.options.dark.hot_sigma == engine.dark.hot_sigma);
    CHECK(converted.options.dark.cold_sigma == engine.dark.cold_sigma);
    CHECK(converted.options.dark.hot_share == engine.dark.hot_share);
    CHECK(converted.options.dark.cold_share == engine.dark.cold_share);
    CHECK(converted.options.dark.column_sigma == engine.dark.column_sigma);
    CHECK(converted.options.dark_hot_level == engine.dark_hot_level);
    CHECK(converted.options.line_pattern.has_value() == engine.line_pattern.has_value());
    const CosmeticOutput engine_output;
    CHECK(converted.output.format == engine_output.format);
    CHECK(converted.output.sample_format == engine_output.sample_format);
    CHECK(converted.output.overwrite == engine_output.overwrite);
    CHECK(converted.output.stop_on_error == engine_output.stop_on_error);
    // The line pattern with its defaults is the engine's.
    defaults.set("line_pattern", true);
    REQUIRE(convert(defaults).options.line_pattern);
    CHECK(*convert(defaults).options.line_pattern == LinePatternOptions{});

    const std::vector<std::pair<std::string, ParameterValue>> lines{{"line_pattern", true}};
    const auto line = [](const C& c) -> const LinePatternOptions& {
        return *c.options.line_pattern;
    };
    const std::vector<Change<C>> changes{
        {"detect", false, [](const C& c) { return !c.options.detect; }},
        {"series", false, [](const C& c) { return !c.options.series; }},
        {"hot_sigma", 7.0, [](const C& c) { return c.options.detection.hot_sigma == 7.0; }},
        {"cold_sigma", 7.0, [](const C& c) { return c.options.detection.cold_sigma == 7.0; }},
        {"star_fwhm", 1.5, [](const C& c) { return c.options.detection.star_fwhm == 1.5; }},
        {"cfa_star_test", false, [](const C& c) { return !c.options.detection.cfa_star_test; }},
        {"neighbours", std::string(defect_neighbours_identifier(DefectNeighbours::cfa)),
         [](const C& c) { return c.options.neighbours == DefectNeighbours::cfa; }},
        {"dark_hot_sigma", 30.0, [](const C& c) { return c.options.dark.hot_sigma == 30.0; }},
        {"dark_cold_sigma", 30.0, [](const C& c) { return c.options.dark.cold_sigma == 30.0; }},
        {"dark_hot_share", 1.0, [](const C& c) { return c.options.dark.hot_share == 1.0 / 100.0; }},
        {"dark_cold_share", 1.0,
         [](const C& c) { return c.options.dark.cold_share == 1.0 / 100.0; }},
        {"dark_hot_level", 0.5, [](const C& c) { return c.options.dark_hot_level == 0.5; }},
        {"dark_column_sigma", 8.0, [](const C& c) { return c.options.dark.column_sigma == 8.0; }},
        {"line_pattern", true, [](const C& c) { return c.options.line_pattern.has_value(); }},
        {"line_lines", std::string(pattern_lines_identifier(PatternLines::rows)),
         [&](const C& c) { return line(c).lines == PatternLines::rows; }, lines},
        {"line_partial", false, [&](const C& c) { return !line(c).partial; }, lines},
        {"line_partial_limit", 12.0, [&](const C& c) { return line(c).partial_limit == 12.0; },
         lines},
        {"line_pieces", std::int64_t{4}, [&](const C& c) { return line(c).pieces == 4; }, lines},
        {"line_protection", 5.0, [&](const C& c) { return line(c).protection == 5.0; }, lines},
        {"line_scale", 128.0, [&](const C& c) { return line(c).background_scale == 128.0; }, lines},
        {"line_per_colour", false, [&](const C& c) { return !line(c).per_cfa_place; }, lines},
        {"file_format", choice_of("xisf"),
         [](const C& c) { return c.output.format == FileFormat::xisf; }},
        {"file_format", choice_of("fits"),
         [](const C& c) { return c.output.format == FileFormat::fits; }},
        {"sample_format", choice_of("uint16"),
         [](const C& c) { return c.output.sample_format == SampleFormat::uint16; }},
        {"sample_format", choice_of("uint32"),
         [](const C& c) { return c.output.sample_format == SampleFormat::uint32; }},
        {"overwrite", true, [](const C& c) { return c.output.overwrite; }},
        {"stop_on_error", true, [](const C& c) { return c.output.stop_on_error; }},
    };
    check_changes(cosmetic_correction_declaration(), convert, changes);
}

TEST_CASE("frame commands: Debayer", "[frame_commands]") {
    using C = Written<DebayerOptions, DebayerOutput>;
    const auto convert = [](const ParameterSet& parameters) {
        return C{debayer_options(parameters), debayer_output(parameters)};
    };
    const C converted = convert(ParameterSet(debayer_declaration()));
    const DebayerOptions engine;
    CHECK(converted.options.method == engine.method);
    CHECK(converted.options.pattern == engine.pattern);
    CHECK(converted.options.measure_noise == engine.measure_noise);
    const DebayerOutput engine_output;
    CHECK(converted.output.kind == engine_output.kind);
    CHECK(converted.output.format == engine_output.format);
    CHECK(converted.output.sample_format == engine_output.sample_format);
    CHECK(converted.output.overwrite == engine_output.overwrite);
    CHECK(converted.output.stop_on_error == engine_output.stop_on_error);

    const std::vector<Change<C>> changes{
        {"method", std::string(debayer_method_identifier(DebayerMethod::vng)),
         [](const C& c) { return c.options.method == DebayerMethod::vng; }},
        {"pattern", choice_of("GBRG"),
         [](const C& c) { return c.options.pattern == parse_cfa_pattern("GBRG"); }},
        {"output", std::string(debayer_output_identifier(DebayerOutputKind::both)),
         [](const C& c) { return c.output.kind == DebayerOutputKind::both; }},
        {"measure_noise", false, [](const C& c) { return !c.options.measure_noise; }},
        {"file_format", choice_of("xisf"),
         [](const C& c) { return c.output.format == FileFormat::xisf; }},
        {"sample_format", choice_of("uint16"),
         [](const C& c) { return c.output.sample_format == SampleFormat::uint16; }},
        {"overwrite", true, [](const C& c) { return c.output.overwrite; }},
        {"stop_on_error", true, [](const C& c) { return c.output.stop_on_error; }},
    };
    check_changes(debayer_declaration(), convert, changes);
}

TEST_CASE("frame commands: Star Alignment", "[frame_commands]") {
    using C = Written<RegistrationOptions, RegistrationOutput>;
    const std::filesystem::path marked = "marked.fits";
    const auto convert = [&](const ParameterSet& parameters) {
        return C{star_alignment_options(parameters, marked), star_alignment_output(parameters)};
    };
    const C converted = convert(ParameterSet(star_alignment_declaration()));
    const RegistrationOptions engine;
    // Automatic: the reference is chosen among the frames, the marked one is not taken.
    CHECK(converted.options.reference == engine.reference);
    CHECK(converted.options.detection.faintest == engine.detection.faintest);
    CHECK(converted.options.detection.largest == engine.detection.largest);
    CHECK(converted.options.matching.model == engine.matching.model);
    CHECK(converted.options.matching.distortion == engine.matching.distortion);
    CHECK(converted.options.matching.allow_mirrored == engine.matching.allow_mirrored);
    CHECK(converted.options.matching.minimum_pairs == engine.matching.minimum_pairs);
    CHECK(converted.options.matching.match_radius == engine.matching.match_radius);
    CHECK(converted.options.matching.scale_tolerance == engine.matching.scale_tolerance);
    CHECK(converted.options.align_channels == engine.align_channels);
    CHECK(converted.options.interpolation == engine.interpolation);
    CHECK(converted.options.ringing_limit == engine.ringing_limit);
    CHECK(converted.options.acceptance.minimum_stars == engine.acceptance.minimum_stars);
    CHECK(converted.options.acceptance.maximum_fwhm_ratio == engine.acceptance.maximum_fwhm_ratio);
    CHECK(converted.options.acceptance.maximum_elongation == engine.acceptance.maximum_elongation);
    CHECK(converted.options.acceptance.maximum_rms_residual ==
          engine.acceptance.maximum_rms_residual);
    const RegistrationOutput engine_output;
    CHECK(converted.output.write_images == engine_output.write_images);
    // The command writes the registration record beside the frames; the engine's default none.
    CHECK(converted.output.record == star_alignment_record_file);
    CHECK(engine_output.record.empty());
    CHECK(converted.output.format == engine_output.format);
    CHECK(converted.output.overwrite == engine_output.overwrite);

    const std::vector<Change<C>> changes{
        {"reference", choice_of("marked"),
         [&](const C& c) { return c.options.reference == marked; }},
        {"reference", choice_of("open_image"),
         [&](const C& c) { return c.options.reference == marked; }},
        {"faintest", 10.0, [](const C& c) { return c.options.detection.faintest == 10.0; }},
        {"largest", 32.0, [](const C& c) { return c.options.detection.largest == 32.0; }},
        {"model", choice_of("affine"),
         [](const C& c) { return c.options.matching.model == TransformModel::affine; }},
        {"distortion", true, [](const C& c) { return c.options.matching.distortion; }},
        {"align_channels", true, [](const C& c) { return c.options.align_channels; }},
        {"allow_mirrored", true, [](const C& c) { return c.options.matching.allow_mirrored; }},
        {"minimum_pairs", std::int64_t{12},
         [](const C& c) { return c.options.matching.minimum_pairs == 12; }},
        {"match_radius", 5.0, [](const C& c) { return c.options.matching.match_radius == 5.0; }},
        {"scale_tolerance", 0.3,
         [](const C& c) { return c.options.matching.scale_tolerance == 0.3; }},
        {"interpolation", choice_of("bilinear"),
         [](const C& c) { return c.options.interpolation == find_interpolation("bilinear"); }},
        {"ringing_limit", 0.6, [](const C& c) { return c.options.ringing_limit == 0.6; }},
        {"minimum_stars", std::int64_t{50},
         [](const C& c) { return c.options.acceptance.minimum_stars == 50; }},
        {"maximum_fwhm_ratio", 1.5,
         [](const C& c) { return c.options.acceptance.maximum_fwhm_ratio == 1.5; }},
        {"maximum_elongation", 1.3,
         [](const C& c) { return c.options.acceptance.maximum_elongation == 1.3; }},
        {"maximum_rms", 0.5,
         [](const C& c) { return c.options.acceptance.maximum_rms_residual == 0.5; }},
        {"output", choice_of("images"), [](const C& c) { return c.output.record.empty(); }},
        {"output", choice_of("record"), [](const C& c) { return !c.output.write_images; }},
        {"format", choice_of("fits"),
         [](const C& c) { return c.output.format == FileFormat::fits; }},
        {"overwrite", true, [](const C& c) { return c.output.overwrite; }},
    };
    // The open image is written to a file by the program that holds it, which passes that file.
    check_changes(star_alignment_declaration(), convert, changes, {"reference_image"});
}

TEST_CASE("frame commands: Local Normalisation", "[frame_commands]") {
    const std::filesystem::path folder = "normalised";
    const std::filesystem::path reference = "reference.xisf";
    const auto convert = [&](const ParameterSet& parameters) {
        return local_normalisation_options(parameters, folder, reference);
    };
    const LocalNormalisationOptions options =
        convert(ParameterSet(local_normalisation_declaration()));
    const LocalNormalisationOptions engine;
    CHECK(options.reference == engine.reference);
    CHECK(options.reference_file == engine.reference_file);
    CHECK(options.reference_frames == engine.reference_frames);
    CHECK(options.reference_criterion == engine.reference_criterion);
    CHECK(options.scale == engine.scale);
    CHECK(options.samples_per_scale == engine.samples_per_scale);
    CHECK(options.match_brightness == engine.match_brightness);
    CHECK(options.outlier_rejection == engine.outlier_rejection);
    CHECK(options.frame_threshold == engine.frame_threshold);
    CHECK(options.reference_threshold == engine.reference_threshold);
    CHECK(options.hot_pixel_radius == engine.hot_pixel_radius);
    CHECK(options.faintest_star_snr == engine.faintest_star_snr);
    CHECK(options.rejection_limit == engine.rejection_limit);
    CHECK(options.stars.growth == engine.stars.growth);
    CHECK(options.stars.most_stars == engine.stars.most_stars);
    CHECK(options.stars.saturation_level == engine.stars.saturation_level);
    CHECK(options.least_stars == engine.least_stars);
    CHECK(options.unmeasured_scale == engine.unmeasured_scale);
    CHECK(options.lowest_usable == engine.lowest_usable);
    CHECK(options.highest_usable == engine.highest_usable);
    CHECK(options.fill_spacing == engine.fill_spacing);
    CHECK(options.write_normalised_frames == engine.write_normalised_frames);
    CHECK(options.truncate == engine.truncate);
    CHECK(options.overwrite == engine.overwrite);
    CHECK(options.reference_output == engine.reference_output);
    // The folder is the caller's.
    CHECK(options.output_directory == folder);

    using C = LocalNormalisationOptions;
    std::size_t other_scale = local_normalisation_scales().front();
    if (static_cast<double>(other_scale) == engine.scale) {
        other_scale = local_normalisation_scales().back();
    }
    const std::vector<Change<C>> changes{
        {"reference", choice_of("file"), [&](const C& c) { return c.reference_file == reference; }},
        {"reference", choice_of("best_frame"),
         [](const C& c) { return c.reference == NormalisationReference::best_frame; }},
        {"reference_frames", std::int64_t{40}, [](const C& c) { return c.reference_frames == 40; }},
        {"reference_criterion", choice_of("psf_signal_weight"),
         [](const C& c) { return c.reference_criterion == ReferenceCriterion::psf_signal_weight; }},
        {"reference_criterion", choice_of("stars"),
         [](const C& c) { return c.reference_criterion == ReferenceCriterion::stars; }},
        {"scale", std::to_string(other_scale),
         [&](const C& c) { return c.scale == static_cast<double>(other_scale); }},
        {"samples_per_scale", std::int64_t{4}, [](const C& c) { return c.samples_per_scale == 4; }},
        {"match_brightness", false, [](const C& c) { return !c.match_brightness; }},
        {"outlier_rejection", false, [](const C& c) { return !c.outlier_rejection; }},
        {"frame_threshold", 5.0, [](const C& c) { return c.frame_threshold == 5.0; }},
        {"reference_threshold", 5.0, [](const C& c) { return c.reference_threshold == 5.0; }},
        {"hot_pixel_radius", std::int64_t{1}, [](const C& c) { return c.hot_pixel_radius == 1; }},
        {"faintest_star_snr", 20.0, [](const C& c) { return c.faintest_star_snr == 20.0; }},
        {"rejection_limit", 0.5, [](const C& c) { return c.rejection_limit == 0.5; }},
        {"growth", 1.5, [](const C& c) { return c.stars.growth == 1.5; }},
        {"most_stars", std::int64_t{1000}, [](const C& c) { return c.stars.most_stars == 1000; }},
        {"saturation", 0.5, [](const C& c) { return c.stars.saturation_level == 0.5; }},
        {"least_stars", std::int64_t{20}, [](const C& c) { return c.least_stars == 20; }},
        {"unmeasured_scale", choice_of("mark_invalid"),
         [](const C& c) { return c.unmeasured_scale == unmeasured_scale_from("mark_invalid"); }},
        {"lowest_usable", 0.001, [](const C& c) { return c.lowest_usable == 0.001; }},
        {"highest_usable", 0.9, [](const C& c) { return c.highest_usable == 0.9; }},
        {"fill_spacing", std::int64_t{16}, [](const C& c) { return c.fill_spacing == 16; }},
        {"normalised_frames", true, [](const C& c) { return c.write_normalised_frames; }},
        {"truncate", false, [](const C& c) { return !c.truncate; }},
        {"save_reference", true,
         [&](const C& c) {
             return c.reference_output == folder / local_normalisation_reference_file;
         }},
        {"overwrite", true, [](const C& c) { return c.overwrite; }},
    };
    check_changes(local_normalisation_declaration(), convert, changes);
}

namespace {

/// The changes of the parameters Integration and Drizzle Integration share, on the integration's
/// options that get reaches.
template <typename Converted>
std::vector<Change<Converted>>
shared_integration_changes(std::function<const IntegrationOptions&(const Converted&)> get) {
    using C = Converted;
    return {
        {"normalisation", choice_of("additive"),
         [=](const C& c) {
             return get(c).output_normalisation == IntegrationNormalisation::additive;
         }},
        {"rejection_normalisation", choice_of("multiplicative"),
         [=](const C& c) {
             return get(c).rejection_normalisation == IntegrationNormalisation::multiplicative;
         }},
        {"scale_estimator", choice_of("average_absolute_deviation"),
         [=](const C& c) {
             return get(c).scale_estimator == scale_estimator_from("average_absolute_deviation");
         }},
        {"rejection", choice_of("percentile_clipping"),
         [=](const C& c) {
             return get(c).rejection == integration_rejection_from("percentile_clipping");
         }},
        {"sigma_low", 2.5, [=](const C& c) { return get(c).sigma_low == 2.5; }},
        {"sigma_high", 2.5, [=](const C& c) { return get(c).sigma_high == 2.5; }},
        {"winsorisation_cutoff", 8.0,
         [=](const C& c) { return get(c).winsorisation_cutoff == 8.0; }},
        {"linear_fit_low", 3.0, [=](const C& c) { return get(c).linear_fit_low == 3.0; }},
        {"linear_fit_high", 3.0, [=](const C& c) { return get(c).linear_fit_high == 3.0; }},
        {"esd_outliers", 0.2, [=](const C& c) { return get(c).esd_outliers == 0.2; }},
        {"esd_significance", 0.01, [=](const C& c) { return get(c).esd_significance == 0.01; }},
        {"esd_low_relaxation", 2.0, [=](const C& c) { return get(c).esd_low_relaxation == 2.0; }},
        {"min_max_low", std::int64_t{2}, [=](const C& c) { return get(c).min_max_low == 2; }},
        {"min_max_high", std::int64_t{3}, [=](const C& c) { return get(c).min_max_high == 3; }},
        {"percentile_low", 0.4, [=](const C& c) { return get(c).percentile_low == 0.4; }},
        {"percentile_high", 0.3, [=](const C& c) { return get(c).percentile_high == 0.3; }},
        {"sensor_gain", 2.0, [=](const C& c) { return get(c).sensor_gain == 2.0; }},
        {"sensor_gain_from_header", true,
         [=](const C& c) { return get(c).sensor_gain_from_header; }},
        {"sensor_read_noise", 3.0, [=](const C& c) { return get(c).sensor_read_noise == 3.0; }},
        {"sensor_scale_noise", 0.01, [=](const C& c) { return get(c).sensor_scale_noise == 0.01; }},
        {"sensor_full_scale", 4095.0,
         [=](const C& c) { return get(c).sensor_full_scale == 4095.0; }},
        {"clip", choice_of("low"),
         [=](const C& c) { return get(c).clip_low && !get(c).clip_high; }},
        {"clip", choice_of("high"),
         [=](const C& c) { return !get(c).clip_low && get(c).clip_high; }},
        {"range", choice_of("both"),
         [=](const C& c) { return get(c).range_low && get(c).range_high; }},
        {"range", choice_of("high"),
         [=](const C& c) { return !get(c).range_low && get(c).range_high; }},
        {"range", choice_of("none"),
         [=](const C& c) { return !get(c).range_low && !get(c).range_high; }},
        {"range_low", 0.01, [=](const C& c) { return get(c).range_low_limit == 0.01; }},
        {"range_high", 0.9, [=](const C& c) { return get(c).range_high_limit == 0.9; }},
        {"weight_formula", choice_of("stars / fwhm"),
         [=](const C& c) { return get(c).weight_formula == "stars / fwhm"; }},
        {"weights", choice_of("stored"),
         [=](const C& c) { return get(c).weighting == IntegrationWeighting::stored; }},
        {"weights", choice_of("snr"),
         [=](const C& c) { return get(c).weighting == integration_weighting_from("snr"); }},
        {"minimum_weight", 0.1, [=](const C& c) { return get(c).minimum_weight == 0.1; }},
        {"weight_overshoot", choice_of("median"),
         [=](const C& c) { return get(c).weight_overshoot == WeightOvershoot::median; }},
        {"weight_overshoot", choice_of("leave_out"),
         [=](const C& c) { return get(c).weight_overshoot == WeightOvershoot::leave_out; }},
        {"weight_overshoot_limit", 5.0,
         [=](const C& c) { return get(c).weight_overshoot_limit == 5.0; }},
        {"crop_to_common_area", true, [=](const C& c) { return get(c).crop_to_common_area; }},
        {"common_area_share", 0.8, [=](const C& c) { return get(c).common_area_share == 0.8; }},
        {"reference", choice_of("best"),
         [=](const C& c) { return get(c).reference_highest_weight; }},
    };
}

void check_integration_defaults(const IntegrationOptions& options,
                                const IntegrationOptions& engine) {
    CHECK(options.combination == engine.combination);
    CHECK(options.output_normalisation == engine.output_normalisation);
    CHECK(options.rejection_normalisation == engine.rejection_normalisation);
    CHECK(options.scale_estimator == engine.scale_estimator);
    CHECK(options.reference_frame == engine.reference_frame);
    CHECK(options.reference_highest_weight == engine.reference_highest_weight);
    CHECK(options.weighting == engine.weighting);
    CHECK(options.minimum_weight == engine.minimum_weight);
    CHECK(options.weight_overshoot == engine.weight_overshoot);
    CHECK(options.weight_overshoot_limit == engine.weight_overshoot_limit);
    CHECK(options.rejection == engine.rejection);
    CHECK(options.sigma_low == engine.sigma_low);
    CHECK(options.sigma_high == engine.sigma_high);
    CHECK(options.min_max_low == engine.min_max_low);
    CHECK(options.min_max_high == engine.min_max_high);
    CHECK(options.percentile_low == engine.percentile_low);
    CHECK(options.percentile_high == engine.percentile_high);
    CHECK(options.clip_low == engine.clip_low);
    CHECK(options.clip_high == engine.clip_high);
    CHECK(options.sensor_gain == engine.sensor_gain);
    CHECK(options.sensor_gain_from_header == engine.sensor_gain_from_header);
    CHECK(options.sensor_read_noise == engine.sensor_read_noise);
    CHECK(options.sensor_scale_noise == engine.sensor_scale_noise);
    CHECK(options.sensor_full_scale == engine.sensor_full_scale);
    CHECK(options.winsorisation_cutoff == engine.winsorisation_cutoff);
    CHECK(options.linear_fit_low == engine.linear_fit_low);
    CHECK(options.linear_fit_high == engine.linear_fit_high);
    CHECK(options.esd_outliers == engine.esd_outliers);
    CHECK(options.esd_significance == engine.esd_significance);
    CHECK(options.esd_low_relaxation == engine.esd_low_relaxation);
    CHECK(options.large_scale_low == engine.large_scale_low);
    CHECK(options.large_scale_high == engine.large_scale_high);
    CHECK(options.large_scale_low_layers == engine.large_scale_low_layers);
    CHECK(options.large_scale_low_growth == engine.large_scale_low_growth);
    CHECK(options.large_scale_high_layers == engine.large_scale_high_layers);
    CHECK(options.large_scale_high_growth == engine.large_scale_high_growth);
    CHECK(options.range_low == engine.range_low);
    CHECK(options.range_low_limit == engine.range_low_limit);
    CHECK(options.range_high == engine.range_high);
    CHECK(options.range_high_limit == engine.range_high_limit);
    CHECK(options.map_range_rejection == engine.map_range_rejection);
    CHECK(options.common_area_share == engine.common_area_share);
    CHECK(options.crop_to_common_area == engine.crop_to_common_area);
    CHECK(options.region.has_value() == engine.region.has_value());
    CHECK(options.local_rejection == engine.local_rejection);
    CHECK(options.local_output == engine.local_output);
    CHECK(options.local_fallback == engine.local_fallback);
    CHECK(options.weight_keyword == engine.weight_keyword);
}

} // namespace

TEST_CASE("frame commands: Integration", "[frame_commands]") {
    const IntegrationOptions options = integration_options(ParameterSet(integration_declaration()));
    const IntegrationOptions engine;
    check_integration_defaults(options, engine);
    CHECK(options.rejection_maps == engine.rejection_maps);
    CHECK(options.evaluate_noise == engine.evaluate_noise);

    using C = IntegrationOptions;
    std::vector<Change<C>> changes =
        shared_integration_changes<C>([](const C& c) -> const C& { return c; });
    const std::vector<std::pair<std::string, ParameterValue>> rectangle{
        {"region", choice_of("rectangle")}};
    const Change<C> own[]{
        {"combination", choice_of("median"),
         [](const C& c) { return c.combination == IntegrationCombination::median; }},
        {"normalisation", choice_of("local"),
         [](const C& c) { return c.output_normalisation == IntegrationNormalisation::local; }},
        {"local_rejection", false, [](const C& c) { return !c.local_rejection; }},
        {"local_output", false, [](const C& c) { return !c.local_output; }},
        {"local_fallback", true, [](const C& c) { return c.local_fallback; }},
        {"large_scale", choice_of("low"),
         [](const C& c) { return c.large_scale_low && !c.large_scale_high; }},
        {"large_scale", choice_of("high"),
         [](const C& c) { return !c.large_scale_low && c.large_scale_high; }},
        {"large_scale", choice_of("both"),
         [](const C& c) { return c.large_scale_low && c.large_scale_high; }},
        {"large_scale_low_layers", std::int64_t{4},
         [](const C& c) { return c.large_scale_low_layers == 4; }},
        {"large_scale_low_growth", std::int64_t{5},
         [](const C& c) { return c.large_scale_low_growth == 5; }},
        {"large_scale_high_layers", std::int64_t{4},
         [](const C& c) { return c.large_scale_high_layers == 4; }},
        {"large_scale_high_growth", std::int64_t{5},
         [](const C& c) { return c.large_scale_high_growth == 5; }},
        {"rejection_maps", false, [](const C& c) { return !c.rejection_maps; }},
        {"map_range_rejection", false, [](const C& c) { return !c.map_range_rejection; }},
        {"evaluate_noise", false, [](const C& c) { return !c.evaluate_noise; }},
        {"region", choice_of("rectangle"),
         [](const C& c) {
             return c.region && c.region->x == 0 && c.region->y == 0 && c.region->width == 1024 &&
                    c.region->height == 1024;
         }},
        {"region_x", std::int64_t{10}, [](const C& c) { return c.region->x == 10; }, rectangle},
        {"region_y", std::int64_t{20}, [](const C& c) { return c.region->y == 20; }, rectangle},
        {"region_width", std::int64_t{300}, [](const C& c) { return c.region->width == 300; },
         rectangle},
        {"region_height", std::int64_t{400}, [](const C& c) { return c.region->height == 400; },
         rectangle},
    };
    changes.insert(changes.end(), std::begin(own), std::end(own));
    // Where the local normalisation data lie is read by the caller, which loads them.
    check_changes(integration_declaration(), integration_options, changes, {"local_normalisation"});
}

TEST_CASE("frame commands: Drizzle Integration", "[frame_commands]") {
    const DrizzleOptions options =
        drizzle_integration_options(ParameterSet(drizzle_integration_declaration()));
    const DrizzleOptions engine;
    CHECK(options.scale == engine.scale);
    CHECK(options.drop_shrink == engine.drop_shrink);
    CHECK(options.kernel == engine.kernel);
    CHECK(options.rejection_tolerance == engine.rejection_tolerance);
    CHECK(options.grow_rejection == engine.grow_rejection);
    CHECK(options.weight_map == engine.weight_map);
    check_integration_defaults(options.integration, engine.integration);
    // Drizzle writes no rejection maps and evaluates no noise of its result.
    CHECK_FALSE(options.integration.rejection_maps);
    CHECK_FALSE(options.integration.evaluate_noise);
    CHECK(engine.integration.rejection_maps);
    CHECK(engine.integration.evaluate_noise);

    using C = DrizzleOptions;
    std::vector<Change<C>> changes = shared_integration_changes<C>(
        [](const C& c) -> const IntegrationOptions& { return c.integration; });
    const Change<C> own[]{
        {"scale", 4.0, [](const C& c) { return c.scale == 4.0; }},
        {"drop_shrink", 0.5, [](const C& c) { return c.drop_shrink == 0.5; }},
        {"kernel", choice_of("gaussian"),
         [](const C& c) { return c.kernel == drizzle_kernel_from("gaussian"); }},
        {"kernel", choice_of("circular"),
         [](const C& c) { return c.kernel == DrizzleKernel::circular; }},
        {"rejection_tolerance", 1.5, [](const C& c) { return c.rejection_tolerance == 1.5; }},
        {"grow_rejection", false, [](const C& c) { return !c.grow_rejection; }},
        {"weight_map", false, [](const C& c) { return !c.weight_map; }},
    };
    changes.insert(changes.end(), std::begin(own), std::end(own));
    // Whether the result is opened and whether an existing output file may be replaced are the
    // caller's.
    check_changes(drizzle_integration_declaration(), drizzle_integration_options, changes,
                  {"open_result", "overwrite"});
}

TEST_CASE("frame commands: Plate Solve", "[frame_commands]") {
    const PlateSolveSettings settings =
        plate_solve_settings(ParameterSet(plate_solve_declaration()));
    CHECK(settings.scale == PlateSolveSettings::Scale::image);
    CHECK_FALSE(settings.pixel_scale);
    CHECK(settings.search_radius == PlateSolveLimits{}.search_radius);
    CHECK(settings.options.distortion_order == PlateSolveOptions{}.distortion_order);
    CHECK(settings.blind == BlindSolveMode::when_needed);

    using C = PlateSolveSettings;
    const std::vector<std::pair<std::string, ParameterValue>> pixel{
        {"scale", choice_of("pixel_scale")}};
    const std::vector<std::pair<std::string, ParameterValue>> optics{
        {"scale", choice_of("optics")}};
    const std::vector<Change<C>> changes{
        {"scale", choice_of("unknown"), [](const C& c) { return c.scale == C::Scale::unknown; }},
        {"scale", choice_of("pixel_scale"),
         [](const C& c) { return c.scale == C::Scale::given && c.pixel_scale == 1.0; }},
        {"scale", choice_of("optics"),
         [](const C& c) {
             return c.scale == C::Scale::given && c.pixel_scale == pixel_scale_of(500.0, 3.76);
         }},
        {"pixel_scale", 2.5, [](const C& c) { return c.pixel_scale == 2.5; }, pixel},
        {"focal_length", 1000.0,
         [](const C& c) { return c.pixel_scale == pixel_scale_of(1000.0, 3.76); }, optics},
        {"pixel_size", 5.0, [](const C& c) { return c.pixel_scale == pixel_scale_of(500.0, 5.0); },
         optics},
        {"search_radius", 5.0, [](const C& c) { return c.search_radius == 5.0; }},
        {"distortion_order", choice_of("none"),
         [](const C& c) { return c.options.distortion_order == 0; }},
        {"distortion_order", choice_of("order_5"),
         [](const C& c) { return c.options.distortion_order == 5; }},
        {"blind", choice_of("off"), [](const C& c) { return c.blind == BlindSolveMode::off; }},
        {"blind", choice_of("always"),
         [](const C& c) { return c.blind == BlindSolveMode::always; }},
    };
    check_changes(plate_solve_declaration(), plate_solve_settings, changes);
}

TEST_CASE("frame commands: Masters", "[frame_commands]") {
    const FrameCombinationOptions options = masters_options(ParameterSet(masters_declaration()));
    const FrameCombinationOptions engine;
    CHECK(options.rejection == engine.rejection);
    CHECK(options.sigma_low == engine.sigma_low);
    CHECK(options.sigma_high == engine.sigma_high);
    CHECK(options.min_max_low == engine.min_max_low);
    CHECK(options.min_max_high == engine.min_max_high);
    CHECK(options.percentile_low == engine.percentile_low);
    CHECK(options.percentile_high == engine.percentile_high);

    using C = FrameCombinationOptions;
    const std::vector<Change<C>> changes{
        {"rejection", choice_of("robust_sigma_clipping"),
         [](const C& c) {
             return c.rejection == frame_rejection_from_identifier("robust_sigma_clipping");
         }},
        {"sigma_low", 2.5, [](const C& c) { return c.sigma_low == 2.5; }},
        {"sigma_high", 2.5, [](const C& c) { return c.sigma_high == 2.5; }},
        {"min_max_low", std::int64_t{2}, [](const C& c) { return c.min_max_low == 2; }},
        {"min_max_high", std::int64_t{3}, [](const C& c) { return c.min_max_high == 3; }},
        {"percentile_low", 0.4, [](const C& c) { return c.percentile_low == 0.4; }},
        {"cfa_sites", false, [](const C& c) { return !c.cfa_sites; }},
        {"large_scale_flats", true, [](const C& c) { return c.large_scale_flats; }},
        {"percentile_high", 0.3, [](const C& c) { return c.percentile_high == 0.3; }},
    };
    check_changes(masters_declaration(), masters_options, changes);

    // Integration's method of the same arithmetic has another identifier and the same name.
    const auto label = [](const ProcessDeclaration& declaration, const char* identifier) {
        const auto& choices =
            std::get<ChoiceParameter>(declaration.find_parameter("rejection")->kind).options;
        const auto found = std::find_if(choices.begin(), choices.end(), [&](const auto& option) {
            return option.identifier == identifier;
        });
        REQUIRE(found != choices.end());
        const std::string text = found->label;
        return text.substr(text.find(':') + 1);
    };
    CHECK(label(masters_declaration(), "winsorised_sigma_clipping") ==
          "Robust winsorised sigma clipping");
    CHECK(label(integration_declaration(), "robust_winsorised_sigma_clipping") ==
          label(masters_declaration(), "winsorised_sigma_clipping"));
}
