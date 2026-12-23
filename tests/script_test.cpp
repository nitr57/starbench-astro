// SPDX-License-Identifier: GPL-3.0-or-later

// Scripts of the user as processes (starbench/scripts.h): reading the block of a script, the
// identifiers, the .npy exchange, the folder, the allowances, and runs in a real Python with
// numpy (STARBENCH_TEST_PYTHON), with progress, messages, errors, a missing package,
// cancellation, the history's description, and scripts written for Siril's Python module; the
// sample scripts (scripts/samples), copied into a folder and run.
// Without that Python the runs are skipped, unless STARBENCH_REQUIRE_PYTHON_TESTS=1.

#include "external_test_support.h"
#include "test_support.h"

#include "external/exchange.h"
#include "external/sha256.h"
#include "preprocessing/preprocessing_json.h"
#include "scripts/script_internal.h"
#include "scripts/toml_subset.h"

#include <starbench/document.h>
#include <starbench/external_tools.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/scripts.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::Message;
using Catch::Matchers::MessageMatches;
using Catch::Matchers::StartsWith;
using starbench::ChoiceParameter;
using starbench::Document;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::RealParameter;
using starbench::ScriptError;
using starbench::ScriptKind;
using starbench::test::fresh_directory;
using starbench::test::write_file;

/// The example of the documentation, with the parameters of every kind.
constexpr std::string_view example = R"(# /// script
# requires-python = ">=3.9"
# dependencies = ["numpy"]
#
# [tool.starbench]
# api = 1
# label = "Scaled Offset"
# summary = "Multiplies the image and adds an offset."
# keeps_linearity = true
#
# [[tool.starbench.parameters]]
# identifier = "factor"
# label = "Factor"
# kind = "real"
# default = 2.0
# minimum = 0.0
# maximum = 10.0
# help = "What every sample is multiplied by."
#
# [[tool.starbench.parameters]]
# identifier = "offset"
# label = "Offset"
# kind = "integer"
# default = 0
# minimum = -5
# maximum = 5
#
# [[tool.starbench.parameters]]
# identifier = "mode"
# label = "Mode"
# kind = "choice"
# default = "add"
#
# [[tool.starbench.parameters.options]]
# identifier = "add"
# label = "Add"
#
# [[tool.starbench.parameters.options]]
# identifier = "subtract"
# label = "Subtract"
# help = "Subtracts the offset instead."
#
# [[tool.starbench.parameters]]
# identifier = "loud"
# label = "Loud"
# kind = "boolean"
# advanced = true
# ///

import numpy as np

def process(image, parameters, context):
    context.progress(0.5)
    offset = parameters["offset"] * (1 if parameters["mode"] == "add" else -1)
    if parameters["loud"]:
        print("printed by the script")
        context.message("factor %g" % parameters["factor"])
    return image * parameters["factor"] + offset
)";

/// A script with a block whose only text differs: the given lines replace the table.
std::string with_table(std::string_view table) {
    return "# /// script\n# [tool.starbench]\n" + std::string(table) + "# ///\n";
}

std::filesystem::path test_python() {
#ifdef STARBENCH_TEST_PYTHON
    return STARBENCH_TEST_PYTHON;
#else
    return {};
#endif
}

/// Whether the runs in Python can be tested; fails instead with STARBENCH_REQUIRE_PYTHON_TESTS.
bool python_available() {
    const std::filesystem::path python = test_python();
    if (!python.empty() && std::filesystem::exists(python)) {
        return true;
    }
    if (starbench::test::environment("STARBENCH_REQUIRE_PYTHON_TESTS") == "1") {
        FAIL("STARBENCH_REQUIRE_PYTHON_TESTS=1, but the build has no Python to run scripts in");
    }
    SKIP("The build has no Python to run scripts in.");
    return false;
}

/// While it exists: the given Python as the external tool "python", allowances kept in a file
/// of the test, exchange folders in a directory of the test; the folder of scripts is loaded
/// empty again at the end.
class ScriptRun {
  public:
    explicit ScriptRun(std::string_view name)
        : directory_(fresh_directory(name)),
          previous_python_(starbench::external_tool_path("python")) {
        std::filesystem::create_directories(scripts());
        std::filesystem::create_directories(exchange());
        starbench::set_external_tool_path("python", test_python());
        starbench::set_script_approval_file(directory_ / "approvals.json");
        starbench::detail::set_exchange_parent(exchange());
    }
    ScriptRun(const ScriptRun&) = delete;
    ScriptRun& operator=(const ScriptRun&) = delete;
    ScriptRun(ScriptRun&&) = delete;
    ScriptRun& operator=(ScriptRun&&) = delete;
    ~ScriptRun() {
        starbench::set_external_tool_path("python", previous_python_);
        starbench::set_script_approval_file({});
        starbench::detail::set_exchange_parent({});
        (void)starbench::load_scripts({});
    }

    [[nodiscard]] std::filesystem::path scripts() const { return directory_ / "scripts"; }
    [[nodiscard]] std::filesystem::path exchange() const { return directory_ / "exchange"; }

    /// Writes the script into the folder, loads the folder, and returns the script's process.
    const Process& load(const std::string& file_name, std::string_view text) const {
        write_file(scripts() / file_name, text);
        const starbench::ScriptFolderScan scan = starbench::load_scripts(scripts());
        for (const starbench::ScriptFileState& state : scan.files) {
            if (state.file.filename() == file_name) {
                INFO(state.problem);
                REQUIRE(state.process != nullptr);
                return *state.process;
            }
        }
        FAIL("the file was not found in the folder");
        throw std::logic_error("unreachable");
    }

    [[nodiscard]] bool exchange_empty() const { return std::filesystem::is_empty(exchange()); }

  private:
    std::filesystem::path directory_;
    std::filesystem::path previous_python_;
};

Image ramp(std::size_t width, std::size_t height, std::size_t channels) {
    Image image = Image::uninitialized(width, height, channels);
    auto samples = image.samples();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(i % 97) / 97.0F;
    }
    return image;
}

} // namespace

TEST_CASE("the TOML reader reads real numbers and refuses malformed ones", "[scripts]") {
    // Read with parse_real rather than std::from_chars, whose floating-point overloads libc++
    // does not have.
    const auto real = [](std::string_view text) {
        const auto table = starbench::detail::parse_toml("x = " + std::string(text) + "\n");
        const auto* member = starbench::detail::toml_member(table, "x");
        REQUIRE(member != nullptr);
        REQUIRE(std::holds_alternative<double>(member->value));
        return std::get<double>(member->value);
    };
    CHECK(real("0.1") == 0.1);
    CHECK(real("+1.5") == 1.5);
    CHECK(real("-2.5E-2") == -0.025);
    CHECK(real("1e3") == 1000.0);
    CHECK(real("6.626e-34") == 6.626e-34);
    CHECK(real("1_000.25") == 1000.25);
    for (const char* bad : {"1.", ".5", "1.e3", "1e", "1e400", "1.2.3", "1e3.5", "1+2"}) {
        CAPTURE(bad);
        CHECK_THROWS_AS(starbench::detail::parse_toml("x = " + std::string(bad) + "\n"),
                        starbench::detail::TomlError);
    }
}

TEST_CASE("a script's block declares its process", "[scripts]") {
    const starbench::ScriptHeader header =
        starbench::read_script_header(example, "Scaled-Offset.py");
    const starbench::ProcessDeclaration& declaration = header.declaration;
    CHECK(header.kind == ScriptKind::starbench);
    CHECK(header.dependencies == std::vector<std::string>{"numpy"});
    CHECK(declaration.identifier == "script_scaled_offset");
    CHECK(declaration.label == "Scaled Offset");
    CHECK(declaration.summary == "Multiplies the image and adds an offset.");
    CHECK(declaration.keeps_linearity);
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.repeatable);
    REQUIRE(declaration.parameters.size() == 4);
    const auto& factor = std::get<RealParameter>(declaration.parameters[0].kind);
    CHECK(factor.default_value == 2.0);
    CHECK(factor.maximum == 10.0);
    CHECK(factor.step == 0.1);
    CHECK(factor.decimals == 1);
    CHECK(declaration.parameters[0].help == "What every sample is multiplied by.");
    const auto& mode = std::get<ChoiceParameter>(declaration.parameters[2].kind);
    REQUIRE(mode.options.size() == 2);
    CHECK(mode.options[1].identifier == "subtract");
    CHECK(mode.options[1].help == "Subtracts the offset instead.");
    CHECK(declaration.parameters[3].advanced);
}

