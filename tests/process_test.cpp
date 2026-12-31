// SPDX-License-Identifier: GPL-3.0-or-later

// Checks that run over every process in the process list, so that each new process gets them
// without writing them again: complete and consistent declarations, defaults that pass the
// process's own check, a result independent of the number of threads, and cancellation that
// leaves the image either untouched or completely processed.
//
// Processes with a GPU implementation are also run on every usable device, with validation (see
// test_support.h): their result agrees with the CPU result within the declared tolerance and does
// not depend on the tile size, progress and cancellation work as on the CPU, and a failure leaves
// the image untouched. Processes without one run on the CPU when a device is given.

#include "image_with_metadata.h"
#include "test_support.h"

#include <starbench/background_model_check.h>
#include <starbench/flux_scale.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/point_curve.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/tone_range.h>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::GpuError;
using starbench::Image;
using starbench::ParameterDeclaration;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessDeclaration;
using starbench::test::add_special_values;
using starbench::test::identical;
using starbench::test::on_each_device;
using starbench::test::varied_image;

namespace {

/// Checks a condition of a parameter and the conditions in it: each names a choice or a boolean
/// among the identifiers declared before, with options of the choice (none for a boolean); only
/// the outermost may hide the row.
void check_condition(const ProcessDeclaration& declaration,
                     const std::set<std::string>& declared_before,
                     const starbench::ParameterCondition& condition, bool outermost) {
    CAPTURE(condition.parameter);
    CHECK(declared_before.contains(condition.parameter));
    CHECK((outermost || !condition.hide));
    const auto* governing = declaration.find_parameter(condition.parameter);
    REQUIRE(governing != nullptr);
    if (governing->type() == starbench::ParameterType::boolean) {
        CHECK(condition.options.empty());
    } else {
        const auto* choice = std::get_if<starbench::ChoiceParameter>(&governing->kind);
        REQUIRE(choice != nullptr);
        REQUIRE_FALSE(condition.options.empty());
        const auto options = starbench::choice_options(*choice);
        for (const std::string& option : condition.options) {
            CAPTURE(option);
            CHECK(std::any_of(options.begin(), options.end(),
                              [&](const auto& o) { return o.identifier == option; }));
        }
    }
    for (const auto* list : {&condition.all, &condition.any}) {
        for (const auto& inner : *list) {
            check_condition(declaration, declared_before, inner, false);
        }
    }
}

bool is_snake_case(std::string_view text) {
    if (text.empty() || text.front() < 'a' || text.front() > 'z' || text.back() == '_') {
        return false;
    }
    char previous = '\0';
    for (const char c : text) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!allowed || (c == '_' && previous == '_')) {
            return false;
        }
        previous = c;
    }
    return true;
}

/// The base set and, for every parameter, a set in which only that parameter differs from the
/// base, about a quarter into its range (or the other boolean value, or each other option).
/// Sets that fail the process's own check are left out.
std::vector<ParameterSet> varied_parameter_sets(const Process& process, const ParameterSet& base) {
    std::vector<ParameterSet> sets{base};
    for (const auto& parameter : process.declaration().parameters) {
        std::vector<starbench::ParameterValue> values;
        std::visit(
            [&](const auto& kind) {
                using Kind = std::decay_t<decltype(kind)>;
                if constexpr (std::is_same_v<Kind, starbench::BooleanParameter>) {
                    values.emplace_back(!kind.default_value);
                } else if constexpr (std::is_same_v<Kind, starbench::IntegerParameter>) {
                    values.emplace_back(kind.minimum + (kind.maximum - kind.minimum) / 4);
                } else if constexpr (std::is_same_v<Kind, starbench::RealParameter>) {
                    const double quarter =
                        kind.scale == starbench::ControlScale::logarithmic
                            ? kind.minimum * std::pow(kind.maximum / kind.minimum, 0.25)
                            : kind.minimum + (kind.maximum - kind.minimum) / 4.0;
                    values.emplace_back(quarter);
                } else if constexpr (std::is_same_v<Kind, starbench::PointListParameter> ||
                                     std::is_same_v<Kind, starbench::TextParameter>) {
                    for (const auto& example : kind.examples) {
                        values.emplace_back(example);
                    }
                } else {
                    for (const auto& option : starbench::choice_options(kind)) {
                        if (option.identifier != kind.default_value) {
                            values.emplace_back(option.identifier);
                        }
                    }
                }
            },
            parameter.kind);
        for (const auto& value : values) {
            ParameterSet set = base;
            set.set(parameter.identifier, value);
            if (!process.check(set) && !(set == sets.front())) {
                sets.push_back(set);
            }
        }
    }
    return sets;
}

/// The default set and the sets that differ from it in one parameter (varied_parameter_sets). A
/// process whose defaults ask the star catalogue (spectrophotometric_colour_calibration) or
/// another image (linear_fit) starts instead from the defaults that do not
/// (defaults_without_catalogue), and the sets that would ask them, such as the names of the
/// images of lrgb_combination, are left out: these tests run without a catalogue and other
/// images; the process's own tests give them. Masked Stretch starts from a Ceiling of 0.2: the
/// test images spread their samples evenly from -0.1 to 1.1, a sky far above the default
/// Ceiling, which it refuses. Halo Removal starts from the position (1.5, 1.5), inside every
/// test image: its default position is not set, which it refuses.
std::vector<ParameterSet> example_parameter_sets(const Process& process) {
    const auto needs_more = [&process](const ParameterSet& set) {
        return process.needs_catalogue(set) || process.needs_images(set);
    };
    ParameterSet base = starbench::test::defaults_without_catalogue(process);
    if (process.declaration().identifier == "masked_stretch") {
        base.set("background_ceiling", 0.2);
    }
    if (process.declaration().identifier == "halo_removal") {
        base.set("x", 1.5);
        base.set("y", 1.5);
    }
    std::vector<ParameterSet> without;
    for (const ParameterSet& set : varied_parameter_sets(process, base)) {
        if (!needs_more(set)) {
            without.push_back(set);
        }
    }
    return without;
}

/// The example sets that the process accepts for an image. A process that changes the size, such
/// as crop, depends on the image size by its nature: the sets it refuses for this image with a
/// ProcessError (a rectangle beyond the image) are left out. Its defaults must work on every
/// image, and every other process must accept every example set that its check for the image's
/// size accepts; a set refused there (broadband_star_colour or dual_band_separation on an image
/// of one channel) is left out, after apply has refused it with the same message and left the
/// image as it was. A process that cannot run without other images (continuum_subtraction, which
/// refuses every set that names no continuum image) has no usable set; its own tests run it.
std::vector<ParameterSet> usable_parameter_sets(const Process& process, const Image& image) {
    std::vector<ParameterSet> sets = example_parameter_sets(process);
    if (process.declaration().keeps_size) {
        const starbench::ImageSize size{image.width(), image.height(), image.channels()};
        std::vector<ParameterSet> accepted;
        for (const ParameterSet& set : sets) {
            if (starbench::measures_selection(set)) {
                // A plain image has no enabled selection. The document tests supply one.
                Image copy = image;
                CHECK_THROWS_MATCHES(process.apply(copy, set), starbench::ProcessError,
                                     Catch::Matchers::MessageMatches(
                                         Catch::Matchers::ContainsSubstring("selection")));
                CHECK(identical(copy, image));
            } else if (const auto problem = process.check_for(set, size)) {
                Image copy = image;
                CHECK_THROWS_MATCHES(process.apply(copy, set), starbench::ProcessError,
                                     Catch::Matchers::Message(*problem));
                CHECK(identical(copy, image));
            } else {
                accepted.push_back(set);
            }
        }
        return accepted;
    }
    std::vector<ParameterSet> usable{sets.front()};
    for (std::size_t i = 1; i < sets.size(); ++i) {
        Image copy = image;
        try {
            process.apply(copy, sets[i]);
            usable.push_back(sets[i]);
        } catch (const starbench::ParameterError&) {
            throw;
        } catch (const starbench::ProcessError&) {
            // Does not fit this image.
        }
    }
    return usable;
}

