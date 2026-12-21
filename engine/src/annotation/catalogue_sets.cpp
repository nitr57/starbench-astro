// SPDX-License-Identifier: GPL-3.0-or-later

// The optional sets of the object catalogue (annotation/catalogue_sets.h, starbench/annotation.h).
//
// Each set is a table of VizieR (CDS, Strasbourg) as its mirror at the Harvard-Smithsonian
// Center for Astrophysics serves it, pinned by length and SHA-256, with the table's ReadMe,
// which describes its columns; none of the ReadMes states a licence. The tables, their columns
// (bytes counted from 1, as the ReadMes count them) and the frame of their positions:
// - Sharpless (1959), "Catalogue of H II Regions", ApJS 4, 257 (VII/20, catalog.dat.gz): the
//   number (1-4), the B1950 position that CDS computed from the original B1900 one (35-48) and
//   the largest diameter in arcminutes (49-52). Emission nebulae, "Sh 2-155".
// - Lynds (1965), "Catalogue of Bright Nebulae", ApJS 12, 163 (VII/9, catalog.dat): the running
//   number of the paper (2-5), the galactic position to 0.01 degree (7-19; the B1950 position is
//   given to the minute of time only), the largest and smallest dimensions in arcminutes (36-43)
//   and other names (61-68: NGC, IC, S for Sharpless). Nebulae of no stated kind, "LBN 974".
// - Lynds (1962), "Catalogue of Dark Nebulae", ApJS 7, 1 (VII/7A, ldn): the number (1-4; four
//   clouds without one are left out), the galactic position to 0.01 degree (23-35), the area in
//   square degrees (37-43), taken as a circle, and the Barnard numbers of the cloud (61-92). Dark
//   nebulae, "LDN 1622".
// - Barnard (1927), "A Photographic Atlas of Selected Regions of the Milky Way" (VII/220A,
//   barnard.dat, by Takahashi, Ohishi and Gray): the number (2-5), the B1875 position of the
//   atlas (6-20) and the diameter in arcminutes (40-44). Dark nebulae, "B 33" as OpenNGC writes
//   Barnard's numbers.
// - van den Bergh (1966), "Catalogue of Reflection Nebulae", AJ 71, 990 (VII/21, catalog.dat):
//   the number (2-4), the HD number of the lighting star (17-22), the galactic position to 0.1
//   degree (25-34) and the largest radii on the blue and red prints in arcminutes (71-81). The
//   position is that of the star in the Bright Star Catalogue where it is there, else the
//   galactic one. Reflection nebulae, "vdB 14".
// - Arp (1966), "Atlas of Peculiar Galaxies", ApJS 14, 1, in the index of D. Webb (1996), Sky &
//   Telescope 92, 92 (VII/192, arplist.dat): every galaxy of each view, its Arp number (1-3), its
//   name (5-20), V (21-24), its dimensions in arcminutes (27-35) and its J2000 position
//   (58-77). Galaxies by their own names; "Arp 273" is another designation of each.
// - Hickson (1982), "Systematic Properties of Compact Groups of Galaxies", ApJ 255, 382 (VII/213,
//   groups.dat): the number (1-3), the B1950 position (5-17), the angular size in arcminutes
//   (24-28), the total magnitude (29-33) and other names of the group (46-72; those of Arp and
//   Vorontsov-Velyaminov are kept, those of a member galaxy are the member's). Groups of
//   galaxies, "HCG 92".
// - Nilson (1973), "Uppsala General Catalogue of Galaxies" (VII/26D, catalog.dat.gz): the number
//   (5-9), the B1950 position to 0.1 minute of time and the arcminute (11-21), the axes on the
//   blue print in arcminutes (39-49; on the red one where the blue are missing, 70-80), the
//   position angle (50-52) and the photographic magnitude (61-64). Galaxies, "UGC 12158". Its
//   ReadMe asks that it go with every machine-readable copy: it is stored with the table.
// - Abell, Corwin and Olowin (1989), "A Catalog of Rich Clusters of Galaxies", ApJS 70, 1
//   (VII/110A, table3.dat.gz and table4.dat.gz, the northern and the southern rich clusters):
//   the number (1-4), the B1950 position (7-20), the redshift (134-138) and the distance class
//   (143). The size is the Abell radius, 1.7/z arcminutes (Abell 1958, ApJS 3, 211), as a
//   diameter of at most three degrees; without a redshift that of the median redshift of the
//   clusters of its distance class with one. Clusters of galaxies, "Abell 1656".
// - Acker et al. (1992), "Strasbourg-ESO Catalogue of Galactic Planetary Nebulae" (V/84,
//   main.dat.gz and diam.dat.gz): the PN G designation (1-10), the B1950 position (13-34), the
//   main designation (46-58) and other names (115-224, of which Messier's numbers are kept), and
//   the optical diameter in arcseconds (diam.dat, 14-19). Planetary nebulae by their main
//   designation ("NGC 6543", "A 39"); "PN G096.4+29.9" is another.
// - Davenhall and Leggett (1989), "Catalogue of Constellation Boundary Data" (VI/49,
//   bound_18.dat), the boundaries of Delporte (1930) at the equinox of B1875; read by
//   annotation/constellations.h.
//
// The figure lines of the constellations (constellation_lines) are no table of VizieR: they are
// the file constellations.lines.json of d3-celestial (O. Frohn), release v0.7.32 of 2020-09-13
// (the file last changed on 2020-03-20), with the readme of its data folder and its licence,
// from raw.githubusercontent.com; read by annotation/constellations.h. The readme of the
// project credits the IAU's constellation page for the lines, "and some line modifications" of
// its author; the IAU published its charts, made with Sky & Telescope, under CC BY 4.0, and the
// author answered on 2026-12-04 that the constellation data are to be credited under those terms
// (https://github.com/ofrohn/d3-celestial/issues/161 and /162); the project's code is under
// BSD-3-Clause.
//
// Positions of B1875, B1900 and B1950 are brought to J2000 by precession (annotation/
// sky_frames.h), galactic ones by the rotation of the Hipparcos catalogue.
//
// Cross-identification. The sets join the catalogue in the order of object_catalogue_sets, after
// OpenNGC, whose designation an object keeps (Messier, NGC, IC, Caldwell, Barnard); a set joined
// earlier keeps its designation before a later one. An object of a set is one already in the
// catalogue when
// 1. they share a designation (the catalogue's own or another, such as the NGC number that LBN
//    gives, the Sharpless number of OpenNGC's identifiers, or the name of a galaxy of Arp's
//    atlas) and their sizes, where both are known, differ by less than a factor of three; or
// 2. both are of the same family (bright nebulae; dark nebulae; galaxies; groups and clusters
//    of galaxies; planetary nebulae), their centres lie within the larger of the set's
//    precision and a quarter of the smaller size, and their sizes differ by less than a factor
//    of two and a half (without a known size: within the precision only).
// Then the set's designation becomes another designation of the object, and what the object
// lacks (size, position angle, magnitude) is taken from the set; else the object is added. The
// labels show the designation; the others only where the user asks for them.

