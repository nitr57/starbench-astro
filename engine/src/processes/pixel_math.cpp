// SPDX-License-Identifier: GPL-3.0-or-later

// pixel_math: computes every sample of the image from an expression the user writes.
//
// The language, its arithmetic and its treatment of NaN are described in pixel_math_language.h;
// it is Starbench's own. One expression serves all channels: v is the sample of the channel being
// computed, r, g and b name the channels of a colour image, and by_channel(...) gives each channel
// its own value where they should differ. Statistics of the input (statistics.h) are computed
// once, before the expression runs, and enter it as constants.
//
// The expression is compiled for each channel into a program of a register machine whose
// registers are rows of samples (pixel_math_language.cpp). Rows are computed independently, each
// sample from its own inputs only, in double precision, and every result is rounded once to a
// float; so the result is the same with any number of threads.
//
// The process runs on the CPU only, on purpose. A GPU implementation must agree with the CPU
// within a tolerance that is derived and tested for all inputs (process_declaration.h), and the
// other processes on the GPU meet that with tolerance 0 by repeating the CPU's double operations
// in the same order (gpu/float64_way.h). An expression is not bounded in that way. exp, log,
// log10, pow (and so ^) and asinh come from the C++ library: IEEE 754 does not prescribe how
// they round, and libraries differ in the last bits, so a kernel cannot reproduce them; and an
// expression can enlarge such a difference without bound: exp(1000 * v), a division by a
// difference near 0, or a comparison, floor or round that flips a result by a whole unit. So no
// tolerance holds for expressions in general. Compiling the expression into a shader at run
// time (glslang is part of the engine) or interpreting its program in a kernel would not change
// that, and computing in 32-bit floats would widen the differences further.
//
// Other images. image("name") reads another image of the same width and height, which the
// context gives by name (ExecutionContext::images). The names are read before anything is
// computed: a name no image has, an image of another width or height and an image without the
// channels the expression asks of it are refused with a message that names the image. The step
// depends on those images throughout, so it settles nothing (ProcessDeclaration::settles_images
// is false): a document keeps the result of such a step and never computes it again, and a
// replay reads the images of those names anew. Without image(...) the process is what it was,
// also as an adjustment layer (ProcessDeclaration::layer_without_images).
//
// Pointwise. An expression that uses no position (x, y), no size (width, height), no statistics
// and no other image computes each sample from the samples of the same pixel alone, so the
// process declares itself pointwise and says through measures_image_with which expressions are
// not (pointwise_with): those previews then compute the pixels shown alone. An expression with
// image(...) is not, statistics or not: a preview of chosen pixels holds only the target's.
//
// Samples outside 0 to 1. Nothing is clipped, on purpose; the step says what its result holds
// outside 0 to 1 instead (report_computed_range, starbench/sample_range.h): each block of the
// loop counts the samples it writes, in the pass that computes them (a copied row once more,
// while it is in the cache), and the counts are added under a lock, so that they do not depend
// on the number of threads. A context that passes no caution or findings on counts nothing. An
// infinite result or one without a value is counted only where every sample the program names
// at that pixel had a finite value (a division by 0 rather than a sample the input lacked), also
// one named in a branch of if() that the pixel does not take; a constant program names none, a
// copied input adds no such sample. The counts are those of the expression over the whole image:
// a selection or the mask of a layer, which the document applies afterwards, is not known here.
//
// New images (pixel_math_new_image, starbench/pixel_math_images.h). The result goes into a new
// image and the image computed from stays as it is. Its channels follow the expression: by_channel
// with one value makes a grey image and with three a colour image; without by_channel the most
// channels among the image and the other images read without a channel. A grey input then serves
// every channel (pixel_math_language.h), so three grey images make a colour image.

#include "process/float_result.h"
#include "process/parallel.h"
#include "process/sample_range_text.h"
#include "processes/pixel_math_language.h"

#include <starbench/pixel_math_images.h>
#include <starbench/process.h>
#include <starbench/sample_range.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace starbench::processes {

