// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of Annotation's optional catalogues and constellations: the conversion of old equinoxes
// and galactic positions to J2000, the reading of each table with invented rows in its layout,
// the cross-identification of objects listed in several catalogues, the list of sets and the
// credit line, the boundaries of the constellations, and in the picture the joint markers, the
// markers that give way, objects left out with their labels, the legend, the borders and the
// names of the constellations.

#include "annotation/catalogue_sets.h"
#include "annotation/constellations.h"
#include "annotation/scene.h"
#include "annotation/sky_frames.h"

#include <starbench/annotation.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace starbench;
using namespace starbench::detail::annotation;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

/// A line of a fixed-width table: each text placed at its first byte (counted from 1, as the
/// ReadMe files count), spaces between.
std::string row(const std::vector<std::pair<std::size_t, std::string>>& fields) {
    std::string line;
    for (const auto& [first, text] : fields) {
        if (line.size() < first - 1 + text.size()) {
            line.resize(first - 1 + text.size(), ' ');
        }
        line.replace(first - 1, text.size(), text);
    }
    return line;
}

/// The texts of a set's files: an invented ReadMe, then the tables given, then empty ones.
std::vector<std::string> texts_of(const std::string& identifier,
                                  const std::vector<std::string>& tables) {
    const ObjectCatalogueSet* set = find_object_catalogue_set(identifier);
    REQUIRE(set != nullptr);
    std::vector<std::string> texts(set->files.size());
    texts[0] = "invented ReadMe\n";
    for (std::size_t i = 0; i < tables.size(); ++i) {
        texts[i + 1] = tables[i];
    }
    return texts;
}

double separation(const SkyPosition& a, const SkyPosition& b) { return angular_distance(a, b); }

SkyObject find(const std::vector<SkyObject>& objects, const std::string& designation) {
    const auto found = std::find_if(objects.begin(), objects.end(), [&](const SkyObject& o) {
        return o.designation == designation;
    });
    REQUIRE(found != objects.end());
    return *found;
}

bool has_other(const SkyObject& object, const std::string& designation) {
    return std::find(object.other_designations.begin(), object.other_designations.end(),
                     designation) != object.other_designations.end();
}

SkyObject object(SkyObjectKind kind, const std::string& designation, double ra, double dec,
                 double major = std::numeric_limits<double>::quiet_NaN()) {
    SkyObject o;
    o.kind = kind;
    o.designation = designation;
    o.position = {ra, dec};
    o.major = major;
    o.minor = major;
    o.magnitude = 11.0;
    return o;
}

Image sky(std::size_t width, std::size_t height) {
    Image image(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::fill(image.plane(c).begin(), image.plane(c).end(), 0.08F);
    }
    return image;
}

// --- Old equinoxes and galactic positions -------------------------------------------------------

TEST_CASE("positions of B1950, B1875 and galactic positions come to J2000", "[annotation]") {
    // Andromeda's galaxy at B1950 (00h40m00s, +40°59'43") is at (00h42m44.3s, +41°16'09")
    // at J2000; the E-terms of FK4, under an arcsecond, are left out.
    const SkyPosition m31 = from_besselian({10.0, 40.0 + 59.0 / 60.0 + 43.0 / 3600.0}, 1950.0);
    CHECK(separation(m31, {10.68458, 41.26917}) < 3.0 / 3600.0);
    // Back again.
    const SkyPosition back = to_besselian(m31, 1950.0);
    CHECK(back.ra == Approx(10.0).margin(1e-7));
    CHECK(back.dec == Approx(40.0 + 59.0 / 60.0 + 43.0 / 3600.0).margin(1e-7));
    // Precession over 125 years moves Polaris's neighbourhood by much more than near the
    // equator, and the way back is exact.
    const SkyPosition near_pole{37.95, 89.26};
    const SkyPosition old = to_besselian(near_pole, 1875.0);
    CHECK(separation(old, near_pole) > 0.5);
    CHECK(separation(from_besselian(old, 1875.0), near_pole) < 1e-8);
    // The centre of the Galaxy and its north pole.
    CHECK(separation(from_galactic(0.0, 0.0), {266.40499, -28.93617}) < 2.0 / 3600.0);
    CHECK(separation(from_galactic(0.0, 90.0), {192.85948, 27.12825}) < 2.0 / 3600.0);
    CHECK(besselian_epoch_date(1950.0) == Approx(2433282.4235).margin(1e-3));
}

// --- The tables
// -----------------------------------------------------------------------------------