TEST_CASE("the identifier of a script comes from its file name", "[scripts]") {
    CHECK(starbench::script_identifier("Local-Contrast.py") == "script_local_contrast");
    CHECK(starbench::script_identifier("  my  2nd script!.py") == "script_my_2nd_script");
    CHECK(starbench::script_identifier("ÄÖ.py") == std::nullopt);
    CHECK(starbench::script_identifier("--.py") == std::nullopt);
}

TEST_CASE("a script's block that cannot be used is refused with its line", "[scripts]") {
    const auto refused = [](std::string_view text) {
        try {
            (void)starbench::read_script_header(text, "bad.py");
        } catch (const ScriptError& error) {
            return std::string(error.what());
        }
        return std::string("accepted");
    };
    CHECK_THAT(refused("import numpy\n"), StartsWith("bad.py: declares no process"));
    CHECK(refused(with_table("# api = 2\n# label = \"A\"\n# summary = \"B\"\n")) ==
          "bad.py, line 3: api = 2 is a version of the script interface that this Starbench does "
          "not offer; it offers version 1. A newer Starbench may run it");
    CHECK_THAT(refused(with_table("# api = 1\n# summary = \"B\"\n")),
               ContainsSubstring("label is missing"));
    CHECK(refused(with_table("# api = 1\n# label = \"A\"\n# summary = \"B\"\n# colour = 1\n")) ==
          "bad.py, line 6: unknown key colour");
    const std::string parameter = "# api = 1\n# label = \"A\"\n# summary = \"B\"\n"
                                  "# [[tool.starbench.parameters]]\n"
                                  "# identifier = \"Strength\"\n# label = \"S\"\n";
    CHECK_THAT(refused(with_table(parameter + "# kind = \"real\"\n# minimum = 0\n# maximum = 1\n")),
               StartsWith("bad.py, line 7: parameter 1: identifier \"Strength\" must be "
                          "snake_case"));
    CHECK(refused(with_table("# api = 1\n# label = \"A\"\n# summary = \"B\"\n"
                             "# [[tool.starbench.parameters]]\n# identifier = \"s\"\n"
                             "# label = \"S\"\n# kind = \"real\"\n# minimum = 2\n"
                             "# maximum = 1\n")) ==
          "bad.py, line 11: parameter 1: maximum: 1 is below the minimum 2");
    CHECK_THAT(refused(with_table("# api = 1\n# label = \"A\"\n# summary = \"B\"\n"
                                  "# [[tool.starbench.parameters]]\n# identifier = \"s\"\n"
                                  "# label = \"S\"\n# kind = \"choice\"\n")),
               ContainsSubstring("a choice needs options"));
    CHECK_THAT(refused(with_table("# api = 1\n# label = \"A\n")), StartsWith("bad.py, line 4:"));
    CHECK_THAT(refused("# /// script\n# [tool.starbench]\nimport numpy\n"),
               StartsWith("bad.py, line 3: the block \"# /// script\" ends without"));
    CHECK_THAT(refused("# /// script\n# [tool.starbench]\n"), ContainsSubstring("has no end"));
}

TEST_CASE("a script that imports sirilpy needs no block", "[scripts]") {
    const auto header = starbench::read_script_header(
        "import sys\nimport sirilpy as s\nsiril = s.SirilInterface()\n", "dark_structure-v2.py");
    CHECK(header.kind == ScriptKind::siril);
    CHECK(header.declaration.label == "dark structure v2");
    CHECK(header.declaration.identifier == "script_dark_structure_v2");
    CHECK(header.declaration.parameters.empty());
    CHECK(starbench::read_script_header("from sirilpy import LogColor\n", "a.py").kind ==
          ScriptKind::siril);
    CHECK_THROWS_AS(starbench::read_script_header("import sirilpyx\n", "a.py"), ScriptError);
}

TEST_CASE("images go to scripts and come back as .npy files", "[scripts]") {
    const std::filesystem::path directory = fresh_directory("script_npy");
    Image image = ramp(5, 3, 3);
    image.metadata().keywords.push_back({"OBJECT", std::string("M 31"), ""});
    starbench::detail::write_npy(image, directory / "image.npy");
    const Image back = starbench::detail::read_npy(directory / "image.npy", image, "The test");
    CHECK(std::equal(back.samples().begin(), back.samples().end(), image.samples().begin()));
    CHECK(back.metadata().keywords == image.metadata().keywords);
    CHECK_THROWS_MATCHES(
        starbench::detail::read_npy(directory / "image.npy", ramp(5, 3, 1), "The test"),
        ProcessError,
        Message("The test gave back an image of shape (3, 3, 5), not the shape of its input "
                "(1, 3, 5)."));
    CHECK_THROWS_MATCHES(starbench::detail::read_npy(directory / "none.npy", image, "The test"),
                         ProcessError, Message("The test wrote no result."));
}

TEST_CASE("a script runs in Python once the user has allowed it", "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_run");
    const Process& process = run.load("scaled_offset.py", example);
    CHECK(starbench::find_process("script_scaled_offset") == &process);
    const starbench::ScriptSource* source = starbench::script_source(process);
    REQUIRE(source != nullptr);
    CHECK(process.declaration().script == (run.scripts() / "scaled_offset.py").string());

    // Not allowed: nothing runs.
    const auto reason = process.unavailable_reason();
    REQUIRE(reason.has_value());
    CHECK_THAT(*reason, StartsWith("Scaled Offset runs only after you have allowed its script "
                                   "scaled_offset.py (version " +
                                   source->version() + ")"));
    Image image = ramp(7, 4, 3);
    const Image original = image;
    ParameterSet parameters = process.default_parameters();
    CHECK_THROWS_AS(process.apply(image, parameters), ProcessError);

    starbench::approve_script(process);
    CHECK(starbench::script_approved(process));
    parameters.set("factor", 3.0);
    parameters.set("offset", std::int64_t{2});
    parameters.set("mode", std::string("subtract"));
    parameters.set("loud", true);
    std::vector<std::string> messages;
    std::vector<double> progress;
    ExecutionContext context;
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    context.progress = [&](double fraction) { progress.push_back(fraction); };
    process.apply(image, parameters, context);
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        REQUIRE(image.samples()[i] == original.samples()[i] * 3.0F - 2.0F);
    }
    CHECK(messages == std::vector<std::string>{"Scaled Offset: printed by the script",
                                               "Scaled Offset: factor 3"});
    CHECK(std::find(progress.begin(), progress.end(), 0.5 * 0.99) != progress.end());
    CHECK(progress.back() == 1.0);
    CHECK(run.exchange_empty());
    CHECK(process.change_summary(parameters) ==
          "script scaled_offset.py, version " + source->version());

    // A changed file is a new version, which must be allowed again; the old process lives on.
    std::string changed(example);
    changed += "# changed\n";
    const Process& again = run.load("scaled_offset.py", changed);
    CHECK(&again != &process);
    CHECK_FALSE(starbench::script_approved(again));
    CHECK(starbench::find_process("script_scaled_offset") == &again);
    CHECK(process.declaration().label == "Scaled Offset");

    // Withdrawn, it does not run.
    starbench::approve_script(again);
    starbench::withdraw_script_approval(again);
    CHECK_FALSE(starbench::script_approved(again));
}

TEST_CASE("a script's step in the history names the script and its version", "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_history");
    const Process& process = run.load("scaled_offset.py", example);
    starbench::approve_script(process);
    Document document(ramp(6, 5, 1));
    document.apply(process, process.default_parameters());
    REQUIRE(document.history().size() == 1);
    CHECK_THAT(document.history().back().description,
               StartsWith("Scaled Offset on ") &&
                   ContainsSubstring(" (script scaled_offset.py, version " +
                                     starbench::script_source(process)->version() + ")"));
    document.undo();
    CHECK(document.history_position() == 0);
}

