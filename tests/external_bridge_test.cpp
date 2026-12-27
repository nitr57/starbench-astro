// SPDX-License-Identifier: GPL-3.0-or-later

// The bridges to external tools and what is around them, driven with the fake tool instead of
// the real programs: the declarations, finding the programs and their versions, the reader of
// JSON events, the exchange of files, every bridge's command line and result, progress, every
// failure with its message, the time limit, cancellation, the history (results are kept, never
// computed again) and the document's refusals. The exchange folder is gone after every run.
//
// A test of the real programs runs only when STARBENCH_REAL_TOOL_TESTS names them (see the last
// test case).

#include "external_test_support.h"
#include "test_support.h"

#include "external/bridge.h"
#include "external/exchange.h"
#include "external/graphics_turn.h"
#include "external/json.h"

#include <starbench/document.h>
#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>
#include <starbench/flux_scale.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/sample_range.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::Document;
using starbench::ExecutionContext;
using starbench::ExternalToolSource;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::StateLocation;
using starbench::test::FakeTool;
using starbench::test::file_lines;
using starbench::test::identical;
using starbench::test::varied_image;

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

std::vector<const Process*> bridges() {
    std::vector<const Process*> result;
    for (const Process* each : starbench::all_processes()) {
        if (!each->declaration().external_tool.empty()) {
            result.push_back(each);
        }
    }
    return result;
}

/// An image a bridge accepts: big enough for StarNet2 with upsampling, with NaN, infinities and
/// samples outside 0..1 among the others, and header keywords.
Image test_image(std::size_t channels, unsigned seed = 3) {
    Image image = varied_image(260, 258, channels, seed);
    starbench::test::add_special_values(image, seed);
    return image;
}

/// What the fake tool makes of an input: 0.5 x input + offset per sample, of the input as the
/// bridge hands it over (limited to 0..1 with NaN as 0, for tools that need that).
Image expected(const Image& input, float offset, bool limited) {
    Image result = input;
    for (float& sample : result.samples()) {
        float value = sample;
        if (limited) {
            value = std::isnan(value) ? 0.0F : std::clamp(value, 0.0F, 1.0F);
        }
        sample = 0.5F * value + offset;
    }
    return result;
}

bool empty_directory(const std::filesystem::path& directory) {
    return std::filesystem::is_empty(directory);
}

/// The arguments of the last run, with the exchange directory replaced by "<x>" and the random
/// part of the folder's name by "<folder>".
std::vector<std::string> arguments_of(const FakeTool& tool) {
    std::vector<std::string> lines = file_lines(tool.notes_directory() / "args");
    const std::string directory = starbench::detail::path_argument(tool.exchange_directory());
    for (std::string& line : lines) {
        auto found = line.find(directory);
        if (found == std::string::npos) {
            continue;
        }
        const auto rest = line.find_first_of("/\\", found + directory.size() + 1);
        line = "<folder>" + (rest == std::string::npos ? std::string() : line.substr(rest));
        std::replace(line.begin(), line.end(), '\\', '/');
    }
    return lines;
}

std::string notes_options(const FakeTool& tool, const std::string& more = {}) {
    std::string options = "args=" + (tool.notes_directory() / "args").string() +
                          ",count=" + (tool.notes_directory() / "count").string();
    return more.empty() ? options : options + "," + more;
}

std::size_t runs(const FakeTool& tool) {
    return file_lines(tool.notes_directory() / "count").size();
}

/// An image DeepSNR accepts: at least 512 x 512 pixels, with special values among the others as
/// in test_image.
Image deepsnr_image(std::size_t channels, unsigned seed = 3) {
    Image image = varied_image(512, 520, channels, seed);
    starbench::test::add_special_values(image, seed);
    return image;
}

/// Applies a bridge to the image that must fail and returns its message; checks that the image
/// and the exchange directory are as they were.
std::string failure_on(const Process& bridge, const ParameterSet& parameters, const FakeTool& tool,
                       const Image& original) {
    Image image = original;
    std::string message;
    try {
        bridge.apply(image, parameters);
        FAIL("the bridge did not fail");
    } catch (const ProcessCancelled&) {
        FAIL("the bridge was cancelled");
    } catch (const ProcessError& error) {
        message = error.what();
    }
    CHECK(identical(image, original));
    CHECK(empty_directory(tool.exchange_directory()));
    return message;
}

/// The same with test_image.
std::string failure(const Process& bridge, const ParameterSet& parameters, const FakeTool& tool,
                    std::size_t channels = 3) {
    return failure_on(bridge, parameters, tool, test_image(channels));
}

/// The time limit, set for one test.
class TimeLimit {
  public:
    explicit TimeLimit(double seconds) : old_(starbench::external_time_limit()) {
        starbench::set_external_time_limit(seconds);
    }
    TimeLimit(const TimeLimit&) = delete;
    TimeLimit& operator=(const TimeLimit&) = delete;
    TimeLimit(TimeLimit&&) = delete;
    TimeLimit& operator=(TimeLimit&&) = delete;
    ~TimeLimit() { starbench::set_external_time_limit(old_); }

  private:
    double old_;
};

} // namespace

// --- Declarations ------------------------------------------------------------------------------

TEST_CASE("external tools: the bridges are processes of their tool that are not repeatable",
          "[external]") {
    const std::vector<const Process*> all = bridges();
    std::set<std::string> identifiers;
    for (const Process* bridge : all) {
        identifiers.insert(bridge->declaration().identifier);
    }
    CHECK(identifiers == std::set<std::string>{"deepsnr_noise_reduction",
                                               "graxpert_background_extraction",
                                               "graxpert_denoising", "rc_astro_deconvolution",
                                               "rc_astro_noise_reduction", "rc_astro_star_removal",
                                               "siril_denoise", "siril_green_noise_removal",
                                               "siril_unclip_stars", "starnet_star_removal"});
    // The names of the execution options of the Python functions and the command line.
    const std::set<std::string> reserved{"image",           "device", "threads", "progress",
                                         "max_tile_pixels", "input",  "output"};
    for (const Process* bridge : all) {
        const starbench::ProcessDeclaration& declaration = bridge->declaration();
        CAPTURE(declaration.identifier);
        const starbench::ExternalToolDescription* tool =
            starbench::find_external_tool(declaration.external_tool);
        REQUIRE(tool != nullptr);
        CHECK_FALSE(declaration.repeatable);
        CHECK(declaration.keeps_size);
        CHECK_FALSE(declaration.gpu.has_value());
        CHECK_THAT(declaration.description, ContainsSubstring("not part of Starbench"));
        CHECK_THAT(declaration.summary, ContainsSubstring("you install"));
        CHECK_THAT(declaration.description, ContainsSubstring("history keeps the result"));
        CHECK(declaration.identifier.starts_with(declaration.external_tool + "_"));
        for (const auto& parameter : declaration.parameters) {
            CHECK_FALSE(reserved.contains(parameter.identifier));
        }
    }
    // The processes of Starbench itself are repeatable and name no tool.
    for (const Process* each : starbench::all_processes()) {
        CAPTURE(each->declaration().identifier);
        if (!each->declaration().external_tool.empty()) {
            continue;
        }
        CHECK(each->declaration().repeatable);
        CHECK(each->unavailable_reason() == std::nullopt);
    }
    CHECK(starbench::ProcessDeclaration{}.repeatable);
}

TEST_CASE("external tools: the list of tools", "[external]") {
    std::vector<std::string> identifiers;
    for (const auto& tool : starbench::external_tools()) {
        identifiers.push_back(tool.identifier);
        CAPTURE(tool.identifier);
        CHECK_FALSE(tool.name.empty());
        CHECK_THAT(tool.origin, ContainsSubstring("not part of Starbench"));
        CHECK(tool.website.starts_with("https://"));
        CHECK(tool.environment_variable.starts_with("STARBENCH_"));
        CHECK_FALSE(tool.program_names.empty());
        CHECK(starbench::find_external_tool(tool.identifier) == &tool);
    }
    CHECK(identifiers == std::vector<std::string>{"graxpert", "starnet", "siril", "rc_astro",
                                                  "deepsnr", "skyshot", "python"});
    CHECK(starbench::find_external_tool("nothing") == nullptr);
    CHECK_THROWS_AS(starbench::external_tool_status("nothing"), std::invalid_argument);
    CHECK_THROWS_AS(starbench::set_external_tool_path("nothing", "x"), std::invalid_argument);
}

// --- Finding the programs --------------------------------------------------------------------

TEST_CASE("external tools: a tool that is not found makes its bridges unavailable before they run",
          "[external]") {
    REQUIRE_FALSE(starbench::external_tool_discovery());
    for (const auto& tool : starbench::external_tools()) {
        starbench::test::unset_environment(tool.environment_variable);
        starbench::set_external_tool_path(tool.identifier, {});
    }
    for (const Process* bridge : bridges()) {
        const starbench::ProcessDeclaration& declaration = bridge->declaration();
        CAPTURE(declaration.identifier);
        const starbench::ExternalToolDescription& tool =
            *starbench::find_external_tool(declaration.external_tool);
        const auto reason = bridge->unavailable_reason();
        REQUIRE(reason.has_value());
        CHECK_THAT(*reason, ContainsSubstring(tool.name + " was not found"));
        CHECK_THAT(*reason, ContainsSubstring("not part of Starbench"));
        CHECK_THAT(*reason, ContainsSubstring(tool.website));
        CHECK_THAT(*reason, ContainsSubstring("--external-tool " + tool.identifier + "="));
        CHECK_THAT(*reason, ContainsSubstring(tool.environment_variable));
        CHECK_THAT(*reason, ContainsSubstring("External Tools"));
        const Image original = test_image(3);
        Image image = original;
        CHECK_THROWS_MATCHES(bridge->apply(image, bridge->default_parameters()), ProcessError,
                             MessageMatches(ContainsSubstring(tool.name + " was not found")));
        CHECK(identical(image, original));
    }

    // A path that is set but names no program: not found, with that path, and nothing else is
    // tried in its place.
    FakeTool fake("graxpert", "unavailable");
    fake.set_options(notes_options(fake));
    const std::filesystem::path missing = fake.notes_directory() / "no-such-program";
    starbench::set_external_tool_path("graxpert", missing);
    starbench::test::set_environment("STARBENCH_GRAXPERT",
                                     starbench::test::fake_tool_program().string());
    starbench::ExternalToolStatus status = starbench::external_tool_status("graxpert");
    CHECK_FALSE(status.found);
    CHECK(status.source == ExternalToolSource::setting);
    CHECK_THAT(status.problem, ContainsSubstring("is not an executable file"));
    CHECK_THAT(status.problem, ContainsSubstring("no-such-program"));
    const Process& bridge = process("graxpert_background_extraction");
    CHECK_THAT(failure(bridge, bridge.default_parameters(), fake),
               ContainsSubstring("is not an executable file"));
    // The program never ran.
    CHECK(runs(fake) == 0);

    // The environment variable comes next; the same holds for it.
    starbench::set_external_tool_path("graxpert", {});
    status = starbench::external_tool_status("graxpert");
    CHECK(status.found);
    CHECK(status.source == ExternalToolSource::environment);
    CHECK(std::filesystem::equivalent(status.program, starbench::test::fake_tool_program()));
    starbench::test::set_environment("STARBENCH_GRAXPERT", missing.string());
    status = starbench::external_tool_status("graxpert");
    CHECK_FALSE(status.found);
    CHECK(status.source == ExternalToolSource::environment);
    CHECK_THAT(status.problem, ContainsSubstring("STARBENCH_GRAXPERT"));
    starbench::test::unset_environment("STARBENCH_GRAXPERT");

    // A directory is no program either.
    starbench::set_external_tool_path("graxpert", fake.notes_directory());
    CHECK_FALSE(starbench::external_tool_status("graxpert").found);
    starbench::set_external_tool_path("graxpert", starbench::test::fake_tool_program());
    CHECK(starbench::external_tool_path("graxpert") == starbench::test::fake_tool_program());
    status = starbench::external_tool_status("graxpert");
    CHECK(status.found);
    CHECK(status.source == ExternalToolSource::setting);
    CHECK(bridge.unavailable_reason() == std::nullopt);
}

