// SPDX-License-Identifier: GPL-3.0-or-later

// line_pattern_removal: the offsets of rows and columns of a sensor (banding) and of lines that
// are wrong over part of their length, measured on the sky background and subtracted, by
// remove_line_pattern (starbench/line_pattern.h, frames/line_pattern.cpp, which gives the method
// and its sources). The pattern itself is the correction layer: subtracted from the image by the
// blend mode Subtract it gives the result bit for bit, so the program can keep it as such a layer
// (FittedModel), and Result: Line pattern shows it.

#include <starbench/line_pattern.h>
#include <starbench/process.h>

#include <memory>
#include <optional>
#include <string>

namespace starbench::processes {

namespace {

ProcessDeclaration line_pattern_removal_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "line_pattern_removal";
    declaration.label = "Line Pattern Removal";
    declaration.summary = "Removes offsets that differ from row to row or column to column of the "
                          "sensor (banding) and lines that are too bright or too dark over part of "
                          "their length.";
    declaration.description =
        "Many cameras add an offset to each row or column of the sensor that differs from line "
        "to line and from frame to frame: banding, most visible in short and narrowband "
        "exposures and in the stack of many such frames. Some sensors also have lines that sit "
        "higher or lower than their neighbours from one pixel on. This process measures each "
        "line against the sky background beside it and subtracts the difference; the sky "
        "gradient, stars, nebulae and galaxies stay.\n"
        "\n"
        "The pattern lies on the sensor, so it is best removed from each light frame before "
        "registration, when the lines of all frames still lie on the rows and columns of the "
        "image: for files, use the section Line Pattern of Cosmetic Correction. On a stack it "
        "removes what the frames had in common, as long as the stack was not rotated against "
        "them.\n"
        "\n"
        "How it works: a smooth background surface is measured on cells of Background scale "
        "pixels and taken away; the rest of each line, compared with the lines beside it and "
        "leaving out stars and the parts of nebulae and galaxies that stand out from the sky by "
        "more than Object limit, gives the line's offset. A bright object therefore does not "
        "darken its rows, which a plain median of each line does. Rows or columns that show no "
        "more pattern than the noise of the "
        "measurement are left as they are. Partly defective lines finds lines whose offset "
        "changes part way, such as a column that sits higher from one row downwards, and "
        "corrects each part on its own. A raw colour frame whose header names its Bayer pattern "
        "is measured colour by colour.\n"
        "\n"
        "Result: Line pattern shows what is subtracted instead of the corrected image. Values "
        "are not clipped and nothing is scaled, so a linear image stays linear. Each subtracted "
        "offset is a mean of the line's samples and carries a little of their noise, about the "
        "noise over the root of the line's length. A pattern that is as wide as the background "
        "cells, and objects that fill nearly a whole line, cannot be told from the background; a "
        "line whose offset changes gradually along it needs Pieces along a line. Lines whose "
        "pixels are dead, saturated or respond differently to light are defects for Cosmetic "
        "Correction, not offsets.";
    declaration.keeps_size = true;
    declaration.keeps_linearity = true;
    // It subtracts offsets and scales nothing, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // A reduced copy would mislead (ReducedPreview): the pattern lies in single lines of pixels,
    // which a reduced copy averages away, and it is measured on the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    // The Bayer pattern of the header decides whether the colours are measured apart.
    declaration.reads_metadata = true;

