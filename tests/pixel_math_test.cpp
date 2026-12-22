// SPDX-License-Identifier: GPL-3.0-or-later

// pixel_math and its expression language. Expected values are written out by hand or computed
// here with the C++ operators and functions the language documents; every mistake is checked with
// its message and position. The compiled form is checked against the node-by-node evaluation on
// generated expressions, and a fuzz test feeds thousands of generated, mutated and random texts to
// the parser and compiler, which must answer each with an expression or a mistake.

#include "process/float_result.h"
#include "processes/pixel_math_language.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sample_range.h>
#include <starbench/statistics.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <regex>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::Equals;
using Catch::Matchers::Message;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace language = starbench::detail::pixel_math;

namespace {

const Process& pixel_math() {
    const Process* process = starbench::find_process("pixel_math");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet expression(std::string_view text) {
    ParameterSet set = pixel_math().default_parameters();
    set.set("expression", std::string(text));
    return set;
}

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double infinite = std::numeric_limits<double>::infinity();

/// Same value, NaN equal to NaN.
bool same(double a, double b) {
    return (std::isnan(a) && std::isnan(b)) ||
           std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

bool same(float a, float b) {
    return (std::isnan(a) && std::isnan(b)) ||
           std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// A 7 x 5 colour image whose every pixel is (0.25, 0.5, 0.75).
Image flat_colour() {
    Image image(7, 5, 3);
    for (std::size_t y = 0; y < 5; ++y) {
        for (std::size_t x = 0; x < 7; ++x) {
            image.at(x, y, 0) = 0.25F;
            image.at(x, y, 1) = 0.5F;
            image.at(x, y, 2) = 0.75F;
        }
    }
    return image;
}

/// The samples of pixel (3, 2) of flat_colour after the expression.
std::array<float, 3> at_pixel(std::string_view text) {
    Image image = flat_colour();
    pixel_math().apply(image, expression(text));
    return {image.at(3, 2, 0), image.at(3, 2, 1), image.at(3, 2, 2)};
}

language::Expression parsed(std::string_view text) {
    auto result = language::Expression::parse(text);
    if (const auto* error = std::get_if<language::ExpressionError>(&result)) {
        FAIL("'" << text << "' does not parse: " << error->message);
    }
    return std::get<language::Expression>(std::move(result));
}

/// Runs a compiled program over samples whose inputs are given per sample, in the order of
/// language::Input, as pixel_math loads them.
std::vector<double> run_program(const language::Program& program,
                                const std::vector<std::array<double, 6>>& inputs) {
    const std::size_t count = inputs.size();
    if (program.constant()) {
        return std::vector<double>(count, program.constant_result());
    }
    const std::size_t stride = count + 3; // Not the length of the rows: the stride is honoured.
    std::vector<double> registers(std::max<std::size_t>(1, program.register_count()) * stride,
                                  not_a_number);
    for (const auto& entry : program.inputs()) {
        REQUIRE(entry.input != language::Input::image);
        for (std::size_t i = 0; i < count; ++i) {
            registers[entry.index * stride + i] = inputs[i][static_cast<std::size_t>(entry.input)];
        }
    }
    const double* result = program.run(registers.data(), stride, count);
    return {result, result + count};
}

struct Case {
    const char* text;
    double expected;
};

/// What a run of pixel_math said about the samples of its result outside 0 to 1.
struct RangeReport {
    std::vector<std::string> cautions;
    std::shared_ptr<const starbench::SampleRangeFindings> findings;
};

/// Applies the expression to the image with the given number of threads and returns what it
/// reported.
RangeReport range_report(Image& image, std::string_view text, unsigned threads = 0) {
    RangeReport report;
    ExecutionContext context;
    context.thread_limit = threads;
    context.cautions = [&](std::string_view caution) { report.cautions.emplace_back(caution); };
    context.findings = [&](const std::any& found) {
        using Findings = std::shared_ptr<const starbench::SampleRangeFindings>;
        if (const auto* findings = std::any_cast<Findings>(&found)) {
            CHECK(report.findings == nullptr);
            report.findings = *findings;
        }
    };
    pixel_math().apply(image, expression(text), context);
    return report;
}

} // namespace

TEST_CASE("pixel_math declares one expression", "[pixel_math]") {
    const auto& declaration = pixel_math().declaration();
    CHECK(declaration.identifier == "pixel_math");
    CHECK(declaration.label == "Pixel Math");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.keeps_linearity);
    REQUIRE(declaration.parameters.size() == 1);
    CHECK(declaration.parameters[0].identifier == "expression");
    const auto& kind = std::get<starbench::TextParameter>(declaration.parameters[0].kind);
    CHECK(kind.default_value == "v");
    CHECK(kind.maximum_length == language::maximum_length);
    for (const std::string& example : kind.examples) {
        CAPTURE(example);
        CHECK_FALSE(pixel_math().check(expression(example)).has_value());
    }
    ParameterSet set = pixel_math().default_parameters();
    CHECK_THROWS_AS(set.set("expression", std::string(language::maximum_length + 1, 'v')),
                    starbench::ParameterError);
}

TEST_CASE("pixel_math with v leaves every sample as it is", "[pixel_math]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        Image image = starbench::test::varied_image(613, 7, channels, 4);
        starbench::test::add_special_values(image, 4);
        image.at(0, 0, 0) = -0.0F;
        const Image original = image;
        pixel_math().apply(image, pixel_math().default_parameters());
        CHECK(starbench::test::identical(image, original));
    }
}

TEST_CASE("pixel_math computes expressions as documented", "[pixel_math]") {
    // In pixel (3, 2) of a 7 x 5 image, channel 0: v = r = 0.25, g = 0.5, b = 0.75.
    const std::vector<Case> cases{
        {"v", 0.25},
        {"0.3", 0.3},
        {".5 + 2.", 2.5},
        {"2.5E+1 + 1e-3 * 1000", 26.0},
        {" \t v\n*\r2 ", 0.5},
        {"1 + 2 * 3", 7.0},
        {"(1 + 2) * 3", 9.0},
        {"10 - 4 - 3", 3.0},
        {"8 / 2 / 2", 2.0},
        {"2 ^ 3 ^ 2", 512.0},
        {"-2 ^ 2", -4.0},
        {"2 ^ -1", 0.5},
        {"-v", -0.25},
        {"--v", 0.25},
        {"+v", 0.25},
        {"2 * -v", -0.5},
        {"r + g + b", 1.5},
        {"x + 10 * y", 23.0},
        {"width * height", 35.0},
        {"pi", std::numbers::pi},
        {"abs(-3)", 3.0},
        {"sqrt(16)", 4.0},
        {"exp(1)", std::exp(1.0)},
        {"log(10)", std::log(10.0)},
        {"log10(1000)", 3.0},
        {"floor(-1.5)", -2.0},
        {"ceil(-1.5)", -1.0},
        {"round(2.5)", 3.0},
        {"round(-2.5)", -3.0},
        {"asinh(50 * v) / asinh(50)", std::asinh(12.5) / std::asinh(50.0)},
        {"pow(2, 10)", 1024.0},
        {"pow(g, 0.5)", std::pow(0.5, 0.5)},
        {"min(3, 1, 2)", 1.0},
        {"max(3, 1, 2, v)", 3.0},
        {"min(v, g)", 0.25},
        {"clamp(1.5, 0, 1)", 1.0},
        {"clamp(-1, 0, 1)", 0.0},
        {"clamp(v, 0.3, 1)", 0.3},
        {"mix(1, 3, 0.25)", 1.5},
        {"mix(v, b, 0.5)", 0.5},
        {"if(v > 0.2, 1, 2)", 1.0},
        {"if(0, 1, 2)", 2.0},
        {"if(-3, g, b)", 0.5},
        {"if(x == 3 and y == 2, 1, 0)", 1.0},
        {"1 < 2", 1.0},
        {"2 <= 2", 1.0},
        {"1 > 2", 0.0},
        {"2 >= 3", 0.0},
        {"2 == 2", 1.0},
        {"2 != 2", 0.0},
        {"1 + 2 < 4", 1.0},
        {"1 and 0", 0.0},
        {"1 or 0", 1.0},
        {"not 0", 1.0},
        {"not 2", 0.0},
        {"not v > 0.5", 1.0},
        {"0 or 1 and 0", 0.0},
        {"1 or 1 and 0", 1.0},
        {"not 1 or 1", 1.0},
        {"(1 < 2) < 3", 1.0},
        {"finite(v)", 1.0},
        {"finite(1 / 0)", 0.0},
        {"finite(0 / 0)", 0.0},
        {"1 / 0", infinite},
        {"-1 / 0", -infinite},
        {"1 / -0", -infinite},
        {"0 / 0", not_a_number},
        {"sqrt(-1)", not_a_number},
        {"log(0)", -infinite},
        {"log(-1)", not_a_number},
        {"pow(-8, 1 / 3)", not_a_number},
        {"1e308 * 10", infinite},
        {"1e39", infinite},
        {"-1e39", -infinite},
        {"1e-50", 0.0},
        {"0 / 0 < 1", not_a_number},
        {"min(0 / 0, 1)", not_a_number},
        {"max(1, 0 / 0)", not_a_number},
        {"clamp(0 / 0, 0, 1)", not_a_number},
        {"if(0 / 0, 1, 2)", not_a_number},
        {"if(1, 2, 0 / 0)", 2.0},
        {"not (0 / 0)", not_a_number},
        {"0 / 0 and 0", not_a_number},
        {"1 or 0 / 0", not_a_number},
        {"0 / 0 == 0 / 0", not_a_number},
        {"if(finite(0 / 0), 0 / 0, 0.125)", 0.125},
        {"by_channel(10, 20, 30)", 10.0},
        {"by_channel(v, 1 / 0, 0 / 0)", 0.25},
    };
    for (const Case& test : cases) {
        CAPTURE(test.text);
        const auto got = at_pixel(test.text);
        CHECK(same(got[0], starbench::detail::float_result(test.expected)));
    }
}

TEST_CASE("pixel_math computes each channel with its own v and by_channel value", "[pixel_math]") {
    CHECK(at_pixel("v") == std::array<float, 3>{0.25F, 0.5F, 0.75F});
    CHECK(at_pixel("by_channel(10, 20, 30)") == std::array<float, 3>{10.0F, 20.0F, 30.0F});
    CHECK(at_pixel("v * by_channel(2, 1, 0.5)") == std::array<float, 3>{0.5F, 0.5F, 0.375F});
    CHECK(at_pixel("r") == std::array<float, 3>{0.25F, 0.25F, 0.25F});
    CHECK(at_pixel("b - v") == std::array<float, 3>{0.5F, 0.25F, 0.0F});
    // Each channel takes its own value; values without a number stay in their channel.
    const auto chosen = at_pixel("by_channel(v, 0 / 0, sqrt(-1) + v)");
    CHECK(chosen[0] == 0.25F);
    CHECK(std::isnan(chosen[1]));
    CHECK(std::isnan(chosen[2]));

    // x and y over rows longer than the chunks the program runs on.
    Image wide(1300, 3, 1);
    pixel_math().apply(wide, expression("x + 10000 * y"));
    for (std::size_t y = 0; y < 3; ++y) {
        for (std::size_t x = 0; x < 1300; ++x) {
            REQUIRE(wide.at(x, y, 0) == static_cast<float>(x + 10000 * y));
        }
    }
}

TEST_CASE("pixel_math gives the statistics of the image before the change", "[pixel_math]") {
    // Mono, 6 x 1: 1, 2, 3, 4, 100 and a pixel without a value, which the statistics ignore.
    Image mono(6, 1, 1);
    const std::array<float, 6> values{1.0F, 2.0F, 3.0F, 4.0F, 100.0F, NAN};
    for (std::size_t x = 0; x < 6; ++x) {
        mono.at(x, 0, 0) = values[x];
    }
    const auto statistics = starbench::image_statistics(mono);
    const auto first = [&](std::string_view text) {
        Image image = mono;
        pixel_math().apply(image, expression(text));
        return image.at(0, 0, 0);
    };
    CHECK(first("median(v)") == 3.0F);
    CHECK(first("mean(v)") == 22.0F);
    CHECK(first("lowest(v)") == 1.0F);
    CHECK(first("highest(v)") == 100.0F);
    // |v - 3| is 2, 1, 0, 1, 97: the median is 1.
    CHECK(first("mad(v)") == 1.0F);
    CHECK(first("noise(v)") == static_cast<float>(1.4826));
    CHECK(first("stddev(v)") == static_cast<float>(statistics[0].standard_deviation));
    CHECK_THAT(first("stddev(v)"), WithinAbs(39.0128, 1e-3));
    // Every pixel uses the statistics from before: the last pixel too.
    Image image = mono;
    pixel_math().apply(image, expression("v / highest(v)"));
    CHECK(image.at(4, 0, 0) == 1.0F);
    CHECK(image.at(0, 0, 0) == 0.01F);
    CHECK(std::isnan(image.at(5, 0, 0)));

    // Colour: the statistics of v are those of the channel computed, of r, g, b those named.
    const auto colour = at_pixel("median(v) + 10 * median(b)");
    CHECK(colour == std::array<float, 3>{7.75F, 8.0F, 8.25F});
    CHECK(at_pixel("v - mean(v)") == std::array<float, 3>{0.0F, 0.0F, 0.0F});
}

TEST_CASE("pixel_math gives no value to a power with a missing number", "[pixel_math]") {
    using language::Operation;
    CHECK(std::isnan(language::apply_operation(Operation::power, not_a_number, 0.0, 0.0)));
    CHECK(std::isnan(language::apply_operation(Operation::power, 1.0, not_a_number, 0.0)));
    CHECK(language::apply_operation(Operation::power, 0.0, 0.0, 0.0) == 1.0);
    for (const char* text : {"v ^ 0", "1 ^ v", "pow(v, 0)", "pow(1, v)", "v ^ (v - v)"}) {
        CAPTURE(text);
        Image image(2, 1, 1);
        image.at(0, 0, 0) = std::numeric_limits<float>::quiet_NaN();
        image.at(1, 0, 0) = 0.25F;
        ParameterSet parameters = pixel_math().default_parameters();
        parameters.set("expression", std::string(text));
        pixel_math().apply(image, parameters);
        CHECK(std::isnan(image.at(0, 0, 0)));
        CHECK(image.at(1, 0, 0) == 1.0F);
    }
}

TEST_CASE("pixel_math reports mistakes with their position", "[pixel_math]") {
    struct Mistake {
        std::string text;
        std::string position;
        std::string message;
    };
    const std::string nested = std::string(101, '(') + "v" + std::string(101, ')');
    const std::vector<Mistake> mistakes{
        {"", "at the end", "the expression is empty; write v to leave the image as it is"},
        {"  ", "at character 1", "the expression is empty; write v to leave the image as it is"},
        {"v +", "at the end", "the expression ends where a value is expected"},
        {"(v", "at the end",
         "expected ')' to close the '(' at character 1, but found the end of the expression"},
        {"(v + 1 2)", "at character 8",
         "expected ')' to close the '(' at character 1, but found '2'"},
        {"v)", "at character 2", "this ')' has no matching '('"},
        {"v v", "at character 3",
         "expected an operator such as + or * before 'v', or the end of the expression"},
        {")", "at character 1", "expected a value (a number, a name or '('), but found ')'"},
        {"*v", "at character 1", "expected a value (a number, a name or '('), but found '*'"},
        {"v * , 1", "at character 5", "expected a value (a number, a name or '('), but found ','"},
        {"foo + 1", "at character 1",
         "'foo' is not a name of this language; use v for the sample of the channel, r, g and b "
         "for the colour channels, x, y, width, height or pi, a function such as sqrt(v), "
         "min(a, b) or median(v), or image(\"name\") for another image"},
        {"R", "at character 1", "names are written in lower case: write 'r' instead of 'R'"},
        {"v + Sqrt(v)", "at character 5",
         "names are written in lower case: write 'sqrt' instead of 'Sqrt'"},
        {"1 AND v", "at character 3",
         "expected an operator such as + or * before 'AND', or the end of the expression"},
        {"sqrt", "at the end",
         "'sqrt' is a function; write its arguments in parentheses after it, as in sqrt(v)"},
        {"sqrt + 1", "at character 6",
         "'sqrt' is a function; write its arguments in parentheses after it, as in sqrt(v)"},
        {"sqrt()", "at character 6", "'sqrt' needs 1 argument"},
        {"min()", "at character 5", "'min' needs at least 2 arguments"},
        {"clamp()", "at character 7", "'clamp' needs 3 arguments"},
        {"sqrt(1, 2)", "at character 1", "'sqrt' takes 1 argument, but 2 are given"},
        {"max(1)", "at character 1", "'max' takes at least 2 arguments, but 1 is given"},
        {"v + clamp(1, 2)", "at character 5", "'clamp' takes 3 arguments, but 2 are given"},
        {"sqrt(1 2)", "at character 8",
         "expected ',' or ')' in the arguments of 'sqrt' (opened at character 5), but found '2'"},
        {"sqrt(1", "at the end",
         "expected ',' or ')' in the arguments of 'sqrt' (opened at character 5), but found the "
         "end of the expression"},
        {"v(1)", "at character 2",
         "'v' is a value, not a function; write an operator such as * before the '('"},
        {"and", "at character 1", "expected a value, but found 'and'"},
        {"1 - not v", "at character 5",
         "expected a value, but found 'not'; put a negation in parentheses here, as in "
         "1 - (not a)"},
        {"1 < 2 < 3", "at character 7",
         "comparisons cannot follow each other; write a < b and b < c, or put the first "
         "comparison in parentheses"},
        {"v = 1", "at character 3", "a single '=' is not an operator; write == to compare"},
        {"!v", "at character 1", "'!' is not an operator; write != to compare, or not to negate"},
        {"v & 1", "at character 3", "'&' is not an operator; write and"},
        {"v || 1", "at character 3", "'|' is not an operator; write or"},
        {"2x", "at character 2",
         "the number 2 is followed directly by 'x'; write an operator such as * between a number "
         "and a name, and write exponents as in 2.5e-3"},
        {"1.2.3", "at character 4",
         "the number 1.2 is followed directly by '.'; write an operator such as * between a "
         "number and a name, and write exponents as in 2.5e-3"},
        {"1e", "at character 2",
         "the number 1 is followed directly by 'e'; write an operator such as * between a number "
         "and a name, and write exponents as in 2.5e-3"},
        {"1e999", "at character 1", "the number 1e999 is too large for a double"},
        {"v # 1", "at character 3", "the character '#' is not part of the language"},
        {"v \xE2\x88\x92 1", "at character 3",
         "the character '\xE2\x88\x92' is not part of the language; write the minus sign as -"},
        {"v \xC3\x97 2", "at character 3",
         "the character '\xC3\x97' is not part of the language; write multiplication as *"},
        {"v \xC3\xB7 2", "at character 3",
         "the character '\xC3\xB7' is not part of the language; write division as /"},
        {"v \xE2\x89\xA4 1", "at character 3",
         "the character '\xE2\x89\xA4' is not part of the language; write <= instead"},
        // Positions count characters, not bytes.
        {"\xC3\xA9\xC3\xA9 + #", "at character 1",
         "the character '\xC3\xA9' is not part of the language"},
        {"max(1, 2) \xE2\x88\x92 v \xC3\x97", "at character 11",
         "the character '\xE2\x88\x92' is not part of the language; write the minus sign as -"},
        {"median(v + 1)", "at character 8",
         "'median' takes the name of a channel (v, r, g or b) or an image, as in "
         "image(\"Ha\")"},
        {"1 + mean(x)", "at character 10",
         "'mean' takes the name of a channel (v, r, g or b) or an image, as in "
         "image(\"Ha\")"},
        {"highest(0.5)", "at character 9",
         "'highest' takes the name of a channel (v, r, g or b) or an image, as in "
         "image(\"Ha\")"},
        {nested, "at character 101",
         "the expression is nested too deeply: more than 100 levels of parentheses, function "
         "calls and signs"},
        {std::string(101, '-') + "v", "at character 101",
         "the expression is nested too deeply: more than 100 levels of parentheses, function "
         "calls and signs"},
    };
    for (const Mistake& mistake : mistakes) {
        CAPTURE(mistake.text);
        const auto result = language::Expression::parse(mistake.text);
        const auto* error = std::get_if<language::ExpressionError>(&result);
        REQUIRE(error != nullptr);
        CHECK(error->message == mistake.message);
        CHECK(language::position_text(mistake.text, error->offset) == mistake.position);
        // The process says the same before it computes anything.
        const auto problem = pixel_math().check(expression(mistake.text));
        REQUIRE(problem.has_value());
        CHECK(*problem ==
              "The expression has a mistake " + mistake.position + ": " + mistake.message + ".");
        // With its place, for a user interface that marks it in the text.
        const auto located = pixel_math().check_problem(expression(mistake.text));
        REQUIRE(located.has_value());
        CHECK(located->message == *problem);
        REQUIRE(located->position.has_value());
        CHECK(located->position->parameter == "expression");
        CHECK(located->position->offset == error->offset);
        CHECK(located->position->offset <= mistake.text.size());
        CHECK(pixel_math().check_problem_for(expression(mistake.text), {4, 3, 3}) == located);
        Image image = flat_colour();
        CHECK_THROWS_AS(pixel_math().apply(image, expression(mistake.text)),
                        starbench::ParameterError);
    }

    // 100 levels are allowed.
    CHECK_FALSE(pixel_math()
                    .check(expression(std::string(100, '(') + "v" + std::string(100, ')')))
                    .has_value());
    CHECK_FALSE(pixel_math().check(expression(std::string(100, '-') + "v")).has_value());
    // Control characters the parameter refuses are still answered by the language.
    const auto control = language::Expression::parse("v\x01");
    REQUIRE(std::holds_alternative<language::ExpressionError>(control));
    CHECK(std::get<language::ExpressionError>(control).message ==
          "the character with the code 1 is not part of the language");
    // Longer than allowed.
    const std::string long_text(language::maximum_length + 1, 'v');
    const auto too_long = language::Expression::parse(long_text);
    REQUIRE(std::holds_alternative<language::ExpressionError>(too_long));
    CHECK(std::get<language::ExpressionError>(too_long).message ==
          "the expression is longer than 4000 bytes");
    // Long but allowed: a sum of 1000 terms.
    std::string sum = "v";
    while (sum.size() + 4 <= language::maximum_length) {
        sum += " + v";
    }
    CHECK(at_pixel(sum)[0] == static_cast<float>(0.25 * static_cast<double>((sum.size() + 3) / 4)));
}

TEST_CASE("pixel_math reports names the image does not have", "[pixel_math]") {
    struct Mismatch {
        std::size_t channels;
        const char* text;
        std::string message;
    };
    const std::vector<Mismatch> mismatches{
        {1, "r + 1",
         "at character 1, r needs a colour image with 3 channels, but this image has 1 channel; "
         "write v for the sample of each channel"},
        {2, "v * 2 + g",
         "at character 9, g needs a colour image with 3 channels, but this image has 2 channels; "
         "write v for the sample of each channel"},
        {4, "b",
         "at character 1, b needs a colour image with 3 channels, but this image has 4 "
         "channels; write v for the sample of each channel"},
        {1, "v - median(r)",
         "at character 12, r needs a colour image with 3 channels, but this image has 1 channel; "
         "write v for the sample of each channel"},
        {1, "if(1, v, b)",
         "at character 10, b needs a colour image with 3 channels, but this image has 1 channel; "
         "write v for the sample of each channel"},
        {1, "by_channel(1, 2)",
         "at character 1, 'by_channel' has 2 values, but the image has 1 channel; give one value "
         "per channel"},
        {3, "v * by_channel(1, 2)",
         "at character 5, 'by_channel' has 2 values, but the image has 3 channels; give one "
         "value per channel"},
        {3, "by_channel(1, 2, 3, 4)",
         "at character 1, 'by_channel' has 4 values, but the image has 3 channels; give one "
         "value per channel"},
    };
    for (const Mismatch& mismatch : mismatches) {
        CAPTURE(mismatch.text, mismatch.channels);
        // The text itself is fine.
        CHECK_FALSE(pixel_math().check(expression(mismatch.text)).has_value());
        Image image = starbench::test::varied_image(9, 4, mismatch.channels, 2);
        const Image original = image;
        CHECK_THROWS_MATCHES(
            pixel_math().apply(image, expression(mismatch.text)), starbench::ProcessError,
            Message("Pixel Math cannot apply the expression to this image: " + mismatch.message +
                    "."));
        CHECK(starbench::test::identical(image, original));
    }
    // by_channel with one value suits a mono image.
    Image mono = starbench::test::varied_image(9, 4, 1, 2);
    pixel_math().apply(mono, expression("by_channel(0.5)"));
    CHECK(mono.at(3, 3, 0) == 0.5F);
}

TEST_CASE("pixel_math programs compute what the expression says", "[pixel_math]") {
    // Generated expressions: compiled and run over rows of samples, they give bit for bit what
    // the node-by-node evaluation gives for each sample.
    std::mt19937 random(31);
    const std::array<const char*, 12> atoms{"v",   "r", "g",     "b",     "x",  "y",
                                            "0.5", "2", "-1.25", "width", "pi", "median(g)"};
    const std::array<const char*, 12> binary{" + ",  " - ",  " * ",  " / ",   " ^ ",  " < ",
                                             " <= ", " == ", " != ", " and ", " or ", " > "};
    const std::array<const char*, 11> unary{"abs",  "sqrt",  "exp",   "log",    "log10", "floor",
                                            "ceil", "round", "asinh", "finite", "-"};
    const std::array<const char*, 6> calls{"min", "max", "pow", "clamp", "mix", "if"};
    const auto generate = [&](auto& self, int depth) -> std::string {
        const int choice = std::uniform_int_distribution<int>(0, depth > 5 ? 0 : 5)(random);
        const auto pick = [&](const auto& list) {
            return std::string(
                list[std::uniform_int_distribution<std::size_t>(0, list.size() - 1)(random)]);
        };
        switch (choice) {
        case 0:
            return pick(atoms);
        case 1:
            return "(" + self(self, depth + 1) + pick(binary) + self(self, depth + 1) + ")";
        case 2: {
            const std::string name = pick(unary);
            return name == "-" ? "-" + self(self, depth + 1)
                               : name + "(" + self(self, depth + 1) + ")";
        }
        case 3: {
            const std::string name = pick(calls);
            const std::size_t count = name == "min" || name == "max"
                                          ? 2 + static_cast<std::size_t>(depth % 3)
                                      : name == "pow" ? 2
                                                      : 3;
            std::string text = name + "(";
            for (std::size_t k = 0; k < count; ++k) {
                text += (k > 0 ? ", " : "") + self(self, depth + 1);
            }
            return text + ")";
        }
        case 4:
            return "by_channel(" + self(self, depth + 1) + ", " + self(self, depth + 1) + ", " +
                   self(self, depth + 1) + ")";
        default:
            return "(not " + self(self, depth + 1) + ")";
        }
    };

    language::Environment environment{.channels = 3, .width = 640, .height = 480, .statistics = {}};
    Image source = starbench::test::varied_image(8, 8, 3, 9);
    environment.statistics = starbench::image_statistics(source);

    // Inputs: ordinary samples, the special values, and values where functions change.
    std::vector<std::array<double, 6>> inputs;
    const std::vector<double> specials{0.0,       -0.0,   1.0,   -1.0,         0.5,
                                       2.5,       1e-300, 1e300, not_a_number, infinite,
                                       -infinite, 1e-45,  -2.5,  3.0};
    std::uniform_real_distribution<double> any(-2.0, 2.0);
    for (std::size_t i = 0; i < 700; ++i) {
        std::array<double, 6> sample{};
        for (std::size_t k = 0; k < 4; ++k) {
            sample[k] = i % 3 == 0 ? specials[(i / 3 + k * 5) % specials.size()] : any(random);
        }
        sample[4] = static_cast<double>(i % 640);
        sample[5] = static_cast<double>(i / 640);
        inputs.push_back(sample);
    }

    for (int round = 0; round < 400; ++round) {
        const std::string text = generate(generate, 0);
        CAPTURE(text);
        const language::Expression parsed_expression = parsed(text);
        for (std::size_t channel = 0; channel < 3; ++channel) {
            CAPTURE(channel);
            auto compiled = parsed_expression.compile(environment, channel);
            REQUIRE(std::holds_alternative<language::Program>(compiled));
            const auto& program = std::get<language::Program>(compiled);
            // The program's v is the channel's sample.
            std::vector<std::array<double, 6>> channel_inputs = inputs;
            for (auto& sample : channel_inputs) {
                sample[0] = sample[1 + channel];
            }
            const std::vector<double> results = run_program(program, channel_inputs);
            for (std::size_t i = 0; i < inputs.size(); ++i) {
                const double expected =
                    parsed_expression.evaluate(environment, channel, channel_inputs[i]);
                if (!same(results[i], expected)) {
                    FAIL("sample " << i << ": compiled " << results[i] << ", evaluated "
                                   << expected);
                }
            }
        }
    }
}

TEST_CASE("pixel_math programs reuse registers", "[pixel_math]") {
    // A long sum needs few registers: the intermediate results take the place of the earlier.
    std::string sum = "v";
    for (int i = 0; i < 200; ++i) {
        sum += " + v * " + std::to_string(i % 7 + 1);
    }
    const language::Environment environment{
        .channels = 1, .width = 1, .height = 1, .statistics = {}};
    auto compiled = parsed(sum).compile(environment, 0);
    REQUIRE(std::holds_alternative<language::Program>(compiled));
    CHECK(std::get<language::Program>(compiled).register_count() <= 3);
    // Constant parts are computed once, at compile time.
    auto folded = parsed("v * (2 + 3 * pi / width) + by_channel(sqrt(4))").compile(environment, 0);
    REQUIRE(std::holds_alternative<language::Program>(folded));
    CHECK(std::get<language::Program>(folded).instructions().size() == 2);
    auto constant = parsed("if(width > 0, 1, v)").compile(environment, 0);
    REQUIRE(std::holds_alternative<language::Program>(constant));
    CHECK(std::get<language::Program>(constant).constant());
    CHECK(std::get<language::Program>(constant).constant_result() == 1.0);
}

TEST_CASE("pixel_math answers every text with an expression or a mistake", "[pixel_math]") {
    // Mutations of valid expressions, and random bytes: the parser and the compiler must never
    // crash, hang or fail an internal check; whatever parses must compile or report a mistake
    // inside the text, and run.
    std::mt19937 random(97);
    const std::vector<std::string> seeds{
        "max(0, v - 0.01) * 1.2",
        "if(r > 0.5 and not g < 0.2, by_channel(1, 2, 3), (r + g + b) / 3)",
        "clamp(asinh(50 * v) / asinh(50), 0, 1) ^ -2.5e-1",
        "mix(v, median(v), 0.5) + noise(r) - mad(g) * stddev(b) / lowest(v) + highest(v)",
        "min(x / width, y / height, pi, 1e3, .5) != 1 or finite(log10(v)) == 0",
        "-(-(v)) <= +floor(ceil(round(abs(sqrt(exp(log(pow(v, 2))))))))",
    };
    const std::string alphabet = "vrgbxy0123456789.eE+-*/^()<>=!&|, \t\nnotandorifmaxclamp_#";
    const std::array<std::string, 6> pieces{"(",           ")",       ",",
                                            "by_channel(", "median(", "\xE2\x88\x92"};
    const std::vector<language::Environment> environments{
        {.channels = 1, .width = 3, .height = 2, .statistics = {}},
        {.channels = 2, .width = 3, .height = 2, .statistics = {}},
        {.channels = 3, .width = 3, .height = 2, .statistics = {}},
        {.channels = 4, .width = 3, .height = 2, .statistics = {}},
    };
    const auto mutate = [&](std::string text) {
        // Mostly one change, which often leaves a valid expression; sometimes up to four.
        const int steps = std::uniform_int_distribution<int>(0, 3)(random) == 0
                              ? std::uniform_int_distribution<int>(2, 4)(random)
                              : 1;
        for (int s = 0; s < steps; ++s) {
            const std::size_t at =
                text.empty() ? 0
                             : std::uniform_int_distribution<std::size_t>(0, text.size())(random);
            switch (std::uniform_int_distribution<int>(0, 5)(random)) {
            case 0:
                if (at < text.size()) {
                    text.erase(at, 1);
                }
                break;
            case 1:
                text.insert(at, 1,
                            alphabet[std::uniform_int_distribution<std::size_t>(0, alphabet.size() -
                                                                                       1)(random)]);
                break;
            case 2:
                text.insert(at, pieces[std::uniform_int_distribution<std::size_t>(
                                    0, pieces.size() - 1)(random)]);
                break;
            case 3:
                text.insert(at, 1,
                            static_cast<char>(std::uniform_int_distribution<int>(0, 255)(random)));
                break;
            case 4:
                text.resize(at);
                break;
            default:
                if (!text.empty()) {
                    const std::size_t from =
                        std::uniform_int_distribution<std::size_t>(0, text.size() - 1)(random);
                    text.insert(at, text.substr(from, 12));
                }
                break;
            }
        }
        return text;
    };

    std::size_t accepted = 0;
    std::size_t rejected = 0;
    const auto try_text = [&](const std::string& text) {
        const auto result = language::Expression::parse(text);
        if (const auto* error = std::get_if<language::ExpressionError>(&result)) {
            ++rejected;
            if (error->offset > text.size() || error->message.empty()) {
                FAIL("bad mistake for '" << text << "': " << error->offset << " "
                                         << error->message);
            }
            static_cast<void>(language::position_text(text, error->offset));
            return;
        }
        ++accepted;
        const auto& parsed_expression = std::get<language::Expression>(result);
        for (const auto& environment : environments) {
            for (std::size_t channel = 0; channel < environment.channels; ++channel) {
                auto compiled = parsed_expression.compile(environment, channel);
                if (const auto* error = std::get_if<language::ExpressionError>(&compiled)) {
                    if (error->offset >= text.size() || error->message.empty()) {
                        FAIL("bad mistake for '" << text << "': " << error->offset);
                    }
                    break;
                }
                const auto values = run_program(std::get<language::Program>(compiled),
                                                {{0.5, 0.25, 0.5, 0.75, 1.0, 1.0},
                                                 {not_a_number, 0.0, -1.0, infinite, 2.0, 1.0}});
                REQUIRE(values.size() == 2);
            }
        }
    };

    for (int round = 0; round < 6000; ++round) {
        try_text(mutate(seeds[static_cast<std::size_t>(round) % seeds.size()]));
    }
    // Random bytes and random characters of the language.
    for (int round = 0; round < 2000; ++round) {
        std::string text;
        const std::size_t length = std::uniform_int_distribution<std::size_t>(0, 40)(random);
        for (std::size_t i = 0; i < length; ++i) {
            text += round % 2 == 0
                        ? static_cast<char>(std::uniform_int_distribution<int>(0, 255)(random))
                        : alphabet[std::uniform_int_distribution<std::size_t>(0, alphabet.size() -
                                                                                     1)(random)];
        }
        try_text(text);
    }
    // Deep nesting of every kind, at and beyond the limit, and the longest texts.
    for (const std::string& open : {std::string("("), std::string("-"), std::string("not "),
                                    std::string("sqrt("), std::string("2^")}) {
        for (const std::size_t depth :
             {std::size_t{99}, std::size_t{100}, std::size_t{101}, std::size_t{700}}) {
            std::string text;
            for (std::size_t i = 0; i < depth && text.size() + open.size() < 3990; ++i) {
                text += open;
            }
            text += "v";
            const std::size_t closing =
                static_cast<std::size_t>(std::count(text.begin(), text.end(), '('));
            text += std::string(std::min(closing, language::maximum_length - text.size()), ')');
            try_text(text);
        }
    }
    try_text(std::string(language::maximum_length, '('));
    try_text("v" + std::string(language::maximum_length - 1, ' '));
    INFO("accepted " << accepted << ", rejected " << rejected);
    CHECK(accepted > 100);
    CHECK(rejected > 1000);
}

TEST_CASE("pixel_math does not depend on the number of threads", "[pixel_math]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const char* text :
         {"if(v > median(v), sqrt(v), v ^ 2) * by_channel(1, 0.9, 1.1) + x / width",
          "max(0, v - 0.01) * 1.2"}) {
        CAPTURE(text);
        Image original = starbench::test::varied_image(613, 409, 3, 8);
        starbench::test::add_special_values(original, 8);
        Image single = original;
        ExecutionContext one_thread;
        one_thread.thread_limit = 1;
        pixel_math().apply(single, expression(text), one_thread);
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = original;
            ExecutionContext context;
            context.thread_limit = threads;
            pixel_math().apply(multi, expression(text), context);
            CHECK(starbench::test::identical(single, multi));
        }
    }
}

