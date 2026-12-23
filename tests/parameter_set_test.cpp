// SPDX-License-Identifier: GPL-3.0-or-later

// Parameter sets: defaults, typed access, type and range checks, text conversion.

#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <clocale>
#include <cmath>
#include <cstdint>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::Equals;
using starbench::ParameterError;
using starbench::ParameterSet;
using starbench::ParameterType;
using starbench::ParameterValue;
using starbench::ProcessDeclaration;

namespace {

/// A declaration with one parameter of every type.
ProcessDeclaration test_declaration() {
    using namespace starbench;
    ProcessDeclaration declaration;
    declaration.identifier = "test_process";
    declaration.label = "Test";
    declaration.summary = "Exercises parameter sets.";
    declaration.description = "Not a real process.";
    declaration.parameters = {
        ParameterDeclaration{.identifier = "protect_stars",
                             .label = "Protect stars",
                             .help = "Help.",
                             .kind = BooleanParameter{.default_value = true},
                             .advanced = false},
        ParameterDeclaration{.identifier = "iterations",
                             .label = "Iterations",
                             .help = "Help.",
                             .kind = IntegerParameter{.default_value = 3,
                                                      .minimum = 1,
                                                      .maximum = 10,
                                                      .step = 1,
                                                      .scale = ControlScale::linear,
                                                      .unit = ""},
                             .advanced = false},
        ParameterDeclaration{.identifier = "amount",
                             .label = "Amount",
                             .help = "Help.",
                             .kind = RealParameter{.default_value = 0.5,
                                                   .minimum = -1.0,
                                                   .maximum = 2.0,
                                                   .step = 0.01,
                                                   .scale = ControlScale::linear,
                                                   .unit = "",
                                                   .decimals = 2},
                             .advanced = false},
        ParameterDeclaration{.identifier = "tiny",
                             .label = "Tiny",
                             .help = "Help.",
                             .kind = RealParameter{.default_value = 1e-7,
                                                   .minimum = 1e-12,
                                                   .maximum = 1.0,
                                                   .step = 1e-9,
                                                   .scale = ControlScale::logarithmic,
                                                   .unit = "",
                                                   .decimals = 10},
                             .advanced = true},
        ParameterDeclaration{
            .identifier = "method",
            .label = "Method",
            .help = "Help.",
            .kind = ChoiceParameter{.options = {{"fast", "Fast", "Help."},
                                                {"careful", "Careful", "Help."},
                                                {"very_careful", "Very careful", "Help."}},
                                    .default_value = "careful"},
            .advanced = true},
    };
    return declaration;
}

const ProcessDeclaration& declaration() {
    static const ProcessDeclaration instance = test_declaration();
    return instance;
}

/// Runs f and returns the ParameterError it throws; fails the test if it throws nothing.
template <typename F> ParameterError parameter_error(F&& f) {
    try {
        std::forward<F>(f)();
    } catch (const ParameterError& error) {
        return error;
    }
    FAIL("no ParameterError was thrown");
    return ParameterError("no error");
}

/// Sets the global C++ and C locale to one that writes numbers with a decimal comma, and restores
/// the previous locale at the end of the scope.
class CommaLocale {
  public:
    CommaLocale() {
        for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8",
                                 "German_Germany.1252", "de-DE"}) {
            try {
                previous_ = std::locale::global(std::locale(name));
                active_ = true;
                return;
            } catch (const std::runtime_error&) {
                // Not installed; try the next one.
            }
        }
    }
    CommaLocale(const CommaLocale&) = delete;
    CommaLocale& operator=(const CommaLocale&) = delete;
    ~CommaLocale() {
        if (active_) {
            std::locale::global(previous_);
            std::setlocale(LC_ALL, "C");
        }
    }
    [[nodiscard]] bool active() const { return active_; }

  private:
    std::locale previous_;
    bool active_ = false;
};

} // namespace

TEST_CASE("a new parameter set holds the defaults", "[parameters]") {
    const ParameterSet set(declaration());
    CHECK(&set.declaration() == &declaration());
    REQUIRE(set.values().size() == 5);
    CHECK(set.boolean("protect_stars") == true);
    CHECK(set.integer("iterations") == 3);
    CHECK(set.real("amount") == 0.5);
    CHECK(set.real("tiny") == 1e-7);
    CHECK(set.choice("method") == "careful");
    CHECK(set.value("amount") == ParameterValue(0.5));
    CHECK(set.values()[1] == ParameterValue(std::int64_t{3}));

    CHECK(declaration().parameters[0].type() == ParameterType::boolean);
    CHECK(declaration().parameters[1].type() == ParameterType::integer);
    CHECK(declaration().parameters[2].type() == ParameterType::real);
    CHECK(declaration().parameters[4].type() == ParameterType::choice);
    CHECK(starbench::parameter_type_name(ParameterType::real) == "real");
    CHECK(declaration().find_parameter("amount") == &declaration().parameters[2]);
    CHECK(declaration().find_parameter("nothing") == nullptr);
}