#include "annotation/catalogue_sets.h"

#include "annotation/sky_frames.h"
#include "annotation/text_numbers.h"
#include "text/number_text.h"

#include <starbench/star_catalogue.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <unordered_map>
#include <utility>

namespace starbench {

namespace {

constexpr std::string_view vizier = "https://vizier.cfa.harvard.edu/ftp/cats/";
constexpr std::string_view vizier_host = "vizier.cfa.harvard.edu";
constexpr std::string_view no_licence =
    "no licence is stated in the table's ReadMe (VizieR, CDS Strasbourg)";

ObjectCatalogueFile table_file(std::string_view catalogue, std::string_view file,
                               std::string_view title, std::uint64_t bytes, std::string sha256,
                               std::string_view credit, std::string_view licence = no_licence) {
    std::string flat(catalogue);
    std::replace(flat.begin(), flat.end(), '/', '_');
    return ObjectCatalogueFile{flat + "." + std::string(file),
                               std::string(title),
                               std::string(vizier) + std::string(catalogue) + "/" +
                                   std::string(file),
                               std::string(vizier_host),
                               bytes,
                               std::move(sha256),
                               std::string(licence),
                               std::string(credit)};
}

constexpr std::string_view d3_celestial =
    "https://raw.githubusercontent.com/ofrohn/d3-celestial/v0.7.32/";
constexpr std::string_view d3_celestial_licence =
    "the figures are those of the IAU's constellation charts, made with Sky & Telescope (R. "
    "Sinnott, R. Fienberg), under CC BY 4.0, as the author of d3-celestial states for its "
    "constellation data; d3-celestial itself is under BSD-3-Clause (Copyright (c) 2015, Olaf "
    "Frohn)";

ObjectCatalogueFile d3_celestial_file(std::string_view path, std::string_view name,
                                      std::string_view title, std::uint64_t bytes,
                                      std::string sha256) {
    return ObjectCatalogueFile{
        "d3-celestial." + std::string(name),
        std::string(title),
        std::string(d3_celestial) + std::string(path),
        "raw.githubusercontent.com",
        bytes,
        std::move(sha256),
        std::string(d3_celestial_licence),
        "IAU and Sky & Telescope (R. Sinnott, R. Fienberg, A. MacRobert), CC BY 4.0; "
        "d3-celestial by O. Frohn, https://github.com/ofrohn/d3-celestial"};
}

const std::vector<ObjectCatalogueSet>& sets() {
    static const std::vector<ObjectCatalogueSet> list{
        {"sharpless",
         "Sharpless: H II regions",
         "Sharpless (1959), VizieR VII/20",
         "Sh 2 (Sharpless 1959)",
         true,
         {table_file("VII/20", "ReadMe", "Sharpless (1959): the description of the table", 4083,
                     "33f43604a70374b32bc23af1362f7c5e9f3d69e52393dfddd28cae0f7c766989",
                     "Sharpless, S. 1959, ApJS 4, 257; VizieR VII/20"),
          table_file("VII/20", "catalog.dat.gz", "Sharpless (1959): 313 H II regions", 8137,
                     "7ef4f74a2dfe6ebbb5237de101a6432d1af1491a39a10bdd93372122df1b896b",
                     "Sharpless, S. 1959, ApJS 4, 257; VizieR VII/20")}},
        {"vdb",
         "van den Bergh: reflection nebulae",
         "van den Bergh (1966), VizieR VII/21",
         "vdB (van den Bergh 1966)",
         true,
         {table_file("VII/21", "ReadMe", "van den Bergh (1966): the description of the table", 5537,
                     "0ce6bb16ec51538c18b9f53a91fa008883d424e18b411ef3014f7a79173c1527",
                     "van den Bergh, S. 1966, AJ 71, 990; VizieR VII/21"),
          table_file("VII/21", "catalog.dat", "van den Bergh (1966): 158 reflection nebulae", 12761,
                     "8d8fd85e18b77666275fdcb4e6d47dc7fd03581fbe216683f266170b14feab6d",
                     "van den Bergh, S. 1966, AJ 71, 990; VizieR VII/21")}},
        {"barnard",
         "Barnard: dark nebulae",
         "Barnard (1927), VizieR VII/220A",
         "Barnard (1927)",
         true,
         {table_file("VII/220A", "ReadMe", "Barnard (1927): the description of the table", 4996,
                     "0e3712b7ced37610a36123436acce1d6b4d71189b88f008bfc60faa8352045f4",
                     "Barnard, E. E. 1927; Takahashi, Ohishi and Gray; VizieR VII/220A"),
          table_file("VII/220A", "barnard.dat", "Barnard (1927): 349 dark objects", 15076,
                     "07285d0872fbfdb6b240206179a0bee770b777da44841ba21a09df825482341c",
                     "Barnard, E. E. 1927; Takahashi, Ohishi and Gray; VizieR VII/220A")}},
        {"lbn",
         "Lynds: bright nebulae (LBN)",
         "Lynds (1965), VizieR VII/9",
         "LBN (Lynds 1965)",
         true,
         {table_file("VII/9", "ReadMe", "Lynds (1965): the description of the table", 5247,
                     "f63e54eab663e1e21b553b56caca99f497dd5903912d2162f95e3edff6347071",
                     "Lynds, B. T. 1965, ApJS 12, 163; VizieR VII/9"),
          table_file("VII/9", "catalog.dat", "Lynds (1965): 1125 bright nebulae", 70072,
                     "ba501b6d0479bfecf3de55e66bc7aec61aabacce48fafecf480bf0fa31a16c1b",
                     "Lynds, B. T. 1965, ApJS 12, 163; VizieR VII/9")}},
        {"ldn",
         "Lynds: dark nebulae (LDN)",
         "Lynds (1962), VizieR VII/7A",
         "LDN (Lynds 1962)",
         true,
         {table_file("VII/7A", "ReadMe", "Lynds (1962): the description of the table", 6848,
                     "2d87ae5873240d401ff3bcf89015e2c97666e60a5ea161bbdeb7918add389eb7",
                     "Lynds, B. T. 1962, ApJS 7, 1; VizieR VII/7A"),
          table_file("VII/7A", "ldn", "Lynds (1962): 1791 dark nebulae", 108608,
                     "44be8ef67fddbc43d5b96dad97a798e2cfe110526cc8654e50cf323f0f328832",
                     "Lynds, B. T. 1962, ApJS 7, 1; VizieR VII/7A")}},
        {"sepn",
         "Strasbourg-ESO: planetary nebulae",
         "Acker et al. (1992), VizieR V/84",
         "PN G (Acker et al. 1992)",
         true,
         {table_file("V/84", "ReadMe", "Acker et al. (1992): the description of the tables", 24068,
                     "fcb6c72380968f3ade1e07e7feccfd70db7a814e9942d51313e93486df4848ee",
                     "Acker, A. et al. 1992, Strasbourg-ESO Catalogue of Galactic Planetary "
                     "Nebulae; VizieR V/84"),
          table_file("V/84", "main.dat.gz", "Acker et al. (1992): 1143 planetary nebulae", 44509,
                     "5e05c07a390d50a76ea86d77bdfe20acb1fce433a840e0199c03e60a39e0604f",
                     "Acker, A. et al. 1992; VizieR V/84"),
          table_file("V/84", "diam.dat.gz", "Acker et al. (1992): their diameters", 10008,
                     "7b1cb16a41a4ff9a93bd86333317a2a6e33044d5a299383eef951c80abe20cc4",
                     "Acker, A. et al. 1992; VizieR V/84")}},
        {"arp",
         "Arp: peculiar galaxies",
         "Arp (1966) in the index of Webb (1996), VizieR VII/192",
         "Arp (1966)",
         true,
         {table_file("VII/192", "ReadMe", "Arp's peculiar galaxies: the description of the table",
                     8660, "6fef5ac7d82f6691bd0b3e84c6b28c3f42c2417277d0cd6cbaf147f6fe8d85c5",
                     "Arp, H. 1966, ApJS 14, 1; Webb, D. 1996; VizieR VII/192"),
          table_file("VII/192", "arplist.dat", "Arp's peculiar galaxies: 592 galaxies", 46176,
                     "ef61ecc31ecd846807c9c573dd28391e51f43a37edc8b321cb157a4fb3db0585",
                     "Arp, H. 1966, ApJS 14, 1; Webb, D. 1996; VizieR VII/192")}},
        {"hickson",
         "Hickson: compact groups of galaxies",
         "Hickson (1982), VizieR VII/213",
         "HCG (Hickson 1982)",
         true,
         {table_file("VII/213", "ReadMe", "Hickson (1982): the description of the tables", 14784,
                     "f69419308faa3e9bae017aee5c8648ee1573d5a2a893d6bf0353805c47959f0b",
                     "Hickson, P. 1982, ApJ 255, 382; VizieR VII/213"),
          table_file("VII/213", "groups.dat", "Hickson (1982): 100 compact groups", 4787,
                     "8e980c2248cdf5ed6e9ae31308efb616c696814999ce0eea06c8d29173c8b2ca",
                     "Hickson, P. 1982, ApJ 255, 382; VizieR VII/213")}},
        {"ugc",
         "Uppsala General Catalogue of galaxies (UGC)",
         "Nilson (1973), VizieR VII/26D",
         "UGC (Nilson 1973)",
         true,
         {table_file("VII/26D", "ReadMe", "UGC (Nilson 1973): the description of the table", 14222,
                     "3b21fdc2ddae7b0b9a21877c2379c63d159dea9f5d98375e8b2a4b90c6a761c7",
                     "Nilson, P. 1973, Uppsala General Catalogue of Galaxies; VizieR VII/26D",
                     "no licence is stated; the ReadMe asks that a copy of it go with every "
                     "machine-readable copy of the catalogue, so it is stored with it"),
          table_file("VII/26D", "catalog.dat.gz", "UGC (Nilson 1973): 12921 galaxies", 270312,
                     "7227aecea9c8eb88e2f6c969751d36941bdef6f40826cd84d5bf59f8d99f81c7",
                     "Nilson, P. 1973, Uppsala General Catalogue of Galaxies; VizieR VII/26D",
                     "no licence is stated; the ReadMe asks that a copy of it go with every "
                     "machine-readable copy of the catalogue, so it is stored with it")}},
        {"abell",
         "Abell: rich clusters of galaxies",
         "Abell, Corwin and Olowin (1989), VizieR VII/110A",
         "Abell (Abell, Corwin & Olowin 1989)",
         true,
         {table_file("VII/110A", "ReadMe", "Abell et al. (1989): the description of the tables",
                     24210, "8065ba8f51c4f26ed0813bef593acf1bdedca54fdf8e824ab56a0c42f855bc60",
                     "Abell, G. O., Corwin, H. G. and Olowin, R. P. 1989, ApJS 70, 1; VizieR "
                     "VII/110A"),
          table_file("VII/110A", "table3.dat.gz", "Abell et al. (1989): 2712 northern clusters",
                     85492, "83e695e5fbe971fa32a8e4089447ce5cc71bcce1ad74ec8fac66ba531fceefcf",
                     "Abell, G. O., Corwin, H. G. and Olowin, R. P. 1989; VizieR VII/110A"),
          table_file("VII/110A", "table4.dat.gz", "Abell et al. (1989): 1364 southern clusters",
                     59063, "12c992ca129255a2e20c1498ac4ab2f193882642eaf0c8ca2ecd2c98ffa9298d",
                     "Abell, G. O., Corwin, H. G. and Olowin, R. P. 1989; VizieR VII/110A")}},
        {std::string(constellation_set_identifier),
         "Boundaries of the constellations",
         "Delporte (1930) in Davenhall and Leggett (1989), VizieR VI/49",
         "constellation boundaries: IAU (Delporte 1930)",
         false,
         {table_file("VI/49", "ReadMe", "Constellation boundaries: the description of the tables",
                     5912, "af906e494b7390de1257a06934b69ce1a87e1c4a55776d2e8c16de8e3b468705",
                     "Davenhall, A. C. and Leggett, S. K. 1989; VizieR VI/49"),
          table_file("VI/49", "bound_18.dat", "Constellation boundaries of B1875", 40690,
                     "3f563d0e3002a410afbc551791db6297cbfc3d291a20deb18f1fd7b4df60d7b8",
                     "Delporte, E. 1930; Davenhall, A. C. and Leggett, S. K. 1989; VizieR "
                     "VI/49")}},
        {std::string(constellation_lines_set_identifier),
         "Figure lines of the constellations",
         "IAU and Sky & Telescope charts in d3-celestial v0.7.32 (O. Frohn)",
         "constellation lines: IAU and Sky & Telescope (CC BY 4.0), d3-celestial (O. Frohn, "
         "BSD-3-Clause)",
         false,
         {d3_celestial_file("data/readme.md", "ReadMe",
                            "d3-celestial: the description of its data files", 7563,
                            "f222a083836789455ed88726efb88ad80fa6a5a50538dd59d4600f2240e5a387"),
          d3_celestial_file("LICENSE", "LICENSE", "d3-celestial: its licence (BSD-3-Clause)", 1480,
                            "a8c79239001ad4bea243d1796b85084e1fc39309c5c5a663930a1b46320254c6"),
          d3_celestial_file("data/constellations.lines.json", "constellations.lines.json",
                            "d3-celestial: the figure lines of the 88 constellations", 27136,
                            "294f66bef5d5cf50b1e17f16d2efa1d97a15131612c68dd935adef6e7373e13c")}},
    };
    return list;
}

} // namespace

std::span<const ObjectCatalogueSet> object_catalogue_sets() { return sets(); }

const ObjectCatalogueSet* find_object_catalogue_set(std::string_view identifier) {
    for (const ObjectCatalogueSet& set : sets()) {
        if (set.identifier == identifier) {
            return &set;
        }
    }
    return nullptr;
}

std::vector<std::string> object_catalogue_set_list(std::string_view text) {
    std::set<std::string> named;
    std::string current;
    const auto finish = [&] {
        if (current.empty()) {
            return;
        }
        std::string lower;
        for (const char c : current) {
            lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        const ObjectCatalogueSet* set = find_object_catalogue_set(lower);
        if (set == nullptr || !set->objects) {
            std::string known;
            for (const ObjectCatalogueSet& each : sets()) {
                if (each.objects) {
                    known += (known.empty() ? "" : ", ") + each.identifier;
                }
            }
            throw CatalogueError("\"" + current + "\" is no catalogue of objects; there are " +
                                 known + ".");
        }
        named.insert(lower);
        current.clear();
    };
    for (const char c : text) {
        if (c == ',' || c == ';' || std::isspace(static_cast<unsigned char>(c)) != 0) {
            finish();
        } else {
            current += c;
        }
    }
    finish();
    std::vector<std::string> ordered;
    for (const ObjectCatalogueSet& set : sets()) {
        if (named.count(set.identifier) != 0) {
            ordered.push_back(set.identifier);
        }
    }
    return ordered;
}

std::vector<std::string> object_list_sets(std::string_view text) {
    constexpr std::string_view header = "# catalogues:";
    if (!text.starts_with(header)) {
        return {};
    }
    const std::size_t end = text.find('\n');
    try {
        return object_catalogue_set_list(text.substr(header.size(), end - header.size()));
    } catch (const CatalogueError&) {
        return {};
    }
}

namespace detail::annotation {

namespace {

constexpr double nan = std::numeric_limits<double>::quiet_NaN();

std::string_view strip(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

/// The bytes first to last of a line, counted from 1 as the ReadMes count them, stripped; empty
/// where the line is shorter.
std::string_view bytes(std::string_view line, std::size_t first, std::size_t last) {
    if (line.size() < first) {
        return {};
    }
    return strip(line.substr(first - 1, last - first + 1));
}

double real(std::string_view line, std::size_t first, std::size_t last) {
    // A number written ".18", "-.5" or "34." is read as well.
    std::string fixed(bytes(line, first, last));
    if (!fixed.empty() && fixed.front() == '.') {
        fixed.insert(0, "0");
    } else if (fixed.size() > 1 && (fixed.front() == '-' || fixed.front() == '+') &&
               fixed[1] == '.') {
        fixed.insert(1, "0");
    }
    if (!fixed.empty() && fixed.back() == '.') {
        fixed += '0';
    }
    const auto value = parse_real(fixed);
    return value ? *value : nan;
}

std::optional<int> integer(std::string_view line, std::size_t first, std::size_t last) {
    const auto value = parse_integer(bytes(line, first, last));
    if (!value || *value < 0 || *value > std::numeric_limits<int>::max()) {
        return std::nullopt;
    }
    return static_cast<int>(*value);
}

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (!strip(line).empty()) {
            lines.push_back(line);
        }
        start = end + 1;
    }
    return lines;
}

/// A position of hours, minutes and seconds of right ascension and the sign, degrees, minutes
/// and seconds of declination (each a range of bytes; a range of 0 is no field, a missing value
/// counts 0, as the tables leave seconds blank); nothing where hours or degrees are missing.
struct Columns {
    std::size_t h0, h1, m0, m1, s0, s1, sign, d0, d1, dm0, dm1, ds0, ds1;
};

std::optional<SkyPosition> equatorial(std::string_view line, const Columns& c) {
    const double hours = real(line, c.h0, c.h1);
    const double minutes = real(line, c.m0, c.m1);
    const double seconds = c.s0 == 0 ? 0.0 : real(line, c.s0, c.s1);
    const double degrees = real(line, c.d0, c.d1);
    const double arcminutes = real(line, c.dm0, c.dm1);
    const double arcseconds = c.ds0 == 0 ? 0.0 : real(line, c.ds0, c.ds1);
    if (!std::isfinite(hours) || !std::isfinite(degrees) || !std::isfinite(minutes)) {
        return std::nullopt;
    }
    const double sign = line.size() >= c.sign && line[c.sign - 1] == '-' ? -1.0 : 1.0;
    const auto or_zero = [](double v) { return std::isfinite(v) ? v : 0.0; };
    return SkyPosition{(hours + minutes / 60.0 + or_zero(seconds) / 3600.0) * 15.0,
                       sign *
                           (degrees + or_zero(arcminutes) / 60.0 + or_zero(arcseconds) / 3600.0)};
}

SkyObject made(SkyObjectKind kind, std::string designation, const SkyPosition& position,
               double major, double minor = nan) {
    SkyObject object;
    object.kind = kind;
    object.designation = std::move(designation);
    object.position = position;
    object.major = std::isfinite(major) && major > 0.0 ? major : nan;
    object.minor = std::isfinite(minor) && minor > 0.0 ? minor : object.major;
    return object;
}

void add_other(SkyObject& object, const std::string& designation) {
    if (!designation.empty() && designation != object.designation &&
        std::find(object.other_designations.begin(), object.other_designations.end(),
                  designation) == object.other_designations.end()) {
        object.other_designations.push_back(designation);
    }
}

std::vector<SkyObject> read_sharpless(std::string_view text) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const auto number = integer(line, 1, 4);
        const auto b1950 = equatorial(line, {35, 36, 37, 38, 0, 0, 42, 43, 44, 45, 46, 47, 48});
        if (!number || !b1950) {
            continue;
        }
        // Deci-seconds of right ascension.
        SkyPosition position = *b1950;
        position.ra += real(line, 39, 41) / 10.0 / 3600.0 * 15.0;
        objects.push_back(made(SkyObjectKind::emission_nebula, "Sh 2-" + std::to_string(*number),
                               from_besselian(position, 1950.0), real(line, 49, 52)));
    }
    return objects;
}

std::vector<SkyObject> read_lbn(std::string_view text) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const auto number = integer(line, 2, 5);
        const double l = real(line, 7, 12);
        const double b = real(line, 14, 19);
        if (!number || !std::isfinite(l) || !std::isfinite(b)) {
            continue;
        }
        SkyObject object = made(SkyObjectKind::nebula, "LBN " + std::to_string(*number),
                                from_galactic(l, b), real(line, 36, 39), real(line, 41, 43));
        const std::string_view name = bytes(line, 61, 68);
        if (name.starts_with("NGC") || name.starts_with("IC")) {
            add_other(object, normalised_designation(name));
        } else if (name.starts_with("S ")) {
            add_other(object, "Sh 2-" + std::string(strip(name.substr(2))));
        }
        objects.push_back(std::move(object));
    }
    return objects;
}