    const ParameterCondition when_partial{.parameter = "partial"};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "lines",
            .label = "Lines",
            .help = "Which lines carry the pattern: rows, columns, or both (the default). Lines "
                    "of a direction that show no pattern are left as they are, so both is "
                    "safe.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = "both",
                                                         .label = "Rows and columns",
                                                         .help = "Rows first, then columns."},
                                            ChoiceOption{.identifier = "rows",
                                                         .label = "Rows",
                                                         .help = "Horizontal lines only."},
                                            ChoiceOption{.identifier = "columns",
                                                         .label = "Columns",
                                                         .help = "Vertical lines only."},
                                        },
                                    .default_value = "both"},
        },
        ParameterDeclaration{
            .identifier = "partial",
            .label = "Partly defective lines",
            .help = "Also finds lines whose offset changes part way along them, such as a column "
                    "that sits higher from one row downwards, and corrects each part on its own.",
            .kind = BooleanParameter{.default_value = true},
        },
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "The corrected image (the default), or the line pattern that is subtracted "
                    "from it, to see what goes.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "corrected",
                                         .label = "Corrected image",
                                         .help = "The image with the line pattern subtracted."},
                            ChoiceOption{.identifier = "pattern",
                                         .label = "Line pattern",
                                         .help = "The offsets that are subtracted, in place of the "
                                                 "image. Laid above the image as a layer with the "
                                                 "blend mode Subtract it gives the corrected image "
                                                 "exactly."},
                        },
                    .default_value = "corrected"},
        },
        ParameterDeclaration{
            .identifier = "pieces",
            .label = "Pieces along a line",
            .help = "How many pieces each line is measured in. 1 (the default) gives each line "
                    "one offset; more follow an offset that changes gradually along the line, "
                    "each piece measured with more noise.",
            .kind = IntegerParameter{.default_value = 1,
                                     .minimum = 1,
                                     .maximum = 16,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "partial_limit",
            .label = "Step limit",
            .help = "How certain a change of a line's offset part way must be to be corrected: "
                    "its size over its uncertainty. Lower finds weaker changes and risks taking "
                    "the noise for one. Only with Partly defective lines.",
            .kind = RealParameter{.default_value = 8.0,
                                  .minimum = 4.0,
                                  .maximum = 50.0,
                                  .step = 0.5,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
            .used_when = when_partial,
        },
        ParameterDeclaration{
            .identifier = "protection",
            .label = "Object limit",
            .help = "Areas brighter than the smoothed background by more than this many noise "
                    "widths, or darker by more than twice as many, are left out of the "
                    "measurement of their lines: stars, nebulae, galaxies and dark clouds. Lower "
                    "protects fainter objects and measures each line on fewer pixels.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 1.5,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "background_scale",
            .label = "Background scale",
            .help = "The size of the cells of the background surface, in pixels; each line is "
                    "also compared with the lines within a quarter of this on each side. A "
                    "pattern that changes over fewer lines than about half of this is removed, "
                    "broader shading stays as background.",
            .kind = RealParameter{.default_value = 64.0,
                                  .minimum = 16.0,
                                  .maximum = 1024.0,
                                  .step = 1.0,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "px",
                                  .decimals = 0},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "per_colour",
            .label = "Each colour on its own",
            .help = "In a raw colour frame whose header names its Bayer pattern, each colour of "
                    "the pattern is measured and corrected as an image of its own. Off measures "
                    "the frame as one image.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
        },
    };
    return declaration;
}

LinePatternOptions options_of(const ParameterSet& parameters) {
    LinePatternOptions options;
    options.lines =
        pattern_lines_from_identifier(parameters.choice("lines")).value_or(PatternLines::both);
    options.partial = parameters.boolean("partial");
    options.pieces = static_cast<std::size_t>(parameters.integer("pieces"));
    options.partial_limit = parameters.real("partial_limit");
    options.protection = parameters.real("protection");
    options.background_scale = parameters.real("background_scale");
    options.per_cfa_place = parameters.boolean("per_colour");
    return options;
}

class LinePatternRemoval final : public Process {
  public:
    LinePatternRemoval() : Process(line_pattern_removal_declaration()) {}

  protected:
    [[nodiscard]] std::optional<FittedModel>
    model_fitted(const ParameterSet& parameters) const override {
        if (parameters.choice("result") != "corrected") {
            return std::nullopt;
        }
        FittedModel fitted{.name = "Line pattern",
                           .model = parameters,
                           .correction = parameters,
                           .divides = false};
        fitted.model.set("result", std::string("pattern"));
        fitted.correction.set("result", std::string("pattern"));
        return fitted;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        Image result = input;
        Image pattern;
        const bool pattern_only = parameters.choice("result") == "pattern";
        const LinePatternReport report = remove_line_pattern(
            result, options_of(parameters), pattern_only ? &pattern : nullptr, context);
        tell(report, context);
        if (pattern_only) {
            pattern.metadata() = input.metadata();
            return pattern;
        }
        return result;
    }

    [[nodiscard]] Image compute_with_model(const Image& input, const ParameterSet& parameters,
                                           const ExecutionContext& context,
                                           Image& model) const override {
        Image result = input;
        const LinePatternReport report =
            remove_line_pattern(result, options_of(parameters), &model, context);
        model.metadata() = input.metadata();
        tell(report, context);
        return result;
    }

  private:
    static void tell(const LinePatternReport& report, const ExecutionContext& context) {
        context.report_message("Line Pattern Removal: " + line_pattern_summary(report));
        for (const std::string& warning : report.warnings) {
            context.report_caution("Line Pattern Removal: " + warning);
        }
    }
};

} // namespace

std::unique_ptr<Process> make_line_pattern_removal() {
    return std::make_unique<LinePatternRemoval>();
}

} // namespace starbench::processes