namespace {

namespace language = detail::pixel_math;

/// The reference of the language (pixel_math_language.h) for the declaration.
std::vector<TextReference> reference_entries() {
    std::vector<TextReference> entries;
    for (const language::ReferenceEntry& entry : language::reference()) {
        std::string group;
        switch (entry.group) {
        case language::ReferenceGroup::values:
            group = "Values";
            break;
        case language::ReferenceGroup::images:
            group = "Other images";
            break;
        case language::ReferenceGroup::functions:
            group = "Functions";
            break;
        case language::ReferenceGroup::statistics:
            group = "Statistics of the image";
            break;
        case language::ReferenceGroup::operators:
            group = "Operators";
            break;
        }
        entries.push_back(TextReference{.group = std::move(group),
                                        .usage = std::string(entry.usage),
                                        .help = std::string(entry.help)});
    }
    return entries;
}

/// Whether the expression of the parameters reads more of the image than the samples of the
/// pixel: ProcessDeclaration::measures_image_with. A text with a mistake counts as measuring.
bool expression_measures_image(const ParameterSet& parameters) {
    const auto parsed = language::Expression::parse(parameters.text("expression"));
    const auto* expression = std::get_if<language::Expression>(&parsed);
    return expression == nullptr || expression->measures_image();
}

ProcessDeclaration pixel_math_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "pixel_math";
    declaration.label = "Pixel Math";
    declaration.summary = "Computes every sample of the image from a formula you write.";
    declaration.description =
        "Replaces every sample with the value of an expression, such as max(0, v - 0.01) * 1.2, "
        "which subtracts 0.01 and brightens by a fifth without going below 0. The expression is "
        "computed for every pixel and every channel: v is the sample being computed, r, g and b "
        "are the red, green and blue samples of the same pixel (colour images only), and x and y "
        "are the column and row of the pixel, counted from 0 at the top left; width and height "
        "are the size of the image and pi is 3.14159...\n"
        "\n"
        "Write numbers with '.' as the decimal separator (0.25, 1e-3) and combine values with "
        "+ - * / and ^ (power), with parentheses as needed. Comparisons (< <= > >= == !=) give 1 "
        "for true and 0 for false; and, or and not combine them, and if(condition, a, b) gives "
        "a where the condition holds and b elsewhere: if(v > 0.8, 0.8, v) limits bright "
        "samples. The functions are abs, sqrt, exp, log, log10, floor, ceil, round, asinh, "
        "pow(a, b), min and max (of two or more values), clamp(a, low, high), mix(a, b, t) "
        "(from a to b as t goes from 0 to 1), finite(a) (1 for a sample with a value, 0 "
        "otherwise) and by_channel(a, b, c) (a for red, b for green, c for blue: one value per "
        "channel). Statistics of the image before the change are available as median(v), "
        "mean(v), mad(v) (median absolute deviation), noise(v) (1.4826 times the MAD, the noise "
        "where most of the channel is empty sky; Noise in Statistics is measured on the finest "
        "detail instead), stddev(v), lowest(v) and highest(v); instead of v, name a channel with "
        "r, g or b. They ignore pixels without a value.\n"
        "\n"
        "Other images: image(\"Ha\") is the sample of the image named Ha at the same pixel, "
        "image(\"Ha\", r) its red sample (g green, b blue). Write the name between double "
        "quotation marks, as the window of the image shows it, spaces and brackets included; a "
        "quotation mark in a name is written twice. Without a channel, a colour image gives the "
        "channel being computed and a grey image its one channel to every channel. The images "
        "must have the size of the image computed from, and the statistics take them too: "
        "image(\"Ha\") - median(image(\"Ha\")). In the program the names are those of the open "
        "images, and image(\"name\") reads that image with all its visible layers (without the "
        "display stretch), as it is when the process starts; the image itself may be named too and "
        "is then "
        "read as it was before the change. On the command line the names are the paths of "
        "files; in Python, the names under which pixel_math_images is given the images. A step "
        "that reads other images keeps its result in the history and is never "
        "computed again, and such an expression cannot be an adjustment layer.\n"
        "\n"
        "Result: the process changes the image and keeps its channels, or in the program it "
        "makes a new image and leaves the image as it is. A new image has one channel where "
        "by_channel gives one value and three where it gives three; without by_channel it has the "
        "most channels among the image and the images read without a channel. So "
        "by_channel(image(\"SII\"), image(\"Ha\"), image(\"OIII\")) makes a colour image from "
        "three grey ones.\n"
        "\n"
        "The arithmetic is done in double precision and the result rounded to the image's "
        "precision once. Nothing is clipped: use clamp(..., 0, 1) to keep the result in the "
        "usual range. A result with samples outside 0 to 1 is kept, and the step says how many "
        "there are, with the highest and lowest; so it does for infinite values and values "
        "missing where the samples the expression names had values. A division by 0 gives an "
        "infinite value (0 / 0 gives no value), as do "
        "results too large for the image; sqrt and log of negative numbers give no value. "
        "Pixels without a value give no value in any calculation that uses them, comparisons "
        "included (the branch that if does not take and what by_channel gives to other channels "
        "are not used), so they stay without a value unless the expression replaces them, as "
        "if(finite(v), v, 0) does.\n"
        "\n"
        "The result counts as a stretched image, since an expression can change brightness in "
        "any way. Mistakes are reported with the character where they are, before anything is "
        "computed.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    declaration.keeps_linearity = false;
    declaration.pointwise = true;
    declaration.measures_image_with = expression_measures_image;
    declaration.uses_images = true;
    declaration.settles_images = false;
    declaration.layer_without_images = true;

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "expression",
            .label = "Expression",
            .help = "The formula for every sample, such as max(0, v - 0.01) * 1.2. v is the "
                    "sample being computed and image(\"name\") the sample of another image; the "
                    "description lists the other names and the functions. The default, v, "
                    "leaves the image as it is.",
            .kind =
                TextParameter{
                    .default_value = "v",
                    .maximum_length = language::maximum_length,
                    .examples =
                        {"max(0, v - 0.01) * 1.2", "v / highest(v)", "clamp(v, 0, 1)",
                         "asinh(50 * v) / asinh(50)",
                         "by_channel(image(\"Ha\"), (image(\"Ha\") + image(\"OIII\")) / 2, "
                         "image(\"OIII\"))",
                         "by_channel(mix(image(\"Ha\"), image(\"SII\"), image(\"Ha\")), "
                         "mix(image(\"OIII\"), image(\"Ha\"), image(\"Ha\")), image(\"OIII\"))",
                         "1 - (1 - v) * (1 - image(\"Stars\"))",
                         "max(0, v - 0.5 * (image(\"Red\") - median(image(\"Red\"))))",
                         "max(v, image(\"Other\"))"},
                    .reference = reference_entries(),
                    .example_labels =
                        {"Subtract 0.01 and brighten by a fifth", "Scale the brightest sample to 1",
                         "Keep the samples within 0 to 1",
                         "Stretch with the inverse hyperbolic sine",
                         "Two-colour palette from two grey images (Ha red, OIII blue)",
                         "Three-colour palette whose mix follows the brightness of Ha",
                         "Screen the stars of another image back onto this starless one",
                         "Subtract a continuum image with a factor of 0.5",
                         "The larger of this image and another"},
                },
            .advanced = false,
            // An expression that reads other images names images open now; one that reads only
            // the image it acts on is a way of working.
            .of_image_when =
                [](const ParameterValue& value) {
                    const auto* text = std::get_if<std::string>(&value);
                    if (text == nullptr) {
                        return false;
                    }
                    const auto parsed = language::Expression::parse(*text);
                    const auto* expression = std::get_if<language::Expression>(&parsed);
                    return expression != nullptr && !expression->image_names().empty();
                },
        },
    };
    return declaration;
}

