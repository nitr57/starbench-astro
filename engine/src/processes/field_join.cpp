// SPDX-License-Identifier: GPL-3.0-or-later

// field_join: joins the fields of a mosaic that lie on one sky grid into one image by a weighted
// mean, feathered at the edges of their data and weighted by their noise (starbench/
// sky_mosaic.h, join_fields). docs/processes/field_join.md describes the method.
//
// The fields are the image the process acts on and the images the parameter "fields" names; a
// named image that is the image itself (the same box of the same grid and the same samples) counts
// once. In the program the window makes a new image of the named fields (the usual way); applied
// to an image, the image becomes the mosaic. The result depends on the fields throughout, so the
// process does not settle them (ProcessDeclaration::settles_images): a document keeps the result.
// The masks and the selection of a document (ExecutionContext::mask) are no fields: they move onto
// the mosaic as the image's pixels lie on it, with 0 beyond the image.

#include "process/credits.h"

#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration field_join_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(join_fields_identifier);
    declaration.label = std::string(join_fields_label);
    declaration.summary = "Joins the fields of a mosaic, on one sky grid, into one image by a "
                          "weighted mean that fades each field in from the edges of its data.";
    declaration.description =
        "The last step of a mosaic. Put the fields onto one sky grid first with Reproject to Sky "
        "Grid; then choose them here and make a new image. Every pixel of the result is the mean "
        "of the fields that have data there, weighted twice: each field's weight rises from 0 at "
        "the edge of its data to full over Feather width pixels of the grid, by a smooth step, so "
        "that no edge shows; and with Weights by noise each field counts by the inverse of the "
        "square of its noise, so that a deeper field counts more where fields overlap. A pixel "
        "that only one field covers keeps that field's value, and pixels that no field covers "
        "have no value (NaN).\n"
        "\n"
        "The mean is linear and keeps the brightness of fields that agree; it does not match "
        "fields that differ in brightness or background. The console names for every overlap the "
        "step between its two fields in units of their noise: a step of more than about half the "
        "noise shows as a seam after a strong stretch. Join linear data, before stretching, and "
        "bring the fields to one brightness before joining when they differ.\n"
        "\n"
        "The fields must lie on one grid and have the same number of channels. For mono data make "
        "one mosaic per filter, on one grid, and combine the channels afterwards. The window "
        "shows the size of the result and the memory it takes before it joins, and refuses a "
        "mosaic that would not fit; Coverage and field maps adds an image of how many fields "
        "cover each pixel and one of the field that counts most there.\n"
        "\n"
        "Seam (off by default, Feathered mean): Seam lines instead lays a line through every "
        "overlap, where the fields agree and round every star, so that each pixel away from the "
        "lines, and as a rule each star whole, comes from one field; across a line the two fields "
        "are mixed over a narrow band of 8 pixels, by their noise weights. This keeps stars sharp "
        "where the fields differ in star size or placement, and shows no seam where the fields "
        "agree. The price is signal to noise ratio: where the mean would average two fields of "
        "equal noise, a pixel now has one field's noise, sqrt(2) = 1.41 times as much as the "
        "mean's (2 times where four fields meet at a corner). The console gives for every "
        "overlap the noise of the result there, the share of it taken from one field, and how "
        "many of its stars a band crosses.\n"
        "\n"
        "Applied to an image, the process joins the image with the fields named and the image "
        "becomes the mosaic.";
    declaration.keeps_size = false;
    // A preview on a reduced copy (ReducedPreview): it changes the size and reads other images.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    declaration.uses_images = true;
    // The result depends on the fields throughout: nothing to settle them into.
    declaration.settles_images = false;
    declaration.images_of_any_size = true;
    declaration.needs_solution = true;
    // The places of the image and the fields on the grid come from their headers.
    declaration.reads_metadata = true;
    // mosaic/join.cpp, Sources.
    declaration.credits = {detail::siril_credit(CreditKind::idea, "stacking",
                                                "feather times the inverse noise variance")};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = std::string(fields_parameter),
            .label = "Fields",
            .help = "The fields to join, among the open images on one sky grid (one name per line "
                    "on the command line).",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 32000,
                                  .examples = {"Panel 1\nPanel 2"},
                                  .names_images = true},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "seam",
            .label = "Seam",
            .help = "Feathered mean (the default) averages the fields wherever they overlap, "
                    "faded in from the edges of their data. Seam lines takes each pixel from one "
                    "field, with lines through the overlaps where the fields agree and round "
                    "every star, mixed only over a band of 8 pixels across each line: sharper "
                    "stars where the fields differ, at a cost in signal to noise ratio of "
                    "1.41 times where two equally noisy fields overlap and 2 times where four "
                    "meet.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = "mean",
                                 .label = "Feathered mean",
                                 .help = "The weighted mean of the fields, faded in from their "
                                         "edges."},
                                {.identifier = "seam_line",
                                 .label = "Seam lines",
                                 .help = "Each pixel and, as a rule, each star from one field; a "
                                         "band of 8 pixels across each line."}},
                    .default_value = "mean"},
        },
        ParameterDeclaration{
            .identifier = "feather",
            .label = "Feather width",
            .help = "Over how many pixels of the grid a field's weight rises from the edge of its "
                    "data to full, by a smooth step (200 by default). Wider hides a difference "
                    "between the fields better and needs a wider overlap; 0 gives every pixel "
                    "with data the full weight, so that the edges of the fields can show.",
            .kind = RealParameter{.default_value = 200.0,
                                  .minimum = 0.0,
                                  .maximum = 5000.0,
                                  .step = 10.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 0},
            .used_when = ParameterCondition{.parameter = "seam", .options = {"mean"}},
        },
        ParameterDeclaration{
            .identifier = "noise_weights",
            .label = "Weights by noise",
            .help = "On (the default), each field also counts by the inverse of its noise "
                    "squared, measured in every channel, so that where fields overlap the deeper "
                    "one counts more and the noise of the result is lowest. Off, the fields count "
                    "alike.",
            .kind = BooleanParameter{.default_value = true},
        },
        ParameterDeclaration{
            .identifier = "maps",
            .label = "Coverage and field maps",
            .help = "Also makes an image of how many fields have data at each pixel and one of "
                    "the field that counts most there, or with seam lines the field each pixel "
                    "comes from (1 for the first field, 0 for none). Only when a new image is "
                    "made.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
        },
    };
    return declaration;
}