std::vector<SkyObject> read_ldn(std::string_view text) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const auto number = integer(line, 1, 4);
        const double l = real(line, 23, 28);
        const double b = real(line, 30, 35);
        if (!number || !std::isfinite(l) || !std::isfinite(b)) {
            continue;
        }
        const double area = real(line, 37, 43);
        const double diameter = std::isfinite(area) && area > 0.0
                                    ? 2.0 * std::sqrt(area / std::numbers::pi) * 60.0
                                    : nan;
        SkyObject object = made(SkyObjectKind::dark_nebula, "LDN " + std::to_string(*number),
                                from_galactic(l, b), diameter);
        // A cloud with one Barnard number is that object; one with several holds them.
        std::vector<std::string> barnard;
        for (std::size_t at = 61; at + 3 <= 92 && at <= line.size(); at += 4) {
            const std::string_view id = bytes(line, at, at + 3);
            if (!id.empty()) {
                barnard.push_back("B " + std::string(id));
            }
        }
        if (barnard.size() == 1) {
            add_other(object, barnard.front());
        }
        objects.push_back(std::move(object));
    }
    return objects;
}

std::vector<SkyObject> read_barnard(std::string_view text) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const std::string_view number = bytes(line, 2, 5);
        const auto b1875 = equatorial(line, {6, 7, 9, 10, 12, 13, 15, 16, 17, 19, 20, 0, 0});
        if (number.empty() || !b1875) {
            continue;
        }
        objects.push_back(made(SkyObjectKind::dark_nebula, "B " + std::string(number),
                               from_besselian(*b1875, 1875.0), real(line, 40, 44)));
    }
    return objects;
}