TEST_CASE("each table of the optional sets is read in its layout", "[annotation]") {
    // Sharpless 281, the Orion Nebula, at B1950 with deci-seconds of right ascension.
    const std::string sharpless = row({{1, " 281"},
                                       {35, "05"},
                                       {37, "32"},
                                       {39, "490"},
                                       {42, "-"},
                                       {43, "05"},
                                       {45, "25"},
                                       {47, "00"},
                                       {49, " 120"}}) +
                                  "\n";
    auto objects = read_catalogue_set("sharpless", texts_of("sharpless", {sharpless}));
    REQUIRE(objects.size() == 1);
    CHECK(objects[0].designation == "Sh 2-281");
    CHECK(objects[0].kind == SkyObjectKind::emission_nebula);
    CHECK(objects[0].major == Approx(120.0));
    CHECK(separation(objects[0].position, {83.8185, -5.3852}) < 3.0 / 3600.0);

    // Lynds's bright nebula at galactic (209.0, -19.4), with its NGC number and Sharpless's.
    const std::string lbn = row({{2, " 974"},
                                 {7, "209.01"},
                                 {14, "-19.38"},
                                 {36, "  90"},
                                 {41, " 60"},
                                 {61, "NGC1976"}}) +
                            "\n" +
                            row({{2, " 977"}, {7, "206.54"}, {14, "-16.35"}, {61, "S 279"}}) + "\n";
    objects = read_catalogue_set("lbn", texts_of("lbn", {lbn}));
    REQUIRE(objects.size() == 2);
    CHECK(objects[0].designation == "LBN 974");
    CHECK(objects[0].kind == SkyObjectKind::nebula);
    CHECK(has_other(objects[0], "NGC 1976"));
    CHECK(objects[0].major == Approx(90.0));
    CHECK(objects[0].minor == Approx(60.0));
    CHECK(separation(objects[0].position, {83.82, -5.39}) < 0.05);
    CHECK(has_other(objects[1], "Sh 2-279"));

    // A dark cloud of Lynds with an area of π square degrees: two degrees across; one Barnard
    // number makes it that object, two do not.
    const std::string ldn =
        row({{1, "1630"}, {23, "  0.00"}, {30, "  0.00"}, {37, "3.14159"}, {61, "  33"}}) + "\n" +
        row({{1, "1631"},
             {23, " 10.00"},
             {30, "  1.00"},
             {37, "0.01"},
             {61, "  34"},
             {65, "  35"}}) +
        "\n";
    objects = read_catalogue_set("ldn", texts_of("ldn", {ldn}));
    REQUIRE(objects.size() == 2);
    CHECK(objects[0].designation == "LDN 1630");
    CHECK(objects[0].kind == SkyObjectKind::dark_nebula);
    CHECK(objects[0].major == Approx(120.0).epsilon(1e-4));
    CHECK(separation(objects[0].position, {266.40499, -28.93617}) < 2.0 / 3600.0);
    CHECK(objects[0].other_designations == std::vector<std::string>{"B 33"});
    CHECK(objects[1].other_designations.empty());

    // Barnard's dark nebula at B1875.
    const std::string barnard = row({{2, "  33"},
                                     {6, " 5"},
                                     {9, "33"},
                                     {12, "29"},
                                     {15, "-"},
                                     {16, " 2"},
                                     {19, "32"},
                                     {40, "    4"}}) +
                                "\n";
    objects = read_catalogue_set("barnard", texts_of("barnard", {barnard}));
    REQUIRE(objects.size() == 1);
    CHECK(objects[0].designation == "B 33");
    const SkyPosition b1875{(5.0 + 33.0 / 60.0 + 29.0 / 3600.0) * 15.0, -(2.0 + 32.0 / 60.0)};
    CHECK(separation(objects[0].position, from_besselian(b1875, 1875.0)) < 1e-9);
    CHECK(separation(objects[0].position, b1875) > 1.0); // 125 years of precession

    // Van den Bergh's nebula at the star that lights it, from the Bright Star Catalogue.
    const std::string bright_stars = row({{26, " 37202"},
                                          {76, "05"},
                                          {78, "37"},
                                          {80, "38.7"},
                                          {84, "+"},
                                          {85, "21"},
                                          {87, "08"},
                                          {89, "33"}}) +
                                     "\n";
    const std::string vdb = row({{2, " 51"},
                                 {17, " 37202"},
                                 {25, "185.7"},
                                 {30, " -5.6"},
                                 {71, "  3.0"},
                                 {77, "  5.0"}}) +
                            "\n" + row({{2, " 52"}, {25, "  0.0"}, {30, "  0.0"}, {71, "  1.0"}}) +
                            "\n" + row({{2, " 53"}, {25, "  9.0"}, {30, "  0.0"}, {77, "  2.0"}}) +
                            "\n" + row({{2, " 54"}, {25, " 19.0"}, {30, "  0.0"}}) + "\n";
    objects = read_catalogue_set("vdb", texts_of("vdb", {vdb}), bright_stars_by_hd(bright_stars));
    REQUIRE(objects.size() == 4);
    CHECK(objects[0].designation == "vdB 51");
    CHECK(objects[0].kind == SkyObjectKind::reflection_nebula);
    CHECK(objects[0].major == Approx(10.0));
    CHECK(separation(objects[0].position, {(5.0 + 37.0 / 60.0 + 38.7 / 3600.0) * 15.0,
                                           21.0 + 8.0 / 60.0 + 33.0 / 3600.0}) < 1e-9);
    CHECK(separation(objects[1].position, {266.40499, -28.93617}) < 2.0 / 3600.0);
    // One of the two radii alone gives the size, whichever it is; without both there is none.
    CHECK(objects[1].major == Approx(2.0));
    CHECK(objects[2].major == Approx(4.0));
    CHECK(std::isnan(objects[3].major));

    // Arp's galaxy under its own designation, with Arp's number besides.
    const std::string arp = row({{1, " 77"},
                                 {5, "NGC 1097"},
                                 {21, "9.5"},
                                 {27, "10.5"},
                                 {32, " 6.3"},
                                 {58, "02"},
                                 {61, "46"},
                                 {64, "19.0"},
                                 {69, "-"},
                                 {70, "30"},
                                 {73, "16"},
                                 {76, "30"}}) +
                            "\n";
    objects = read_catalogue_set("arp", texts_of("arp", {arp}));
    REQUIRE(objects.size() == 1);
    CHECK(objects[0].designation == "NGC 1097");
    CHECK(has_other(objects[0], "Arp 77"));
    CHECK(objects[0].magnitude == Approx(9.5));
    CHECK(objects[0].major == Approx(10.5));
    CHECK(objects[0].position.dec == Approx(-(30.0 + 16.0 / 60.0 + 30.0 / 3600.0)));

    // Hickson's group with its Arp and VV numbers, not those of its members' catalogues.
    const std::string hickson = row({{1, " 92"},
                                     {5, "22"},
                                     {7, "33"},
                                     {9, "38"},
                                     {11, "+"},
                                     {12, "33"},
                                     {14, "42"},
                                     {16, "43"},
                                     {24, "  3.2"},
                                     {29, "13.6"},
                                     {46, "ARP319"},
                                     {53, "VV288"},
                                     {60, "UGC123"}}) +
                                "\n";
    objects = read_catalogue_set("hickson", texts_of("hickson", {hickson}));
    REQUIRE(objects.size() == 1);
    CHECK(objects[0].designation == "HCG 92");
    CHECK(objects[0].kind == SkyObjectKind::galaxy_group);
    CHECK(objects[0].other_designations == std::vector<std::string>{"Arp 319", "VV 288"});

    // The Uppsala catalogue, with decimal minutes of right ascension; the red diameters stand
    // in for missing blue ones.
    const std::string ugc =
        row({{1, "UGC"},
             {5, "00454"},
             {11, "00"},
             {13, "40.0"},
             {17, "+"},
             {18, "40"},
             {20, "59"},
             {39, "   8.0"},
             {45, "  4.0"},
             {50, " 35"},
             {61, "12.5"}}) +
        "\n" +
        row({{1, "UGC"},
             {5, "00455"},
             {11, "01"},
             {13, "00.0"},
             {17, "+"},
             {18, "10"},
             {20, "00"},
             {70, "   2.0"},
             {76, "  1.0"}}) +
        "\n" + row({{1, "XYZ"}, {5, "00456"}, {11, "01"}, {13, "00.0"}, {18, "10"}}) + "\n";
    objects = read_catalogue_set("ugc", texts_of("ugc", {ugc}));
    REQUIRE(objects.size() == 2);
    CHECK(objects[0].designation == "UGC 454");
    CHECK(objects[0].major == Approx(8.0));
    CHECK(objects[0].minor == Approx(4.0));
    CHECK(objects[0].position_angle == Approx(35.0));
    CHECK(separation(objects[0].position, from_besselian({10.0, 40.0 + 59.0 / 60.0}, 1950.0)) <
          1e-9);
    CHECK(objects[1].major == Approx(2.0));

    // Abell's clusters, from both tables; a cluster without a redshift takes the median of its
    // distance class.
    const std::string north =
        row({{1, "1656"},
             {7, "12"},
             {10, "57.4"},
             {15, "+"},
             {16, "28"},
             {19, "15"},
             {134, "0.023"},
             {143, "1"}}) +
        "\n" +
        row({{1, "0001"}, {7, "00"}, {10, "00.0"}, {15, "+"}, {16, "10"}, {19, "00"}, {143, "1"}}) +
        "\n";
    const std::string south = row({{1, "3526"},
                                   {7, "12"},
                                   {10, "46.1"},
                                   {15, "-"},
                                   {16, "41"},
                                   {19, "02"},
                                   {134, "0.011"},
                                   {143, "0"}}) +
                              "\n";
    objects = read_catalogue_set("abell", texts_of("abell", {north, south}));
    REQUIRE(objects.size() == 3);
    CHECK(objects[0].designation == "Abell 1656");
    CHECK(objects[0].kind == SkyObjectKind::galaxy_group);
    CHECK(objects[0].major == Approx(2.0 * 1.7 / 0.023));
    CHECK(objects[1].major == Approx(objects[0].major));
    CHECK(objects[2].major == Approx(180.0)); // at most three degrees

    // The Strasbourg-ESO planetary nebulae: the usual designation leads, the PN G number and
    // Messier's number follow, Minkowski's is no Messier number.
    const std::string main = row({{1, "063.1+13.9"},
                                  {13, "18"},
                                  {16, "51"},
                                  {19, "52.20"},
                                  {24, "+"},
                                  {25, "32"},
                                  {28, "58"},
                                  {31, "56.0"},
                                  {46, "NGC 6720"},
                                  {115, "M 57, PK 063+13.1"}}) +
                             "\n" +
                             row({{1, "001.2+02.1"},
                                  {13, "17"},
                                  {16, "38"},
                                  {19, "00.00"},
                                  {24, "-"},
                                  {25, "26"},
                                  {28, "00"},
                                  {31, "00.0"},
                                  {115, "M 1-1"}}) +
                             "\n";
    const std::string diameters = row({{1, "063.1+13.9"}, {14, "  86.0"}}) + "\n";
    objects = read_catalogue_set("sepn", texts_of("sepn", {main, diameters}));
    REQUIRE(objects.size() == 2);
    CHECK(objects[0].designation == "NGC 6720");
    CHECK(objects[0].kind == SkyObjectKind::planetary_nebula);
    CHECK(has_other(objects[0], "PN G063.1+13.9"));
    CHECK(has_other(objects[0], "M 57"));
    CHECK(objects[0].major == Approx(86.0 / 60.0));
    CHECK(objects[1].designation == "PN G001.2+02.1");
    CHECK(objects[1].other_designations == std::vector<std::string>{});

    // A table without a row of its layout is refused.
    CHECK_THROWS_AS(read_catalogue_set("sharpless", texts_of("sharpless", {"nothing\n"})),
                    CatalogueError);
}

