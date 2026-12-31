// SPDX-License-Identifier: GPL-3.0-or-later

// The generated blocks of the documentation (docs/declaration_blocks.h) on declarations made up
// here. That the pages hold the blocks of the real ones is checked by docs.parameters.

#include "docs/declaration_blocks.h"

#include <catch2/catch_test_macros.hpp>

#include <starbench/frame_commands.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <algorithm>
#include <clocale>
#include <cstddef>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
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
    declaration.identifier = "made_up";
    declaration.parameters.push_back(std::move(only));
    return parameters_block(declaration, PageOf::process);
}

/// Adds a switch, or with options a choice, that is used under the condition.
void add(ProcessDeclaration& declaration, const std::string& identifier,
         const std::vector<std::string>& options = {},
         std::optional<ParameterCondition> used_when = std::nullopt) {
    ParameterKind kind = BooleanParameter{};
    if (!options.empty()) {
        ChoiceParameter choice;
        for (const std::string& option : options) {
            choice.options.push_back({.identifier = option, .label = option, .help = ""});
        }
        choice.default_value = options.front();
        kind = choice;
    }
    declaration.parameters.push_back(parameter(identifier, identifier, "", std::move(kind)));
    declaration.parameters.back().used_when = std::move(used_when);
}

/// Used when of a parameter added to the declaration under the condition.
std::string used_when(ProcessDeclaration declaration, ParameterCondition condition) {
    add(declaration, "last", {}, std::move(condition));
    return used_when_text(declaration, declaration.parameters.back());
}

/// Reads the text of Used when again and says whether it holds for the values: tests such as
/// "`a` is `x`, `y` or `z`" joined by ", and " or ", or ", joins within a join in brackets.
class UsedWhen {
public:
    UsedWhen(std::string_view text, const std::map<std::string, std::string>& values)
        : text_(text), values_(values) {}

    bool holds() {
        const bool result = join();
        REQUIRE(text_.empty());
        return result;
    }

private:
    bool skip(std::string_view words) {
        if (!text_.starts_with(words)) {
            return false;
        }
        text_.remove_prefix(words.size());
        return true;
    }

    std::string code() {
        REQUIRE(skip("`"));
        const std::size_t end = text_.find('`');
        REQUIRE(end != std::string_view::npos);
        const std::string value(text_.substr(0, end));
        text_.remove_prefix(end + 1);
        return value;
    }

    bool part() {
        if (skip("(")) {
            const bool result = join();
            REQUIRE(skip(")"));
            return result;
        }
        const std::string& value = values_.at(code());
        REQUIRE(skip(" is "));
        bool result = value == code();
        while (text_.starts_with(", `") || text_.starts_with(" or `")) {
            REQUIRE((skip(", ") || skip(" or ")));
            result = (value == code()) || result;
        }
        return result;
    }

    bool join() {
        bool result = part();
        const bool all = text_.starts_with(", and ");
        while (skip(all ? ", and " : ", or ")) {
            const bool next = part();
            result = all ? result && next : result || next;
        }
        return result;
    }

    std::string_view text_;
    const std::map<std::string, std::string>& values_;
};

/// The identifiers of the parameters the condition asks for, and those these ask for.
void collect_governing(const ProcessDeclaration& declaration, const ParameterCondition& condition,
                       std::vector<std::string>& found) {
    if (std::find(found.begin(), found.end(), condition.parameter) == found.end()) {
        found.push_back(condition.parameter);
        const ParameterDeclaration* governing = declaration.find_parameter(condition.parameter);
        REQUIRE(governing != nullptr);
        if (governing->used_when) {
            collect_governing(declaration, *governing->used_when, found);
        }
    }
    for (const auto* conditions : {&condition.all, &condition.any}) {
        for (const ParameterCondition& each : *conditions) {
            collect_governing(declaration, each, found);
        }
    }
}

