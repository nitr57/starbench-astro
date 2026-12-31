// SPDX-License-Identifier: GPL-3.0-or-later

// Annotation: markers, labels, a coordinate grid, a compass, a scale bar and a caption drawn into
// a plate-solved picture (annotation/scene.h), from the objects of the object catalogue
// (starbench/annotation.h). Meant as an adjustment layer above the finished picture; the layer
// keeps the objects of its field in its parameter "objects", the boundaries of the
// constellations about it in "constellations" and their figure lines in "figures", so that it
// draws the same picture again without the catalogue.

#include "annotation/catalogue_sets.h"
#include "annotation/constellations.h"
#include "annotation/scene.h"
#include "annotation/text_numbers.h"
#include "image_with_metadata.h"

#include <starbench/annotation.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

using detail::annotation::CaptionPlace;
using detail::annotation::Density;
using detail::annotation::NameRule;
using detail::annotation::Style;

constexpr std::size_t maximum_objects_length = maximum_object_list_length;

/// The identifiers of the optional sets of objects, for the help.
std::string set_names() {
    std::string names;
    for (const ObjectCatalogueSet& set : object_catalogue_sets()) {
        if (set.objects) {
            names += (names.empty() ? "" : ", ") + set.identifier + " (" + set.title + ")";
        }
    }
    return names;
}

/// The sets of which an object lies in the picture: those the credit line names.
std::vector<std::string> sets_in_picture(const std::vector<std::string>& sets,
                                         const std::vector<SkyObject>& objects,
                                         const WorldCoordinates& solution, std::size_t width,
                                         std::size_t height) {
    std::vector<const SkyObject*> inside;
    for (const SkyObject& object : objects) {
        const auto pixel = solution.sky_to_pixel(object.position);
        if (pixel && pixel->x >= 0.0 && pixel->y >= 0.0 && pixel->x < static_cast<double>(width) &&
            pixel->y < static_cast<double>(height)) {
            inside.push_back(&object);
        }
    }
    std::vector<std::string> used;
    for (const std::string& set : sets) {
        const std::string_view prefix = detail::annotation::set_designation_prefix(set);
        const auto from_set = [&](const SkyObject* object) {
            if (object->designation.starts_with(prefix)) {
                return true;
            }
            return std::any_of(
                object->other_designations.begin(), object->other_designations.end(),
                [&](const std::string& designation) { return designation.starts_with(prefix); });
        };
        if (!prefix.empty() && std::any_of(inside.begin(), inside.end(), from_set)) {
            used.push_back(set);
        }
    }
    return used;
}

ParameterDeclaration boolean(std::string identifier, std::string label, std::string help,
                             bool value, bool advanced, std::string group = {}) {
    return ParameterDeclaration{.identifier = std::move(identifier),
                                .label = std::move(label),
                                .help = std::move(help),
                                .kind = BooleanParameter{.default_value = value},
                                .advanced = advanced,
                                .group = std::move(group)};
}

ParameterCondition caption_shown() {
    return ParameterCondition{.parameter = "caption", .options = {"band", "over_picture"}};
}

/// The styles that draw in the picture itself, not Poster with its margins.
ParameterCondition in_picture_styles() {
    return ParameterCondition{.parameter = "style", .options = {"quiet", "chart"}};
}

/// What a style is meant with: the legend and the constellations on for Chart, off for the
/// others, as long as they are not given.
std::vector<std::pair<std::string, ParameterValue>> style_companions(bool on) {
    return {{"legend", ParameterValue(on)},
            {"constellation_borders", ParameterValue(on)},
            {"constellation_names", ParameterValue(on)},
            {"constellation_lines", ParameterValue(on)}};
}