TEST_CASE("designations are written one way", "[annotation]") {
    CHECK(normalised_designation("SH 2-155") == "Sh 2-155");
    CHECK(normalised_designation("UGC 00123") == "UGC 123");
    CHECK(normalised_designation("N7320") == "NGC 7320");
    CHECK(normalised_designation("I342") == "IC 342");
    CHECK(normalised_designation("U248") == "UGC 248");
    CHECK(normalised_designation("ARP319") == "Arp 319");
    CHECK(normalised_designation("MESSIER 77") == "M 77");
    CHECK(normalised_designation("HCG 92") == "HCG 92");
    CHECK(normalised_designation("Stephan's Quintet") == "Stephan's Quintet");
}

// --- Cross-identification ---------------------------------------------------------------------

TEST_CASE("an object listed in several catalogues is drawn once", "[annotation]") {
    std::vector<SkyObject> objects{
        object(SkyObjectKind::cluster_nebula, "NGC 1976", 83.82, -5.39, 65.0),
        object(SkyObjectKind::galaxy, "NGC 1097", 41.58, -30.27, 9.0),
        object(SkyObjectKind::star, "HR 1", 83.80, -5.40)};
    objects[0].name = "Orion Nebula";
    objects[0].other_designations = {"M 42"};
    objects[1].other_designations = {"Arp 77"};

    // By a shared designation, though the position differs by the table's rounding.
    SkyObject lbn = object(SkyObjectKind::nebula, "LBN 974", 83.84, -5.40, 90.0);
    lbn.other_designations = {"NGC 1976"};
    // By position within its family and size: the Sharpless region of the same nebula.
    SkyObject sharpless = object(SkyObjectKind::emission_nebula, "Sh 2-281", 83.83, -5.38, 120.0);
    // Near, but a dark cloud: another object.
    SkyObject dark = object(SkyObjectKind::dark_nebula, "LDN 1641", 83.82, -5.39, 60.0);
    // Near and of the family, but ten times larger: another object.
    SkyObject large = object(SkyObjectKind::emission_nebula, "Sh 2-276", 83.9, -5.4, 840.0);
    // A galaxy that shares only an Arp number with another: another galaxy.
    SkyObject member = object(SkyObjectKind::galaxy, "NGC 1097A", 41.66, -30.23, 0.8);
    member.other_designations = {"Arp 77"};
    cross_identify(objects, {lbn, sharpless, dark, large, member}, 0.5);

    REQUIRE(objects.size() == 6);
    const SkyObject orion = find(objects, "NGC 1976");
    CHECK(orion.name == "Orion Nebula");
    CHECK(orion.major == Approx(65.0)); // its own size stays
    CHECK(has_other(orion, "LBN 974"));
    CHECK(has_other(orion, "Sh 2-281"));
    CHECK(has_other(orion, "M 42"));
    (void)find(objects, "LDN 1641");
    (void)find(objects, "Sh 2-276");
    (void)find(objects, "NGC 1097A");
    // New objects come before the stars.
    CHECK(objects.back().kind == SkyObjectKind::star);

    // What the object lacks it takes from the other catalogue.
    std::vector<SkyObject> sizeless{object(SkyObjectKind::galaxy, "NGC 9", 10.0, 10.0)};
    SkyObject ugc = object(SkyObjectKind::galaxy, "UGC 99", 10.001, 10.0, 2.0);
    ugc.position_angle = 40.0;
    ugc.magnitude = 13.5;
    sizeless[0].magnitude = std::numeric_limits<double>::quiet_NaN();
    cross_identify(sizeless, {ugc}, 1.0);
    REQUIRE(sizeless.size() == 1);
    CHECK(sizeless[0].major == Approx(2.0));
    CHECK(sizeless[0].position_angle == Approx(40.0));
    CHECK(sizeless[0].magnitude == Approx(13.5));
    CHECK(has_other(sizeless[0], "UGC 99"));
}