TEST_CASE("values are set and read by identifier", "[parameters]") {
    ParameterSet set(declaration());
    set.set("protect_stars", false);
    set.set("iterations", std::int64_t{10});
    set.set("amount", -1.0);
    set.set("method", std::string("very_careful"));
    CHECK(set.boolean("protect_stars") == false);
    CHECK(set.integer("iterations") == 10);
    CHECK(set.real("amount") == -1.0);
    CHECK(set.choice("method") == "very_careful");
    set.set("amount", 2.0); // the range is inclusive
    CHECK(set.real("amount") == 2.0);
}

TEST_CASE("unknown parameter identifiers are rejected", "[parameters]") {
    ParameterSet set(declaration());
    const auto error = parameter_error([&] { set.set("strength", 1.0); });
    CHECK(error.parameter() == "strength");
    CHECK_THAT(error.what(), ContainsSubstring("strength"));
    CHECK_THAT(error.what(), ContainsSubstring("test_process"));
    CHECK_THAT(error.problem(),
               ContainsSubstring("protect_stars, iterations, amount, tiny, method"));
    CHECK_THROWS_AS(set.value("strength"), ParameterError);
    CHECK_THROWS_AS(set.real("Amount"), ParameterError);
    CHECK_THROWS_AS(set.set_from_text("strength", "1"), ParameterError);
    CHECK_THROWS_AS(set.to_text("strength"), ParameterError);
    CHECK_THROWS_AS(set.real(""), ParameterError);
}

TEST_CASE("values of the wrong type are rejected", "[parameters]") {
    ParameterSet set(declaration());
    const ParameterSet defaults(declaration());

    const auto error = parameter_error([&] { set.set("iterations", 2.0); });
    CHECK(error.parameter() == "iterations");
    CHECK_THAT(error.what(),
               Equals("iterations: expects a value of type integer, got one of type real"));
    CHECK_THROWS_AS(set.set("amount", std::int64_t{1}), ParameterError);
    CHECK_THROWS_AS(set.set("amount", true), ParameterError);
    CHECK_THROWS_AS(set.set("protect_stars", std::string("yes")), ParameterError);
    CHECK_THROWS_AS(set.set("method", 1.0), ParameterError);
    CHECK(set == defaults);

    CHECK_THROWS_AS(set.boolean("amount"), ParameterError);
    CHECK_THROWS_AS(set.integer("amount"), ParameterError);
    CHECK_THROWS_AS(set.choice("amount"), ParameterError);
    CHECK_THROWS_AS(set.real("method"), ParameterError);
    CHECK_THAT(parameter_error([&] { static_cast<void>(set.real("iterations")); }).what(),
               ContainsSubstring("integer, not real"));
}

TEST_CASE("values outside the range are rejected, not clamped", "[parameters]") {
    ParameterSet set(declaration());
    const ParameterSet defaults(declaration());

    auto error = parameter_error([&] { set.set("amount", 2.5); });
    CHECK(error.parameter() == "amount");
    CHECK(error.problem() == "2.5 is outside the allowed range -1 to 2");
    CHECK_THAT(error.what(), Equals("amount: 2.5 is outside the allowed range -1 to 2"));

    error = parameter_error([&] { set.set("iterations", std::int64_t{0}); });
    CHECK(error.problem() == "0 is outside the allowed range 1 to 10");
    CHECK_THROWS_AS(set.set("iterations", std::int64_t{11}), ParameterError);
    CHECK_THROWS_AS(set.set("amount", std::nextafter(2.0, 3.0)), ParameterError);
    CHECK_THROWS_AS(set.set("amount", std::numeric_limits<double>::quiet_NaN()), ParameterError);
    CHECK_THROWS_AS(set.set("amount", std::numeric_limits<double>::infinity()), ParameterError);
    CHECK_THROWS_AS(set.set("tiny", 0.0), ParameterError);

    error = parameter_error([&] { set.set("method", std::string("sloppy")); });
    CHECK(error.problem() == "'sloppy' is not one of the options fast, careful, very_careful");

    CHECK(set == defaults);
}