TEST_CASE("external tools: the version probe runs the program once and is kept", "[external]") {
    for (const auto& tool : starbench::external_tools()) {
        CAPTURE(tool.identifier);
        FakeTool fake(tool.identifier, "probe-" + tool.identifier);
        // A copy of its own, which no other test probed.
        const auto folder = fake.notes_directory() / tool.identifier;
        std::filesystem::create_directories(folder);
        const auto copy = folder / "copy";
        std::filesystem::copy_file(starbench::test::fake_tool_program(), copy);
        starbench::set_external_tool_path(tool.identifier, copy);
        if (tool.needs_licence_acceptance) {
            const auto terms = folder / "LICENSE.txt";
            starbench::test::write_file(terms, "Copy test terms");
            starbench::accept_external_tool_licence(
                starbench::external_tool_agreement(tool.identifier, terms));
        }
        // Finding does not run the program, so the version is not known yet.
        CHECK_FALSE(starbench::external_tool_status(tool.identifier).version.has_value());
        const starbench::ExternalToolStatus probed =
            starbench::probe_external_tool(tool.identifier);
        CHECK(probed.found);
        CHECK(probed.probe_problem.empty());
        CHECK(probed.version == "9.9.9");
        CHECK(starbench::external_tool_status(tool.identifier).version == "9.9.9");
        if (tool.identifier == "rc_astro") {
            CHECK(probed.notes == std::vector<std::string>{"Product sxt: Licensed",
                                                           "Product nxt: Licensed",
                                                           "Product bxt: Licensed"});
        }
        // Another program: the version of the earlier one no longer applies.
        starbench::set_external_tool_path(tool.identifier,
                                          fake.notes_directory() / "no-such-program");
        CHECK_FALSE(starbench::external_tool_status(tool.identifier).version.has_value());
    }

    // A program that does not tell its version.
    FakeTool fake("starnet", "probe-silent");
    const auto folder = fake.notes_directory() / "StarNet2";
    std::filesystem::create_directories(folder);
    std::filesystem::copy_file(starbench::test::fake_tool_program(), folder / "copy");
    std::filesystem::permissions(folder / "copy", std::filesystem::perms::owner_all);
    starbench::test::write_file(folder / "LICENSE.txt", "Copy test terms");
    starbench::set_external_tool_path("starnet", folder / "copy");
    starbench::test::accept_licence("starnet");
    CHECK(starbench::probe_external_tool("starnet").version == "9.9.9");
    // The copy changes: what was learnt of it is forgotten.
    starbench::test::write_file(folder / "copy", "#!/bin/sh\nexit 3\n");
    std::filesystem::permissions(folder / "copy", std::filesystem::perms::owner_all);
    CHECK_FALSE(starbench::external_tool_status("starnet").version.has_value());
    starbench::test::write_file(folder / "LICENSE.txt", "Other test terms");
    CHECK(starbench::external_tool_licence("starnet").state ==
          starbench::LicenceState::terms_changed);
    starbench::test::accept_licence("starnet");
#ifndef _WIN32
    const starbench::ExternalToolStatus silent = starbench::probe_external_tool("starnet");
    CHECK_FALSE(silent.version.has_value());
    CHECK_THAT(silent.probe_problem, ContainsSubstring("did not tell its version (exit code 3)"));
#endif
}

TEST_CASE("external tools: the time limit setting", "[external]") {
    CHECK(starbench::external_time_limit() == starbench::default_external_time_limit);
    CHECK_THROWS_AS(starbench::set_external_time_limit(-1.0), std::invalid_argument);
    CHECK_THROWS_AS(starbench::set_external_time_limit(std::nan("")), std::invalid_argument);
    CHECK_THROWS_AS(starbench::set_external_time_limit(std::numeric_limits<double>::infinity()),
                    std::invalid_argument);
    {
        const TimeLimit none(0.0);
        CHECK(starbench::external_time_limit() == 0.0);
    }
    CHECK(starbench::external_time_limit() == starbench::default_external_time_limit);
}

// --- JSON and the exchange of files ----------------------------------------------------------

TEST_CASE("external tools: JSON events are read, anything else is ignored", "[external]") {
    using starbench::detail::parse_json;
    const auto event =
        parse_json(R"( {"event":"progress","done":12.5,"list":[1,true,null,"x\u00e9\n\"y"],)"
                   R"("nested":{"a":-1e-3}} )");
    REQUIRE(event.has_value());
    CHECK(*event->member("event")->string() == "progress");
    CHECK(event->member("done")->number() == 12.5);
    const auto& list = *event->member("list")->array();
    REQUIRE(list.size() == 4);
    CHECK(list[1].boolean() == true);
    CHECK(list[2].object() == nullptr);
    CHECK(*list[3].string() == "x\xc3\xa9\n\"y");
    CHECK(event->member("nested")->member("a")->number() == -0.001);
    CHECK(event->member("missing") == nullptr);
    CHECK(list[0].member("x") == nullptr);

    for (const char* text : {"", "{", "{\"a\":}", "[1,]", "{'a':1}", "2026-01-01 12:00:00 INFO x",
                             "{\"a\":1} x", "\"\\u12\"", "nul", "01", "1.", "-", "[\"\x01\"]"}) {
        CAPTURE(text);
        CHECK_FALSE(parse_json(text).has_value());
    }
    // Deep nesting is refused rather than followed.
    CHECK_FALSE(parse_json(std::string(100000, '[')).has_value());
    for (const char* number : {"0", "-0", "10", "-1.5e+3", "2E-2", "0.25"}) {
        CAPTURE(number);
        CHECK(parse_json(number).has_value());
    }
    for (const char* number : {"+1", ".5", "-", "1e", "1e+", "00", "-01", "1.e3", "0x10"}) {
        CAPTURE(number);
        CHECK_FALSE(parse_json(number).has_value());
    }
    CHECK(parse_json(std::string(10, '[') + std::string(10, ']')).has_value());
}

TEST_CASE("external tools: the exchange writes 32-bit FITS and checks what comes back",
          "[external]") {
    using namespace starbench::detail;
    const std::filesystem::path parent = starbench::test::fresh_directory("external-exchange");
    set_exchange_parent(parent);
    const Image input = test_image(3);
    std::filesystem::path kept;
    {
        const ExchangeFolder folder("test");
        kept = folder.path();
        CHECK(folder.path().parent_path() == parent);
        CHECK(folder.path().filename().string().starts_with("starbench-test-"));
        CHECK(write_exchange_input(input, folder.file("plain.fits"), {}, "Tool").empty());
        const starbench::SampleRangeCount counted = write_exchange_input(
            input, folder.file("limited.fits"), {.limit_to_unit_range = true}, "Tool");
        CHECK_FALSE(counted.empty());
        // What was limited, counted as it was written: by hand, on an image whose channels are
        // beyond 0 to 1 at the same pixel, with 0 and 1 themselves within.
        Image known(3, 2, 3);
        const float inf = std::numeric_limits<float>::infinity();
        const std::array<float, 18> values{2.0F,  0.0F, 1.0F,
                                           0.5F,  -inf, 1.0F, // red
                                           45.6F, 0.0F, 1.0F,
                                           0.5F,  0.5F, 0.5F, // green
                                           -0.5F, 0.0F, std::numeric_limits<float>::quiet_NaN(),
                                           0.5F,  inf,  -0.25F}; // blue
        std::copy(values.begin(), values.end(), known.samples().begin());
        const starbench::SampleRangeCount by_hand = write_exchange_input(
            known, folder.file("known.fits"), {.limit_to_unit_range = true}, "Tool");
        CHECK(by_hand.above == 2);
        CHECK(by_hand.highest == static_cast<double>(45.6F));
        CHECK(by_hand.below == 2);
        CHECK(by_hand.lowest == -0.5);
        CHECK(by_hand.infinite == 2);
        CHECK(by_hand.without_value == 1);
        const Image plain = starbench::load_image(folder.file("plain.fits"));
        CHECK(std::equal(plain.samples().begin(), plain.samples().end(), input.samples().begin(),
                         [](float a, float b) {
                             return std::bit_cast<std::uint32_t>(a) ==
                                        std::bit_cast<std::uint32_t>(b) ||
                                    (std::isnan(a) && std::isnan(b));
                         }));
        const starbench::ImageFileInfo info = starbench::inspect_image(folder.file("plain.fits"));
        CHECK(info.sample_format == starbench::SampleFormat::float32);
        CHECK(info.metadata.keywords == input.metadata().keywords);
        const Image limited = read_exchange_result(folder.file("limited.fits"), input, "Tool");
        for (std::size_t i = 0; i < input.sample_count(); ++i) {
            const float sample = input.samples()[i];
            const float want = std::isnan(sample) ? 0.0F : std::clamp(sample, 0.0F, 1.0F);
            if (limited.samples()[i] != want) {
                FAIL("sample " << i << " is " << limited.samples()[i] << ", not " << want);
            }
        }
        CHECK(limited.metadata() == input.metadata());

        CHECK_THROWS_MATCHES(
            read_exchange_result(folder.file("none.fits"), input, "Tool", "Its last output: x"),
            ProcessError,
            MessageMatches(
                ContainsSubstring("Tool ended without writing its result (none.fits). Its last "
                                  "output: x The image is unchanged.")));
        starbench::test::write_file(folder.file("garbage.fits"), "not an image");
        CHECK_THROWS_MATCHES(read_exchange_result(folder.file("garbage.fits"), input, "Tool"),
                             ProcessError,
                             MessageMatches(ContainsSubstring("Starbench cannot read")));
        write_exchange_input(test_image(1), folder.file("mono.fits"), {}, "Tool");
        CHECK_THROWS_MATCHES(read_exchange_result(folder.file("mono.fits"), input, "Tool"),
                             ProcessError,
                             MessageMatches(ContainsSubstring("returned an image of 260 x 258 "
                                                              "pixels with 1 channel")));
        std::filesystem::create_directories(folder.file("sub/deeper"));
        starbench::test::write_file(folder.file("sub/deeper/file"), "x");
    }
    // The folder is gone with everything in it.
    CHECK_FALSE(std::filesystem::exists(kept));
    CHECK(empty_directory(parent));
    set_exchange_parent({});
}

// --- The bridges with the fake tool ------------------------------------------------------------

