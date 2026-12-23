// SPDX-License-Identifier: GPL-3.0-or-later

// field_match: gives each field of a mosaic, on one sky grid, the correction v' = gain * v +
// background(x, y) of one joint solution over all overlaps (starbench/field_matching.h,
// match_fields). docs/architecture.md, section "Mosaics", describes the method.
//
// Settling. With Solution "solve" the process reads the fields its parameter names
// (ExecutionContext::images and headers), with Reference "catalogue" asks the star catalogue
// about each of them (ExecutionContext::catalogue, catalogue_anchors), solves them together and
// settles the whole solution,
// every field's correction by its box on the grid, into the parameters as Solution "given"
// (field_solution_text). Each field then takes the entry of its own box: a step replays without
// the other fields, and one process icon made of a step corrects every field of the same mosaic,
// as Apply to All Fields does. The image the step acts on must be one of the fields: the context
// names it (ExecutionContext::target_name), or its box tells it where no name is given.
//
// The solution of a set of fields is kept for a while (the latest few), so that Apply to All
// Fields, which settles every field at once against the same images, solves once: the other
// steps wait for it and take it. The key is the parameters and the images themselves (the same
// objects, still alive), so a kept solution is the one a new solve would give.
//
// The parameters: Solution comes first, so that the settings of the solve can depend on it
// (used_when names a parameter declared before), and is advanced without a group, so that the
// form shows it at the end, under Fine tuning, with Given solution.
//
// Masks and the selection: the correction belongs to the whole field. A selection limits the
// step as it limits every process, which leaves a step at its edge; a layer mask has no place on
// the grid and is refused.

#include "mosaic/solve_cache.h"
#include "process/credits.h"
#include "text/number_text.h"

#include <starbench/field_matching.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

namespace options {
constexpr const char* solve = "solve";
constexpr const char* given = "given";
constexpr const char* most_connected = "most_connected";
constexpr const char* field = "field";
constexpr const char* mean = "mean";
constexpr const char* catalogue = "catalogue";
} // namespace options

/// The settings of the solve are used with Solution "solve" only.
ParameterCondition when_solving() {
    return ParameterCondition{.parameter = "solution", .options = {options::solve}};
}