TEST_CASE("pixel_math stops when cancelled and leaves the image as it was", "[pixel_math]") {
    // With statistics, cancellation can come while they are computed or after.
    for (const char* text : {"v * 2", "v - median(v)"}) {
        CAPTURE(text);
        for (const std::size_t stop_at : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(stop_at);
            const Image original = starbench::test::varied_image(512, 512, 3);
            std::atomic<bool> cancel{false};
            ExecutionContext context;
            context.thread_limit = 1;
            context.cancel = &cancel;
            std::size_t reports = 0;
            context.progress = [&](double) {
                if (++reports == stop_at) {
                    cancel = true;
                }
            };
            Image image = original;
            CHECK_THROWS_AS(pixel_math().apply(image, expression(text), context),
                            starbench::ProcessCancelled);
            CHECK(reports == stop_at);
            CHECK(starbench::test::identical(image, original));
        }
    }
}

TEST_CASE("pixel_math declares the reference of its language from the parser's tables",
          "[pixel_math]") {
    const auto& parameter = pixel_math().declaration().parameters.front();
    const auto& text = std::get<starbench::TextParameter>(parameter.kind);
    const auto entries = language::reference();
    REQUIRE(text.reference.size() == entries.size());
    std::vector<std::string> groups;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = text.reference[i];
        CAPTURE(entry.usage);
        CHECK(entry.usage == entries[i].usage);
        CHECK(entry.help == entries[i].help);
        CHECK_FALSE(entry.group.empty());
        CHECK_FALSE(entry.help.empty());
        if (groups.empty() || groups.back() != entry.group) {
            // The entries of a group follow each other.
            CHECK(std::find(groups.begin(), groups.end(), entry.group) == groups.end());
            groups.push_back(entry.group);
        }
        if (entries[i].group != language::ReferenceGroup::operators) {
            // Every name and function of the reference is one the parser knows: written as
            // its usage shows, with names for the arguments, it parses.
            // Every name and function of the reference is one the parser knows: written as its
            // usage shows, with numbers for the arguments, it parses.
            std::string usage = std::regex_replace(
                std::string(entries[i].usage), std::regex("\\b(a|b|t|low|high|condition)\\b"), "1");
            if (const auto dots = usage.find(", ..."); dots != std::string::npos) {
                usage.erase(dots, 5);
            }
            CAPTURE(usage);
            CHECK(std::holds_alternative<language::Expression>(language::Expression::parse(usage)));
        }
    }
    CHECK(groups == std::vector<std::string>{"Values", "Other images", "Functions",
                                             "Statistics of the image", "Operators"});
}