TEST_CASE("external tools: a bridge says what it limited to 0 to 1, and nothing when it limited "
          "nothing",
          "[external][range]") {
    using Findings = std::shared_ptr<const starbench::SampleRangeFindings>;
    struct Said {
        std::vector<std::string> cautions;
        Findings findings;
    };
    const auto run = [](const Process& bridge, Image& image, const ParameterSet& parameters) {
        Said said;
        ExecutionContext context;
        context.cautions = [&](std::string_view caution) { said.cautions.emplace_back(caution); };
        context.findings = [&](const std::any& found) {
            if (const auto* findings = std::any_cast<Findings>(&found)) {
                said.findings = *findings;
            }
        };
        bridge.apply(image, parameters, context);
        return said;
    };
    // Within 0 to 1 everywhere.
    Image within = varied_image(260, 258, 3, 5);
    for (float& sample : within.samples()) {
        sample = std::isnan(sample) ? 0.5F : std::clamp(sample, 0.0F, 1.0F);
    }
    // The same with samples above 1, below 0, infinite and without a value.
    Image outside = within;
    const float inf = std::numeric_limits<float>::infinity();
    outside.at(0, 0, 0) = 45.6F;
    outside.at(1, 0, 0) = 2.0F;
    outside.at(2, 0, 1) = 1.5F;
    outside.at(3, 5, 2) = -0.02F;
    outside.at(4, 5, 2) = -0.5F;
    outside.at(5, 6, 0) = inf;
    outside.at(6, 6, 0) = -inf;
    outside.at(7, 7, 1) = std::numeric_limits<float>::quiet_NaN();

    struct Bridge {
        const char* tool;
        const char* process;
        const char* name;
    };
    for (const Bridge& each : {Bridge{"rc_astro", "rc_astro_noise_reduction", "RC-Astro"},
                               Bridge{"starnet", "starnet_star_removal", "StarNet2"}}) {
        CAPTURE(each.process);
        FakeTool fake(each.tool, "range");
        const Process& bridge = process(each.process);
        ParameterSet parameters = bridge.default_parameters();
        if (std::string_view(each.tool) == "starnet") {
            parameters.set("upsample", true);
        }
        Image image = within;
        Said said = run(bridge, image, parameters);
        CHECK(said.cautions.empty());
        CHECK(said.findings == nullptr);

        image = outside;
        said = run(bridge, image, parameters);
        CHECK(identical(image, expected(outside, 0.25F, true)));
        REQUIRE(said.findings != nullptr);
        const starbench::SampleRangeFindings& found = *said.findings;
        CHECK(found.kind == starbench::SampleRangeFindings::Kind::limited);
        CHECK(found.tool == each.name);
        CHECK(found.count.above == 3);
        CHECK(found.count.highest == static_cast<double>(45.6F));
        CHECK(found.count.below == 2);
        CHECK(found.count.lowest == -0.5);
        CHECK(found.count.infinite == 2);
        CHECK(found.count.without_value == 1);
        REQUIRE(said.cautions.size() == 1);
        CHECK(found.warnings == said.cautions);
        CHECK_THAT(said.cautions[0],
                   ContainsSubstring(bridge.source_declaration().label + ": " + each.name +
                                     " takes samples from 0 to 1 only, so Starbench limited the "
                                     "image to that range before the tool saw it: 3 samples above "
                                     "1 (the highest 45.6) became 1, 2 below 0 (the lowest -0.5) "
                                     "became 0, 2 infinite ones became 1 or 0 by sign, and 1 "
                                     "without a value became 0. The tool worked on the limited "
                                     "image, so what lay above 1 or below 0 is lost to its result. "
                                     "If the values above 1 matter, scale the "
                                     "image down before this step and back up after it, for "
                                     "instance with Pixel Math: v / 46 before and v * 46 "
                                     "after."));
        CHECK(empty_directory(fake.exchange_directory()));

        // Without a value alone.
        image = within;
        image.at(9, 9, 0) = std::numeric_limits<float>::quiet_NaN();
        said = run(bridge, image, parameters);
        REQUIRE(said.cautions.size() == 1);
        CHECK_THAT(said.cautions[0], ContainsSubstring("tool saw it: 1 sample without a value "
                                                       "became 0.") &&
                                         !ContainsSubstring("is lost"));
        // Below 0 alone.
        image = within;
        image.at(9, 9, 0) = -0.25F;
        said = run(bridge, image, parameters);
        REQUIRE(said.cautions.size() == 1);
        CHECK_THAT(said.cautions[0],
                   ContainsSubstring("1 sample below 0 (the lowest -0.25) became 0. The tool "
                                     "worked on the limited image, so what lay below 0 is lost to "
                                     "its result.") &&
                       !ContainsSubstring("Pixel Math"));
    }

    // Above 1 alone, and nobody to hear it: the same result, nothing counted or said.
    {
        FakeTool fake("rc_astro", "range-above");
        const Process& bridge = process("rc_astro_noise_reduction");
        Image image = within;
        image.at(9, 9, 1) = 3.0F;
        Said said = run(bridge, image, bridge.default_parameters());
        REQUIRE(said.cautions.size() == 1);
        CHECK_THAT(said.cautions[0],
                   ContainsSubstring("1 sample above 1 (the highest 3) became 1. The tool worked "
                                     "on the limited image, so what lay above 1 is lost to its "
                                     "result. If the values above 1 matter, scale the image down "
                                     "before this step and back up after it, for instance with "
                                     "Pixel Math: v / 3 before and v * 3 after."));
        Image quiet = within;
        quiet.at(9, 9, 1) = 3.0F;
        bridge.apply(quiet, bridge.default_parameters(), ExecutionContext{});
        CHECK(identical(quiet, image));
    }

    // A run that fails reports nothing.
    {
        FakeTool fake("starnet", "range-failure", "fail=3");
        const Process& bridge = process("starnet_star_removal");
        ParameterSet parameters = bridge.default_parameters();
        parameters.set("upsample", true);
        Image image = outside;
        Said said;
        ExecutionContext context;
        context.cautions = [&](std::string_view caution) { said.cautions.emplace_back(caution); };
        CHECK_THROWS_AS(bridge.apply(image, parameters, context), ProcessError);
        CHECK(said.cautions.empty());
    }

    // GraXpert takes every value: nothing is limited, nothing said.
    FakeTool graxpert("graxpert", "range-graxpert");
    const Process& extraction = process("graxpert_background_extraction");
    Image image = outside;
    const Said said = run(extraction, image, extraction.default_parameters());
    CHECK(said.cautions.empty());
    CHECK(said.findings == nullptr);
}

TEST_CASE("external tools: a bridge says when a result lost values", "[external][range]") {
    FakeTool fake("graxpert", "lost-values", "invalid");
    const Process& extraction = process("graxpert_background_extraction");
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&](std::string_view caution) { cautions.emplace_back(caution); };
    const Image input = test_image(3);
    REQUIRE(std::isfinite(input.at(2, 3, 0)));
    REQUIRE(std::isfinite(input.at(4, 3, 0)));
    Image image = input;
    extraction.apply(image, extraction.default_parameters(), context);
    CHECK(cautions == std::vector<std::string>{
                          extraction.source_declaration().label +
                          ": the result of GraXpert has 2 samples without a finite value where "
                          "the image had one. The result keeps them as they are, and later steps "
                          "can spread them."});
    CHECK(std::isnan(image.at(2, 3, 0)));

    // Where the image had none either, nothing is lost.
    cautions.clear();
    image = input;
    image.at(2, 3, 0) = std::numeric_limits<float>::quiet_NaN();
    image.at(4, 3, 0) = std::numeric_limits<float>::infinity();
    extraction.apply(image, extraction.default_parameters(), context);
    CHECK(cautions.empty());
}

TEST_CASE("external tools: GraXpert background extraction and denoising", "[external]") {
    FakeTool fake("graxpert", "graxpert");
    fake.set_options(notes_options(fake));
    const Image input = test_image(3);

    const Process& extraction = process("graxpert_background_extraction");
    Image image = input;
    extraction.apply(image, extraction.default_parameters());
    CHECK(identical(image, expected(input, 0.25F, false)));
    CHECK(empty_directory(fake.exchange_directory()));
    CHECK(arguments_of(fake) ==
          std::vector<std::string>{"<folder>/input.fits", "-cli", "-cmd", "background-extraction",
                                   "-output", "<folder>/result", "-correction", "Subtraction",
                                   "-smoothing", "0", "-gpu", "true"});

    ParameterSet parameters = extraction.default_parameters();
    parameters.set("correction", std::string("division"));
    parameters.set("smoothing", 0.35);
    parameters.set("ai_version", std::string("1.1"));
    parameters.set("use_gpu", false);
    image = input;
    extraction.apply(image, parameters);
    CHECK(arguments_of(fake) ==
          std::vector<std::string>{"<folder>/input.fits", "-cli", "-cmd", "background-extraction",
                                   "-output", "<folder>/result", "-correction", "Division",
                                   "-smoothing", "0.35", "-ai_version", "1.1", "-gpu", "false"});
    for (const char* version : {"1.1 -gpu", "x", ".1", "1.", "1..2", "-1"}) {
        CAPTURE(version);
        ParameterSet bad = extraction.default_parameters();
        bad.set("ai_version", std::string(version));
        CHECK(extraction.check(bad).has_value());
    }
    for (const char* version : {"", "2", "1.0.1"}) {
        CAPTURE(version);
        ParameterSet good = extraction.default_parameters();
        good.set("ai_version", std::string(version));
        CHECK_FALSE(extraction.check(good).has_value());
    }

    const Process& denoising = process("graxpert_denoising");
    image = test_image(1);
    denoising.apply(image, denoising.default_parameters());
    CHECK(identical(image, expected(test_image(1), 0.25F, false)));
    CHECK(arguments_of(fake) == std::vector<std::string>{"<folder>/input.fits", "-cli", "-cmd",
                                                         "denoising", "-output", "<folder>/result",
                                                         "-strength", "0.5", "-batch_size", "4",
                                                         "-gpu", "true"});
    CHECK(runs(fake) == 3);
    CHECK(empty_directory(fake.exchange_directory()));

    // Two channels are no image GraXpert reads.
    CHECK_THAT(*extraction.check_for(extraction.default_parameters(), {10, 10, 2}),
               ContainsSubstring("1 or 3 channels"));
}

TEST_CASE("external tools: StarNet2 star removal and the stars image", "[external]") {
    FakeTool fake("starnet", "starnet");
    fake.set_options(notes_options(fake));
    const Process& bridge = process("starnet_star_removal");
    const Image input = test_image(3);
    ParameterSet parameters = bridge.default_parameters();
    parameters.set("upsample", true);

    Image image = input;
    bridge.apply(image, parameters);
    CHECK(identical(image, expected(input, 0.25F, true)));
    CHECK(arguments_of(fake) == std::vector<std::string>{"--input", "<folder>/input.fits",
                                                         "--output", "<folder>/starless.fits",
                                                         "--stride", "256", "--upsample",
                                                         "--machine-progress"});

    parameters.set("result", std::string("stars"));
    parameters.set("linear", true);
    parameters.set("stride", std::int64_t{128});
    image = input;
    bridge.apply(image, parameters);
    CHECK(identical(image, expected(input, 0.0F, true)));
    CHECK(arguments_of(fake) == std::vector<std::string>{"--input", "<folder>/input.fits",
                                                         "--output", "<folder>/starless.fits",
                                                         "--mask", "<folder>/stars.fits",
                                                         "--stride", "128", "--upsample",
                                                         "--linear", "--machine-progress"});

    parameters.set("result", std::string("stars_unscreened"));
    image = input;
    bridge.apply(image, parameters);
    CHECK(identical(image, expected(input, 0.0F, true)));
    CHECK(arguments_of(fake)[4] == "--unscreen");
    CHECK(empty_directory(fake.exchange_directory()));

    // The size StarNet2 needs, and an even stride.
    CHECK_THAT(*bridge.check_for(bridge.default_parameters(), {511, 600, 3}),
               ContainsSubstring("at least 512 x 512 pixels; this one is 511 x 600"));
    CHECK_FALSE(bridge.check_for(bridge.default_parameters(), {512, 512, 1}).has_value());
    CHECK_THAT(*bridge.check_for(parameters, {255, 600, 3}),
               ContainsSubstring("at least 256 x 256 pixels with upsampling"));
    parameters.set("stride", std::int64_t{100});
    CHECK_FALSE(bridge.check(parameters).has_value());
    parameters.set("stride", std::int64_t{101});
    CHECK_THAT(*bridge.check(parameters), ContainsSubstring("even stride, not 101"));
}