/// The parameters with every image that must be named (TextParameter::names_image, not
/// image_optional) and is not named by default named "image"; nothing if none is missing.
std::optional<ParameterSet> with_images_named(const Process& process, ParameterSet parameters) {
    bool missing = false;
    for (const starbench::ParameterDeclaration& parameter : process.declaration().parameters) {
        const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind);
        if (text != nullptr && text->names_image && !text->image_optional &&
            parameters.text(parameter.identifier).empty()) {
            parameters.set(parameter.identifier, std::string("image"));
            missing = true;
        }
    }
    return missing ? std::optional<ParameterSet>(std::move(parameters)) : std::nullopt;
}

/// The last usable set, if the process has one (see usable_parameter_sets).
std::optional<ParameterSet> last_usable_set(const Process& process, const Image& image) {
    std::vector<ParameterSet> sets = usable_parameter_sets(process, image);
    if (sets.empty()) {
        return std::nullopt;
    }
    return std::move(sets.back());
}

/// At most `limit` of the sets, evenly spread over the list, the first and the last among them.
/// A process with a choice among many curves has more than a thousand example sets; which of them
/// runs makes no difference to how its work is divided among threads.
std::vector<ParameterSet> spread_over(std::vector<ParameterSet> sets, std::size_t limit) {
    if (sets.size() <= limit) {
        return sets;
    }
    std::vector<ParameterSet> chosen;
    for (std::size_t i = 0; i < limit; ++i) {
        chosen.push_back(sets[i * (sets.size() - 1) / (limit - 1)]);
    }
    return chosen;
}

std::string describe(const ParameterSet& set) {
    std::string text;
    for (const auto& parameter : set.declaration().parameters) {
        text += parameter.identifier + "=" + set.to_text(parameter.identifier) + " ";
    }
    return text;
}

void check_parameter_declaration(const ParameterDeclaration& parameter) {
    CAPTURE(parameter.identifier);
    CHECK(is_snake_case(parameter.identifier));
    CHECK_FALSE(parameter.label.empty());
    CHECK_FALSE(parameter.help.empty());
    // These are options of the command-line apply command besides the parameters.
    CHECK(parameter.identifier != "help");
    CHECK(parameter.identifier != "samples");

    std::visit(
        [&]([[maybe_unused]] const auto& kind) {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, starbench::IntegerParameter> ||
                          std::is_same_v<Kind, starbench::RealParameter>) {
                CHECK(kind.minimum < kind.maximum);
                CHECK(kind.minimum <= kind.default_value);
                CHECK(kind.default_value <= kind.maximum);
                CHECK(kind.step > 0);
                CHECK(kind.step <= kind.maximum - kind.minimum);
                if (kind.scale == starbench::ControlScale::logarithmic) {
                    CHECK(kind.minimum > 0);
                }
                if constexpr (std::is_same_v<Kind, starbench::RealParameter>) {
                    CHECK(std::isfinite(kind.minimum));
                    CHECK(std::isfinite(kind.maximum));
                    CHECK(kind.decimals >= 0);
                    CHECK(kind.decimals <= 10);
                    // The step can be shown with the given number of decimals.
                    CHECK(kind.step >= std::pow(10.0, -kind.decimals) * 0.999);
                }
            } else if constexpr (std::is_same_v<Kind, starbench::ChoiceParameter>) {
                // A choice whose options are found while the program runs (the curves, imported
                // ones included, whose identifiers the user chose) says what to do about a value
                // that is gone; its built-in default is among the options.
                if (kind.current_options) {
                    CHECK(kind.options.empty());
                    CHECK_FALSE(kind.unavailable_help.empty());
                }
                const std::vector<starbench::ChoiceOption> options =
                    starbench::choice_options(kind);
                REQUIRE_FALSE(options.empty());
                std::set<std::string> identifiers;
                bool default_found = false;
                for (const auto& option : options) {
                    CAPTURE(option.identifier);
                    CHECK((is_snake_case(option.identifier) || kind.current_options));
                    CHECK(identifiers.insert(option.identifier).second);
                    CHECK_FALSE(option.label.empty());
                    CHECK_FALSE(option.help.empty());
                    default_found = default_found || option.identifier == kind.default_value;
                }
                CHECK(default_found);
                // A former option is no current one and is read as a current one.
                for (const auto& former : kind.former_options) {
                    CAPTURE(former.identifier);
                    CHECK(is_snake_case(former.identifier));
                    CHECK(identifiers.insert(former.identifier).second);
                    CHECK(std::any_of(options.begin(), options.end(), [&](const auto& o) {
                        return o.identifier == former.read_as;
                    }));
                }
            } else if constexpr (std::is_same_v<Kind, starbench::PointListParameter>) {
                CHECK(kind.minimum_count >= 1);
                CHECK(kind.minimum_count <= kind.maximum_count);
                CHECK(std::isfinite(kind.x_minimum));
                CHECK(std::isfinite(kind.x_maximum));
                CHECK(std::isfinite(kind.y_minimum));
                CHECK(std::isfinite(kind.y_maximum));
                CHECK(kind.x_minimum < kind.x_maximum);
                CHECK(kind.y_minimum < kind.y_maximum);
                CHECK(kind.decimals >= 0);
                CHECK(kind.decimals <= 10);
                // The generic tests use the examples as values other than the default.
                CHECK_FALSE(kind.examples.empty());
            } else if constexpr (std::is_same_v<Kind, starbench::TextParameter>) {
                CHECK(kind.maximum_length >= 1);
                CHECK(kind.default_value.size() <= kind.maximum_length);
                // A text the process settles itself (the kept curves of Dual-Band Separation)
                // is empty unless a document filled it in, and nobody gives it.
                CHECK(kind.examples.empty() == kind.settled);
                CHECK((kind.default_value.empty() || !kind.settled));
                for (const auto& entry : kind.reference) {
                    CHECK_FALSE(entry.group.empty());
                    CHECK_FALSE(entry.usage.empty());
                    CHECK_FALSE(entry.help.empty());
                }
            }
        },
        parameter.kind);
}

/// The examples of a point list or text parameter; empty for the other types.
std::vector<starbench::ParameterValue> parameter_examples(const ParameterDeclaration& parameter) {
    std::vector<starbench::ParameterValue> examples;
    if (const auto* points = std::get_if<starbench::PointListParameter>(&parameter.kind)) {
        examples.assign(points->examples.begin(), points->examples.end());
    } else if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind)) {
        examples.assign(text->examples.begin(), text->examples.end());
    }
    return examples;
}

/// The last example set (example_parameter_sets) that the process computes on the device: the
/// GPU tests below need a run that goes there, and some settings go to the processor (Gaussian
/// Blur beyond radius 100).
ParameterSet device_parameter_set(const Process& process) {
    const std::vector<ParameterSet> sets = example_parameter_sets(process);
    for (auto set = sets.rbegin(); set != sets.rend(); ++set) {
        if (process.computes_on_gpu(*set)) {
            return *set;
        }
    }
    return sets.back();
}

/// The processes of Starbench itself with a GPU implementation, or those without.
std::vector<const Process*> processes_with_gpu(bool with) {
    std::vector<const Process*> result;
    for (const Process* process : starbench::test::builtin_processes()) {
        if (process->declaration().gpu.has_value() == with) {
            result.push_back(process);
        }
    }
    return result;
}