std::vector<std::string> values_of(const ParameterDeclaration& parameter) {
    if (parameter.type() == ParameterType::boolean) {
        return {"false", "true"};
    }
    const auto& choice = std::get<ChoiceParameter>(parameter.kind);
    std::vector<std::string> values;
    // A condition can also depend on a list populated at run time, such as filter curves.
    for (const ChoiceOption& option : choice_options(choice)) {
        values.push_back(option.identifier);
    }
    REQUIRE_FALSE(values.empty());
    return values;
}

const std::string head = "| Parameter | Identifier | Type and values | Default | Meaning |\n"
                         "|---|---|---|---|---|\n";

} // namespace

TEST_CASE("documentation blocks: a declaration without parameters", "[documentation]") {
    CHECK(parameters_block(ProcessDeclaration{}, PageOf::process) ==
          "This process has no parameters.\n");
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
          head + "| Curve | `curve` | one of a list that the program puts together when it runs; "
                 "`starbench-cli describe made_up` prints it | `ideal` | Which. |\n");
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
          head + "| Kept | `kept` | text of at most 1000 bytes that the program fills in; the "
                 "window has no field for it | empty | What. |\n");
    TextParameter formula;
    formula.examples = {"a | b", "v"};
    CHECK(table_of(parameter("formula", "Formula", "What.", formula)) ==
          head + "| Formula | `formula` | text of at most 1000 bytes | empty | What.<br>Examples: "
                 "`a \\| b`; `v` |\n");
    formula.examples.emplace_back("two\nlines");
    CHECK(table_of(parameter("formula", "Formula", "What.", formula)) ==
          head + "| Formula | `formula` | text of at most 1000 bytes | empty | What. |\n");
}

TEST_CASE("documentation blocks: an option that other parameters stand for", "[documentation]") {
    ProcessDeclaration declaration;
    add(declaration, "camera", {"not_known", "mono"});
    std::get<ChoiceParameter>(declaration.parameters.back().kind).implied_by = {
        ImpliedOption{.option = "mono", .by = {"red", "elsewhere", "blue"}}};
    declaration.parameters.back().help = "Which.";
    add(declaration, "red");
    add(declaration, "blue");
    CHECK(parameters_block(declaration, PageOf::process)
              .find("| Which. Set to `mono` by giving `red` or `blue`, unless given.<br>"
                    "`not_known` (") != std::string::npos);
    // As the engine has it: a value given for one of them, but not one for the choice itself.
    ParameterSet set(declaration);
    set.set("blue", false);
    CHECK(set.choice("camera") == "mono");
    set.set("camera", std::string("not_known"));
    set.set("red", true);
    CHECK(set.choice("camera") == "not_known");
}

TEST_CASE("documentation blocks: the table of a frame command says what it holds for",
          "[documentation]") {
    ProcessDeclaration declaration;
    declaration.identifier = "stacking";
    add(declaration, "on");
    const std::string table = parameters_block(declaration, PageOf::process);
    const std::string block = parameters_block(declaration, PageOf::frame_command);
    CHECK(block.starts_with("`starbench-cli preprocess --set stacking.<identifier>=<value>` "));
    CHECK(block.ends_with(".\n\n" + table));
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
    CHECK(parameters_block(declaration, PageOf::process) ==
          "| Parameter | Identifier | Section | Type and values | Default | Used when | Meaning |\n"
          "|---|---|---|---|---|---|---|\n"
          "| On | `on` | | `true` or `false` | `false` | | Whether. |\n"
          "| Fine | `fine` | Fine tuning | `true` or `false` | `false` | `on` is `true` | More. |\n"
          "| Size | `size` | Shape | `true` or `false` | `false` | | Of it. |\n");
}