TEST_CASE("a positional match uses a quarter of the one known size", "[annotation]") {
    for (bool missing_first : {false, true}) {
        const SkyObject a = object(SkyObjectKind::nebula, "A", 10.0, 0.0, 60.0);
        const SkyObject b = object(SkyObjectKind::nebula, "B", 10.1, 0.0);
        std::vector<SkyObject> objects{missing_first ? b : a};
        cross_identify(objects, {missing_first ? a : b}, 1.0);
        REQUIRE(objects.size() == 1);
        CHECK(has_other(objects.front(), missing_first ? "A" : "B"));
    }
}

TEST_CASE("a size learned in a match extends the search for a sizeless addition", "[annotation]") {
    std::vector<SkyObject> objects{object(SkyObjectKind::nebula, "A", 10.0, 0.0)};
    const auto near = object(SkyObjectKind::nebula, "B", 10.0, 0.2);
    auto unknown = objects;
    cross_identify(unknown, {near}, 1.0);
    CHECK(unknown.size() == 2);
    cross_identify(objects,
                   {object(SkyObjectKind::nebula, "C", 10.0, 0.0, 60.0), near,
                    object(SkyObjectKind::nebula, "D", 10.0, 0.3)},
                   1.0);
    REQUIRE(objects.size() == 2);
    CHECK(has_other(objects.front(), "B"));
    CHECK(objects.back().designation == "D");
}