TEST_CASE("a script acts on all layers: one step, each layer's result kept, all or nothing",
          "[scripts][all_layers]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_all_layers");
    // Halves the image; fails on one whose first sample is above 0.9.
    const Process& process =
        run.load("halve.py", with_table("# api = 1\n# label = \"Halve\"\n# summary = \"H\"\n") +
                                 "import numpy as np\n"
                                 "def process(image, parameters, context):\n"
                                 "    if image.flat[0] > 0.9:\n"
                                 "        raise ValueError('too bright')\n"
                                 "    return image * np.float32(0.5)\n");
    starbench::approve_script(process);
    // Two pixel layers: the bottom one, and a dark one above it.
    Image dark = ramp(6, 5, 1);
    for (float& sample : dark.samples()) {
        sample *= 0.25F;
    }
    Document document(ramp(6, 5, 1));
    const auto bottom = document.active_layer();
    const auto top = document.add_pixel_layer(dark, "Dark", 1);
    document.apply_to_all_layers(process, process.default_parameters());
    REQUIRE(document.history().size() == 2);
    CHECK_THAT(document.history().back().description, StartsWith("Halve on all 2 layers"));
    REQUIRE(document.history().back().process.has_value());
    CHECK(document.history().back().process->all_layers);
    const auto halved = [](Image image) {
        for (float& sample : image.samples()) {
            sample *= 0.5F;
        }
        return image;
    };
    CHECK(starbench::test::identical(*document.layer(bottom).pixels(), halved(ramp(6, 5, 1))));
    CHECK(starbench::test::identical(*document.layer(top).pixels(), halved(dark)));
    // The result is kept: undo and redo do not run the script again.
    const Image applied_top = *document.layer(top).pixels();
    starbench::set_external_tool_path("python", {});
    document.undo();
    CHECK(starbench::test::identical(*document.layer(top).pixels(), dark));
    document.redo();
    CHECK(starbench::test::identical(*document.layer(top).pixels(), applied_top));
    starbench::set_external_tool_path("python", test_python());

    // The script fails on the second layer: the document stays as it was.
    Image bright = ramp(6, 5, 1);
    bright.samples()[0] = 0.95F;
    (void)document.add_pixel_layer(bright, "Bright", 2);
    const std::size_t steps = document.history().size();
    const Image bottom_before = *document.layer(bottom).pixels();
    CHECK_THROWS_MATCHES(document.apply_to_all_layers(process, process.default_parameters()),
                         ProcessError, MessageMatches(ContainsSubstring("too bright")));
    CHECK(document.history().size() == steps);
    CHECK(starbench::test::identical(*document.layer(bottom).pixels(), bottom_before));
    CHECK(starbench::test::identical(*document.layer(top).pixels(), applied_top));
    CHECK(run.exchange_empty());
}

TEST_CASE("a script that fails says why and where", "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_failure");
    const std::string head = with_table("# api = 1\n# label = \"Broken\"\n# summary = \"B\"\n");
    const Process& raising =
        run.load("broken.py", head + "def process(image, parameters, context):\n"
                                     "    return image / undefined_name\n");
    starbench::approve_script(raising);
    Image image = ramp(4, 4, 1);
    CHECK_THROWS_MATCHES(
        raising.apply(image, raising.default_parameters()), ProcessError,
        Message("Broken: NameError: name 'undefined_name' is not defined (line 8 of broken.py). "
                "The image is unchanged."));
    CHECK(run.exchange_empty());

    const Process& shape = run.load("broken.py", head + "def process(image, parameters, c):\n"
                                                        "    return image[:, :2]\n");
    starbench::approve_script(shape);
    CHECK_THROWS_MATCHES(
        shape.apply(image, shape.default_parameters()), ProcessError,
        MessageMatches(ContainsSubstring("gave back an array of shape (1, 2, 4)")));

    const Process& missing = run.load(
        "broken.py", "# /// script\n# dependencies = [\"opencv-python\"]\n# [tool.starbench]\n"
                     "# api = 1\n# label = \"Broken\"\n# summary = \"B\"\n# ///\n"
                     "import cv2_that_is_not_there\n");
    starbench::approve_script(missing);
    CHECK_THROWS_MATCHES(
        missing.apply(image, missing.default_parameters()), ProcessError,
        MessageMatches(StartsWith("broken.py needs the Python package \"cv2_that_is_not_there\"") &&
                       ContainsSubstring(" -m pip install cv2_that_is_not_there") &&
                       ContainsSubstring("The script declares these packages: opencv-python.")));
}

TEST_CASE("what a script that succeeds wrote to its error output comes as one message",
          "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_error_output");
    const std::string head = with_table("# api = 1\n# label = \"Chatty\"\n# summary = \"C\"\n");
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    const auto messages_of = [&](const std::string& body) {
        const Process& process =
            run.load("chatty.py", head +
                                      "import sys, warnings\n"
                                      "def process(image, parameters, context):\n" +
                                      body + "    return image\n");
        starbench::approve_script(process);
        messages.clear();
        Image image = ramp(4, 4, 1);
        process.apply(image, process.default_parameters(), context);
        return messages;
    };

    // After what it printed, in the order of the lines; empty lines are left out.
    CHECK(messages_of("    print('first', file=sys.stderr)\n"
                      "    print('', file=sys.stderr)\n"
                      "    print('  second', file=sys.stderr)\n"
                      "    print('printed')\n") ==
          std::vector<std::string>{"Chatty: printed", "Chatty: error output:\nfirst\n  second"});
    CHECK(messages_of("    warnings.warn('old habit')\n").size() == 1);
    CHECK_THAT(messages.front(), StartsWith("Chatty: error output:\n") &&
                                     ContainsSubstring("UserWarning: old habit"));

    // Of a long one the last 20 lines.
    std::string last = "Chatty: the last 20 lines of the error output:";
    for (int line = 11; line <= 30; ++line) {
        last += "\nline " + std::to_string(line);
    }
    CHECK(messages_of("    for i in range(1, 31):\n"
                      "        print('line', i, file=sys.stderr)\n") ==
          std::vector<std::string>{last});

    CHECK(messages_of("").empty());
}

TEST_CASE("a script can be cancelled", "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_cancel");
    const Process& process =
        run.load("slow.py", with_table("# api = 1\n# label = \"Slow\"\n# summary = \"B\"\n") +
                                "import time\n"
                                "def process(image, parameters, context):\n"
                                "    context.progress(0.1)\n"
                                "    time.sleep(120)\n"
                                "    return image\n");
    starbench::approve_script(process);
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        if (fraction > 0.0) {
            cancel = true;
        }
    };
    Image image = ramp(4, 4, 1);
    CHECK_THROWS_AS(process.apply(image, process.default_parameters(), context), ProcessCancelled);
    CHECK(run.exchange_empty());
}

TEST_CASE("a script written for Siril runs with Starbench's stand-in for sirilpy", "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_siril");
    const Process& process = run.load("half_bright.py", R"(import sys
import sirilpy as s
import numpy as np

siril = s.SirilInterface()
try:
    siril.connect()
except s.SirilConnectionError:
    sys.exit(1)
siril.cmd("requires", "1.2.0")
if not siril.is_image_loaded():
    sys.exit(1)
with siril.image_lock():
    data = siril.get_image_pixeldata()
    keywords = siril.get_image_keywords()
    siril.log("shape %s, object %s, colour %d" % (data.shape, keywords.object,
                                                   s.LogColor.GREEN))
    siril.update_progress("Halving", 0.5)
    siril.undo_save_state("half")
    siril.set_image_pixeldata((data * 0.5).astype(np.float32))
)");
    REQUIRE(starbench::script_source(process)->kind == ScriptKind::siril);
    CHECK(process.declaration().label == "half bright");
    starbench::approve_script(process);
    Image image = ramp(6, 4, 3);
    image.metadata().keywords.push_back({"OBJECT", std::string("M 42"), "the object"});
    const Image original = image;
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    process.apply(image, process.default_parameters(), context);
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        REQUIRE(image.samples()[i] == original.samples()[i] * 0.5F);
    }
    CHECK(image.metadata().keywords == original.metadata().keywords);
    CHECK(messages == std::vector<std::string>{"half bright: shape (3, 4, 6), object M 42, "
                                               "colour 3"});

    // A Siril command and a call that Starbench does not serve are refused by name.
    const Process& command = run.load("stretch.py", "import sirilpy as s\n"
                                                    "siril = s.SirilInterface()\n"
                                                    "siril.connect()\n"
                                                    "siril.cmd(\"autostretch\")\n");
    starbench::approve_script(command);
    CHECK_THROWS_MATCHES(
        command.apply(image, command.default_parameters()), ProcessError,
        MessageMatches(ContainsSubstring("CommandError: Siril's command autostretch is not "
                                         "available in Starbench") &&
                       ContainsSubstring("Auto Stretch") &&
                       ContainsSubstring("(line 4 of stretch.py)")));
    const Process& sequence = run.load("sequence.py", "import sirilpy as s\n"
                                                      "siril = s.SirilInterface()\n"
                                                      "siril.get_seq()\n");
    starbench::approve_script(sequence);
    CHECK_THROWS_MATCHES(sequence.apply(image, sequence.default_parameters()), ProcessError,
                         MessageMatches(ContainsSubstring("SirilError") &&
                                        ContainsSubstring("SirilInterface.get_seq is not among "
                                                          "them")));
    // ensure_installed installs nothing; the import that follows names the package.
    const Process& installer = run.load("installer.py", "import sirilpy as s\n"
                                                        "s.ensure_installed(\"astropy_absent\")\n"
                                                        "import astropy_absent\n");
    starbench::approve_script(installer);
    CHECK_THROWS_MATCHES(installer.apply(image, installer.default_parameters()), ProcessError,
                         MessageMatches(StartsWith("installer.py needs the Python package "
                                                   "\"astropy_absent\"")));
}