TEST_CASE("values are read from text and written as text", "[parameters]") {
    ParameterSet set(declaration());

    SECTION("booleans") {
        for (const auto* text : {"false", "FALSE", "no", "off", "0"}) {
            set.set("protect_stars", true);
            set.set_from_text("protect_stars", text);
            CHECK(set.boolean("protect_stars") == false);
        }
        for (const auto* text : {"true", "True", "yes", "on", "1"}) {
            set.set("protect_stars", false);
            set.set_from_text("protect_stars", text);
            CHECK(set.boolean("protect_stars") == true);
        }
        CHECK(set.to_text("protect_stars") == "true");
        CHECK_THROWS_AS(set.set_from_text("protect_stars", "maybe"), ParameterError);
        CHECK_THROWS_AS(set.set_from_text("protect_stars", ""), ParameterError);
    }

    SECTION("integers") {
        set.set_from_text("iterations", "7");
        CHECK(set.integer("iterations") == 7);
        set.set_from_text("iterations", "+2");
        CHECK(set.integer("iterations") == 2);
        CHECK(set.to_text("iterations") == "2");
        for (const auto* text : {"", "2.0", "1e1", " 3", "3 ", "three", "0x3"}) {
            CAPTURE(text);
            CHECK_THROWS_AS(set.set_from_text("iterations", text), ParameterError);
        }
        CHECK_THROWS_AS(set.set_from_text("iterations", "11"), ParameterError);
        CHECK_THROWS_AS(set.set_from_text("iterations", "99999999999999999999999"), ParameterError);
        CHECK(set.integer("iterations") == 2);
    }

    SECTION("reals") {
        set.set_from_text("amount", "0.25");
        CHECK(set.real("amount") == 0.25);
        set.set_from_text("amount", "-1");
        CHECK(set.real("amount") == -1.0);
        set.set_from_text("amount", "1.5e0");
        CHECK(set.real("amount") == 1.5);
        set.set_from_text("amount", ".5");
        CHECK(set.real("amount") == 0.5);
        CHECK(set.to_text("amount") == "0.5");
        for (const auto* text : {"", "0,5", "nan", "inf", "1e", "--1", "0.5x", " 0.5", "0x1p-1"}) {
            CAPTURE(text);
            CHECK_THROWS_AS(set.set_from_text("amount", text), ParameterError);
        }
        const auto error = parameter_error([&] { set.set_from_text("amount", "0,5"); });
        CHECK_THAT(error.problem(), ContainsSubstring("'0,5' is not a number"));
        CHECK_THROWS_AS(set.set_from_text("amount", "3"), ParameterError);
        CHECK(set.real("amount") == 0.5);
    }

    SECTION("choices") {
        set.set_from_text("method", "fast");
        CHECK(set.choice("method") == "fast");
        CHECK(set.to_text("method") == "fast");
        CHECK_THROWS_AS(set.set_from_text("method", "Fast"), ParameterError);
        CHECK_THROWS_AS(set.set_from_text("method", ""), ParameterError);
    }
}

TEST_CASE("real values survive the text round trip exactly", "[parameters]") {
    ParameterSet set(declaration());
    ParameterSet copy(declaration());

    const auto round_trip = [&](std::string_view identifier, double value) {
        CAPTURE(identifier, value);
        set.set(identifier, value);
        const std::string text = set.to_text(identifier);
        CAPTURE(text);
        copy.set_from_text(identifier, text);
        CHECK(copy.real(identifier) == value);
        return text;
    };

    CHECK(round_trip("amount", 0.1) == "0.1");
    CHECK(round_trip("amount", 0.5) == "0.5");
    CHECK(round_trip("amount", 1.0) == "1");
    CHECK(round_trip("amount", -0.75) == "-0.75");
    round_trip("amount", 0.1 + 0.2); // 0.30000000000000004
    round_trip("amount", 1.0 / 3.0);
    round_trip("amount", std::nextafter(1.0, 0.0));
    round_trip("tiny", 1e-7);
    round_trip("tiny", 1e-12);
    round_trip("tiny", 3.0e-9 / 7.0);
    CHECK(set.to_text("tiny") != "");
}

TEST_CASE("text conversion does not depend on the locale", "[parameters]") {
    const CommaLocale locale;
    if (!locale.active()) {
        SKIP("no locale with a decimal comma is installed");
    }
    // The test means something only if a stream with the global locale writes a decimal comma.
    std::ostringstream stream;
    stream << 0.5;
    if (stream.str() != "0,5") {
        SKIP("the installed locale does not write a decimal comma");
    }

    ParameterSet set(declaration());
    set.set_from_text("amount", "0.25");
    CHECK(set.real("amount") == 0.25);
    CHECK(set.to_text("amount") == "0.25");
    CHECK_THROWS_AS(set.set_from_text("amount", "0,25"), ParameterError);
    set.set("amount", 0.1);
    CHECK(set.to_text("amount") == "0.1");
    set.set("tiny", 1e-7);
    const std::string text = set.to_text("tiny");
    ParameterSet copy(declaration());
    copy.set_from_text("tiny", text);
    CHECK(copy.real("tiny") == 1e-7);
    set.set("iterations", std::int64_t{10});
    CHECK(set.to_text("iterations") == "10");
    const auto error = parameter_error([&] { set.set("amount", 2.5); });
    CHECK(error.problem() == "2.5 is outside the allowed range -1 to 2");
}

