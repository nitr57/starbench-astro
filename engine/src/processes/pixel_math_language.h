// SPDX-License-Identifier: GPL-3.0-or-later

// The expression language of pixel_math: parsing, checking, and a compiled form that is evaluated
// over rows of samples.
//
// Grammar (lowest precedence first; spaces, tabs and line breaks separate tokens):
//
//   expression := either
//   either     := both { "or" both }
//   both       := negation { "and" negation }
//   negation   := "not" negation | comparison
//   comparison := sum [ ( "<" | "<=" | ">" | ">=" | "==" | "!=" ) sum ]
//   sum        := product { ( "+" | "-" ) product }
//   product    := signed { ( "*" | "/" ) signed }
//   signed     := ( "-" | "+" ) signed | power
//   power      := primary [ "^" signed ]
//   primary    := number | name | name "(" expression { "," expression } ")" | "(" expression ")"
//               | "image" "(" quoted [ "," channel ] ")"
//   number     := digits [ "." [ digits ] ] [ exponent ] | "." digits [ exponent ]
//   exponent   := ( "e" | "E" ) [ "+" | "-" ] digits
//   quoted     := '"' { any character but '"' and line breaks | '""' } '"'
//   channel    := "r" | "g" | "b"
//
// So -2^2 is -4, 2^-1 is 0.5 and 2^3^2 is 2^9; a comparison cannot be followed by another one.
//
// Other images. image("name") is the sample of another image at the same pixel: the image of
// that name, which the caller gives (ExecutionContext::images). The name is written between
// double quotation marks, a quotation mark in it doubled (image("a ""b""") names a "b"), and may
// hold any other character, spaces and brackets included, but no line break. image("name", r)
// (or g, b) is one channel of a colour image. Without a channel, an image with as many channels
// as the result gives the channel being computed, and a grey image (one channel) gives its one
// channel to every channel of the result, as the layers of a document take a grey image; an
// image with another number of channels is a mistake that asks for a channel. The same rule
// maps v where the result has more channels than the image computed from (a new image, see
// Environment). The statistics take an image as their argument as well: median(image("Ha")).
// Coordinates are those of the image computed from; the other images have its width and height.
//
// Names of values: v (the sample of the channel being computed), r, g and b (the red, green and
// blue samples of the same pixel; colour images only), x and y (the column and row of the pixel,
// from 0 at the top left), width and height (of the image), pi. Functions: abs, sqrt, exp, log
// (natural), log10, floor, ceil, round (halves away from 0), asinh, pow(a, b), min and max (two
// or more arguments), clamp(a, low, high) = min(max(a, low), high), mix(a, b, t) = a + (b - a) t,
// if(condition, then, otherwise), finite(a), by_channel(a, b, ...) (the argument of the channel
// being computed: one per channel), and the statistics of a channel of the input image, whose
// argument is a channel name (v, r, g or b): median, mean, mad (median absolute deviation), noise
// (1.4826 mad), stddev, lowest and highest. Names are written in lower case.
//
// Arithmetic is in double precision (IEEE 754 binary64): + - * / and sqrt are correctly rounded
// and the same on every platform; a division by 0 gives an infinity of the sign of the quotient,
// and 0/0 NaN. The other functions are those of the C++ standard library (std::exp, std::log,
// std::pow, ...): sqrt, log and pow of arguments outside their domain give NaN, log(0) gives
// -infinity, and their last bit may differ between standard libraries. A comparison gives 1 or 0;
// "and", "or", "not" and "if" take any number other than 0 as true. NaN propagates: an operation
// with a NaN operand gives NaN, comparisons and logic included (a NaN condition makes "if" NaN),
// except finite(a), which gives 0 for NaN and the infinities and 1 otherwise. A NaN in the branch
// "if" does not take, or in the arguments of by_channel for other channels, does not matter. min
// and max give NaN if an argument is NaN. The value of every sample depends on that sample's inputs
// alone, so the result does not depend on the order or the number of threads.

#pragma once

#include <starbench/statistics.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace starbench::detail::pixel_math {

/// Most bytes of an expression.
inline constexpr std::size_t maximum_length = 4000;

/// Most levels of nesting (parentheses, function arguments and operators on operands), which
/// bounds the depth of recursion of the parser.
inline constexpr std::size_t maximum_depth = 100;

/// A mistake in an expression.
struct ExpressionError {
    /// Byte offset of the mistake in the expression; its length for a mistake at the end.
    std::size_t offset = 0;
    /// What is wrong and, where it helps, what was expected, without the position.
    std::string message;
};

/// The character number (counted from 1, a UTF-8 sequence as one character) at a byte offset.
[[nodiscard]] std::size_t character_number(std::string_view text, std::size_t offset);

/// "at character 7" or "at the end".
[[nodiscard]] std::string position_text(std::string_view text, std::size_t offset);