ProcessDeclaration field_match_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(match_fields_identifier);
    declaration.label = std::string(match_fields_label);
    declaration.summary = "Brings the fields of a mosaic, on one sky grid, to one brightness and "
                          "background by one solution over all their overlaps.";
    declaration.description =
        "The second step of a mosaic, between Reproject to Sky Grid and Join Fields. Fields "
        "taken on other nights, at other heights or through other skies differ in brightness "
        "and background; Join Fields would show every difference as a seam. This process gives "
        "each field one correction, a gain times its values plus a smooth background, found "
        "for all fields at once from every overlap, so that no error grows from field to field "
        "along a row.\n"
        "\n"
        "First the gains, channel by channel: every star in an overlap is measured in both "
        "fields at the same place of the grid, and the ratios of their light give the gains. A "
        "gain the stars do not pin to 2 % stays 1, and the console says so: narrowband fields "
        "with few stars are matched in their background only. Saturated and blended stars are "
        "left out. Then the backgrounds, with the gains: the differences of the fields in "
        "small cells of every overlap, stars masked, give a constant, a plane (the default) or "
        "a gently curved surface per field. A field whose overlaps lie on one side only cannot "
        "show its slope across: that slope stays 0, and the console names it.\n"
        "\n"
        "Reference: one field keeps its values, by default the one with the most overlaps; or "
        "none, and the corrections are 0 on average; or the stars of the star catalogue, whose "
        "spectra give how bright each field's stars should be. That measures each field's gain "
        "once more, so gains the overlaps cannot pin are found and groups of fields apart share "
        "one brightness; the mean gain stays 1. Each field needs an astrometric solution (the "
        "sky grid gives one) and at least 10 catalogue stars with a spectrum that it shows "
        "unsaturated; fields whose header names a narrowband filter are refused, as are fields "
        "whose stars the catalogue cannot give (offline, without them stored): choose another "
        "reference then. Fields that hang together through no overlap are matched as groups of "
        "their own, with a warning. The console reports for "
        "every field its gain with its error and stars, its background and what was held, and "
        "for every overlap the step between its fields in units of the noise before and after, "
        "the figure Join Fields reports; a field that fits none of its neighbours is named.\n"
        "\n"
        "Apply to All Fields corrects every chosen field, each in its own history. The whole "
        "solution is written into the step, so that undo and redo, a saved history and a "
        "process icon made of the step correct the fields without reading the others again: "
        "the icon dropped on any field of the same mosaic gives that field its own correction. "
        "The correction belongs to the whole field: switch a selection off first.\n"
        "\n"
        "What overlaps cannot see stays: a gradient that all fields share. Join the fields "
        "with Join Fields, then take the common gradient off the whole mosaic with Gradient "
        "Removal. Work on linear data, before stretching.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it reads other images and the catalogue.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    declaration.uses_images = true;
    declaration.settles_images = true;
    // Reference "catalogue" asks the catalogue; the solution it gives is settled.
    declaration.uses_catalogue = true;
    declaration.settles_catalogue = true;
    declaration.images_of_any_size = true;
    declaration.applies_to_named_images = std::string(fields_parameter);
    declaration.needs_solution = true;
    // The field's place on the grid, in its header, chooses its correction.
    declaration.reads_metadata = true;
    // The rules for gains and slopes that the overlaps do not pin (mosaic/match.cpp, Sources).
    declaration.credits = {detail::seti_astro_suite_pro_credit(CreditKind::idea, "Mosaic Master",
                                                               "held gains and slopes")};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "solution",
            .label = "Solution",
            .help = "Solve finds the corrections from the fields. Given takes them from Given "
                    "solution and reads no other image; every step stores its solution in this "
                    "form.",
            .kind = ChoiceParameter{.options = {{.identifier = options::solve,
                                                 .label = "Solve",
                                                 .help = "Solves the corrections from the fields."},
                                                {.identifier = options::given,
                                                 .label = "Given",
                                                 .help = "Uses the corrections in Given "
                                                         "solution; the image must be one of its "
                                                         "fields."}},
                                    .default_value = options::solve},
            .advanced = true,
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = std::string(fields_parameter),
            .label = "Fields",
            .help = "The fields of the mosaic, among the open images on one sky grid (one name "
                    "per line on the command line), the image the process acts on among them. "
                    "Match every field of one mosaic together: one filter at a time.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 32000,
                                  .examples = {"Panel 1\nPanel 2"},
                                  .names_images = true},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "gains",
            .label = "Gains from stars",
            .help = "On (the default), each field's gain is measured, channel by channel, from "
                    "the stars of its overlaps. Off, every gain stays 1 and only the backgrounds "
                    "are matched: for fields of one night through one sky.",
            .kind = BooleanParameter{.default_value = true},
            .used_when = when_solving(),
        },
        ParameterDeclaration{
            .identifier = "background",
            .label = "Background",
            .help = "The background each field may differ by: a constant, a plane (the default), "
                    "or a gently curved surface for fields whose overlaps surround them.",
            .kind = ChoiceParameter{.options = {{.identifier = "constant",
                                                 .label = "Constant",
                                                 .help = "An offset per field."},
                                                {.identifier = "plane",
                                                 .label = "Plane",
                                                 .help = "An offset and a slope along each axis; "
                                                         "a slope the overlaps cannot show "
                                                         "stays 0."},
                                                {.identifier = "curved",
                                                 .label = "Curved",
                                                 .help = "A plane and a second-degree bend, held "
                                                         "gently towards the plane: for fields "
                                                         "with overlaps all round."}},
                                    .default_value = "plane"},
            .used_when = when_solving(),
        },
        ParameterDeclaration{
            .identifier = "reference",
            .label = "Reference",
            .help = "Which field keeps its values: the one with the most overlaps (the default), "
                    "the field named below, or none, so that the corrections are 0 on average; "
                    "or the star catalogue ties the gains.",
            .kind = ChoiceParameter{.options = {{.identifier = options::most_connected,
                                                 .label = "Most overlaps",
                                                 .help = "The field with the most overlaps keeps "
                                                         "its values."},
                                                {.identifier = options::field,
                                                 .label = "Field",
                                                 .help = "The field named in Reference field."},
                                                {.identifier = options::mean,
                                                 .label = "None (mean of all)",
                                                 .help = "No field keeps its values; the "
                                                         "corrections are 0 on average."},
                                                {.identifier = options::catalogue,
                                                 .label = "Catalogue stars",
                                                 .help = "The spectra of the catalogue's stars "
                                                         "tie every field's gain; the mean gain "
                                                         "is 1, the backgrounds 0 on average. "
                                                         "Asks the star catalogue if Gains from "
                                                         "stars is on."}},
                                    .default_value = options::most_connected},
            .used_when = when_solving(),
        },
        ParameterDeclaration{
            .identifier = "reference_field",
            .label = "Reference field",
            .help = "The field that keeps its values, one of the fields. Used with "
                    "Reference: Field.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {"Panel 1"},
                                  .names_image = true},
            .used_when = ParameterCondition{.parameter = "reference",
                                            .options = {options::field},
                                            .all = {when_solving()}},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "given_solution",
            .label = "Given solution",
            .help = "The corrections of every field of a mosaic, as a step stores them: the grid "
                    "on the first line, then one line per field with its box on the grid, per "
                    "channel its gain and six background terms, and its name.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 32000,
                                  .examples = {"grid 201.4 41.2 2 0\n"
                                               "field -150 -60 160 120 1 1 0 0 0 0 0 0 Panel 1\n"
                                               "field -10 -60 160 120 1 0.98 0.004 0.001 0 0 0 0 "
                                               "Panel 2"}},
            .advanced = true,
            .used_when = ParameterCondition{.parameter = "solution", .options = {options::given}},
            .of_image = true,
        },
    };
    return declaration;
}