/// An image with random samples, NaN, values outside 0..1 and the special values of
/// add_special_values. A dark image has its random samples divided by 32, so that it looks like a
/// linear image, whose background processes such as auto_stretch brighten.
Image special_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                    bool dark = false) {
    Image image = varied_image(width, height, channels, seed);
    if (dark) {
        for (float& sample : image.samples()) {
            sample /= 32.0F;
        }
    }
    add_special_values(image, seed);
    return image;
}

/// Compares a GPU result with the CPU result by the rule of starbench::GpuImplementation: NaN in
/// the same places, the same infinities, finite samples within tolerance. Returns the largest
/// difference of finite samples; counts the samples that break the rule.
struct Agreement {
    double largest_difference = 0.0;
    std::size_t disagreeing = 0;
};

Agreement agreement(const Image& cpu, const Image& gpu, double tolerance) {
    Agreement result;
    REQUIRE(gpu.width() == cpu.width());
    REQUIRE(gpu.height() == cpu.height());
    REQUIRE(gpu.channels() == cpu.channels());
    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
        const float a = cpu.samples()[i];
        const float b = gpu.samples()[i];
        if (std::isnan(a) || std::isnan(b) || std::isinf(a) || std::isinf(b)) {
            if (!(std::isnan(a) && std::isnan(b)) && a != b) {
                ++result.disagreeing;
            }
            continue;
        }
        const double difference = std::abs(static_cast<double>(a) - static_cast<double>(b));
        result.largest_difference = std::max(result.largest_difference, difference);
        if (!(difference <= tolerance)) {
            ++result.disagreeing;
        }
    }
    return result;
}

/// A context that runs on the given device.
ExecutionContext on_device(GpuDevice& device, std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    return context;
}

} // namespace

TEST_CASE("the process list is not empty and identifiers are unique", "[process]") {
    const auto processes = starbench::all_processes();
    REQUIRE_FALSE(processes.empty());
    std::set<std::string> identifiers;
    for (const Process* process : processes) {
        REQUIRE(process != nullptr);
        CHECK(identifiers.insert(process->declaration().identifier).second);
        CHECK(starbench::find_process(process->declaration().identifier) == process);
    }
    CHECK(starbench::find_process("no_such_process") == nullptr);
    CHECK(starbench::find_process("") == nullptr);
}

TEST_CASE("every process declaration is complete and consistent", "[process]") {
    for (const Process* process : starbench::all_processes()) {
        const ProcessDeclaration& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        CHECK(is_snake_case(declaration.identifier));
        CHECK_FALSE(declaration.label.empty());
        REQUIRE_FALSE(declaration.summary.empty());
        CHECK(declaration.summary.back() == '.');
        CHECK(declaration.summary.find('\n') == std::string::npos);
        CHECK_FALSE(declaration.description.empty());
        if (declaration.gpu) {
            CHECK(std::isfinite(declaration.gpu->tolerance));
            CHECK(declaration.gpu->tolerance >= 0.0);
        }
        if (declaration.header_only) {
            // It changes no sample: no GPU implementation, no selection, nothing pointwise.
            CHECK(declaration.keeps_size);
            CHECK(declaration.keeps_linearity);
            CHECK_FALSE(declaration.pointwise);
            CHECK_FALSE(declaration.makes_selection);
            CHECK_FALSE(declaration.gpu);
        }
        if (declaration.every_layer) {
            // It changes the pixels of every layer and leaves the size.
            CHECK(declaration.keeps_size);
            CHECK_FALSE(declaration.header_only);
            CHECK_FALSE(declaration.makes_selection);
        }
        if (declaration.pointwise) {
            CHECK_FALSE(declaration.reads_metadata);
        }

        std::set<std::string> identifiers;
        for (const auto& parameter : declaration.parameters) {
            CHECK(identifiers.insert(parameter.identifier).second);
            check_parameter_declaration(parameter);
            CHECK(declaration.find_parameter(parameter.identifier) == &parameter);
            if (parameter.used_when) {
                // Each test of a condition names a choice or a boolean declared before the
                // parameter, and for a choice some of its options; the parameter is used under
                // its default unless the condition says otherwise, which is allowed. Only the
                // outermost condition says whether the row hides.
                CAPTURE(parameter.identifier);
                check_condition(declaration, identifiers, *parameter.used_when, true);
                CHECK_NOTHROW(starbench::parameter_used(parameter, process->default_parameters()));
            }
            if (const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
                for (const auto& former : choice->former_options) {
                    // Setting a former option sets the option it is read as and the other
                    // parameters it names, which exist, to valid values.
                    CAPTURE(parameter.identifier, former.identifier);
                    ParameterSet set = process->default_parameters();
                    REQUIRE_NOTHROW(set.set_from_text(parameter.identifier, former.identifier));
                    CHECK(set.choice(parameter.identifier) == former.read_as);
                    for (const auto& [other, value] : former.also_sets) {
                        CAPTURE(other);
                        CHECK(other != parameter.identifier);
                        REQUIRE(declaration.find_parameter(other) != nullptr);
                        CHECK(set.value(other) == value);
                    }
                }
            }
            const auto* points = std::get_if<starbench::PointListParameter>(&parameter.kind);
            if (points != nullptr && points->curve_choice) {
                // A choice of the curve names a choice parameter of the process and gives every
                // option of it a curve, once; the declared curve is that of its default.
                const auto& curve_choice = *points->curve_choice;
                CAPTURE(parameter.identifier, curve_choice.parameter);
                const auto* choice = declaration.find_parameter(curve_choice.parameter);
                REQUIRE(choice != nullptr);
                const auto* options = std::get_if<starbench::ChoiceParameter>(&choice->kind);
                REQUIRE(options != nullptr);
                CHECK(curve_choice.curves.size() == options->options.size());
                for (const auto& option : options->options) {
                    CAPTURE(option.identifier);
                    const auto count = std::count_if(
                        curve_choice.curves.begin(), curve_choice.curves.end(),
                        [&](const auto& entry) { return entry.first == option.identifier; });
                    CHECK(count == 1);
                }
                CHECK(starbench::point_curve_of(parameter, process->default_parameters()) ==
                      points->curve);
            }
            if (points != nullptr && points->input_choice) {
                // The same for the choice of what x stands for.
                const auto& input_choice = *points->input_choice;
                CAPTURE(parameter.identifier, input_choice.parameter);
                const auto* choice = declaration.find_parameter(input_choice.parameter);
                REQUIRE(choice != nullptr);
                const auto* options = std::get_if<starbench::ChoiceParameter>(&choice->kind);
                REQUIRE(options != nullptr);
                CHECK(input_choice.inputs.size() == options->options.size());
                for (const auto& option : options->options) {
                    CAPTURE(option.identifier);
                    const auto count = std::count_if(
                        input_choice.inputs.begin(), input_choice.inputs.end(),
                        [&](const auto& entry) { return entry.first == option.identifier; });
                    CHECK(count == 1);
                }
                CHECK(starbench::point_input_of(parameter, process->default_parameters()) ==
                      points->input);
            }
            if (points != nullptr && points->range) {
                // The range names its parameters by kind; at the defaults it limits nothing,
                // and the choice of its value is Range Selection's.
                const auto& range = *points->range;
                CAPTURE(parameter.identifier);
                for (const std::string* limit : {&range.lower, &range.upper, &range.softness}) {
                    const auto* found = declaration.find_parameter(*limit);
                    REQUIRE(found != nullptr);
                    CHECK(std::holds_alternative<starbench::RealParameter>(found->kind));
                }
                const auto* invert = declaration.find_parameter(range.invert);
                REQUIRE(invert != nullptr);
                CHECK(std::holds_alternative<starbench::BooleanParameter>(invert->kind));
                const auto* source = declaration.find_parameter(range.source);
                REQUIRE(source != nullptr);
                CHECK(std::holds_alternative<starbench::ChoiceParameter>(source->kind));
                CHECK_FALSE(
                    starbench::tone_range_of(range, process->default_parameters()).limits());
                CHECK_NOTHROW(
                    (void)starbench::range_selection_of(range, process->default_parameters()));
            }
        }
    }
}