TEST_CASE("parameter sets compare by process and values", "[parameters]") {
    ParameterSet a(declaration());
    ParameterSet b(declaration());
    CHECK(a == b);
    b.set("amount", 0.75);
    CHECK_FALSE(a == b);
    a.set("amount", 0.75);
    CHECK(a == b);
    b.set("method", std::string("fast"));
    CHECK(a != b);

    const ParameterSet copy = a;
    CHECK(copy == a);

    ProcessDeclaration renamed = test_declaration();
    renamed.identifier = "other_process";
    CHECK_FALSE(ParameterSet(renamed) == ParameterSet(declaration()));
    // A copy of the declaration with the same identifier gives equal sets.
    const ProcessDeclaration same = test_declaration();
    CHECK(ParameterSet(same) == ParameterSet(declaration()));
}

TEST_CASE("parameter errors carry the parameter and the problem", "[parameters]") {
    const ParameterError single("amount", "too large");
    CHECK(single.parameter() == "amount");
    CHECK(single.problem() == "too large");
    CHECK_THAT(single.what(), Equals("amount: too large"));

    const ParameterError combined("The black point must be below the white point.");
    CHECK(combined.parameter().empty());
    CHECK_THAT(combined.what(), Equals("The black point must be below the white point."));

    const starbench::ProcessError& base = single;
    CHECK_THAT(base.what(), Equals("amount: too large"));
}

namespace {

/// A declaration with a point list, a text and a choice.
ProcessDeclaration list_declaration() {
    using namespace starbench;
    ProcessDeclaration declaration;
    declaration.identifier = "list_process";
    declaration.label = "Lists";
    declaration.summary = "Exercises point lists and texts.";
    declaration.description = "Not a real process.";
    declaration.parameters = {
        ParameterDeclaration{.identifier = "points",
                             .label = "Points",
                             .help = "Help.",
                             .kind = PointListParameter{.default_value = {{0.0, 0.0}, {1.0, 1.0}},
                                                        .minimum_count = 2,
                                                        .maximum_count = 4,
                                                        .x_minimum = 0.0,
                                                        .x_maximum = 1.0,
                                                        .y_minimum = -1.0,
                                                        .y_maximum = 2.0,
                                                        .decimals = 3,
                                                        .examples = {{{0.0, 0.5}, {1.0, 0.5}}}},
                             .advanced = false},
        ParameterDeclaration{
            .identifier = "formula",
            .label = "Formula",
            .help = "Help.",
            .kind =
                TextParameter{.default_value = "v", .maximum_length = 12, .examples = {"v * 2"}},
            .advanced = false},
        ParameterDeclaration{
            .identifier = "mode",
            .label = "Mode",
            .help = "Help.",
            .kind = ChoiceParameter{.options = {{"a", "A", "Help."}, {"b", "B", "Help."}},
                                    .default_value = "a"},
            .advanced = false},
    };
    return declaration;
}

const ProcessDeclaration& lists() {
    static const ProcessDeclaration instance = list_declaration();
    return instance;
}

} // namespace

TEST_CASE("point lists and texts have their own types", "[parameters]") {
    const auto& parameters = lists().parameters;
    CHECK(parameters[0].type() == ParameterType::point_list);
    CHECK(parameters[1].type() == ParameterType::text);
    CHECK(parameters[2].type() == ParameterType::choice);
    CHECK(std::string_view(starbench::parameter_type_name(ParameterType::point_list)) ==
          "point_list");
    CHECK(std::string_view(starbench::parameter_type_name(ParameterType::text)) == "text");

    const ParameterSet set(lists());
    CHECK(set.points("points") == starbench::PointList{{0.0, 0.0}, {1.0, 1.0}});
    CHECK(set.text("formula") == "v");
    CHECK(set.choice("mode") == "a");
    // Texts and choices both hold strings, but are read only as what they are declared as.
    CHECK_THAT(parameter_error([&] { static_cast<void>(set.choice("formula")); }).what(),
               Equals("formula: the parameter is of type text, not choice"));
    CHECK_THAT(parameter_error([&] { static_cast<void>(set.text("mode")); }).what(),
               Equals("mode: the parameter is of type choice, not text"));
    CHECK_THROWS_AS(set.points("formula"), ParameterError);
    CHECK_THROWS_AS(set.real("points"), ParameterError);
}