TEST_CASE("pixel_math says nothing of a result within 0 to 1", "[pixel_math][range]") {
    Image image = flat_colour();
    for (const char* text : {"v", "v * 0.5", "clamp(v * 10, 0, 1)", "1", "0", "-0"}) {
        CAPTURE(text);
        const RangeReport report = range_report(image, text);
        CHECK(report.cautions.empty());
        CHECK(report.findings == nullptr);
    }
}

TEST_CASE("pixel_math counts the samples of its result outside 0 to 1, with the extremes",
          "[pixel_math][range]") {
    // A grey 4 x 3 image: v * 2 - 0.5 brings 0.8 to 1.1, 0.9 to 1.3, 0 to -0.5 and 0.1 to -0.3.
    Image image(4, 3, 1);
    const std::array<float, 12> values{0.5F,  0.8F,  0.9F, 0.0F, 0.1F,  0.3F,
                                       0.25F, 0.75F, 0.6F, 0.4F, 0.45F, 0.55F};
    std::copy(values.begin(), values.end(), image.samples().begin());
    const RangeReport report = range_report(image, "v * 2 - 0.5");
    REQUIRE(report.findings != nullptr);
    const starbench::SampleRangeFindings& found = *report.findings;
    CHECK(found.kind == starbench::SampleRangeFindings::Kind::computed);
    CHECK(found.tool.empty());
    CHECK(found.count.above == 2);
    CHECK(found.count.highest == static_cast<double>(1.3F));
    CHECK(found.count.below == 2);
    CHECK(found.count.lowest == -0.5);
    CHECK(found.count.infinite == 0);
    CHECK(found.count.without_value == 0);
    // The image keeps them.
    CHECK(image.at(2, 0, 0) == 1.3F);
    CHECK(image.at(3, 0, 0) == -0.5F);
    REQUIRE(report.cautions.size() == 1);
    CHECK(found.warnings == report.cautions);
    CHECK_THAT(report.cautions[0],
               ContainsSubstring("Pixel Math: the expression gave samples outside 0 to 1, counted "
                                 "over the whole image before any selection or mask: 2 samples "
                                 "above 1 (the highest 1.3) and 2 below 0 (the lowest -0.5). "
                                 "Where the image takes them it keeps them") &&
                   ContainsSubstring("write the expression inside clamp(..., 0, 1). Scaling it "
                                     "down, as (...) / 2 does, brings the samples above 1 within "
                                     "0 to 1 but leaves those below 0 below it."));

    // Below 0 only: no scaling to offer.
    Image dark(2, 1, 1);
    dark.at(0, 0, 0) = 0.25F;
    dark.at(1, 0, 0) = 0.75F;
    const RangeReport below = range_report(dark, "v - 0.5");
    REQUIRE(below.findings != nullptr);
    CHECK(below.findings->count.above == 0);
    CHECK(below.findings->count.below == 1);
    CHECK(below.findings->count.lowest == -0.25);
    REQUIRE(below.cautions.size() == 1);
    CHECK_THAT(below.cautions[0], ContainsSubstring("1 sample below 0 (the lowest -0.25)") &&
                                      ContainsSubstring("inside clamp(..., 0, 1).") &&
                                      !ContainsSubstring("Scaling"));

    // The highest decides the factor: 45.6 asks for 46.
    Image bright(1, 1, 1);
    bright.at(0, 0, 0) = 0.456F;
    const RangeReport high = range_report(bright, "v * 100");
    REQUIRE(high.findings != nullptr);
    CHECK(high.findings->count.above == 1);
    CHECK(starbench::sample_range_scale(high.findings->count.highest) == 46.0);
    CHECK_THAT(high.cautions.at(0),
               ContainsSubstring("1 sample above 1 (the highest 45.6)") &&
                   ContainsSubstring("; to keep the brightness above 1 instead, scale it down, as "
                                     "(...) / 46 does."));
}