TEST_CASE("cross-identification reaches across the full extent of large objects", "[annotation]") {
    // Both centres are within 1.5 degrees. The nearer one lies two degree rows away.
    std::vector<SkyObject> objects{object(SkyObjectKind::nebula, "A", 10.0, 0.9, 360.0),
                                   object(SkyObjectKind::nebula, "B", 10.0, 3.5, 360.0)};
    cross_identify(objects, {object(SkyObjectKind::nebula, "C", 10.0, 2.1, 360.0)}, 1.0);
    REQUIRE(objects.size() == 2);
    CHECK(has_other(objects[0], "C"));
}

// --- The sets
// -------------------------------------------------------------------------------------

TEST_CASE("the sets are named in a list, kept in the object list, and credited", "[annotation]") {
    CHECK(object_catalogue_set_list("").empty());
    CHECK(object_catalogue_set_list("ldn, sharpless") ==
          std::vector<std::string>{"sharpless", "ldn"});
    CHECK(object_catalogue_set_list(" Sharpless ,sharpless") ==
          std::vector<std::string>{"sharpless"});
    CHECK_THROWS_AS(object_catalogue_set_list("sharpless, pgc"), CatalogueError);
    CHECK_THROWS_AS(object_catalogue_set_list(std::string(constellation_set_identifier)),
                    CatalogueError);

    for (const ObjectCatalogueSet& set : object_catalogue_sets()) {
        CAPTURE(set.identifier);
        REQUIRE_FALSE(set.files.empty());
        CHECK(set.files[0].name.ends_with(".ReadMe"));
        for (const ObjectCatalogueFile& file : set.files) {
            CHECK(file.url.starts_with("https://"));
            CHECK(file.sha256.size() == 64);
            CHECK(file.bytes > 0);
            CHECK_FALSE(file.licence.empty());
        }
        CHECK_FALSE(set.credit.empty());
        // The credit names a set where an object of the picture carries one of its designations.
        CHECK(set_designation_prefix(set.identifier).empty() == !set.objects);
    }
    // The beginnings match the designations the readers give (as in the test of the layouts).
    const std::vector<std::pair<std::string, std::string>> designations{
        {"sharpless", "Sh 2-281"}, {"vdb", "vdB 51"},     {"barnard", "B 33"},
        {"lbn", "LBN 974"},        {"ldn", "LDN 1630"},   {"sepn", "PN G063.1+13.9"},
        {"arp", "Arp 77"},         {"hickson", "HCG 92"}, {"ugc", "UGC 123"},
        {"abell", "Abell 1656"}};
    for (const auto& [set, designation] : designations) {
        CHECK(designation.starts_with(set_designation_prefix(set)));
    }

    const std::string list = "# catalogues: sharpless, ldn\n" +
                             write_sky_object_list(std::vector{
                                 object(SkyObjectKind::emission_nebula, "Sh 2-1", 1.0, 1.0, 5.0)});
    CHECK(object_list_sets(list) == std::vector<std::string>{"sharpless", "ldn"});
    CHECK(read_sky_object_list(list).size() == 1);
    CHECK(object_list_sets(write_sky_object_list(std::vector<SkyObject>{})).empty());

    const std::vector<std::string> sets{"sharpless", "constellations"};
    const std::string credit = object_catalogue_credit(sets);
    CHECK_THAT(credit, ContainsSubstring("OpenNGC"));
    CHECK_THAT(credit, ContainsSubstring("Sharpless 1959"));
    CHECK_THAT(credit, ContainsSubstring("Delporte"));
    CHECK_THAT(object_catalogue_credit(), !ContainsSubstring("Sharpless"));
}