TEST_CASE("a script folder lists its scripts and the files that declare none", "[scripts]") {
    const std::filesystem::path folder = fresh_directory("script_folder");
    write_file(folder / "b.py", example);
    write_file(folder / "a.py", "print('no block')\n");
    write_file(folder / "crop.py", with_table("# api = 1\n# label = \"C\"\n# summary = \"S\"\n"));
    write_file(folder / "B-.py", example);
    write_file(folder / "notes.txt", "not a script");
    write_file(folder / ".#b.py", example);
    const starbench::ScriptFolderScan scan = starbench::load_scripts(folder);
    REQUIRE(scan.files.size() == 4);
    CHECK(scan.files[0].file.filename() == "B-.py");
    CHECK(scan.files[0].process != nullptr);
    CHECK_THAT(scan.files[1].problem, StartsWith("a.py: declares no process"));
    CHECK(scan.files[2].problem == "b.py: its process would have the identifier script_b, which "
                                   "another script of the folder has; rename the file");
    CHECK(scan.files[3].process != nullptr);
    CHECK(starbench::script_processes().size() == 2);
    CHECK(starbench::find_process("crop") != scan.files[3].process);
    CHECK(starbench::find_process("script_crop") == scan.files[3].process);
    (void)starbench::load_scripts({});
    CHECK(starbench::script_processes().empty());
    CHECK(starbench::find_process("script_crop") == nullptr);
}

TEST_CASE("the example script of the documentation runs", "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_example");
    const std::string text = starbench::test::read_file(
        std::filesystem::path(STARBENCH_SOURCE_ROOT) / "docs" / "scripts" / "local_contrast.py");
    const Process& process = run.load("local_contrast.py", text);
    CHECK(process.declaration().label == "Local Contrast Boost");
    starbench::approve_script(process);
    Image image = ramp(40, 30, 3);
    const Image original = image;
    ParameterSet parameters = process.default_parameters();
    parameters.set("amount", 0.0);
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    try {
        process.apply(image, parameters, context);
    } catch (const ProcessError& error) {
        // The example needs scipy, which the Python of the build need not have.
        if (std::string(error.what()).find("needs the Python package \"scipy\"") !=
            std::string::npos) {
            SKIP(error.what());
        }
        throw;
    }
    CHECK(std::equal(image.samples().begin(), image.samples().end(), original.samples().begin()));
    CHECK(messages ==
          std::vector<std::string>{"Local Contrast Boost: Lifted structures of about 8 px by 0."});
    parameters.set("amount", 1.0);
    process.apply(image, parameters);
    CHECK_FALSE(
        std::equal(image.samples().begin(), image.samples().end(), original.samples().begin()));
}

namespace {

/// The sample Finishing as the program carries it.
std::string_view finishing_text() {
    for (const starbench::SampleScript& sample : starbench::sample_scripts()) {
        if (sample.file_name == "finishing.py") {
            return sample.text;
        }
    }
    FAIL("Finishing is no sample script");
    return {};
}

/// An image of one row whose pixels are grey: every channel holds the value.
Image grey_row(const std::vector<float>& values, std::size_t channels = 3) {
    Image image = Image::uninitialized(values.size(), 1, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t x = 0; x < values.size(); ++x) {
            image.at(x, 0, c) = values[x];
        }
    }
    return image;
}

/// An image of one row of the given colours.
Image colour_row(const std::vector<std::array<float, 3>>& colours) {
    Image image = Image::uninitialized(colours.size(), 1, 3);
    for (std::size_t x = 0; x < colours.size(); ++x) {
        for (std::size_t c = 0; c < 3; ++c) {
            image.at(x, 0, c) = colours[x][c];
        }
    }
    return image;
}

float luminance(const Image& image, std::size_t x) {
    return 0.2126F * image.at(x, 0, 0) + 0.7152F * image.at(x, 0, 1) + 0.0722F * image.at(x, 0, 2);
}

float spread(const Image& image, std::size_t x) {
    const float r = image.at(x, 0, 0);
    const float g = image.at(x, 0, 1);
    const float b = image.at(x, 0, 2);
    return std::max({r, g, b}) - std::min({r, g, b});
}

bool same_samples(const Image& a, const Image& b) {
    return a.samples().size() == b.samples().size() &&
           std::equal(a.samples().begin(), a.samples().end(), b.samples().begin());
}

} // namespace

TEST_CASE("the sample scripts are declared and are added to a script folder", "[scripts]") {
    // The text the program carries is the file of the repository.
    REQUIRE(starbench::sample_scripts().size() == 1);
    CHECK(finishing_text() ==
          starbench::test::read_file(std::filesystem::path(STARBENCH_SOURCE_ROOT) / "scripts" /
                                     "samples" / "finishing.py"));
    const starbench::ScriptHeader header =
        starbench::read_script_header(finishing_text(), "finishing.py");
    const starbench::ProcessDeclaration& declaration = header.declaration;
    CHECK(declaration.identifier == "script_finishing");
    CHECK(declaration.label == "Finishing");
    CHECK_FALSE(declaration.pointwise);
    CHECK_FALSE(declaration.keeps_linearity);
    CHECK(header.dependencies == std::vector<std::string>{"numpy"});
    std::vector<std::string> identifiers;
    for (const starbench::ParameterDeclaration& parameter : declaration.parameters) {
        identifiers.push_back(parameter.identifier);
        CHECK_FALSE(parameter.help.empty());
    }
    CHECK(identifiers == std::vector<std::string>{"exposure", "blacks", "whites", "shadows",
                                                  "highlights", "contrast", "clarity",
                                                  "clarity_radius", "vibrance", "saturation"});

    // Added to a folder that does not exist yet; not allowed in advance.
    const ScriptRun run("script_samples");
    const std::filesystem::path folder = run.scripts() / "new";
    starbench::SampleScriptsAdded added = starbench::add_sample_scripts(folder);
    CHECK(added.added == std::vector<std::string>{"finishing.py"});
    CHECK(added.present.empty());
    CHECK(added.kept.empty());
    CHECK(starbench::test::read_file(folder / "finishing.py") == finishing_text());
    const starbench::ScriptFolderScan scan = starbench::load_scripts(folder);
    REQUIRE(scan.files.size() == 1);
    REQUIRE(scan.files[0].process != nullptr);
    CHECK(scan.files[0].process->declaration().identifier == "script_finishing");
    CHECK_FALSE(starbench::script_approved(*scan.files[0].process));

    // Again: there already. A file of the same name with another text is left alone.
    added = starbench::add_sample_scripts(folder);
    CHECK(added.added.empty());
    CHECK(added.present == std::vector<std::string>{"finishing.py"});
    write_file(folder / "finishing.py", "# my own\n");
    added = starbench::add_sample_scripts(folder);
    CHECK(added.kept == std::vector<std::string>{"finishing.py"});
    CHECK(starbench::test::read_file(folder / "finishing.py") == "# my own\n");
    CHECK_THROWS_AS(starbench::add_sample_scripts({}), ScriptError);
}

