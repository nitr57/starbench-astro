// SPDX-License-Identifier: GPL-3.0-or-later

// The picture of Annotation: markers of the objects by kind, their labels placed where they are
// easy to read, the coordinate grid with its labels, the compass, the scale bar, the caption with
// the legend and the credit line, drawn into a plate-solved picture.
//
// Everything is measured in the size of the labels (the em): the larger of 11 pixels and a
// sixtieth of the picture's shorter side, times the text size. So a picture shows the same
// annotation at every resolution, and a view of it scaled to a screen shows labels of about the
// same size.

#pragma once

#include "annotation/constellations.h"
#include "annotation/raster.h"

#include <starbench/annotation.h>
#include <starbench/image.h>
#include <starbench/poster.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail::annotation {

/// How many objects get a label: at most 8 of the notable ones, two dozen, five dozen; the
/// density also moves the faintest star and which objects count.
enum class Density { few, normal, many };

/// The look of the annotation.
enum class Style {
    /// Thin markers coloured by kind and the labels beside them, in the picture.
    quiet,
    /// Corner brackets in the picture and the names as callouts in dark margins around it,
    /// each joined to its marker by a leader that bends once at the frame (draw_poster).
    poster,
    /// The symbols of a star atlas and a colour per kind, with the grid, the constellations and
    /// the legend.
    chart,
};

/// What a label says.
enum class NameRule {
    /// The designation, and the common name below it where there is one.
    name_and_designation,
    designation,
    /// The common name, else the designation.
    name,
};

enum class CaptionPlace {
    /// A dark band across the bottom or the top of the picture, inside it.
    band,
    /// The caption over the picture at its bottom or top, with halos instead of a band.
    over_picture,
    off,
};

/// Where the caption went.
enum class CaptionLayout {
    none,
    bottom,
    top,
    /// A compact block in a corner, over the picture: where a band at the bottom and at the top
    /// would both cover much of the main object.
    corner,
};

struct Settings {
    Style style = Style::quiet;
    /// Poster only. Negative coordinates keep the original placement. Zero zoom fits
    /// the entire picture. Other values are percentages of the original dimensions.
    double poster_x = -1.0;
    double poster_y = -1.0;
    double poster_zoom = 100.0;
    Density density = Density::normal;
    double text_size = 1.0;
    bool deep_sky = true;
    bool stars = true;
    bool grid = true;
    CaptionPlace caption = CaptionPlace::band;
    NameRule name_rule = NameRule::name_and_designation;
    bool messier_first = true;
    double marker_scale = 1.0;
    bool colour_by_type = true;
    /// The strength of the dark halo behind lines and letters, 0 to 1.
    double halo = 0.7;
    /// The spacing of the grid's lines of declination in arcminutes; 0 chooses it.
    double grid_spacing = 0.0;
    bool compass = true;
    bool scale_bar = true;
    /// The legend in the caption (or the corner), where it tells more than one kind of marker
    /// apart, or markers and the borders of constellations.
    bool legend = false;
    /// The other designations of an object on its label, after its name.
    bool other_designations = false;
    /// The boundaries of the constellations about the field (read_constellation_list), their
    /// borders and their names.
    std::vector<ConstellationOutline> constellations;
    bool constellation_borders = false;
    bool constellation_names = false;
    /// The figures of the constellations about the field (read_figure_list), and their lines:
    /// under everything else but the grid and the borders, each line stopping short of the stars
    /// it joins (figure_gap).
    std::vector<ConstellationFigure> figures;
    bool constellation_lines = false;
    /// The caption's first line; empty for the most prominent object with a label.
    std::string caption_title;
    bool caption_centre = true;
    bool caption_field = true;
    bool caption_orientation = true;
    bool caption_date = false;
    bool caption_optics = false;
    bool caption_exposure = false;
    std::string photographer;
    bool credit_line = true;
    /// The text of the credit line: the catalogues the objects come from.
    std::string credit = object_catalogue_credit();
    /// The faintest star (V) that gets a label; 0 chooses it from the field's size.
    double star_limit = 0.0;
    /// Designations or names of objects to leave out.
    std::vector<std::string> hide;
};

/// What draw did.
struct Outcome {
    /// Objects whose position lies in the picture (after hide and merging).
    std::size_t in_field = 0;
    std::size_t marked = 0;
    std::size_t labelled = 0;
    /// Objects that were to have a label but found no place for it: they are left out, their
    /// markers too.
    std::vector<std::string> dropped;
    /// The markers drawn, by object (the designation of the one that leads a joint marker), with
    /// their lines in pixels; and the designations each joint marker stands for besides.
    struct Marker {
        std::string designation;
        std::vector<std::vector<Point>> lines;
        std::vector<std::string> joined;
    };
    std::vector<Marker> markers;
    /// The entries of the legend drawn, in its order: the kinds' labels, "Constellation line",
    /// "Constellation border".
    std::vector<std::string> legend;
    /// Whether borders of constellations were drawn, and the names of those named.
    bool borders = false;
    std::vector<std::string> constellations;
    /// The figure lines drawn, in pixels, clipped at the frame and shortened at their stars; in
    /// the order they were painted, all before the markers.
    std::vector<std::vector<Point>> figure_lines;
    /// The labels drawn, by object: its designation, and the box of the label in pixels (left,
    /// top, right, bottom). For the tests and the messages.
    struct Label {
        std::string designation;
        std::array<double, 4> box{};
        /// The object's position in pixels.
        Point anchor;
        /// Whether a leader joins the label to its marker.
        bool leader = false;
        /// Whether it is the region label of an object too large for a marker.
        bool region = false;
        /// The leader's ends, where there is one.
        Point leader_from;
        Point leader_to;
    };
    std::vector<Label> labels;
    /// The size of the labels, in pixels.
    double em = 0.0;
    /// The directions of north and east at the compass, as unit vectors in pixels (y down);
    /// nothing without a compass.
    std::optional<Point> north;
    std::optional<Point> east;
    /// The caption's title, where it went, and its box in pixels (left, top, right, bottom).
    std::string title;
    CaptionLayout caption = CaptionLayout::none;
    std::array<double, 4> caption_box{};
    /// The caption's line of the orientation, empty without one.
    std::string orientation;
    std::string field;
    /// The text of the scale bar, empty without one.
    std::string scale_bar;