TEST_CASE("pixel_math counts infinite results and those without a value that it made",
          "[pixel_math][range]") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    // 0 and a negative sample give 1 / v and sqrt(v) their infinite value and none; the samples
    // without a value and the infinite ones of the input are the input's.
    Image image(6, 1, 1);
    const std::array<float, 6> values{0.0F, -0.25F, nan, inf, 0.5F, 4.0F};
    std::copy(values.begin(), values.end(), image.samples().begin());

    Image copy = image;
    RangeReport report = range_report(copy, "1 / v");
    REQUIRE(report.findings != nullptr);
    // 1 / 0 is infinite; 1 / -0.25 = -4 below 0; NaN stays NaN; 1 / inf = 0; 2; 0.25.
    CHECK(report.findings->count.infinite == 1);
    CHECK(report.findings->count.without_value == 0);
    CHECK(report.findings->count.above == 1);
    CHECK(report.findings->count.highest == 2.0);
    CHECK(report.findings->count.below == 1);
    CHECK(report.findings->count.lowest == -4.0);
    REQUIRE(report.cautions.size() == 2);
    CHECK_THAT(report.cautions[1],
               ContainsSubstring("Pixel Math: the expression gave 1 infinite sample where the "
                                 "samples it names had values") &&
                   ContainsSubstring("if(finite(...), ..., 0) puts 0 in place of an infinite "
                                     "value or none that the expression gives, and clamp(..., "
                                     "-1e38, 1e38) limits one too large to store."));

    copy = image;
    report = range_report(copy, "sqrt(v)");
    REQUIRE(report.findings != nullptr);
    // sqrt(-0.25) has no value; sqrt(inf) is the input's infinity; 2 above 1.
    CHECK(report.findings->count.without_value == 1);
    CHECK(report.findings->count.infinite == 0);
    CHECK(report.findings->count.above == 1);
    CHECK(report.findings->count.below == 0);
    REQUIRE(report.cautions.size() == 2);
    CHECK_THAT(report.cautions[1], ContainsSubstring("gave 1 sample without a value where"));

    // A constant reads no sample: all six are the expression's own.
    copy = image;
    report = range_report(copy, "0 / 0");
    REQUIRE(report.findings != nullptr);
    CHECK(report.findings->count.without_value == 6);
    CHECK(report.cautions.size() == 1);
    copy = image;
    report = range_report(copy, "-1 / 0");
    REQUIRE(report.findings != nullptr);
    CHECK(report.findings->count.infinite == 6);

    // v as it is, and arithmetic that keeps the input's NaN and infinity: only the finite
    // samples outside 0 to 1 count.
    for (const char* text : {"v", "v * 1", "v + 0"}) {
        CAPTURE(text);
        copy = image;
        report = range_report(copy, text);
        REQUIRE(report.findings != nullptr);
        CHECK(report.findings->count.above == 1);
        CHECK(report.findings->count.highest == 4.0);
        CHECK(report.findings->count.below == 1);
        CHECK(report.findings->count.infinite == 0);
        CHECK(report.findings->count.without_value == 0);
        CHECK(report.cautions.size() == 1);
    }
    // A value too large for the image is infinite too, once it is stored: finite() in the
    // expression does not see it, clamp does.
    Image big(1, 1, 1);
    big.at(0, 0, 0) = 0.5F;
    report = range_report(big, "v * 1e300");
    REQUIRE(report.findings != nullptr);
    CHECK(report.findings->count.infinite == 1);
    big.at(0, 0, 0) = 0.5F;
    report = range_report(big, "if(finite(v * 1e300), v * 1e300, 0)");
    CHECK(std::isinf(big.at(0, 0, 0)));
    REQUIRE(report.findings != nullptr);
    CHECK(report.findings->count.infinite == 1);
    big.at(0, 0, 0) = 0.5F;
    report = range_report(big, "clamp(v * 1e300, -1e38, 1e38)");
    CHECK(big.at(0, 0, 0) == 1e38F);
    REQUIRE(report.findings != nullptr);
    CHECK(report.findings->count.infinite == 0);
    CHECK(report.findings->count.above == 1);
    CHECK(report.cautions.size() == 1);

    // Every sample the expression names counts, also one in a branch of if() that the pixel
    // does not take: g without a value hides the 1 / 0 of if(1, 1 / r, g), not that of 1 / r.
    Image colour(1, 1, 3);
    colour.at(0, 0, 0) = 0.0F;
    colour.at(0, 0, 1) = nan;
    colour.at(0, 0, 2) = 0.5F;
    Image named = colour;
    report = range_report(named, "if(1, 1 / r, g)");
    CHECK(std::isinf(named.at(0, 0, 2)));
    CHECK(report.findings == nullptr);
    named = colour;
    report = range_report(named, "1 / r");
    REQUIRE(report.findings != nullptr);
    CHECK(report.findings->count.infinite == 3);
}