/// The groups of the reference of the language.
enum class ReferenceGroup : std::uint8_t { values, images, functions, statistics, operators };

/// An entry of the reference: a name of a value, a function, a statistic or an operator, how it
/// is written and what it means.
struct ReferenceEntry {
    ReferenceGroup group = ReferenceGroup::values;
    std::string_view usage;
    std::string_view help;
};

/// Every name of a value, function and statistic the parser knows, from the tables it reads names
/// from, and the operators, grouped in that order: the reference a user interface shows.
[[nodiscard]] std::vector<ReferenceEntry> reference();

/// Values that come from the images for every pixel: the samples of the image computed from, the
/// position, and (image) a channel of another image.
enum class Input : std::uint8_t { value, red, green, blue, x, y, image };

/// Operations of the compiled form.
enum class Operation : std::uint8_t {
    // Unary.
    negate,
    absolute,
    square_root,
    exponential,
    logarithm,
    logarithm_10,
    floor,
    ceil,
    round,
    asinh,
    logical_not,
    is_finite,
    // Binary.
    add,
    subtract,
    multiply,
    divide,
    power,
    minimum,
    maximum,
    less,
    less_equal,
    greater,
    greater_equal,
    equal,
    not_equal,
    logical_and,
    logical_or,
    // Ternary.
    select,
    clamp,
    mix,
    // Fills a register with a constant.
    fill,
};

/// The statistics an expression can ask for.
enum class Statistic : std::uint8_t { median, mean, mad, noise, stddev, lowest, highest };

/// Names of numbers that are the same for every pixel.
enum class Constant : std::uint8_t { width, height, pi };

/// A node of the syntax tree. Nodes are stored in the order the parser completes them, so the
/// operands of a node come before it: going through the nodes in order evaluates the tree
/// without recursion.
struct Node {
    enum class Kind : std::uint8_t {
        number,
        input,
        constant,
        operation,
        statistic,
        by_channel,
        reference
    };
    Kind kind = Kind::number;
    /// Byte offset of the node's token in the text, for messages.
    std::size_t offset = 0;
    double number = 0.0;
    /// In scalar expressions this number comes from the caller at evaluation time.
    std::optional<std::size_t> scalar;
    Input input = Input::value;
    Constant constant = Constant::pi;
    Operation operation = Operation::add;
    Statistic statistic = Statistic::median;
    /// For a reference: the index of the image in Expression::image_names, and the channel
    /// named (Input::red, green or blue), or Input::value for none.
    std::size_t image = 0;
    Input channel = Input::value;
    /// Operands; for a statistic, the channel name as an input node or a reference.
    std::vector<std::size_t> children;
};

/// Another image an expression reads, as far as compiling needs it.
struct ReferencedImage {
    std::size_t channels = 1;
    /// The statistics of every channel; needed only for the images whose statistics the
    /// expression asks for (Expression::uses_statistics_of).
    std::vector<ChannelStatistics> statistics;
};

/// The image an expression is evaluated on.
struct Environment {
    /// The channels of the result.
    std::size_t channels = 1;
    std::size_t width = 1;
    std::size_t height = 1;
    /// The statistics of every channel of the input; needed only by expressions that use them.
    std::vector<ChannelStatistics> statistics;
    /// The channels of the image computed from (v, r, g, b); 0 for as many as the result has.
    /// A result with more channels (a new image) takes a grey input in every channel.
    std::size_t input_channels = 0;
    /// The other images, in the order of Expression::image_names; compile and evaluate need one
    /// for every image the expression names.
    std::vector<ReferencedImage> images = {};

    [[nodiscard]] std::size_t source_channels() const noexcept {
        return input_channels == 0 ? channels : input_channels;
    }
};

/// A program for one channel: the expression compiled for that channel of an environment.
///
/// Registers are rows of doubles. The inputs are loaded into their registers, then the
/// instructions run one after the other, each over all samples of the rows, and the result is a
/// register or a constant.
class Program {
  public:
    /// An operand: a register or a constant.
    struct Operand {
        bool constant = false;
        std::uint32_t index = 0;
    };

    struct Instruction {
        Operation operation = Operation::add;
        std::uint32_t target = 0;
        Operand a;
        Operand b;
        Operand c;
    };

    /// The registers that receive the inputs, with the channel of the image they read (for v
    /// the channel of the input that the channel being computed takes, for r, g and b the
    /// channels 0, 1 and 2, for Input::image the channel of the other image, whose index in
    /// Expression::image_names is image). The channel means nothing for x and y.
    struct InputRegister {
        Input input = Input::value;
        std::uint32_t index = 0;
        std::uint32_t image = 0;
        std::uint32_t channel = 0;
    };