TEST_CASE("the groups of every process declaration are consistent", "[process]") {
    for (const Process* process : starbench::all_processes()) {
        const ProcessDeclaration& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        const auto& parameters = declaration.parameters;
        std::set<std::string> ended;
        std::size_t groups = 0;
        for (std::size_t i = 0; i < parameters.size(); ++i) {
            const std::string& group = parameters[i].group;
            CAPTURE(parameters[i].identifier, group);
            const bool first = i == 0 || parameters[i - 1].group != group;
            if (group.empty()) {
                // Rows without a section come before the sections, or they would read as part
                // of the section above them; advanced ones go to "Fine tuning" at the end.
                CHECK((parameters[i].advanced || ended.empty()));
                continue;
            }
            // A title: a few words that start with a capital, on one line, without a full stop.
            CHECK(group.size() <= 24);
            CHECK(std::isupper(static_cast<unsigned char>(group.front())) != 0);
            CHECK(group.back() != '.');
            CHECK(group.back() != ' ');
            CHECK(group.find('\n') == std::string::npos);
            if (!first) {
                // The parameters of a group are all advanced (its section starts folded) or
                // none.
                CHECK(parameters[i].advanced == parameters[i - 1].advanced);
                continue;
            }
            // A group is one run of parameters: it does not come back after another.
            CHECK(ended.insert(group).second);
            ++groups;
            std::size_t end = i;
            while (end < parameters.size() && parameters[end].group == group) {
                // A section does not repeat the label of a row as its title.
                CHECK(parameters[end].label != group);
                ++end;
            }
            if (end - i == 1) {
                // A section of a single row only for an editor with rows of its own (a curve or
                // a text), which then folds away as a whole.
                const starbench::ParameterType type = parameters[i].type();
                CHECK((type == starbench::ParameterType::point_list ||
                       type == starbench::ParameterType::text));
            }
        }
        // Few sections: a window of many sections is no easier to read than one without. Colour
        // Ranges has a section per range, of which its window shows only the one edited
        // (colour_ranges_panel.h): two sections at a time, with the protection.
        CHECK(groups <= (declaration.identifier == "colour_ranges" ? 10U : 4U));
        // The groups that start folded are groups of the declaration, each named once.
        std::set<std::string> folded;
        for (const std::string& group : declaration.folded_groups) {
            CAPTURE(group);
            CHECK(ended.contains(group));
            CHECK(folded.insert(group).second);
        }
    }
}

/// The defaults, with what a process asks the user for before it runs given: Halo Removal has no
/// default position and gets (1.5, 1.5). Duo Narrowband needs a colour sensor.
ParameterSet defaults_given(const Process& process) {
    ParameterSet parameters = process.default_parameters();
    if (process.declaration().identifier == "duo_narrowband_calibration") {
        parameters.set("colour_sensor", std::string("spcc.sony_imx477"));
    }
    if (process.declaration().identifier == "halo_removal") {
        parameters.set("x", 1.5);
        parameters.set("y", 1.5);
    }
    return parameters;
}

TEST_CASE("the defaults of every process are valid", "[process]") {
    for (const Process* process : starbench::all_processes()) {
        CAPTURE(process->declaration().identifier);
        // A process whose defaults ask for a value (defaults_incomplete) refuses them until it
        // is given, and says so; every other accepts its defaults as they are.
        const ParameterSet unset = process->default_parameters();
        CHECK(process->check(unset).has_value() == process->declaration().defaults_incomplete);
        if (process->declaration().identifier == "halo_removal") {
            CHECK(process->declaration().defaults_incomplete);
            const std::optional<std::string> problem = process->check(unset);
            REQUIRE(problem);
            CHECK_THAT(*problem, ContainsSubstring("needs the star's position"));
            CHECK(process->check_problem(unset));
        }
        const ParameterSet defaults = defaults_given(*process);
        CHECK(process->check(defaults) == std::nullopt);
        CHECK(process->check_problem(defaults) == std::nullopt);
        // A size that every process accepts (some bridges need at least 512 x 512 pixels). A
        // process that needs an image chosen first (Continuum Subtraction, whose continuum image
        // is not optional and none by default) accepts it once an image is named, on one channel
        // or three.
        if (process->check_problem_for(defaults, {640, 520, 3})) {
            const std::optional<ParameterSet> named = with_images_named(*process, defaults);
            REQUIRE(named);
            CHECK((process->check_problem_for(*named, {640, 520, 1}) == std::nullopt ||
                   process->check_problem_for(*named, {640, 520, 3}) == std::nullopt));
        }

        // Every default value can be set again and survives the text round trip.
        ParameterSet copy = defaults;
        for (const auto& parameter : process->declaration().parameters) {
            CAPTURE(parameter.identifier);
            CHECK(process->default_parameters().value(parameter.identifier) ==
                  parameter.default_value());
            CHECK_NOTHROW(copy.set(parameter.identifier, parameter.default_value()));
            CHECK_NOTHROW(
                copy.set_from_text(parameter.identifier, defaults.to_text(parameter.identifier)));
        }
        CHECK(copy == defaults);

        // Examples of point list and text parameters are valid values that pass the check with
        // the other parameters at their defaults, differ from the default and survive the text
        // round trip.
        for (const auto& parameter : process->declaration().parameters) {
            CAPTURE(parameter.identifier);
            for (const auto& example : parameter_examples(parameter)) {
                CAPTURE(starbench::parameter_value_text(example));
                CHECK_FALSE(example == parameter.default_value());
                ParameterSet set = defaults;
                REQUIRE_NOTHROW(set.set(parameter.identifier, example));
                CHECK(process->check(set) == std::nullopt);
                ParameterSet read = defaults;
                read.set_from_text(parameter.identifier, set.to_text(parameter.identifier));
                CHECK(read == set);
            }
        }
    }
}

TEST_CASE("processes say whether a linear image stays linear", "[process]") {
    // The processes whose result is known: stretches, tone curves and the compression of the
    // brightness of large areas make an image non-linear, and so does inverting, after which
    // the samples fall where the light rises; pixel math counts as non-linear
    // because its effect depends on the expression. Crops and corrections by offsets, factors
    // and smooth surfaces keep it linear, and so do the colour corrections that keep the
    // luminance of every pixel or scale with the light. Local maxima and minima are not linear in
    // the samples, and selections are weights, not image data. Some keep it with their neutral
    // settings only, as the adaptive histogram equalisation (changes_linearity_with).
    const std::vector<std::pair<std::string, bool>> known{
        {"adaptive_histogram_equalisation", true},
        {"annotate", false},
        {"arcsinh_stretch", false},
        {"auto_stretch", false},
        {"balanced_stretch", false},
        {"brightness_selection", false},
        {"colour_balance", true},
        {"crop", true},
        {"curves", false},
        {"dark_structure_enhancement", false},
        {"detail_preserving_stretch", false},
        {"duo_narrowband_calibration", true},
        {"dynamic_range_compression", false},
        {"faint_stars", true},
        {"generalised_hyperbolic_stretch", false},
        {"gradient_removal", true},
        {"green_cast_removal", true},
        {"halo_removal", true},
        {"invert", false},
        {"line_pattern_removal", true},
        {"masked_stretch", false},
        {"midtone_stretch", false},
        {"morphological_filter", false},
        {"multiscale_detail", true},
        {"neutral_background", true},
        {"pixel_math", false},
        {"resample", true},
        {"rotate", true},
        {"saturation", true},
        {"star_selection", false},
        {"star_stretch", false},
        {"statistical_stretch", false},
    };
    for (const auto& [identifier, linear] : known) {
        CAPTURE(identifier);
        const Process* process = starbench::find_process(identifier);
        REQUIRE(process != nullptr);
        CHECK(process->declaration().keeps_linearity == linear);
    }
    // A declaration that says nothing keeps linearity, as most corrections do.
    CHECK(ProcessDeclaration{}.keeps_linearity);
}

