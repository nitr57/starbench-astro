// SPDX-License-Identifier: GPL-3.0-or-later

// The constellations of Annotation: their names, and the boundaries of the IAU (E. Delporte,
// "Délimitation scientifique des constellations", Cambridge University Press 1930) as the file
// bound_18.dat of the catalogue of A. C. Davenhall and S. K. Leggett (1989, VizieR VI/49) gives
// them: the corners of each constellation's outline at the equinox of B1875, one per line, right
// ascension in decimal hours (bytes 1-8), declination in degrees (10-18) and the abbreviation
// (20-23; SER1 and SER2 for the two parts of Serpens). Between two corners an outline follows a
// circle of right ascension or a parallel of declination of B1875; drawn at J2000, each point of
// it is precessed (annotation/sky_frames.h), which bends the parallels and tilts the circles a
// little, as the borders lie on the sky today.
//
// And their figures: the lines that join a constellation's bright stars, as the IAU's charts
// (made with Sky & Telescope, R. Sinnott and R. Fienberg; figures after A. MacRobert, CC BY 4.0)
// draw them, in the file constellations.lines.json of d3-celestial (O. Frohn, release v0.7.32,
// https://github.com/ofrohn/d3-celestial, whose readme credits the IAU's page "and some line
// modifications" of its author). The file is GeoJSON (RFC 7946): a FeatureCollection with a
// Feature per constellation, its IAU abbreviation as "id" ("Ori"; Serpens twice, once per part)
// and a MultiLineString of [longitude, latitude] pairs, each pair a star's place at J2000 in
// degrees, the right ascension written from -180 to 180 (negative: 12h to 24h). A line runs from
// star to star along the great circle between them.

#pragma once

#include <starbench/world_coordinates.h>

#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail::annotation {

/// The outline of a constellation (or of a part of Serpens): its corners at B1875, right
/// ascension and declination in degrees.
struct ConstellationOutline {
    /// The abbreviation as the file writes it: "ORI", "SER1".
    std::string abbreviation;
    std::vector<SkyPosition> corners;

    friend bool operator==(const ConstellationOutline&, const ConstellationOutline&) = default;
};

/// The outlines of bound_18.dat. Throws CatalogueError for a text without one.
[[nodiscard]] std::vector<ConstellationOutline>
read_constellation_boundaries(std::string_view text);

/// The outlines as the text of the parameter "constellations" of annotate: a line per outline,
/// its abbreviation and its corners separated by commas, each right ascension in hours and
/// declination in degrees (B1875), such as "ORI 4.68333 15.5, 4.68333 10, ...".
[[nodiscard]] std::string write_constellation_list(const std::vector<ConstellationOutline>& list);

/// The outlines of such a text; throws std::invalid_argument naming the line for a mistake.
[[nodiscard]] std::vector<ConstellationOutline> read_constellation_list(std::string_view text);

/// The outlines that reach within the radius (degrees) of a position (J2000), or contain it.
[[nodiscard]] std::vector<ConstellationOutline>
outlines_near(const std::vector<ConstellationOutline>& all, const SkyPosition& centre,
              double radius);

/// Whether the outline holds the position (J2000).
[[nodiscard]] bool outline_contains(const ConstellationOutline& outline,
                                    const SkyPosition& position);

/// The pieces of the outline's edges as points of the sky (J2000), each edge once even where two
/// outlines share it; points at most step degrees apart. Edges to a celestial pole, which close
/// the outline of Octans, are no borders and left out.
[[nodiscard]] std::vector<std::vector<SkyPosition>>
border_edges(const std::vector<ConstellationOutline>& outlines, double step);

/// The figure of a constellation: its lines, each the places of the stars it joins in order, at
/// J2000 (right ascension 0 to 360 and declination in degrees).
struct ConstellationFigure {
    /// The IAU abbreviation as the file writes it: "Ori".
    std::string abbreviation;
    std::vector<std::vector<SkyPosition>> lines;

    friend bool operator==(const ConstellationFigure&, const ConstellationFigure&) = default;
};

/// The figures of constellations.lines.json. Throws CatalogueError naming what is wrong: a text
/// that is not JSON, no list of features, a feature without the abbreviation of a constellation
/// or without lines, a line of fewer than two stars, a star that is not a longitude and a
/// latitude in degrees, and a file without a figure.
[[nodiscard]] std::vector<ConstellationFigure> read_constellation_lines(std::string_view text);

/// The figures as the text of the parameter "figures" of annotate: a row per line, the
/// constellation's abbreviation and its stars separated by commas, each right ascension in hours
/// and declination in degrees (J2000), such as "Ori 5.919529 7.407064, 5.418851 6.349703". A
/// constellation of several lines has a row for each.
[[nodiscard]] std::string write_figure_list(const std::vector<ConstellationFigure>& figures);

/// The figures of such a text, the rows of one constellation that follow each other joined;
/// rows that are empty or start with '#' are skipped. Throws std::invalid_argument naming the
/// row for a mistake.
[[nodiscard]] std::vector<ConstellationFigure> read_figure_list(std::string_view text);

/// The lines of the figures that pass within the radius (degrees) of a position (J2000), each
/// line whole; figures without such a line are left out.
[[nodiscard]] std::vector<ConstellationFigure>
figures_near(const std::vector<ConstellationFigure>& all, const SkyPosition& centre, double radius);

/// The angular distance (degrees) of a position from the great-circle arc between a and b, the
/// shorter way round.
[[nodiscard]] double arc_distance(const SkyPosition& position, const SkyPosition& a,
                                  const SkyPosition& b);

/// Points of the great-circle arc from a to b (the shorter way), a and b included, at most step
/// degrees apart.
[[nodiscard]] std::vector<SkyPosition> great_circle_points(const SkyPosition& a,
                                                           const SkyPosition& b, double step);

} // namespace starbench::detail::annotation
