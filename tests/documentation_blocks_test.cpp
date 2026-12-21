// SPDX-License-Identifier: GPL-3.0-or-later

// The generated blocks of the documentation (docs/declaration_blocks.h) on declarations made up
// here. That the pages hold the blocks of the real ones is checked by docs.parameters.

#include "docs/declaration_blocks.h"

#include <catch2/catch_test_macros.hpp>

#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <clocale>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace starbench;
using namespace starbench::docs;

namespace {

ParameterDeclaration parameter(std::string identifier, std::string label, std::string help,
                               ParameterKind kind) {
    ParameterDeclaration made;
    made.identifier = std::move(identifier);
    made.label = std::move(label);
    made.help = std::move(help);
    made.kind = std::move(kind);
    return made;
}

/// The table of a declaration with this parameter alone.
std::string table_of(ParameterDeclaration only) {
    ProcessDeclaration declaration;
    declaration.parameters.push_back(std::move(only));
    return parameters_block(declaration);
}

const std::string head = "| Parameter | Identifier | Type and values | Default | Meaning |\n"
                         "|---|---|---|---|---|\n";

} // namespace

TEST_CASE("documentation blocks: a declaration without parameters", "[documentation]") {
    CHECK(parameters_block(ProcessDeclaration{}) == "This process has no parameters.\n");
}

TEST_CASE("documentation blocks: text keeps its words and stays in its cell", "[documentation]") {
    CHECK(cell_text("a | b") == "a \\| b");
    CHECK(cell_text("one\r\ntwo\n\nthree") == "one<br>two<br><br>three");
    CHECK(cell_text("x < 1 & y > 2") == "x &lt; 1 &amp; y &gt; 2");
    CHECK(cell_text("*[$`~\\") == "\\*\\[\\$\\`\\~\\\\");
    CHECK(cell_text("master_dark, _x_") == "master_dark, \\_x\\_");
    CHECK(cell_text("5 µm › Größe") == "5 µm › Größe");
    CHECK(cell_code("a|b") == "`a\\|b`");
    CHECK(cell_code("0 1\n\n1 0") == "`0 1`<br><br>`1 0`");
    CHECK(cell_code("a`b") == "`` a`b ``");
    CHECK(table_of(parameter("p", "A | B", "First.\nSecond | third.", BooleanParameter{})) ==
          head + "| A \\| B | `p` | `true` or `false` | `false` | First.<br>Second \\| third. |\n");
}

TEST_CASE("documentation blocks: numbers with their range, unit and default", "[documentation]") {
    CHECK(table_of(parameter("radius", "Radius", "How far.",
                             RealParameter{.default_value = 1.5,
                                           .minimum = 0.3,
                                           .maximum = 50.0,
                                           .unit = "px"})) ==
          head + "| Radius | `radius` | real number from 0.3 to 50 px | `1.5` px | How far. |\n");
    // Where 0 switches a limit off, the values between 0 and the least positive one are refused.
    CHECK(table_of(parameter("limit", "Limit", "0 for none.",
                             RealParameter{.default_value = 0.0,
                                           .minimum = 0.0,
                                           .maximum = 100.0,
                                           .unit = "",
                                           .minimum_positive = 1.0})) ==
          head + "| Limit | `limit` | 0, or a real number from 1 to 100 | `0` | 0 for none. |\n");
    CHECK(table_of(parameter("count", "Count", "How many.",
                             IntegerParameter{
                                 .default_value = 3, .minimum = -1, .maximum = 9, .unit = ""})) ==
          head + "| Count | `count` | whole number from -1 to 9 | `3` | How many. |\n");
}

TEST_CASE("documentation blocks: the locale changes no number", "[documentation]") {
    const auto number = [] {
        return table_of(parameter(
            "p", "P", "H.",
            RealParameter{.default_value = 1234.5, .maximum = 5000000.0, .unit = ""}));
    };
    const std::string wanted = number();
    CHECK(wanted.find("`1234.5`") != std::string::npos);
    const std::string before = std::setlocale(LC_ALL, nullptr);
    for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "German"}) {
        if (std::setlocale(LC_ALL, name) != nullptr) {
            CHECK(number() == wanted);
        }
    }
    std::setlocale(LC_ALL, before.c_str());
}

TEST_CASE("documentation blocks: the options of a fixed list", "[documentation]") {
    ChoiceParameter choice;
    choice.default_value = "none";
    choice.options = {{.identifier = "none", .label = "None", .help = "Leaves it."},
                      {.identifier = "low",
                       .label = "Low",
                       .help = "A little.",
                       .also_sets = {{"limit", ParameterValue(0.5)}, {"name", ParameterValue("")}}},
                      {.identifier = "old",
                       .label = "Old",
                       .help = "Kept for settings stored before.",
                       .offer = OptionOffer::hidden}};
    CHECK(table_of(parameter("mode", "Mode", "Which.", choice)) ==
          head + "| Mode | `mode` | one of `none`, `low` | `none` | Which."
                 "<br>`none` (None): Leaves it."
                 "<br>`low` (Low): A little. Sets `limit` to `0.5`, `name` to empty unless given. "
                 "|\n");
}

TEST_CASE("documentation blocks: a list found at run time is not asked for", "[documentation]") {
    ChoiceParameter choice;
    choice.default_value = "ideal";
    bool asked = false;
    choice.current_options = [&asked] {
        asked = true;
        return std::vector<ChoiceOption>{{.identifier = "mine", .label = "Mine", .help = ""}};
    };
    CHECK(table_of(parameter("curve", "Curve", "Which.", choice)) ==
          head + "| Curve | `curve` | one of the choices the program finds when it runs; they "
                 "depend on what is installed | `ideal` | Which. |\n");
    CHECK_FALSE(asked);
}