std::vector<SkyObject> read_vdb(std::string_view text, const std::map<int, SkyPosition>& by_hd) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const auto number = integer(line, 2, 4);
        const double l = real(line, 25, 29);
        const double b = real(line, 30, 34);
        if (!number || !std::isfinite(l) || !std::isfinite(b)) {
            continue;
        }
        SkyPosition position = from_galactic(l, b);
        if (const auto hd = integer(line, 17, 22)) {
            if (const auto star = by_hd.find(*hd); star != by_hd.end()) {
                position = star->second;
            }
        }
        const double radius = std::max(real(line, 71, 75), real(line, 77, 81));
        objects.push_back(made(SkyObjectKind::reflection_nebula, "vdB " + std::to_string(*number),
                               position, 2.0 * radius));
    }
    return objects;
}

std::vector<SkyObject> read_arp(std::string_view text) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const auto number = integer(line, 1, 3);
        const std::string_view name = bytes(line, 5, 20);
        const auto j2000 = equatorial(line, {58, 59, 61, 62, 64, 67, 69, 70, 71, 73, 74, 76, 77});
        if (!number || name.empty() || !j2000) {
            continue;
        }
        SkyObject object = made(SkyObjectKind::galaxy, normalised_designation(name), *j2000,
                                real(line, 27, 30), real(line, 32, 35));
        object.magnitude = real(line, 21, 24);
        add_other(object, "Arp " + std::to_string(*number));
        objects.push_back(std::move(object));
    }
    return objects;
}