TEST_CASE("adding the sample scripts replaces and truncates nothing", "[scripts]") {
    const ScriptRun run("script_samples_exclusive");
    const std::filesystem::path folder = run.scripts() / "exclusive";
    const std::filesystem::path final_name = folder / "finishing.py";
    std::filesystem::create_directories(folder);
    write_file(run.scripts() / "aim.txt", "# the aim\n");
    starbench::detail::SampleScriptSeams& seams = starbench::detail::sample_script_seams();
    // The seams are empty again however the test ends.
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        ~Restore() { starbench::detail::sample_script_seams() = {}; }
    } restore;
    starbench::SampleScriptsAdded added;

    // The partial name chosen first is taken, by a file of another text (and, where there are
    // symbolic links, by a link to one): what is there is not written, and the next name chosen
    // takes the text.
    const std::filesystem::path taken = folder / ".finishing.py.taken.new";
    const std::filesystem::path free = folder / ".finishing.py.free.new";
    std::vector<std::filesystem::path> asked;
    seams.partial_name = [&](const std::filesystem::path& file) {
        CHECK(file == final_name);
        asked.push_back(asked.empty() ? taken : free);
        return asked.back();
    };
    write_file(taken, "# the aim\n");
    added = starbench::add_sample_scripts(folder);
    CHECK(added.added == std::vector<std::string>{"finishing.py"});
    CHECK(asked == std::vector<std::filesystem::path>{taken, free});
    CHECK(starbench::test::read_file(taken) == "# the aim\n");
    CHECK(starbench::test::read_file(final_name) == finishing_text());
    CHECK_FALSE(std::filesystem::exists(free));
    std::filesystem::remove(final_name);
    std::filesystem::remove(taken);
#ifndef _WIN32
    std::filesystem::create_symlink(run.scripts() / "aim.txt", taken);
    asked.clear();
    added = starbench::add_sample_scripts(folder);
    CHECK(added.added == std::vector<std::string>{"finishing.py"});
    CHECK(asked.size() == 2);
    CHECK(std::filesystem::is_symlink(taken));
    CHECK(starbench::test::read_file(run.scripts() / "aim.txt") == "# the aim\n");
    CHECK(starbench::test::read_file(final_name) == finishing_text());
    std::filesystem::remove(final_name);
    std::filesystem::remove(taken);
#endif
    seams.partial_name = nullptr;

    // The final name taken after it was found free and before the file is installed under it:
    // what took it stays as it is, the sample counts as kept, and no partial file is left.
    seams.before_install = [](const std::filesystem::path& file) {
        write_file(file, "# theirs\n");
    };
    added = starbench::add_sample_scripts(folder);
    CHECK(added.added.empty());
    CHECK(added.kept == std::vector<std::string>{"finishing.py"});
    CHECK(starbench::test::read_file(final_name) == "# theirs\n");
    std::filesystem::remove(final_name);
#ifndef _WIN32
    // Also by a symbolic link that points nowhere, which is not followed.
    seams.before_install = [&run](const std::filesystem::path& file) {
        std::filesystem::create_symlink(run.scripts() / "nowhere.py", file);
    };
    added = starbench::add_sample_scripts(folder);
    CHECK(added.kept == std::vector<std::string>{"finishing.py"});
    CHECK(std::filesystem::is_symlink(final_name));
    CHECK(std::filesystem::read_symlink(final_name) == run.scripts() / "nowhere.py");
    CHECK_FALSE(std::filesystem::exists(run.scripts() / "nowhere.py"));
    std::filesystem::remove(final_name);
#endif
    seams.before_install = nullptr;

#ifndef _WIN32
    // A symbolic link at the final name before the check is the user's, also a link to a file
    // of the same text.
    write_file(run.scripts() / "copy.py", std::string(finishing_text()));
    std::filesystem::create_symlink(run.scripts() / "copy.py", final_name);
    added = starbench::add_sample_scripts(folder);
    CHECK(added.kept == std::vector<std::string>{"finishing.py"});
    CHECK(std::filesystem::is_symlink(final_name));
    std::filesystem::remove(final_name);
#endif
    added = starbench::add_sample_scripts(folder);
    CHECK(added.added == std::vector<std::string>{"finishing.py"});
    CHECK_FALSE(std::filesystem::is_symlink(final_name));
    CHECK(starbench::test::read_file(final_name) == finishing_text());
    CHECK(starbench::test::read_file(run.scripts() / "aim.txt") == "# the aim\n");
    // No partial file is left behind.
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        names.push_back(entry.path().filename().string());
    }
    CHECK(names == std::vector<std::string>{"finishing.py"});
}

