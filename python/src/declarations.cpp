// SPDX-License-Identifier: GPL-3.0-or-later

// The process declarations as Python objects: ProcessDeclaration, ParameterDeclaration,
// ChoiceOption and Credit, read-only copies of the engine's declarations. The package generates
// the function of each process, its signature and its docstring from them.

#include "binding.h"

#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

namespace starbench::python {

namespace {

py::object value_object(const ParameterValue& value) {
    return std::visit(
        [](const auto& v) -> py::object {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, bool>) {
                return py::bool_(v);
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return py::int_(v);
            } else if constexpr (std::is_same_v<T, double>) {
                return py::float_(v);
            } else if constexpr (std::is_same_v<T, std::string>) {
                return py::str(v);
            } else {
                py::list points;
                for (const Point& point : v) {
                    points.append(py::make_tuple(py::float_(point.x), py::float_(point.y)));
                }
                return py::tuple(points);
            }
        },
        value);
}

/// A field of point list parameters as a Python object, or None for the other types.
template <typename Field>
py::object point_list_field(const ParameterDeclaration& parameter, Field field) {
    if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
        return field(*points);
    }
    return py::none();
}

/// A field of the numeric kinds (integer and real) as a Python object, or None for the others.
template <typename Field>
py::object numeric_field(const ParameterDeclaration& parameter, Field field) {
    return std::visit(
        [&](const auto& kind) -> py::object {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, IntegerParameter> ||
                          std::is_same_v<Kind, RealParameter>) {
                return field(kind);
            } else {
                return py::none();
            }
        },
        parameter.kind);
}

/// A condition as a dict, in the form the MCP server gives it (app/src/mcp_schema.cpp).
py::dict condition_object(const ParameterCondition& condition) {
    py::dict entry;
    entry["parameter"] = condition.parameter;
    if (condition.options.empty()) {
        entry["on"] = condition.when_on;
    } else {
        entry["options"] = py::tuple(py::cast(condition.options));
    }
    const auto add = [&entry](const char* key, const std::vector<ParameterCondition>& conditions) {
        if (!conditions.empty()) {
            py::list list;
            for (const ParameterCondition& each : conditions) {
                list.append(condition_object(each));
            }
            entry[key] = py::tuple(list);
        }
    };
    add("all", condition.all);
    add("any", condition.any);
    return entry;
}

std::string scale_name(ControlScale scale) {
    return scale == ControlScale::logarithmic ? "logarithmic" : "linear";
}

std::string parameter_repr(const ParameterDeclaration& parameter) {
    return "<starbench.ParameterDeclaration " + parameter.identifier + ": " +
           std::string(parameter_type_name(parameter.type())) + ", default " +
           parameter_value_text(parameter, parameter.default_value()) +
           (parameter.advanced ? ", advanced>" : ">");
}

std::string process_repr(const ProcessDeclaration& declaration) {
    std::string text = "<starbench.ProcessDeclaration " + declaration.identifier + ": " +
                       std::to_string(declaration.parameters.size()) +
                       (declaration.parameters.size() == 1 ? " parameter" : " parameters");
    if (declaration.gpu) {
        text += ", GPU tolerance " +
                py::repr(py::float_(declaration.gpu->tolerance)).cast<std::string>();
    }
    return text + ">";
}

std::vector<ProcessDeclaration> process_declarations() {
    std::vector<ProcessDeclaration> declarations;
    for (const Process* process : all_processes()) {
        declarations.push_back(process->declaration());
    }
    return declarations;
}

} // namespace

py::object parameter_value_object(const ParameterValue& value) { return value_object(value); }