std::vector<SkyObject> read_hickson(std::string_view text) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const auto number = integer(line, 1, 3);
        const auto b1950 = equatorial(line, {5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17});
        if (!number || !b1950) {
            continue;
        }
        SkyObject object = made(SkyObjectKind::galaxy_group, "HCG " + std::to_string(*number),
                                from_besselian(*b1950, 1950.0), real(line, 24, 28));
        object.magnitude = real(line, 29, 33);
        for (const std::size_t at : std::array<std::size_t, 4>{46, 53, 60, 67}) {
            const std::string designation = normalised_designation(bytes(line, at, at + 5));
            // The names of a member galaxy belong to the member.
            if (designation.starts_with("Arp ") || designation.starts_with("VV ")) {
                add_other(object, designation);
            }
        }
        objects.push_back(std::move(object));
    }
    return objects;
}

std::vector<SkyObject> read_ugc(std::string_view text) {
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(text)) {
        const auto number = integer(line, 5, 9);
        const auto b1950 = equatorial(line, {11, 12, 13, 16, 0, 0, 17, 18, 19, 20, 21, 0, 0});
        if (!number || !b1950 || bytes(line, 1, 3) != "UGC") {
            continue;
        }
        double major = real(line, 39, 44);
        double minor = real(line, 45, 49);
        if (!std::isfinite(major)) {
            major = real(line, 70, 75);
            minor = real(line, 76, 80);
        }
        SkyObject object = made(SkyObjectKind::galaxy, "UGC " + std::to_string(*number),
                                from_besselian(*b1950, 1950.0), major, minor);
        object.position_angle = real(line, 50, 52);
        object.magnitude = real(line, 61, 64);
        objects.push_back(std::move(object));
    }
    return objects;
}