    [[nodiscard]] const std::vector<InputRegister>& inputs() const noexcept { return inputs_; }
    [[nodiscard]] std::size_t register_count() const noexcept { return registers_; }
    [[nodiscard]] const std::vector<Instruction>& instructions() const noexcept { return code_; }

    /// Whether the result is the same for every sample; then constant_result is it.
    [[nodiscard]] bool constant() const noexcept { return result_.constant; }
    [[nodiscard]] double constant_result() const { return constants_[result_.index]; }

    /// The input the result is, unchanged, if the program is no more than that (as for v,
    /// by_channel(g, r, b) or image("Ha")); then the samples can be copied bit for bit.
    [[nodiscard]] std::optional<InputRegister> copied_input() const;

    /// Runs the instructions on registers of count doubles each, laid out one after the other
    /// (register i starts at registers + i * stride), with the inputs loaded. Returns the start
    /// of the result's register; for a constant program nothing is run and nullptr returned.
    const double* run(double* registers, std::size_t stride, std::size_t count) const;

  private:
    friend class Compiler;

    std::vector<Instruction> code_;
    std::vector<double> constants_;
    std::vector<InputRegister> inputs_;
    std::size_t registers_ = 0;
    Operand result_;
};

/// A parsed expression whose names and numbers of arguments are checked.
class Expression {
  public:
    /// Parses and checks text. The result is the expression or the first mistake.
    [[nodiscard]] static std::variant<Expression, ExpressionError>
    parse(std::string_view text, std::span<const std::string_view> scalars = {});

    /// Whether the expression asks for statistics of the image computed from.
    [[nodiscard]] bool uses_statistics() const noexcept { return uses_statistics_; }

    /// The names of the other images the expression reads, each once, in the order they first
    /// appear.
    [[nodiscard]] const std::vector<std::string>& image_names() const noexcept {
        return image_names_;
    }

    /// Whether the expression asks for statistics of the other image at an index of
    /// image_names.
    [[nodiscard]] bool uses_statistics_of(std::size_t image) const {
        return image < image_statistics_.size() && image_statistics_[image];
    }

    /// Whether a sample of the result can depend on more than the samples of the same pixel of
    /// the image computed from: on the position (x, y), the size (width, height), statistics,
    /// or other images.
    [[nodiscard]] bool measures_image() const noexcept {
        return uses_statistics_ || uses_position_ || !image_names_.empty();
    }

    /// The number of values of by_channel, the first where the expression has it more than
    /// once; nothing where it has none.
    [[nodiscard]] std::optional<std::size_t> channel_values() const noexcept {
        return channel_values_;
    }

    /// The first mistake in the references to the other image at an index of image_names when
    /// it has the given channels and the result result_channels: a channel named in an image
    /// without three, or none named in an image with neither one channel nor as many as the
    /// result. Nothing where they fit.
    [[nodiscard]] std::optional<ExpressionError>
    image_mistake(std::size_t image, std::size_t channels, std::size_t result_channels) const;

    /// Compiles the expression for one channel of an environment. A mistake that depends on the
    /// images (r, g or b in an image without three channels, by_channel with another number of
    /// arguments than channels, a channel another image does not have) is returned as an error.
    [[nodiscard]] std::variant<Program, ExpressionError> compile(const Environment& environment,
                                                                 std::size_t channel) const;

    /// Evaluates the expression for one sample, node by node, in the same arithmetic as the
    /// compiled form, with the inputs in the order of Input (v as the sample the channel takes)
    /// and the samples of the other images, images[image][channel]; for tests. The environment
    /// must be one that compile accepts.
    [[nodiscard]] double evaluate(const Environment& environment, std::size_t channel,
                                  const std::array<double, 6>& inputs,
                                  const std::vector<std::vector<double>>& images = {},
                                  std::span<const double> scalars = {}) const;

    [[nodiscard]] const std::vector<Node>& nodes() const noexcept { return nodes_; }

  private:
    friend class Parser;

    /// Which nodes the value for a channel depends on: by_channel takes only the argument of
    /// the channel, a statistic none (its argument names a channel, it is not a value).
    [[nodiscard]] std::vector<bool> reachable(std::size_t channel) const;

    std::vector<Node> nodes_;
    std::size_t root_ = 0;
    bool uses_statistics_ = false;
    bool uses_position_ = false;
    std::vector<std::string> image_names_;
    /// For each image of image_names_: whether its statistics are asked for.
    std::vector<bool> image_statistics_;
    std::optional<std::size_t> channel_values_;
};

/// The text that names an image in an expression: image("name"), with a quotation mark in the
/// name doubled.
[[nodiscard]] std::string image_reference(std::string_view name);

/// The operation of one sample, as the compiled form computes it; the scalar reference for
/// constant folding and tests. Unary operations ignore b and c, binary ones c.
[[nodiscard]] double apply_operation(Operation operation, double a, double b, double c);

} // namespace starbench::detail::pixel_math