ProcessDeclaration annotate_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "annotate";
    declaration.label = "Annotation";
    declaration.summary = "Marks and names the galaxies, nebulae, clusters and bright stars of a "
                          "plate-solved picture, with a coordinate grid, a compass, a scale bar "
                          "and a caption.";
    declaration.description =
        "Draws into a picture that has an astrometric solution (from Plate Solve) what it shows: "
        "a marker for each object, its shape telling the kind (an ellipse for a galaxy, a "
        "dotted circle for an open cluster, a circle with inner ticks for a globular cluster, a "
        "small circle with outer ticks for a planetary nebula, corners for an emission nebula "
        "and grey ones for a nebula of unknown kind, the corners of a diamond for a reflection "
        "nebula, a broken ring for a supernova remnant, ticks for a star) and its colour the "
        "same, with a legend if you wish; an object larger than the picture is named across it "
        "in spaced capitals instead; nebulae or clusters of about one size whose markers overlap "
        "share one marker and one label, and the lines of a larger marker give way to a smaller "
        "one, so that no two markers run into each other; a label with the object's designation "
        "and its common name, placed "
        "beside the marker where it covers no star and as little bright sky as possible, "
        "nearer to its own marker than to any other, joined by a line where it has to stand "
        "further away; the coordinate grid of right ascension and declination with its values "
        "at the edges; the borders, names and figure lines of the constellations if you wish, "
        "the lines stopping short of the stars they join; a compass that shows north and east; "
        "a scale bar; and a caption with the "
        "field's centre, size and orientation in a band across the bottom or the top of the "
        "picture, whichever hides less of the main objects. The picture keeps its size.\n"
        "\n"
        "Style chooses the look. Quiet draws thin markers in the colours of their kinds and "
        "the labels beside them, in the picture. Poster keeps the picture nearly clean: small "
        "corner brackets mark the objects, and their names stand in dark margins around the "
        "picture as callouts, each joined to its marker by a line that bends once at the frame "
        "and never crosses another; overlapping objects share one callout; the coordinates are "
        "ticks on the frame, and the caption sets its data in columns below the picture. "
        "Poster holds at most 8 callouts at Few, 16 at Normal and 24 at Many, as far as its "
        "margins have room; an object beyond that is left out, its marker too, and the message "
        "names it and says how many are shown. Its margins lie over the picture's edges, so "
        "that the picture keeps its size; where the picture already has room of one plain "
        "colour at its edges, as Crop adds it in its mode Margins, Poster takes that room as "
        "its margins, and the message says how much of the picture they cover. Chart draws "
        "the symbols of a star atlas, one colour per kind of object, with the coordinate grid, "
        "the borders, names and figure lines of the constellations and the legend, and the caption "
        "in a strip; choosing it switches the legend and the constellations on.\n"
        "\n"
        "Annotation is meant as an adjustment layer at the top of a finished, stretched picture "
        "(Layer > New Adjustment Layer): the picture below stays as it is, the layer can be "
        "switched off, changed or removed at any time, and the exported picture carries the "
        "annotation. Drawn into a linear picture, the display stretch would brighten the "
        "markers and letters along with the sky; Annotation then says so.\n"
        "\n"
        "Labels chooses how many objects get a label: Few at most eight of the notable ones "
        "(Messier, Caldwell and named objects, named stars), filled up to three with the most "
        "important others where the field has fewer; Normal two dozen, Many five dozen "
        "with fainter stars and smaller objects. The most important come first: Messier "
        "objects, then objects with a common name, then the largest and brightest. An object "
        "whose label finds no free place is left out, its marker too, rather than drawn over "
        "another; the message says which. Text size scales every text and line, whose size follows "
        "the picture's "
        "size otherwise, so that a picture shows the same at every resolution.\n"
        "\n"
        "The objects come from the object catalogue, which Starbench does not ship: OpenNGC "
        "(NGC, IC, Messier and more, with common names), the IAU Catalog of Star Names and the "
        "Bright Star Catalogue. It is downloaded once, about 4.5 MB, after you agree; on a "
        "computer without network it can be given as files. Further catalogues can be ticked "
        "one by one (Catalogues), each fetched once after you agree: Sharpless's H II regions, "
        "Lynds's bright and dark nebulae, Barnard's dark nebulae, van den Bergh's reflection "
        "nebulae, Arp's peculiar galaxies, Hickson's compact groups, the Uppsala catalogue of "
        "galaxies, Abell's clusters of galaxies and the Strasbourg-ESO planetary nebulae; an "
        "object listed in several is drawn once, labelled by its best-known designation. The "
        "borders and names of the constellations need their boundaries, and their figure lines "
        "the lines of the IAU's charts as d3-celestial gives them, each fetched the same way. "
        "The layer keeps the objects of its "
        "field, so it draws the same picture again without the catalogue, on another computer "
        "too. The caption says nothing about where the picture was taken; the photographer's "
        "name appears only when you type it in, and the date, optics and exposure only when you "
        "switch them on. The credit line names the catalogues; their licences ask for it.";
    declaration.keeps_size = true;
    // The project supplying the file and the underlying charts have distinct licences.
    declaration.credits = {
        Credit{.kind = CreditKind::data,
               .work = "constellations.lines.json",
               .program = "d3-celestial",
               .author = "Olaf Frohn",
               .licence = "BSD-3-Clause",
               .address = "https://github.com/ofrohn/d3-celestial",
               .part = "constellation lines"},
        Credit{.kind = CreditKind::data,
               .work = "constellation charts",
               .program = {},
               .author = "IAU and Sky & Telescope (Roger Sinnott and Rick Fienberg, figures by "
                         "Alan MacRobert)",
               .licence = "CC-BY-4.0",
               .address = "https://www.iau.org/IAU/Astronomy-FAQs/Constellations.aspx",
               .part = "constellation lines"}};
    // A reduced preview: it draws marks of fixed sizes from the catalogue.
    declaration.reduced_preview = ReducedPreview::full;
    // The astrometric solution in the header says where the grid, the compass and the objects
    // go; without one nothing is drawn, with a caution.
    declaration.reads_metadata = true;
    // Lines and letters in display colours: the result is no longer the light of the sky.
    declaration.keeps_linearity = false;
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "style",
            .label = "Style",
            .help = "The look of the annotation: in the picture, quietly; as callouts in margins "
                    "around it; or as a chart with atlas symbols.",
            .kind =
                ChoiceParameter{
                    .options =
                        {{.identifier = "quiet",
                          .label = "Quiet",
                          .help = "Thin markers coloured by kind, the labels beside them, the "
                                  "caption in a band.",
                          .also_sets = style_companions(false)},
                         {.identifier = "poster",
                          .label = "Poster",
                          .help = "Corner brackets in the picture, the names as callouts in dark "
                                  "margins around it, joined by lines that never cross; at most "
                                  "16 callouts at Normal.",
                          .also_sets = style_companions(false)},
                         {.identifier = "chart",
                          .label = "Chart",
                          .help = "Atlas symbols and a colour for each kind, the grid, the "
                                  "constellations and the legend; switches on Legend, "
                                  "Constellation borders, Constellation names and Constellation "
                                  "lines unless they are given.",
                          .also_sets = style_companions(true)}},
                    .default_value = "quiet"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "labels",
            .label = "Labels",
            .help = "How many objects get a label: the most important first.",
            .kind =
                ChoiceParameter{
                    .options =
                        {{"few", "Few",
                          "At most eight: Messier, Caldwell and named objects, named stars; "
                          "where there are fewer than three, the most important others fill up to "
                          "three."},
                         {"normal", "Normal", "About two dozen labels."},
                         {"many", "Many",
                          "About five dozen, with fainter stars and smaller objects."}},
                    .default_value = "normal"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "text_size",
            .label = "Text size",
            .help = "Scales every text and line. At 1 the letters are set at a sixtieth of the "
                    "picture's shorter side, at least 11 pixels.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.5,
                                  .maximum = 3.0,
                                  .step = 0.05,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "poster_zoom",
            .label = "Poster zoom",
            .help = "Scale of the picture inside the poster frame. 100% keeps the original "
                    "scale. 0 fits the entire picture.",
            .kind = RealParameter{.default_value = 100.0,
                                  .minimum = 0.0,
                                  .maximum = 800.0,
                                  .step = 1.0,
                                  .unit = "%",
                                  .decimals = 2,
                                  .minimum_positive = 5.0},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "poster_x",
            .label = "Poster centre X",
            .help = "Horizontal centre of the poster frame as a percentage of the original "
                    "width from the left. A negative value selects the default position.",
            .kind = RealParameter{.default_value = -1.0,
                                  .minimum = -1.0,
                                  .maximum = 100.0,
                                  .step = 0.1,
                                  .unit = "%",
                                  .decimals = 4},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "poster_y",
            .label = "Poster centre Y",
            .help = "Vertical centre of the poster frame as a percentage of the original "
                    "height from the top. A negative value selects the default position.",
            .kind = RealParameter{.default_value = -1.0,
                                  .minimum = -1.0,
                                  .maximum = 100.0,
                                  .step = 0.1,
                                  .unit = "%",
                                  .decimals = 4},
            .of_image = true,
        },
        boolean("deep_sky", "Deep-sky objects",
                "Marks and names galaxies, nebulae and star clusters.", true, true, "Labels"),
        boolean("stars", "Stars",
                "Marks and names bright stars: their proper names and Bayer or Flamsteed "
                "designations.",
                true, true, "Labels"),
        ParameterDeclaration{
            .identifier = "name_rule",
            .label = "Label text",
            .help = "What a label says.",
            .kind =
                ChoiceParameter{
                    .options = {{"name_and_designation", "Designation and name",
                                 "The designation, and the common name below it."},
                                {"designation", "Designation", "Only the designation."},
                                {"name", "Name", "The common name, else the designation."}},
                    .default_value = "name_and_designation"},
            .advanced = true,
            .group = "Labels",
        },
        boolean("messier_first", "Messier first",
                "Labels an object with a Messier number by it (M 42 rather than NGC 1976) and "
                "gives Messier objects a label before all others.",
                true, true, "Labels"),
        ParameterDeclaration{
            .identifier = "star_limit",
            .label = "Faintest star",
            .help = "The faintest V magnitude of a star that gets a label; named stars to 1.5 "
                    "magnitudes fainter. 0 chooses it by the field's size and Labels.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 9.0,
                                  .step = 0.5,
                                  .unit = "mag",
                                  .decimals = 1},
            .advanced = true,
            .group = "Labels",
        },
        ParameterDeclaration{
            .identifier = "hide",
            .label = "Hide",
            .help = "Objects to leave out, by designation or name, separated by commas or lines, "
                    "such as M 43, NGC 1977.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 4000,
                                  .examples = {"M 43, NGC 1977"}},
            .advanced = true,
            .group = "Labels",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "catalogues",
            .label = "Catalogues",
            .help = "Further catalogues whose objects are drawn, by name, separated by commas: " +
                    set_names() +
                    ". Each is fetched once with your consent; empty for the object catalogue "
                    "alone.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 400,
                                  .examples = {"sharpless, barnard, ldn"}},
            .advanced = true,
            .group = "Labels",
        },
        boolean("other_designations", "Other designations",
                "Adds an object's designations in other catalogues to its label, three at most.",
                false, true, "Labels"),
        ParameterDeclaration{
            .identifier = "objects",
            .label = "Objects",
            .help = "The objects of the picture's field, one per line, as the object catalogue "
                    "gives them; filled in when the layer is made, so that it draws the same "
                    "without the catalogue. Empty: they are read from the installed catalogue.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = maximum_objects_length,
                                  .examples = {"galaxy | NGC 7331 | C 30 | | 339.2667 | 34.4156 "
                                               "| 10.5 | 3.7 | 171 | 9.5 | Peg"}},
            .advanced = true,
            .group = "Labels",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "marker_size",
            .label = "Marker size",
            .help = "Scales the markers of objects smaller than the smallest marker, and those "
                    "of stars.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.5,
                                  .maximum = 3.0,
                                  .step = 0.05,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
            .group = "Markers",
        },
        boolean("colour_by_type", "Colour by kind",
                "Gives each kind of object its own colour; off, every marker is light grey and "
                "only its shape tells the kind.",
                true, true, "Markers"),
        ParameterDeclaration{
            .identifier = "halo",
            .label = "Halo",
            .help = "The strength of the dark edge around lines and letters that keeps them "
                    "readable over bright nebulae.",
            .kind = RealParameter{.default_value = 0.7,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
            .group = "Markers",
        },
        boolean("legend", "Legend",
                "Shows the kinds of the markers drawn, in the caption: only what the picture "
                "shows, and only where it has more than one kind (the borders of constellations "
                "count as one).",
                false, true, "Markers"),
        boolean("grid", "Coordinate grid",
                "Draws lines of right ascension and declination, with their values at the "
                "edges; Poster marks them with ticks on the frame instead.",
                true, true, "Grid"),
        ParameterDeclaration{
            .identifier = "grid_spacing",
            .label = "Grid spacing",
            .help = "The spacing of the lines of declination; the lines of right ascension "
                    "follow. 0 chooses the largest round spacing with at least four lines "
                    "across the shorter side.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1800.0,
                                  .step = 1.0,
                                  .unit = "arcmin",
                                  .decimals = 1},
            .advanced = true,
            .group = "Grid",
        },
        boolean("constellation_borders", "Constellation borders",
                "Draws the borders of the constellations as the IAU drew them, dashed. Needs "
                "the catalogue of the boundaries, fetched once with your consent.",
                false, true, "Grid"),
        boolean("constellation_names", "Constellation names",
                "Names each constellation of the picture once, in spaced capitals, where it "
                "covers no label, marker or star; names give way to every label.",
                false, true, "Grid"),
        ParameterDeclaration{
            .identifier = "constellation_lines",
            .label = "Constellation lines",
            .help = "Draws the figures of the constellations: thin solid lines from star to "
                    "star, under the markers and labels, each stopping short of the stars it "
                    "joins. Needs the figure lines of the constellations, fetched once with your "
                    "consent (Catalogues, below the settings); without them the picture is drawn "
                    "without the lines and the message says so.",
            // A step or a process icon stored before the lines existed keeps drawing without
            // them, also in Chart, which switches them on otherwise.
            .kind = BooleanParameter{.default_value = false, .stored_default = false},
            .advanced = true,
            .group = "Grid"},
        ParameterDeclaration{
            .identifier = "constellations",
            .label = "Boundaries",
            .help = "The boundaries of the constellations about the picture's field, one "
                    "constellation per line: its abbreviation and the corners of its outline at "
                    "the equinox of B1875 (right ascension in hours, declination in degrees); "
                    "filled in when the layer is made, so that it draws the same without the "
                    "catalogue. Empty: they are read from the stored boundaries.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = maximum_constellation_list_length,
                                  .examples = {"ORI 4.68333 15.5, 6.21667 15.5, 6.21667 -11, "
                                               "4.68333 -11"}},
            .advanced = true,
            .group = "Grid",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "figures",
            .label = "Figures",
            .help = "The figure lines of the constellations about the picture's field, a row per "
                    "line: the constellation's abbreviation and the stars the line joins, each "
                    "right ascension in hours and declination in degrees (J2000), separated by "
                    "commas; filled in when the layer is made, so that it draws the same without "
                    "the stored lines. Empty: they are read from the stored figure lines.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = maximum_figure_list_length,
                                  .examples = {"Ori 5.919529 7.407064, 5.418851 6.349703"}},
            .advanced = true,
            .group = "Grid",
            .of_image = true,
        },
        boolean("compass", "Compass", "Shows north and east.", true, true, "Grid"),
        boolean("scale_bar", "Scale bar", "Shows a bar of a round angular length.", true, true,
                "Grid"),
        ParameterDeclaration{
            .identifier = "caption",
            .label = "Place",
            .help = "Where the caption with the field's data and the legend goes. Poster sets "
                    "its caption in the margin below the picture, with Band and Over the "
                    "picture alike.",
            .kind =
                ChoiceParameter{
                    .options = {{"band", "Band",
                                 "A dark band across the bottom or the top of the picture, "
                                 "inside it, where it hides less."},
                                {"over_picture", "Over the picture",
                                 "At the bottom or the top of the picture, without a band."},
                                {"off", "Off", "No caption."}},
                    .default_value = "band"},
            .advanced = true,
            .group = "Caption",
        },
        ParameterDeclaration{
            .identifier = "caption_title",
            .label = "Title",
            .help = "The caption's first line; empty for the most prominent object with a "
                    "label.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 200,
                                  .examples = {"The Bubble Nebula"}},
            .advanced = true,
            .used_when = caption_shown(),
            .group = "Caption",
            .of_image = true,
        },
        boolean("caption_centre", "Centre", "The right ascension and declination of the centre.",
                true, true, "Caption"),
        boolean("caption_field", "Field", "The field's size and the pixel scale.", true, true,
                "Caption"),
        boolean("caption_orientation", "Orientation",
                "Where north lies, and whether the picture is mirrored.", true, true, "Caption"),
        boolean("caption_date", "Date", "The date of the observation (DATE-OBS).", false, true,
                "Caption"),
        boolean("caption_optics", "Optics", "Telescope, focal length and camera, from the header.",
                false, true, "Caption"),
        boolean("caption_exposure", "Exposure",
                "The total exposure and the frames, from the header.", false, true, "Caption"),
        ParameterDeclaration{
            .identifier = "photographer",
            .label = "Photographer",
            .help = "A name shown in the caption with a copyright sign; empty for none.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 200,
                                  .examples = {"A. Observer"}},
            .advanced = true,
            .used_when = caption_shown(),
            .group = "Caption",
        },
        boolean("credit_line", "Credit line",
                "Names the catalogues of the objects under the caption, as their licences ask.",
                true, true, "Caption"),
    };
    // Conditions on booleans that govern other rows.
    for (ParameterDeclaration& parameter : declaration.parameters) {
        if (parameter.identifier.starts_with("poster_")) {
            parameter.used_when =
                ParameterCondition{.parameter = "style", .options = {"poster"}, .hide = true};
        }
        if (parameter.group == "Caption" && !parameter.used_when &&
            parameter.identifier != "caption") {
            parameter.used_when = caption_shown();
        }
        if (parameter.identifier == "grid_spacing") {
            parameter.used_when = ParameterCondition{.parameter = "grid"};
        }
        if (parameter.identifier == "star_limit") {
            parameter.used_when = ParameterCondition{.parameter = "stars"};
        }
        if (parameter.identifier == "constellations") {
            parameter.used_when =
                ParameterCondition{.parameter = "constellation_borders",
                                   .any = {ParameterCondition{.parameter = "constellation_names"}}};
        }
        if (parameter.identifier == "figures") {
            parameter.used_when = ParameterCondition{.parameter = "constellation_lines"};
        }
        // Poster names the kind in each callout, keeps its markers in one colour and the
        // picture free of names.
        if (parameter.identifier == "colour_by_type" || parameter.identifier == "legend" ||
            parameter.identifier == "constellation_names") {
            parameter.used_when = in_picture_styles();
        }
    }
    return declaration;
}