TEST_CASE("external tools: DeepSNR noise reduction", "[external]") {
    FakeTool fake("deepsnr", "deepsnr");
    fake.set_options(notes_options(fake, "progress"));
    const Process& bridge = process("deepsnr_noise_reduction");
    const ParameterSet defaults = bridge.default_parameters();
    CHECK(defaults.choice("model") == "v2");
    CHECK_FALSE(defaults.boolean("linear"));
    CHECK(defaults.integer("stride") == 480);
    CHECK(defaults.real("shadows_clipping") == -2.8);
    CHECK(defaults.real("target_background") == 0.25);
    CHECK(bridge.declaration().keeps_linearity);

    // Colour with the defaults. The fake tool refuses NaN and samples outside 0..1 as DeepSNR
    // does, so the run also shows that the bridge limits them.
    const Image colour = deepsnr_image(3);
    Image image = colour;
    bridge.apply(image, defaults);
    CHECK(identical(image, expected(colour, 0.25F, true)));
    CHECK(arguments_of(fake) == std::vector<std::string>{"--input", "<folder>/input.fits",
                                                         "--output", "<folder>/denoised.fits",
                                                         "--model", "2", "--stride", "480",
                                                         "--quiet", "--machine-progress"});

    // Mono, linear, with the settings of DeepSNR's stretch, which go with --linear only.
    ParameterSet parameters = defaults;
    parameters.set("linear", true);
    parameters.set("stride", std::int64_t{256});
    parameters.set("shadows_clipping", -1.5);
    parameters.set("target_background", 0.1);
    const Image mono = deepsnr_image(1, 5);
    image = mono;
    bridge.apply(image, parameters);
    CHECK(identical(image, expected(mono, 0.25F, true)));
    CHECK(arguments_of(fake) ==
          std::vector<std::string>{"--input", "<folder>/input.fits", "--output",
                                   "<folder>/denoised.fits", "--model", "2", "--stride", "256",
                                   "--linear", "--shadows-clipping", "-1.5", "--target-background",
                                   "0.1", "--quiet", "--machine-progress"});

    // Model 1, for colour.
    parameters = defaults;
    parameters.set("model", std::string("v1"));
    image = colour;
    bridge.apply(image, parameters);
    CHECK(identical(image, expected(colour, 0.25F, true)));
    CHECK(arguments_of(fake)[5] == "1");
    CHECK(runs(fake) == 3);
    CHECK(empty_directory(fake.exchange_directory()));

    // What DeepSNR needs is refused before it runs: the size of its window, an even stride, one
    // or three channels, colour for model 1.
    CHECK_THAT(*bridge.check_for(defaults, {511, 600, 3}),
               ContainsSubstring("DeepSNR needs an image of at least 512 x 512 pixels; this one "
                                 "is 511 x 600."));
    CHECK_THAT(*bridge.check_for(defaults, {600, 500, 1}), ContainsSubstring("this one is 600 x "
                                                                             "500"));
    CHECK_FALSE(bridge.check_for(defaults, {512, 512, 1}).has_value());
    CHECK_THAT(*bridge.check_for(defaults, {600, 600, 2}), ContainsSubstring("1 or 3 channels"));
    CHECK_THAT(*bridge.check_for(parameters, {600, 600, 1}),
               ContainsSubstring("model 1 takes colour images only; choose model 2"));
    CHECK_FALSE(bridge.check_for(parameters, {600, 600, 3}).has_value());
    ParameterSet odd = defaults;
    odd.set("stride", std::int64_t{101});
    CHECK_THAT(*bridge.check(odd), ContainsSubstring("DeepSNR takes an even stride, not 101"));
    CHECK_THAT(failure_on(bridge, odd, fake, colour), ContainsSubstring("even stride"));
    CHECK_THAT(failure_on(bridge, defaults, fake, test_image(3)),
               ContainsSubstring("at least 512 x 512 pixels"));
    CHECK(runs(fake) == 3);

    // A colour image whose channels are equal is mono to DeepSNR, which only the run tells: its
    // own message, without the lines on its program and model files.
    Image grey = deepsnr_image(1, 7);
    Image equal(grey.width(), grey.height(), 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < grey.height(); ++y) {
            for (std::size_t x = 0; x < grey.width(); ++x) {
                equal.at(x, y, c) = grey.at(x, y, 0);
            }
        }
    }
    const std::string message = failure_on(bridge, parameters, fake, equal);
    CHECK_THAT(message, ContainsSubstring("DeepSNR failed (exit code 255). DeepSNR says: Model "
                                          "version 1 cannot be used with grayscale input. Use "
                                          "model version 2 for grayscale. The image is "
                                          "unchanged."));
    CHECK_THAT(message, !ContainsSubstring("Executable"));
    CHECK(runs(fake) == 4);
}

TEST_CASE("Unclip Stars removes the flux calibration", "[external]") {
    FakeTool fake("siril", "siril");
    fake.set_options(notes_options(fake));
    Image image = test_image(1);
    image.metadata().keywords.push_back({"PHOTZP", 21.5, ""});
    REQUIRE(starbench::holds_flux_scale(image.metadata()));
    const Process& bridge = process("siril_unclip_stars");
    bridge.apply(image, bridge.default_parameters());
    CHECK_FALSE(starbench::holds_flux_scale(image.metadata()));
}

TEST_CASE("external tools: Siril runs a script of the fixed template", "[external]") {
    FakeTool fake("siril", "siril");
    fake.set_options(notes_options(fake));
    const Image input = test_image(3);
    struct Case {
        const char* process;
        std::vector<std::pair<const char*, starbench::ParameterValue>> values;
        const char* command;
    };
    const std::vector<Case> cases{
        {"siril_green_noise_removal", {}, "rmgreen 0"},
        {"siril_green_noise_removal",
         {{"method", std::string("maximum_mask")}, {"amount", 0.75}, {"preserve_lightness", false}},
         "rmgreen -nopreserve 2 0.75"},
        {"siril_green_noise_removal", {{"method", std::string("maximum_neutral")}}, "rmgreen 1"},
        {"siril_denoise", {}, "denoise -mod=1"},
        {"siril_denoise",
         {{"modulation", 0.6},
          {"cosmetic_correction", false},
          {"stabilise_variance", true},
          {"independent_channels", true}},
         "denoise -nocosmetic -mod=0.6 -vst -indep"},
        {"siril_unclip_stars", {}, "unclipstars"},
    };
    for (const Case& each : cases) {
        CAPTURE(each.process, each.command);
        const Process& bridge = process(each.process);
        ParameterSet parameters = bridge.default_parameters();
        for (const auto& [name, value] : each.values) {
            parameters.set(name, value);
        }
        Image image = input;
        bridge.apply(image, parameters);
        CHECK(identical(image, expected(input, 0.25F, false)));
        const std::vector<std::string> arguments = arguments_of(fake);
        REQUIRE(arguments.size() == 5);
        CHECK(arguments[0] == "-d");
        CHECK(arguments[1] == "<folder>");
        CHECK(arguments[2] == "-s");
        CHECK(arguments[3] == "<folder>/starbench.ssf");
        CHECK(arguments[4] == std::string("command: ") + each.command);
        CHECK(empty_directory(fake.exchange_directory()));
    }
    // rmgreen needs colour.
    const Process& green = process("siril_green_noise_removal");
    CHECK_THAT(*green.check_for(green.default_parameters(), {10, 10, 1}),
               ContainsSubstring("colour images"));
}

TEST_CASE("external tools: the RC-Astro command line", "[external]") {
    FakeTool fake("rc_astro", "rc-astro");
    fake.set_options(notes_options(fake));
    const Image input = test_image(3);

    const Process& stars = process("rc_astro_star_removal");
    Image image = input;
    stars.apply(image, stars.default_parameters());
    CHECK(identical(image, expected(input, 0.25F, true)));
    CHECK(arguments_of(fake) ==
          std::vector<std::string>{"sxt", "<folder>/input.fits", "-o", "<folder>/result.fits",
                                   "--json", "--device", "auto", "--ml-version", "0", "--overlap",
                                   "0.2", "--depth", "32F"});
    ParameterSet parameters = stars.default_parameters();
    parameters.set("result", std::string("stars_unscreened"));
    parameters.set("tool_device", std::string("cpu"));
    image = input;
    stars.apply(image, parameters);
    // The stars image, which the tool names itself and reports.
    CHECK(identical(image, expected(input, 0.0F, true)));
    CHECK(arguments_of(fake) ==
          std::vector<std::string>{"sxt", "<folder>/input.fits", "-o", "<folder>/result.fits",
                                   "--json", "--device", "cpu", "--ml-version", "0", "--overlap",
                                   "0.2", "--depth", "32F", "--difference", "--unscreen"});

    const Process& noise = process("rc_astro_noise_reduction");
    parameters = noise.default_parameters();
    parameters.set("denoise", 0.4);
    parameters.set("iterations", std::int64_t{3});
    image = input;
    noise.apply(image, parameters);
    CHECK(identical(image, expected(input, 0.25F, true)));
    CHECK(arguments_of(fake) == std::vector<std::string>{"nxt", "<folder>/input.fits", "-o",
                                                         "<folder>/result.fits", "--json",
                                                         "--device", "auto", "--overlap", "0.2",
                                                         "--dn", "0.4", "--it", "3"});

    const Process& blur = process("rc_astro_deconvolution");
    image = input;
    blur.apply(image, blur.default_parameters());
    CHECK(arguments_of(fake) ==
          std::vector<std::string>{"bxt", "<folder>/input.fits", "-o", "<folder>/result.fits",
                                   "--json", "--device", "auto", "--overlap", "0.2", "--ss", "0.5",
                                   "--ash", "0", "--sn", "0.5"});
    parameters = blur.default_parameters();
    parameters.set("automatic_psf", false);
    parameters.set("psf_diameter", 2.5);
    image = input;
    blur.apply(image, parameters);
    CHECK(arguments_of(fake) ==
          std::vector<std::string>{"bxt", "<folder>/input.fits", "-o", "<folder>/result.fits",
                                   "--json", "--device", "auto", "--overlap", "0.2", "--ss", "0.5",
                                   "--ash", "0", "--sn", "0.5", "--ansp=false", "--nsd", "2.5"});
    // A diameter while it is measured automatically is a conflict the tool would refuse.
    parameters.set("automatic_psf", true);
    CHECK_THAT(*blur.check(parameters), ContainsSubstring("Automatic PSF"));
    parameters = blur.default_parameters();
    parameters.set("correct_only", true);
    parameters.set("sharpen_stars", 0.1);
    image = input;
    blur.apply(image, parameters);
    // The mode pins the sharpening; their flags are left out.
    CHECK(arguments_of(fake) == std::vector<std::string>{"bxt", "<folder>/input.fits", "-o",
                                                         "<folder>/result.fits", "--json",
                                                         "--device", "auto", "--overlap", "0.2",
                                                         "--correct-only"});
    // Also with lunar/planetary mode on, which it pins off.
    parameters.set("lunar_planetary", true);
    CHECK(blur.check(parameters) == std::nullopt);
    image = input;
    blur.apply(image, parameters);
    CHECK(arguments_of(fake).back() == "--correct-only");
    CHECK(empty_directory(fake.exchange_directory()));
}

TEST_CASE("external tools: StarXTerminator asks the CLI for the selected model and stars flag",
          "[external]") {
    FakeTool fake("rc_astro", "sxt-model");
    const Process& stars = process("rc_astro_star_removal");
    ParameterSet parameters = stars.default_parameters();
    const Image input = test_image(1);
    Image image = input;
    ExecutionContext context;
    std::vector<std::string> log;
    context.messages = [&](std::string_view message) { log.emplace_back(message); };
    context.cautions = [](std::string_view) {};
    const auto run = [&](const std::string& options) {
        fake.set_options(notes_options(fake, options));
        log.clear();
        image = input;
        const auto before = runs(fake);
        stars.apply(image, parameters, context);
        REQUIRE(log.size() == 1);
        CHECK(runs(fake) == before + 1);
        CHECK(empty_directory(fake.exchange_directory()));
    };

    run("");
    CHECK_THAT(log.front(), ContainsSubstring("--ml-version 0") && ContainsSubstring("ML 11"));
    CHECK(identical(image, expected(input, 0.25F, true)));

    // The run's own report takes precedence over the parameter document.
    run("model_event");
    CHECK_THAT(log.front(), ContainsSubstring("ML 11.1 during processing"));

    // Neither the selector 0 nor the previous run's version identifies this model.
    run("unresolved_sxt");
    CHECK_THAT(log.front(), ContainsSubstring("did not report") && !ContainsSubstring("ML 0") &&
                                !ContainsSubstring("ML 11"));

    parameters.set("result", std::string("stars"));
    run("no_schema");
    CHECK_THAT(log.front(), ContainsSubstring("did not report"));
    CHECK(arguments_of(fake).back() == "--difference");
    CHECK(identical(image, expected(input, 0.0F, true)));

    parameters.set_from_text("ml_version", "ml_10");
    run("legacy_sxt");
    CHECK_THAT(log.front(), ContainsSubstring("parameter report lists ML 10"));
    CHECK(arguments_of(fake).at(8) == "10");
    CHECK(arguments_of(fake).back() == "--stars");
    CHECK(identical(image, expected(input, 0.0F, true)));

    fake.set_options("fail=1");
    log.clear();
    CHECK_THROWS_AS(stars.apply(image, parameters, context), ProcessError);
    CHECK(log.empty());
}

