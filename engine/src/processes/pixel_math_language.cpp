// SPDX-License-Identifier: GPL-3.0-or-later

// The expression language of pixel_math (see pixel_math_language.h for the grammar and the
// arithmetic).
//
// The text is split into tokens, then parsed by recursive descent, one function per level of the
// grammar (N. Wirth, "Algorithms + Data Structures = Programs", Prentice-Hall 1976, chapter 5),
// into a syntax tree whose nodes are stored in the order they are completed. Compiling for a
// channel goes through the nodes in that order, which visits the operands of every node before
// the node itself, folds operations on constants, and gives every other operation an instruction
// of a register machine whose registers are rows of samples; a register is reused as soon as the
// value in it is consumed. Running the program executes each instruction as one loop over a row,
// so the cost of interpreting it is paid once per row rather than once per sample.
//
// Other images are named in quotation marks (image("Ha")), a token of its own; the parser keeps
// each name once, in the order of first appearance, and a reference node holds its index. They
// are compiled into input registers as the samples of the image computed from are, with the
// channel each one reads resolved for the channel being computed.

#include "processes/pixel_math_language.h"

#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail::pixel_math {

namespace {

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

/// A mistake found while parsing or compiling; turned into ExpressionError at the boundary.
struct Failure {
    std::size_t offset;
    std::string message;
};

std::string count_text(std::size_t count) {
    return detail::integer_text(static_cast<std::int64_t>(count));
}

// --- Characters -------------------------------------------------------------------------------

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/// The length of the UTF-8 sequence that starts with this byte, or 1 for a byte that does not
/// start one (shown on its own).
std::size_t sequence_length(std::string_view text, std::size_t offset) {
    const auto lead = static_cast<unsigned char>(text[offset]);
    std::size_t length = 1;
    if (lead >= 0xC2 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4;
    }
    if (offset + length > text.size()) {
        return 1;
    }
    for (std::size_t k = 1; k < length; ++k) {
        if ((static_cast<unsigned char>(text[offset + k]) & 0xC0U) != 0x80U) {
            return 1;
        }
    }
    return length;
}

/// The character at an offset as it can be shown in a message.
std::string character_text(std::string_view text, std::size_t offset) {
    const auto byte = static_cast<unsigned char>(text[offset]);
    if (byte >= 0x20 && byte < 0x7F) {
        return "'" + std::string(1, static_cast<char>(byte)) + "'";
    }
    const std::size_t length = sequence_length(text, offset);
    if (length > 1) {
        return "'" + std::string(text.substr(offset, length)) + "'";
    }
    std::ostringstream stream;
    stream << "with the code " << static_cast<unsigned>(byte);
    return stream.str();
}

/// A hint for characters that look like operators of this language but are not.
std::string lookalike_hint(std::string_view character) {
    if (character == "\xE2\x88\x92" || character == "\xE2\x80\x93") { // minus sign, en dash
        return "; write the minus sign as -";
    }
    if (character == "\xC3\x97" || character == "\xE2\x8B\x85" || character == "\xC2\xB7") {
        return "; write multiplication as *"; // multiplication sign, dot operators
    }
    if (character == "\xC3\xB7") {
        return "; write division as /";
    }
    if (character == "\xE2\x89\xA4") {
        return "; write <= instead";
    }
    if (character == "\xE2\x89\xA5") {
        return "; write >= instead";
    }
    if (character == "\xE2\x89\xA0") {
        return "; write != instead";
    }
    return "";
}

// --- Tokens -----------------------------------------------------------------------------------

struct Token {
    enum class Type : std::uint8_t { number, name, symbol, quoted, end };
    Type type = Type::end;
    std::string_view text;
    std::size_t offset = 0;
    double number = 0.0;
    /// For a name in quotation marks: the name, with doubled quotation marks made single.
    std::string value = {};
};

std::string token_text(const Token& token) {
    return token.type == Token::Type::end ? "the end of the expression"
                                          : "'" + std::string(token.text) + "'";
}

/// A name in quotation marks that starts at offset (at its opening mark): the token, or a
/// failure for a name that is not closed on its line.
Token quoted_name(std::string_view text, std::size_t offset) {
    std::string value;
    std::size_t i = offset + 1;
    while (i < text.size()) {
        const char c = text[i];
        if (c == '"') {
            if (i + 1 < text.size() && text[i + 1] == '"') {
                value += '"';
                i += 2;
                continue;
            }
            return Token{Token::Type::quoted, text.substr(offset, i + 1 - offset), offset, 0.0,
                         std::move(value)};
        }
        if (c == '\n' || c == '\r') {
            throw Failure{i, "the name of an image cannot hold a line break; close it with \" "
                             "on the same line"};
        }
        value += c;
        ++i;
    }
    throw Failure{offset, "this quotation mark opens the name of an image that is not closed; "
                          "write it as image(\"name\"), a quotation mark in the name doubled"};
}

std::vector<Token> tokenize(std::string_view text) {
    std::vector<Token> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        const std::size_t start = i;
        if (detail::is_digit(c) ||
            (c == '.' && i + 1 < text.size() && detail::is_digit(text[i + 1]))) {
            while (i < text.size() && detail::is_digit(text[i])) {
                ++i;
            }
            if (i < text.size() && text[i] == '.') {
                ++i;
                while (i < text.size() && detail::is_digit(text[i])) {
                    ++i;
                }
            }
            if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
                std::size_t k = i + 1;
                if (k < text.size() && (text[k] == '+' || text[k] == '-')) {
                    ++k;
                }
                if (k < text.size() && detail::is_digit(text[k])) {
                    i = k;
                    while (i < text.size() && detail::is_digit(text[i])) {
                        ++i;
                    }
                }
            }
            const std::string_view number = text.substr(start, i - start);
            if (i < text.size() &&
                (is_letter(text[i]) || detail::is_digit(text[i]) || text[i] == '.')) {
                throw Failure{i, "the number " + std::string(number) + " is followed directly by " +
                                     character_text(text, i) +
                                     "; write an operator such as * between a number and a name, "
                                     "and write exponents as in 2.5e-3"};
            }
            const auto value = detail::parse_real(number);
            if (!value) {
                throw Failure{start,
                              "the number " + std::string(number) + " is too large for a double"};
            }
            tokens.push_back(Token{Token::Type::number, number, start, *value});
            continue;
        }
        if (is_letter(c)) {
            while (i < text.size() && (is_letter(text[i]) || detail::is_digit(text[i]))) {
                ++i;
            }
            tokens.push_back(Token{Token::Type::name, text.substr(start, i - start), start, 0.0});
            continue;
        }
        if (c == '"') {
            Token token = quoted_name(text, i);
            i += token.text.size();
            tokens.push_back(std::move(token));
            continue;
        }
        const auto symbol = [&](std::size_t length) {
            tokens.push_back(Token{Token::Type::symbol, text.substr(start, length), start, 0.0});
            i += length;
        };
        const char next = i + 1 < text.size() ? text[i + 1] : '\0';
        switch (c) {
        case '+':
        case '-':
        case '*':
        case '/':
        case '^':
        case '(':
        case ')':
        case ',':
            symbol(1);
            continue;
        case '<':
        case '>':
            symbol(next == '=' ? 2 : 1);
            continue;
        case '=':
            if (next == '=') {
                symbol(2);
                continue;
            }
            throw Failure{i, "a single '=' is not an operator; write == to compare"};
        case '!':
            if (next == '=') {
                symbol(2);
                continue;
            }
            throw Failure{i, "'!' is not an operator; write != to compare, or not to negate"};
        case '&':
            throw Failure{i, "'&' is not an operator; write and"};
        case '|':
            throw Failure{i, "'|' is not an operator; write or"};
        default:
            break;
        }
        const std::size_t length = sequence_length(text, i);
        throw Failure{i, "the character " + character_text(text, i) +
                             " is not part of the language" +
                             lookalike_hint(text.substr(i, length))};
    }
    tokens.push_back(Token{Token::Type::end, std::string_view(), text.size(), 0.0});
    return tokens;
}