std::vector<std::string> hide_list(const std::string& text) {
    std::vector<std::string> names;
    std::string current;
    for (const char c : text + "\n") {
        if (c == ',' || c == '\n' || c == ';') {
            const std::string_view name = detail::trimmed_text(current);
            if (!name.empty()) {
                names.emplace_back(name);
            }
            current.clear();
        } else {
            current += c;
        }
    }
    return names;
}

detail::annotation::Settings settings_of(const ParameterSet& parameters) {
    detail::annotation::Settings settings;
    const std::string& style = parameters.choice("style");
    settings.style = style == "poster"  ? Style::poster
                     : style == "chart" ? Style::chart
                                        : Style::quiet;
    const std::string& labels = parameters.choice("labels");
    settings.density = labels == "few"    ? Density::few
                       : labels == "many" ? Density::many
                                          : Density::normal;
    settings.poster_x = parameters.real("poster_x");
    settings.poster_y = parameters.real("poster_y");
    settings.poster_zoom = parameters.real("poster_zoom");
    settings.text_size = parameters.real("text_size");
    settings.deep_sky = parameters.boolean("deep_sky");
    settings.stars = parameters.boolean("stars");
    settings.grid = parameters.boolean("grid");
    const std::string& caption = parameters.choice("caption");
    settings.caption = caption == "off"            ? CaptionPlace::off
                       : caption == "over_picture" ? CaptionPlace::over_picture
                                                   : CaptionPlace::band;
    const std::string& rule = parameters.choice("name_rule");
    settings.name_rule = rule == "designation" ? NameRule::designation
                         : rule == "name"      ? NameRule::name
                                               : NameRule::name_and_designation;
    settings.messier_first = parameters.boolean("messier_first");
    settings.star_limit = parameters.real("star_limit");
    settings.hide = hide_list(parameters.text("hide"));
    settings.marker_scale = parameters.real("marker_size");
    settings.colour_by_type = parameters.boolean("colour_by_type");
    settings.halo = parameters.real("halo");
    settings.legend = parameters.boolean("legend");
    settings.other_designations = parameters.boolean("other_designations");
    settings.constellation_borders = parameters.boolean("constellation_borders");
    // Poster keeps the picture free of names, so that it needs no boundaries for them alone. With
    // the borders on it has them, for a picture too small for its margins, drawn as Quiet.
    settings.constellation_names =
        parameters.boolean("constellation_names") &&
        (settings.style != Style::poster || settings.constellation_borders);
    settings.constellation_lines = parameters.boolean("constellation_lines");
    settings.grid_spacing = parameters.real("grid_spacing");
    settings.compass = parameters.boolean("compass");
    settings.scale_bar = parameters.boolean("scale_bar");
    settings.caption_title = parameters.text("caption_title");
    settings.caption_centre = parameters.boolean("caption_centre");
    settings.caption_field = parameters.boolean("caption_field");
    settings.caption_orientation = parameters.boolean("caption_orientation");
    settings.caption_date = parameters.boolean("caption_date");
    settings.caption_optics = parameters.boolean("caption_optics");
    settings.caption_exposure = parameters.boolean("caption_exposure");
    settings.photographer = std::string(detail::trimmed_text(parameters.text("photographer")));
    settings.credit_line = parameters.boolean("credit_line");
    return settings;
}