/// Samples per row of the registers: long enough that interpreting the instructions costs
/// little, short enough that the registers stay in the cache.
constexpr std::size_t chunk_length = 512;

/// Samples per block of the parallel loop (whole rows, at least one).
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// Share of the progress taken by the statistics, when the expression uses them.
constexpr double statistics_share = 0.3;

std::string mistake_text(std::string_view text, const language::ExpressionError& error) {
    return "The expression has a mistake " + language::position_text(text, error.offset) + ": " +
           error.message + ".";
}

/// The message of a mistake that depends on the images.
std::string image_mistake_text(std::string_view text, const language::ExpressionError& error) {
    return "Pixel Math cannot apply the expression to this image: " +
           language::position_text(text, error.offset) + ", " + error.message + ".";
}

/// The programs of all channels, or the first mistake that depends on the image.
std::vector<language::Program> programs_for(const language::Expression& expression,
                                            const language::Environment& environment,
                                            std::string_view text) {
    std::vector<language::Program> programs;
    for (std::size_t c = 0; c < environment.channels; ++c) {
        auto compiled = expression.compile(environment, c);
        if (const auto* error = std::get_if<language::ExpressionError>(&compiled)) {
            throw ProcessError(image_mistake_text(text, *error));
        }
        programs.push_back(std::move(std::get<language::Program>(compiled)));
    }
    return programs;
}

