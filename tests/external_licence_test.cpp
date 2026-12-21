// SPDX-License-Identifier: GPL-3.0-or-later

// The acceptance of the licence agreements of external tools: which tools need it, finding the
// agreement beside the program, the fingerprint, a bridge and a probe that do not run before
// acceptance, revised terms that ask again, no agreement found, withdrawing, the stores and the
// advice in the messages. The fake tool plays the tools, copied into folders with an invented
// agreement; no real agreement is used.

#include "external_test_support.h"
#include "test_support.h"

#include "external/sha256.h"

#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using Catch::Matchers::StartsWith;
using starbench::ExternalToolAgreement;
using starbench::Image;
using starbench::LicenceState;
using starbench::Process;
using starbench::ProcessError;
using starbench::test::FakeLicence;
using starbench::test::FakeTool;
using starbench::test::file_lines;

/// An invented agreement; no tool's real terms are part of the tests.
constexpr std::string_view invented_terms =
    "INVENTED TEST AGREEMENT\r\n"
    "Revision: 1\r\n"
    "\r\n"
    "These words stand in for the terms of a tool in the tests of Starbench.\r\n";

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// A copy of the fake tool in a folder of its own, as an installation of the tool: the program
/// file is returned.
std::filesystem::path installed_copy(const std::filesystem::path& folder, const std::string& name) {
    std::filesystem::create_directories(folder);
#ifdef _WIN32
    const std::filesystem::path program = folder / (name + ".exe");
#else
    const std::filesystem::path program = folder / name;
#endif
    std::filesystem::copy_file(starbench::test::fake_tool_program(), program);
    std::filesystem::permissions(program, std::filesystem::perms::owner_all);
    return program;
}

std::size_t runs(const FakeTool& tool) {
    return file_lines(tool.notes_directory() / "count").size();
}

Image starnet_image() { return starbench::test::varied_image(512, 512, 3); }

} // namespace

TEST_CASE("licences: StarNet2 and DeepSNR need acceptance, the other tools do not",
          "[external][licence]") {
    std::vector<std::string> needing;
    for (const starbench::ExternalToolDescription& tool : starbench::external_tools()) {
        if (tool.needs_licence_acceptance) {
            needing.push_back(tool.identifier);
            CHECK_FALSE(tool.licence_file_names.empty());
        } else {
            CHECK(starbench::external_tool_licence(tool.identifier).state ==
                  LicenceState::not_needed);
            ExternalToolAgreement agreement;
            agreement.identifier = tool.identifier;
            CHECK_THROWS_AS(starbench::accept_external_tool_licence(agreement),
                            std::invalid_argument);
        }
    }
    CHECK(needing == std::vector<std::string>{"starnet", "deepsnr"});
    CHECK_THROWS_AS(starbench::external_tool_licence("nothing"), std::invalid_argument);
    CHECK_THROWS_AS(starbench::external_tool_agreement("nothing"), std::invalid_argument);
    CHECK_THROWS_AS(starbench::withdraw_external_tool_licence("nothing"), std::invalid_argument);

    // A tool without its program has nothing to accept yet; its bridge says it is not found.
    starbench::set_external_tool_path("starnet", {});
    starbench::test::unset_environment("STARBENCH_STARNET");
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::no_program);
    CHECK_THAT(*process("starnet_star_removal").unavailable_reason(),
               ContainsSubstring("StarNet2 was not found"));
}