TEST_CASE("processes say whether they are stretches", "[process]") {
    // The stretches take an image to the tones it is looked at with, so that a program shows
    // their result as it is instead of brightening it for the screen once more
    // (ProcessDeclaration::stretches). Nothing else is one, also not what makes an image
    // non-linear on the way to something else: curves, an inversion, pixel math.
    const std::vector<std::string> stretches{
        "arcsinh_stretch",
        "auto_stretch",
        "balanced_stretch",
        "detail_preserving_stretch",
        "generalised_hyperbolic_stretch",
        "masked_stretch",
        "midtone_stretch",
        "star_stretch",
        "statistical_stretch",
    };
    for (const std::string& identifier : stretches) {
        CAPTURE(identifier);
        REQUIRE(starbench::find_process(identifier) != nullptr);
    }
    for (const Process* process : starbench::all_processes()) {
        const ProcessDeclaration& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        const bool listed = std::find(stretches.begin(), stretches.end(), declaration.identifier) !=
                            stretches.end();
        CHECK(declaration.stretches == listed);
        // A stretch never keeps linearity.
        CHECK_FALSE((declaration.stretches && declaration.keeps_linearity));
    }
    // A declaration that says nothing is no stretch.
    CHECK_FALSE(ProcessDeclaration{}.stretches);
}

TEST_CASE("every process keeps the size and metadata as declared", "[process]") {
    for (const Process* process : starbench::test::builtin_processes()) {
        const ProcessDeclaration& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(channels);
            const Image original = varied_image(31, 17, channels);
            for (const auto& parameters : usable_parameter_sets(*process, original)) {
                CAPTURE(describe(parameters));
                Image image = original;
                process->apply(image, parameters);
                CHECK_FALSE(image.empty());
                if (declaration.keeps_size) {
                    CHECK(image.width() == original.width());
                    CHECK(image.height() == original.height());
                    // A selection has one channel of weights from 0 to 1.
                    CHECK(image.channels() ==
                          (declaration.makes_selection ? 1 : original.channels()));
                }
                if (declaration.makes_selection) {
                    for (const float weight : image.plane(0)) {
                        CHECK((weight >= 0.0F && weight <= 1.0F));
                    }
                }
                // A process that changes only the header changes nothing else. Flux Calibration
                // records the zero points it measured in the header, which is its purpose, and
                // changes nothing else there.
                if (!declaration.header_only) {
                    starbench::ImageMetadata kept = image.metadata();
                    if (declaration.identifier == starbench::flux_calibration_identifier) {
                        starbench::remove_flux_scale(kept);
                    }
                    CHECK(kept == original.metadata());
                }
            }
        }
    }
}

TEST_CASE("every process gives the same for an image that lends its samples to another header",
          "[process]") {
    // What a document hands to a process: the samples of the target with the metadata of the
    // document. The process must neither change them nor tell them from an image of its own.
    for (const Process* process : starbench::test::builtin_processes()) {
        CAPTURE(process->declaration().identifier);
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(channels);
            const Image own = varied_image(31, 17, channels);
            Image source = own;
            source.metadata() = {};
            const Image before = source;
            const starbench::detail::ImageWithMetadata lent(source, own.metadata());
            for (const auto& parameters : usable_parameter_sets(*process, own)) {
                CAPTURE(describe(parameters));
                Image applied = own;
                process->apply(applied, parameters);
                CHECK(identical(process->result_for(lent.image(), parameters), applied));
                if (process->fitted_model(parameters)) {
                    Image kept = own;
                    const Image model = process->apply_keeping_model(kept, parameters);
                    Image other_model;
                    CHECK(identical(process->result_keeping_model(lent.image(), parameters, {},
                                                                  other_model),
                                    kept));
                    CHECK(identical(other_model, model));
                }
                CHECK(identical(source, before));
            }
        }
    }
}

TEST_CASE("a flux calibration in the header stays only where the process keeps the scale",
          "[process]") {
    // The keywords say what one unit of the samples stands for (starbench/flux_scale.h); a
    // process that scales or maps the samples makes them wrong, so Process::apply removes them
    // unless the process declares keeps_flux_scale.
    for (const Process* process : starbench::test::builtin_processes()) {
        const ProcessDeclaration& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        if (declaration.header_only || declaration.makes_selection) {
            continue;
        }
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(channels);
            Image original = varied_image(31, 17, channels);
            starbench::FluxScale scale;
            scale.channels.resize(channels);
            for (starbench::FluxChannelScale& channel : scale.channels) {
                channel.zero_point = 21.5;
                channel.zero_point_error = 0.01;
                channel.pivot_wavelength = 550.0;
                channel.passband = "invented";
            }
            scale.pixel_scale = 2.0;
            scale.catalogue = "invented";
            starbench::write_flux_scale(original.metadata(), scale);
            original.metadata().keywords.push_back({"OBJECT", std::string("Somewhere"), ""});
            REQUIRE(starbench::holds_flux_scale(original.metadata()));
            for (const auto& parameters : usable_parameter_sets(*process, original)) {
                CAPTURE(describe(parameters));
                Image image = original;
                process->apply(image, parameters);
                // A process that keeps the scale with some settings only says which change it.
                const bool keeps = declaration.keeps_flux_scale &&
                                   !(declaration.changes_flux_scale_with &&
                                     declaration.changes_flux_scale_with(parameters));
                CHECK(starbench::holds_flux_scale(image.metadata()) == keeps);
                // Nothing else goes with it.
                starbench::ImageMetadata without = original.metadata();
                starbench::remove_flux_scale(without);
                starbench::ImageMetadata left = image.metadata();
                starbench::remove_flux_scale(left);
                CHECK(left == without);
            }
        }
    }
    // The processes that keep the scale, so that none joins or leaves the list unseen; Flux
    // Calibration writes the keywords.
    std::vector<std::string> keeping;
    for (const Process* process : starbench::all_processes()) {
        if (process->declaration().keeps_flux_scale) {
            keeping.push_back(process->declaration().identifier);
        }
    }
    std::sort(keeping.begin(), keeping.end());
    const std::vector<std::string> expected = {
        "adaptive_histogram_equalisation",
        "convolution",
        "crop",
        "deepsnr_noise_reduction",
        "faint_stars",
        "flux_calibration",
        "gaussian_blur",
        "gradient_removal",
        "graxpert_background_extraction",
        "graxpert_denoising",
        "halo_removal",
        "line_pattern_removal",
        "multiscale_detail",
        "rc_astro_deconvolution",
        "rc_astro_noise_reduction",
        "rc_astro_star_removal",
        "reference_gradient_removal",
        "resample",
        "rotate",
        "siril_denoise",
        "sky_grid_reprojection",
        "starnet_star_removal",
        "unsharp_mask",
        "wavelet_noise_reduction",
        "wavelet_sharpening",
    };
    CHECK(keeping == expected);
    // A declaration that says nothing does not keep it: the safe side for a new process.
    CHECK_FALSE(ProcessDeclaration{}.keeps_flux_scale);
}