/// The parsed expression of a parameter set that passed the check.
language::Expression parsed_expression(const ParameterSet& parameters) {
    return std::get<language::Expression>(
        language::Expression::parse(parameters.text("expression")));
}

/// The channels of a new image: see pixel_math_new_image_channels.
std::size_t new_image_channels(const language::Expression& expression, std::size_t channels,
                               std::span<const NamedImageSize> images) {
    if (const auto values = expression.channel_values()) {
        return *values;
    }
    std::size_t result = channels;
    for (const language::Node& node : expression.nodes()) {
        if (node.kind != language::Node::Kind::reference ||
            node.channel != language::Input::value) {
            continue;
        }
        const std::string& name = expression.image_names()[node.image];
        for (const NamedImageSize& image : images) {
            if (image.name == name) {
                result = std::max(result, image.size.channels);
            }
        }
    }
    return result;
}

/// The other images an expression reads, as the context gives them, in the order of its names,
/// checked for an image of the given size (the channels those of the result).
std::vector<std::shared_ptr<const Image>> read_images(const Process& process,
                                                      const language::Expression& expression,
                                                      const ParameterSet& parameters,
                                                      const ImageSize& size,
                                                      const ExecutionContext& context) {
    std::vector<std::shared_ptr<const Image>> read;
    std::vector<NamedImageSize> sizes;
    for (const std::string& name : expression.image_names()) {
        std::shared_ptr<const Image> image = context.images(name);
        if (image == nullptr) {
            throw ProcessError(pixel_math_missing_image(name));
        }
        sizes.push_back(NamedImageSize{
            .name = name, .size = {image->width(), image->height(), image->channels()}});
        read.push_back(std::move(image));
    }
    if (auto problem = process.check_images(parameters, size, sizes)) {
        throw ProcessError(*problem);
    }
    return read;
}

/// Loads the inputs of a program for the samples first to first + count of a row.
void load_inputs(const Image& input, const std::vector<std::shared_ptr<const Image>>& images,
                 const language::Program& program, std::size_t row, std::size_t first,
                 std::size_t count, double* registers) {
    for (const auto& entry : program.inputs()) {
        double* target = registers + entry.index * chunk_length;
        if (entry.input == language::Input::x) {
            for (std::size_t i = 0; i < count; ++i) {
                target[i] = static_cast<double>(first + i);
            }
        } else if (entry.input == language::Input::y) {
            std::fill(target, target + count, static_cast<double>(row));
        } else {
            const Image& image =
                entry.input == language::Input::image ? *images[entry.image] : input;
            const float* source = image.plane(entry.channel).data() + row * image.width() + first;
            for (std::size_t i = 0; i < count; ++i) {
                target[i] = static_cast<double>(source[i]);
            }
        }
    }
}