// --- Names ------------------------------------------------------------------------------------

struct ValueName {
    std::string_view name;
    Node::Kind kind;
    Input input;
    Constant constant;
    /// What it means, for the reference (reference()).
    std::string_view help;
};

constexpr std::array value_names{
    ValueName{"v", Node::Kind::input, Input::value, Constant::pi,
              "the sample of the channel being computed"},
    ValueName{"r", Node::Kind::input, Input::red, Constant::pi,
              "the red sample of the pixel (colour images)"},
    ValueName{"g", Node::Kind::input, Input::green, Constant::pi,
              "the green sample of the pixel (colour images)"},
    ValueName{"b", Node::Kind::input, Input::blue, Constant::pi,
              "the blue sample of the pixel (colour images)"},
    ValueName{"x", Node::Kind::input, Input::x, Constant::pi,
              "the column of the pixel, from 0 at the left"},
    ValueName{"y", Node::Kind::input, Input::y, Constant::pi,
              "the row of the pixel, from 0 at the top"},
    ValueName{"width", Node::Kind::constant, Input::value, Constant::width,
              "the width of the image in pixels"},
    ValueName{"height", Node::Kind::constant, Input::value, Constant::height,
              "the height of the image in pixels"},
    ValueName{"pi", Node::Kind::constant, Input::value, Constant::pi, "3.14159..."},
};

struct FunctionName {
    std::string_view name;
    Node::Kind kind;
    Operation operation;
    Statistic statistic;
    /// The number of arguments; 0 for "at least minimum_arguments".
    std::size_t arguments;
    std::size_t minimum_arguments;
    /// How it is written and what it means, for the reference (reference()).
    std::string_view usage;
    std::string_view help;
};

constexpr FunctionName unary(std::string_view name, Operation operation, std::string_view usage,
                             std::string_view help) {
    return {name, Node::Kind::operation, operation, Statistic::median, 1, 1, usage, help};
}

constexpr FunctionName statistic(std::string_view name, Statistic which, std::string_view usage,
                                 std::string_view help) {
    return {name, Node::Kind::statistic, Operation::add, which, 1, 1, usage, help};
}

constexpr std::array function_names{
    unary("abs", Operation::absolute, "abs(a)", "the absolute value"),
    unary("sqrt", Operation::square_root, "sqrt(a)", "the square root"),
    unary("exp", Operation::exponential, "exp(a)", "e to the power a"),
    unary("log", Operation::logarithm, "log(a)", "the natural logarithm"),
    unary("log10", Operation::logarithm_10, "log10(a)", "the logarithm to base 10"),
    unary("floor", Operation::floor, "floor(a)", "a rounded down to a whole number"),
    unary("ceil", Operation::ceil, "ceil(a)", "a rounded up to a whole number"),
    unary("round", Operation::round, "round(a)", "a rounded to a whole number, halves away from 0"),
    unary("asinh", Operation::asinh, "asinh(a)", "the inverse hyperbolic sine"),
    unary("finite", Operation::is_finite, "finite(a)", "1 if a has a finite value, 0 otherwise"),
    FunctionName{"pow", Node::Kind::operation, Operation::power, Statistic::median, 2, 2,
                 "pow(a, b)", "a to the power b, as a ^ b"},
    FunctionName{"min", Node::Kind::operation, Operation::minimum, Statistic::median, 0, 2,
                 "min(a, b, ...)", "the smallest of two or more values"},
    FunctionName{"max", Node::Kind::operation, Operation::maximum, Statistic::median, 0, 2,
                 "max(a, b, ...)", "the largest of two or more values"},
    FunctionName{"clamp", Node::Kind::operation, Operation::clamp, Statistic::median, 3, 3,
                 "clamp(a, low, high)", "a kept within low to high"},
    FunctionName{"mix", Node::Kind::operation, Operation::mix, Statistic::median, 3, 3,
                 "mix(a, b, t)", "from a to b as t goes from 0 to 1"},
    FunctionName{"if", Node::Kind::operation, Operation::select, Statistic::median, 3, 3,
                 "if(condition, a, b)", "a where the condition holds, b elsewhere"},
    FunctionName{"by_channel", Node::Kind::by_channel, Operation::add, Statistic::median, 0, 1,
                 "by_channel(a, b, ...)",
                 "one value per channel: a for the first, b for the "
                 "second, ..."},
    statistic("median", Statistic::median, "median(v)", "the median of a channel (v, r, g or b)"),
    statistic("mean", Statistic::mean, "mean(v)", "the mean of a channel"),
    statistic("mad", Statistic::mad, "mad(v)", "the median absolute deviation of a channel"),
    statistic("noise", Statistic::noise, "noise(v)",
              "1.4826 mad of a channel, the noise where "
              "most of it is empty sky"),
    statistic("stddev", Statistic::stddev, "stddev(v)", "the standard deviation of a channel"),
    statistic("lowest", Statistic::lowest, "lowest(v)", "the lowest value of a channel"),
    statistic("highest", Statistic::highest, "highest(v)", "the highest value of a channel"),
};