TEST_CASE("external tools: BlurXTerminator in lunar/planetary mode", "[external]") {
    FakeTool fake("rc_astro", "rc-astro-lunar");
    fake.set_options(notes_options(fake));
    const Image input = test_image(3);
    const Process& blur = process("rc_astro_deconvolution");
    ParameterSet parameters = blur.default_parameters();
    parameters.set("lunar_planetary", true);
    // No stars to measure the blur from: the diameter must be given.
    REQUIRE(blur.check(parameters).has_value());
    CHECK_THAT(*blur.check(parameters), ContainsSubstring("psf_diameter: in lunar/planetary mode"));
    CHECK_THAT(failure(blur, parameters, fake), ContainsSubstring("PSF diameter you give"));
    CHECK(runs(fake) == 0);
    // With it, only the diameter and the sharpening of details, whatever the parameters of
    // stars hold (Automatic PSF on included), which the mode does not use.
    parameters.set("psf_diameter", 3.0);
    parameters.set("sharpen_nonstellar", 0.7);
    parameters.set("sharpen_stars", 0.3);
    parameters.set("adjust_halos", 0.1);
    CHECK(blur.check(parameters) == std::nullopt);
    Image image = input;
    blur.apply(image, parameters);
    CHECK(identical(image, expected(input, 0.25F, true)));
    CHECK(arguments_of(fake) == std::vector<std::string>{"bxt", "<folder>/input.fits", "-o",
                                                         "<folder>/result.fits", "--json",
                                                         "--device", "auto", "--overlap", "0.2",
                                                         "--lp", "--nsd", "3", "--sn", "0.7"});
    parameters.set("automatic_psf", false);
    image = input;
    blur.apply(image, parameters);
    CHECK(arguments_of(fake) == std::vector<std::string>{"bxt", "<folder>/input.fits", "-o",
                                                         "<folder>/result.fits", "--json",
                                                         "--device", "auto", "--overlap", "0.2",
                                                         "--lp", "--nsd", "3", "--sn", "0.7"});

    // Which parameters each mode uses: Correct only, lunar/planetary mode, Automatic PSF.
    const std::vector<std::string> names = {"lunar_planetary",    "sharpen_stars", "adjust_halos",
                                            "sharpen_nonstellar", "automatic_psf", "psf_diameter"};
    const auto used = [&](bool correct_only, bool lunar, bool automatic) {
        ParameterSet set = blur.default_parameters();
        set.set("correct_only", correct_only);
        set.set("lunar_planetary", lunar);
        set.set("automatic_psf", automatic);
        std::string text;
        for (const std::string& name : names) {
            text += starbench::parameter_used(*blur.declaration().find_parameter(name), set) ? '1'
                                                                                             : '0';
        }
        return text;
    };
    CHECK(used(false, false, true) == "111110");
    CHECK(used(false, false, false) == "111111");
    CHECK(used(false, true, true) == "100101");
    CHECK(used(false, true, false) == "100101");
    CHECK(used(true, false, true) == "000000");
    CHECK(used(true, true, false) == "000000");
    // The model version, tile overlap and device always.
    for (const char* name : {"ml_version", "overlap", "tool_device", "correct_only"}) {
        CHECK(starbench::parameter_used(*blur.declaration().find_parameter(name),
                                        blur.default_parameters()));
    }
}

TEST_CASE("external tools: NoiseXTerminator's separations", "[external]") {
    FakeTool fake("rc_astro", "rc-astro-separations");
    fake.set_options(notes_options(fake));
    const Image input = test_image(3);
    const Process& noise = process("rc_astro_noise_reduction");
    const std::vector<std::string> start = {
        "nxt",  "<folder>/input.fits", "-o", "<folder>/result.fits", "--json", "--device",
        "auto", "--overlap",           "0.2"};
    const auto run = [&](const ParameterSet& parameters) {
        Image image = input;
        noise.apply(image, parameters);
        CHECK(identical(image, expected(input, 0.25F, true)));
        std::vector<std::string> arguments = arguments_of(fake);
        REQUIRE(arguments.size() >= start.size());
        CHECK(std::vector<std::string>(arguments.begin(), arguments.begin() + 9) == start);
        return std::vector<std::string>(arguments.begin() + 9, arguments.end());
    };
    ParameterSet parameters = noise.default_parameters();
    // A step from before the separations: the single strength, as then.
    CHECK(run(parameters) == std::vector<std::string>{"--dn", "0.9", "--it", "2"});
    parameters.set("denoise_intensity", 0.6);
    parameters.set("denoise_colour", 0.8);
    parameters.set("denoise_high", 0.5);
    parameters.set("denoise_low", 0.4);
    parameters.set("denoise_intensity_high", 0.3);
    parameters.set("denoise_intensity_low", 0.2);
    parameters.set("denoise_colour_high", 0.1);
    parameters.set("denoise_colour_low", 0.05);
    parameters.set("frequency_scale", 12.5);
    // Only the strengths of the chosen combination, which tell the program which it is.
    CHECK(run(parameters) == std::vector<std::string>{"--dn", "0.9", "--it", "2"});
    parameters.set("intensity_colour_separation", true);
    CHECK(run(parameters) == std::vector<std::string>{"--di", "0.6", "--dc", "0.8", "--it", "2"});
    parameters.set("frequency_separation", true);
    CHECK(run(parameters) == std::vector<std::string>{"--dihf", "0.3", "--dilf", "0.2", "--dchf",
                                                      "0.1", "--dclf", "0.05", "--fs", "12.5",
                                                      "--it", "2"});
    parameters.set("intensity_colour_separation", false);
    CHECK(run(parameters) ==
          std::vector<std::string>{"--dhf", "0.5", "--dlf", "0.4", "--fs", "12.5", "--it", "2"});

    // Each combination uses its strengths only; the rows of the others hide.
    const std::vector<std::string> names = {"denoise",
                                            "denoise_intensity",
                                            "denoise_colour",
                                            "denoise_high",
                                            "denoise_low",
                                            "denoise_intensity_high",
                                            "denoise_intensity_low",
                                            "denoise_colour_high",
                                            "denoise_colour_low",
                                            "frequency_scale",
                                            "iterations"};
    const auto used = [&](bool colour, bool frequencies) {
        ParameterSet set = noise.default_parameters();
        set.set("intensity_colour_separation", colour);
        set.set("frequency_separation", frequencies);
        std::string text;
        for (const std::string& name : names) {
            const auto* parameter = noise.declaration().find_parameter(name);
            REQUIRE(parameter != nullptr);
            CHECK((name == "iterations" || parameter->used_when->hide));
            text += starbench::parameter_used(*parameter, set) ? '1' : '0';
        }
        return text;
    };
    CHECK(used(false, false) == "10000000001");
    CHECK(used(true, false) == "01100000001");
    CHECK(used(false, true) == "00011000011");
    CHECK(used(true, true) == "00000111111");
}

TEST_CASE("external tools: the model version of the RC-Astro tools", "[external]") {
    FakeTool fake("rc_astro", "rc-astro-model");
    fake.set_options(notes_options(fake));
    const Image input = test_image(3);
    const Process& blur = process("rc_astro_deconvolution");
    const auto& declaration = blur.declaration();
    const auto* parameter = declaration.find_parameter("ml_version");
    REQUIRE(parameter != nullptr);
    CHECK(parameter->advanced);
    const auto& choice = std::get<starbench::ChoiceParameter>(parameter->kind);
    const auto listed = [&] {
        std::vector<std::string> list;
        for (const auto& option : starbench::choice_options(choice)) {
            list.push_back(option.identifier + "=" + option.label);
        }
        return list;
    };
    // Before the program was asked: the newest only, and any version stored earlier is kept
    // for the program to judge.
    CHECK(listed() == std::vector<std::string>{"newest=Newest"});
    ParameterSet parameters = blur.default_parameters();
    parameters.set_from_text("ml_version", "ml_3_1");
    CHECK(blur.check(parameters) == std::nullopt);
    Image image = input;
    blur.apply(image, parameters);
    const std::vector<std::string> arguments = arguments_of(fake);
    CHECK(std::vector<std::string>(arguments.begin() + 5, arguments.begin() + 11) ==
          std::vector<std::string>{"--device", "auto", "--ml-version", "3.1", "--overlap", "0.2"});
    // One the licence does not cover: the program refuses it.
    parameters.set_from_text("ml_version", "ml_3");
    CHECK_THAT(failure(blur, parameters, fake),
               ContainsSubstring("ML version 3 is not covered by the license"));
    CHECK_THROWS_AS(parameters.set_from_text("ml_version", "ml_03"), starbench::ParameterError);
    CHECK_THROWS_AS(parameters.set_from_text("ml_version", "ml_3_10"), starbench::ParameterError);
    CHECK_THROWS_AS(parameters.set_from_text("ml_version", "3"), starbench::ParameterError);

    // Once asked: the versions its licence covers, newest first, and only those.
    starbench::probe_external_tool("rc_astro");
    CHECK(listed() == std::vector<std::string>{"newest=Newest (ML 4)", "ml_4=ML 4", "ml_3_1=ML 3.1",
                                               "ml_2=ML 2"});
    const auto& noise_choice = std::get<starbench::ChoiceParameter>(
        process("rc_astro_noise_reduction").declaration().find_parameter("ml_version")->kind);
    CHECK(starbench::choice_options(noise_choice).front().label == "Newest (ML 3)");
    // A set from before that names one it does not cover is refused before the run.
    REQUIRE(blur.check(parameters).has_value());
    CHECK_THAT(*blur.check(parameters),
               ContainsSubstring("does not cover model version ML 3; it covers ML 4, ML 3.1 and "
                                 "ML 2"));
    const std::size_t before = runs(fake);
    CHECK_THAT(failure(blur, parameters, fake), ContainsSubstring("ML 4, ML 3.1 and ML 2"));
    CHECK(runs(fake) == before);
    CHECK_THROWS_WITH(parameters.set_from_text("ml_version", "ml_3"),
                      ContainsSubstring("newest, ml_4, ml_3_1, ml_2") &&
                          ContainsSubstring("does not cover that model version"));
    parameters.set_from_text("ml_version", "ml_2");
    image = input;
    blur.apply(image, parameters);
    CHECK(arguments_of(fake)[8] == "2");
    // The newest gives no version: the program takes its newest.
    parameters.set_from_text("ml_version", "newest");
    image = input;
    blur.apply(image, parameters);
    const std::vector<std::string> newest = arguments_of(fake);
    CHECK(std::find(newest.begin(), newest.end(), "--ml-version") == newest.end());
}

TEST_CASE("external tools: an RC-Astro product without a licence", "[external]") {
    FakeTool fake("rc_astro", "rc-astro-licence");
    fake.set_options(notes_options(fake, "unlicensed"));
    const Process& noise = process("rc_astro_noise_reduction");
    // Before a probe, only the run tells.
    CHECK(noise.unavailable_reason() == std::nullopt);
    CHECK_THAT(failure(noise, noise.default_parameters(), fake),
               ContainsSubstring("NoiseXTerminator is not licensed on this computer (the RC-Astro "
                                 "command line ended with code 77)"));
    CHECK(runs(fake) == 1);
    // After a probe, the bridge is unavailable and does not run.
    starbench::probe_external_tool("rc_astro");
    const auto reason = noise.unavailable_reason();
    REQUIRE(reason.has_value());
    CHECK_THAT(*reason, ContainsSubstring("NoiseXTerminator is not licensed on this computer (A "
                                          "license is required)"));
    CHECK_THAT(failure(noise, noise.default_parameters(), fake),
               ContainsSubstring("is not licensed"));
    CHECK(runs(fake) == 1);
    // Once licensed (and probed again), it runs.
    fake.set_options(notes_options(fake));
    starbench::probe_external_tool("rc_astro");
    CHECK(noise.unavailable_reason() == std::nullopt);
    Image image = test_image(3);
    noise.apply(image, noise.default_parameters());
    CHECK(runs(fake) == 2);
}

TEST_CASE("external tools: progress comes from the tool's output, and ticks while it is quiet",
          "[external]") {
    struct Case {
        const char* tool;
        const char* process;
        std::vector<double> fractions;
    };
    // The fake tool's reports: StarNet2 10, 40 and 70 %; DeepSNR 0, 1, 2, 3 and 4 of 4 tiles;
    // RC-Astro 12.5, 50 and 100 %; GraXpert none that a bridge reads. A bridge reports them
    // times 0.99 and 1 at the end.
    const std::vector<Case> cases{
        {"starnet", "starnet_star_removal", {0.099, 0.396, 0.693}},
        {"deepsnr", "deepsnr_noise_reduction", {0.2475, 0.495, 0.7425, 0.99}},
        {"rc_astro", "rc_astro_noise_reduction", {0.12375, 0.495, 0.99}},
        {"graxpert", "graxpert_denoising", {}},
    };
    for (const Case& each : cases) {
        CAPTURE(each.process);
        FakeTool fake(each.tool, std::string("progress-") + each.tool, "progress,sleep=350");
        const Process& bridge = process(each.process);
        ParameterSet parameters = bridge.default_parameters();
        if (std::string_view(each.tool) == "starnet") {
            parameters.set("upsample", true);
        }
        std::vector<double> fractions;
        const auto caller = std::this_thread::get_id();
        bool other_thread = false;
        ExecutionContext context;
        context.progress = [&](double fraction) {
            fractions.push_back(fraction);
            other_thread = other_thread || std::this_thread::get_id() != caller;
        };
        Image image = std::string_view(each.tool) == "deepsnr" ? deepsnr_image(3) : test_image(3);
        bridge.apply(image, parameters, context);
        CHECK_FALSE(other_thread);
        REQUIRE_FALSE(fractions.empty());
        CHECK(fractions.back() == 1.0);
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        std::vector<double> distinct;
        for (const double fraction : fractions) {
            if (fraction > 0.0 && fraction < 1.0 &&
                (distinct.empty() || distinct.back() != fraction)) {
                distinct.push_back(fraction);
            }
        }
        REQUIRE(distinct.size() == each.fractions.size());
        for (std::size_t i = 0; i < distinct.size(); ++i) {
            CHECK(std::abs(distinct[i] - each.fractions[i]) < 1e-12);
        }
        // While the tool sleeps, the bridge reports again what it has (0 for GraXpert).
        REQUIRE(fractions.size() >= 3);
        const double last = fractions[fractions.size() - 2];
        CHECK(std::count(fractions.begin(), fractions.end(), last) >= 2);
    }
}

