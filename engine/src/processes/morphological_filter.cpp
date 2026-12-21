// SPDX-License-Identifier: GPL-3.0-or-later

// morphological_filter: the local maximum or minimum over a disk, and their combinations.
//
// Method: grey-scale dilation (the largest sample within a disk of the chosen radius around each
// pixel), erosion (the smallest), opening (erosion, then dilation) and closing (dilation, then
// erosion), with a flat disk as the structuring element; R. C. Gonzalez and R. E. Woods,
// "Digital Image Processing", 3rd ed., Pearson (2008), section 9.6. The disk holds the pixels at
// offsets (dx, dy) with dx^2 + dy^2 <= radius^2 and is clipped at the borders of the image; its
// maximum is computed row by row with the method of van Herk (1992) and Gil and Werman (1993)
// (multiscale/morphology.h).
//
// The document uses it to grow and shrink the selection, where the soft edges of the selection
// move outwards or inwards and keep their softness.
//
// Special values: samples that are NaN or infinite take no part and keep their values. Results
// are samples of the input, so nothing leaves the range of the input.

#include "multiscale/morphology.h"
#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration morphological_filter_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "morphological_filter";
    declaration.label = "Morphological Filter";
    declaration.summary = "Takes the brightest or darkest pixel within a disk around each pixel: "
                          "bright areas grow or shrink.";
    declaration.description =
        "Replaces every pixel with the brightest (dilate) or darkest (erode) pixel within a "
        "disk of the chosen radius around it. Dilating makes bright areas grow and dark areas "
        "shrink; eroding does the opposite and makes small stars smaller or removes them. "
        "Open (erode, then dilate) removes bright details smaller than the disk and keeps "
        "larger bright areas at their size; Close (dilate, then erode) fills dark gaps smaller "
        "than the disk.\n"
        "\n"
        "It is mostly a tool for selections and helper images: the Selection menu grows and "
        "shrinks the selection with it, and soft edges keep their softness. On the picture "
        "itself, erosion is a crude way to make stars smaller; it also darkens fine detail.\n"
        "\n"
        "Each channel is treated on its own. The disk is cut off at the borders of the image. "
        "Pixels without a value (NaN) or with an infinite value keep their value and take no "
        "part.";
    declaration.keeps_size = true;
    // A reduced preview: it acts on single pixels and on stars of a few pixels.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "operation",
            .label = "Operation",
            .help = "What is taken within the disk.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = "dilate",
                                                         .label = "Dilate",
                                                         .help = "The brightest pixel: bright "
                                                                 "areas grow."},
                                            ChoiceOption{.identifier = "erode",
                                                         .label = "Erode",
                                                         .help = "The darkest pixel: bright areas "
                                                                 "shrink."},
                                            ChoiceOption{.identifier = "open",
                                                         .label = "Open",
                                                         .help = "Erode, then dilate: removes "
                                                                 "bright details smaller than "
                                                                 "the disk."},
                                            ChoiceOption{.identifier = "close",
                                                         .label = "Close",
                                                         .help = "Dilate, then erode: fills dark "
                                                                 "gaps smaller than the disk."},
                                        },
                                    .default_value = "dilate"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "radius",
            .label = "Radius",
            .help = "Radius of the disk in pixels: how far bright areas grow or shrink. Below 1 "
                    "the disk is the pixel itself and nothing changes.",
            .kind = RealParameter{.default_value = 2.0,
                                  .minimum = 0.5,
                                  .maximum = 100.0,
                                  .step = 0.5,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = false,
        },
    };
    return declaration;
}

class MorphologicalFilter final : public Process {
  public:
    MorphologicalFilter() : Process(morphological_filter_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::string& operation = parameters.choice("operation");
        const double radius = parameters.real("radius");
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const bool two_passes = operation == "open" || operation == "close";
        const bool first_maximum = operation == "dilate" || operation == "close";
        const double share = 1.0 / static_cast<double>(input.channels());
        std::vector<float> between;
        for (std::size_t c = 0; c < input.channels(); ++c) {
            const auto plane = input.plane(c);
            const auto target = output.plane(c);
            const std::vector<std::uint8_t> usable = detail::finite_mask(plane);
            const ExecutionContext part =
                context.part(share * static_cast<double>(c), share * static_cast<double>(c + 1));
            if (!two_passes) {
                detail::disk_extreme(plane, target, size, radius, first_maximum, usable, part);
                continue;
            }
            between.resize(plane.size());
            detail::disk_extreme(plane, between, size, radius, first_maximum, usable,
                                 part.part(0.0, 0.5));
            detail::disk_extreme(between, target, size, radius, !first_maximum, usable,
                                 part.part(0.5, 1.0));
        }
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_morphological_filter() {
    return std::make_unique<MorphologicalFilter>();
}

} // namespace starbench::processes