TEST_CASE("point lists are checked as a whole", "[parameters]") {
    using starbench::PointList;
    ParameterSet set(lists());
    const ParameterSet defaults(lists());

    set.set("points", PointList{{0.0, -1.0}, {0.25, 2.0}, {0.5, 0.0}, {1.0, 1.5}});
    CHECK(set.points("points").size() == 4);
    set = defaults;

    const auto problem = [&](const PointList& points) {
        return parameter_error([&] { set.set("points", points); }).problem();
    };
    CHECK(problem({{0.5, 0.5}}) == "the list has 1 point; it needs at least 2 points");
    CHECK(problem(PointList()) == "the list has 0 points; it needs at least 2 points");
    CHECK(problem({{0.0, 0.0}, {0.1, 0.0}, {0.2, 0.0}, {0.3, 0.0}, {0.4, 0.0}}) ==
          "the list has 5 points; at most 4 points are allowed");
    CHECK(problem({{0.0, 0.0}, {1.5, 0.0}}) ==
          "point 2: x = 1.5 is outside the allowed range 0 to 1");
    CHECK(problem({{0.0, -1.25}, {1.0, 0.0}}) ==
          "point 1: y = -1.25 is outside the allowed range -1 to 2");
    CHECK(problem({{0.0, 0.0}, {std::numeric_limits<double>::quiet_NaN(), 0.0}}) ==
          "point 2: x must be a finite number, between 0 and 1");
    CHECK(problem({{0.0, std::numeric_limits<double>::infinity()}, {1.0, 0.0}}) ==
          "point 1: y must be a finite number, between -1 and 2");
    CHECK(problem({{0.0, 0.0}, {0.5, 0.0}, {0.5, 1.0}}) ==
          "point 3 (x = 0.5) must lie to the right of point 2 (x = 0.5): x must increase from "
          "point to point");
    CHECK(problem({{0.75, 0.0}, {0.25, 1.0}}) ==
          "point 2 (x = 0.25) must lie to the right of point 1 (x = 0.75): x must increase from "
          "point to point");
    CHECK_THAT(parameter_error([&] { set.set("points", 0.5); }).what(),
               Equals("points: expects a value of type point_list, got one of type real"));
    CHECK_THROWS_AS(set.set("points", std::string("0,0; 1,1")), ParameterError);
    CHECK(set == defaults);
}

TEST_CASE("point lists are read from text and written as text", "[parameters]") {
    using starbench::PointList;
    ParameterSet set(lists());

    set.set_from_text("points", "0,0.5; 0.25,1.5;1,-1");
    CHECK(set.points("points") == PointList{{0.0, 0.5}, {0.25, 1.5}, {1.0, -1.0}});
    CHECK(set.to_text("points") == "0,0.5; 0.25,1.5; 1,-1");
    // Spaces and tabs around the numbers are allowed.
    set.set_from_text("points", "  0 , 0 ;\t1,\t1 ");
    CHECK(set.points("points") == PointList{{0.0, 0.0}, {1.0, 1.0}});
    // Reals survive the round trip exactly.
    const PointList awkward{{0.1, 1.0 / 3.0}, {0.7000000000000001, std::nextafter(2.0, 0.0)}};
    set.set("points", awkward);
    const std::string text = set.to_text("points");
    set.set_from_text("points", "0,0; 1,1");
    set.set_from_text("points", text);
    CHECK(set.points("points") == awkward);
    CHECK(starbench::parameter_value_text(ParameterValue(awkward)) == text);

    const auto problem = [&](std::string_view input) {
        CAPTURE(input);
        return parameter_error([&] { set.set_from_text("points", input); }).problem();
    };
    const std::string form = "; write each point as x,y with '.' as the decimal separator and "
                             "put ';' between the points, such as 0,0; 0.5,0.6; 1,1";
    CHECK(problem("0,0; 0.5") == "point 2 ('0.5') is not of the form x,y" + form);
    CHECK(problem("0,0,1; 1,1") == "point 1 ('0,0,1') is not of the form x,y" + form);
    CHECK(problem("0,0; 0,5,1") == "point 2 ('0,5,1') is not of the form x,y" + form);
    CHECK(problem("0,0; 1,1;") == "point 3 ('') is not of the form x,y" + form);
    CHECK(problem("0,0; a,1") == "point 2 ('a,1') is not two numbers" + form);
    CHECK(problem("0,0; 1,nan") == "point 2 ('1,nan') is not two numbers" + form);
    CHECK(problem("0;0 1;1") == "point 1 ('0') is not of the form x,y" + form);
    CHECK(problem("") == "the list has 0 points; it needs at least 2 points");
    CHECK(problem("0,0; 2,1") == "point 2: x = 2 is outside the allowed range 0 to 1");
    CHECK(set.points("points") == awkward);
}