TEST_CASE("external tools: every failure of a tool has its own message", "[external]") {
    struct Case {
        const char* tool;
        const char* process;
        const char* options;
        std::vector<const char*> parts;
    };
    const std::vector<Case> cases{
        {"graxpert",
         "graxpert_background_extraction",
         "fail=3",
         {"GraXpert failed (exit code 3). GraXpert says: The model could not be loaded. The image "
          "is unchanged."}},
        {"starnet",
         "starnet_star_removal",
         "fail=5",
         {"StarNet2 failed (exit code 5). StarNet2 says: the input is not supported "
          "(RGBA). The image is unchanged."}},
        {"deepsnr",
         "deepsnr_noise_reduction",
         "fail=6",
         {"DeepSNR failed (exit code 6). DeepSNR says: Creating failed for FITS image: couldn't "
          "create the named file. The image is unchanged."}},
        {"deepsnr",
         "deepsnr_noise_reduction",
         "no_output",
         {"DeepSNR ended without writing its result (denoised.fits)."}},
        {"siril",
         "siril_denoise",
         "fail=1",
         {"Siril failed (exit code 1). Its last output: log: Running script",
          "log: Error in line 4: the command failed. The image is unchanged."}},
        {"rc_astro",
         "rc_astro_deconvolution",
         "fail=1",
         {"RC-Astro failed (exit code 1). RC-Astro says: the model could not be loaded"}},
        {"graxpert",
         "graxpert_denoising",
         "garbage",
         {"GraXpert wrote a result that Starbench cannot read", "The image is unchanged."}},
        {"starnet",
         "starnet_star_removal",
         "wrong_size",
         {"StarNet2 returned an image of 259 x 258 pixels with 3 channels for an image of 260 x "
          "258 pixels with 3 channels; Starbench does not use it. The image is unchanged."}},
        {"siril",
         "siril_unclip_stars",
         "no_output",
         {"Siril ended without writing its result (result.fit). Its last output: log: Running "
          "script"}},
        {"rc_astro",
         "rc_astro_star_removal",
         "no_output",
         {"RC-Astro ended without writing its result (result.fits)."}},
#ifndef _WIN32
        {"graxpert",
         "graxpert_background_extraction",
         "crash",
         {"GraXpert ended abnormally (signal 6).", "The image is unchanged."}},
#endif
    };
    // GraXpert's packaged form shows a failure of its runtime on the graphics card in a window
    // of its own and logs nothing: the message then says how to run it on the processor, unless
    // the run was on the processor already or GraXpert named its error.
    for (const char* identifier : {"graxpert_background_extraction", "graxpert_denoising"}) {
        CAPTURE(identifier);
        FakeTool fake("graxpert", "failure-silent", "silent_fail=1");
        const Process& bridge = process(identifier);
        ParameterSet parameters = bridge.default_parameters();
        const std::string on_card = failure(bridge, parameters, fake);
        CHECK_THAT(on_card, ContainsSubstring("GraXpert failed (exit code 1)."));
        CHECK_THAT(on_card, ContainsSubstring("switch Use the GPU off"));
        CHECK_THAT(on_card, ContainsSubstring("The image is unchanged."));
        parameters.set("use_gpu", false);
        const std::string on_processor = failure(bridge, parameters, fake);
        CHECK_THAT(on_processor, ContainsSubstring("GraXpert failed (exit code 1)."));
        CHECK_THAT(on_processor, !ContainsSubstring("Use the GPU"));
    }
    {
        FakeTool fake("graxpert", "failure-named", "fail=3");
        const Process& bridge = process("graxpert_denoising");
        CHECK_THAT(failure(bridge, bridge.default_parameters(), fake),
                   !ContainsSubstring("Use the GPU"));
    }
    for (const Case& each : cases) {
        CAPTURE(each.process, each.options);
        FakeTool fake(each.tool, std::string("failure-") + each.tool, each.options);
        const Process& bridge = process(each.process);
        ParameterSet parameters = bridge.default_parameters();
        if (std::string_view(each.tool) == "starnet") {
            parameters.set("upsample", true);
        }
        const std::string message = std::string_view(each.tool) == "deepsnr"
                                        ? failure_on(bridge, parameters, fake, deepsnr_image(3))
                                        : failure(bridge, parameters, fake);
        for (const char* part : each.parts) {
            CHECK_THAT(message, ContainsSubstring(part));
        }
    }

    {
        // StarXTerminator that writes no stars image: the message holds its last output too.
        FakeTool fake("rc_astro", "failure-stars", "no_stars_file");
        const Process& bridge = process("rc_astro_star_removal");
        ParameterSet parameters = bridge.default_parameters();
        parameters.set("result", std::string("stars"));
        CHECK_THAT(failure(bridge, parameters, fake),
                   ContainsSubstring("StarXTerminator ended without reporting a stars image. Its "
                                     "last output: The stars image could not be written. The image "
                                     "is unchanged."));
    }

    // A program that cannot be started at all.
    FakeTool fake("graxpert", "failure-start");
    const std::filesystem::path not_a_program = fake.notes_directory() / "not-a-program";
    starbench::test::write_file(not_a_program, "neither a program nor a script");
    std::filesystem::permissions(not_a_program, std::filesystem::perms::owner_all);
    starbench::set_external_tool_path("graxpert", not_a_program);
    const Process& bridge = process("graxpert_denoising");
    CHECK_THAT(failure(bridge, bridge.default_parameters(), fake),
               ContainsSubstring("The image is unchanged."));
}

TEST_CASE("external tools: the time limit stops a tool, its grandchild and the run", "[external]") {
    FakeTool fake("graxpert", "time-limit");
    const std::filesystem::path id_file = fake.notes_directory() / "grandchild";
    fake.set_options("sleep=30000,grandchild=" + id_file.string());
    const TimeLimit limit(1.0);
    const Process& bridge = process("graxpert_denoising");
    const auto start = std::chrono::steady_clock::now();
    CHECK_THAT(failure(bridge, bridge.default_parameters(), fake),
               ContainsSubstring("GraXpert did not finish within the time limit of 1 second and "
                                 "was stopped; the image is unchanged. The limit is set in the "
                                 "settings of the program (External Tools), with "
                                 "--external-time-limit on the command line"));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(15));
    const auto lines = file_lines(id_file);
    REQUIRE(lines.size() == 1);
    const long long grandchild = std::stoll(lines.front());
    CHECK(starbench::test::wait_until_ended(grandchild, std::chrono::seconds(5)));
    starbench::test::end_process(grandchild);
}

TEST_CASE("external tools: cancellation kills the tool and its grandchild and keeps the image",
          "[external]") {
    struct Case {
        const char* tool;
        const char* process;
        const char* options;
    };
    for (const Case& each : {Case{"starnet", "starnet_star_removal", "sleep=30000"},
                             Case{"starnet", "starnet_star_removal", "sleep=30000,ignore_term"},
                             Case{"deepsnr", "deepsnr_noise_reduction", "sleep=30000"}}) {
        CAPTURE(each.process, each.options);
        FakeTool fake(each.tool, "cancel");
        const std::filesystem::path id_file = fake.notes_directory() / "grandchild";
        fake.set_options(std::string(each.options) + ",progress,grandchild=" + id_file.string());
        const Process& bridge = process(each.process);
        ParameterSet parameters = bridge.default_parameters();
        const bool deepsnr = std::string_view(each.tool) == "deepsnr";
        if (!deepsnr) {
            parameters.set("upsample", true);
        }
        const Image original = deepsnr ? deepsnr_image(3) : test_image(3);
        Image image = original;
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.cancel = &cancel;
        // Cancels at the first report of the tool's progress (StarNet2 10 %, DeepSNR one tile of
        // four), while it sleeps.
        context.progress = [&](double fraction) {
            if (fraction > 0.0) {
                cancel = true;
            }
        };
        const auto start = std::chrono::steady_clock::now();
        CHECK_THROWS_AS(bridge.apply(image, parameters, context), ProcessCancelled);
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(15));
        CHECK(identical(image, original));
        CHECK(empty_directory(fake.exchange_directory()));
        const auto lines = file_lines(id_file);
        REQUIRE(lines.size() == 1);
        const long long grandchild = std::stoll(lines.front());
        CHECK(starbench::test::wait_until_ended(grandchild, std::chrono::seconds(5)));
        starbench::test::end_process(grandchild);
    }

    // A cancellation before the run starts the tool not at all.
    FakeTool fake("graxpert", "cancel-early");
    fake.set_options(notes_options(fake));
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    Image image = test_image(3);
    const Process& bridge = process("graxpert_denoising");
    CHECK_THROWS_AS(bridge.apply(image, bridge.default_parameters(), context), ProcessCancelled);
    CHECK(runs(fake) == 0);
    CHECK(empty_directory(fake.exchange_directory()));
}

namespace {

/// Waits until the condition holds, at most half a minute; whether it does.
bool eventually(const std::function<bool()>& condition) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

/// A run that takes a turn of the graphics card on a thread of its own and holds it until it is
/// released.
struct TurnTaker {
    std::mutex mutex;
    std::vector<std::optional<starbench::ExecutionWait>> told;
    std::atomic<bool> has_turn{false};
    std::atomic<bool> release{false};
    std::atomic<bool> cancel{false};
    std::atomic<bool> cancelled{false};
    std::thread thread;

    explicit TurnTaker(starbench::ExecutionWait run)
        : thread([this, run = std::move(run)] {
              ExecutionContext context;
              context.cancel = &cancel;
              context.waiting = [this](const std::optional<starbench::ExecutionWait>& waits) {
                  const std::lock_guard lock(mutex);
                  told.push_back(waits);
              };
              try {
                  const starbench::detail::GraphicsTurn turn(run, context);
                  has_turn = true;
                  while (!release) {
                      std::this_thread::sleep_for(std::chrono::milliseconds(2));
                  }
              } catch (const ProcessCancelled&) {
                  cancelled = true;
              }
          }) {}
    TurnTaker(const TurnTaker&) = delete;
    TurnTaker& operator=(const TurnTaker&) = delete;
    TurnTaker(TurnTaker&&) = delete;
    TurnTaker& operator=(TurnTaker&&) = delete;
    ~TurnTaker() {
        release = true;
        cancel = true;
        thread.join();
    }

    std::vector<std::optional<starbench::ExecutionWait>> heard() {
        const std::lock_guard lock(mutex);
        return told;
    }
};

} // namespace