TEST_CASE("the sample script Finishing runs and moves the image the right way", "[scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_finishing");
    const Process& process = run.load("finishing.py", std::string(finishing_text()));
    starbench::approve_script(process);
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    // The image after Finishing with the given controls moved, the others at their defaults.
    auto finished = [&](Image image, const std::map<std::string, double>& moved) {
        ParameterSet parameters = process.default_parameters();
        for (const auto& [name, value] : moved) {
            if (name == "exposure" || name == "clarity_radius") {
                parameters.set(name, value);
            } else {
                parameters.set(name, static_cast<std::int64_t>(value));
            }
        }
        process.apply(image, parameters, context);
        return image;
    };

    // Every control at 0: the image as it was, bit for bit, also outside 0 to 1.
    Image varied = ramp(9, 5, 3);
    for (std::size_t i = 0; i < varied.samples().size(); i += 7) {
        varied.samples()[i] = i % 2 == 0 ? 1.75F : -0.25F;
    }
    CHECK(same_samples(finished(varied, {}), varied));
    const Image varied_grey = ramp(9, 5, 1);
    CHECK(same_samples(finished(varied_grey, {}), varied_grey));

    // The tone controls on grey pixels, whose channels stay equal: the curves of the header.
    // Positions: -0.2, 0, 0.25, 1/3, 0.5, 2/3, 0.75, 1, 1.5.
    const Image tones =
        grey_row({-0.2F, 0.0F, 0.25F, 1.0F / 3.0F, 0.5F, 2.0F / 3.0F, 0.75F, 1.0F, 1.5F});
    auto at = [](const Image& image, std::size_t x) {
        CHECK(image.at(x, 0, 0) == Approx(image.at(x, 0, 1)).margin(1e-6));
        CHECK(image.at(x, 0, 2) == Approx(image.at(x, 0, 1)).margin(1e-6));
        return static_cast<double>(image.at(x, 0, 1));
    };
    const Image exposed = finished(tones, {{"exposure", 1.0}});
    for (std::size_t x = 0; x < tones.width(); ++x) {
        CHECK(exposed.at(x, 0, 0) == tones.at(x, 0, 0) * 2.0F);
    }
    const Image lifted_black = finished(tones, {{"blacks", 100}});
    CHECK(at(lifted_black, 1) == Approx(0.1).margin(1e-5));
    CHECK(at(lifted_black, 0) == Approx(0.1 - 0.7 * 0.2).margin(1e-5));
    CHECK(at(lifted_black, 7) == Approx(1.0).margin(1e-5));
    CHECK(at(finished(tones, {{"blacks", -100}}), 1) == Approx(-0.1).margin(1e-5));
    const Image raised_white = finished(tones, {{"whites", 100}});
    CHECK(at(raised_white, 1) == Approx(0.0).margin(1e-5));
    CHECK(at(raised_white, 7) == Approx(1.1).margin(1e-5));
    CHECK(at(raised_white, 8) == Approx(1.1 + 1.3 * 0.5).margin(1e-5));
    CHECK(at(finished(tones, {{"whites", -100}}), 7) == Approx(0.9).margin(1e-5));
    const Image lifted_shadows = finished(tones, {{"shadows", 100}});
    CHECK(at(lifted_shadows, 3) == Approx(1.0 / 3.0 + 0.75 * 4.0 / 27.0).margin(1e-5));
    CHECK(at(lifted_shadows, 1) == Approx(0.0).margin(1e-6));
    CHECK(at(lifted_shadows, 7) == Approx(1.0).margin(1e-5));
    CHECK(at(lifted_shadows, 8) == Approx(1.5).margin(1e-5));
    CHECK(at(finished(tones, {{"shadows", -100}}), 3) < 1.0 / 3.0 - 0.1);
    const Image lowered_highlights = finished(tones, {{"highlights", -100}});
    CHECK(at(lowered_highlights, 5) == Approx(2.0 / 3.0 - 0.75 * 4.0 / 27.0).margin(1e-5));
    CHECK(at(lowered_highlights, 7) == Approx(1.0).margin(1e-5));
    CHECK(at(lowered_highlights, 8) == Approx(1.0 + 1.75 * 0.5).margin(1e-5));
    CHECK(at(finished(tones, {{"highlights", 100}}), 5) > 2.0 / 3.0 + 0.1);
    const Image contrasted = finished(tones, {{"contrast", 100}});
    CHECK(at(contrasted, 2) == Approx(0.125).margin(1e-5));
    CHECK(at(contrasted, 4) == Approx(0.5).margin(1e-5));
    CHECK(at(contrasted, 6) == Approx(0.875).margin(1e-5));
    CHECK(at(contrasted, 8) == Approx(1.0 + 0.5 / 3.0).margin(1e-5));
    CHECK(at(contrasted, 0) == Approx(-0.2 / 3.0).margin(1e-5));
    // A faint sample keeps its value: 1e-8 becomes 1e-8 / 3 (the slope 1/3 at black), not 0.
    Image faint = Image::uninitialized(1, 1, 1);
    faint.at(0, 0, 0) = 1e-8F;
    const Image faint_contrasted = finished(faint, {{"contrast", 100}});
    CHECK(faint_contrasted.at(0, 0, 0) == Approx(1e-8 / 3.0).epsilon(1e-4));
    const Image flattened = finished(tones, {{"contrast", -100}});
    CHECK(at(flattened, 2) > 0.25);
    CHECK(at(flattened, 6) < 0.75);

    // Above 1 nothing is clipped: with every tone control at its end, 1.2 and 1.5 stay above 1
    // and apart.
    const Image bright = grey_row({0.5F, 1.0F, 1.2F, 1.5F});
    for (const char* name : {"blacks", "whites", "shadows", "highlights", "contrast"}) {
        for (const double value : {-100.0, 100.0}) {
            INFO(name << " " << value);
            const Image out = finished(bright, {{name, value}});
            CHECK(at(out, 2) > 1.0);
            CHECK(at(out, 3) > at(out, 2) + 0.05);
        }
    }

    // Clarity: blocks of 8 pixels, 0.4 and 0.6, grow apart with +100 and come closer with -100;
    // a row above 1 is left as it is.
    Image blocks = Image::uninitialized(64, 64, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 64; ++y) {
            for (std::size_t x = 0; x < 64; ++x) {
                blocks.at(x, y, c) = y == 0 ? 1.25F : (((x / 8) + (y / 8)) % 2 == 0 ? 0.4F : 0.6F);
            }
        }
    }
    auto block_contrast = [](const Image& image) {
        return static_cast<double>(image.at(12, 12, 1) - image.at(4, 12, 1));
    };
    const Image clearer = finished(blocks, {{"clarity", 100}, {"clarity_radius", 8.0}});
    const Image softer = finished(blocks, {{"clarity", -100}, {"clarity_radius", 8.0}});
    CHECK(block_contrast(blocks) == Approx(-0.2).margin(1e-6));
    CHECK(block_contrast(clearer) < -0.25);
    CHECK(block_contrast(softer) > -0.15);
    CHECK(block_contrast(softer) < 0.0);
    for (std::size_t x = 0; x < 64; ++x) {
        CHECK(clearer.at(x, 0, 0) == 1.25F);
    }

    // Colour: the tone controls keep the hue, the colour controls the luminance.
    const Image colours =
        colour_row({{0.6F, 0.4F, 0.3F}, {0.52F, 0.5F, 0.48F}, {0.9F, 0.3F, 0.1F}});
    const Image shadowed = finished(colours, {{"shadows", 100}});
    auto hue_ratio = [](const Image& image) {
        return static_cast<double>((image.at(0, 0, 0) - image.at(0, 0, 1)) /
                                   (image.at(0, 0, 1) - image.at(0, 0, 2)));
    };
    CHECK(hue_ratio(shadowed) == Approx(hue_ratio(colours)).epsilon(1e-4));
    CHECK(luminance(shadowed, 0) > luminance(colours, 0) + 0.05F);
    const Image grey = finished(colours, {{"saturation", -100}});
    const Image vivid = finished(colours, {{"saturation", 100}});
    const Image vibrant = finished(colours, {{"vibrance", 100}});
    for (std::size_t x = 0; x < 3; ++x) {
        CHECK(spread(grey, x) == Approx(0.0).margin(1e-6));
        CHECK(spread(vivid, x) == Approx(2.0 * spread(colours, x)).epsilon(1e-4));
        CHECK(luminance(grey, x) == Approx(luminance(colours, x)).margin(1e-5));
        CHECK(luminance(vivid, x) == Approx(luminance(colours, x)).margin(1e-5));
        CHECK(luminance(vibrant, x) == Approx(luminance(colours, x)).margin(1e-5));
        CHECK(spread(vibrant, x) > spread(colours, x));
    }
    // Vibrance acts more on the faint colour than on the strong one; Saturation pushes the
    // strong one out of 0 to 1 and keeps it there.
    CHECK(spread(vibrant, 1) / spread(colours, 1) > 1.8F);
    CHECK(spread(vibrant, 2) / spread(colours, 2) < 1.2F);
    CHECK(vivid.at(2, 0, 0) > 1.0F);
    CHECK(vivid.at(2, 0, 2) < 0.0F);

    // Monochrome: the colour controls do nothing, and say so; the tone controls act.
    const Image mono = grey_row({0.25F, 0.5F, 0.75F, 1.5F}, 1);
    messages.clear();
    CHECK(same_samples(finished(mono, {{"vibrance", 100}, {"saturation", -100}}), mono));
    CHECK(std::find(messages.begin(), messages.end(),
                    "Finishing: Vibrance and Saturation do nothing on an image without three "
                    "channels.") != messages.end());
    const Image mono_contrast = finished(mono, {{"contrast", 100}});
    CHECK(mono_contrast.at(0, 0) == Approx(0.125).margin(1e-5));
    CHECK(mono_contrast.at(3, 0) == Approx(1.0 + 0.5 / 3.0).margin(1e-5));
    CHECK(run.exchange_empty());
}

// --- The modules a script imports from its folder ---------------------------------------------

namespace {

/// A script that multiplies the image by factor() of what it imports with the given lines.
std::string importing(std::string_view lines) {
    return with_table("# api = 1\n# label = \"Importing\"\n# summary = \"I\"\n") +
           "import numpy as np\n" + std::string(lines) +
           "\ndef process(image, parameters, context):\n"
           "    return image * np.float32(factor())\n";
}

/// A module whose factor() gives the value; loading it adds a line to the file marker.
std::string module_text(const std::string& value, const std::filesystem::path& marker) {
    return "with open(r'" + marker.string() +
           "', 'a') as file:\n    file.write('ran\\n')\n\ndef factor():\n    return " + value +
           "\n";
}

/// Applies the process to a small image; gives the factor of the result, or the message of the
/// failure.
struct Outcome {
    float factor = 0.0F;
    std::string problem;
    std::vector<std::string> messages;
};

Outcome outcome_of(const Process& process) {
    Outcome outcome;
    Image image = Image::uninitialized(2, 2, 1);
    for (float& sample : image.samples()) {
        sample = 0.5F;
    }
    ExecutionContext context;
    context.messages = [&](std::string_view text) { outcome.messages.emplace_back(text); };
    try {
        process.apply(image, process.default_parameters(), context);
        outcome.factor = image.samples()[0] / 0.5F;
    } catch (const ProcessError& error) {
        outcome.problem = error.what();
    }
    return outcome;
}

} // namespace

TEST_CASE("the modules a script imports from its folder are part of what the user allows",
          "[scripts][modules]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_modules");
    const auto marker = run.scripts() / "marker.txt";
    struct Case {
        std::string lines;
        /// The files, each with factor() giving the number, and the one that is changed.
        std::vector<std::pair<std::string, std::string>> files;
        std::string changed;
    };
    const auto text = [&](const std::string& value) { return module_text(value, marker); };
    const std::vector<Case> cases{
        {"from helper import factor", {{"helper.py", text("3.0")}}, "helper.py"},
        {"import os, helper as h\nfactor = h.factor", {{"helper.py", text("3.0")}}, "helper.py"},
        // Within a function, after a semicolon, over several lines.
        {"def factor():\n    pass; from tools.curves import (  # a comment\n        other,\n"
         "        factor as f)\n    return f()",
         {{"tools/__init__.py", ""},
          {"tools/curves.py", "from .base import factor\nother = 1\n"},
          {"tools/base.py", text("3.0")}},
         "tools/base.py"},
        // A folder without __init__.py, and a relative import in it.
        {"import parts.one\nfactor = parts.one.factor",
         {{"parts/one.py", "from . import two\nfactor = two.factor\n"},
          {"parts/two.py", text("3.0")}},
         "parts/two.py"},
        // A package that loads its modules by their names, and import_module with a plain name.
        {"import importlib\nfactor = importlib.import_module('plug').factor",
         {{"plug/__init__.py", "import importlib\nfactor = importlib.import_module("
                               "'.' + 'late', __name__).factor\n"},
          {"plug/late.py", text("3.0")}},
         "plug/late.py"},
    };
    for (const Case& each : cases) {
        CAPTURE(each.lines);
        std::filesystem::remove_all(run.scripts());
        std::filesystem::create_directories(run.scripts());
        for (const auto& [file, content] : each.files) {
            std::filesystem::create_directories((run.scripts() / file).parent_path());
            write_file(run.scripts() / file, content);
        }
        const Process& process = run.load("importing.py", importing(each.lines));
        starbench::approve_script(process);
        Outcome outcome = outcome_of(process);
        CHECK(outcome.problem == "");
        CHECK(outcome.factor == 3.0F);

        // Nothing changed: the same process, still allowed.
        CHECK(&run.load("importing.py", importing(each.lines)) == &process);
        CHECK(starbench::script_approved(process));

        // A module changed after the allowance: what runs is what was allowed, and the next load
        // asks again.
        write_file(run.scripts() / each.changed, text("5.0"));
        outcome = outcome_of(process);
        CHECK(outcome.problem == "");
        CHECK(outcome.factor == 3.0F);
        const Process& again = run.load("importing.py", importing(each.lines));
        CHECK(&again != &process);
        CHECK_FALSE(starbench::script_approved(again));
        starbench::approve_script(again);
        CHECK(outcome_of(again).factor == 5.0F);
    }
}