TEST_CASE("point lists do not depend on the locale", "[parameters]") {
    const CommaLocale locale;
    if (!locale.active()) {
        SKIP("no locale with a decimal comma is installed");
    }
    std::ostringstream stream;
    stream << 0.5;
    if (stream.str() != "0,5") {
        SKIP("the installed locale does not write a decimal comma");
    }
    ParameterSet set(lists());
    set.set_from_text("points", "0.5,0.25; 0.75,1.5");
    CHECK(set.points("points") == starbench::PointList{{0.5, 0.25}, {0.75, 1.5}});
    CHECK(set.to_text("points") == "0.5,0.25; 0.75,1.5");
}

TEST_CASE("texts are checked for length and characters", "[parameters]") {
    ParameterSet set(lists());
    const ParameterSet defaults(lists());

    set.set("formula", std::string("max(v, 0.5)"));
    CHECK(set.text("formula") == "max(v, 0.5)");
    CHECK(set.to_text("formula") == "max(v, 0.5)");
    // Text is taken as it is: spaces, tabs and line breaks stay.
    set.set_from_text("formula", " v\t*\n2\r ");
    CHECK(set.text("formula") == " v\t*\n2\r ");
    CHECK(set.to_text("formula") == " v\t*\n2\r ");
    set.set_from_text("formula", "");
    CHECK(set.text("formula").empty());
    // Two-byte and four-byte characters, 12 bytes in all.
    const std::string utf8 = "\xC3\xA9\xC3\xA9 \xF0\x9F\x8C\x8C v2";
    REQUIRE(utf8.size() == 12);
    set.set("formula", utf8);
    CHECK(set.text("formula") == utf8);

    set = defaults;
    const auto problem = [&](const std::string& text) {
        return parameter_error([&] { set.set("formula", text); }).problem();
    };
    CHECK(problem("v + v + v + v") == "the text is too long: 13 bytes, at most 12 are allowed");
    CHECK(problem(std::string("v\0", 2)) ==
          "the text holds a control character (code 0) at character 2; only tabs and line "
          "breaks are allowed");
    CHECK(problem("\xC3\xA9v\x7F") ==
          "the text holds a control character (code 127) at character 3; only tabs and line "
          "breaks are allowed");
    CHECK(problem("v\x1B") ==
          "the text holds a control character (code 27) at character 2; only tabs and line "
          "breaks are allowed");
    // Invalid UTF-8: a lone continuation byte, a cut sequence, an overlong form, a surrogate, a
    // code point above U+10FFFF, a byte that never occurs.
    for (const std::string& bad :
         {std::string("v\x80"), std::string("v\xC3"), std::string("\xC0\xAF"),
          std::string("\xED\xA0\x80"), std::string("\xF4\x90\x80\x80"), std::string("\xFF")}) {
        CAPTURE(bad);
        CHECK_THAT(problem(bad), ContainsSubstring("the text is not valid UTF-8 at character"));
    }
    CHECK(problem("v\x80") == "the text is not valid UTF-8 at character 2");
    CHECK_THAT(parameter_error([&] { set.set("formula", 1.0); }).what(),
               Equals("formula: expects a value of type text, got one of type real"));
    CHECK_THROWS_AS(set.set("formula", starbench::PointList{{0.0, 0.0}}), ParameterError);
    CHECK_THROWS_AS(set.set_from_text("formula", "v\x01"), ParameterError);
    CHECK(set == defaults);
}