/// The median of the picture's luminance, from a sample of its pixels; NaN where none is finite.
double median_luminance(const Image& image) {
    const std::size_t count = image.width() * image.height();
    const std::size_t step = std::max<std::size_t>(1, count / 20000);
    std::vector<float> values;
    for (std::size_t i = 0; i < count; i += step) {
        double value = image.plane(0)[i];
        if (image.channels() >= 3) {
            value = 0.2126 * image.plane(0)[i] + 0.7152 * image.plane(1)[i] +
                    0.0722 * image.plane(2)[i];
        }
        if (std::isfinite(value)) {
            values.push_back(static_cast<float>(value));
        }
    }
    if (values.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// Names for a message, the first twelve and how many more.
std::string name_list(const std::vector<std::string>& names) {
    std::string text;
    for (std::size_t i = 0; i < names.size() && i < 12; ++i) {
        text += (i == 0 ? "" : ", ") + names[i];
    }
    if (names.size() > 12) {
        text += " and " + std::to_string(names.size() - 12) + " more";
    }
    return text;
}

/// The messages of Poster: the callouts, those its limit leaves out, those without room, and
/// the edges of the picture its margins cover.
void report_poster(const detail::annotation::Outcome& outcome, const ExecutionContext& context) {
    context.report_message("Annotation (Poster): " + std::to_string(outcome.labelled) + " of " +
                           std::to_string(outcome.in_field) +
                           " objects in the field have a callout.");
    if (outcome.limited) {
        std::string text = "The field has more objects than Poster holds in its margins (" +
                           std::to_string(outcome.capacity) +
                           " at these Labels): " + std::to_string(outcome.labelled) + " of " +
                           std::to_string(outcome.in_field) + " are shown, by importance.";
        if (!outcome.beyond.empty()) {
            text +=
                " Left out for the limit, their markers too: " + name_list(outcome.beyond) + ".";
        }
        context.report_message(text + " Labels Many holds more; Quiet and Chart name more in "
                                      "the picture itself.");
    }
    if (!outcome.dropped.empty()) {
        context.report_message("Poster found no callout without a crossing or an overlong "
                               "leader for " +
                               name_list(outcome.dropped) +
                               "; these objects are left out, their markers too.");
    }
    if (!outcome.blocked.empty()) {
        context.report_message(
            "Poster found no way for a leader past another object's marker, so the less "
            "important of the two is left out, its marker too: " +
            name_list(outcome.blocked) + ".");
    }
    const auto& covered = outcome.covered;
    if (covered[0] + covered[1] + covered[2] + covered[3] > 0) {
        context.report_message(
            "Outside the poster frame: " + std::to_string(covered[0]) + " pixels at the left, " +
            std::to_string(covered[1]) + " at the top, " + std::to_string(covered[2]) +
            " at the right and " + std::to_string(covered[3]) +
            " at the bottom. Choose Fit whole picture to show the entire image, or use Crop "
            "in Margins mode first to add room for the labels at the original scale.");
    }
}

/// The figure lines that the layer keeps, or those of the stored set about the field; none, with
/// a message that says why, where the set is not stored or was not when the layer was made.
std::vector<detail::annotation::ConstellationFigure> figures_of(const std::string& kept,
                                                                const WorldCoordinates& solution,
                                                                const Image& input,
                                                                const ExecutionContext& context) {
    if (!kept.empty()) {
        if (detail::trimmed_text(kept) == detail::trimmed_text(figure_list_not_stored)) {
            const ObjectCatalogueSet& set =
                *find_object_catalogue_set(constellation_lines_set_identifier);
            const bool stored =
                object_catalogue_state(object_catalogue_folder(), set.files).complete();
            context.report_caution(
                std::string("Annotation drew no constellation lines: the figure lines were not "
                            "stored when the layer was made, and the layer keeps what it was "
                            "made with.") +
                (stored ? " They are stored now: empty Figures (Grid) to take them."
                        : " Fetch them once (Catalogues in the window of Annotation, "
                          "'starbench-cli objects download --set constellation_lines', or "
                          "starbench.download_object_catalogue(sets=[\"constellation_lines\"]) "
                          "in Python), then empty Figures (Grid)."));
            return {};
        }
        return detail::annotation::read_figure_list(kept);
    }
    try {
        return detail::annotation::read_figure_list(
            field_figure_list(object_catalogue_folder(), solution, input.width(), input.height()));
    } catch (const CatalogueError& error) {
        context.report_caution(std::string("Annotation drew no constellation lines: ") +
                               error.what());
    }
    return {};
}

class Annotate final : public Process {
  public:
    Annotate() : Process(annotate_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        try {
            (void)read_sky_object_list(parameters.text("objects"));
        } catch (const SkyObjectListError& error) {
            return ParameterProblem{
                .message = std::string("The objects have a mistake: ") + error.what(),
                .position = ParameterProblem::TextPosition{.parameter = "objects",
                                                           .offset = error.offset()}};
        }
        try {
            (void)object_catalogue_set_list(parameters.text("catalogues"));
        } catch (const CatalogueError& error) {
            return ParameterProblem{
                .message = std::string("Catalogues: ") + error.what(),
                .position = ParameterProblem::TextPosition{.parameter = "catalogues", .offset = 0}};
        }
        try {
            (void)detail::annotation::read_constellation_list(parameters.text("constellations"));
        } catch (const std::invalid_argument& error) {
            return ParameterProblem{.message = error.what(),
                                    .position = ParameterProblem::TextPosition{
                                        .parameter = "constellations", .offset = 0}};
        }
        try {
            (void)detail::annotation::read_figure_list(parameters.text("figures"));
        } catch (const std::invalid_argument& error) {
            return ParameterProblem{
                .message = error.what(),
                .position = ParameterProblem::TextPosition{.parameter = "figures", .offset = 0}};
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        if (input.width() == 0 || input.height() == 0 || input.channels() == 0) {
            return input;
        }
        // The last chance to stop before anything is drawn.
        context.report_progress(0.0);
        const WorldCoordinatesReading reading = read_world_coordinates(input.metadata());
        if (!reading.solution) {
            context.report_caution(
                "Annotation drew nothing: the picture has no astrometric solution" +
                (reading.problem.empty() ? std::string()
                                         : " that Starbench can use (" + reading.problem + ")") +
                ". Solve it with Plate Solve first; a layer of Annotation draws as soon as the "
                "picture below it has a solution.");
            return input;
        }
        if (!reading.note.empty()) {
            context.report_caution("Annotation: " + reading.note + ".");
        }
        const WorldCoordinates& solution = *reading.solution;
        std::vector<SkyObject> objects;
        const std::vector<std::string> wanted =
            object_catalogue_set_list(parameters.text("catalogues"));
        std::vector<std::string> sets = wanted;
        if (!parameters.text("objects").empty()) {
            objects = read_sky_object_list(parameters.text("objects"));
            sets = object_list_sets(parameters.text("objects"));
            if (sets != wanted) {
                context.report_caution(
                    "The objects kept with the settings come from other catalogues than "
                    "Catalogues names; empty Objects to read them again from the catalogues.");
            }
        } else {
            try {
                const auto catalogue = open_object_catalogue(object_catalogue_folder(), wanted);
                objects = read_sky_object_list(
                    field_object_list(*catalogue, solution, input.width(), input.height()));
            } catch (const CatalogueError& error) {
                context.report_caution(std::string("Annotation drew no objects: ") + error.what());
            }
        }
        detail::annotation::Settings settings = settings_of(parameters);
        if (settings.constellation_borders || settings.constellation_names) {
            if (!parameters.text("constellations").empty()) {
                settings.constellations =
                    detail::annotation::read_constellation_list(parameters.text("constellations"));
            } else {
                try {
                    settings.constellations =
                        detail::annotation::read_constellation_list(field_constellation_list(
                            object_catalogue_folder(), solution, input.width(), input.height()));
                } catch (const CatalogueError& error) {
                    context.report_caution(std::string("Annotation drew no constellations: ") +
                                           error.what());
                }
            }
        }
        if (settings.constellation_lines) {
            settings.figures = figures_of(parameters.text("figures"), solution, input, context);
        }
        // The credit names the sets an object in the picture comes from, the boundaries and the
        // figure lines.
        sets = sets_in_picture(sets, objects, solution, input.width(), input.height());
        if (!settings.constellations.empty()) {
            sets.emplace_back(constellation_set_identifier);
        }
        if (!settings.figures.empty()) {
            sets.emplace_back(constellation_lines_set_identifier);
        }
        settings.credit = object_catalogue_credit(sets);
        if (median_luminance(input) < 0.02) {
            context.report_caution(
                "The picture looks linear (its median is near black): Annotation draws in the "
                "colours of a finished picture, and a display stretch of a linear picture "
                "brightens its lines and letters along with the sky. Put the layer above the "
                "stretch, or stretch the picture first.");
        }
        Image output;
        const auto outcome =
            detail::annotation::draw(input, output, solution, objects, settings, context);
        if (outcome.fell_back) {
            context.report_caution(
                "The picture is too small for the margins of Poster: it is annotated in the "
                "Quiet style. Poster needs a picture of about " +
                std::to_string(static_cast<long long>(
                    std::ceil(38.0 * detail::annotation::poster_em_size(
                                         input.width(), input.height(), settings.text_size)))) +
                " pixels across or more.");
        }
        if (settings.style == Style::poster && !outcome.fell_back) {
            report_poster(outcome, context);
            return output;
        }
        context.report_message("Annotation: " + std::to_string(outcome.labelled) + " of " +
                               std::to_string(outcome.in_field) +
                               " objects in the field labelled.");
        if (!outcome.dropped.empty()) {
            context.report_message("Annotation found no free place for the labels of " +
                                   name_list(outcome.dropped) +
                                   "; these objects are left out, their markers too.");
        }
        return output;
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        const std::string& style = parameters.choice("style");
        return (style == "quiet" ? std::string() : style + ", ") + parameters.choice("labels") +
               " labels";
    }
};

} // namespace

std::unique_ptr<Process> make_annotate() { return std::make_unique<Annotate>(); }

} // namespace starbench::processes

namespace starbench {

std::optional<PosterView> poster_view(const Image& input, const ImageMetadata& metadata,
                                      const ParameterSet& parameters) {
    const auto reading = read_world_coordinates(metadata);
    if (!reading.solution || parameters.choice("style") != "poster" || input.width() == 0 ||
        input.height() == 0 || input.channels() == 0) {
        return std::nullopt;
    }
    auto settings = processes::settings_of(parameters);
    const auto objects = read_sky_object_list(parameters.text("objects"));
    auto sets = processes::sets_in_picture(object_list_sets(parameters.text("objects")), objects,
                                           *reading.solution, input.width(), input.height());
    if (settings.constellation_borders && !parameters.text("constellations").empty()) {
        sets.emplace_back(constellation_set_identifier);
    }
    if (settings.constellation_lines && !parameters.text("figures").empty() &&
        parameters.text("figures") != figure_list_not_stored) {
        sets.emplace_back(constellation_lines_set_identifier);
    }
    settings.credit = object_catalogue_credit(sets);
    const detail::ImageWithMetadata picture(input, metadata);
    return detail::annotation::measure_poster(picture.image(), *reading.solution, objects,
                                              settings);
}

} // namespace starbench