TEST_CASE("a process that can be an adjustment layer reads the metadata only where it says so",
          "[process]") {
    // A document computes an adjustment layer again after a change of the metadata only where
    // its process declares reads_metadata (see "Render cache" at Document::render); every other
    // one must give the same samples, and refuse the same, whatever the header holds. The
    // header has what the processes of the list read: a mosaic pattern, a pedestal, a filter, the
    // camera and pixel size, world coordinates, the time of the observation, data limits, an
    // ICC profile and a display function.
    starbench::ImageMetadata header;
    header.keywords = {
        {"BAYERPAT", std::string("RGGB"), ""},
        {"XBAYROFF", std::int64_t{0}, ""},
        {"YBAYROFF", std::int64_t{0}, ""},
        {"PEDESTAL", std::int64_t{100}, ""},
        {"FILTER", std::string("Ha"), ""},
        {"INSTRUME", std::string("Test camera"), ""},
        {"EXPTIME", 300.0, ""},
        {"GAIN", std::int64_t{100}, ""},
        {"XPIXSZ", 3.76, ""},
        {"YPIXSZ", 3.76, ""},
        {"XBINNING", std::int64_t{2}, ""},
        {"FOCALLEN", 530.0, ""},
        {"CTYPE1", std::string("RA---TAN"), ""},
        {"CTYPE2", std::string("DEC--TAN"), ""},
        {"CRVAL1", 83.8, ""},
        {"CRVAL2", -5.4, ""},
        {"CRPIX1", 16.0, ""},
        {"CRPIX2", 9.0, ""},
        {"CD1_1", -0.0003, ""},
        {"CD1_2", 0.0, ""},
        {"CD2_1", 0.0, ""},
        {"CD2_2", 0.0003, ""},
        {"DATE-OBS", std::string("2024-01-15T22:00:00"), ""},
        {"DATAMIN", 0.0, ""},
        {"DATAMAX", 65535.0, ""},
        {"HISTORY", std::monostate{}, "Starbench: data numbers divided by 65535 to 0..1"},
    };
    header.icc_profile = {std::byte{0x00}, std::byte{0x00}, std::byte{0x02}, std::byte{0x0c}};
    starbench::DisplayFunction display;
    display.channels[0].midtones = 0.25;
    header.display_function = display;

    // The result's samples, or the refusal's message.
    const auto outcome = [](const Process& process, Image image, const ParameterSet& parameters) {
        ExecutionContext context;
        context.composite = true;
        try {
            process.apply(image, parameters, context);
        } catch (const starbench::ProcessError& error) {
            return std::pair<std::optional<Image>, std::string>{std::nullopt, error.what()};
        }
        image.metadata() = {};
        return std::pair<std::optional<Image>, std::string>{std::move(image), ""};
    };
    for (const Process* process : starbench::test::builtin_processes()) {
        const ProcessDeclaration& declaration = process->declaration();
        CAPTURE(declaration.identifier);
        const bool layer = declaration.keeps_size && declaration.repeatable &&
                           !declaration.header_only && !declaration.uses_catalogue &&
                           !declaration.makes_selection &&
                           (!declaration.uses_images || declaration.layer_without_images);
        if (!layer || declaration.reads_metadata) {
            continue;
        }
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(channels);
            const Image plain = varied_image(31, 17, channels, 5);
            Image with_header = plain;
            with_header.metadata() = header;
            for (const auto& parameters : spread_over(usable_parameter_sets(*process, plain), 64)) {
                CAPTURE(describe(parameters));
                const auto without = outcome(*process, plain, parameters);
                const auto with = outcome(*process, with_header, parameters);
                CHECK(with.second == without.second);
                CHECK(with.first.has_value() == without.first.has_value());
                if (with.first && without.first) {
                    CHECK(identical(*with.first, *without.first));
                }
            }
        }
    }
}

// The two checks below run every process many times and take the longest of the suite. Each is
// cut into parts that run as tests of their own, side by side: a part takes the processes whose
// place in the list leaves its number as the remainder, so that a process added to the list falls
// into a part without anything to be kept here.
template <std::size_t Parts>
std::vector<const Process*> part_of(const std::vector<const Process*>& processes,
                                    std::size_t part) {
    std::vector<const Process*> chosen;
    for (std::size_t i = part; i < processes.size(); i += Parts) {
        chosen.push_back(processes[i]);
    }
    return chosen;
}

constexpr std::size_t thread_parts = 16;
constexpr std::size_t tile_parts = 8;

TEMPLATE_TEST_CASE_SIG("the result of every process does not depend on the number of threads",
                       "[process]", ((std::size_t Part), Part), 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10,
                       11, 12, 13, 14, 15) {
    static_assert(Part < thread_parts);
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const Process* process :
         part_of<thread_parts>(starbench::test::builtin_processes(), Part)) {
        CAPTURE(process->declaration().identifier);
        // Large enough for many blocks of a parallel loop, with odd dimensions.
        const Image original = varied_image(613, 409, 3, 7);
        for (const auto& parameters : spread_over(usable_parameter_sets(*process, original), 64)) {
            CAPTURE(describe(parameters));
            Image single = original;
            ExecutionContext one_thread;
            one_thread.thread_limit = 1;
            process->apply(single, parameters, one_thread);

            for (const unsigned threads : {2U, 3U, cores, 0U}) {
                CAPTURE(threads);
                Image multi = original;
                ExecutionContext context;
                context.thread_limit = threads;
                process->apply(multi, parameters, context);
                CHECK(identical(single, multi));
            }
        }
    }
}

TEST_CASE("every process reports rising progress up to 1 on the calling thread", "[process]") {
    for (const Process* process : starbench::test::builtin_processes()) {
        CAPTURE(process->declaration().identifier);
        std::vector<double> fractions;
        bool other_thread = false;
        const auto caller = std::this_thread::get_id();
        ExecutionContext context;
        context.progress = [&](double fraction) {
            fractions.push_back(fraction);
            other_thread = other_thread || std::this_thread::get_id() != caller;
        };
        const Image original = varied_image(613, 409, 3, 11);
        const std::optional<ParameterSet> parameters = last_usable_set(*process, original);
        if (!parameters) {
            continue;
        }
        Image image = original;
        process->apply(image, *parameters, context);
        CHECK_FALSE(other_thread);
        REQUIRE_FALSE(fractions.empty());
        CHECK(fractions.back() == 1.0);
        for (std::size_t i = 0; i < fractions.size(); ++i) {
            CHECK(fractions[i] >= 0.0);
            CHECK(fractions[i] <= 1.0);
            if (i > 0) {
                CHECK(fractions[i] >= fractions[i - 1]);
            }
        }
    }
}

TEST_CASE("a process cancelled before it starts leaves the image untouched", "[process]") {
    for (const Process* process : starbench::test::builtin_processes()) {
        CAPTURE(process->declaration().identifier);
        const Image original = varied_image(613, 409, 3, 11);
        const std::optional<ParameterSet> parameters = last_usable_set(*process, original);
        if (!parameters) {
            continue;
        }
        std::atomic<bool> cancel{true};
        ExecutionContext context;
        context.cancel = &cancel;
        Image image = original;
        CHECK_THROWS_AS(process->apply(image, *parameters, context), ProcessCancelled);
        CHECK(identical(image, original));
    }
}

TEST_CASE("a process cancelled while running leaves the image untouched or complete", "[process]") {
    for (const Process* process : starbench::test::builtin_processes()) {
        CAPTURE(process->declaration().identifier);
        const Image original = varied_image(613, 409, 3, 11);
        const std::optional<ParameterSet> usable = last_usable_set(*process, original);
        if (!usable) {
            continue;
        }
        const ParameterSet& parameters = *usable;
        Image complete = original;
        process->apply(complete, parameters);

        for (const unsigned threads : {1U, 4U, 0U}) {
            CAPTURE(threads);
            std::atomic<bool> cancel{false};
            ExecutionContext context;
            context.cancel = &cancel;
            context.thread_limit = threads;
            // Cancel at the first sign of progress, while work is left.
            context.progress = [&](double fraction) {
                if (fraction > 0.0 && fraction < 1.0) {
                    cancel = true;
                }
            };
            Image image = original;
            bool cancelled = false;
            try {
                process->apply(image, parameters, context);
            } catch (const ProcessCancelled&) {
                cancelled = true;
            }
            CHECK(identical(image, cancelled ? original : complete));
        }
    }
}