void register_declarations(py::module_& m) {
    py::class_<Credit>(m, "Credit",
                       "A credit to another free program whose method, idea, defaults, code or "
                       "data a process takes up; str() gives it in one line with its licence and "
                       "address.")
        .def_property_readonly(
            "kind", [](const Credit& credit) { return std::string(credit_kind_name(credit.kind)); },
            "What was taken: 'method', 'idea', 'defaults', 'code' or 'data'.")
        .def_property_readonly(
            "work", [](const Credit& credit) { return credit.work; },
            "The tool, script or method, such as 'Star Stretch'.")
        .def_property_readonly(
            "program", [](const Credit& credit) { return credit.program; },
            "The program it belongs to; an empty str where the work stands on its own.")
        .def_property_readonly(
            "author", [](const Credit& credit) { return credit.author; }, "Its author or authors.")
        .def_property_readonly(
            "licence", [](const Credit& credit) { return credit.licence; },
            "The SPDX identifier of its licence, such as 'GPL-3.0'.")
        .def_property_readonly(
            "address", [](const Credit& credit) { return credit.address; },
            "Where it is published.")
        .def_property_readonly(
            "part", [](const Credit& credit) { return credit.part; },
            "The part of the process the credit is for; an empty str for the whole process.")
        .def_property_readonly(
            "text", [](const Credit& credit) { return credit_text(credit); },
            "The credit in one line, as the program's process window shows it, such as "
            "'Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek'.")
        .def("__str__", [](const Credit& credit) { return credit_full_text(credit); })
        .def("__repr__",
             [](const Credit& credit) { return "<starbench.Credit " + credit_text(credit) + ">"; });

    py::class_<ChoiceOption>(m, "ChoiceOption", "One option of a choice parameter.")
        .def_property_readonly(
            "identifier", [](const ChoiceOption& option) { return option.identifier; },
            "The value of the parameter when this option is chosen.")
        .def_property_readonly("label", [](const ChoiceOption& option) { return option.label; })
        .def_property_readonly("help", [](const ChoiceOption& option) { return option.help; })
        .def_property_readonly(
            "group", [](const ChoiceOption& option) { return option.group; },
            "The group the option is listed under, such as the maker of a camera's sensor; an "
            "empty str for none.")
        .def_property_readonly(
            "unusual",
            [](const ChoiceOption& option) { return option.offer == OptionOffer::on_request; },
            "True for an option that does not belong in the list but is valid, such as a "
            "filter for the whole camera chosen as a mono camera's red filter.")
        .def("__repr__", [](const ChoiceOption& option) {
            return "<starbench.ChoiceOption " + option.identifier + ": " + option.label + ">";
        });

    py::class_<ParameterDeclaration>(
        m, "ParameterDeclaration",
        "The declaration of one parameter of a process: what it is called, what it does, its "
        "type, its default and the values it allows. Fields that do not apply to the type are "
        "None.")
        .def_property_readonly(
            "identifier",
            [](const ParameterDeclaration& parameter) { return parameter.identifier; },
            "The keyword argument of the parameter, such as 'black_point'.")
        .def_property_readonly(
            "label", [](const ParameterDeclaration& parameter) { return parameter.label; },
            "Short name for the user, such as 'Black point'.")
        .def_property_readonly(
            "help", [](const ParameterDeclaration& parameter) { return parameter.help; },
            "What the parameter does and when to change it.")
        .def_property_readonly(
            "advanced", [](const ParameterDeclaration& parameter) { return parameter.advanced; },
            "Whether most users can leave the parameter at its default.")
        .def_property_readonly(
            "group", [](const ParameterDeclaration& parameter) { return parameter.group; },
            "The group of the parameter, such as 'Points': the section the program shows it "
            "in, with the parameters of the same group around it. Empty for none.")
        .def_property_readonly(
            "type",
            [](const ParameterDeclaration& parameter) {
                return std::string(parameter_type_name(parameter.type()));
            },
            "'boolean' (a bool), 'integer' (an int), 'real' (a float; an int is accepted), "
            "'choice' (the identifier of an option, a str), 'point_list' (a sequence of (x, y) "
            "pairs of numbers; the default is a tuple of tuples of floats) or 'text' (a str).")
        .def_property_readonly(
            "default",
            [](const ParameterDeclaration& parameter) {
                return value_object(parameter.default_value());
            },
            "The default value.")
        .def_property_readonly(
            "minimum",
            [](const ParameterDeclaration& parameter) {
                return numeric_field(parameter, [](const auto& kind) {
                    return value_object(ParameterValue(kind.minimum));
                });
            },
            "The smallest allowed value (inclusive) of an integer or real parameter.")
        .def_property_readonly(
            "minimum_positive",
            [](const ParameterDeclaration& parameter) -> py::object {
                if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
                    return py::float_(real->minimum_positive);
                }
                return py::none();
            },
            "For a real parameter where 0 switches a limit off, the smallest positive setting. "
            "0 for other real parameters, None for other types.")
        .def_property_readonly(
            "maximum",
            [](const ParameterDeclaration& parameter) {
                return numeric_field(parameter, [](const auto& kind) {
                    return value_object(ParameterValue(kind.maximum));
                });
            },
            "The largest allowed value (inclusive) of an integer or real parameter.")
        .def_property_readonly(
            "step",
            [](const ParameterDeclaration& parameter) {
                return numeric_field(parameter, [](const auto& kind) {
                    return value_object(ParameterValue(kind.step));
                });
            },
            "The suggested change per step of a control, for integer and real parameters.")
        .def_property_readonly(
            "scale",
            [](const ParameterDeclaration& parameter) {
                return numeric_field(parameter, [](const auto& kind) -> py::object {
                    return py::str(scale_name(kind.scale));
                });
            },
            "How a control moves through the range of an integer or real parameter: 'linear' or "
            "'logarithmic'.")
        .def_property_readonly(
            "unit",
            [](const ParameterDeclaration& parameter) {
                return numeric_field(
                    parameter, [](const auto& kind) -> py::object { return py::str(kind.unit); });
            },
            "The unit of an integer or real parameter, such as 'px'; '' for none.")
        .def_property_readonly(
            "decimals",
            [](const ParameterDeclaration& parameter) -> py::object {
                if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
                    return py::int_(real->decimals);
                }
                if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
                    return py::int_(points->decimals);
                }
                return py::none();
            },
            "The number of decimals a control shows, for real parameters and for the coordinates "
            "of point list parameters.")
        .def_property_readonly(
            "minimum_count",
            [](const ParameterDeclaration& parameter) {
                return point_list_field(parameter, [](const PointListParameter& points) {
                    return py::object(py::int_(points.minimum_count));
                });
            },
            "The fewest points of a point list parameter.")
        .def_property_readonly(
            "maximum_count",
            [](const ParameterDeclaration& parameter) {
                return point_list_field(parameter, [](const PointListParameter& points) {
                    return py::object(py::int_(points.maximum_count));
                });
            },
            "The most points of a point list parameter.")
        .def_property_readonly(
            "x_range",
            [](const ParameterDeclaration& parameter) {
                return point_list_field(parameter, [](const PointListParameter& points) {
                    return py::object(py::make_tuple(points.x_minimum, points.x_maximum));
                });
            },
            "The smallest and largest x (inclusive) of the points of a point list parameter, as "
            "a tuple. x must increase from point to point.")
        .def_property_readonly(
            "y_range",
            [](const ParameterDeclaration& parameter) {
                return point_list_field(parameter, [](const PointListParameter& points) {
                    return py::object(py::make_tuple(points.y_minimum, points.y_maximum));
                });
            },
            "The smallest and largest y (inclusive) of the points of a point list parameter, as "
            "a tuple.")
        .def_property_readonly(
            "maximum_length",
            [](const ParameterDeclaration& parameter) -> py::object {
                if (const auto* text = std::get_if<TextParameter>(&parameter.kind)) {
                    return py::int_(text->maximum_length);
                }
                return py::none();
            },
            "The most bytes (in UTF-8) of a text parameter.")
        .def_property_readonly(
            "examples",
            [](const ParameterDeclaration& parameter) -> py::object {
                py::list examples;
                if (const auto* points = std::get_if<PointListParameter>(&parameter.kind)) {
                    for (const auto& example : points->examples) {
                        examples.append(value_object(example));
                    }
                } else if (const auto* text = std::get_if<TextParameter>(&parameter.kind)) {
                    for (const auto& example : text->examples) {
                        examples.append(value_object(example));
                    }
                } else {
                    return py::none();
                }
                return py::tuple(examples);
            },
            "Values other than the default that show what a point list or text parameter can "
            "do, as a tuple; None for the other types.")
        .def_property_readonly(
            "choices",
            [](const ParameterDeclaration& parameter) -> py::object {
                if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
                    py::list options;
                    for (const ChoiceOption& option : choice_options(*choice)) {
                        if (option_offered(option)) {
                            options.append(py::cast(option, py::return_value_policy::copy));
                        }
                    }
                    return py::tuple(options);
                }
                return py::none();
            },
            "The options of a choice parameter, as a tuple of ChoiceOption; copies of other "
            "curves that are not offered but stay valid are left out.")
        .def_property_readonly(
            "used_when",
            [](const ParameterDeclaration& parameter) -> py::object {
                if (parameter.used_when) {
                    return condition_object(*parameter.used_when);
                }
                return py::none();
            },
            "When the parameter is used, as a dict; None for one that is always used. "
            "'parameter' names another parameter, and the condition holds while that one is used "
            "and has one of 'options' (a choice) or is 'on' (a boolean: True or False). 'any' "
            "holds conditions of which one is enough in its place, 'all' those that must hold as "
            "well; both are tuples of such dicts and are there only where needed.")
        .def("__repr__", &parameter_repr);

    py::class_<ProcessDeclaration>(
        m, "ProcessDeclaration",
        "The declaration of a process: everything a user needs to know about it and its "
        "parameters. The function of the process, its signature and its docstring are generated "
        "from it.")
        .def_property_readonly(
            "identifier",
            [](const ProcessDeclaration& declaration) { return declaration.identifier; },
            "The name of the process, such as 'midtone_stretch'; also the name of its function.")
        .def_property_readonly(
            "label", [](const ProcessDeclaration& declaration) { return declaration.label; },
            "The name shown to the user, such as 'Histogram Stretch'.")
        .def_property_readonly(
            "summary", [](const ProcessDeclaration& declaration) { return declaration.summary; },
            "One sentence that says what the process does.")
        .def_property_readonly(
            "description",
            [](const ProcessDeclaration& declaration) { return declaration.description; },
            "What the process does, when to use it and how the parameters work together; "
            "paragraphs are separated by an empty line.")
        .def_property_readonly(
            "credits",
            [](const ProcessDeclaration& declaration) {
                py::list credits;
                for (const Credit& credit : declaration.credits) {
                    credits.append(py::cast(credit, py::return_value_policy::copy));
                }
                return py::tuple(credits);
            },
            "The other free programs whose method, idea, defaults, code or data the process takes "
            "up, as a tuple of Credit; empty for most.")
        .def_property_readonly(
            "keeps_size",
            [](const ProcessDeclaration& declaration) { return declaration.keeps_size; },
            "Whether the result always has the width, height and channels of the input (for a "
            "process that makes a selection, see makes_selection: the width and height, with "
            "one channel).")
        .def_property_readonly(
            "every_layer",
            [](const ProcessDeclaration& declaration) { return declaration.every_layer; },
            "Whether the process always acts on the pixels of every pixel layer of a document, "
            "whichever layer is active or named and whatever is selected (convert_to_srgb), "
            "because it changes the samples together with the header that explains them.")
        .def_property_readonly(
            "keeps_linearity",
            [](const ProcessDeclaration& declaration) { return declaration.keeps_linearity; },
            "Whether a linear image is still linear after the process (it still needs a stretch "
            "to be seen). False for stretches, curves and processes whose effect depends on what "
            "the user writes: their result counts as stretched.")
        .def_property_readonly(
            "linearity_depends_on_settings",
            [](const ProcessDeclaration& declaration) {
                return declaration.keeps_linearity &&
                       static_cast<bool>(declaration.changes_linearity_with);
            },
            "Whether some settings of a process that keeps linearity make its result count as "
            "stretched, as the description says (convolution's Absolute and Rescaled): "
            "keeps_linearity then holds for the other settings only.")
        .def_property_readonly(
            "pointwise",
            [](const ProcessDeclaration& declaration) { return declaration.pointwise; },
            "Whether each pixel of the result depends only on the same pixel of the image and on "
            "the parameters (not on other pixels, statistics of the image or the position), so "
            "that the result for some of the pixels is the result for the whole image there. "
            "With the default parameters; settings found from the image (such as "
            "arcsinh_stretch's strength_from='background') measure the whole image.")
        .def_property_readonly(
            "repeatable",
            [](const ProcessDeclaration& declaration) { return declaration.repeatable; },
            "Whether running the process again on the same input gives the same samples, bit "
            "for bit. False for bridges to external tools, whose result can change with the "
            "tool's version, model and hardware.")
        .def_property_readonly(
            "external_tool",
            [](const ProcessDeclaration& declaration) -> std::optional<std::string> {
                if (declaration.external_tool.empty()) {
                    return std::nullopt;
                }
                return declaration.external_tool;
            },
            "For a bridge, the identifier of the external tool that does the work (see "
            "external_tools()); None for the processes of Starbench itself.")
        .def_property_readonly(
            "uses_catalogue",
            [](const ProcessDeclaration& declaration) { return declaration.uses_catalogue; },
            "Whether the process can ask the star catalogue (spectrophotometric_colour_calibration "
            "with factors='fit', for one). Applied with starbench.apply or its function it has no "
            "catalogue and refuses settings that need one. With a catalogue run calibrate_colour, "
            "calibrate_flux, remove_gradient_by_reference and match_fields; "
            "broadband_star_colour has no such function.")
        .def_property_readonly(
            "uses_images",
            [](const ProcessDeclaration& declaration) { return declaration.uses_images; },
            "Whether the process can read another image besides the one it changes (linear_fit, "
            "whose reference is another image; lrgb_combination, whose luminance, red, green and "
            "blue are; pixel_math, whose expression names them with image(\"name\"); "
            "convolution, whose kernel can be one). Applied "
            "with starbench.apply or its function it has no other images and refuses such "
            "settings; fit_to_reference, lrgb_combine, pixel_math_images and "
            "convolve_with_image run them with the images given as images.")
        .def_property_readonly(
            "makes_selection",
            [](const ProcessDeclaration& declaration) { return declaration.makes_selection; },
            "Whether the result is a selection: a single-channel image of weights from 0 to 1 "
            "(1 selected, 0 not), whatever the channels of the input.")
        .def_property_readonly(
            "gpu_tolerance",
            [](const ProcessDeclaration& declaration) -> std::optional<double> {
                if (declaration.gpu) {
                    return declaration.gpu->tolerance;
                }
                return std::nullopt;
            },
            "The largest difference per sample between the reference GPU result and the CPU "
            "result. None if the reference runs only on the CPU. See fast_gpu_tolerance for "
            "the fast variant.")
        .def_property_readonly(
            "fast_gpu_tolerance",
            [](const ProcessDeclaration& declaration) -> std::optional<double> {
                if (declaration.fast_gpu) {
                    return declaration.fast_gpu->tolerance;
                }
                return std::nullopt;
            },
            "For a process with a fast GPU variant, in 32-bit floating point (gpu_accuracy="
            "\"fast\"), the largest difference between a sample of its result and the CPU's, for "
            "samples from 0 to 1; None for a process without one.")
        .def_property_readonly(
            "parameters",
            [](const ProcessDeclaration& declaration) {
                py::list parameters;
                for (const ParameterDeclaration& parameter : declaration.parameters) {
                    parameters.append(py::cast(parameter, py::return_value_policy::copy));
                }
                return py::tuple(parameters);
            },
            "The parameters, as a tuple of ParameterDeclaration in the order a user interface "
            "shows them.")
        .def_property_readonly(
            "folded_groups",
            [](const ProcessDeclaration& declaration) {
                py::list groups;
                for (const std::string& group : declaration.folded_groups) {
                    groups.append(group);
                }
                return py::tuple(groups);
            },
            "Groups of parameters whose sections the program shows folded at first although "
            "they are not advanced, as a tuple of str; sections of advanced parameters start "
            "folded anyway.")
        .def(
            "parameter",
            [](const ProcessDeclaration& declaration, const std::string& identifier) {
                if (const ParameterDeclaration* parameter =
                        declaration.find_parameter(identifier)) {
                    return *parameter;
                }
                throw py::key_error(declaration.identifier + " has no parameter '" + identifier +
                                    "'");
            },
            py::arg("identifier"), "The parameter with the given identifier; KeyError if none.")
        .def("__repr__", &process_repr);

    m.def("process_declarations", &process_declarations,
          "The declarations of all processes, in the order of the engine's process list.");
}

} // namespace starbench::python