// --- Constellations -----------------------------------------------------------------------------

/// Two invented constellations side by side at the equinox of B1875: "ORI" from 5h to 6h and
/// "MON" from 6h to 7h, both from -10° to +10°.
std::string invented_boundaries() {
    std::string text;
    const auto corner = [&](double hours, double degrees, const char* abbreviation) {
        char line[64];
        (void)std::snprintf(line, sizeof line, "%8.5f %+09.5f %-4s O\n", hours, degrees,
                            abbreviation);
        text += line;
    };
    corner(5.0, -10.0, "ORI");
    corner(5.0, 10.0, "ORI");
    corner(6.0, 10.0, "ORI");
    corner(6.0, -10.0, "ORI");
    corner(6.0, -10.0, "MON");
    corner(6.0, 10.0, "MON");
    corner(7.0, 10.0, "MON");
    corner(7.0, -10.0, "MON");
    return text;
}

TEST_CASE("the boundaries of the constellations are read, kept and followed", "[annotation]") {
    const auto outlines = read_constellation_boundaries(invented_boundaries());
    REQUIRE(outlines.size() == 2);
    CHECK(outlines[0].abbreviation == "ORI");
    REQUIRE(outlines[0].corners.size() == 4);
    CHECK(outlines[0].corners[2].ra == Approx(90.0));
    CHECK(constellation_name("ORI") == "Orion");
    CHECK(constellation_name("BOO") == "Boötes");
    CHECK(constellation_name("SER2") == "Serpens");

    // The parameter's text gives the same outlines back.
    const std::string list = write_constellation_list(outlines);
    CHECK(read_constellation_list(list) == outlines);
    CHECK(read_constellation_list("").empty());
    CHECK_THROWS_AS(read_constellation_list("ORI 5 10, 6"), std::invalid_argument);

    // Which outline holds a position given at J2000.
    const SkyPosition in_orion = from_besselian({82.5, 0.0}, 1875.0);
    CHECK(outline_contains(outlines[0], in_orion));
    CHECK_FALSE(outline_contains(outlines[1], in_orion));
    CHECK_FALSE(outline_contains(outlines[0], from_besselian({82.5, 12.0}, 1875.0)));

    // Seven edges, the shared one once; the parallels follow the sky at B1875.
    const auto edges = border_edges(outlines, 0.5);
    CHECK(edges.size() == 7);
    for (const auto& edge : edges) {
        const SkyPosition first = to_besselian(edge.front(), 1875.0);
        const SkyPosition middle = to_besselian(edge[edge.size() / 2], 1875.0);
        if (std::abs(first.dec - to_besselian(edge.back(), 1875.0).dec) < 1e-6) {
            CHECK(middle.dec == Approx(first.dec).margin(1e-6));
        }
    }
    // Near a field: both for a field on their shared border, one for a field inside Orion.
    CHECK(outlines_near(outlines, from_besselian({90.0, 0.0}, 1875.0), 1.0).size() == 2);
    CHECK(outlines_near(outlines, in_orion, 1.0).size() == 1);
}

// --- The picture ------------------------------------------------------------------------------

Outcome::Marker marker_of(const Outcome& outcome, const std::string& designation) {
    for (const auto& marker : outcome.markers) {
        if (marker.designation == designation) {
            return marker;
        }
    }
    FAIL("no marker of " << designation);
    return {};
}

TEST_CASE("overlapping markers of one size join, a larger marker gives way to a smaller one",
          "[annotation]") {
    const SkyPosition centre{83.85, -4.85};
    const auto solution = WorldCoordinates::from_pointing(centre, 1200, 900, 6.0, 0.0, false);
    // Two nebulae of about one size overlapping by half: one marker, one label.
    std::vector<SkyObject> objects{
        object(SkyObjectKind::emission_nebula, "NGC 1977", centre.ra, centre.dec, 20.0),
        object(SkyObjectKind::reflection_nebula, "NGC 1975", centre.ra + 0.12, centre.dec, 16.0),
        // A large nebula holding a small one: two markers, and the large one's lines stop short
        // of the small one's.
        object(SkyObjectKind::emission_nebula, "NGC 2000", centre.ra - 0.7, centre.dec - 0.4, 40.0),
        object(SkyObjectKind::emission_nebula, "NGC 2001", centre.ra - 0.7 + 0.2,
               centre.dec - 0.4 + 0.25, 5.0)};
    objects[0].name = "Running Man Nebula";
    Settings settings;
    settings.caption = CaptionPlace::off;
    Image image = sky(1200, 900);
    const Outcome outcome = draw(image, solution, objects, settings);

    const auto joint = marker_of(outcome, "NGC 1977");
    CHECK(joint.joined == std::vector<std::string>{"NGC 1975"});
    for (const auto& marker : outcome.markers) {
        CHECK(marker.designation != "NGC 1975");
    }
    CHECK(outcome.marked == 4);
    std::set<std::string> labelled;
    for (const auto& label : outcome.labels) {
        labelled.insert(label.designation);
    }
    CHECK(labelled == std::set<std::string>{"NGC 1977", "NGC 2000", "NGC 2001"});

    const auto large = marker_of(outcome, "NGC 2000");
    const auto small = marker_of(outcome, "NGC 2001");
    double left = 1e9;
    double top = 1e9;
    double right = -1e9;
    double bottom = -1e9;
    for (const auto& line : small.lines) {
        for (const detail::annotation::Point& p : line) {
            left = std::min(left, p.x);
            right = std::max(right, p.x);
            top = std::min(top, p.y);
            bottom = std::max(bottom, p.y);
        }
    }
    REQUIRE(right > left);
    for (const auto& line : large.lines) {
        for (const detail::annotation::Point& p : line) {
            CHECK_FALSE((p.x > left && p.x < right && p.y > top && p.y < bottom));
        }
    }
}