std::vector<SkyObject> read_abell(std::span<const std::string> tables) {
    struct Row {
        SkyObject object;
        double z;
        int distance_class;
    };
    std::vector<Row> rows;
    for (const std::string& table : tables) {
        for (const std::string_view line : lines_of(table)) {
            const auto number = integer(line, 1, 4);
            const auto b1950 = equatorial(line, {7, 8, 10, 13, 0, 0, 15, 16, 17, 19, 20, 0, 0});
            if (!number || !b1950) {
                continue;
            }
            const auto distance_class = integer(line, 143, 143);
            rows.push_back({made(SkyObjectKind::galaxy_group, "Abell " + std::to_string(*number),
                                 from_besselian(*b1950, 1950.0), nan),
                            real(line, 134, 138), distance_class ? *distance_class : 0});
        }
    }
    // The median redshift of each distance class, for the clusters without one.
    std::map<int, std::vector<double>> redshifts;
    for (const Row& row : rows) {
        if (std::isfinite(row.z) && row.z > 0.0) {
            redshifts[row.distance_class].push_back(row.z);
        }
    }
    std::map<int, double> median;
    for (auto& [distance_class, values] : redshifts) {
        std::sort(values.begin(), values.end());
        median[distance_class] = values[values.size() / 2];
    }
    std::vector<SkyObject> objects;
    for (Row& row : rows) {
        double z = row.z;
        if (!std::isfinite(z) || z <= 0.0) {
            const auto found = median.find(row.distance_class);
            z = found == median.end() ? nan : found->second;
        }
        if (std::isfinite(z) && z > 0.0) {
            row.object.major = std::min(2.0 * 1.7 / z, 180.0);
            row.object.minor = row.object.major;
        }
        objects.push_back(std::move(row.object));
    }
    return objects;
}