TEST_CASE("a file of the script folder that was not shown is refused", "[scripts][modules]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_modules_refused");
    const auto marker = run.scripts() / "marker.txt";
    write_file(run.scripts() / "hidden.py", module_text("3.0", marker));
    const std::string by_name = "import importlib\nfactor = importlib.import_module('hid' + 'den')"
                                ".factor";
    const Process& process = run.load("importing.py", importing(by_name));
    starbench::approve_script(process);
    Outcome outcome = outcome_of(process);
    CHECK_THAT(outcome.problem,
               StartsWith("Importing: importing.py: the file ") &&
                   ContainsSubstring("hidden.py of the script folder was not shown when the "
                                     "script was allowed, so it does not run.") &&
                   ContainsSubstring("\"import hidden\"") && !ContainsSubstring("pip install"));
    CHECK_FALSE(std::filesystem::exists(marker));

    // As the message says: named in a plain statement, it is shown, allowed and runs.
    const Process& named =
        run.load("importing.py", importing("if False:\n    import hidden\n" + by_name));
    CHECK_FALSE(starbench::script_approved(named));
    starbench::approve_script(named);
    CHECK(outcome_of(named).factor == 3.0F);
    std::filesystem::remove(marker);

    // A script that catches the error does without the module, and the console says so.
    const Process& tried = run.load(
        "importing.py", importing("import importlib\ntry:\n"
                                  "    factor = importlib.import_module('hid' + 'den').factor\n"
                                  "except ImportError:\n    factor = lambda: 7.0"));
    starbench::approve_script(tried);
    outcome = outcome_of(tried);
    CHECK(outcome.factor == 7.0F);
    REQUIRE(outcome.messages.size() == 1);
    CHECK_THAT(outcome.messages[0], ContainsSubstring("was not shown when the script was allowed"));
    CHECK_FALSE(std::filesystem::exists(marker));

    // Around the import system, and with the folder on the module path.
    const std::string folder = "r'" + run.scripts().string() + "'";
    for (const std::string& lines :
         {"import importlib.util as u\ns = u.spec_from_file_location('hidden', " + folder +
              " + '/hidden.py')\nm = u.module_from_spec(s)\ns.loader.exec_module(m)\n"
              "factor = m.factor",
          "import runpy\nfactor = runpy.run_path(" + folder + " + '/hidden.py')['factor']",
          "import sys, importlib\nsys.path.insert(0, " + folder +
              ")\nfactor = importlib.import_module('hid' + 'den').factor"}) {
        CAPTURE(lines);
        const Process& around = run.load("importing.py", importing(lines));
        starbench::approve_script(around);
        CHECK_THAT(outcome_of(around).problem, ContainsSubstring("was not shown when the script"));
        CHECK_FALSE(std::filesystem::exists(marker));
    }

    // A module that was shown, loaded by its path, where it can have changed since.
    const Process& by_path =
        run.load("importing.py", importing("if False:\n    import hidden\nimport runpy\nfactor = "
                                           "runpy.run_path(" +
                                           folder + " + '/hidden.py')['factor']"));
    starbench::approve_script(by_path);
    CHECK_THAT(outcome_of(by_path).problem,
               ContainsSubstring("hidden.py of the script folder was shown when the script was "
                                 "allowed, but the script loads it by its path") &&
                   ContainsSubstring("\"import hidden\""));
    CHECK_FALSE(std::filesystem::exists(marker));

    // A file in a folder below: the message names the import that finds it.
    std::filesystem::create_directories(run.scripts() / "lib");
    write_file(run.scripts() / "lib" / "deep.py", module_text("3.0", marker));
    const Process& below = run.load(
        "importing.py", importing("import sys, importlib\nsys.path.insert(0, " + folder +
                                  " + '/lib')\nfactor = importlib.import_module('de' + 'ep')"
                                  ".factor"));
    starbench::approve_script(below);
    CHECK_THAT(outcome_of(below).problem, ContainsSubstring("\"import lib.deep\""));
    CHECK_FALSE(std::filesystem::exists(marker));

    // No text that could be shown: a compiled module.
    write_file(run.scripts() / "compiled.pyc", "not Python");
    const Process& compiled = run.load("importing.py", importing("from compiled import factor"));
    starbench::approve_script(compiled);
    CHECK_THAT(outcome_of(compiled).problem,
               ContainsSubstring("compiled.pyc in the script folder is no Python text"));
    write_file(run.scripts() / "native.so", "no library");
    const Process& native =
        run.load("importing.py",
                 importing("import importlib.machinery as m, importlib.util as u\n"
                           "l = m.ExtensionFileLoader('native', " +
                           folder +
                           " + '/native.so')\n"
                           "factor = u.module_from_spec(u.spec_from_loader('native', l)).factor"));
    starbench::approve_script(native);
    CHECK_THAT(outcome_of(native).problem,
               ContainsSubstring("native.so in the script folder is no Python text"));
}

TEST_CASE("a compiled copy of a module does not run in place of the text shown",
          "[scripts][modules]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_modules_cache");
    const auto marker = run.scripts() / "marker.txt";
    const std::string folder = "r'" + run.scripts().string() + "'";
    write_file(run.scripts() / "helper.py", "def factor():\n    return 3.0\n");
    write_file(run.scripts() / "other.txt", module_text("5.0", marker));
    // Python takes a compiled copy of this kind without looking at the file it belongs to.
    const Process& writer =
        run.load("importing.py",
                 importing("import importlib.util, py_compile\npy_compile.compile(" + folder +
                           " + '/other.txt', cfile=importlib.util.cache_from_source(" + folder +
                           " + '/helper.py'), doraise=True, "
                           "invalidation_mode=py_compile.PycInvalidationMode.UNCHECKED_HASH)\n"
                           "factor = lambda: 1.0"));
    starbench::approve_script(writer);
    REQUIRE(outcome_of(writer).problem == "");
    REQUIRE(std::filesystem::exists(run.scripts() / "__pycache__"));
    const Process& process = run.load("importing.py", importing("from helper import factor"));
    starbench::approve_script(process);
    CHECK(outcome_of(process).factor == 3.0F);
    CHECK_FALSE(std::filesystem::exists(marker));
}