TEST_CASE("an object whose label finds no place is left out with its marker", "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 500, 300, 2.0, 0.0, false);
    // Many galaxies in a small picture: some labels find no place.
    std::vector<SkyObject> objects;
    for (int i = 0; i < 60; ++i) {
        const double dx = ((i * 37) % 13 - 6) * 0.012;
        const double dy = ((i * 53) % 9 - 4) * 0.012;
        objects.push_back(object(SkyObjectKind::galaxy, "NGC " + std::to_string(100 + i),
                                 centre.ra + dx, centre.dec + dy, 0.4));
    }
    Settings settings;
    settings.density = Density::many;
    Image image = sky(500, 300);
    const Outcome outcome = draw(image, solution, objects, settings);
    REQUIRE_FALSE(outcome.dropped.empty());
    std::set<std::string> labelled;
    for (const auto& label : outcome.labels) {
        labelled.insert(label.designation);
    }
    CHECK(outcome.markers.size() == labelled.size());
    for (const auto& marker : outcome.markers) {
        CHECK(labelled.count(marker.designation) == 1);
    }
    for (const std::string& dropped : outcome.dropped) {
        CHECK(labelled.count(dropped) == 0);
    }
    CHECK(outcome.marked == outcome.labelled);
}

TEST_CASE("the legend gains two kinds when a joint label does not fit", "[annotation]") {
    Image image = sky(240, 500);
    const auto solution = WorldCoordinates::from_pointing({10.0, 0.0}, 240, 500, 6.0, 0.0, false);
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::reflection_nebula, "A 12345678901234567890", 10.0, -0.025, 6.0),
        object(SkyObjectKind::emission_nebula, "B 12345678901234567890", 10.0, 0.025, 6.0)};
    Settings settings;
    settings.caption = CaptionPlace::off;
    settings.grid = false;
    settings.legend = true;
    const Outcome outcome = draw(image, solution, objects, settings);
    CHECK(outcome.markers.size() == 2);
    CHECK(outcome.legend.size() == 2);

    // The caption reserved no rows for the single kind before the joint marker split.
    image = sky(240, 500);
    settings.caption = CaptionPlace::band;
    const Outcome captioned = draw(image, solution, objects, settings);
    CHECK(captioned.markers.size() == 2);
    CHECK(captioned.legend.empty());
}

TEST_CASE("a joint nebula marker takes one row in the caption legend", "[annotation]") {
    Image image = sky(1200, 800);
    const auto solution = WorldCoordinates::from_pointing({10.0, 0.0}, 1200, 800, 6.0, 0.0, false);
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::reflection_nebula, "A", 10.0, -0.025, 6.0),
        object(SkyObjectKind::emission_nebula, "B", 10.0, 0.025, 6.0),
        object(SkyObjectKind::galaxy, "C", 10.4, 0.0, 3.0)};
    Settings settings;
    settings.grid = false;
    settings.legend = true;
    settings.caption_centre = settings.caption_field = settings.caption_orientation = false;
    settings.credit_line = false;
    const Outcome outcome = draw(image, solution, objects, settings);
    REQUIRE(outcome.markers.size() == 2);
    REQUIRE(outcome.legend.size() == 2);
    // Two rows of 1.15 em and 0.45 em of padding on either side.
    CHECK(outcome.caption_box[3] - outcome.caption_box[1] == Approx(3.2 * outcome.em));
}

TEST_CASE("the legend shows only what the picture shows, and only more than one kind",
          "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1200, 800, 4.0, 0.0, false);
    const std::vector<SkyObject> galaxies{
        object(SkyObjectKind::galaxy, "NGC 1", centre.ra + 0.1, centre.dec, 3.0),
        object(SkyObjectKind::galaxy, "NGC 2", centre.ra - 0.1, centre.dec + 0.1, 3.0),
        // Outside the picture: no entry for open clusters.
        object(SkyObjectKind::open_cluster, "NGC 3", centre.ra + 5.0, centre.dec, 3.0)};
    Settings settings;
    Image image = sky(1200, 800);
    CHECK(draw(image, solution, galaxies, settings).legend.empty()); // off by default
    settings.legend = true;
    image = sky(1200, 800);
    CHECK(draw(image, solution, galaxies, settings).legend.empty()); // one kind
    std::vector<SkyObject> two = galaxies;
    two.push_back(
        object(SkyObjectKind::globular_cluster, "NGC 4", centre.ra, centre.dec - 0.1, 2.0));
    image = sky(1200, 800);
    const Outcome outcome = draw(image, solution, two, settings);
    CHECK(outcome.legend.size() == 2);
    CHECK(std::find(outcome.legend.begin(), outcome.legend.end(), "Galaxy") !=
          outcome.legend.end());
}