TEST_CASE("licences: a bridge does not run before its agreement is accepted, then it does",
          "[external][licence]") {
    const starbench::test::LicenceStoreOfTest acceptances(
        nullptr, "Accept it with 'tools accept {tool}' ({name}).");
    FakeTool fake("starnet", "licence-run", {}, FakeLicence::not_accepted);
    fake.set_options("count=" + (fake.notes_directory() / "count").string());
    const std::filesystem::path folder = fake.notes_directory() / "StarNet2";
    const std::filesystem::path program = installed_copy(folder, "starnet2");
    starbench::test::write_file(folder / "LICENSE.txt", invented_terms);
    starbench::set_external_tool_path("starnet", program);

    // The agreement beside the program, with its line ends made '\n'.
    const ExternalToolAgreement agreement = starbench::external_tool_agreement("starnet");
    CHECK(std::filesystem::equivalent(agreement.program, program));
    CHECK(std::filesystem::equivalent(agreement.file, folder / "LICENSE.txt"));
    CHECK(agreement.text == "INVENTED TEST AGREEMENT\nRevision: 1\n\nThese words stand in for "
                            "the terms of a tool in the tests of Starbench.\n");
    CHECK(agreement.fingerprint == "sha256:" + starbench::detail::sha256_hex(agreement.text));
    CHECK(agreement.problem.empty());
    REQUIRE_FALSE(agreement.searched.empty());
    CHECK(std::filesystem::equivalent(agreement.searched.back(), folder));

    // Not accepted: the bridge and the probe refuse before the program runs, with the advice.
    starbench::ExternalToolLicence licence = starbench::external_tool_licence("starnet");
    CHECK(licence.state == LicenceState::not_accepted);
    CHECK_FALSE(licence.acceptance.has_value());
    CHECK_THAT(licence.problem, ContainsSubstring("it has not been accepted"));
    CHECK_THAT(licence.problem, ContainsSubstring("Accept it with 'tools accept starnet' "
                                                  "(StarNet2)."));
    const Process& bridge = process("starnet_star_removal");
    CHECK(bridge.unavailable_reason() == licence.problem);
    const Image original = starnet_image();
    Image image = original;
    CHECK_THROWS_MATCHES(bridge.apply(image, bridge.default_parameters()), ProcessError,
                         MessageMatches(ContainsSubstring("it has not been accepted")));
    CHECK(starbench::test::identical(image, original));
    const starbench::ExternalToolStatus probed = starbench::probe_external_tool("starnet");
    CHECK_FALSE(probed.version.has_value());
    CHECK_THAT(probed.probe_problem, ContainsSubstring("it has not been accepted"));
    CHECK(runs(fake) == 0);

    // Accepted: recorded with the fingerprint and today's date, and the bridge runs.
    starbench::accept_external_tool_licence(agreement);
    licence = starbench::external_tool_licence("starnet");
    CHECK(licence.state == LicenceState::accepted);
    CHECK(licence.problem.empty());
    REQUIRE(licence.acceptance.has_value());
    CHECK(licence.acceptance->tool == "starnet");
    CHECK(licence.acceptance->fingerprint == agreement.fingerprint);
    CHECK(licence.acceptance->date.size() == 10);
    CHECK(licence.acceptance->date[4] == '-');
    CHECK(std::filesystem::equivalent(licence.acceptance->agreement, folder / "LICENSE.txt"));
    CHECK(bridge.unavailable_reason() == std::nullopt);
    bridge.apply(image, bridge.default_parameters());
    CHECK(runs(fake) == 1);
    CHECK(starbench::probe_external_tool("starnet").version == "9.9.9");

    // Revised terms ask again; an acceptance of what was read before the change is refused.
    starbench::test::write_file(folder / "LICENSE.txt", std::string(invented_terms) + "More.\n");
    licence = starbench::external_tool_licence("starnet");
    CHECK(licence.state == LicenceState::terms_changed);
    CHECK_THAT(licence.problem, ContainsSubstring("has changed since you accepted it on " +
                                                  licence.acceptance->date));
    CHECK_THROWS_MATCHES(bridge.apply(image, bridge.default_parameters()), ProcessError,
                         MessageMatches(ContainsSubstring("has changed since you accepted it")));
    CHECK(runs(fake) == 1);
    CHECK_THROWS_MATCHES(starbench::accept_external_tool_licence(agreement), std::runtime_error,
                         MessageMatches(ContainsSubstring("read it again before accepting it")));
    starbench::accept_external_tool_licence(starbench::external_tool_agreement("starnet"));
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::accepted);

    // The same terms with other line ends are the same terms.
    std::string unix_terms(invented_terms);
    std::erase(unix_terms, '\r');
    starbench::test::write_file(folder / "LICENSE.txt", "\xEF\xBB\xBF" + unix_terms + "More.\n");
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::accepted);

    // Withdrawn: the bridge refuses again.
    starbench::withdraw_external_tool_licence("starnet");
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::not_accepted);
    CHECK(bridge.unavailable_reason().has_value());
    // Withdrawing what is not accepted does nothing.
    starbench::withdraw_external_tool_licence("starnet");
    CHECK(runs(fake) == 1);
}