TEST_CASE("former options of a choice are read as what they stand for now", "[parameters]") {
    using namespace starbench;
    // An earlier version had a choice "glow" of off, soft and hard; this one has a check box
    // "glow" and the choice "glow_kind" of soft and hard, which reads "off" as the check box off.
    ProcessDeclaration declaration;
    declaration.identifier = "test_process";
    declaration.label = "Test";
    declaration.summary = "Exercises former options.";
    declaration.description = "Not a real process.";
    declaration.parameters = {
        ParameterDeclaration{.identifier = "glow",
                             .label = "Glow",
                             .help = "Help.",
                             .kind = BooleanParameter{.default_value = true},
                             .advanced = false},
        ParameterDeclaration{
            .identifier = "glow_kind",
            .label = "Glow kind",
            .help = "Help.",
            .kind =
                ChoiceParameter{.options = {{"soft", "Soft", "Help."}, {"hard", "Hard", "Help."}},
                                .default_value = "soft",
                                .former_options = {FormerChoiceOption{
                                    .identifier = "off",
                                    .read_as = "soft",
                                    .also_sets = {{"glow", ParameterValue(false)}}}}},
            .advanced = false},
        ParameterDeclaration{
            .identifier = "broken",
            .label = "Broken",
            .help = "Help.",
            .kind = ChoiceParameter{.options = {{"one", "One", "Help."}},
                                    .default_value = "one",
                                    .former_options = {FormerChoiceOption{
                                        .identifier = "zero",
                                        .read_as = "one",
                                        .also_sets = {{"glow", ParameterValue(0.5)}}}}},
            .advanced = false},
    };

    ParameterSet set(declaration);
    set.set("glow_kind", std::string("hard"));
    set.set("glow_kind", std::string("off"));
    CHECK_FALSE(set.boolean("glow"));
    CHECK(set.choice("glow_kind") == "soft");
    CHECK(set.to_text("glow_kind") == "soft");

    ParameterSet from_text(declaration);
    from_text.set_from_text("glow_kind", "off");
    CHECK(from_text == set);
    // A later value wins; a current option sets nothing else.
    from_text.set_from_text("glow", "true");
    from_text.set_from_text("glow_kind", "hard");
    CHECK(from_text.boolean("glow"));

    // A former option that names an invalid value leaves the set as it was.
    const ParameterSet before = set;
    CHECK_THROWS_AS(set.set("broken", std::string("zero")), ParameterError);
    CHECK(set == before);
    // Unknown values are still refused, and the message lists only the current options.
    CHECK_THAT(parameter_error([&] { set.set("glow_kind", std::string("medium")); }).what(),
               ContainsSubstring("is not one of the options"));
    CHECK_THAT(parameter_error([&] { set.set("glow_kind", std::string("medium")); }).what(),
               !ContainsSubstring("off"));
}

TEST_CASE("an option that also sets an invalid value leaves the set as it was", "[parameters]") {
    using namespace starbench;
    ProcessDeclaration declaration;
    declaration.identifier = "test_process";
    declaration.label = "Test";
    declaration.summary = "Exercises options that set other parameters.";
    declaration.description = "Not a real process.";
    declaration.parameters = {
        ParameterDeclaration{.identifier = "glow",
                             .label = "Glow",
                             .help = "Help.",
                             .kind = BooleanParameter{.default_value = true},
                             .advanced = false},
        ParameterDeclaration{
            .identifier = "style",
            .label = "Style",
            .help = "Help.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = "plain", .label = "Plain", .help = "Help."},
                                {.identifier = "dull",
                                 .label = "Dull",
                                 .help = "Help.",
                                 .also_sets = {{"glow", ParameterValue(false)}}},
                                {.identifier = "broken",
                                 .label = "Broken",
                                 .help = "Help.",
                                 .also_sets = {{"glow", ParameterValue(0.5)}}},
                                {.identifier = "unknown",
                                 .label = "Unknown",
                                 .help = "Help.",
                                 .also_sets = {{"shine", ParameterValue(true)}}}},
                    .default_value = "plain"},
            .advanced = false},
        ParameterDeclaration{
            .identifier = "mode",
            .label = "Mode",
            .help = "Help.",
            .kind =
                ChoiceParameter{
                    .options = {{"automatic", "Automatic", "Help."}, {"styled", "Styled", "Help."}},
                    .default_value = "automatic",
                    .implied_by = {ImpliedOption{.option = "styled", .by = {"style"}}}},
            .advanced = false},
    };

    for (const char* option : {"broken", "unknown"}) {
        CAPTURE(option);
        ParameterSet set(declaration);
        const ParameterSet before = set;
        CHECK_THROWS_AS(set.set("style", std::string(option)), ParameterError);
        CHECK(set == before);
        CHECK_THROWS_AS(set.set_from_text("style", option), ParameterError);
        CHECK(set == before);
        // The refused option was not given either: what it implies stays off.
        CHECK(set.choice("mode") == "automatic");
    }

    ParameterSet set(declaration);
    set.set("style", std::string("dull"));
    CHECK_FALSE(set.boolean("glow"));
    CHECK(set.choice("mode") == "styled");
}