    // Poster only.
    PosterView view;
    /// The frame of the picture inside the margins (left, top, right, bottom); the whole
    /// picture in the other styles.
    std::array<double, 4> frame{};
    /// The callouts in the margins, in the order of importance.
    struct Callout {
        std::string designation;
        /// The designations the callout stands for besides, where markers joined.
        std::vector<std::string> joined;
        /// The box of its text, in the margin.
        std::array<double, 4> box{};
        /// The left (0) or right (1) margin.
        int side = 0;
        /// The leader: from the marker's edge straight to the frame, bending there, and on to
        /// the text along the margin.
        Point from;
        Point bend;
        Point to;
        /// The object's position in pixels.
        Point anchor;
        /// The marker: the box of its corner brackets, or of its ring (whose circle the box
        /// bounds) where ring is set.
        std::array<double, 4> marker{};
        bool ring = false;
    };
    std::vector<Callout> callouts;
    /// The objects with a callout and the most the style holds there: Few 8, Normal 16, Many
    /// 24, fewer where the margins have less room. limited is set where the field had more
    /// objects to show than that; beyond names those left out for it, in the order of
    /// importance.
    std::size_t capacity = 0;
    bool limited = false;
    std::vector<std::string> beyond;
    /// The objects left out because a leader would otherwise pass over another object's marker
    /// where the layout found no way past it: the less important of the two each time, in the
    /// order they went.
    std::vector<std::string> blocked;
    /// The pixels of the picture the margins cover at each edge (left, top, right, bottom): 0
    /// where the picture had room of one plain colour there.
    std::array<std::size_t, 4> covered{};
    /// The room each margin needs, in pixels (left, top, right, bottom).
    std::array<std::size_t, 4> margins{};
    /// The picture is too small for the margins: it was drawn in the Quiet style instead.
    bool fell_back = false;
};

/// The em of a picture of this size.
[[nodiscard]] double em_size(std::size_t width, std::size_t height, double text_size);

/// The number of labels of a density.
[[nodiscard]] std::size_t label_count(Density density);

/// The faintest star that gets a label in a field of the diagonal (degrees), when the setting
/// leaves it to the field.
[[nodiscard]] double automatic_star_limit(double diagonal);

/// The marker colour of a kind, derived as engine/src/annotation/check_colours.py shows.
[[nodiscard]] Colour kind_colour(SkyObjectKind kind);

/// The colour of a kind's symbol in Chart (check_colours.py, CHART): one per kind of the
/// atlas, the bright nebulae (emission, reflection and of unknown kind) sharing one.
[[nodiscard]] Colour chart_colour(SkyObjectKind kind);

/// The kind under which Chart draws and lists an object: emission_nebula for every bright
/// nebula, galaxy_group and the others as they are.
[[nodiscard]] SkyObjectKind chart_kind(SkyObjectKind kind);

/// The em of Poster for a picture whose part without plain edges has this size: the larger of
/// 11 pixels and the longer side over 86, times the text size, so that the small capitals
/// (0.8 em) stay 10 pixels high where the picture is reduced to 1080 pixels on its long side.
[[nodiscard]] double poster_em_size(std::size_t width, std::size_t height, double text_size);

/// The most callouts Poster holds at a density: 8, 16, 24.
[[nodiscard]] std::size_t poster_capacity(Density density);

/// The room, in em, that a leader of Poster keeps from every marker but its own: it passes
/// neither through the box of the corner brackets grown by this on every side nor nearer a
/// ring's centre than the ring's radius and this. Markers that touch or lie within this of each
/// other are exempt from each other (the leader of the one starts within the other's room).
inline constexpr double poster_leader_clearance = 0.3;

/// How far a figure line stops short of a star it ends on, in pixels: where the star has a
/// marker of radius marker (its outer edge; 0 for none), 0.15 em beyond it; else the inner
/// radius that a star's marker of this V magnitude would leave free ((0.35 + 0.07 (6 - V)) em,
/// V from -1 to 6, times the marker size; 4 where the star is not among the field's objects).
[[nodiscard]] double figure_gap(double em, double marker_scale, double magnitude, double marker);

/// A common name as a label shows it: without a leading "the" (the next letter upper case), a
/// leading Bayer abbreviation as in the Bright Star Catalogue ("rho", "chi") as the Greek
/// letter; spaces trimmed. Unchanged when already so.
[[nodiscard]] std::string common_name_text(std::string_view name);

[[nodiscard]] std::optional<PosterView> measure_poster(const Image& image,
                                                       const WorldCoordinates& solution,
                                                       std::span<const SkyObject> objects,
                                                       const Settings& settings);

/// Render directly into the destination so that resizing the photograph for Poster
/// never requires an intermediate full copy. Source and destination may coincide.
Outcome draw(const Image& source, Image& image, const WorldCoordinates& solution,
             std::span<const SkyObject> objects, const Settings& settings,
             const ExecutionContext& context);

inline Outcome draw(Image& image, const WorldCoordinates& solution,
                    std::span<const SkyObject> objects, const Settings& settings) {
    return draw(image, image, solution, objects, settings, {});
}

} // namespace starbench::detail::annotation