TEST_CASE("licences: the agreement is looked for above the program and behind a link",
          "[external][licence]") {
    const starbench::test::LicenceStoreOfTest acceptances;
    FakeTool fake("deepsnr", "licence-places", {}, FakeLicence::not_accepted);
    const std::filesystem::path base = fake.notes_directory();

    // One level up, as an installation with its program in bin.
    const std::filesystem::path program = installed_copy(base / "DeepSNR" / "bin", "deepsnr");
    starbench::test::write_file(base / "DeepSNR" / "LICENSE.txt", invented_terms);
    starbench::test::write_file(base / "DeepSNR" / "bin" / "LICENSE.txt", "Other words.\n");
    starbench::set_external_tool_path("deepsnr", program);
    ExternalToolAgreement agreement = starbench::external_tool_agreement("deepsnr");
    CHECK(std::filesystem::equivalent(agreement.file, base / "DeepSNR" / "LICENSE.txt"));
    starbench::accept_external_tool_licence(agreement);
    CHECK(starbench::external_tool_licence("deepsnr").state == LicenceState::accepted);

    // In lib/<program> beside the folder above, where packages put the program's other files.
    std::filesystem::remove(base / "DeepSNR" / "LICENSE.txt");
    std::filesystem::create_directories(base / "DeepSNR" / "lib" / "deepsnr");
    starbench::test::write_file(base / "DeepSNR" / "lib" / "deepsnr" / "LICENSE", invented_terms);
    agreement = starbench::external_tool_agreement("deepsnr");
    CHECK(std::filesystem::equivalent(agreement.file,
                                      base / "DeepSNR" / "lib" / "deepsnr" / "LICENSE"));
    CHECK(starbench::external_tool_licence("deepsnr").state == LicenceState::terms_changed);

#ifndef _WIN32
    // A link to the program, as in /usr/bin: the agreement is looked for where the program is.
    std::filesystem::create_directories(base / "links");
    std::filesystem::create_symlink(program, base / "links" / "deepsnr");
    starbench::set_external_tool_path("deepsnr", base / "links" / "deepsnr");
    agreement = starbench::external_tool_agreement("deepsnr");
    CHECK(std::filesystem::equivalent(agreement.file,
                                      base / "DeepSNR" / "lib" / "deepsnr" / "LICENSE"));
#endif
}

TEST_CASE("licences: shared files require a choice and never override a product agreement",
          "[external][licence]") {
    for (const auto& tool : starbench::external_tools()) {
        if (!tool.needs_licence_acceptance) {
            continue;
        }
        CAPTURE(tool.identifier);
        const starbench::test::LicenceStoreOfTest acceptances;
        FakeTool fake(tool.identifier, "shared-" + tool.identifier, {}, FakeLicence::not_accepted);
        const auto root = fake.notes_directory();
        fake.set_options("count=" + (root / "count").string());
        const auto& name = tool.program_names.front();
        const auto program = installed_copy(root / "bin", name);
        starbench::set_external_tool_path(tool.identifier, program);
        const auto foreign = root / "LICENSE";
        starbench::test::write_file(foreign, "Unrelated terms");
        const auto old_hash = "sha256:" + starbench::detail::sha256_hex("Unrelated terms");
        acceptances.store().record({.tool = tool.identifier,
                                    .fingerprint = old_hash,
                                    .date = "2026-01-02",
                                    .agreement = foreign});
        for (const auto& candidate : {foreign, root / "bin" / "LICENSE.txt"}) {
            starbench::test::write_file(candidate, "Unrelated terms");
            const auto licence = starbench::external_tool_licence(tool.identifier);
            CHECK(licence.state == LicenceState::not_accepted);
            CHECK(std::filesystem::equivalent(licence.agreement.suggestion, candidate));
            CHECK(licence.agreement.file.empty());
            CHECK(licence.agreement.fingerprint.empty());
            CHECK_THROWS_AS(starbench::accept_external_tool_licence(licence.agreement),
                            std::runtime_error);
            CHECK_FALSE(starbench::probe_external_tool(tool.identifier).probe_problem.empty());
            const auto& bridge = process(tool.identifier == "starnet" ? "starnet_star_removal"
                                                                      : "deepsnr_noise_reduction");
            auto image = starnet_image();
            CHECK_THROWS_AS(bridge.apply(image, bridge.default_parameters()), ProcessError);
            CHECK(runs(fake) == 0);
        }

        const auto installed = root / "share" / "licenses" / name / "LICENSE";
        std::filesystem::create_directories(installed.parent_path());
        // Even identical text must not make an old, ambiguous acceptance valid.
        starbench::test::write_file(installed, "Unrelated terms");
        CHECK(starbench::external_tool_licence(tool.identifier).state ==
              LicenceState::terms_changed);
        starbench::test::write_file(installed, invented_terms);
        const auto found = starbench::external_tool_agreement(tool.identifier);
        CHECK(std::filesystem::equivalent(found.file, installed));
        CHECK(found.suggestion.empty());
        const auto corrected = root / "original.txt";
        starbench::test::write_file(corrected, "Chosen terms");
        const auto selection = starbench::external_tool_agreement(tool.identifier, corrected);
        REQUIRE(selection.text == "Chosen terms");
        CHECK_THAT(selection.fingerprint, StartsWith("manual:"));
        starbench::accept_external_tool_licence(selection);
        CHECK(starbench::external_tool_licence(tool.identifier).state == LicenceState::accepted);
        std::filesystem::remove(corrected);
        CHECK(starbench::external_tool_licence(tool.identifier).state ==
              LicenceState::not_accepted);
        CHECK_FALSE(starbench::probe_external_tool(tool.identifier).probe_problem.empty());
    }
}