TEST_CASE("a process cancelled at its second-to-last progress report leaves the image untouched",
          "[process]") {
    for (const Process* process : starbench::test::builtin_processes()) {
        CAPTURE(process->declaration().identifier);
        const Image original = varied_image(613, 409, 3, 11);
        const std::optional<ParameterSet> usable = last_usable_set(*process, original);
        if (!usable) {
            continue;
        }
        const ParameterSet& parameters = *usable;

        // A process may reuse what it measured on an input it has seen (the document names the
        // input by immutable_input), and then reports less. The run that counts and the run that
        // is cancelled therefore find the process in the same state: both see the input for the
        // first time (each names a copy of its own), or both after a complete run on it.
        for (const bool seen : {false, true}) {
            CAPTURE(seen);
            const auto shared = std::make_shared<const Image>(original);
            const auto input = [&] {
                return seen ? shared : std::make_shared<const Image>(original);
            };
            if (seen) {
                ExecutionContext first;
                first.immutable_input = shared;
                Image image = original;
                process->apply(image, parameters, first);
            }

            // One thread, so that the reports are the same in both runs. The last report comes
            // after the result is in place; the one before it is the last chance to cancel.
            ExecutionContext counting;
            counting.thread_limit = 1;
            const auto counted = input();
            counting.immutable_input = counted;
            std::size_t reports = 0;
            counting.progress = [&](double /*fraction*/) { ++reports; };
            Image complete = original;
            process->apply(complete, parameters, counting);
            REQUIRE(reports >= 2);

            std::atomic<bool> cancel{false};
            ExecutionContext context;
            context.thread_limit = 1;
            context.cancel = &cancel;
            const auto cancelled = input();
            context.immutable_input = cancelled;
            std::size_t report = 0;
            context.progress = [&](double /*fraction*/) {
                if (++report == reports - 1) {
                    cancel = true;
                }
            };
            Image image = original;
            CHECK_THROWS_AS(process->apply(image, parameters, context), ProcessCancelled);
            CHECK(report >= reports - 1);
            CHECK(identical(image, original));
        }
    }
}

TEST_CASE("a process cancelled while measuring leaves nothing that a later run reuses",
          "[process]") {
    for (const Process* process : starbench::test::builtin_processes()) {
        CAPTURE(process->declaration().identifier);
        const Image original = varied_image(201, 133, 3, 17);
        const std::optional<ParameterSet> usable = last_usable_set(*process, original);
        if (!usable) {
            continue;
        }
        const ParameterSet& parameters = *usable;
        // The result of a run on an input the process has not seen.
        const auto unseen = std::make_shared<const Image>(original);
        ExecutionContext plain;
        plain.immutable_input = unseen;
        Image complete = original;
        process->apply(complete, parameters, plain);

        // Measurements come early in most processes; cancel at several points of the run.
        for (const double at : {0.0, 0.02, 0.1, 0.4, 0.7}) {
            CAPTURE(at);
            const auto input = std::make_shared<const Image>(original);
            std::atomic<bool> cancel{false};
            ExecutionContext context;
            context.cancel = &cancel;
            context.immutable_input = input;
            context.progress = [&](double fraction) {
                if (fraction > at && fraction < 1.0) {
                    cancel = true;
                }
            };
            Image image = original;
            try {
                process->apply(image, parameters, context);
            } catch (const ProcessCancelled&) {
                CHECK(identical(image, original));
            }

            // The same input again, after the cancelled run and after a complete one.
            for (int run = 0; run < 2; ++run) {
                CAPTURE(run);
                ExecutionContext again;
                again.immutable_input = input;
                Image next = original;
                process->apply(next, parameters, again);
                CHECK(identical(next, complete));
            }
        }
    }
}

TEST_CASE("processes reject parameter sets of another process and empty images", "[process]") {
    const ProcessDeclaration other{.identifier = "other_process",
                                   .label = "Other",
                                   .summary = "Does nothing.",
                                   .description = "Does nothing.",
                                   .parameters = {},
                                   .keeps_size = true,
                                   .gpu = std::nullopt};
    const ParameterSet foreign(other);
    for (const Process* process : starbench::all_processes()) {
        CAPTURE(process->declaration().identifier);
        Image image = varied_image(4, 3, 1);
        const Image original = image;
        CHECK_THROWS_AS(process->apply(image, foreign), starbench::ParameterError);
        CHECK_THROWS_AS(process->check(foreign), starbench::ParameterError);
        CHECK(identical(image, original));

        Image empty;
        try {
            process->apply(empty, defaults_given(*process));
            FAIL("apply did not throw for an empty image");
        } catch (const starbench::ProcessError& error) {
            CHECK_THAT(error.what(), ContainsSubstring("no image"));
        }
    }
}

// --- GPU implementations ----------------------------------------------------------------------

TEST_CASE("every GPU implementation agrees with the CPU within the declared tolerance",
          "[process][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const Process* process : processes_with_gpu(true)) {
            const double tolerance = process->declaration().gpu->tolerance;
            CAPTURE(process->declaration().identifier, tolerance);
            double largest = 0.0;
            // Mono and RGB, odd sizes, one large enough for several tiles of the parallel loop.
            for (const auto& [width, height, channels, dark] :
                 {std::tuple{31, 17, 1, false}, std::tuple{613, 409, 3, false},
                  std::tuple{613, 409, 3, true}, std::tuple{1, 1, 1, false},
                  std::tuple{257, 3, 3, true}, std::tuple{3, 129, 1, true}}) {
                CAPTURE(width, height, channels, dark);
                const Image original =
                    special_image(static_cast<std::size_t>(width), static_cast<std::size_t>(height),
                                  static_cast<std::size_t>(channels), 5, dark);
                for (const auto& parameters : example_parameter_sets(*process)) {
                    CAPTURE(describe(parameters));
                    Image cpu = original;
                    Image gpu = original;
                    try {
                        process->apply(cpu, parameters);
                    } catch (const starbench::ProcessError& error) {
                        // An image the process refuses, such as one whose background is below 0:
                        // the GPU implementation refuses it in the same words.
                        CHECK_THROWS_MATCHES(process->apply(gpu, parameters, on_device(device)),
                                             starbench::ProcessError,
                                             Catch::Matchers::Message(error.what()));
                        CHECK(identical(gpu, original));
                        continue;
                    }
                    process->apply(gpu, parameters, on_device(device));
                    CHECK(gpu.metadata() == original.metadata());
                    const Agreement result = agreement(cpu, gpu, tolerance);
                    CHECK(result.disagreeing == 0);
                    largest = std::max(largest, result.largest_difference);
                }
            }
            WARN(process->declaration().identifier << " on " << device.info().name
                                                   << ": largest difference " << largest
                                                   << " (tolerance " << tolerance << ")");
        }
    });
}