/// Counts a value that fills count samples of a row (SampleRangeCount::count).
void count_samples(SampleRangeCount& counted, float value, std::size_t count) {
    SampleRangeCount one;
    one.count(value);
    one.above *= count;
    one.below *= count;
    one.infinite *= count;
    one.without_value *= count;
    counted.add(one);
}

/// Whether every sample of an image that the program reads at the pixel has a finite value:
/// then an infinite result or one without a value is the expression's own.
bool reads_finite(const Image& input, const std::vector<std::shared_ptr<const Image>>& images,
                  const language::Program& program, std::size_t row, std::size_t column) {
    for (const auto& entry : program.inputs()) {
        if (entry.input == language::Input::x || entry.input == language::Input::y) {
            continue;
        }
        const Image& image = entry.input == language::Input::image ? *images[entry.image] : input;
        if (!std::isfinite(image.plane(entry.channel)[row * image.width() + column])) {
            return false;
        }
    }
    return true;
}

/// The expression computed from input into an image of the given channels, with the other
/// images read through the context; for a set that passed the checks. Reports the samples of
/// the result outside 0 to 1 (report_computed_range).
Image evaluate(const Process& process, const Image& input, const ParameterSet& parameters,
               std::size_t channels, const ExecutionContext& context) {
    const std::string& text = parameters.text("expression");
    const language::Expression expression = parsed_expression(parameters);
    const ImageSize size{input.width(), input.height(), channels};
    const std::vector<std::shared_ptr<const Image>> images =
        expression.image_names().empty()
            ? std::vector<std::shared_ptr<const Image>>{}
            : read_images(process, expression, parameters, size, context);
    language::Environment environment{.channels = channels,
                                      .width = input.width(),
                                      .height = input.height(),
                                      .statistics = {},
                                      .input_channels = input.channels(),
                                      .images = {}};
    for (const auto& image : images) {
        environment.images.push_back(language::ReferencedImage{image->channels(), {}});
    }
    // Mistakes that depend on the images are found before the statistics are computed.
    static_cast<void>(programs_for(expression, environment, text));

    // The statistics asked for: of the input, then of the other images, sharing the progress.
    std::vector<const Image*> measured;
    if (expression.uses_statistics()) {
        measured.push_back(&input);
    }
    for (std::size_t k = 0; k < images.size(); ++k) {
        if (expression.uses_statistics_of(k)) {
            measured.push_back(images[k].get());
        }
    }
    double start = 0.0;
    if (!measured.empty()) {
        const double share = statistics_share / static_cast<double>(measured.size());
        std::size_t part = 0;
        const auto statistics_of = [&](const Image& image) {
            const double begin = share * static_cast<double>(part++);
            return image_statistics(image, context.part(begin, begin + share));
        };
        if (expression.uses_statistics()) {
            environment.statistics = statistics_of(input);
        }
        for (std::size_t k = 0; k < images.size(); ++k) {
            if (expression.uses_statistics_of(k)) {
                environment.images[k].statistics = statistics_of(*images[k]);
            }
        }
        start = statistics_share;
    }
    const std::vector<language::Program> programs = programs_for(expression, environment, text);
    std::size_t registers = 1;
    for (const auto& program : programs) {
        registers = std::max(registers, program.register_count());
    }

    // Every sample is written by the loop below.
    Image output = Image::uninitialized(input.width(), input.height(), channels);
    output.metadata() = input.metadata();
    const std::size_t width = input.width();
    const std::size_t height = input.height();
    const std::size_t rows_per_block = std::max<std::size_t>(1, samples_per_block / width);
    // The samples outside 0 to 1, counted by each block as it writes them and added under the
    // lock: sums and extremes do not depend on the order, so neither on the number of threads.
    // Without anyone to hear it (reports_heard), nothing is counted.
    const bool counting = detail::reports_heard(context);
    std::mutex counted_mutex;
    SampleRangeCount counted;
    detail::parallel_for(
        channels * height, rows_per_block, context.part(start, 1.0),
        [&](std::size_t begin, std::size_t end) {
            std::vector<double> workspace(registers * chunk_length);
            SampleRangeCount block;
            for (std::size_t row_index = begin; row_index < end; ++row_index) {
                const std::size_t channel = row_index / height;
                const std::size_t row = row_index % height;
                const language::Program& program = programs[channel];
                float* target = output.plane(channel).data() + row * width;
                if (program.constant()) {
                    const float value = detail::float_result(program.constant_result());
                    std::fill(target, target + width, value);
                    // It reads no sample: an infinite value or none is the expression's own.
                    if (counting) {
                        count_samples(block, value, width);
                    }
                    continue;
                }
                if (const auto copied = program.copied_input();
                    copied && copied->input != language::Input::x &&
                    copied->input != language::Input::y) {
                    // A sample of an image as it is: copied, so that every bit stays.
                    const Image& image =
                        copied->input == language::Input::image ? *images[copied->image] : input;
                    const float* row_start = image.plane(copied->channel).data() + row * width;
                    std::copy(row_start, row_start + width, target);
                    // An infinite sample or one without a value is the input's. A second pass
                    // over the row, which is in the cache.
                    for (std::size_t x = 0; counting && x < width; ++x) {
                        if (std::isfinite(target[x])) {
                            block.count(target[x]);
                        }
                    }
                    continue;
                }
                for (std::size_t first = 0; first < width; first += chunk_length) {
                    const std::size_t count = std::min(chunk_length, width - first);
                    load_inputs(input, images, program, row, first, count, workspace.data());
                    const double* result = program.run(workspace.data(), chunk_length, count);
                    for (std::size_t i = 0; i < count; ++i) {
                        const float value = detail::float_result(result[i]);
                        target[first + i] = value;
                        if (!counting || (value >= 0.0F && value <= 1.0F)) {
                            continue;
                        }
                        if (std::isfinite(value) ||
                            reads_finite(input, images, program, row, first + i)) {
                            block.count(value);
                        }
                    }
                }
            }
            if (counting) {
                const std::lock_guard lock(counted_mutex);
                counted.add(block);
            }
        });
    detail::report_computed_range(process.source_declaration().label, counted, context);
    return output;
}