TEST_CASE("licences: an installed update asks again only for changed terms",
          "[external][licence]") {
    const starbench::test::LicenceStoreOfTest acceptances;
    FakeTool fake("deepsnr", "licence-update", {}, FakeLicence::not_accepted);
    const auto folder = fake.notes_directory() / "DeepSNR";
    const auto program = installed_copy(folder, "deepsnr");
    const auto terms = folder / "LICENSE.txt";
    starbench::set_external_tool_path("deepsnr", program);
    starbench::test::write_file(terms, "Terms A");
    const auto agreement = starbench::external_tool_agreement("deepsnr");
    starbench::accept_external_tool_licence(agreement);
    starbench::test::write_file(program, "Updated binary");
    CHECK(starbench::external_tool_licence("deepsnr").state == LicenceState::accepted);
    const auto stamp = std::filesystem::last_write_time(terms);
    starbench::test::write_file(terms, "Terms B");
    std::filesystem::last_write_time(terms, stamp);
    CHECK(starbench::external_tool_licence("deepsnr").state == LicenceState::terms_changed);
    CHECK_THROWS_AS(starbench::accept_external_tool_licence(agreement), std::runtime_error);
    CHECK_THAT(starbench::probe_external_tool("deepsnr").probe_problem,
               ContainsSubstring("has changed since you accepted"));
}

TEST_CASE("licences: manual agreements bind the text and the program", "[external][licence]") {
    const starbench::test::LicenceStoreOfTest acceptances;
    FakeTool fake("starnet", "licence-none", {}, FakeLicence::not_accepted);
    const std::filesystem::path folder = fake.notes_directory() / "portable";
    const std::filesystem::path program = installed_copy(folder, "starnet2");
    starbench::set_external_tool_path("starnet", program);

    const ExternalToolAgreement agreement = starbench::external_tool_agreement("starnet");
    CHECK(agreement.file.empty());
    CHECK(agreement.text.empty());
    CHECK_FALSE(agreement.problem.empty());
    CHECK(agreement.fingerprint.empty());
    CHECK_THROWS_AS(starbench::accept_external_tool_licence(agreement), std::runtime_error);
    const auto selected = folder / "manual.txt";
    starbench::test::write_file(selected, "   ");
    CHECK(starbench::external_tool_agreement("starnet", selected).fingerprint.empty());
    starbench::test::write_file(selected, "Original manual terms");
    const auto manual = starbench::external_tool_agreement("starnet", selected);
    starbench::accept_external_tool_licence(manual);
    auto licence = starbench::external_tool_licence("starnet");
    REQUIRE(licence.state == LicenceState::accepted);
    CHECK(licence.acceptance->agreement == selected);
    starbench::test::write_file(selected, "Revised manual terms");
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::terms_changed);
    CHECK_THROWS_AS(starbench::accept_external_tool_licence(manual), std::runtime_error);
    starbench::test::write_file(selected, "Original manual terms");

    // A shared file appearing afterwards cannot displace the explicit choice.
    starbench::test::write_file(folder / "LICENSE.txt", invented_terms);
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::accepted);
    std::filesystem::remove(folder / "LICENSE.txt");
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::accepted);

    // A replacement may preserve both the size and modification time of the executable.
    const auto stamp = std::filesystem::last_write_time(program);
    const auto size = std::filesystem::file_size(program);
    starbench::test::write_file(program, std::string(size, 'x'));
    std::filesystem::last_write_time(program, stamp);
    CHECK_THAT(starbench::probe_external_tool("starnet").probe_problem,
               ContainsSubstring("has changed since you accepted"));
    CHECK_THROWS_AS(starbench::accept_external_tool_licence(manual), std::runtime_error);
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::terms_changed);

    // Another program file (an update) asks again.
    starbench::test::write_file(program, "#!/bin/sh\nexit 0\n");
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::terms_changed);

    // An agreement too large to be one is not taken.
    starbench::test::write_file(selected, std::string((1U << 20U) + 1U, 'x'));
    licence = starbench::external_tool_licence("starnet");
    CHECK(licence.state == LicenceState::not_accepted);
    CHECK_THAT(licence.problem, ContainsSubstring("larger than a licence agreement can be"));
    CHECK_THROWS_AS(
        starbench::accept_external_tool_licence(starbench::external_tool_agreement("starnet")),
        std::runtime_error);
}