/// The operators, for the reference; the tokenizer and the parser above read them.
struct OperatorName {
    std::string_view usage;
    std::string_view help;
};

/// The ways to name another image, for the reference; the parser reads them in reference().
constexpr std::array image_usages{
    OperatorName{"image(\"name\")",
                 "the sample of the image of that name at the same pixel; a grey image gives "
                 "every channel its one channel"},
    OperatorName{"image(\"name\", r)", "the red (r), green (g) or blue (b) sample of a colour "
                                       "image"},
};

constexpr std::array operator_names{
    OperatorName{"a + b, a - b", "sum and difference"},
    OperatorName{"a * b, a / b", "product and quotient; a / 0 is infinite, 0 / 0 has no value"},
    OperatorName{"a ^ b", "a to the power b; -2^2 is -4"},
    OperatorName{"a < b, a <= b, a > b, a >= b", "comparisons: 1 if true, 0 if false"},
    OperatorName{"a == b, a != b", "equal and not equal: 1 or 0"},
    OperatorName{"a and b, a or b, not a", "logic; any number but 0 counts as true"},
    OperatorName{"( a )", "parentheses group what is computed first"},
};

const ValueName* find_value(std::string_view name) {
    for (const ValueName& value : value_names) {
        if (value.name == name) {
            return &value;
        }
    }
    return nullptr;
}

const FunctionName* find_function(std::string_view name) {
    for (const FunctionName& function : function_names) {
        if (function.name == name) {
            return &function;
        }
    }
    return nullptr;
}

bool is_word_operator(std::string_view name) {
    return name == "and" || name == "or" || name == "not";
}

/// The word that names another image.
constexpr std::string_view image_word = "image";

std::string lower_case(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

std::string arguments_text(std::size_t count) {
    return count_text(count) + (count == 1 ? " argument" : " arguments");
}

} // namespace

// --- Positions --------------------------------------------------------------------------------

std::size_t character_number(std::string_view text, std::size_t offset) {
    std::size_t number = 1;
    for (std::size_t i = 0; i < offset && i < text.size();) {
        i += sequence_length(text, i);
        ++number;
    }
    return number;
}

std::string position_text(std::string_view text, std::size_t offset) {
    if (offset >= text.size()) {
        return "at the end";
    }
    return "at character " + count_text(character_number(text, offset));
}

// --- Reference --------------------------------------------------------------------------------

std::vector<ReferenceEntry> reference() {
    std::vector<ReferenceEntry> entries;
    for (const ValueName& value : value_names) {
        entries.push_back(ReferenceEntry{ReferenceGroup::values, value.name, value.help});
    }
    for (const OperatorName& name : image_usages) {
        entries.push_back(ReferenceEntry{ReferenceGroup::images, name.usage, name.help});
    }
    for (const FunctionName& function : function_names) {
        entries.push_back(ReferenceEntry{function.kind == Node::Kind::statistic
                                             ? ReferenceGroup::statistics
                                             : ReferenceGroup::functions,
                                         function.usage, function.help});
    }
    for (const OperatorName& name : operator_names) {
        entries.push_back(ReferenceEntry{ReferenceGroup::operators, name.usage, name.help});
    }
    return entries;
}

// --- Scalar arithmetic ------------------------------------------------------------------------

namespace {

inline double truth(bool value) { return value ? 1.0 : 0.0; }

inline double compare(double a, double b, bool result) {
    return std::isnan(a) || std::isnan(b) ? not_a_number : truth(result);
}

inline double minimum_of(double a, double b) {
    return std::isnan(a) || std::isnan(b) ? not_a_number : (a < b ? a : b);
}

inline double maximum_of(double a, double b) {
    return std::isnan(a) || std::isnan(b) ? not_a_number : (a > b ? a : b);
}

inline double logical_and(double a, double b) {
    return std::isnan(a) || std::isnan(b) ? not_a_number : truth(a != 0.0 && b != 0.0);
}

inline double logical_or(double a, double b) {
    return std::isnan(a) || std::isnan(b) ? not_a_number : truth(a != 0.0 || b != 0.0);
}

inline double select(double condition, double then, double otherwise) {
    return std::isnan(condition) ? not_a_number : (condition != 0.0 ? then : otherwise);
}

} // namespace

double apply_operation(Operation operation, double a, double b, double c) {
    switch (operation) {
    case Operation::negate:
        return -a;
    case Operation::absolute:
        return std::abs(a);
    case Operation::square_root:
        return std::sqrt(a);
    case Operation::exponential:
        return std::exp(a);
    case Operation::logarithm:
        return std::log(a);
    case Operation::logarithm_10:
        return std::log10(a);
    case Operation::floor:
        return std::floor(a);
    case Operation::ceil:
        return std::ceil(a);
    case Operation::round:
        return std::round(a);
    case Operation::asinh:
        return std::asinh(a);
    case Operation::logical_not:
        return std::isnan(a) ? not_a_number : truth(a == 0.0);
    case Operation::is_finite:
        return truth(std::isfinite(a));
    case Operation::add:
        return a + b;
    case Operation::subtract:
        return a - b;
    case Operation::multiply:
        return a * b;
    case Operation::divide:
        return a / b;
    case Operation::power:
        // std::pow gives 1 for NaN^0 and 1^NaN.
        return std::isnan(a) || std::isnan(b) ? not_a_number : std::pow(a, b);
    case Operation::minimum:
        return minimum_of(a, b);
    case Operation::maximum:
        return maximum_of(a, b);
    case Operation::less:
        return compare(a, b, a < b);
    case Operation::less_equal:
        return compare(a, b, a <= b);
    case Operation::greater:
        return compare(a, b, a > b);
    case Operation::greater_equal:
        return compare(a, b, a >= b);
    case Operation::equal:
        return compare(a, b, a == b);
    case Operation::not_equal:
        return compare(a, b, a != b);
    case Operation::logical_and:
        return logical_and(a, b);
    case Operation::logical_or:
        return logical_or(a, b);
    case Operation::select:
        return select(a, b, c);
    case Operation::clamp:
        return minimum_of(maximum_of(a, b), c);
    case Operation::mix:
        return a + (b - a) * c;
    case Operation::fill:
        return a;
    }
    return not_a_number;
}

namespace {

/// The number of operands of an operation.
std::size_t operand_count(Operation operation) {
    if (operation <= Operation::is_finite) {
        return 1;
    }
    if (operation <= Operation::logical_or) {
        return 2;
    }
    if (operation == Operation::fill) {
        return 1;
    }
    return 3;
}

} // namespace

