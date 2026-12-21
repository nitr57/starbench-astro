// SPDX-License-Identifier: GPL-3.0-or-later

// The optional sets of the object catalogue (starbench/annotation.h, object_catalogue_sets):
// how the tables of each set are read into objects, and how their objects join those of the
// catalogue (cross-identification). catalogue_sets.cpp names the tables, their layouts and the
// frames of their positions.

#pragma once

#include <starbench/annotation.h>

#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail::annotation {

/// The objects of an optional set from the texts of its files, in the order of the set's files
/// (ObjectCatalogueSet::files), gzip undone; the text of a ReadMe is not read. stars_by_hd gives
/// the J2000 position of a star of the Bright Star Catalogue by its HD number (the stars that
/// light van den Bergh's nebulae); it may be empty. Throws CatalogueError for an unknown set or
/// a table without a single row of its layout.
[[nodiscard]] std::vector<SkyObject>
read_catalogue_set(std::string_view identifier, std::span<const std::string> texts,
                   const std::map<int, SkyPosition>& stars_by_hd = {});

/// The objects of the set joined to those of the catalogue, in place (the rule is that of
/// catalogue_sets.cpp): an object of the set that is one of the catalogue's, by a designation
/// they share or by position and size, adds its designation to the catalogue's and fills in what
/// that one lacks; any other is added. precision is how far, in arcminutes, the set's positions
/// may be off.
void cross_identify(std::vector<SkyObject>& objects, std::vector<SkyObject> additions,
                    double precision);

/// How far the positions of a set may be off, in arcminutes.
[[nodiscard]] double set_precision(std::string_view identifier);

/// The beginning of the designations a set gives its objects, such as "Sh 2-" or "PN G"; empty
/// for the boundaries and an unknown set.
[[nodiscard]] std::string_view set_designation_prefix(std::string_view identifier);

/// A designation as the catalogue writes it: "SH 2-155" gives "Sh 2-155", "UGC 00123" "UGC 123",
/// "N7320" "NGC 7320", "U248" "UGC 248", "I 342" "IC 342", "ARP319" "Arp 319", "MESSIER 77"
/// "M 77"; anything else trimmed.
[[nodiscard]] std::string normalised_designation(std::string_view text);

/// The HD numbers of the Bright Star Catalogue's stars and their positions, from its text.
[[nodiscard]] std::map<int, SkyPosition> bright_stars_by_hd(std::string_view bright_stars);

} // namespace starbench::detail::annotation