TEST_CASE("licences: the file of acceptances", "[external][licence]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("licence-file");
    const std::filesystem::path file = directory / "folder" / "acceptances.json";
    const starbench::test::LicenceStoreOfTest acceptances(
        std::make_shared<starbench::FileLicenceAcceptanceStore>(file));
    FakeTool fake("starnet", "licence-file", {}, FakeLicence::not_accepted);
    const std::filesystem::path folder = fake.notes_directory() / "StarNet2";
    starbench::set_external_tool_path("starnet", installed_copy(folder, "starnet2"));
    starbench::test::write_file(folder / "LICENSE.txt", invented_terms);

    // Asking creates nothing.
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::not_accepted);
    CHECK_FALSE(std::filesystem::exists(file));

    starbench::accept_external_tool_licence(starbench::external_tool_agreement("starnet"));
    REQUIRE(std::filesystem::exists(file));
    const std::string text = starbench::test::read_file(file);
    CHECK_THAT(text, ContainsSubstring("\"tool\": \"starnet\""));
    CHECK_THAT(text, ContainsSubstring("\"fingerprint\": \"sha256:"));
    CHECK_FALSE(std::filesystem::exists(file.string() + ".new"));

    // Another store on the same file, as another program, sees the acceptance.
    const starbench::FileLicenceAcceptanceStore other(file);
    const auto found = other.find("starnet");
    REQUIRE(found.has_value());
    CHECK(found == starbench::external_tool_licence("starnet").acceptance);
    CHECK_FALSE(other.find("deepsnr").has_value());

    // A second tool is added beside the first; withdrawing removes one.
    starbench::FileLicenceAcceptanceStore writer(file);
    writer.record({.tool = "deepsnr",
                   .fingerprint = "sha256:00",
                   .date = "2026-01-02",
                   .agreement = "/x/\"quoted\" \\ path"});
    CHECK(other.find("deepsnr")->agreement == "/x/\"quoted\" \\ path");
    CHECK(starbench::external_tool_licence("starnet").state == LicenceState::accepted);
    starbench::withdraw_external_tool_licence("starnet");
    CHECK_FALSE(other.find("starnet").has_value());
    CHECK(other.find("deepsnr").has_value());

    // A file Starbench did not write: nothing is accepted, and nothing is overwritten.
    starbench::test::write_file(file, "not json");
    const starbench::ExternalToolLicence licence = starbench::external_tool_licence("starnet");
    CHECK(licence.state == LicenceState::not_accepted);
    CHECK_THAT(licence.problem, ContainsSubstring("is not one Starbench wrote"));
    CHECK_THROWS_AS(
        starbench::accept_external_tool_licence(starbench::external_tool_agreement("starnet")),
        starbench::LicenceStoreError);
    CHECK(starbench::test::read_file(file) == "not json");
}

TEST_CASE("licences: without a store nothing is accepted or recorded", "[external][licence]") {
    const starbench::test::LicenceStoreOfTest acceptances;
    starbench::set_licence_acceptance({});
    FakeTool fake("deepsnr", "licence-no-store", {}, FakeLicence::not_accepted);
    const starbench::ExternalToolLicence licence = starbench::external_tool_licence("deepsnr");
    CHECK(licence.state == LicenceState::not_accepted);
    // The advice without settings names the three places.
    CHECK_THAT(licence.problem, ContainsSubstring("External Tools"));
    CHECK_THAT(licence.problem, ContainsSubstring("'starbench-cli tools accept deepsnr'"));
    CHECK_THAT(licence.problem,
               ContainsSubstring("starbench.accept_external_tool_licence(\"deepsnr\")"));
    CHECK_THROWS_AS(
        starbench::accept_external_tool_licence(starbench::external_tool_agreement("deepsnr")),
        starbench::LicenceStoreError);
}

#ifndef _WIN32
TEST_CASE("licences: the default file is in the user's data folder of Starbench",
          "[external][licence]") {
    const std::string before = starbench::test::environment("XDG_DATA_HOME");
    starbench::test::set_environment("XDG_DATA_HOME", "/data/home");
    const std::filesystem::path file = starbench::default_licence_acceptance_file();
    if (before.empty()) {
        starbench::test::unset_environment("XDG_DATA_HOME");
    } else {
        starbench::test::set_environment("XDG_DATA_HOME", before);
    }
#ifdef __APPLE__
    CHECK(file.filename() == "licence-acceptances.json");
#else
    CHECK(file == "/data/home/Starbench/Starbench/licence-acceptances.json");
#endif
}
#endif