// --- Parser -----------------------------------------------------------------------------------

class Parser {
  public:
    Parser(std::string_view text, Expression& expression, std::span<const std::string_view> scalars)
        : text_(text), tokens_(tokenize(text)), expression_(expression), scalars_(scalars) {}

    void parse() {
        if (peek().type == Token::Type::end) {
            throw Failure{0, scalars_.empty()
                                 ? "the expression is empty; write v to leave the image as it is"
                                 : "the formula is empty"};
        }
        expression_.root_ = either();
        const Token& token = peek();
        if (token.type == Token::Type::end) {
            return;
        }
        if (token.text == ")") {
            throw Failure{token.offset, "this ')' has no matching '('"};
        }
        throw Failure{token.offset, "expected an operator such as + or * before " +
                                        token_text(token) + ", or the end of the expression"};
    }

  private:
    /// Counts a level of nesting while it is open.
    class Level {
      public:
        Level(Parser& parser, std::size_t offset) : parser_(parser) {
            if (++parser_.depth_ > maximum_depth) {
                throw Failure{offset, "the expression is nested too deeply: more than " +
                                          count_text(maximum_depth) +
                                          " levels of parentheses, function calls and signs"};
            }
        }
        Level(const Level&) = delete;
        Level& operator=(const Level&) = delete;
        ~Level() { --parser_.depth_; }

      private:
        Parser& parser_;
    };

    [[nodiscard]] const Token& peek() const { return tokens_[position_]; }

    const Token& advance() { return tokens_[position_++]; }

    [[nodiscard]] bool at_symbol(std::string_view symbol) const {
        return peek().type == Token::Type::symbol && peek().text == symbol;
    }

    [[nodiscard]] bool at_word(std::string_view word) const {
        return peek().type == Token::Type::name && peek().text == word;
    }

    std::size_t add(Node node) {
        expression_.nodes_.push_back(std::move(node));
        return expression_.nodes_.size() - 1;
    }

    std::size_t operation(Operation operation, std::size_t offset,
                          std::vector<std::size_t> children) {
        Node node;
        node.kind = Node::Kind::operation;
        node.operation = operation;
        node.offset = offset;
        node.children = std::move(children);
        return add(std::move(node));
    }

    std::size_t either() {
        std::size_t left = both();
        while (at_word("or")) {
            const std::size_t offset = advance().offset;
            const std::size_t right = both();
            left = operation(Operation::logical_or, offset, {left, right});
        }
        return left;
    }

    std::size_t both() {
        std::size_t left = negation();
        while (at_word("and")) {
            const std::size_t offset = advance().offset;
            const std::size_t right = negation();
            left = operation(Operation::logical_and, offset, {left, right});
        }
        return left;
    }

    std::size_t negation() {
        if (at_word("not")) {
            const std::size_t offset = advance().offset;
            const Level level(*this, offset);
            const std::size_t operand = negation();
            return operation(Operation::logical_not, offset, {operand});
        }
        return comparison();
    }

    [[nodiscard]] std::optional<Operation> comparison_operator() const {
        if (peek().type != Token::Type::symbol) {
            return std::nullopt;
        }
        const std::string_view symbol = peek().text;
        if (symbol == "<") {
            return Operation::less;
        }
        if (symbol == "<=") {
            return Operation::less_equal;
        }
        if (symbol == ">") {
            return Operation::greater;
        }
        if (symbol == ">=") {
            return Operation::greater_equal;
        }
        if (symbol == "==") {
            return Operation::equal;
        }
        if (symbol == "!=") {
            return Operation::not_equal;
        }
        return std::nullopt;
    }

    std::size_t comparison() {
        const std::size_t left = sum();
        const auto compare = comparison_operator();
        if (!compare) {
            return left;
        }
        const std::size_t offset = advance().offset;
        const std::size_t right = sum();
        if (comparison_operator()) {
            throw Failure{peek().offset, "comparisons cannot follow each other; write a < b and "
                                         "b < c, or put the first comparison in parentheses"};
        }
        return operation(*compare, offset, {left, right});
    }

    std::size_t sum() {
        std::size_t left = product();
        while (at_symbol("+") || at_symbol("-")) {
            const Token& token = advance();
            const std::size_t right = product();
            left = operation(token.text == "+" ? Operation::add : Operation::subtract, token.offset,
                             {left, right});
        }
        return left;
    }

    std::size_t product() {
        std::size_t left = signed_value();
        while (at_symbol("*") || at_symbol("/")) {
            const Token& token = advance();
            const std::size_t right = signed_value();
            left = operation(token.text == "*" ? Operation::multiply : Operation::divide,
                             token.offset, {left, right});
        }
        return left;
    }

    std::size_t signed_value() {
        if (at_symbol("-") || at_symbol("+")) {
            const Token& token = advance();
            const Level level(*this, token.offset);
            const std::size_t operand = signed_value();
            return token.text == "-" ? operation(Operation::negate, token.offset, {operand})
                                     : operand;
        }
        return power();
    }

    std::size_t power() {
        const std::size_t base = primary();
        if (!at_symbol("^")) {
            return base;
        }
        const std::size_t offset = advance().offset;
        const Level level(*this, offset);
        const std::size_t exponent = signed_value();
        return operation(Operation::power, offset, {base, exponent});
    }

    std::size_t primary() {
        const Token& token = peek();
        switch (token.type) {
        case Token::Type::end:
            throw Failure{token.offset, "the expression ends where a value is expected"};
        case Token::Type::number: {
            advance();
            Node node;
            node.kind = Node::Kind::number;
            node.offset = token.offset;
            node.number = token.number;
            return add(std::move(node));
        }
        case Token::Type::quoted:
            throw Failure{token.offset, "a name in quotation marks names an image; write it as " +
                                            image_reference(token.value)};
        case Token::Type::symbol:
            if (token.text == "(") {
                advance();
                const Level level(*this, token.offset);
                const std::size_t inner = either();
                if (!at_symbol(")")) {
                    throw Failure{peek().offset, "expected ')' to close the '(' " +
                                                     position_text(text_, token.offset) +
                                                     ", but found " + token_text(peek())};
                }
                advance();
                return inner;
            }
            throw Failure{token.offset, "expected a value (a number, a name or '('), but found " +
                                            token_text(token)};
        case Token::Type::name:
            return name();
        }
        throw Failure{token.offset, "unexpected " + token_text(token)};
    }