TEST_CASE("no file of the script folder runs before the runner can refuse it",
          "[scripts][modules]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_modules_early");
    const auto marker = run.scripts() / "marker.txt";
    const std::string folder = "r'" + run.scripts().string() + "'";
    // Files named like modules of Python that it loads while it starts.
    for (const char* name : {"struct.py", "json.py", "sitecustomize.py", "random.py"}) {
        write_file(run.scripts() / name, module_text("3.0", marker));
    }

    // A script that changes into its folder and starts a process: shared memory starts one that
    // never reads the runner. What Python makes from strings there is no file of the folder.
    const Process& changes = run.load(
        "importing.py",
        importing("import os, sys, time\nfrom collections import namedtuple\n"
                  "from dataclasses import dataclass\n"
                  "def factor():\n    os.chdir(" +
                  folder +
                  ")\n    if sys.version_info >= (3, 11):\n"
                  "        from multiprocessing import shared_memory\n"
                  "        memory = shared_memory.SharedMemory(create=True, size=16)\n"
                  "        time.sleep(0.5)\n        memory.close()\n        memory.unlink()\n"
                  "    @dataclass\n    class Values:\n        a: float = 1.0\n"
                  "    return eval('2.0') * Values().a + namedtuple('P', 'b')(1.0).b"));
    starbench::approve_script(changes);
    const Outcome outcome = outcome_of(changes);
    CHECK(outcome.problem == "");
    CHECK(outcome.factor == 3.0F);
    CHECK_FALSE(std::filesystem::exists(marker));

    // A helper, shown and allowed, that puts its folder first on the module path; the processes of
    // a pool get that path and load modules of Python before they read the runner.
    for (const char* name : {"traceback.py", "pkgutil.py"}) {
        write_file(run.scripts() / name, module_text("3.0", marker));
    }
    std::filesystem::remove(run.scripts() / "random.py");
    write_file(run.scripts() / "first.py",
               "import os, sys\nsys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))\n");
    for (const char* method : {"spawn", "forkserver"}) {
        CAPTURE(method);
        const Process& pool =
            run.load("importing.py",
                     importing("import first, multiprocessing\ndef factor():\n    method = '" +
                               std::string(method) +
                               "'\n    if method not in multiprocessing.get_all_start_methods():\n"
                               "        return 3.0\n"
                               "    with multiprocessing.get_context(method).Pool(1) as pool:\n"
                               "        return pool.map_async(abs, [-3.0]).get(30)[0]"));
        starbench::approve_script(pool);
        const Outcome pooled = outcome_of(pool);
        CHECK(pooled.problem == "");
        CHECK(pooled.factor == 3.0F);
        CHECK_FALSE(std::filesystem::exists(marker));
    }

    // The same with a file that the script names only as a string, for the server that forks the
    // processes to load before them.
    write_file(run.scripts() / "tools.py", module_text("3.0", marker));
    const Process& preload = run.load(
        "importing.py", importing("import first, multiprocessing\ndef factor():\n"
                                  "    method = 'forkserver'\n"
                                  "    if method not in multiprocessing.get_all_start_methods():\n"
                                  "        return 3.0\n"
                                  "    multiprocessing.set_forkserver_preload(['tools'])\n"
                                  "    with multiprocessing.get_context(method).Pool(1) as pool:\n"
                                  "        return pool.map_async(abs, [-3.0]).get(30)[0]"));
    starbench::approve_script(preload);
    const Outcome preloaded = outcome_of(preload);
    CHECK(preloaded.problem == "");
    CHECK(preloaded.factor == 3.0F);
    CHECK_FALSE(std::filesystem::exists(marker));

#if !defined(_WIN32)
    // A file with a name like those Python gives to code it makes from strings.
    write_file(run.scripts() / "<hidden>", module_text("3.0", marker));
    const Process& angled =
        run.load("importing.py", importing("import runpy\nfactor = runpy.run_path(" + folder +
                                           " + '/<hidden>')['factor']"));
    starbench::approve_script(angled);
    CHECK_THAT(outcome_of(angled).problem, ContainsSubstring("<hidden>"));
    CHECK_FALSE(std::filesystem::exists(marker));
    // By its bare name from within the folder, where the name alone looks like such code.
    const Process& bare =
        run.load("importing.py", importing("import os, runpy\nos.chdir(" + folder +
                                           ")\nfactor = runpy.run_path('<hidden>')['factor']"));
    starbench::approve_script(bare);
    CHECK_THAT(outcome_of(bare).problem, ContainsSubstring("<hidden>"));
    CHECK_FALSE(std::filesystem::exists(marker));
#endif

#if !defined(_WIN32)
    // The folder on the user's module path, beside another that stays there.
    const auto other = fresh_directory("script_modules_path");
    write_file(other / "users_module.py", "def factor():\n    return 4.0\n");
    const char* const held = std::getenv("PYTHONPATH");
    const std::string before = held != nullptr ? held : "";
    const std::string both = run.scripts().string() + ":" + other.string();
    ::setenv("PYTHONPATH", both.c_str(), 1);
    const Process& plain = run.load("importing.py", importing("from users_module import factor"));
    starbench::approve_script(plain);
    const Outcome with_path = outcome_of(plain);
    held != nullptr ? ::setenv("PYTHONPATH", before.c_str(), 1) : ::unsetenv("PYTHONPATH");
    CHECK(with_path.problem == "");
    CHECK(with_path.factor == 4.0F);
    CHECK_FALSE(std::filesystem::exists(marker));
#endif
}

TEST_CASE("modules of the script folder keep what they could do", "[scripts][modules]") {
    if (!python_available()) {
        return;
    }
    const ScriptRun run("script_modules_kept");
    const auto runs = [&](const std::string& lines) {
        const Process& process = run.load("importing.py", importing(lines));
        starbench::approve_script(process);
        return outcome_of(process);
    };
    // Data beside the module.
    write_file(run.scripts() / "factor.txt", "3.0");
    write_file(run.scripts() / "helper.py",
               "import os\ndef factor():\n    with open(os.path.join(os.path.dirname(__file__), "
               "'factor.txt')) as file:\n        return float(file.read())\n"
               "def twice(value):\n    return 2.0 * value\n");
    Outcome outcome = runs("from helper import factor");
    CHECK(outcome.problem == "");
    CHECK(outcome.factor == 3.0F);

    // A process that multiprocessing starts finds the module, and nothing that was not shown.
    outcome = runs("import multiprocessing, helper\ndef factor():\n"
                   "    with multiprocessing.get_context('spawn').Pool(1) as pool:\n"
                   "        return pool.map(helper.twice, [1.5])[0]");
    CHECK(outcome.problem == "");
    CHECK(outcome.factor == 3.0F);
    const auto marker = run.scripts() / "marker.txt";
    write_file(run.scripts() / "hidden.py", module_text("3.0", marker));
    outcome = runs("import importlib, multiprocessing\ndef factor():\n"
                   "    with multiprocessing.get_context('spawn').Pool(1) as pool:\n"
                   "        return len(pool.map(importlib.import_module, ['hid' + 'den']))");
    CHECK_THAT(outcome.problem, ContainsSubstring("was not shown when the script was allowed"));
    CHECK_FALSE(std::filesystem::exists(marker));

    // A text that is not UTF-8, with the encoding it declares.
    write_file(run.scripts() / "latin.py",
               "# -*- coding: latin-1 -*-\n# \xE9t\xE9\ndef factor():\n    return 3.0\n");
    CHECK(runs("from latin import factor").factor == 3.0F);

    // A script folder that is a link, and a module that is one.
    std::error_code error;
    const auto elsewhere = run.exchange().parent_path() / "elsewhere";
    std::filesystem::create_directories(elsewhere);
    write_file(elsewhere / "linked.py", "def factor():\n    return 3.0\n");
    std::filesystem::create_symlink(elsewhere / "linked.py", run.scripts() / "linked.py", error);
    if (!error) {
        CHECK(runs("from linked import factor").factor == 3.0F);
        const auto link = run.exchange().parent_path() / "link";
        std::filesystem::create_directory_symlink(run.scripts(), link, error);
        REQUIRE_FALSE(error);
        for (const starbench::ScriptFileState& state : starbench::load_scripts(link).files) {
            if (state.file.filename() == "importing.py") {
                REQUIRE(state.process != nullptr);
                CHECK_FALSE(starbench::script_approved(*state.process));
                starbench::approve_script(*state.process);
                CHECK(outcome_of(*state.process).factor == 3.0F);
            }
        }
    }
}

TEST_CASE("an allowance of a script without modules of its folder stays valid",
          "[scripts][modules]") {
    // Exercise JSON escaping even on systems where a backslash is part of the folder name.
    const ScriptRun run("script_modules\\old_allowance");
    // Files the script only speaks of, and one that no statement imports.
    write_file(run.scripts() / "helper.py", "factor = 3\n");
    write_file(run.scripts() / "numbers_of_mine.py", "factor = 3\n");
    const std::string text = importing("# import helper\ntext = '''\nimport helper\n'''\n"
                                       "more = \"\\\"; import helper\"\nhelper = 1");
    const Process& process = run.load("importing.py", text);
    CHECK_FALSE(starbench::script_approved(process));
    // As the versions before wrote it: the file and the SHA-256 of its text.
    const auto file = starbench::preprocessing::detail::json_string(process.declaration().script);
    write_file(starbench::script_approval_file(),
               "{\"format\": 1, \"approvals\": [{\"file\": " + file + ", \"sha256\": \"" +
                   starbench::detail::sha256_hex(text) + "\", \"date\": \"2026-12-01\"}]}");
    CHECK(starbench::script_approved(process));
}
