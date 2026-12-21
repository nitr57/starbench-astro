// SPDX-License-Identifier: GPL-3.0-or-later

// The credits of processes and commands (starbench/credit.h): the text of a credit, the credits
// of every process and command that takes up another free program's method, idea, defaults or
// code (the table below, as the Sources comments and docs/provenance.md say), none for the
// others, and no name of a program that may be named in source citations only, in any text of a
// declaration that a user reads.

#include <starbench/common_area.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/credit.h>
#include <starbench/debayer.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cctype>
#include <map>
#include <string>
#include <string_view>
#include <vector>

using starbench::Credit;
using starbench::CreditKind;

namespace {

/// The credits of each process that has some, as credit_full_text gives them.
const std::map<std::string, std::vector<std::string>, std::less<>>& expected_credits() {
    static const std::map<std::string, std::vector<std::string>, std::less<>> credits{
        {"balanced_stretch", {"Idea: EZ Soft Stretch, S. Dimant (MIT, https://deepskies.space/)"}},
        {"statistical_stretch",
         {"Method: Statistical Stretch of Seti Astro Suite Pro, Franklin Marek (GPL-3.0, "
          "https://github.com/setiastro/setiastrosuitepro)"}},
        {"star_stretch",
         {"Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek (GPL-3.0, "
          "https://github.com/setiastro/setiastrosuitepro)",
          "Method of the colour settings: VeraLux StarComposer, Riccardo Paterniti "
          "(GPL-3.0-or-later, https://gitlab.com/free-astro/siril-scripts)"}},
        {"arcsinh_stretch",
         {"Method of the automatic settings, white highlights and mix: VeraLux HyperMetric "
          "Stretch, Riccardo Paterniti (GPL-3.0-or-later, "
          "https://gitlab.com/free-astro/siril-scripts)"}},
        {"curves",
         {"Idea of the lightness and chroma modes: VeraLux Curves, Riccardo Paterniti "
          "(GPL-3.0-or-later, https://gitlab.com/free-astro/siril-scripts)"}},
        {"gradient_removal",
         {"Idea: VeraLux Nox, Riccardo Paterniti (GPL-3.0-or-later, "
          "https://gitlab.com/free-astro/siril-scripts)"}},
        {"dual_band_separation",
         {"Idea: VeraLux Alchemy, Riccardo Paterniti (GPL-3.0-or-later, "
          "https://gitlab.com/free-astro/siril-scripts)"}},
        {"broadband_star_colour",
         {"Idea: Planck Star Color Mapping, R. Raupach (GPL-3.0, "
          "https://github.com/DrRaupach/PSCM)"}},
        {"green_cast_removal",
         {"Method: Remove Green Noise of Siril, Team free-astro (GPL-3.0-or-later, "
          "https://siril.org)"}},
        {"auto_stretch",
         {"Defaults: autostretch of Siril, Team free-astro (GPL-3.0-or-later, "
          "https://siril.org)"}},
        {"sky_grid_reprojection",
         {"Idea of the smallest-area rotation: maximum framing of Siril, Team free-astro "
          "(GPL-3.0-or-later, https://siril.org)"}},
        {"field_match",
         {"Idea of the held gains and slopes: Mosaic Master of Seti Astro Suite Pro, Franklin "
          "Marek (GPL-3.0, https://github.com/setiastro/setiastrosuitepro)"}},
        {"reference_gradient_removal",
         {"Defaults of the least coverage: Survey Reference Gradient Correction of Seti Astro "
          "Suite Pro, Franklin Marek (GPL-3.0, https://github.com/setiastro/setiastrosuitepro)",
          "Data of the survey reference: H-alpha all-sky map, D. P. Finkbeiner (ApJS 146, 407, "
          "2003), from the surveys VTSS, SHASSA and WHAM (public domain, "
          "https://ui.adsabs.harvard.edu/abs/2003ApJS..146..407F)",
          "Data of the survey reference: its HiPS CDS/P/Finkbeiner and the cutout service "
          "hips2fits, CDS, Strasbourg (CNRS/Unistra) (ODbL-1.0, "
          "https://doi.org/10.26093/cds/aladin/3a4t-avb)"}},
        {"annotate",
         {"Data of the constellation lines: constellations.lines.json of d3-celestial, Olaf Frohn "
          "(BSD-3-Clause, https://github.com/ofrohn/d3-celestial)",
          "Data of the constellation lines: constellation charts, IAU and Sky & Telescope "
          "(Roger Sinnott and Rick Fienberg, figures by Alan MacRobert) (CC-BY-4.0, "
          "https://www.iau.org/IAU/Astronomy-FAQs/Constellations.aspx)"}},
    };
    return credits;
}

std::vector<std::string> full_texts(const std::vector<Credit>& credits) {
    std::vector<std::string> texts;
    for (const Credit& credit : credits) {
        texts.push_back(starbench::credit_full_text(credit));
    }
    return texts;
}

std::string lower(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

/// Every text of a declaration that a user reads: in the window, the help view, the command
/// line, Python and MCP.
std::vector<std::string> user_texts(const starbench::ProcessDeclaration& declaration) {
    std::vector<std::string> texts{declaration.label, declaration.summary, declaration.description};
    for (const Credit& credit : declaration.credits) {
        texts.push_back(starbench::credit_full_text(credit));
    }
    for (const starbench::ParameterDeclaration& parameter : declaration.parameters) {
        texts.push_back(parameter.label);
        texts.push_back(parameter.help);
        texts.push_back(parameter.group);
        if (const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
            for (const starbench::ChoiceOption& option : starbench::choice_options(*choice)) {
                texts.push_back(option.label);
                texts.push_back(option.help);
                texts.push_back(option.group);
            }
            texts.push_back(choice->unavailable_help);
        }
        if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind)) {
            for (const starbench::TextReference& entry : text->reference) {
                texts.push_back(entry.group);
                texts.push_back(entry.usage);
                texts.push_back(entry.help);
            }
            for (const std::string& label : text->example_labels) {
                texts.push_back(label);
            }
        }
    }
    return texts;
}