    std::size_t name() {
        const Token& token = advance();
        if (is_word_operator(token.text)) {
            throw Failure{token.offset,
                          "expected a value, but found '" + std::string(token.text) + "'" +
                              (token.text == "not"
                                   ? "; put a negation in parentheses here, as in 1 - (not a)"
                                   : "")};
        }
        if (!scalars_.empty() && token.text != "pi") {
            for (std::size_t i = 0; i < scalars_.size(); ++i) {
                if (scalars_[i] == token.text) {
                    Node node;
                    node.offset = token.offset;
                    node.scalar = i;
                    return add(std::move(node));
                }
            }
            const auto* function = find_function(token.text);
            if (!function || function->kind != Node::Kind::operation) {
                throw Failure{token.offset,
                              "unknown scalar or function '" + std::string(token.text) + "'"};
            }
        }
        if (token.text == image_word) {
            return reference(token);
        }
        if (const FunctionName* function = find_function(token.text)) {
            return call(token, *function);
        }
        if (const ValueName* value = find_value(token.text)) {
            if (value->input == Input::x || value->input == Input::y ||
                (value->kind == Node::Kind::constant && value->constant != Constant::pi)) {
                expression_.uses_position_ = true;
            }
            if (at_symbol("(")) {
                throw Failure{peek().offset,
                              "'" + std::string(token.text) +
                                  "' is a value, not a function; write an operator such as * "
                                  "before the '('"};
            }
            Node node;
            node.kind = value->kind;
            node.offset = token.offset;
            node.input = value->input;
            node.constant = value->constant;
            return add(std::move(node));
        }
        const std::string lower = lower_case(token.text);
        if (lower != token.text &&
            (find_value(lower) != nullptr || find_function(lower) != nullptr ||
             is_word_operator(lower) || lower == image_word)) {
            throw Failure{token.offset, "names are written in lower case: write '" + lower +
                                            "' instead of '" + std::string(token.text) + "'"};
        }
        throw Failure{token.offset,
                      "'" + std::string(token.text) +
                          "' is not a name of this language; use v for the sample of the "
                          "channel, r, g and b for the colour channels, x, y, width, height or "
                          "pi, a function such as sqrt(v), min(a, b) or median(v), or "
                          "image(\"name\") for another image"};
    }

    /// image("name") or image("name", channel), after the word image.
    std::size_t reference(const Token& word) {
        if (!at_symbol("(")) {
            throw Failure{peek().offset, "'image' names another image; write its name in "
                                         "quotation marks in parentheses after it, as in "
                                         "image(\"Ha\")"};
        }
        const std::size_t open = advance().offset;
        const Token& quoted = peek();
        if (quoted.type != Token::Type::quoted) {
            throw Failure{quoted.offset, "'image' takes the name of an image in quotation marks, "
                                         "as in image(\"Ha\"), but found " +
                                             token_text(quoted)};
        }
        advance();
        if (quoted.value.empty()) {
            throw Failure{quoted.offset, "the name of the image is empty; write the name of an "
                                         "open image between the quotation marks"};
        }
        Node node;
        node.kind = Node::Kind::reference;
        node.offset = word.offset;
        if (at_symbol(",")) {
            advance();
            const Token& channel = peek();
            const ValueName* value =
                channel.type == Token::Type::name ? find_value(channel.text) : nullptr;
            if (value == nullptr ||
                (value->input != Input::red && value->input != Input::green &&
                 value->input != Input::blue) ||
                value->kind != Node::Kind::input) {
                throw Failure{channel.offset, "the channel of an image is r, g or b, but found " +
                                                  token_text(channel)};
            }
            advance();
            node.channel = value->input;
        }
        if (!at_symbol(")")) {
            throw Failure{peek().offset, "expected ')' to close the '(' " +
                                             position_text(text_, open) +
                                             " of 'image', or ', r', ', g' or ', b' for a "
                                             "channel, but found " +
                                             token_text(peek())};
        }
        advance();
        auto& names = expression_.image_names_;
        const auto found = std::find(names.begin(), names.end(), quoted.value);
        node.image = static_cast<std::size_t>(found - names.begin());
        if (found == names.end()) {
            names.push_back(quoted.value);
            expression_.image_statistics_.push_back(false);
        }
        return add(std::move(node));
    }

    std::size_t call(const Token& name, const FunctionName& function) {
        const std::string label = "'" + std::string(name.text) + "'";
        if (!at_symbol("(")) {
            throw Failure{peek().offset, label +
                                             " is a function; write its arguments in "
                                             "parentheses after it, as in " +
                                             std::string(name.text) + "(v)"};
        }
        const std::size_t open = advance().offset;
        const Level level(*this, open);
        std::vector<std::size_t> arguments;
        const std::size_t first_argument = peek().offset;
        if (at_symbol(")")) {
            throw Failure{peek().offset,
                          label + " needs " +
                              (function.arguments == 0
                                   ? "at least " + arguments_text(function.minimum_arguments)
                                   : arguments_text(function.arguments))};
        }
        while (true) {
            arguments.push_back(either());
            if (at_symbol(",")) {
                advance();
                continue;
            }
            if (at_symbol(")")) {
                advance();
                break;
            }
            throw Failure{peek().offset, "expected ',' or ')' in the arguments of " + label +
                                             " (opened " + position_text(text_, open) +
                                             "), but found " + token_text(peek())};
        }
        const std::size_t given = arguments.size();
        if ((function.arguments != 0 && given != function.arguments) ||
            given < function.minimum_arguments) {
            throw Failure{name.offset,
                          label + " takes " +
                              (function.arguments == 0
                                   ? "at least " + arguments_text(function.minimum_arguments)
                                   : arguments_text(function.arguments)) +
                              ", but " + count_text(given) + (given == 1 ? " is" : " are") +
                              " given"};
        }
        switch (function.kind) {
        case Node::Kind::statistic: {
            const Node& argument = expression_.nodes_[arguments.front()];
            const bool channel = argument.kind == Node::Kind::input &&
                                 (argument.input == Input::value || argument.input == Input::red ||
                                  argument.input == Input::green || argument.input == Input::blue);
            if (!channel && argument.kind != Node::Kind::reference) {
                throw Failure{first_argument, label + " takes the name of a channel (v, r, g or "
                                                      "b) or an image, as in image(\"Ha\")"};
            }
            // The argument names a channel or an image; it stays in the tree for that and for
            // its position.
            Node node;
            node.kind = Node::Kind::statistic;
            node.statistic = function.statistic;
            node.offset = name.offset;
            node.children = {arguments.front()};
            if (channel) {
                expression_.uses_statistics_ = true;
            } else {
                expression_.image_statistics_[argument.image] = true;
            }
            return add(std::move(node));
        }
        case Node::Kind::by_channel: {
            if (!expression_.channel_values_) {
                expression_.channel_values_ = arguments.size();
            }
            Node node;
            node.kind = Node::Kind::by_channel;
            node.offset = name.offset;
            node.children = std::move(arguments);
            return add(std::move(node));
        }
        default:
            break;
        }
        if (function.operation == Operation::minimum || function.operation == Operation::maximum) {
            // min(a, b, c) = min(min(a, b), c).
            std::size_t result = arguments[0];
            for (std::size_t k = 1; k < arguments.size(); ++k) {
                result = operation(function.operation, name.offset, {result, arguments[k]});
            }
            return result;
        }
        return operation(function.operation, name.offset, std::move(arguments));
    }