/// The latest solutions, so that the fields of one Apply to All are solved once.
detail::SolveCache<FieldMatch>& solution_cache() {
    static detail::SolveCache<FieldMatch> cache;
    return cache;
}

/// The key of a solve: what the parameters ask and where every field lies.
std::string solve_key(const ParameterSet& parameters, const std::vector<FieldImage>& fields) {
    const MatchOptions options = match_options(parameters);
    std::string key = std::string(options.gains ? "g" : "-") +
                      std::to_string(static_cast<int>(options.background)) +
                      (options.catalogue    ? "c"
                       : options.mean_gauge ? "m"
                                            : "r") +
                      options.reference + "\n";
    for (const FieldImage& field : fields) {
        const ImageMetadata& header = field.header ? *field.header : field.image->metadata();
        const auto placement =
            sky_grid_placement(header, field.image->width(), field.image->height());
        key += field.name + "\t";
        if (placement) {
            key += detail::integer_text(placement->box.left) + " " +
                   detail::integer_text(placement->box.top) + " " +
                   std::to_string(placement->box.width) + " " +
                   std::to_string(placement->box.height);
        }
        key += "\n";
    }
    return key;
}

class FieldMatchProcess final : public Process {
  public:
    FieldMatchProcess() : Process(field_match_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        // A recorded solution is checked whenever there is one, so that a wrong one is found
        // before Solution is switched to it.
        const bool given = parameters.choice("solution") == options::given;
        if (given || !parameters.text("given_solution").empty()) {
            std::string problem;
            std::size_t where = 0;
            if (!parse_field_solution(parameters.text("given_solution"), problem, &where)) {
                return ParameterProblem{.message = std::move(problem),
                                        .position = ParameterProblem::TextPosition{
                                            .parameter = "given_solution", .offset = where}};
            }
        }
        if (given) {
            return std::nullopt;
        }
        if (parameters.choice("reference") == options::field) {
            const MatchOptions match = match_options(parameters);
            if (match.reference.empty()) {
                return ParameterProblem{.message = "Name the reference field, one of the fields.",
                                        .position = std::nullopt};
            }
            const std::vector<std::string> names = field_names(parameters.text(fields_parameter));
            if (!names.empty() &&
                std::find(names.begin(), names.end(), match.reference) == names.end()) {
                return ParameterProblem{.message = "The reference field " + match.reference +
                                                   " is not among the fields: tick it in Fields, "
                                                   "or choose another reference.",
                                        .position = std::nullopt};
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool asks_catalogue(const ParameterSet& parameters) const override {
        // The catalogue ties the gains only: with every gain at 1 there is nothing to ask.
        return parameters.choice("solution") == options::solve &&
               match_options(parameters).catalogue;
    }

    [[nodiscard]] Settlement settle_with_catalogue(const Image& image,
                                                   const ParameterSet& parameters,
                                                   const ExecutionContext& context) const override {
        return settle_with_images(image, parameters, context);
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        if (parameters.choice("solution") != options::solve) {
            return {};
        }
        return field_names(parameters.text(fields_parameter));
    }

    [[nodiscard]] Settlement settle_with_images(const Image& image, const ParameterSet& parameters,
                                                const ExecutionContext& context) const override {
        const auto match = solved_for(image, parameters, context, true);
        ParameterSet settled = parameters;
        settled.set("solution", ParameterValue{std::string(options::given)});
        settled.set("given_solution", ParameterValue{field_solution_text(match->solution)});
        return Settlement{.parameters = std::move(settled), .metadata = std::nullopt};
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        if (parameters.choice("solution") != options::given) {
            return {};
        }
        std::string problem;
        const auto solution = parse_field_solution(parameters.text("given_solution"), problem);
        if (!solution) {
            return {};
        }
        return std::to_string(solution->fields.size()) + " fields";
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        if (parameters.choice("solution") == options::given) {
            std::string problem;
            const auto solution = parse_field_solution(parameters.text("given_solution"), problem);
            if (!solution) {
                throw ProcessError(problem);
            }
            return correct_field(input, *solution, context);
        }
        const auto match = solved_for(input, parameters, context.part(0.0, 0.9), false);
        return correct_field(input, match->solution, context.part(0.9, 1.0));
    }

  private:
    /// The solution of the named fields, after checking that the image is one of them; the
    /// report goes to the context once per solution, the image's own correction every time.
    static std::shared_ptr<const FieldMatch> solved_for(const Image& image,
                                                        const ParameterSet& parameters,
                                                        const ExecutionContext& context,
                                                        bool settling) {
        const std::vector<FieldImage> fields = named_field_images(parameters, context);
        const std::string& own = context.target_name;
        if (!own.empty() && std::none_of(fields.begin(), fields.end(),
                                         [&own](const FieldImage& f) { return f.name == own; })) {
            throw ProcessError(own +
                               " is not among the fields to match: add it to Fields, or "
                               "apply " +
                               std::string(match_fields_label) + " to one of them.");
        }
        const auto placement = sky_grid_placement(image.metadata(), image.width(), image.height());
        if (!placement) {
            throw ProcessError(std::string(match_fields_label) +
                               " corrects a field on a sky grid, and this image lies on none: "
                               "apply " +
                               std::string(sky_grid_label) +
                               " to every field first, with one grid for all.");
        }
        MatchOptions options = match_options(parameters);
        if (options.catalogue && context.catalogue == nullptr) {
            throw ProcessError(std::string(match_fields_label) +
                               " with Reference: Catalogue stars asks the star catalogue, and "
                               "none was given. Give it, or choose another reference.");
        }
        const auto found = solution_cache().get(solve_key(parameters, fields), fields, [&] {
            if (!options.catalogue) {
                return match_fields(fields, options, context);
            }
            CatalogueAnchors anchors =
                catalogue_anchors(fields, *context.catalogue, context.part(0.0, 0.4));
            if (anchors.refusal) {
                throw ProcessError(std::string(match_fields_label) + ": " + *anchors.refusal);
            }
            options.anchors = std::move(anchors.fields);
            return match_fields(fields, options, context.part(0.4, 1.0));
        });
        const FieldCorrection* correction = found.match->solution.find(placement->box);
        if (correction == nullptr) {
            throw ProcessError("This image is not one of the fields to match (its box on the sky "
                               "grid is none of theirs): tick it in Fields, or apply " +
                               std::string(match_fields_label) + " to one of them.");
        }
        if (!found.reported) {
            for (const std::string& line : match_report_lines(found.match->report)) {
                context.report_message(line);
            }
            for (const std::string& caution : found.match->report.cautions) {
                context.report_caution(caution);
            }
        }
        context.report_message(std::string(match_fields_label) + ": " +
                               field_correction_line(*correction) + ".");
        if (settling) {
            context.report_findings(
                std::shared_ptr<const MatchReport>(found.match, &found.match->report));
        }
        return found.match;
    }
};

} // namespace

std::unique_ptr<Process> make_field_match() { return std::make_unique<FieldMatchProcess>(); }

} // namespace starbench::processes