TEST_CASE("pixel_math counts only for a context that hears it", "[pixel_math][range]") {
    Image image(2, 1, 1);
    image.at(0, 0, 0) = 0.25F;
    image.at(1, 0, 0) = 0.75F;
    // Without cautions, messages or findings: the same result, nothing to hear.
    Image quiet = image;
    pixel_math().apply(quiet, expression("v * 4"), ExecutionContext{});
    CHECK(quiet.at(1, 0, 0) == 3.0F);
    // Messages alone get the caution (ExecutionContext::report_caution).
    std::vector<std::string> messages;
    ExecutionContext logged;
    logged.messages = [&](std::string_view message) { messages.emplace_back(message); };
    Image heard = image;
    pixel_math().apply(heard, expression("v * 4"), logged);
    CHECK(starbench::test::identical(heard, quiet));
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages[0], ContainsSubstring("1 sample above 1 (the highest 3)"));
}

TEST_CASE("pixel_math counts the same with any number of threads", "[pixel_math][range]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    Image original = starbench::test::varied_image(613, 409, 3, 9);
    starbench::test::add_special_values(original, 9);
    for (const char* text : {"v * 3 - 1", "1 / (v - 0.5)", "sqrt(v - 0.2)"}) {
        CAPTURE(text);
        Image single = original;
        const RangeReport one = range_report(single, text, 1);
        REQUIRE(one.findings != nullptr);
        CHECK(one.findings->count.above > 0);
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = original;
            const RangeReport many = range_report(multi, text, threads);
            REQUIRE(many.findings != nullptr);
            CHECK(many.findings->count.above == one.findings->count.above);
            CHECK(many.findings->count.below == one.findings->count.below);
            CHECK(many.findings->count.highest == one.findings->count.highest);
            CHECK(many.findings->count.lowest == one.findings->count.lowest);
            CHECK(many.findings->count.infinite == one.findings->count.infinite);
            CHECK(many.findings->count.without_value == one.findings->count.without_value);
            CHECK(many.cautions == one.cautions);
        }
    }
}