    std::string_view text_;
    std::vector<Token> tokens_;
    Expression& expression_;
    std::span<const std::string_view> scalars_;
    std::size_t position_ = 0;
    std::size_t depth_ = 0;
};

std::variant<Expression, ExpressionError>
Expression::parse(std::string_view text, std::span<const std::string_view> scalars) {
    if (text.size() > maximum_length) {
        return ExpressionError{maximum_length, "the expression is longer than " +
                                                   count_text(maximum_length) + " bytes"};
    }
    Expression expression;
    try {
        Parser parser(text, expression, scalars);
        parser.parse();
    } catch (const Failure& failure) {
        return ExpressionError{failure.offset, failure.message};
    }
    return expression;
}

std::vector<bool> Expression::reachable(std::size_t channel) const {
    std::vector<bool> needed(nodes_.size(), false);
    needed[root_] = true;
    // Operands come before the nodes that use them, so one pass from the root down suffices.
    for (std::size_t i = root_ + 1; i-- > 0;) {
        if (!needed[i]) {
            continue;
        }
        const Node& node = nodes_[i];
        if (node.kind == Node::Kind::statistic) {
            continue;
        }
        if (node.kind == Node::Kind::by_channel) {
            if (channel < node.children.size()) {
                needed[node.children[channel]] = true;
            }
            continue;
        }
        for (const std::size_t child : node.children) {
            needed[child] = true;
        }
    }
    return needed;
}

// --- Compiler ---------------------------------------------------------------------------------

namespace {

std::string channels_text(std::size_t count) {
    return count_text(count) + (count == 1 ? " channel" : " channels");
}

std::string_view channel_name(Input input) {
    return input == Input::red ? "r" : input == Input::green ? "g" : "b";
}

/// The channel an input names in an environment, or a failure for r, g or b in an image without
/// three channels, or v in an image whose channels the result cannot take. Nothing for x and y.
std::optional<std::size_t> channel_of(Input input, std::size_t channel,
                                      const Environment& environment, std::size_t offset) {
    const std::size_t source = environment.source_channels();
    switch (input) {
    case Input::value:
        if (source == environment.channels) {
            return channel;
        }
        if (source == 1) {
            return 0;
        }
        throw Failure{offset, "v is a sample of the image computed from, which has " +
                                  channels_text(source) + ", and the result has " +
                                  channels_text(environment.channels) +
                                  "; write r, g or b for one of its channels"};
    case Input::red:
    case Input::green:
    case Input::blue:
        if (source != 3) {
            throw Failure{offset, std::string(channel_name(input)) +
                                      " needs a colour image with 3 channels, but this image has " +
                                      channels_text(source) +
                                      "; write v for the sample of each channel"};
        }
        return static_cast<std::size_t>(input) - static_cast<std::size_t>(Input::red);
    case Input::x:
    case Input::y:
    case Input::image:
        break;
    }
    return std::nullopt;
}

/// image("name", r) for a channel name.
std::string channel_reference(std::string_view name, std::string_view channel) {
    std::string text = image_reference(name);
    text.insert(text.size() - 1, ", " + std::string(channel));
    return text;
}

/// The channel of another image that a reference reads for a channel of the result, or a
/// failure where the image does not have it.
std::size_t reference_channel(const Node& node, const std::string& name, std::size_t channels,
                              std::size_t channel, std::size_t result_channels) {
    if (node.channel != Input::value) {
        if (channels != 3) {
            throw Failure{node.offset, channel_reference(name, channel_name(node.channel)) +
                                           " needs a colour image with 3 channels, but " + name +
                                           " has " + channels_text(channels) + "; write " +
                                           image_reference(name) +
                                           (channels == 1 ? " for its one channel" : "")};
        }
        return static_cast<std::size_t>(node.channel) - static_cast<std::size_t>(Input::red);
    }
    if (channels == result_channels) {
        return channel;
    }
    if (channels == 1) {
        return 0;
    }
    throw Failure{node.offset, name + " has " + channels_text(channels) + ", and the result " +
                                   channels_text(result_channels) +
                                   "; name one of its channels, as in " +
                                   channel_reference(name, "r")};
}

double constant_value(Constant constant, const Environment& environment) {
    switch (constant) {
    case Constant::width:
        return static_cast<double>(environment.width);
    case Constant::height:
        return static_cast<double>(environment.height);
    case Constant::pi:
        break;
    }
    return 3.141592653589793238462643383279502884;
}

/// The other image a reference names; a failure where the environment lacks it.
const ReferencedImage& referenced(const Node& node, const Environment& environment,
                                  const std::vector<std::string>& names) {
    if (node.image >= environment.images.size()) {
        throw Failure{node.offset, "no image was given for " + names[node.image]};
    }
    return environment.images[node.image];
}

double statistic_value(const Node& node, const Node& argument, std::size_t channel,
                       const Environment& environment, const std::vector<std::string>& names) {
    const std::vector<ChannelStatistics>* all = &environment.statistics;
    std::size_t index = 0;
    if (argument.kind == Node::Kind::reference) {
        const ReferencedImage& image = referenced(argument, environment, names);
        index = reference_channel(argument, names[argument.image], image.channels, channel,
                                  environment.channels);
        all = &image.statistics;
    } else {
        index = *channel_of(argument.input, channel, environment, argument.offset);
    }
    if (index >= all->size()) {
        return not_a_number;
    }
    const ChannelStatistics& statistics = (*all)[index];
    switch (node.statistic) {
    case Statistic::median:
        return statistics.median;
    case Statistic::mean:
        return statistics.mean;
    case Statistic::mad:
        return statistics.mad;
    case Statistic::noise:
        return mad_to_standard_deviation * statistics.mad;
    case Statistic::stddev:
        return statistics.standard_deviation;
    case Statistic::lowest:
        return statistics.minimum;
    case Statistic::highest:
        return statistics.maximum;
    }
    return not_a_number;
}

void check_by_channel(const Node& node, const Environment& environment) {
    if (node.children.size() != environment.channels) {
        throw Failure{node.offset, "'by_channel' has " + count_text(node.children.size()) +
                                       (node.children.size() == 1 ? " value" : " values") +
                                       ", but the image has " + count_text(environment.channels) +
                                       (environment.channels == 1 ? " channel" : " channels") +
                                       "; give one value per channel"};
    }
}

} // namespace