TEST_CASE("documentation blocks: points and texts", "[documentation]") {
    PointListParameter points;
    points.default_value = {{0.0, 0.0}, {1.0, 1.0}};
    CHECK(table_of(parameter("points", "Points", "The curve.", points)) ==
          head + "| Points | `points` | 2 to 16 points `x,y`, x from 0 to 1 and increasing, y from "
                 "0 to 1 | `0,0; 1,1` | The curve. |\n");
    TextParameter text;
    text.maximum_length = 80;
    text.names_image = true;
    text.image_optional = true;
    CHECK(table_of(parameter("image_name", "Image", "Whose.", text)) ==
          head + "| Image | `image_name` | text of at most 80 bytes: the name of an image, or "
                 "empty for none | empty | Whose. |\n");
    TextParameter settled;
    settled.settled = true;
    CHECK(table_of(parameter("kept", "Kept", "What.", settled)) ==
          head + "| Kept | `kept` | text of at most 1000 bytes that the program writes, not the "
                 "user | empty | What. |\n");
}

TEST_CASE("documentation blocks: sections and conditions have a column where there are any",
          "[documentation]") {
    ProcessDeclaration declaration;
    declaration.parameters.push_back(parameter("on", "On", "Whether.", BooleanParameter{}));
    declaration.parameters.push_back(parameter("fine", "Fine", "More.", BooleanParameter{}));
    declaration.parameters.back().advanced = true;
    declaration.parameters.back().used_when = ParameterCondition{.parameter = "on"};
    declaration.parameters.push_back(parameter("size", "Size", "Of it.", BooleanParameter{}));
    declaration.parameters.back().group = "Shape";
    CHECK(parameters_block(declaration) ==
          "| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |\n"
          "|---|---|---|---|---|---|---|\n"
          "| On | `on` | | `true` or `false` | `false` | | Whether. |\n"
          "| Fine | `fine` | Fine tuning | `true` or `false` | `false` | `on` is `true` | More. |\n"
          "| Size | `size` | Shape | `true` or `false` | `false` | | Of it. |\n");
}

TEST_CASE("documentation blocks: conditions of several tests", "[documentation]") {
    const ParameterCondition a{.parameter = "a", .options = {"x", "y", "z"}};
    CHECK(condition_text(a) == "`a` is `x`, `y` or `z`");
    const ParameterCondition c_off{.parameter = "c", .when_on = false};
    CHECK(condition_text(c_off) == "`c` is `false`");
    const ParameterCondition b_or_not_c{.parameter = "b", .any = {c_off}};
    CHECK(condition_text(b_or_not_c) == "`b` is `true`, or `c` is `false`");
    CHECK(condition_text({.parameter = "a", .when_on = false, .all = {b_or_not_c}}) ==
          "`a` is `false`, and (`b` is `true`, or `c` is `false`)");
    CHECK(condition_text({.parameter = "a", .all = {c_off}, .any = {{.parameter = "b"}}}) ==
          "(`a` is `true`, or `b` is `true`), and `c` is `false`");
}

TEST_CASE("documentation blocks: the paths on a GPU device", "[documentation]") {
    ProcessDeclaration declaration;
    CHECK(gpu_block(declaration) == "The process runs on the CPU only.\n");

    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    const std::string equal = gpu_block(declaration);
    CHECK(equal.find("bit for bit; every NaN counts as equal") != std::string::npos);
    CHECK(equal.find("fast") == std::string::npos);

    declaration.gpu = GpuImplementation{.tolerance = 5e-7};
    CHECK(gpu_block(declaration).find("by at most 5E-07.") != std::string::npos);

    declaration.fast_gpu = FastGpuImplementation{.tolerance = 0.001, .may_be_kept = true};
    const std::string both = gpu_block(declaration);
    CHECK(both.find("by at most 5E-07.") != std::string::npos);
    CHECK(both.find("by at most 0.001. Input") != std::string::npos);
    CHECK(both.find("for the steps it keeps as well") != std::string::npos);

    declaration.gpu.reset();
    declaration.fast_gpu = FastGpuImplementation{.tolerance = 0.001, .outlier_fraction = 0.02};
    const std::string fast = gpu_block(declaration);
    CHECK(fast.find("The reference result is computed on the CPU only.\n\nThere is a fast") == 0);
    CHECK(fast.find("a fraction of 0.02 of the samples") != std::string::npos);
    CHECK(fast.find("not for the steps it keeps") != std::string::npos);
}

TEST_CASE("documentation blocks: only the text between the markers changes", "[documentation]") {
    const std::string page = "# Page\n\n<!-- BEGIN GENERATED GPU p -->\n<!-- END GENERATED GPU p "
                             "-->\n\nBelow.\n";
    const std::optional<std::string> filled = with_block(page, "GPU", "p", "Text.\n");
    REQUIRE(filled);
    CHECK(*filled == "# Page\n\n<!-- BEGIN GENERATED GPU p -->\n\nText.\n\n<!-- END GENERATED GPU "
                     "p -->\n\nBelow.\n");
    CHECK(with_block(*filled, "GPU", "p", "Text.\n") == filled);
    CHECK(with_block(*filled, "GPU", "p", "Other.\n")->find("Text.") == std::string::npos);

    CHECK_FALSE(with_block(page, "GPU", "q", ""));
    CHECK_FALSE(with_block(page, "PARAMETERS", "p", ""));
    CHECK_FALSE(with_block(page + page, "GPU", "p", ""));
    CHECK_FALSE(with_block("\n<!-- END GENERATED GPU p -->\n<!-- BEGIN GENERATED GPU p -->\n",
                           "GPU", "p", ""));
}