TEST_CASE("a condition of booleans and choices, combined with all and any", "[parameters]") {
    using namespace starbench;
    // The parameters of a deconvolution with a mode that pins everything and a mode without
    // stars, in which the diameter of the blur is given by hand.
    const auto boolean = [](const char* identifier, bool value,
                            std::optional<ParameterCondition> condition = std::nullopt) {
        return ParameterDeclaration{.identifier = identifier,
                                    .label = identifier,
                                    .help = "Help.",
                                    .kind = BooleanParameter{.default_value = value},
                                    .used_when = std::move(condition)};
    };
    const auto real = [](const char* identifier, ParameterCondition condition) {
        return ParameterDeclaration{.identifier = identifier,
                                    .label = identifier,
                                    .help = "Help.",
                                    .kind = RealParameter{.default_value = 0.0,
                                                          .minimum = 0.0,
                                                          .maximum = 8.0,
                                                          .step = 0.1,
                                                          .scale = ControlScale::linear,
                                                          .unit = "",
                                                          .decimals = 1},
                                    .used_when = std::move(condition)};
    };
    const ParameterCondition free{.parameter = "pinned", .when_on = false};
    ParameterCondition with_stars = free;
    with_stars.all = {ParameterCondition{.parameter = "no_stars", .when_on = false}};
    ParameterCondition diameter = free;
    diameter.all = {ParameterCondition{
        .parameter = "no_stars",
        .when_on = true,
        .any = {ParameterCondition{.parameter = "automatic", .when_on = false}}}};
    ProcessDeclaration declaration;
    declaration.identifier = "condition_test";
    declaration.parameters = {
        boolean("pinned", false),
        boolean("no_stars", false, free),
        boolean("automatic", true, with_stars),
        real("stars", with_stars),
        real("diameter", diameter),
        ParameterDeclaration{
            .identifier = "kind",
            .label = "Kind",
            .help = "Help.",
            .kind = ChoiceParameter{.options = {{"a", "A", "Help."}, {"b", "B", "Help."}},
                                    .default_value = "a"},
            .used_when = free},
        real("of_b", ParameterCondition{.parameter = "kind", .options = {"b"}}),
    };
    // One digit per parameter: pinned, no_stars, automatic, stars, diameter, kind, of_b.
    const auto used = [&](const ParameterSet& set) {
        std::string text;
        for (const ParameterDeclaration& parameter : declaration.parameters) {
            text += parameter_used(parameter, set) ? '1' : '0';
        }
        return text;
    };
    ParameterSet set(declaration);
    CHECK(used(set) == "1111010");
    set.set("automatic", false);
    CHECK(used(set) == "1111110");
    set.set("no_stars", true);
    CHECK(used(set) == "1100110");
    // The diameter in the mode without stars does not depend on the switch it does not use.
    set.set("automatic", true);
    CHECK(used(set) == "1100110");
    set.set("kind", std::string("b"));
    CHECK(used(set) == "1100111");
    // Pinned: nothing that depends on it, nor what depends on those.
    set.set("pinned", true);
    CHECK(used(set) == "1000000");
    CHECK(condition_met(free, ParameterSet(declaration)));
    CHECK_FALSE(condition_met(free, set));

    // A condition that names no parameter of the set.
    const ParameterDeclaration stray = real("stray", ParameterCondition{.parameter = "missing"});
    CHECK_THROWS_AS(parameter_used(stray, set), ParameterError);
}

TEST_CASE("a choice may accept a value it does not list", "[parameters]") {
    using namespace starbench;
    bool known = false;
    ChoiceParameter choice{
        .options = {},
        .default_value = "newest",
        .current_options =
            [&known] {
                std::vector<ChoiceOption> options{{"newest", "Newest", "Help."}};
                if (known) {
                    options.push_back({"v_2", "V 2", "Help."});
                }
                return options;
            },
        .unavailable_help = "Choose another.",
    };
    choice.unlisted_option = [&known](std::string_view identifier) -> std::optional<ChoiceOption> {
        if (known || !identifier.starts_with("v_")) {
            return std::nullopt;
        }
        return ChoiceOption{.identifier = std::string(identifier),
                            .label = "V",
                            .help = "Help.",
                            .offer = OptionOffer::hidden};
    };
    ProcessDeclaration declaration;
    declaration.identifier = "unlisted_test";
    declaration.parameters = {ParameterDeclaration{
        .identifier = "version", .label = "Version", .help = "Help.", .kind = choice}};
    ParameterSet set(declaration);
    // While the options are not known, any value of the form is kept.
    set.set_from_text("version", "v_7");
    CHECK(set.choice("version") == "v_7");
    CHECK_THROWS_AS(set.set_from_text("version", "other"), ParameterError);
    // Once they are, only the listed ones.
    known = true;
    set.set_from_text("version", "v_2");
    const std::string message =
        parameter_error([&] { set.set_from_text("version", "v_7"); }).what();
    CHECK_THAT(message, ContainsSubstring("newest, v_2"));
    CHECK_THAT(message, ContainsSubstring("Choose another."));
}