class Compiler {
  public:
    Compiler(const std::vector<Node>& nodes, std::size_t root, const Environment& environment,
             std::size_t channel, const std::vector<std::string>& names)
        : nodes_(nodes), root_(root), environment_(environment), channel_(channel), names_(names) {}

    Program compile(const std::vector<bool>& needed) {
        std::vector<Program::Operand> results(nodes_.size());
        for (std::size_t i = 0; i <= root_; ++i) {
            if (!needed[i]) {
                continue;
            }
            results[i] = node_result(nodes_[i], results);
        }
        program_.result_ = results[root_];
        return std::move(program_);
    }

  private:
    using Operand = Program::Operand;

    Operand constant(double value) {
        program_.constants_.push_back(value);
        return Operand{true, static_cast<std::uint32_t>(program_.constants_.size() - 1)};
    }

    [[nodiscard]] double value_of(const Operand& operand) const {
        return program_.constants_[operand.index];
    }

    /// Whether an operand is a register that holds an intermediate result, not an input.
    [[nodiscard]] bool temporary(const Operand& operand) const {
        return !operand.constant && std::none_of(program_.inputs_.begin(), program_.inputs_.end(),
                                                 [&](const Program::InputRegister& input) {
                                                     return input.index == operand.index;
                                                 });
    }

    std::uint32_t allocate() {
        if (!free_.empty()) {
            const std::uint32_t index = free_.back();
            free_.pop_back();
            return index;
        }
        return static_cast<std::uint32_t>(program_.registers_++);
    }

    void release(const Operand& operand) {
        if (temporary(operand)) {
            free_.push_back(operand.index);
        }
    }

    Operand input_register(Input input, std::size_t image, std::size_t channel) {
        const auto image_index = static_cast<std::uint32_t>(image);
        const auto channel_index = static_cast<std::uint32_t>(channel);
        for (const auto& known : program_.inputs_) {
            if (known.input == input && known.image == image_index &&
                known.channel == channel_index) {
                return Operand{false, known.index};
            }
        }
        const auto index = static_cast<std::uint32_t>(program_.registers_++);
        program_.inputs_.push_back(
            Program::InputRegister{input, index, image_index, channel_index});
        return Operand{false, index};
    }

    /// The register a result goes to: a temporary operand's, or a new one; the other temporary
    /// operands are released.
    std::uint32_t target_for(const std::vector<Operand>& operands) {
        std::optional<std::uint32_t> target;
        for (const Operand& operand : operands) {
            if (!target && temporary(operand)) {
                target = operand.index;
            } else {
                release(operand);
            }
        }
        return target ? *target : allocate();
    }

    Operand in_register(const Operand& operand) {
        if (!operand.constant) {
            return operand;
        }
        const std::uint32_t index = allocate();
        program_.code_.push_back(Program::Instruction{Operation::fill, index, operand, {}, {}});
        return Operand{false, index};
    }

    Operand node_result(const Node& node, const std::vector<Operand>& results) {
        switch (node.kind) {
        case Node::Kind::number:
            return constant(node.number);
        case Node::Kind::constant:
            return constant(constant_value(node.constant, environment_));
        case Node::Kind::input:
            return input_register(
                node.input, 0,
                channel_of(node.input, channel_, environment_, node.offset).value_or(0));
        case Node::Kind::reference: {
            const ReferencedImage& image = referenced(node, environment_, names_);
            return input_register(Input::image, node.image,
                                  reference_channel(node, names_[node.image], image.channels,
                                                    channel_, environment_.channels));
        }
        case Node::Kind::statistic:
            return constant(statistic_value(node, nodes_[node.children.front()], channel_,
                                            environment_, names_));
        case Node::Kind::by_channel:
            check_by_channel(node, environment_);
            return results[node.children[channel_]];
        case Node::Kind::operation:
            break;
        }
        std::vector<Operand> operands;
        for (const std::size_t child : node.children) {
            operands.push_back(results[child]);
        }
        const bool all_constant = std::all_of(operands.begin(), operands.end(),
                                              [](const Operand& o) { return o.constant; });
        const auto value = [&](std::size_t k) {
            return k < operands.size() && operands[k].constant ? value_of(operands[k]) : 0.0;
        };
        if (all_constant) {
            return constant(apply_operation(node.operation, value(0), value(1), value(2)));
        }
        if (node.operation == Operation::select && operands[0].constant) {
            // A constant condition chooses its branch here.
            const double condition = value(0);
            release(operands[1]);
            release(operands[2]);
            if (std::isnan(condition)) {
                return constant(not_a_number);
            }
            const Operand chosen = condition != 0.0 ? operands[1] : operands[2];
            if (temporary(chosen)) {
                // Released above; take it back.
                free_.erase(std::find(free_.begin(), free_.end(), chosen.index));
            }
            return chosen;
        }
        if (operands.size() == 3) {
            for (Operand& operand : operands) {
                operand = in_register(operand);
            }
        }
        const std::uint32_t target = target_for(operands);
        Program::Instruction instruction{node.operation, target, operands[0], {}, {}};
        if (operands.size() > 1) {
            instruction.b = operands[1];
        }
        if (operands.size() > 2) {
            instruction.c = operands[2];
        }
        program_.code_.push_back(instruction);
        return Operand{false, target};
    }

    const std::vector<Node>& nodes_;
    std::size_t root_;
    const Environment& environment_;
    std::size_t channel_;
    const std::vector<std::string>& names_;
    Program program_;
    std::vector<std::uint32_t> free_;
};

std::variant<Program, ExpressionError> Expression::compile(const Environment& environment,
                                                           std::size_t channel) const {
    try {
        Compiler compiler(nodes_, root_, environment, channel, image_names_);
        return compiler.compile(reachable(channel));
    } catch (const Failure& failure) {
        return ExpressionError{failure.offset, failure.message};
    }
}