TEMPLATE_TEST_CASE_SIG("the GPU result of every process does not depend on the tile size",
                       "[process][gpu]", ((std::size_t Part), Part), 0, 1, 2, 3, 4, 5, 6, 7) {
    static_assert(Part < tile_parts);
    on_each_device([](GpuDevice& device) {
        for (const Process* process : part_of<tile_parts>(processes_with_gpu(true), Part)) {
            CAPTURE(process->declaration().identifier);
            for (const auto& [width, height, limits] :
                 {std::tuple{97, 61,
                             std::vector<std::size_t>{97 * 61, 97 * 7, 40 * 30, 30 * 30, 13 * 11}},
                  std::tuple{23, 19, std::vector<std::size_t>{23 * 19 / 2, 23 * 2, 6, 1}}}) {
                CAPTURE(width, height);
                const Image original = special_image(static_cast<std::size_t>(width),
                                                     static_cast<std::size_t>(height), 3, 9, true);
                for (const auto& parameters : example_parameter_sets(*process)) {
                    CAPTURE(describe(parameters));
                    Image whole = original;
                    process->apply(whole, parameters, on_device(device));
                    for (const std::size_t limit : limits) {
                        CAPTURE(limit);
                        Image tiled = original;
                        try {
                            process->apply(tiled, parameters, on_device(device, limit));
                        } catch (const GpuError& error) {
                            // Tiles too small for the margins of a kernel are refused, and the
                            // image stays as it was.
                            CHECK_THAT(error.what(),
                                       ContainsSubstring("on every side of each tile"));
                            CHECK(identical(tiled, original));
                            continue;
                        }
                        CHECK(identical(tiled, whole));
                    }
                }
            }
        }
    });
}

TEST_CASE("every GPU implementation reports rising progress up to 1 on the calling thread",
          "[process][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const Process* process : processes_with_gpu(true)) {
            CAPTURE(process->declaration().identifier);
            for (const std::size_t limit : {std::size_t{0}, std::size_t{5000}}) {
                CAPTURE(limit);
                std::vector<double> fractions;
                bool other_thread = false;
                const auto caller = std::this_thread::get_id();
                ExecutionContext context = on_device(device, limit);
                context.progress = [&](double fraction) {
                    fractions.push_back(fraction);
                    other_thread = other_thread || std::this_thread::get_id() != caller;
                };
                Image image = special_image(201, 77, 3, 11, true);
                process->apply(image, device_parameter_set(*process), context);
                CHECK_FALSE(other_thread);
                REQUIRE_FALSE(fractions.empty());
                CHECK(fractions.back() == 1.0);
                CHECK(fractions.front() >= 0.0);
                CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            }
        }
    });
}

TEST_CASE("a cancelled GPU run leaves the image untouched", "[process][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const Process* process : processes_with_gpu(true)) {
            CAPTURE(process->declaration().identifier);
            const Image original = special_image(201, 77, 3, 11, true);
            const ParameterSet parameters = device_parameter_set(*process);

            // Tiles of 4000 pixels: several for the image, and room for the margin of every
            // kernel (Unsharp Mask with Star protection needs 28 pixels on every side).
            std::atomic<bool> cancel{true};
            ExecutionContext context = on_device(device, 4000);
            context.cancel = &cancel;
            Image image = original;
            CHECK_THROWS_AS(process->apply(image, parameters, context), ProcessCancelled);
            CHECK(identical(image, original));

            // Cancelled at the first sign of progress, while tiles are left.
            cancel = false;
            context.progress = [&](double fraction) {
                if (fraction > 0.0 && fraction < 1.0) {
                    cancel = true;
                }
            };
            CHECK_THROWS_AS(process->apply(image, parameters, context), ProcessCancelled);
            CHECK(identical(image, original));
        }
    });
}

TEST_CASE("a failing GPU run leaves the image untouched", "[process][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const Process* process : processes_with_gpu(true)) {
            CAPTURE(process->declaration().identifier);
            const Image original = special_image(201, 77, 3, 13, true);
            const ParameterSet parameters = device_parameter_set(*process);

            // A device failure in the middle of the run, after some tiles were copied into the
            // result: the error passes through unchanged and nothing falls back to the CPU.
            std::size_t tiles_done = 0;
            ExecutionContext context = on_device(device, 4000);
            context.progress = [&](double fraction) {
                if (fraction > 0.0 && ++tiles_done == 3) {
                    throw GpuError("device failed for the test");
                }
            };
            Image image = original;
            CHECK_THROWS_MATCHES(
                process->apply(image, parameters, context), GpuError,
                Catch::Matchers::MessageMatches(ContainsSubstring("device failed for the test")));
            CHECK(identical(image, original));

            // A device that was moved from cannot be used at all.
            GpuDevice other = starbench::open_gpu_device(device.info().index);
            const GpuDevice moved = std::move(other);
            CHECK_THROWS_AS(process->apply(image, parameters, on_device(other)), std::logic_error);
            CHECK(identical(image, original));

            // Parameters are checked before the device is used.
            ParameterSet foreign = parameters;
            for (const Process* candidate : starbench::all_processes()) {
                if (candidate != process) {
                    foreign = candidate->default_parameters();
                    break;
                }
            }
            CHECK_THROWS_AS(process->apply(image, foreign, on_device(other)),
                            starbench::ParameterError);
            CHECK(identical(image, original));
        }
    });
}

TEST_CASE("processes without a GPU implementation run on the CPU when a device is given",
          "[process][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const Process* process : processes_with_gpu(false)) {
            CAPTURE(process->declaration().identifier);
            const Image original = special_image(97, 61, 3, 17);
            for (const auto& parameters : usable_parameter_sets(*process, original)) {
                CAPTURE(describe(parameters));
                Image cpu = original;
                process->apply(cpu, parameters);
                Image with_device = original;
                process->apply(with_device, parameters, on_device(device, 7));
                CHECK(identical(with_device, cpu));
            }
        }
        // Nothing was compiled for the device.
        CHECK(device.compiled_kernel_count() == 0);
    });
}

namespace {

/// A process with a label and one parameter, for the declaration translator.
class LabelledProcess final : public Process {
  public:
    LabelledProcess() : Process(declared()) {}

  private:
    static ProcessDeclaration declared() {
        starbench::RealParameter amount;
        amount.default_value = 0.5;
        ParameterDeclaration parameter;
        parameter.identifier = "amount";
        parameter.label = "Amount";
        parameter.help = "How much.";
        parameter.kind = amount;
        ProcessDeclaration declaration;
        declaration.identifier = "test_labelled";
        declaration.label = "Labelled";
        declaration.summary = "Leaves the image as it is.";
        declaration.description = "Leaves the image as it is.";
        declaration.parameters = {parameter};
        declaration.keeps_size = true;
        return declaration;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& /*parameters*/,
                                const ExecutionContext& /*context*/) const override {
        return input;
    }
};

} // namespace

TEST_CASE("a process keeps the English of its declaration beside the translated one", "[process]") {
    // Without a translator both are the same declaration.
    {
        const LabelledProcess process;
        CHECK(&process.source_declaration() == &process.declaration());
    }
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_declaration_translator({}); }
    } restore;
    starbench::set_declaration_translator([](std::string_view /*process*/, std::string_view text) {
        return "<" + std::string(text) + ">";
    });
    const LabelledProcess process;
    CHECK(process.declaration().label == "<Labelled>");
    CHECK(process.declaration().parameters.at(0).label == "<Amount>");
    CHECK(process.source_declaration().label == "Labelled");
    CHECK(process.source_declaration().parameters.at(0).label == "Amount");
    CHECK(process.source_declaration().parameters.at(0).help == "How much.");
    // Identifiers and defaults are the same in both.
    CHECK(process.source_declaration().identifier == process.declaration().identifier);
    CHECK(process.source_declaration().parameters.at(0).identifier == "amount");
    // The engine's messages name the process in English, in every program.
    Image empty;
    CHECK_THROWS_MATCHES(process.apply(empty, process.default_parameters()),
                         starbench::ProcessError,
                         Catch::Matchers::Message("Labelled: there is no image to process"));
}
