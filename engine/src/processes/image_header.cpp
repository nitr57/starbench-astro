// SPDX-License-Identifier: GPL-3.0-or-later

// image_header: edits the header keywords of an image, as a list of edits in the text form of
// starbench/header_keywords.h. It changes only the metadata (ProcessDeclaration::header_only): the
// samples stay as they are, a document records the step as a change of its metadata, and the
// same edits can be applied to other images.

#include <starbench/header_keywords.h>
#include <starbench/process.h>

#include <memory>
#include <string>
#include <utility>

namespace starbench::processes {

namespace {

/// The longest list of edits, in bytes: some hundreds of edits.
constexpr std::size_t maximum_edits_length = 32000;

ProcessDeclaration image_header_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "image_header";
    declaration.label = "Image Header";
    declaration.summary = "Shows the header keywords of an image and edits them: values, "
                          "comments, names, order, COMMENT and HISTORY records.";
    declaration.description =
        "The header of an image is the list of keyword records that a FITS file holds and an "
        "XISF file carries as FITS keywords: the name, the value and a comment of each, such as "
        "EXPTIME, FILTER or OBJECT, and COMMENT and HISTORY records of text. Image Header shows "
        "them and changes them; it never changes a pixel.\n"
        "\n"
        "The edits form a list, one per line, applied in their order:\n"
        "set NAME = VALUE / COMMENT changes the value and the comment of a keyword, or adds it "
        "at the end if the header does not have it; leave out \"= VALUE\" or \"/ COMMENT\" to "
        "keep that part, and give \"/\" alone to clear the comment.\n"
        "add NAME before OTHER = VALUE / COMMENT adds a keyword (also \"after OTHER\", \"at "
        "start\", \"at end\", the default).\n"
        "add HISTORY 'text' adds a commentary record; COMMENT, HIERARCH and the blank name '' "
        "work the same way. set HISTORY 'text' does not add one if the header has any: it "
        "replaces the text of the first.\n"
        "remove NAME removes every record of the name; NAME#2 stands for the second record of "
        "the name, in any edit. Without a number, every edit but remove changes the first.\n"
        "rename NAME to NEWNAME and move NAME before OTHER (after, at start, at end) change the "
        "name and the place of a record. rename turns no keyword with a value into a record of "
        "text, and none back.\n"
        "\n"
        "A value is written as in a FITS file: text in quotes ('Field 1', a quote inside doubled), "
        "T or F, an integer, a real number such as 1.5 or 2E-3, or nothing for an undefined "
        "value. Names have at most eight characters: letters A to Z, digits, '-' and '_'; lower "
        "case is taken as upper case. Text holds only the ASCII characters from space to '~'. "
        "A comment must fit into the keyword's record, commentary text into 72 characters, and "
        "the value of a keyword the Standard reserves (such as OBJECT or DATE-OBS) into 68 "
        "characters; longer values of other keywords are continued over CONTINUE records.\n"
        "\n"
        "Some records are written by the file writers themselves and are not part of the "
        "header an image holds: SIMPLE, BITPIX, NAXIS and NAXISn, BZERO and BSCALE, ROWORDER, "
        "DATE (the time a FITS file was written; DATE-OBS, the time of the exposure, is an "
        "ordinary keyword), CHECKSUM, END and the like. They cannot be edited.\n"
        "\n"
        "Starbench reads some keywords: Plate Solve the approximate centre, the focal length "
        "and the pixel size; Calibration the exposure, temperature, gain, offset and the colour "
        "filter pattern; Integration the noise estimates. Editing them changes what these "
        "processes do. The world coordinate keywords of an astrometric solution are "
        "different: a solution changed in part is a wrong one, so in an image that has a "
        "solution they can be moved and their comments changed, or all of them removed, but "
        "their values are not changed one by one. Solve the image again with Plate Solve "
        "instead.\n"
        "\n"
        "The edits are one step of the history: Undo takes them back. Kept as an icon they "
        "apply to other images, where an edit that names a record the image does not have "
        "stops with a message. FITS and XISF files keep the header; TIFF files keep no "
        "keywords.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it changes the header only.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    declaration.header_only = true;
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "edits",
            .label = "Edits",
            .help = "The edits of the header, one per line, such as set FILTER = 'Ha' / filter "
                    "used, add HISTORY 'flat from 3 May', remove AIRMASS, rename TEMP to "
                    "CCD-TEMP, move OBJECT at start.",
            .kind =
                TextParameter{
                    .default_value = "",
                    .maximum_length = maximum_edits_length,
                    .examples = {"set FILTER = 'Ha' / filter used",
                                 "add HISTORY 'reprocessed'\nremove AIRMASS",
                                 "set OBJECT = 'Field 1' / target\nmove OBJECT at start"},
                    .reference = {},
                },
            .advanced = false,
            .of_image = true,
        },
    };
    return declaration;
}

class ImageHeader final : public Process {
  public:
    ImageHeader() : Process(image_header_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        const HeaderEditsReading reading = read_header_edits(parameters.text("edits"));
        if (reading.problem) {
            return ParameterProblem{
                .message = "The edits have a mistake: " + *reading.problem + ".",
                .position =
                    ParameterProblem::TextPosition{.parameter = "edits", .offset = reading.offset}};
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& /*context*/) const override {
        Image output = input;
        output.metadata() =
            compute_metadata(input.metadata(), parameters,
                             ImageSize{input.width(), input.height(), input.channels()});
        return output;
    }

    [[nodiscard]] ImageMetadata compute_metadata(const ImageMetadata& metadata,
                                                 const ParameterSet& parameters,
                                                 const ImageSize& /*size*/) const override {
        const HeaderEditsReading reading = read_header_edits(parameters.text("edits"));
        const HeaderEditResult result = apply_header_edits(metadata, reading.edits);
        if (result.problem) {
            throw ProcessError("Image Header: edit " + std::to_string(result.failed_edit + 1) +
                               " (" + header_edit_text(reading.edits[result.failed_edit]) +
                               "): " + *result.problem);
        }
        ImageMetadata changed = metadata;
        changed.keywords = result.keywords;
        return changed;
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        return header_edits_summary(read_header_edits(parameters.text("edits")).edits);
    }
};

} // namespace

std::unique_ptr<Process> make_image_header() { return std::make_unique<ImageHeader>(); }

} // namespace starbench::processes