std::optional<ExpressionError> Expression::image_mistake(std::size_t image, std::size_t channels,
                                                         std::size_t result_channels) const {
    try {
        for (const Node& node : nodes_) {
            if (node.kind == Node::Kind::reference && node.image == image) {
                for (std::size_t channel = 0; channel < std::max<std::size_t>(1, result_channels);
                     ++channel) {
                    static_cast<void>(reference_channel(node, image_names_[image], channels,
                                                        channel, result_channels));
                }
            }
        }
    } catch (const Failure& failure) {
        return ExpressionError{failure.offset, failure.message};
    }
    return std::nullopt;
}

std::string image_reference(std::string_view name) {
    std::string text = "image(\"";
    for (const char c : name) {
        text += c;
        if (c == '"') {
            text += '"';
        }
    }
    return text + "\")";
}

double Expression::evaluate(const Environment& environment, std::size_t channel,
                            const std::array<double, 6>& inputs,
                            const std::vector<std::vector<double>>& images,
                            std::span<const double> scalars) const {
    const std::vector<bool> needed = reachable(channel);
    std::vector<double> values(nodes_.size(), not_a_number);
    for (std::size_t i = 0; i <= root_; ++i) {
        if (!needed[i]) {
            continue;
        }
        const Node& node = nodes_[i];
        switch (node.kind) {
        case Node::Kind::number:
            values[i] = node.scalar
                            ? (*node.scalar < scalars.size() ? scalars[*node.scalar] : not_a_number)
                            : node.number;
            break;
        case Node::Kind::constant:
            values[i] = constant_value(node.constant, environment);
            break;
        case Node::Kind::input:
            values[i] = inputs[static_cast<std::size_t>(node.input)];
            break;
        case Node::Kind::reference: {
            const ReferencedImage& image = referenced(node, environment, image_names_);
            const std::size_t read = reference_channel(
                node, image_names_[node.image], image.channels, channel, environment.channels);
            values[i] = node.image < images.size() && read < images[node.image].size()
                            ? images[node.image][read]
                            : not_a_number;
            break;
        }
        case Node::Kind::statistic:
            values[i] = statistic_value(node, nodes_[node.children.front()], channel, environment,
                                        image_names_);
            break;
        case Node::Kind::by_channel:
            values[i] = values[node.children[channel]];
            break;
        case Node::Kind::operation: {
            std::array<double, 3> operands{0.0, 0.0, 0.0};
            for (std::size_t k = 0; k < node.children.size(); ++k) {
                operands[k] = values[node.children[k]];
            }
            values[i] = apply_operation(node.operation, operands[0], operands[1], operands[2]);
            break;
        }
        }
    }
    return values[root_];
}

// --- Running ----------------------------------------------------------------------------------

std::optional<Program::InputRegister> Program::copied_input() const {
    if (result_.constant || !code_.empty()) {
        return std::nullopt;
    }
    for (const InputRegister& input : inputs_) {
        if (input.index == result_.index) {
            return input;
        }
    }
    return std::nullopt;
}

namespace {

/// A row of a register, or a constant that stands for a row of equal values.
struct Row {
    const double* values;
    double operator[](std::size_t i) const { return values[i]; }
};

struct Same {
    double value;
    double operator[](std::size_t /*i*/) const { return value; }
};

template <typename A, typename F> void each(double* target, A a, std::size_t count, F function) {
    for (std::size_t i = 0; i < count; ++i) {
        target[i] = function(a[i]);
    }
}

template <typename A, typename B, typename F>
void each(double* target, A a, B b, std::size_t count, F function) {
    for (std::size_t i = 0; i < count; ++i) {
        target[i] = function(a[i], b[i]);
    }
}

void run_unary(Operation operation, double* target, Row a, std::size_t count) {
    switch (operation) {
    case Operation::negate:
        each(target, a, count, [](double x) { return -x; });
        return;
    case Operation::absolute:
        each(target, a, count, [](double x) { return std::abs(x); });
        return;
    case Operation::square_root:
        each(target, a, count, [](double x) { return std::sqrt(x); });
        return;
    default:
        each(target, a, count,
             [operation](double x) { return apply_operation(operation, x, 0.0, 0.0); });
        return;
    }
}

template <typename A, typename B>
void run_binary(Operation operation, double* target, A a, B b, std::size_t count) {
    switch (operation) {
    case Operation::add:
        each(target, a, b, count, [](double x, double y) { return x + y; });
        return;
    case Operation::subtract:
        each(target, a, b, count, [](double x, double y) { return x - y; });
        return;
    case Operation::multiply:
        each(target, a, b, count, [](double x, double y) { return x * y; });
        return;
    case Operation::divide:
        each(target, a, b, count, [](double x, double y) { return x / y; });
        return;
    case Operation::minimum:
        each(target, a, b, count, minimum_of);
        return;
    case Operation::maximum:
        each(target, a, b, count, maximum_of);
        return;
    default:
        each(target, a, b, count,
             [operation](double x, double y) { return apply_operation(operation, x, y, 0.0); });
        return;
    }
}

} // namespace

const double* Program::run(double* registers, std::size_t stride, std::size_t count) const {
    if (result_.constant) {
        return nullptr;
    }
    const auto row = [&](std::uint32_t index) { return registers + index * stride; };
    for (const Instruction& instruction : code_) {
        double* target = row(instruction.target);
        const Operand& a = instruction.a;
        const Operand& b = instruction.b;
        switch (operand_count(instruction.operation)) {
        case 1:
            if (instruction.operation == Operation::fill) {
                std::fill(target, target + count, constants_[a.index]);
            } else {
                run_unary(instruction.operation, target, Row{row(a.index)}, count);
            }
            break;
        case 2:
            if (a.constant) {
                run_binary(instruction.operation, target, Same{constants_[a.index]},
                           Row{row(b.index)}, count);
            } else if (b.constant) {
                run_binary(instruction.operation, target, Row{row(a.index)},
                           Same{constants_[b.index]}, count);
            } else {
                run_binary(instruction.operation, target, Row{row(a.index)}, Row{row(b.index)},
                           count);
            }
            break;
        default: {
            const double* first = row(a.index);
            const double* second = row(b.index);
            const double* third = row(instruction.c.index);
            for (std::size_t i = 0; i < count; ++i) {
                target[i] = apply_operation(instruction.operation, first[i], second[i], third[i]);
            }
            break;
        }
        }
    }
    return row(result_.index);
}

} // namespace starbench::detail::pixel_math