/// Whether two images have the same size, channels and samples (bit for bit).
bool same_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < a.channels(); ++c) {
        const auto pa = a.plane(c);
        const auto pb = b.plane(c);
        if (std::memcmp(pa.data(), pb.data(), pa.size_bytes()) != 0) {
            return false;
        }
    }
    return true;
}

/// A mask or the selection of the image, on the box own of the grid, moved onto the canvas of the
/// mosaic without a change of its values: 0 where the image does not reach.
Image mask_on_canvas(const Image& mask, const GridBox& own, const GridBox& canvas) {
    Image result(canvas.width, canvas.height, mask.channels());
    const auto left = static_cast<std::size_t>(own.left - canvas.left);
    const auto top = static_cast<std::size_t>(own.top - canvas.top);
    for (std::size_t c = 0; c < mask.channels(); ++c) {
        for (std::size_t y = 0; y < mask.height(); ++y) {
            const auto row = mask.plane(c).subspan(y * mask.width(), mask.width());
            std::copy(row.begin(), row.end(),
                      result.plane(c).subspan((top + y) * canvas.width + left).begin());
        }
    }
    return result;
}

class FieldJoin final : public Process {
  public:
    FieldJoin() : Process(field_join_declaration()) {}

  protected:
    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        return field_names(parameters.text(fields_parameter));
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        // The image itself, and every named field that is not the image.
        auto own = std::make_shared<Image>(input);
        std::vector<FieldImage> fields{FieldImage{"The image", own, nullptr}};
        const auto own_placement =
            sky_grid_placement(input.metadata(), input.width(), input.height());
        GridBox canvas = own_placement ? own_placement->box : GridBox{};
        for (const std::string& name : field_names(parameters.text(fields_parameter))) {
            if (!context.images) {
                throw ProcessError(std::string(join_fields_label) + " reads the field " + name +
                                   ", and no images were given to read.");
            }
            std::shared_ptr<const Image> image = context.images(name);
            if (!image) {
                throw ProcessError(std::string(join_fields_label) + " reads the image " + name +
                                   ", which is not open.");
            }
            std::shared_ptr<const ImageMetadata> header;
            if (context.headers) {
                if (const auto read = context.headers(name)) {
                    header = std::shared_ptr<const ImageMetadata>(read, &read->metadata);
                }
            }
            const ImageMetadata& metadata = header ? *header : image->metadata();
            const auto placement = sky_grid_placement(metadata, image->width(), image->height());
            if (own_placement && placement && placement->grid.same_as(own_placement->grid) &&
                placement->box == own_placement->box && same_samples(*image, input)) {
                continue;
            }
            if (placement) {
                canvas = united(canvas, placement->box);
            }
            fields.push_back(FieldImage{name, std::move(image), std::move(header)});
        }
        if (context.mask && own_placement) {
            return mask_on_canvas(input, own_placement->box, canvas);
        }
        JoinOptions options = join_options(parameters);
        options.maps = false;
        JoinedFields joined = join_fields(fields, options, context);
        for (const std::string& line : join_report_lines(joined.report)) {
            context.report_message(line);
        }
        return std::move(joined.mosaic);
    }
};

} // namespace

std::unique_ptr<Process> make_field_join() { return std::make_unique<FieldJoin>(); }

} // namespace starbench::processes