TEST_CASE("documentation blocks: conditions of several tests", "[documentation]") {
    ProcessDeclaration declaration;
    add(declaration, "a", {"w", "x", "y", "z"});
    add(declaration, "b");
    add(declaration, "c");
    add(declaration, "d");
    CHECK(used_when(declaration, {.parameter = "a", .options = {"x", "y", "z"}}) ==
          "`a` is `x`, `y` or `z`");
    const ParameterCondition c_off{.parameter = "c", .when_on = false};
    CHECK(used_when(declaration, c_off) == "`c` is `false`");
    const ParameterCondition b_or_not_c{.parameter = "b", .any = {c_off}};
    CHECK(used_when(declaration, b_or_not_c) == "`b` is `true`, or `c` is `false`");
    CHECK(used_when(declaration, {.parameter = "d", .when_on = false, .all = {b_or_not_c}}) ==
          "`d` is `false`, and (`b` is `true`, or `c` is `false`)");
    CHECK(used_when(declaration, {.parameter = "d", .all = {c_off}, .any = {{.parameter = "b"}}}) ==
          "(`d` is `true`, or `b` is `true`), and `c` is `false`");
    CHECK_THROWS_AS(used_when(declaration, {.parameter = "nowhere"}), std::invalid_argument);
}

TEST_CASE("documentation blocks: conditions of the parameters a condition names",
          "[documentation]") {
    ProcessDeclaration declaration;
    add(declaration, "camera", {"not_known", "colour", "mono"});
    const ParameterCondition mono{.parameter = "camera", .options = {"mono"}};
    const ParameterCondition known{.parameter = "camera", .options = {"colour", "mono"}};
    add(declaration, "filters", {"curves", "bands"}, mono);
    add(declaration, "glass", {}, known);
    add(declaration, "wide", {}, ParameterCondition{.parameter = "glass"});
    add(declaration, "other");
    const ParameterCondition curves{.parameter = "filters", .options = {"curves"}};
    const ParameterCondition wide{.parameter = "wide"};
    const ParameterCondition other{.parameter = "other"};
    const std::string chain = "`filters` is `curves`, and `camera` is `mono`";

    // A chain of two and one of three.
    CHECK(used_when(declaration, curves) == chain);
    CHECK(used_when(declaration, wide) ==
          "`wide` is `true`, and `glass` is `true`, and `camera` is `colour` or `mono`");
    // Through any: the outer condition belongs to its own part, and stands once where every part
    // has it.
    CHECK(used_when(declaration, {.parameter = "other", .any = {curves}}) ==
          "`other` is `true`, or (" + chain + ")");
    CHECK(used_when(declaration, {.parameter = "filters",
                                  .options = {"curves"},
                                  .any = {{.parameter = "filters", .options = {"bands"}}}}) ==
          "`camera` is `mono`, and (`filters` is `curves`, or `filters` is `bands`)");
    // "automatic, or off by hand": that it is not automatic goes without saying in the second part.
    add(declaration, "by_hand", {}, ParameterCondition{.parameter = "other", .when_on = false});
    CHECK(used_when(declaration, {.parameter = "other", .any = {{.parameter = "by_hand"}}}) ==
          "`other` is `true`, or `by_hand` is `true`");
    // A declaration that repeats the outer condition, as it is or narrower.
    CHECK(used_when(declaration,
                    {.parameter = "filters", .options = {"curves"}, .all = {mono}}) == chain);
    CHECK(used_when(declaration, {.parameter = "glass", .all = {mono}}) ==
          "`glass` is `true`, and `camera` is `mono`");
    CHECK(used_when(declaration, {.parameter = "camera",
                                  .options = {"mono"},
                                  .all = {{.parameter = "other", .any = {curves}}}}) ==
          "`camera` is `mono`, and (`other` is `true`, or `filters` is `curves`)");
}