class PixelMath final : public Process {
  public:
    PixelMath() : Process(pixel_math_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        const std::string& text = parameters.text("expression");
        const auto parsed = language::Expression::parse(text);
        if (const auto* error = std::get_if<language::ExpressionError>(&parsed)) {
            return ParameterProblem{.message = mistake_text(text, *error),
                                    .position = ParameterProblem::TextPosition{
                                        .parameter = "expression", .offset = error->offset}};
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        const auto parsed = language::Expression::parse(parameters.text("expression"));
        const auto* expression = std::get_if<language::Expression>(&parsed);
        return expression != nullptr ? expression->image_names() : std::vector<std::string>{};
    }

    /// The channels an image must have for the references to it, with size.channels those of
    /// the result.
    [[nodiscard]] std::optional<std::string>
    check_read_image(const ParameterSet& parameters, const NamedImageSize& image,
                     const ImageSize& size) const override {
        const auto parsed = language::Expression::parse(parameters.text("expression"));
        const auto* expression = std::get_if<language::Expression>(&parsed);
        if (expression == nullptr) {
            return std::nullopt;
        }
        const auto& names = expression->image_names();
        const auto found = std::find(names.begin(), names.end(), image.name);
        if (found == names.end()) {
            return std::nullopt;
        }
        if (const auto error =
                expression->image_mistake(static_cast<std::size_t>(found - names.begin()),
                                          image.size.channels, size.channels)) {
            return image_mistake_text(parameters.text("expression"), *error);
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        return evaluate(*this, input, parameters, input.channels(), context);
    }
};

} // namespace

std::unique_ptr<Process> make_pixel_math() { return std::make_unique<PixelMath>(); }

} // namespace starbench::processes