TEST_CASE("borders and names of the constellations, off unless chosen", "[annotation]") {
    const auto outlines = read_constellation_boundaries(invented_boundaries());
    // A field on the border of the two, wider than the border's precession shift.
    const SkyPosition border = from_besselian({90.0, 0.0}, 1875.0);
    const auto solution = WorldCoordinates::from_pointing(border, 1200, 800, 12.0, 0.0, false);
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 1", border.ra + 0.4, border.dec, 3.0)};
    Settings settings;
    settings.constellations = outlines;
    Image image = sky(1200, 800);
    Outcome outcome = draw(image, solution, objects, settings);
    CHECK_FALSE(outcome.borders);
    CHECK(outcome.constellations.empty());

    settings.constellation_borders = true;
    settings.constellation_names = true;
    settings.legend = true;
    image = sky(1200, 800);
    outcome = draw(image, solution, objects, settings);
    CHECK(outcome.borders);
    CHECK(std::set<std::string>(outcome.constellations.begin(), outcome.constellations.end()) ==
          std::set<std::string>{"Orion", "Monoceros"});
    // A galaxy and the border: two entries.
    CHECK(outcome.legend == std::vector<std::string>{"Galaxy", "Constellation border"});
    // The names cover no label.
    REQUIRE(outcome.labels.size() == 1);

    // Inside one constellation: its name once, no border in the picture.
    const SkyPosition inside = from_besselian({78.0, 0.0}, 1875.0);
    const auto within = WorldCoordinates::from_pointing(inside, 1200, 800, 6.0, 0.0, false);
    image = sky(1200, 800);
    outcome = draw(image, within, {}, settings);
    CHECK_FALSE(outcome.borders);
    CHECK(outcome.constellations == std::vector<std::string>{"Orion"});
}

TEST_CASE("the name of a constellation lies wholly inside it", "[annotation]") {
    // A constellation of 120 by 150 pixels, wide enough for its name. A slit from the north cuts
    // it down to a strip of 6 pixels; the parts beside the slit are too narrow for the name, so
    // it would lie across the slit wherever its corners are inside.
    const ConstellationOutline whole{
        .abbreviation = "ORI",
        .corners = {{77.8, -0.25}, {77.8, 0.25}, {78.2, 0.25}, {78.2, -0.25}}};
    const ConstellationOutline cut{.abbreviation = "ORI",
                                   .corners = {{77.8, -0.25},
                                               {77.8, 0.25},
                                               {77.99, 0.25},
                                               {77.99, -0.23},
                                               {78.01, -0.23},
                                               {78.01, 0.25},
                                               {78.2, 0.25},
                                               {78.2, -0.25}}};
    const SkyPosition middle = from_besselian({78.0, 0.0}, 1875.0);
    const auto solution = WorldCoordinates::from_pointing(middle, 1200, 800, 12.0, 0.0, false);
    Settings settings;
    settings.grid = false;
    settings.constellation_names = true;
    settings.constellations = {whole};
    Image image = sky(1200, 800);
    CHECK(draw(image, solution, {}, settings).constellations == std::vector<std::string>{"Orion"});
    settings.constellations = {cut};
    image = sky(1200, 800);
    CHECK(draw(image, solution, {}, settings).constellations.empty());
}

TEST_CASE("annotate says which objects it left out", "[annotation]") {
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 500, 300, 2.0, 0.0, false);
    Image image = sky(500, 300);
    write_world_coordinates(image.metadata(), solution);
    std::vector<SkyObject> objects;
    for (int i = 0; i < 60; ++i) {
        objects.push_back(object(SkyObjectKind::galaxy, "NGC " + std::to_string(100 + i),
                                 centre.ra + ((i * 37) % 13 - 6) * 0.012,
                                 centre.dec + ((i * 53) % 9 - 4) * 0.012, 0.4));
    }
    ParameterSet parameters = process->default_parameters();
    parameters.set("objects", write_sky_object_list(objects));
    parameters.set("labels", std::string("many"));
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    process->apply(image, parameters, context);
    REQUIRE(messages.size() >= 2);
    CHECK_THAT(messages[1], ContainsSubstring("left out"));

    // A set that is no set, and boundaries with a mistake, are found by the check.
    parameters.set("catalogues", std::string("sharpless, nothing"));
    auto problem = process->check_problem(parameters);
    REQUIRE(problem);
    CHECK_THAT(problem->message, ContainsSubstring("nothing"));
    parameters.set("catalogues", std::string("sharpless"));
    CHECK_FALSE(process->check_problem(parameters));
    parameters.set("constellations", std::string("ORI 5 10"));
    problem = process->check_problem(parameters);
    REQUIRE(problem);
}

} // namespace