TEST_CASE("external tools: runs on the graphics card take turns, first come, first served",
          "[external][turns]") {
    using starbench::ExecutionWait;
    using starbench::detail::graphics_turns_taken;
    REQUIRE(graphics_turns_taken() == 0);
    const ExecutionWait first{"starnet_star_removal", "first"};
    const ExecutionWait second{"rc_astro_deconvolution", "second"};
    // The first run takes its turn at once and hears of no wait.
    bool told_first = false;
    ExecutionContext context;
    context.waiting = [&](const std::optional<ExecutionWait>&) { told_first = true; };
    std::optional<starbench::detail::GraphicsTurn> held;
    held.emplace(first, context);
    CHECK_FALSE(told_first);

    // The next ones wait, in the order they came, each told of the run that holds the turn.
    TurnTaker b(second);
    REQUIRE(eventually([&] { return graphics_turns_taken() == 2 && b.heard().size() == 1; }));
    TurnTaker c(ExecutionWait{"deepsnr_noise_reduction", ""});
    REQUIRE(eventually([&] { return graphics_turns_taken() == 3 && c.heard().size() == 1; }));
    CHECK(b.heard().front() == first);
    CHECK(c.heard().front() == first);

    // A run that waits can be cancelled; it leaves the queue.
    {
        TurnTaker d(ExecutionWait{"graxpert_denoising", "fourth"});
        REQUIRE(eventually([&] { return graphics_turns_taken() == 4 && d.heard().size() == 1; }));
        d.cancel = true;
        REQUIRE(eventually([&] { return d.cancelled.load(); }));
        CHECK_FALSE(d.has_turn);
        CHECK(graphics_turns_taken() == 3);
    }

    // When the first run ends, the second gets the turn, not the third, which now waits for it.
    held.reset();
    REQUIRE(eventually([&] { return b.has_turn.load(); }));
    CHECK(b.heard().back() == std::nullopt);
    REQUIRE(eventually([&] { return c.heard().size() == 2; }));
    CHECK(c.heard().back() == second);
    CHECK_FALSE(c.has_turn);
    b.release = true;
    REQUIRE(eventually([&] { return c.has_turn.load(); }));
    CHECK(c.heard().back() == std::nullopt);
    c.release = true;
    REQUIRE(eventually([&] { return graphics_turns_taken() == 0; }));
}

TEST_CASE("external tools: a run on the graphics card waits for another, one on the processor "
          "does not",
          "[external][turns]") {
    FakeTool fake("starnet", "turns");
    // The first run sleeps until it is cancelled; the runs after it do not sleep.
    fake.set_options(notes_options(fake, "sleep=60000"));
    const Process& starnet = process("starnet_star_removal");
    ParameterSet parameters = starnet.default_parameters();
    parameters.set("upsample", true);
    std::atomic<bool> cancel_first{false};
    std::atomic<bool> first_cancelled{false};
    std::thread first([&] {
        Image image = test_image(3);
        ExecutionContext context;
        context.cancel = &cancel_first;
        context.target_name = "first";
        try {
            starnet.apply(image, parameters, context);
        } catch (const ProcessCancelled&) {
            first_cancelled = true;
        }
    });
    REQUIRE(eventually([&] { return runs(fake) == 1; }));
    fake.set_options(notes_options(fake));

    // A second run that may use the graphics card waits and says for which run.
    std::atomic<bool> cancel_second{false};
    std::atomic<bool> second_cancelled{false};
    std::mutex mutex;
    std::vector<std::optional<starbench::ExecutionWait>> told;
    std::thread second([&] {
        Image image = test_image(3);
        ExecutionContext context;
        context.cancel = &cancel_second;
        context.waiting = [&](const std::optional<starbench::ExecutionWait>& run) {
            const std::lock_guard lock(mutex);
            told.push_back(run);
        };
        try {
            starnet.apply(image, parameters, context);
        } catch (const ProcessCancelled&) {
            second_cancelled = true;
        }
    });
    REQUIRE(eventually([&] {
        const std::lock_guard lock(mutex);
        return !told.empty();
    }));
    {
        const std::lock_guard lock(mutex);
        CHECK(told.front() == starbench::ExecutionWait{"starnet_star_removal", "first"});
    }

    // Runs on the processor go on meanwhile: GraXpert without the GPU, RC-Astro on the processor.
    starbench::set_external_tool_path("graxpert", starbench::test::fake_tool_program());
    starbench::set_external_tool_path("rc_astro", starbench::test::fake_tool_program());
    {
        const Process& graxpert = process("graxpert_background_extraction");
        ParameterSet off = graxpert.default_parameters();
        off.set("use_gpu", false);
        Image image = test_image(3);
        CHECK_NOTHROW(graxpert.apply(image, off));
        const Process& rc_astro = process("rc_astro_deconvolution");
        ParameterSet processor = rc_astro.default_parameters();
        processor.set("tool_device", std::string("cpu"));
        image = test_image(3);
        CHECK_NOTHROW(rc_astro.apply(image, processor));
    }
    starbench::set_external_tool_path("graxpert", {});
    starbench::set_external_tool_path("rc_astro", {});
    CHECK(runs(fake) == 3);

    // The waiting run is cancelled before its program started; then the first one.
    cancel_second = true;
    second.join();
    CHECK(second_cancelled);
    CHECK(runs(fake) == 3);
    cancel_first = true;
    first.join();
    CHECK(first_cancelled);
    CHECK(starbench::detail::graphics_turns_taken() == 0);
    CHECK(empty_directory(fake.exchange_directory()));
}

TEST_CASE("external tools: runs that look alike are told apart while one waits for them",
          "[external][turns]") {
    using starbench::ExecutionWait;
    using starbench::detail::graphics_turns_taken;
    using starbench::detail::GraphicsTurn;
    // Two runs of one process without an image, as two callers of the engine may start them.
    const ExecutionWait alike{"starnet_star_removal", ""};
    std::optional<GraphicsTurn> held;
    held.emplace(alike, ExecutionContext{});
    TurnTaker second(alike);
    REQUIRE(eventually([&] { return graphics_turns_taken() == 2 && second.heard().size() == 1; }));
    TurnTaker third(ExecutionWait{"deepsnr_noise_reduction", "third"});
    REQUIRE(eventually([&] { return graphics_turns_taken() == 3 && third.heard().size() == 1; }));
    // When the second takes the turn, the third hears of a new run it waits for.
    held.reset();
    REQUIRE(eventually([&] { return second.has_turn.load(); }));
    REQUIRE(eventually([&] { return third.heard().size() == 2; }));
    CHECK(third.heard().back() == alike);
    second.release = true;
    REQUIRE(eventually([&] { return third.has_turn.load(); }));
}