namespace starbench {

namespace {

namespace language = detail::pixel_math;

const Process& pixel_math_process(const ParameterSet& parameters) {
    const Process* process = find_process(pixel_math_identifier);
    if (parameters.declaration().identifier != pixel_math_identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + std::string(pixel_math_identifier));
    }
    return *process;
}

} // namespace

std::string pixel_math_image_reference(std::string_view name) {
    return language::image_reference(name);
}

std::string pixel_math_missing_image(std::string_view name) {
    return "Pixel Math: there is no image " + std::string(name) + " to read.";
}

std::size_t pixel_math_new_image_channels(const ParameterSet& parameters, const ImageSize& size,
                                          std::span<const NamedImageSize> images) {
    static_cast<void>(pixel_math_process(parameters));
    const auto parsed = language::Expression::parse(parameters.text("expression"));
    const auto* expression = std::get_if<language::Expression>(&parsed);
    return expression != nullptr ? processes::new_image_channels(*expression, size.channels, images)
                                 : size.channels;
}

std::optional<std::string> pixel_math_new_image_problem(const ParameterSet& parameters,
                                                        const ImageSize& size,
                                                        std::span<const NamedImageSize> images) {
    const Process& process = pixel_math_process(parameters);
    if (auto problem = process.check(parameters)) {
        return problem;
    }
    const language::Expression expression = processes::parsed_expression(parameters);
    const std::size_t channels = processes::new_image_channels(expression, size.channels, images);
    const ImageSize result{size.width, size.height, channels};
    if (auto problem = process.check_images(parameters, result, images)) {
        return problem;
    }
    // The mistakes of every channel, where every image the expression reads is given.
    language::Environment environment{.channels = channels,
                                      .width = size.width,
                                      .height = size.height,
                                      .statistics = {},
                                      .input_channels = size.channels,
                                      .images = {}};
    for (const std::string& name : expression.image_names()) {
        const auto found =
            std::find_if(images.begin(), images.end(),
                         [&](const NamedImageSize& image) { return image.name == name; });
        if (found == images.end()) {
            return std::nullopt;
        }
        environment.images.push_back(language::ReferencedImage{found->size.channels, {}});
    }
    for (std::size_t c = 0; c < channels; ++c) {
        auto compiled = expression.compile(environment, c);
        if (const auto* error = std::get_if<language::ExpressionError>(&compiled)) {
            return processes::image_mistake_text(parameters.text("expression"), *error);
        }
    }
    return std::nullopt;
}

Image pixel_math_new_image(const Image& image, const ParameterSet& parameters,
                           const ExecutionContext& context) {
    const Process& process = pixel_math_process(parameters);
    if (const auto problem = process.check(parameters)) {
        throw ParameterError(*problem);
    }
    if (image.empty()) {
        throw ProcessError("Pixel Math: there is no image to process");
    }
    const language::Expression expression = processes::parsed_expression(parameters);
    std::vector<NamedImageSize> sizes;
    if (!expression.image_names().empty()) {
        if (!context.images) {
            throw ProcessError(
                "Pixel Math: these settings read another image, and no images were given to "
                "read.");
        }
        for (const std::string& name : expression.image_names()) {
            const std::shared_ptr<const Image> read = context.images(name);
            if (read == nullptr) {
                throw ProcessError(pixel_math_missing_image(name));
            }
            sizes.push_back(NamedImageSize{
                .name = name, .size = {read->width(), read->height(), read->channels()}});
        }
    }
    const std::size_t channels = processes::new_image_channels(
        expression, image.channels(), std::span<const NamedImageSize>(sizes));
    Image result = processes::evaluate(process, image, parameters, channels, context);
    if (result.channels() != image.channels()) {
        // A colour profile describes the channels of the image it came with.
        result.metadata().icc_profile.clear();
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    context.report_progress(1.0);
    return result;
}

} // namespace starbench