/// Programs and makers that docs/provenance.md allows in source citations only, or nowhere.
constexpr std::string_view restricted_names[] = {
    "pixinsight", "pleiades", "dspx",  "deep sky colors",       "deepskycolors",
    "photoshop",  "adobe",    "pcl::", "astro pixel processor", "startools",
};

} // namespace

TEST_CASE("credits: the text of a credit names what was taken, the work and its author",
          "[credits]") {
    const Credit method{.kind = CreditKind::method,
                        .work = "Star Stretch",
                        .program = "Seti Astro Suite Pro",
                        .author = "Franklin Marek",
                        .licence = "GPL-3.0",
                        .address = "https://example.org/sasp"};
    CHECK(starbench::credit_text(method) ==
          "Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek");
    CHECK(starbench::credit_source_text(method) == "GPL-3.0, https://example.org/sasp");
    CHECK(starbench::credit_full_text(method) ==
          "Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek (GPL-3.0, "
          "https://example.org/sasp)");

    Credit idea = method;
    idea.kind = CreditKind::idea;
    idea.program.clear();
    idea.work = "A Script";
    idea.part = "colour modes";
    CHECK(starbench::credit_text(idea) == "Idea of the colour modes: A Script, Franklin Marek");
    idea.licence.clear();
    CHECK(starbench::credit_full_text(idea) ==
          "Idea of the colour modes: A Script, Franklin Marek (https://example.org/sasp)");
    idea.address.clear();
    CHECK(starbench::credit_full_text(idea) == starbench::credit_text(idea));

    Credit code = method;
    code.kind = CreditKind::code;
    CHECK(starbench::credit_text(code).starts_with("Code: "));
    Credit defaults = method;
    defaults.kind = CreditKind::defaults;
    CHECK(starbench::credit_text(defaults).starts_with("Defaults: "));

    CHECK(starbench::credit_kind_name(CreditKind::method) == "method");
    CHECK(starbench::credit_kind_name(CreditKind::idea) == "idea");
    CHECK(starbench::credit_kind_name(CreditKind::defaults) == "defaults");
    CHECK(starbench::credit_kind_name(CreditKind::code) == "code");

    Credit data = method;
    data.kind = CreditKind::data;
    data.program.clear();
    CHECK(starbench::credit_text(data) == "Data: Star Stretch, Franklin Marek");
    CHECK(starbench::credit_kind_name(CreditKind::data) == "data");
}

TEST_CASE("credits: every process credits what its sources say, and only that", "[credits]") {
    for (const starbench::Process* process : starbench::all_processes()) {
        const starbench::ProcessDeclaration& declaration = process->declaration();
        INFO("process " << declaration.identifier);
        const auto expected = expected_credits().find(declaration.identifier);
        if (expected == expected_credits().end()) {
            CHECK(declaration.credits.empty());
        } else {
            CHECK(full_texts(declaration.credits) == expected->second);
        }
        for (const Credit& credit : declaration.credits) {
            // Each names what it is, from whom, under which licence and where.
            CHECK(!credit.work.empty());
            CHECK(!credit.author.empty());
            CHECK(!credit.licence.empty());
            CHECK(credit.address.starts_with("https://"));
        }
    }
    // Every process of the table exists.
    for (const auto& [identifier, credits] : expected_credits()) {
        INFO("process " << identifier);
        CHECK(starbench::find_process(identifier) != nullptr);
    }
}

TEST_CASE("credits: debayering and cosmetic correction credit their sources", "[credits]") {
    CHECK(full_texts(starbench::debayer_credits()) ==
          std::vector<std::string>{
              "Code: RCD of librtprocess, Luis Sanz Rodríguez and Ingo Weyrich "
              "(GPL-3.0-or-later, https://github.com/CarVac/librtprocess)",
              "Code: VNG of librtprocess, Ingo Weyrich, after dcraw by Dave Coffin "
              "(GPL-3.0-or-later, https://github.com/CarVac/librtprocess)"});
    CHECK(full_texts(starbench::cosmetic_correction_credits()) ==
          std::vector<std::string>{
              "Idea of the test across the colours of raw frames: Cosmetic Correction of Seti "
              "Astro Suite Pro, Franklin Marek (GPL-3.0, "
              "https://github.com/setiastro/setiastrosuitepro)"});
    CHECK(full_texts(starbench::common_area_credits()) ==
          std::vector<std::string>{
              "Idea of the share of the frames for the area they cover: Stacking Suite of Seti "
              "Astro Suite Pro, Franklin Marek (GPL-3.0, "
              "https://github.com/setiastro/setiastrosuitepro)"});
}

TEST_CASE("credits: no text a user reads names a program that is cited in sources only",
          "[credits]") {
    std::vector<std::string> texts;
    for (const starbench::Process* process : starbench::all_processes()) {
        for (std::string& text : user_texts(process->declaration())) {
            texts.push_back(process->declaration().identifier + ": " + std::move(text));
        }
    }
    for (const auto& credits :
         {starbench::debayer_credits(), starbench::cosmetic_correction_credits(),
          starbench::common_area_credits()}) {
        for (const Credit& credit : credits) {
            texts.push_back(starbench::credit_full_text(credit));
        }
    }
    for (const std::string& text : texts) {
        const std::string folded = lower(text);
        for (const std::string_view name : restricted_names) {
            INFO(text);
            CHECK(folded.find(name) == std::string::npos);
        }
    }
}