TEST_CASE("external tools: a run cancelled while its turn comes does not start",
          "[external][turns]") {
    using starbench::ExecutionWait;
    using starbench::detail::graphics_turns_taken;
    using starbench::detail::GraphicsTurn;
    std::optional<GraphicsTurn> held;
    held.emplace(ExecutionWait{"starnet_star_removal", "first"}, ExecutionContext{});
    // The waiting run is held while it hears for which run it waits; meanwhile it is cancelled
    // and the first run gives its turn on, so that it finds itself first when it looks again.
    std::atomic<bool> cancel{false};
    std::atomic<bool> told{false};
    std::atomic<bool> go_on{false};
    std::atomic<int> outcome{0};
    std::thread waiter([&] {
        ExecutionContext context;
        context.cancel = &cancel;
        context.waiting = [&](const std::optional<ExecutionWait>& run) {
            if (run) {
                told = true;
                while (!go_on) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
        };
        try {
            const GraphicsTurn turn(ExecutionWait{"deepsnr_noise_reduction", "second"}, context);
            outcome = 1;
        } catch (const ProcessCancelled&) {
            outcome = 2;
        }
    });
    REQUIRE(eventually([&] { return told.load(); }));
    cancel = true;
    held.reset();
    CHECK(graphics_turns_taken() == 1);
    go_on = true;
    waiter.join();
    CHECK(outcome == 2);
    CHECK(graphics_turns_taken() == 0);
}

TEST_CASE("external tools: a run that waits for its turn reports progress, so that it can be "
          "cancelled at a report",
          "[external][turns]") {
    using starbench::ExecutionWait;
    using starbench::detail::graphics_turns_taken;
    using starbench::detail::GraphicsTurn;
    std::optional<GraphicsTurn> held;
    held.emplace(ExecutionWait{"starnet_star_removal", "first"}, ExecutionContext{});
    // As Python does on its main thread: it looks at its signals at a report and sets the flag.
    std::atomic<bool> cancel{false};
    std::atomic<bool> interrupt{false};
    std::atomic<int> reports{0};
    std::atomic<bool> cancelled{false};
    std::thread waiter([&] {
        ExecutionContext context;
        context.cancel = &cancel;
        context.progress = [&](double fraction) {
            CHECK(fraction == 0.0);
            ++reports;
            if (interrupt) {
                cancel = true;
            }
        };
        try {
            const GraphicsTurn turn(ExecutionWait{"deepsnr_noise_reduction", "second"}, context);
        } catch (const ProcessCancelled&) {
            cancelled = true;
        }
    });
    REQUIRE(eventually([&] { return reports.load() >= 2; }));
    interrupt = true;
    REQUIRE(eventually([&] { return cancelled.load(); }));
    waiter.join();
    CHECK(graphics_turns_taken() == 1);
}

TEST_CASE("external tools: a run on the graphics card started from the progress report of one "
          "on the same thread is refused",
          "[external][turns]") {
    using starbench::ExecutionWait;
    using starbench::detail::graphics_turns_taken;
    using starbench::detail::GraphicsTurn;
    {
        // While the thread's run holds the turn.
        const GraphicsTurn outer(ExecutionWait{"starnet_star_removal", "first"},
                                 ExecutionContext{});
        CHECK_THROWS_MATCHES(
            [] {
                const GraphicsTurn inner(ExecutionWait{"deepsnr_noise_reduction", "second"},
                                         ExecutionContext{});
            }(),
            ProcessError,
            MessageMatches(ContainsSubstring(
                "Noise Reduction (DeepSNR) cannot start while Star Removal (StarNet) on first "
                "runs on the same thread")));
        CHECK(graphics_turns_taken() == 1);
    }
    CHECK(graphics_turns_taken() == 0);

    // Through the bridges, as a Python progress callback that works on another image would:
    // the inner run fails at once, the outer one goes on.
    FakeTool fake("starnet", "turns-nested");
    fake.set_options(notes_options(fake, "sleep=600"));
    const Process& starnet = process("starnet_star_removal");
    ParameterSet parameters = starnet.default_parameters();
    parameters.set("upsample", true);
    std::string inner_error;
    ExecutionContext context;
    context.target_name = "outer";
    context.progress = [&](double /*fraction*/) {
        if (!inner_error.empty()) {
            return;
        }
        Image other = test_image(3);
        ExecutionContext inner;
        inner.target_name = "inner";
        try {
            starnet.apply(other, parameters, inner);
            inner_error = "it ran";
        } catch (const ProcessError& error) {
            inner_error = error.what();
        }
    };
    Image image = test_image(3);
    starnet.apply(image, parameters, context);
    CHECK_THAT(inner_error,
               ContainsSubstring("Star Removal (StarNet) cannot start while Star Removal (StarNet) "
                                 "on outer runs on the same thread"));
    CHECK(runs(fake) == 1);
    CHECK(graphics_turns_taken() == 0);
}

TEST_CASE("external tools: a run that waited for its turn looks at the licence again",
          "[external][turns]") {
    using starbench::ExecutionWait;
    using starbench::detail::graphics_turns_taken;
    using starbench::detail::GraphicsTurn;
    FakeTool fake("starnet", "turns-licence");
    fake.set_options(notes_options(fake));
    const Process& starnet = process("starnet_star_removal");
    ParameterSet parameters = starnet.default_parameters();
    parameters.set("upsample", true);
    std::optional<GraphicsTurn> held;
    held.emplace(ExecutionWait{"rc_astro_deconvolution", "first"}, ExecutionContext{});
    std::atomic<bool> waits{false};
    std::string error;
    std::thread run([&] {
        Image image = test_image(3);
        ExecutionContext context;
        context.waiting = [&](const std::optional<ExecutionWait>& holder) {
            if (holder) {
                waits = true;
            }
        };
        try {
            starnet.apply(image, parameters, context);
        } catch (const ProcessError& failure) {
            error = failure.what();
        }
    });
    REQUIRE(eventually([&] { return waits.load(); }));
    starbench::withdraw_external_tool_licence("starnet");
    held.reset();
    run.join();
    CHECK_THAT(error, ContainsSubstring("licence"));
    CHECK(runs(fake) == 0);
    CHECK(graphics_turns_taken() == 0);
}

TEST_CASE("external tools: where a tool runs its model", "[external]") {
    using starbench::external_tool_device;
    using starbench::ExternalToolDevice;
    const Process& rc_astro = process("rc_astro_deconvolution");
    ParameterSet parameters = rc_astro.default_parameters();
    CHECK(external_tool_device(rc_astro, parameters) == ExternalToolDevice::tool_chooses);
    parameters.set("tool_device", std::string("gpu"));
    CHECK(external_tool_device(rc_astro, parameters) == ExternalToolDevice::graphics_card);
    parameters.set("tool_device", std::string("cpu"));
    CHECK(external_tool_device(rc_astro, parameters) == ExternalToolDevice::processor);
    for (const char* identifier : {"graxpert_background_extraction", "graxpert_denoising"}) {
        const Process& graxpert = process(identifier);
        ParameterSet choice = graxpert.default_parameters();
        choice.set("use_gpu", true);
        CHECK(external_tool_device(graxpert, choice) == ExternalToolDevice::tool_chooses);
        choice.set("use_gpu", false);
        CHECK(external_tool_device(graxpert, choice) == ExternalToolDevice::processor);
    }
    for (const char* identifier : {"starnet_star_removal", "deepsnr_noise_reduction"}) {
        const Process& tool = process(identifier);
        CHECK(external_tool_device(tool, tool.default_parameters()) ==
              ExternalToolDevice::tool_chooses);
    }
    const Process& siril = process("siril_denoise");
    CHECK(external_tool_device(siril, siril.default_parameters()) == ExternalToolDevice::processor);
    const Process& stretch = process("auto_stretch");
    CHECK_FALSE(external_tool_device(stretch, stretch.default_parameters()).has_value());
}

TEST_CASE("external tools: a run that ran out of graphics memory says so", "[external]") {
    CHECK(starbench::detail::says_out_of_memory(
        "ONNX inference failed: Failed to allocate memory for requested buffer of size 1024"));
    CHECK(starbench::detail::says_out_of_memory("CUDA_ERROR_OUT_OF_MEMORY"));
    CHECK(starbench::detail::says_out_of_memory("cudaErrorMemoryAllocation"));
    CHECK(starbench::detail::says_out_of_memory(
        "ResourceExhaustedError: OOM when allocating tensor with shape [1,512,512,3]"));
    CHECK(starbench::detail::says_out_of_memory("VK_ERROR_OUT_OF_DEVICE_MEMORY"));
    CHECK_FALSE(starbench::detail::says_out_of_memory("the model could not be loaded"));
    // An exhausted resource that is no memory.
    CHECK_FALSE(starbench::detail::says_out_of_memory("RESOURCE_EXHAUSTED: disk quota exceeded"));
    CHECK_FALSE(starbench::detail::says_out_of_memory("Resource exhausted: too many open files"));

    struct Case {
        const char* tool;
        const char* process;
        std::vector<const char*> parts;
    };
    const std::vector<Case> cases{
        {"rc_astro",
         "rc_astro_deconvolution",
         {"RC-Astro ran out of graphics memory: the memory of the graphics card did not "
          "suffice for this image.",
          "set Device (among the advanced parameters) to Processor",
          "RC-Astro says: ONNX inference failed: Failed to allocate memory",
          "The image is unchanged."}},
        {"graxpert",
         "graxpert_denoising",
         {"GraXpert ran out of graphics memory", "lower Batch size", "switch Use the GPU off"}},
        {"starnet",
         "starnet_star_removal",
         {"StarNet2 ran out of graphics memory",
          "Close other programs that use the graphics card and try again.",
          "Failed to allocate memory"}},
    };
    for (const Case& each : cases) {
        CAPTURE(each.process);
        FakeTool fake(each.tool, std::string("memory-") + each.tool, "out_of_memory");
        const Process& bridge = process(each.process);
        ParameterSet parameters = bridge.default_parameters();
        if (std::string_view(each.tool) == "starnet") {
            parameters.set("upsample", true);
        }
        const std::string message = failure(bridge, parameters, fake);
        for (const char* part : each.parts) {
            CHECK_THAT(message, ContainsSubstring(part));
        }
    }
    {
        // A program that says so and ends with exit code 0 without a result.
        FakeTool quiet("starnet", "memory-quiet", "out_of_memory=0");
        const Process& starnet = process("starnet_star_removal");
        ParameterSet parameters = starnet.default_parameters();
        parameters.set("upsample", true);
        const std::string message = failure(starnet, parameters, quiet);
        CHECK_THAT(message, ContainsSubstring("StarNet2 ran out of graphics memory"));
        CHECK_THAT(message, ContainsSubstring("Failed to allocate memory"));
    }
    // On the processor the words are the tool's own.
    FakeTool fake("rc_astro", "memory-processor", "out_of_memory");
    const Process& bridge = process("rc_astro_deconvolution");
    ParameterSet parameters = bridge.default_parameters();
    parameters.set("tool_device", std::string("cpu"));
    const std::string message = failure(bridge, parameters, fake);
    CHECK_THAT(message, ContainsSubstring("RC-Astro failed (exit code 1)."));
    CHECK_THAT(message, !ContainsSubstring("graphics memory"));
}

TEST_CASE("external tools: paths with spaces and quotes reach the tool intact", "[external]") {
    FakeTool fake("graxpert", "odd-paths");
    fake.set_options(notes_options(fake));
#ifdef _WIN32
    const std::string name = "dir with spaces, 'quotes' & (brackets) %x% \xc3\xa9";
#else
    const std::string name = "dir with spaces, 'quotes', \"double\" & $(x) `y` \\ \xc3\xa9";
#endif
    const std::filesystem::path odd =
        fake.exchange_directory() / std::filesystem::path(std::u8string(name.begin(), name.end()));
    std::filesystem::create_directories(odd);
    starbench::detail::set_exchange_parent(odd);
    const Process& bridge = process("graxpert_background_extraction");
    const Image input = test_image(3);
    Image image = input;
    bridge.apply(image, bridge.default_parameters());
    CHECK(identical(image, expected(input, 0.25F, false)));
    const std::vector<std::string> arguments = file_lines(fake.notes_directory() / "args");
    REQUIRE(arguments.size() == 12);
    const std::string folder = starbench::detail::path_argument(odd);
    CHECK(arguments[0].starts_with(folder));
    CHECK(arguments[0].ends_with("input.fits"));
    CHECK(arguments[5].starts_with(folder));
    CHECK(empty_directory(odd));
}

// --- The history and the document ------------------------------------------------------------

TEST_CASE("external tools: the history keeps a bridge's result and never runs the tool again",
          "[external][document][storage]") {
    FakeTool fake("graxpert", "history");
    fake.set_options(notes_options(fake));
    const Process& bridge = process("graxpert_denoising");
    const Process& stretch = process("midtone_stretch");
    const Image input = test_image(3);

    for (const bool with_disk : {true, false}) {
        CAPTURE(with_disk);
        const std::size_t before = runs(fake);
        // Nothing stays in memory: every image is recomputed, written to disk or, without a
        // directory, dropped.
        starbench::HistorySettings settings;
        settings.memory_budget = 0;
        settings.recompute_limit = 1e9;
        if (with_disk) {
            settings.directory = starbench::test::fresh_directory("external-history-disk");
        }
        const starbench::HistoryStorage storage(settings);
        Document document(input, storage);
        document.apply(stretch, stretch.default_parameters());
        const Image after_stretch = document.flattened_image();
        document.apply(bridge, bridge.default_parameters());
        const Image after_bridge = document.flattened_image();
        document.apply(stretch, stretch.default_parameters());
        const Image after_second = document.flattened_image();
        storage.wait_until_idle();
        CHECK(runs(fake) == before + 1);

        if (with_disk) {
            // The bridge's result is on disk, not to be recomputed; the stretch after it is
            // recomputed from it.
            CHECK(document.state_info(2).location == StateLocation::disk);
            CHECK(document.state_info(3).location == StateLocation::memory);
            for (int round = 0; round < 2; ++round) {
                document.undo();
                CHECK(identical(document.flattened_image(), after_bridge));
                document.undo();
                CHECK(identical(document.flattened_image(), after_stretch));
                document.redo();
                CHECK(identical(document.flattened_image(), after_bridge));
                document.redo();
                CHECK(identical(document.flattened_image(), after_second));
                document.move_to(1);
                CHECK(identical(document.flattened_image(), after_stretch));
                document.move_to(3);
                CHECK(identical(document.flattened_image(), after_second));
                document.move_to(2);
                CHECK(identical(document.flattened_image(), after_bridge));
                document.move_to(3);
                storage.wait_until_idle();
            }
        } else {
            // Without a directory the bridge's result, which only the history holds, is gone for
            // good: the states that need it cannot be reached, and the tool is not run for them.
            CHECK(document.state_info(2).location == StateLocation::unavailable);
            CHECK_FALSE(document.can_undo());
            CHECK_THROWS_AS(document.move_to(2), starbench::DocumentError);
            CHECK(identical(document.flattened_image(), after_second));
        }
        CHECK(runs(fake) == before + 1);
        CHECK(empty_directory(fake.exchange_directory()));
    }
}

TEST_CASE("external tools: a bridge cannot be an adjustment layer, and replay checks it first",
          "[external][document]") {
    FakeTool fake("graxpert", "document");
    fake.set_options(notes_options(fake));
    const Process& bridge = process("graxpert_denoising");
    Document document(test_image(3));
    CHECK_THROWS_MATCHES(
        document.add_adjustment_layer(bridge, bridge.default_parameters(), "Denoised", 1),
        ProcessError, MessageMatches(ContainsSubstring("cannot be an adjustment layer")));
    CHECK(document.layer_count() == 1);

    // A replay whose second step cannot run now changes nothing, and runs no step.
    starbench::ProcessSequence sequence;
    const Process& stretch = process("midtone_stretch");
    sequence.steps.push_back(
        starbench::ProcessStep::from_parameters(stretch.default_parameters(), "Stretch"));
    sequence.steps.push_back(
        starbench::ProcessStep::from_parameters(bridge.default_parameters(), "Denoise"));
    starbench::set_external_tool_path("graxpert", fake.notes_directory() / "no-such-program");
    const Image before = document.flattened_image();
    CHECK_THROWS_MATCHES(document.replay(sequence), ProcessError,
                         MessageMatches(ContainsSubstring("is not an executable file")));
    CHECK(document.history().empty());
    CHECK(identical(document.flattened_image(), before));
    CHECK(runs(fake) == 0);

    // Once the tool is there, the replay runs it once.
    starbench::set_external_tool_path("graxpert", starbench::test::fake_tool_program());
    document.replay(sequence);
    CHECK(document.history().size() == 2);
    CHECK(runs(fake) == 1);
}

// --- The real tools ------------------------------------------------------------------------------

TEST_CASE("external tools: the real programs, when asked for", "[external][real]") {
    // STARBENCH_REAL_TOOL_TESTS names the tools to test, such as "graxpert,siril"; their
    // programs come from the environment variables STARBENCH_<TOOL>. A real tool may download
    // models on its first run, which is why these tests run only on request.
    const std::string requested = starbench::test::environment("STARBENCH_REAL_TOOL_TESTS");
    if (requested.empty()) {
        SKIP("STARBENCH_REAL_TOOL_TESTS names no tool");
    }
    std::vector<std::string> tools;
    std::stringstream stream(requested);
    for (std::string tool; std::getline(stream, tool, ',');) {
        tools.push_back(tool);
    }
    // StarNet, DeepSNR and the RC-Astro tools are not among them: their agreements restrict using
    // the programs to test other software, so no test runs them.
    const std::vector<std::pair<std::string, std::string>> runs{
        {"graxpert", "graxpert_background_extraction"},
        {"siril", "siril_denoise"},
    };
    for (const auto& [tool, identifier] : runs) {
        if (std::find(tools.begin(), tools.end(), tool) == tools.end()) {
            continue;
        }
        CAPTURE(tool);
        // None of these asks Starbench for an acceptance of its licence.
        REQUIRE_FALSE(starbench::find_external_tool(tool)->needs_licence_acceptance);
        const starbench::ExternalToolStatus status = starbench::probe_external_tool(tool);
        REQUIRE(status.found);
        CHECK(status.version.has_value());
        const Process& bridge = process(identifier.c_str());
        REQUIRE(bridge.unavailable_reason() == std::nullopt);
        // A smooth gradient with a few stars, as a linear image.
        Image image(512, 512, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < 512; ++y) {
                for (std::size_t x = 0; x < 512; ++x) {
                    const bool star = (x % 97 == 13 && y % 89 == 7);
                    image.at(x, y, c) =
                        0.05F + 0.0001F * static_cast<float>(x + y) + (star ? 0.6F : 0.0F);
                }
            }
        }
        const Image original = image;
        bridge.apply(image, bridge.default_parameters());
        CHECK(image.width() == 512);
        CHECK(image.metadata() == original.metadata());
        CHECK(std::all_of(image.samples().begin(), image.samples().end(),
                          [](float sample) { return std::isfinite(sample); }));
    }
}