std::vector<SkyObject> read_sepn(std::string_view main, std::string_view diameters) {
    std::unordered_map<std::string, double> size;
    for (const std::string_view line : lines_of(diameters)) {
        const double arcseconds = real(line, 14, 19);
        if (std::isfinite(arcseconds) && arcseconds > 0.0) {
            size[std::string(bytes(line, 1, 10))] = arcseconds / 60.0;
        }
    }
    std::vector<SkyObject> objects;
    for (const std::string_view line : lines_of(main)) {
        const std::string png(bytes(line, 1, 10));
        const auto b1950 = equatorial(line, {13, 14, 16, 17, 19, 23, 24, 25, 26, 28, 29, 31, 34});
        if (png.empty() || !b1950) {
            continue;
        }
        const std::string_view name = bytes(line, 46, 58);
        const std::string designation = name.empty() ? "PN G" + png : normalised_designation(name);
        const auto found = size.find(png);
        SkyObject object =
            made(SkyObjectKind::planetary_nebula, designation, from_besselian(*b1950, 1950.0),
                 found == size.end() ? nan : found->second);
        add_other(object, "PN G" + png);
        const std::string_view idents = bytes(line, 115, 224);
        std::size_t from = 0;
        while (from <= idents.size()) {
            const std::size_t comma = std::min(idents.find(',', from), idents.size());
            const std::string_view ident = strip(idents.substr(from, comma - from));
            // Messier's numbers ("M 57"), not Minkowski's ("M 1-1").
            if (ident.size() > 2 && ident.starts_with("M ") &&
                std::all_of(ident.begin() + 2, ident.end(),
                            [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
                add_other(object, std::string(ident));
            }
            from = comma + 1;
        }
        objects.push_back(std::move(object));
    }
    return objects;
}

enum class Family { bright_nebula, dark_nebula, galaxy, group, planetary, other };

Family family_of(SkyObjectKind kind) {
    switch (kind) {
    case SkyObjectKind::emission_nebula:
    case SkyObjectKind::cluster_nebula:
    case SkyObjectKind::nebula:
    case SkyObjectKind::reflection_nebula:
    case SkyObjectKind::supernova_remnant:
        return Family::bright_nebula;
    case SkyObjectKind::dark_nebula:
        return Family::dark_nebula;
    case SkyObjectKind::galaxy:
        return Family::galaxy;
    case SkyObjectKind::galaxy_group:
        return Family::group;
    case SkyObjectKind::planetary_nebula:
        return Family::planetary;
    case SkyObjectKind::open_cluster:
    case SkyObjectKind::globular_cluster:
    case SkyObjectKind::star:
    case SkyObjectKind::other:
        return Family::other;
    }
    return Family::other;
}

double size_of(const SkyObject& object) {
    return std::isfinite(object.major) && object.major > 0.0 ? object.major : nan;
}

bool sizes_agree(const SkyObject& a, const SkyObject& b, double factor) {
    const double sa = size_of(a);
    const double sb = size_of(b);
    if (!std::isfinite(sa) || !std::isfinite(sb)) {
        return true;
    }
    return std::max(sa, sb) < factor * std::min(sa, sb);
}

void take_what_is_missing(SkyObject& object, const SkyObject& from) {
    if (!std::isfinite(object.major) && std::isfinite(from.major)) {
        object.major = from.major;
        object.minor = from.minor;
        if (!std::isfinite(object.position_angle)) {
            object.position_angle = from.position_angle;
        }
    }
    if (!std::isfinite(object.magnitude)) {
        object.magnitude = from.magnitude;
    }
    add_other(object, from.designation);
    for (const std::string& other : from.other_designations) {
        add_other(object, other);
    }
}

std::array<double, 3> unit(const SkyPosition& p) {
    const double ra = p.ra * std::numbers::pi / 180.0;
    const double dec = p.dec * std::numbers::pi / 180.0;
    return {std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec)};
}

} // namespace

std::string normalised_designation(std::string_view text) {
    text = strip(text);
    std::string upper;
    for (const char c : text) {
        upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    const auto number_after = [&](std::size_t at) {
        std::string_view rest = strip(text.substr(at));
        while (rest.size() > 1 && rest.front() == '0' &&
               std::isdigit(static_cast<unsigned char>(rest[1])) != 0) {
            rest.remove_prefix(1);
        }
        return std::string(rest);
    };
    const auto digit_at = [&](std::size_t at) {
        // The number may follow after spaces.
        while (at < text.size() && text[at] == ' ') {
            ++at;
        }
        return at < text.size() && std::isdigit(static_cast<unsigned char>(text[at])) != 0;
    };
    if (upper.starts_with("MESSIER") && digit_at(7)) {
        return "M " + number_after(7);
    }
    if (upper.starts_with("SH 2-") || upper.starts_with("SH2-")) {
        return "Sh 2-" + number_after(upper.find('-') + 1);
    }
    if (upper.starts_with("NGC") && digit_at(3)) {
        return "NGC " + number_after(3);
    }
    if (upper.starts_with("IC") && digit_at(2)) {
        return "IC " + number_after(2);
    }
    if (upper.starts_with("UGC") && digit_at(3)) {
        return "UGC " + number_after(3);
    }
    if (upper.starts_with("ARP") && digit_at(3)) {
        return "Arp " + number_after(3);
    }
    if (upper.starts_with("VV") && digit_at(2)) {
        return "VV " + number_after(2);
    }
    if (upper.starts_with("HCG") && digit_at(3)) {
        return "HCG " + number_after(3);
    }
    if (upper.starts_with("LBN") && digit_at(3)) {
        return "LBN " + number_after(3);
    }
    if (upper.size() > 1 &&
        (upper.front() == 'N' || upper.front() == 'U' || upper.front() == 'I') &&
        std::isdigit(static_cast<unsigned char>(upper[1])) != 0) {
        const char* prefix = upper.front() == 'N' ? "NGC " : upper.front() == 'U' ? "UGC " : "IC ";
        return prefix + number_after(1);
    }
    return std::string(text);
}

std::map<int, SkyPosition> bright_stars_by_hd(std::string_view bright_stars) {
    std::map<int, SkyPosition> stars;
    for (const std::string_view line : lines_of(bright_stars)) {
        const auto hd = integer(line, 26, 31);
        const auto j2000 = equatorial(line, {76, 77, 78, 79, 80, 83, 84, 85, 86, 87, 88, 89, 90});
        if (hd && j2000) {
            stars[*hd] = *j2000;
        }
    }
    return stars;
}

double set_precision(std::string_view identifier) {
    // How far the positions may be off, in arcminutes: half the last digit of the position the
    // table gives, at least half an arcminute; van den Bergh's galactic positions to 0.1 degree.
    if (identifier == "vdb") {
        return 4.0;
    }
    if (identifier == "lbn" || identifier == "ldn" || identifier == "barnard" ||
        identifier == "ugc" || identifier == "abell") {
        return 1.0;
    }
    return 0.5;
}

std::string_view set_designation_prefix(std::string_view identifier) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 10> prefixes{{
        {"sharpless", "Sh 2-"},
        {"vdb", "vdB "},
        {"barnard", "B "},
        {"lbn", "LBN "},
        {"ldn", "LDN "},
        {"sepn", "PN G"},
        {"arp", "Arp "},
        {"hickson", "HCG "},
        {"ugc", "UGC "},
        {"abell", "Abell "},
    }};
    for (const auto& [set, prefix] : prefixes) {
        if (set == identifier) {
            return prefix;
        }
    }
    return {};
}