TEST_CASE("documentation blocks: Used when holds exactly where the engine uses the parameter",
          "[documentation]") {
    std::vector<const ProcessDeclaration*> declarations;
    for (const Process* process : all_processes()) {
        declarations.push_back(&process->source_declaration());
    }
    for (const ProcessDeclaration* declaration : frame_command_declarations()) {
        declarations.push_back(declaration);
    }
    std::size_t rows = 0;
    std::size_t combinations = 0;
    for (const ProcessDeclaration* declaration : declarations) {
        for (const ParameterDeclaration& parameter : declaration->parameters) {
            const std::string text = used_when_text(*declaration, parameter);
            CAPTURE(declaration->identifier, parameter.identifier, text);
            REQUIRE(text.empty() == !parameter.used_when);
            if (!parameter.used_when) {
                continue;
            }
            ++rows;
            std::vector<std::string> names;
            collect_governing(*declaration, *parameter.used_when, names);
            std::vector<std::vector<std::string>> choices;
            for (const std::string& name : names) {
                choices.push_back(values_of(*declaration->find_parameter(name)));
            }
            // Every combination of the values, counted up like the digits of a number.
            std::vector<std::size_t> digits(names.size(), 0);
            ParameterSet set(*declaration);
            for (bool more = true; more;) {
                std::map<std::string, std::string> values;
                for (std::size_t i = 0; i < names.size(); ++i) {
                    values[names[i]] = choices[i][digits[i]];
                    set.set_from_text(names[i], choices[i][digits[i]]);
                }
                ++combinations;
                if (UsedWhen(text, values).holds() != parameter_used(parameter, set)) {
                    CAPTURE(values);
                    FAIL_CHECK("the text and the engine differ");
                    break;
                }
                more = false;
                for (std::size_t i = 0; i < digits.size() && !more; ++i) {
                    more = ++digits[i] < choices[i].size();
                    digits[i] = more ? digits[i] : 0;
                }
            }
        }
    }
    CHECK(rows > 0);
    SUCCEED(declarations.size() << " declarations, " << rows << " rows with a condition, "
                                << combinations << " combinations of values");
}

TEST_CASE("documentation blocks: the paths on a GPU device", "[documentation]") {
    ProcessDeclaration declaration;
    CHECK(gpu_block(declaration) == "The process runs on the CPU only.\n");

    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    const std::string equal = gpu_block(declaration);
    CHECK(equal.find("reference path for a GPU device") != std::string::npos);
    CHECK(equal.find("bit for bit; every NaN counts as equal") != std::string::npos);
    CHECK(equal.find("fast") == std::string::npos);

    declaration.gpu = GpuImplementation{.tolerance = 5e-7};
    CHECK(gpu_block(declaration).find("by at most 5E-07 in every finite") != std::string::npos);

    declaration.fast_gpu = FastGpuImplementation{.tolerance = 0.001};
    const std::string both = gpu_block(declaration);
    CHECK(both.find("by at most 5E-07 in every finite") != std::string::npos);
    CHECK(both.find("by at most 0.001 in every finite sample. Input") != std::string::npos);
    // Which path a program takes when is not for the block to say.
    declaration.fast_gpu->may_be_kept = true;
    CHECK(gpu_block(declaration) == both);

    declaration.gpu.reset();
    declaration.fast_gpu = FastGpuImplementation{.tolerance = 0.001, .outlier_fraction = 0.02};
    const std::string fast = gpu_block(declaration);
    CHECK(fast.starts_with("The reference result is computed on the CPU only.\n\nThe process has "
                           "a fast variant"));
    CHECK(fast.find("a fraction of 0.02 of the samples") != std::string::npos);
}

TEST_CASE("documentation blocks: the settings that act otherwise in Preprocessing",
          "[documentation]") {
    const std::vector<preprocessing::SettingInRun> settings{
        {"overwrite", "no effect; the run decides (`--existing`)", "a warning"},
        {"output", "says which stacks are written", ""}};
    CHECK(preprocessing_block(settings).ends_with(
        "| Identifier | In Preprocessing |\n|---|---|\n"
        "| `overwrite` | no effect; the run decides (`--existing`) |\n"
        "| `output` | says which stacks are written |\n"));
    // The list of each process names parameters of its declaration, in their order.
    for (const preprocessing::ProcessId process : preprocessing::all_process_ids()) {
        const ProcessDeclaration& declaration = preprocessing::process_declaration(process);
        const ParameterDeclaration* last = nullptr;
        for (const preprocessing::SettingInRun& setting : preprocessing::settings_in_run(process)) {
            INFO(declaration.identifier << " " << setting.parameter);
            const ParameterDeclaration* found =
                declaration.find_parameter(std::string(setting.parameter));
            REQUIRE(found != nullptr);
            CHECK((last == nullptr || last < found));
            last = found;
        }
    }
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