std::vector<SkyObject> read_catalogue_set(std::string_view identifier,
                                          std::span<const std::string> texts,
                                          const std::map<int, SkyPosition>& stars_by_hd) {
    const ObjectCatalogueSet* set = find_object_catalogue_set(identifier);
    if (set == nullptr || !set->objects || texts.size() != set->files.size()) {
        throw CatalogueError("There is no catalogue of objects \"" + std::string(identifier) +
                             "\" with these files.");
    }
    std::vector<SkyObject> objects;
    if (identifier == "sharpless") {
        objects = read_sharpless(texts[1]);
    } else if (identifier == "vdb") {
        objects = read_vdb(texts[1], stars_by_hd);
    } else if (identifier == "barnard") {
        objects = read_barnard(texts[1]);
    } else if (identifier == "lbn") {
        objects = read_lbn(texts[1]);
    } else if (identifier == "ldn") {
        objects = read_ldn(texts[1]);
    } else if (identifier == "sepn") {
        objects = read_sepn(texts[1], texts[2]);
    } else if (identifier == "arp") {
        objects = read_arp(texts[1]);
    } else if (identifier == "hickson") {
        objects = read_hickson(texts[1]);
    } else if (identifier == "ugc") {
        objects = read_ugc(texts[1]);
    } else if (identifier == "abell") {
        objects = read_abell(texts.subspan(1));
    }
    if (objects.empty()) {
        throw CatalogueError("The table of " + set->title + " holds no rows of its layout.");
    }
    return objects;
}

void cross_identify(std::vector<SkyObject>& objects, std::vector<SkyObject> additions,
                    double precision) {
    std::unordered_map<std::string, std::size_t> by_designation;
    const auto index = [&](std::size_t i) {
        by_designation.emplace(objects[i].designation, i);
        for (const std::string& other : objects[i].other_designations) {
            // A group's number names each of its galaxies; it is no identity.
            if (!other.starts_with("Arp ")) {
                by_designation.emplace(other, i);
            }
        }
    };
    // Deep-sky objects by a coarse cell of the sky (a degree of declination, a degree of right
    // ascension at the equator), for the search by position.
    std::unordered_map<long long, std::vector<std::size_t>> cells;
    const auto cell_of = [](const SkyPosition& p, int dx, int dy) {
        const long long row = static_cast<long long>(std::floor(p.dec + 90.0)) + dy;
        const double width = 1.0 / std::max(std::cos(p.dec * std::numbers::pi / 180.0), 0.01);
        const long long columns = static_cast<long long>(std::ceil(360.0 / width));
        long long column = static_cast<long long>(std::floor(p.ra / width)) + dx;
        column = ((column % columns) + columns) % columns;
        return row * 100000 + column;
    };
    const auto place = [&](std::size_t i) {
        if (objects[i].kind != SkyObjectKind::star) {
            cells[cell_of(objects[i].position, 0, 0)].push_back(i);
        }
    };
    for (std::size_t i = 0; i < objects.size(); ++i) {
        index(i);
        place(i);
    }
    // The stars stay last.
    std::vector<SkyObject> added;
    for (SkyObject& addition : additions) {
        std::optional<std::size_t> match;
        std::vector<std::string> names{addition.designation};
        for (const std::string& other : addition.other_designations) {
            if (!other.starts_with("Arp ")) {
                names.push_back(other);
            }
        }
        for (const std::string& name : names) {
            const auto found = by_designation.find(name);
            if (found != by_designation.end() && found->second < objects.size() &&
                sizes_agree(objects[found->second], addition, 3.0)) {
                match = found->second;
                break;
            }
        }
        if (!match) {
            const Family family = family_of(addition.kind);
            const auto u = unit(addition.position);
            double best = std::numeric_limits<double>::infinity();
            for (int dy = -1; dy <= 1 && family != Family::other; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const auto found = cells.find(cell_of(addition.position, dx, dy));
                    if (found == cells.end()) {
                        continue;
                    }
                    for (const std::size_t i : found->second) {
                        const SkyObject& object = objects[i];
                        if (family_of(object.kind) != family ||
                            !sizes_agree(object, addition, 2.5)) {
                            continue;
                        }
                        const auto v = unit(object.position);
                        const double cosine =
                            std::clamp(u[0] * v[0] + u[1] * v[1] + u[2] * v[2], -1.0, 1.0);
                        const double separation =
                            std::acos(cosine) * 180.0 / std::numbers::pi * 60.0; // arcminutes
                        const double smaller = std::fmin(size_of(object), size_of(addition));
                        const double reach =
                            std::max(precision, std::isfinite(smaller) ? 0.25 * smaller : 0.0);
                        if (separation <= reach && separation < best) {
                            best = separation;
                            match = i;
                        }
                    }
                }
            }
        }
        if (match) {
            take_what_is_missing(objects[*match], addition);
            for (const std::string& name : names) {
                by_designation.emplace(name, *match);
            }
            continue;
        }
        added.push_back(std::move(addition));
    }
    // New objects go before the stars, in the order of the set.
    const auto first_star = std::find_if(objects.begin(), objects.end(), [](const SkyObject& o) {
        return o.kind == SkyObjectKind::star;
    });
    objects.insert(first_star, std::make_move_iterator(added.begin()),
                   std::make_move_iterator(added.end()));
}

} // namespace detail::annotation

} // namespace starbench
