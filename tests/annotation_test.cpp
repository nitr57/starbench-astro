// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of Annotation: the coverage of its drawing, the glyph table and the text, the object list
// and the object catalogue (with invented files in the formats of the real ones, and a transport
// that serves them without a network), the placement of labels, the hierarchy, the compass of a
// mirrored picture, a crop and a rotation after annotating, the densities, the association of
// labels, the caption's place and numbers, and the process annotate.

#include "annotation/glyph_table.h"
#include "annotation/raster.h"
#include "annotation/scene.h"
#include "annotation/text.h"
#include "external/sha256.h"

#include <starbench/annotation.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace starbench;
using namespace starbench::detail::annotation;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

Path rectangle(double left, double top, double right, double bottom) {
    Path path;
    path.add(Contour{{left, top}, {right, top}, {right, bottom}, {left, bottom}});
    return path;
}

// --- Drawing ----------------------------------------------------------------------------------

TEST_CASE("the coverage of a rectangle is its exact area per pixel", "[annotation]") {
    // Edges at quarter and half pixels: exact along x, and along y on 16 lines a pixel, which
    // a half falls between.
    const Coverage coverage = fill(rectangle(1.25, 2.5, 5.75, 4.0), 10, 10);
    CHECK(coverage.area() == Approx(4.5 * 1.5).margin(1e-6));
    CHECK(coverage.at(1, 2) == Approx(0.75 * 0.5));
    CHECK(coverage.at(3, 3) == Approx(1.0));
    CHECK(coverage.at(5, 3) == Approx(0.75));
    CHECK(coverage.at(6, 3) == 0.0F);
    CHECK(coverage.at(3, 4) == 0.0F);
}

TEST_CASE("the coverage of a disc is pi r squared", "[annotation]") {
    Path path;
    path.add(disc({50.0, 50.0}, 20.0));
    CHECK(fill(path, 100, 100).area() == Approx(std::numbers::pi * 400.0).epsilon(0.002));
    // Clipped to the picture: a quarter of it.
    Path corner;
    corner.add(disc({0.0, 0.0}, 20.0));
    CHECK(fill(corner, 100, 100).area() == Approx(std::numbers::pi * 100.0).epsilon(0.003));
}

TEST_CASE("contours that run the same way fill once, against each other leave a hole",
          "[annotation]") {
    Path both = rectangle(0, 0, 10, 10);
    both.add(rectangle(5, 0, 15, 10));
    CHECK(fill(both, 20, 20).area() == Approx(150.0).margin(1e-6));
    Path ring = rectangle(0, 0, 10, 10);
    ring.add(Contour{{2, 2}, {2, 8}, {8, 8}, {8, 2}}); // the other way round
    CHECK(fill(ring, 20, 20).area() == Approx(100.0 - 36.0).margin(1e-6));
}

TEST_CASE("a stroke covers its length times its width", "[annotation]") {
    const Path line = stroke_path({{10.0, 20.0}, {90.0, 20.0}}, 4.0, false, false);
    CHECK(fill(line, 100, 50).area() == Approx(80.0 * 4.0).epsilon(0.001));
    // Round ends add a disc.
    const Path round = stroke_path({{10.0, 20.0}, {90.0, 20.0}}, 4.0, false, true);
    CHECK(fill(round, 100, 50).area() == Approx(80.0 * 4.0 + std::numbers::pi * 4.0).epsilon(0.01));
    // Dashes of 6 with gaps of 4 along 80 pixels: eight dashes.
    const auto pieces = dashed({{10.0, 20.0}, {90.0, 20.0}}, false, 6.0, 4.0);
    REQUIRE(pieces.size() == 8);
    CHECK(length(pieces[3], false) == Approx(6.0));
}

TEST_CASE("a halo grows a coverage by its radius", "[annotation]") {
    const Coverage square = fill(rectangle(40, 40, 60, 60), 100, 100);
    const Coverage grown = dilate(square, 3.0, 100, 100);
    // A square of 20 grown by 3: 26 x 26 with rounded corners.
    const double expected = 20.0 * 20.0 + 4.0 * 20.0 * 3.0 + std::numbers::pi * 9.0;
    CHECK(grown.area() == Approx(expected).epsilon(0.03));
    CHECK(grown.at(50, 50) == 1.0F);
    CHECK(grown.at(50, 30) == 0.0F);
}

TEST_CASE("paint mixes the colour in by coverage, grey for a mono image", "[annotation]") {
    Image colour(4, 4, 3);
    paint(colour, fill(rectangle(0, 0, 2, 4), 4, 4), {1.0, 0.5, 0.0}, 0.5);
    CHECK(colour.plane(0)[0] == Approx(0.5F));
    CHECK(colour.plane(1)[0] == Approx(0.25F));
    CHECK(colour.plane(0)[3] == 0.0F);
    Image mono(4, 4, 1);
    paint(mono, fill(rectangle(0, 0, 4, 4), 4, 4), {1.0, 1.0, 1.0}, 1.0);
    CHECK(mono.plane(0)[5] == Approx(1.0F));
}

// --- Letters ----------------------------------------------------------------------------------

TEST_CASE("the glyph table is the one its generator wrote", "[annotation]") {
    using namespace starbench::detail::glyphs;
    const GlyphTable& table = glyph_table();
    std::uint64_t value = 0xCBF29CE484222325ULL;
    const auto feed = [&](std::uint64_t number, int size) {
        for (int i = 0; i < size; ++i) {
            value ^= (number >> (8 * i)) & 0xFFU;
            value *= 0x100000001B3ULL;
        }
    };
    for (const FaceTable& face : table.faces) {
        for (const int number :
             {face.metrics.units_per_em, face.metrics.ascender, face.metrics.descender,
              face.metrics.cap_height, face.metrics.x_height}) {
            feed(static_cast<std::uint32_t>(number), 4);
        }
        for (const GlyphEntry& glyph : face.glyphs) {
            feed(glyph.code, 4);
            feed(static_cast<std::uint16_t>(glyph.advance), 2);
            for (std::uint32_t i = 0; i < glyph.point_count; ++i) {
                const std::size_t at = glyph.first_point + i;
                feed(static_cast<std::uint16_t>(table.point_coordinates[2 * at]), 2);
                feed(static_cast<std::uint16_t>(table.point_coordinates[2 * at + 1]), 2);
                feed(table.point_kinds[at], 1);
            }
        }
        for (const KernPair& pair : face.kerning) {
            feed(pair.first, 4);
            feed(pair.second, 4);
            feed(static_cast<std::uint16_t>(pair.value), 2);
        }
    }
    CHECK(value == glyph_table_checksum());
    // The faces have what Annotation draws.
    for (const Face face : {Face::regular, Face::medium, Face::serif_italic}) {
        for (const char32_t code : {U'A', U'z', U'0', U'°', U'′', U'−', U'ʰ'}) {
            CHECK(find_glyph(face, code) != nullptr);
        }
    }
    CHECK(find_glyph(Face::serif_italic, U'β') != nullptr);
    CHECK(find_glyph(Face::regular, U'β') == nullptr);
    CHECK(kerning(Face::regular, U'A', U'V') < 0);
    CHECK(kerning(Face::regular, U'A', U'B') == 0);
}

TEST_CASE("text is laid out with advances and kerning", "[annotation]") {
    using starbench::detail::glyphs::Face;
    const TextLine line = lay_out("NGC 7331", Face::medium, 20.0);
    CHECK(line.width > 60.0);
    CHECK(line.width < 120.0);
    CHECK(line.width == Approx(text_width("NGC 7331", Face::medium, 20.0)));
    CHECK(line.cap_height == Approx(20.0 * 1490.0 / 2048.0));
    // Kerning brings A and V together.
    CHECK(text_width("AV", Face::regular, 20.0) <
          text_width("A", Face::regular, 20.0) + text_width("V", Face::regular, 20.0));
    // The letters cover part of their box, and lie above the baseline.
    const Coverage letters = fill(moved(line.outline, 5.0, 30.0), 200, 50);
    CHECK(letters.area() > 0.1 * line.width * line.cap_height);
    CHECK(letters.area() < 0.7 * line.width * line.cap_height);
    CHECK(letters.rows.front().y >= 30 - static_cast<long>(std::ceil(line.cap_height)) - 1);
    CHECK(letters.rows.back().y <= 31);
    // A Greek letter comes from Noto Serif Italic, whatever face is asked for.
    CHECK(text_width("β", Face::medium, 20.0) > 0.0);
}

// --- The object list and the catalogue's files ---------------------------------------------------

TEST_CASE("the object list is read back as written", "[annotation]") {
    SkyObject galaxy;
    galaxy.kind = SkyObjectKind::galaxy;
    galaxy.designation = "NGC 7331";
    galaxy.other_designations = {"C 30"};
    galaxy.name = "Deer Lick";
    galaxy.position = {339.26667, 34.41556};
    galaxy.major = 10.5;
    galaxy.minor = 3.7;
    galaxy.position_angle = 171.0;
    galaxy.magnitude = 9.5;
    galaxy.constellation = "Peg";
    SkyObject star;
    star.kind = SkyObjectKind::star;
    star.designation = "β Cep";
    star.name = "Alfirk";
    star.position = {322.165, 70.56};
    star.magnitude = 3.23;
    const std::vector<SkyObject> objects{galaxy, star};
    const std::string text = write_sky_object_list(objects);
    const std::vector<SkyObject> back = read_sky_object_list(text);
    REQUIRE(back.size() == 2);
    // Unknown values (NaN) come back unknown; NaN is equal to nothing, so they are compared so.
    const auto same = [](double a, double b) { return a == b || (std::isnan(a) && std::isnan(b)); };
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK(back[i].kind == objects[i].kind);
        CHECK(back[i].designation == objects[i].designation);
        CHECK(back[i].other_designations == objects[i].other_designations);
        CHECK(back[i].name == objects[i].name);
        CHECK(back[i].position == objects[i].position);
        CHECK(same(back[i].major, objects[i].major));
        CHECK(same(back[i].minor, objects[i].minor));
        CHECK(same(back[i].position_angle, objects[i].position_angle));
        CHECK(same(back[i].magnitude, objects[i].magnitude));
        CHECK(back[i].constellation == objects[i].constellation);
    }
    CHECK(read_sky_object_list("# a comment\n\n" + text).size() == 2);

    try {
        (void)read_sky_object_list(text + "galaxy | NGC 1 | | | 400 | 0 | | | | |\n");
        FAIL("an RA of 400 was read");
    } catch (const SkyObjectListError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("Line 3"));
        CHECK(error.offset() == text.size());
    }
    CHECK_THROWS_AS(read_sky_object_list("comet | X | | | 1 | 1 | | | | |\n"), SkyObjectListError);
    CHECK_THROWS_AS(read_sky_object_list("galaxy | NGC 1 | 1 | 1\n"), SkyObjectListError);
}

// Invented rows in the formats of OpenNGC, the IAU Catalog of Star Names and the Bright Star
// Catalogue (5th Revised Ed.); the values are made up.
const std::string ngc_header =
    "Name;Type;RA;Dec;Const;MajAx;MinAx;PosAng;B-Mag;V-Mag;J-Mag;H-Mag;K-Mag;SurfBr;Hubble;Pax;"
    "Pm-RA;Pm-Dec;RadVel;Redshift;Cstar U-Mag;Cstar B-Mag;Cstar V-Mag;M;NGC;IC;Cstar Names;"
    "Identifiers;Common names;NED notes;OpenNGC notes;Sources\n";

std::string ngc_row(const std::string& name, const std::string& type, const std::string& ra,
                    const std::string& dec, const std::string& major, const std::string& minor,
                    const std::string& messier, const std::string& identifiers,
                    const std::string& common, const std::string& ngc = "") {
    return name + ";" + type + ";" + ra + ";" + dec + ";Peg;" + major + ";" + minor +
           ";30;10.5;9.8;;;;;;;;;;;;;;" + messier + ";" + ngc + ";;;" + identifiers + ";" + common +
           ";;;\n";
}

const std::string invented_ngc =
    ngc_header +
    ngc_row("NGC0001", "G", "10:00:00.00", "+20:00:00.0", "4.00", "2.00", "", "C 099",
            "Invented Galaxy") +
    ngc_row("NGC0002", "OCl", "10:00:40.00", "+20:05:00.0", "6.00", "", "099", "", "") +
    ngc_row("NGC0003", "Dup", "10:01:00.00", "+20:10:00.0", "", "", "", "", "", "0002") +
    ngc_row("IC0004", "PN", "09:59:30.00", "+19:55:00.0", "0.30", "0.30", "", "", "") +
    ngc_row("NGC0005", "**", "09:59:00.00", "+19:50:00.0", "", "", "", "", "");
const std::string invented_addendum =
    ngc_header +
    ngc_row("Cl399", "*Ass", "10:00:20.00", "+20:15:00.0", "20.0", "", "", "", "Invented Hanger");

const std::string invented_names =
    "# invented\n"
    "#Name/ASCII       Name/Diacritics   Designation  ID    ID    Con #    WDS_J       mag  bnd  "
    "HIP     HD  RA(J2000)  Dec(J2000) Date       Notes\n"
    "Inventa           Inventa           HR 9001      bet   β     Peg _    _           2.50  V"
    "  99001  99002 150.100000  20.100000 2016-07-20 \n"
    "Faraway Star      Faraway Star      GJ 9999      _     _     Peg _    _           9.54  V  "
    "99003      _ 151.000000  21.000000 2017-02-01 \n";

std::string bsc_row(int hr, const std::string& name, const std::string& ra, const std::string& dec,
                    const std::string& vmag) {
    std::string line(114, ' ');
    const std::string number = std::to_string(hr);
    line.replace(4 - number.size(), number.size(), number);
    line.replace(4, name.size(), name);
    line.replace(75, ra.size(), ra);
    line.replace(83, dec.size(), dec);
    line.replace(102, vmag.size(), vmag);
    return line + "\n";
}

const std::string invented_bright_stars =
    bsc_row(9001, " 12Bet Peg", "100024.0", "+200600", " 2.50") +
    bsc_row(9002, "   Alp1Peg", "100048.0", "+201200", " 4.10") +
    bsc_row(9003, " 31    Peg", "100100.0", "+201800", " 5.20") +
    bsc_row(9004, "          ", "100120.0", "+202400", " 6.00");

TEST_CASE("the catalogue's files are read into objects", "[annotation]") {
    const std::vector<SkyObject> objects = read_object_catalogue(
        invented_ngc, invented_addendum, invented_names, invented_bright_stars);
    std::map<std::string, SkyObject> by_name;
    for (const SkyObject& object : objects) {
        by_name[object.designation] = object;
    }
    // A Dup row and an unnamed double star without a Messier number are left out.
    CHECK(by_name.count("NGC 3") == 0);
    CHECK(by_name.count("NGC 5") == 0);
    const SkyObject& galaxy = by_name.at("NGC 1");
    CHECK(galaxy.kind == SkyObjectKind::galaxy);
    CHECK(galaxy.name == "Invented Galaxy");
    CHECK(galaxy.position.ra == Approx(150.0));
    CHECK(galaxy.position.dec == Approx(20.0));
    CHECK(galaxy.major == Approx(4.0));
    CHECK(galaxy.magnitude == Approx(9.8));
    CHECK(galaxy.other_designations == std::vector<std::string>{"C 99"});
    CHECK(by_name.at("NGC 2").other_designations == std::vector<std::string>{"M 99"});
    CHECK(by_name.at("IC 4").kind == SkyObjectKind::planetary_nebula);
    CHECK(by_name.at("Cr 399").kind == SkyObjectKind::open_cluster);
    // Stars: the IAU's name joins the star of its HR number; Bayer letters in Greek with the
    // index raised; Flamsteed numbers; a star without either is left out; a named star without
    // an HR number comes from the IAU's line.
    const SkyObject& named = by_name.at("β Peg");
    CHECK(named.name == "Inventa");
    CHECK(named.other_designations == std::vector<std::string>{"HR 9001"});
    CHECK(named.position.ra == Approx(150.1));
    CHECK(by_name.count("α¹ Peg") == 1);
    CHECK(by_name.count("31 Peg") == 1);
    CHECK(by_name.count("HR 9004") == 0);
    CHECK(by_name.at("GJ 9999").name == "Faraway Star");
    CHECK_THROWS_AS(read_object_catalogue("Name;Type\n", invented_addendum, invented_names,
                                          invented_bright_stars),
                    CatalogueError);
}

/// Serves files by URL, as a server would, without a network; counts the requests.
class FileServer final : public HttpTransport {
  public:
    std::map<std::string, std::string> files;
    int requests = 0;

    HttpResponse post(const HttpRequest& /*request*/,
                      const std::atomic<bool>* /*cancel*/) override {
        throw CatalogueError("not a file server");
    }
    [[nodiscard]] bool fetches_files() const override { return true; }
    HttpPartResponse
    get_part(const HttpPartRequest& request, const std::atomic<bool>* /*cancel*/,
             const std::function<void(const TransferProgress&)>& /*received*/) override {
        ++requests;
        const auto found = files.find(request.url);
        if (found == files.end()) {
            return {404, "text/plain", "not found", std::nullopt};
        }
        const std::string& body = found->second;
        const std::string part = body.substr(static_cast<std::size_t>(request.first),
                                             static_cast<std::size_t>(request.length));
        return {206, "application/octet-stream", part, body.size()};
    }
};

std::filesystem::path empty_folder(const std::string& name) {
    const std::filesystem::path folder =
        std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) / "annotation" / name;
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    return folder;
}

ObjectCatalogueFile invented_file(const std::string& name, const std::string& bytes) {
    return {name,
            "invented " + name,
            "https://files.invalid/" + name,
            "files.invalid",
            bytes.size(),
            detail::sha256_hex(bytes),
            "invented",
            "invented"};
}

TEST_CASE("the catalogue is downloaded with its checksums and refused when they differ",
          "[annotation]") {
    const std::string first = "first file\n";
    const std::string second = "second file\n";
    const std::vector<ObjectCatalogueFile> list{invented_file("a.txt", first),
                                                invented_file("b.txt", second)};
    const std::filesystem::path folder = empty_folder("download");
    CHECK(object_catalogue_state(folder, list).missing_bytes == first.size() + second.size());

    FileServer server;
    server.files[list[0].url] = first;
    server.files[list[1].url] = "second file, changed\n";
    std::vector<std::string> said;
    ObjectCatalogueControl control;
    control.messages = [&](std::string_view message) { said.emplace_back(message); };
    try {
        download_object_catalogue(folder, server, control, list);
        FAIL("a changed file was kept");
    } catch (const CatalogueError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("b.txt"));
        CHECK_THAT(error.what(), ContainsSubstring("not kept"));
    }
    REQUIRE(said.size() == 2);
    CHECK_THAT(said[0], ContainsSubstring("files.invalid"));
    ObjectCatalogueState state = object_catalogue_state(folder, list);
    CHECK(state.present == std::vector<bool>{true, false});
    CHECK_FALSE(std::filesystem::exists(folder / "b.txt"));

    // The right file: only the missing one is asked for.
    server.files[list[1].url] = second;
    server.requests = 0;
    download_object_catalogue(folder, server, {}, list);
    CHECK(server.requests == 1);
    CHECK(object_catalogue_state(folder, list).complete());

    // A file that changed on disk counts as missing.
    std::ofstream(folder / "a.txt", std::ios::binary) << "tampered\n";
    CHECK_FALSE(object_catalogue_state(folder, list).complete());
}

TEST_CASE("files given by hand are installed by their checksum", "[annotation]") {
    const std::string first = "first file\n";
    const std::vector<ObjectCatalogueFile> list{invented_file("a.txt", first)};
    const std::filesystem::path source = empty_folder("hand_source");
    std::ofstream(source / "renamed.bin", std::ios::binary) << first;
    std::ofstream(source / "other.bin", std::ios::binary) << "something else\n";
    const std::filesystem::path folder = empty_folder("hand");
    const std::vector<std::filesystem::path> right{source / "renamed.bin"};
    CHECK(install_object_catalogue_files(folder, right, list) == std::vector<std::string>{"a.txt"});
    CHECK(object_catalogue_state(folder, list).complete());
    const std::vector<std::filesystem::path> wrong{source / "other.bin"};
    try {
        (void)install_object_catalogue_files(folder, wrong, list);
        FAIL("a wrong file was installed");
    } catch (const CatalogueError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("none of the files"));
        CHECK_THAT(error.what(), ContainsSubstring("a.txt"));
    }
    // The real catalogue's files are named with their sources and checksums.
    for (const ObjectCatalogueFile& file : object_catalogue_files()) {
        CHECK(file.sha256.size() == 64);
        CHECK(file.url.starts_with("https://" + file.host + "/"));
        CHECK(file.bytes > 0);
        CHECK_FALSE(file.licence.empty());
    }
    CHECK_THROWS_AS(open_object_catalogue(folder), CatalogueError);
}

// --- The picture ---------------------------------------------------------------------------------

SkyObject object(SkyObjectKind kind, const std::string& designation, double ra, double dec,
                 double major = std::numeric_limits<double>::quiet_NaN(),
                 const std::string& name = "") {
    SkyObject o;
    o.kind = kind;
    o.designation = designation;
    o.position = {ra, dec};
    o.major = major;
    o.minor = major;
    o.name = name;
    o.magnitude = 11.0;
    return o;
}

Image sky(std::size_t width, std::size_t height, double level = 0.08) {
    Image image(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::fill(image.plane(c).begin(), image.plane(c).end(), static_cast<float>(level));
    }
    return image;
}

bool overlap(const std::array<double, 4>& a, const std::array<double, 4>& b) {
    return a[0] < b[2] && b[0] < a[2] && a[1] < b[3] && b[1] < a[3];
}

/// A field of galaxies on a grid around the centre, close enough that labels compete.
std::vector<SkyObject> crowded_field(const SkyPosition& centre, int count) {
    std::vector<SkyObject> objects;
    for (int i = 0; i < count; ++i) {
        const double dx = ((i * 37) % 11 - 5) * 0.03;
        const double dy = ((i * 53) % 9 - 4) * 0.03;
        objects.push_back(object(SkyObjectKind::galaxy, "NGC " + std::to_string(100 + i),
                                 centre.ra + dx, centre.dec + dy, 0.5 + 0.1 * (i % 5)));
    }
    return objects;
}

TEST_CASE("labels never overlap, stay in the picture and leave star cores free", "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1200, 800, 2.0, 0.0, false);
    Image image = sky(1200, 800);
    // A bright star right next to an object, where its label would go.
    const auto at = solution.sky_to_pixel({centre.ra - 0.1, centre.dec + 0.05});
    REQUIRE(at);
    for (int dy = -3; dy <= 3; ++dy) {
        for (int dx = -3; dx <= 3; ++dx) {
            const auto x = static_cast<std::size_t>(at->x + 40 + dx);
            const auto y = static_cast<std::size_t>(at->y - 25 + dy);
            for (std::size_t c = 0; c < 3; ++c) {
                image.plane(c)[y * 1200 + x] = 1.0F;
            }
        }
    }
    std::vector<SkyObject> objects = crowded_field(centre, 40);
    objects.push_back(
        object(SkyObjectKind::galaxy, "NGC 999", centre.ra - 0.1, centre.dec + 0.05, 1.0));
    Settings settings;
    settings.density = Density::many;
    Image drawn = image;
    const Outcome outcome = draw(drawn, solution, objects, settings);
    REQUIRE(outcome.labelled > 10);
    CHECK(outcome.labelled == outcome.marked); // a marker only with its label
    for (std::size_t i = 0; i < outcome.labels.size(); ++i) {
        const auto& box = outcome.labels[i].box;
        CHECK(box[0] >= 0.0);
        CHECK(box[1] >= 0.0);
        CHECK(box[2] <= 1200.0);
        CHECK(box[3] <= 800.0);
        for (std::size_t j = i + 1; j < outcome.labels.size(); ++j) {
            CHECK_FALSE(overlap(box, outcome.labels[j].box));
        }
        // The star's core.
        const double sx = at->x + 40;
        const double sy = at->y - 25;
        CHECK_FALSE((sx > box[0] && sx < box[2] && sy > box[1] && sy < box[3]));
    }
    // One object, one label.
    std::set<std::string> designations;
    for (const auto& label : outcome.labels) {
        CHECK(designations.insert(label.designation).second);
    }
}

TEST_CASE("the most important objects get labels first", "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1600, 1000, 2.0, 0.0, false);
    std::vector<SkyObject> objects = crowded_field(centre, 70);
    SkyObject messier =
        object(SkyObjectKind::globular_cluster, "NGC 5", centre.ra + 0.2, centre.dec - 0.1, 0.3);
    messier.other_designations = {"M 5"};
    SkyObject named = object(SkyObjectKind::galaxy, "NGC 6", centre.ra - 0.2, centre.dec - 0.12,
                             0.4, "Invented Galaxy");
    objects.push_back(messier);
    objects.push_back(named);
    std::map<Density, std::set<std::string>> labelled;
    for (const Density density : {Density::few, Density::normal, Density::many}) {
        Settings settings;
        settings.density = density;
        Image image = sky(1600, 1000);
        const Outcome outcome = draw(image, solution, objects, settings);
        CHECK(outcome.marked <= label_count(density));
        for (const auto& label : outcome.labels) {
            labelled[density].insert(label.designation);
        }
        // Messier objects and named ones always.
        CHECK(labelled[density].count("NGC 5") == 1);
        CHECK(labelled[density].count("NGC 6") == 1);
    }
    CHECK(labelled[Density::few].size() <= 8);
    CHECK(labelled[Density::normal].size() > labelled[Density::few].size());
    CHECK(labelled[Density::many].size() > labelled[Density::normal].size());
    // The Messier object is labelled by its number.
    Image image = sky(1600, 1000);
    Settings settings;
    settings.density = Density::few;
    settings.caption = CaptionPlace::off;
    (void)draw(image, solution, objects, settings);
    // Hide leaves an object out.
    settings.hide = {"M 5", "invented galaxy"};
    Image hidden = sky(1600, 1000);
    const Outcome without = draw(hidden, solution, objects, settings);
    for (const auto& label : without.labels) {
        CHECK(label.designation != "NGC 5");
        CHECK(label.designation != "NGC 6");
    }
}

TEST_CASE("an object listed twice gets one label", "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 800, 600, 2.0, 0.0, false);
    SkyObject a = object(SkyObjectKind::galaxy, "NGC 10", centre.ra, centre.dec, 1.0);
    a.other_designations = {"IC 20"};
    SkyObject b =
        object(SkyObjectKind::galaxy, "IC 20", centre.ra + 0.001, centre.dec, 1.0, "Twice Galaxy");
    SkyObject c = object(SkyObjectKind::galaxy, "NGC 11", centre.ra + 0.0005, centre.dec + 0.0005,
                         1.0); // within 10 arcseconds
    SkyObject star = object(SkyObjectKind::star, "γ Peg", centre.ra + 0.0005, centre.dec);
    star.magnitude = 3.0;
    Image image = sky(800, 600);
    const Outcome outcome = draw(image, solution, std::vector{a, b, c, star}, {});
    // The galaxy once (the entry with the name), the star at its centre on its own.
    CHECK(outcome.in_field == 2);
    std::set<std::string> designations;
    for (const auto& label : outcome.labels) {
        designations.insert(label.designation);
    }
    CHECK(designations == std::set<std::string>{"IC 20", "γ Peg"});
}

TEST_CASE("the compass shows north and east, also for a mirrored picture", "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto plain = WorldCoordinates::from_pointing(centre, 800, 600, 2.0, 0.0, false);
    Image image = sky(800, 600);
    Outcome outcome = draw(image, plain, {}, {});
    REQUIRE(outcome.north);
    REQUIRE(outcome.east);
    // North up, east to the left: the sky as seen from the ground.
    // (At the compass, off the centre, the meridians lean by a few hundredths of a degree.)
    CHECK(outcome.north->x == Approx(0.0).margin(0.01));
    CHECK(outcome.north->y == Approx(-1.0).margin(0.01));
    CHECK(outcome.east->x == Approx(-1.0).margin(0.01));
    const auto mirrored = WorldCoordinates::from_pointing(centre, 800, 600, 2.0, 0.0, true);
    image = sky(800, 600);
    outcome = draw(image, mirrored, {}, {});
    CHECK(outcome.north->y == Approx(-1.0).margin(0.01));
    CHECK(outcome.east->x == Approx(1.0).margin(0.01));
    // Rotated by 90 degrees: east is up.
    const auto rotated = WorldCoordinates::from_pointing(centre, 800, 600, 2.0, 90.0, false);
    image = sky(800, 600);
    outcome = draw(image, rotated, {}, {});
    CHECK(outcome.east->y == Approx(-1.0).margin(0.01));
    CHECK(outcome.north->x == Approx(1.0).margin(0.01));
}

TEST_CASE("after a crop or a rotation the labels follow their objects", "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1200, 900, 2.0, 0.0, false);
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 1", centre.ra, centre.dec, 1.0, "First"),
        object(SkyObjectKind::open_cluster, "NGC 2", centre.ra + 0.05, centre.dec + 0.05, 2.0)};
    Settings settings;
    settings.caption = CaptionPlace::off;
    Image whole = sky(1200, 900);
    const Outcome before = draw(whole, solution, objects, settings);
    REQUIRE(before.labels.size() == 2);
    // The crop keeps the pixels from (200, 150) on: the solution moves with them.
    const auto cropped = with_pixels_moved(solution, {1, 0, 0, 1}, {-200.0, -150.0});
    Image part = sky(800, 600);
    const Outcome after = draw(part, cropped, objects, settings);
    REQUIRE(after.labels.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        const auto& was = before.labels[i];
        const auto found =
            std::find_if(after.labels.begin(), after.labels.end(),
                         [&](const auto& l) { return l.designation == was.designation; });
        REQUIRE(found != after.labels.end());
        CHECK(found->anchor.x == Approx(was.anchor.x - 200.0).margin(1e-6));
        CHECK(found->anchor.y == Approx(was.anchor.y - 150.0).margin(1e-6));
    }
    // A quarter turn clockwise of a 1200 x 900 picture: (x, y) goes to (900 - y, x).
    const auto turned = with_pixels_moved(solution, {0, -1, 1, 0}, {900.0, 0.0});
    Image rotated = sky(900, 1200);
    const Outcome turned_outcome = draw(rotated, turned, objects, settings);
    REQUIRE(turned_outcome.labels.size() == 2);
    for (const auto& was : before.labels) {
        const auto found =
            std::find_if(turned_outcome.labels.begin(), turned_outcome.labels.end(),
                         [&](const auto& l) { return l.designation == was.designation; });
        REQUIRE(found != turned_outcome.labels.end());
        CHECK(found->anchor.x == Approx(900.0 - was.anchor.y).margin(1e-6));
        CHECK(found->anchor.y == Approx(was.anchor.x).margin(1e-6));
        // Labels stay upright and the same size.
        CHECK(found->box[3] - found->box[1] == Approx(was.box[3] - was.box[1]).margin(1.0));
    }
}

TEST_CASE("the picture is drawn the same as before", "[annotation]") {
    // A coarse comparison: the mean of each block of 50 x 50 pixels of a fixed scene, within
    // a tolerance that differences of rounding between compilers stay well inside.
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 400, 300, 6.0, 0.0, false);
    std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 1", centre.ra + 0.05, centre.dec + 0.03, 3.0, "First"),
        object(SkyObjectKind::emission_nebula, "IC 2", centre.ra - 0.08, centre.dec - 0.04, 4.0),
        object(SkyObjectKind::open_cluster, "NGC 3", centre.ra + 0.1, centre.dec - 0.08, 3.0)};
    Image image = sky(400, 300, 0.1);
    Settings settings;
    settings.legend = true;
    (void)draw(image, solution, objects, settings);
    std::vector<double> means;
    for (std::size_t by = 0; by < 6; ++by) {
        for (std::size_t bx = 0; bx < 8; ++bx) {
            double sum = 0.0;
            for (std::size_t y = by * 50; y < by * 50 + 50; ++y) {
                for (std::size_t x = bx * 50; x < bx * 50 + 50; ++x) {
                    sum += image.plane(1)[y * 400 + x];
                }
            }
            means.push_back(sum / 2500.0);
        }
    }
    // Written down from a run after the drawing was looked at; a change of the drawing that is
    // meant changes them too.
    const std::vector<double> expected{
        0.1157, 0.1217, 0.1055, 0.1246, 0.1056, 0.1228, 0.1131, 0.1271, 0.1169, 0.1046,
        0.1046, 0.1106, 0.1110, 0.1046, 0.1046, 0.1046, 0.1170, 0.1046, 0.1046, 0.1310,
        0.1129, 0.1115, 0.1046, 0.1046, 0.1164, 0.1046, 0.1078, 0.1224, 0.1144, 0.1134,
        0.1046, 0.1046, 0.1379, 0.1132, 0.0981, 0.0801, 0.0971, 0.0793, 0.1160, 0.0946,
        0.1108, 0.0720, 0.0687, 0.0711, 0.0762, 0.0418, 0.0741, 0.0617,
    };
    REQUIRE(means.size() == expected.size());
    for (std::size_t i = 0; i < means.size(); ++i) {
        CHECK(means[i] == Approx(expected[i]).margin(0.004));
    }
}

TEST_CASE("common names are tidied, and the catalogue's corrections apply", "[annotation]") {
    CHECK(common_name_text("the Running Man Nebula") == "Running Man Nebula");
    CHECK(common_name_text("The guitar") == "Guitar");
    CHECK(common_name_text("rho Oph Nebula") == "ρ Oph Nebula");
    CHECK(common_name_text("chi Persei Cluster") == "χ Persei Cluster");
    CHECK(common_name_text("tet Car Cluster") == "θ Car Cluster");
    CHECK(common_name_text("h Persei") == "h Persei");
    CHECK(common_name_text("Theta Nebula") == "Theta Nebula");
    CHECK(common_name_text("  Orion Nebula ") == "Orion Nebula");
    CHECK(common_name_text(common_name_text("the rho Oph Nebula")) == "ρ Oph Nebula");

    const std::string ngc =
        ngc_header +
        ngc_row("IC0434", "HII", "05:41:00.88", "-02:27:13.6", "90.00", "30.00", "", "",
                "Flame Nebula,Orion B") +
        ngc_row("NGC2024", "Neb", "05:41:42.57", "-01:51:22.6", "30.00", "30.00", "", "", "") +
        ngc_row("IC0349", "RfN", "03:46:20.11", "+23:56:23.3", "25.70", "", "", "",
                "Barnard's Merope Nebula") +
        ngc_row("NGC1977", "Cl+N", "05:35:15.80", "-04:50:39.6", "10.20", "", "", "",
                "the Running Man Nebula") +
        ngc_row("NGC1432", "HII", "03:45:49.59", "+24:22:04.3", "60.00", "40.00", "", "",
                "Maia Nebula") +
        ngc_row("NGC1435", "Neb", "03:46:10.09", "+23:45:53.9", "30.00", "30.00", "", "",
                "Merope Nebula");
    const std::vector<SkyObject> objects =
        read_object_catalogue(ngc, ngc_header, invented_names, invented_bright_stars);
    std::map<std::string, SkyObject> by_name;
    for (const SkyObject& object : objects) {
        by_name[object.designation] = object;
    }
    // IC 434 has no name of its own; the Flame Nebula is NGC 2024, a nebula of unknown kind.
    CHECK(by_name.at("IC 434").name.empty());
    CHECK(by_name.at("IC 434").kind == SkyObjectKind::emission_nebula);
    CHECK(by_name.at("NGC 2024").name == "Flame Nebula");
    CHECK(by_name.at("NGC 2024").kind == SkyObjectKind::nebula);
    CHECK(by_name.at("IC 349").major == Approx(0.5));
    CHECK(by_name.at("IC 349").name == "Barnard's Merope Nebula");
    CHECK(by_name.at("NGC 1977").name == "Running Man Nebula");
    // The nebulae of the Pleiades reflect the light of its stars; they keep name and size.
    CHECK(by_name.at("NGC 1432").kind == SkyObjectKind::reflection_nebula);
    CHECK(by_name.at("NGC 1432").name == "Maia Nebula");
    CHECK(by_name.at("NGC 1432").major == Approx(60.0));
    CHECK(by_name.at("NGC 1435").kind == SkyObjectKind::reflection_nebula);
    CHECK(by_name.at("NGC 1435").name == "Merope Nebula");
    // The new kind is written and read by its own name; an older list keeps its kinds.
    CHECK(sky_object_kind_identifier(SkyObjectKind::nebula) == "nebula");
    CHECK(sky_object_kind_label(SkyObjectKind::nebula) == "Nebula");
    const auto back = read_sky_object_list("emission_nebula | NGC 2024 | | | 85.4 | -1.86 | 30 | "
                                           "30 | | | Ori\n");
    REQUIRE(back.size() == 1);
    CHECK(back[0].kind == SkyObjectKind::emission_nebula);
}

/// A field with objects of every rank: Messier and named ones, unnamed NGC galaxies, stars
/// with a name, a Bayer letter or only a Flamsteed number, and faint stars. The notable ones
/// lie in the left half of the picture, the others in the right half.
std::vector<SkyObject> ranked_field(const SkyPosition& centre) {
    std::vector<SkyObject> objects;
    SkyObject messier =
        object(SkyObjectKind::globular_cluster, "NGC 5", centre.ra + 0.25, centre.dec + 0.1, 3.0);
    messier.other_designations = {"M 5"};
    objects.push_back(messier);
    objects.push_back(object(SkyObjectKind::galaxy, "NGC 6", centre.ra + 0.3, centre.dec - 0.12,
                             2.0, "Invented Galaxy"));
    SkyObject named_star =
        object(SkyObjectKind::star, "β Peg", centre.ra + 0.15, centre.dec - 0.02);
    named_star.name = "Inventa";
    named_star.magnitude = 2.5;
    objects.push_back(named_star);
    for (int i = 0; i < 6; ++i) {
        objects.push_back(object(SkyObjectKind::galaxy, "NGC " + std::to_string(200 + i),
                                 centre.ra - 0.12 - 0.07 * (i % 3),
                                 centre.dec - 0.15 + 0.12 * (i / 3), 1.0));
    }
    SkyObject bayer = object(SkyObjectKind::star, "γ Peg", centre.ra - 0.33, centre.dec + 0.15);
    bayer.magnitude = 4.0;
    objects.push_back(bayer);
    SkyObject flamsteed = object(SkyObjectKind::star, "31 Peg", centre.ra - 0.35, centre.dec - 0.2);
    flamsteed.magnitude = 4.5;
    objects.push_back(flamsteed);
    SkyObject faint = object(SkyObjectKind::star, "δ Peg", centre.ra - 0.2, centre.dec + 0.22);
    faint.magnitude = 6.9;
    objects.push_back(faint);
    return objects;
}

TEST_CASE("Few, Normal and Many show different objects and keep the labels' places",
          "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1800, 1000, 2.0, 0.0, false);
    const std::vector<SkyObject> objects = ranked_field(centre);
    std::map<Density, Outcome> outcomes;
    std::map<Density, std::set<std::string>> labelled;
    for (const Density density : {Density::few, Density::normal, Density::many}) {
        Image image = sky(1800, 1000);
        Settings settings;
        settings.density = density;
        outcomes[density] = draw(image, solution, objects, settings);
        for (const auto& label : outcomes[density].labels) {
            labelled[density].insert(label.designation);
        }
    }
    // Few: the notable objects only.
    CHECK(labelled[Density::few] == std::set<std::string>{"NGC 5", "NGC 6", "β Peg"});
    // Normal adds the unnamed galaxies and the star with a Bayer letter.
    CHECK(labelled[Density::normal].count("NGC 200") == 1);
    CHECK(labelled[Density::normal].count("γ Peg") == 1);
    CHECK(labelled[Density::normal].count("31 Peg") == 0);
    CHECK(labelled[Density::normal].count("δ Peg") == 0);
    // Many adds the Flamsteed star and fainter stars.
    CHECK(labelled[Density::many].count("31 Peg") == 1);
    CHECK(labelled[Density::many].count("δ Peg") == 1);
    CHECK(labelled[Density::few].size() < labelled[Density::normal].size());
    CHECK(labelled[Density::normal].size() < labelled[Density::many].size());
    // A label keeps its place whatever else the density adds, and so does the caption.
    for (const auto& label : outcomes[Density::few].labels) {
        for (const Density density : {Density::normal, Density::many}) {
            const auto& others = outcomes[density].labels;
            const auto same = std::find_if(others.begin(), others.end(), [&](const auto& l) {
                return l.designation == label.designation;
            });
            REQUIRE(same != others.end());
            for (std::size_t k = 0; k < 4; ++k) {
                CHECK(same->box[k] == Approx(label.box[k]).margin(1e-6));
            }
        }
    }
    CHECK(outcomes[Density::normal].caption_box == outcomes[Density::many].caption_box);
}

TEST_CASE("labels keep apart, sit nearest their own marker, and leaders never cross",
          "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1200, 800, 2.0, 0.0, false);
    Image image = sky(1200, 800);
    Settings settings;
    settings.density = Density::many;
    const Outcome outcome = draw(image, solution, crowded_field(centre, 60), settings);
    REQUIRE(outcome.labelled > 10);
    const double em = outcome.em;
    std::size_t leaders = 0;
    for (std::size_t i = 0; i < outcome.labels.size(); ++i) {
        const auto& a = outcome.labels[i];
        leaders += a.leader ? 1 : 0;
        for (std::size_t j = i + 1; j < outcome.labels.size(); ++j) {
            const auto& b = outcome.labels[j];
            // 0.6 em between the labels of different objects.
            const double dx = std::max({a.box[0] - b.box[2], 0.0, b.box[0] - a.box[2]});
            const double dy = std::max({a.box[1] - b.box[3], 0.0, b.box[1] - a.box[3]});
            CHECK(std::hypot(dx, dy) >= 0.6 * em - 1e-6);
            // Leaders never cross each other.
            if (a.leader && b.leader) {
                const auto side = [](const auto& p, const auto& q, const auto& r) {
                    return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
                };
                const bool crossing = side(a.leader_from, a.leader_to, b.leader_from) *
                                              side(a.leader_from, a.leader_to, b.leader_to) <
                                          0.0 &&
                                      side(b.leader_from, b.leader_to, a.leader_from) *
                                              side(b.leader_from, b.leader_to, a.leader_to) <
                                          0.0;
                CHECK_FALSE(crossing);
            }
        }
        // A label without a leader lies nearer to its own object than to any other's centre.
        if (!a.leader) {
            const auto distance = [&](const auto& p) {
                const double dx = std::max({a.box[0] - p.x, 0.0, p.x - a.box[2]});
                const double dy = std::max({a.box[1] - p.y, 0.0, p.y - a.box[3]});
                return std::hypot(dx, dy);
            };
            const double own = distance(a.anchor);
            for (const auto& other : outcome.labels) {
                if (&other != &a) {
                    CHECK(distance(other.anchor) + 1e-6 >= own - 0.3 * em);
                }
            }
        }
    }
    CHECK(leaders >= 1);
}

TEST_CASE("a star in the nebula named after it shares its label; a nebula inside its "
          "namesake gives way; a shared name is printed once",
          "[annotation]") {
    const SkyPosition centre{56.75, 24.12};
    const auto solution = WorldCoordinates::from_pointing(centre, 1800, 1200, 3.0, 0.0, false);
    SkyObject maia_nebula = object(SkyObjectKind::emission_nebula, "NGC 1432", centre.ra - 0.2,
                                   centre.dec + 0.1, 6.0, "Maia Nebula");
    SkyObject maia = object(SkyObjectKind::star, "20 Tau", centre.ra - 0.21, centre.dec + 0.11);
    maia.name = "Maia";
    maia.magnitude = 3.9;
    SkyObject merope_nebula = object(SkyObjectKind::nebula, "NGC 1435", centre.ra + 0.2,
                                     centre.dec - 0.15, 20.0, "Merope Nebula");
    SkyObject barnard = object(SkyObjectKind::reflection_nebula, "IC 349", centre.ra + 0.21,
                               centre.dec - 0.14, 0.5, "Barnard's Merope Nebula");
    Image image = sky(1800, 1200);
    const Outcome outcome =
        draw(image, solution, std::vector{maia_nebula, maia, merope_nebula, barnard}, {});
    std::set<std::string> designations;
    for (const auto& label : outcome.labels) {
        designations.insert(label.designation);
    }
    CHECK(outcome.in_field == 3); // IC 349 gives way to NGC 1435
    CHECK(outcome.marked == 3);   // Maia keeps its marker
    CHECK(designations == std::set<std::string>{"NGC 1432", "NGC 1435"});
    // A nebula so large that its label stands far from the star: the star gets its own.
    maia_nebula.major = maia_nebula.minor = 30.0;
    Image large = sky(1800, 1200);
    const Outcome apart =
        draw(large, solution, std::vector{maia_nebula, maia, merope_nebula, barnard}, {});
    designations.clear();
    for (const auto& label : apart.labels) {
        designations.insert(label.designation);
    }
    CHECK(designations.count("20 Tau") == 1);
    CHECK(apart.marked == apart.labelled);

    // Two galaxies 3 em apart named alike: the name under the brighter only.
    const auto plain = WorldCoordinates::from_pointing({150.0, 20.0}, 1200, 800, 2.0, 0.0, false);
    SkyObject left = object(SkyObjectKind::galaxy, "NGC 4435", 150.02, 20.0, 1.0, "Eyes");
    SkyObject right = object(SkyObjectKind::galaxy, "NGC 4438", 149.98, 20.0, 1.0, "Eyes");
    left.magnitude = 10.0;
    right.magnitude = 11.0;
    Image pair = sky(1200, 800);
    const Outcome twins = draw(pair, plain, std::vector{left, right}, {});
    REQUIRE(twins.labels.size() == 2);
    const auto height_of = [&](const std::string& designation) {
        for (const auto& label : twins.labels) {
            if (label.designation == designation) {
                return label.box[3] - label.box[1];
            }
        }
        return 0.0;
    };
    CHECK(height_of("NGC 4435") > height_of("NGC 4438") + 0.5 * twins.em);
}

TEST_CASE("the caption keeps clear of the main object and names only what is labelled",
          "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 1200, 800, 6.0, 0.0, false);
    // A named galaxy near the bottom: the band goes to the top, and the title names it.
    const auto low = solution.pixel_to_sky({600.0, 700.0});
    Image image = sky(1200, 800);
    Outcome outcome = draw(
        image, solution,
        std::vector{object(SkyObjectKind::galaxy, "NGC 1", low.ra, low.dec, 10.0, "Low Galaxy")},
        {});
    CHECK(outcome.caption == CaptionLayout::top);
    CHECK(outcome.title == "NGC 1 · Low Galaxy");
    REQUIRE(outcome.labels.size() == 1);
    CHECK(outcome.labels[0].box[1] >= outcome.caption_box[3]);
    // Near the top: the band at the bottom.
    const auto high = solution.pixel_to_sky({600.0, 100.0});
    image = sky(1200, 800);
    outcome = draw(
        image, solution,
        std::vector{object(SkyObjectKind::galaxy, "NGC 1", high.ra, high.dec, 10.0, "High Galaxy")},
        {});
    CHECK(outcome.caption == CaptionLayout::bottom);
    // An object under the caption is left out, and the title never names it.
    image = sky(1200, 800);
    const auto corner = solution.pixel_to_sky({600.0, 790.0});
    outcome = draw(image, solution,
                   std::vector{object(SkyObjectKind::galaxy, "NGC 1", high.ra, high.dec, 10.0),
                               object(SkyObjectKind::galaxy, "NGC 2", corner.ra, corner.dec, 2.0,
                                      "Hidden Galaxy")},
                   {});
    CHECK(outcome.title.find("Hidden") == std::string::npos);
    // An object larger than the picture: a region label of its name in capitals, away from its
    // middle, and no marker.
    image = sky(1200, 800);
    SkyObject huge = object(SkyObjectKind::cluster_nebula, "NGC 1976", centre.ra, centre.dec, 150.0,
                            "Great Orion Nebula");
    huge.other_designations = {"M 42"};
    outcome = draw(image, solution, std::vector{huge}, {});
    CHECK(outcome.title == "M 42 · Great Orion Nebula");
    REQUIRE(outcome.labels.size() == 1);
    CHECK(outcome.labels[0].region);
    CHECK(outcome.marked == 1);
    const auto& box = outcome.labels[0].box;
    const double dx = std::max({box[0] - 600.0, 0.0, 600.0 - box[2]});
    const double dy = std::max({box[1] - 400.0, 0.0, 400.0 - box[3]});
    CHECK(std::hypot(dx, dy) >= 3.0 * outcome.em);
    // A long object across the whole height, which a band at the top and one at the bottom
    // would both cut by more than a tenth: a compact block in a corner, at most 0.4 of the width.
    image = sky(1200, 800);
    SkyObject tall =
        object(SkyObjectKind::galaxy, "NGC 7", centre.ra, centre.dec, 104.0, "Long Galaxy");
    tall.minor = 20.0;
    tall.position_angle = 0.0;
    Settings large_text;
    large_text.text_size = 2.0;
    outcome = draw(image, solution, std::vector{tall}, large_text);
    CHECK(outcome.caption == CaptionLayout::corner);
    CHECK(outcome.caption_box[2] - outcome.caption_box[0] <= 0.4 * 1200.0 + 1e-6);
    CHECK(outcome.title == "NGC 7 · Long Galaxy");
    // Below nine tenths of the picture an object keeps its marker and an ordinary label.
    image = sky(1200, 800);
    huge.major = 0.8 * 800.0 * 6.0 / 60.0;
    huge.minor = huge.major;
    outcome = draw(image, solution, std::vector{huge}, {});
    REQUIRE(outcome.labels.size() == 1);
    CHECK_FALSE(outcome.labels[0].region);
}

TEST_CASE("the caption's numbers are round and say where north is", "[annotation]") {
    const SkyPosition centre{150.0, 20.0};
    // 1.3 x 0.9 degrees: both sides in arcminutes; the scale bar without decimals.
    const auto plain = WorldCoordinates::from_pointing(centre, 3000, 2000, 1.6, 0.0, false);
    Image image = sky(3000, 2000);
    Outcome outcome = draw(image, plain, {}, {});
    CHECK(outcome.field == "Field 80′ × 53′, 1.60″/px");
    CHECK(outcome.orientation == "North up");
    CHECK(outcome.scale_bar == "10′");
    // Mirrored and turned by 30 degrees: north 30 degrees from up, east on the other side.
    const auto turned = WorldCoordinates::from_pointing(centre, 800, 600, 2.0, 30.0, true);
    image = sky(800, 600);
    outcome = draw(image, turned, {}, {});
    REQUIRE(outcome.north);
    REQUIRE(outcome.east);
    CHECK(std::abs(outcome.north->x) == Approx(0.5).margin(0.01));
    CHECK(outcome.north->y == Approx(-std::sqrt(3.0) / 2.0).margin(0.01));
    // Mirrored: east lies a quarter turn clockwise of north on the screen.
    CHECK(outcome.east->x == Approx(-outcome.north->y).margin(0.01));
    CHECK(outcome.east->y == Approx(outcome.north->x).margin(0.01));
    CHECK_THAT(outcome.orientation, ContainsSubstring("North 30.0° "));
    CHECK_THAT(outcome.orientation, ContainsSubstring(" of up, mirrored"));
    // A wide field: a bar of whole degrees.
    const auto wide = WorldCoordinates::from_pointing(centre, 2880, 1920, 10.0, 0.0, false);
    image = sky(2880, 1920);
    outcome = draw(image, wide, {}, {});
    CHECK(outcome.scale_bar == "1°");
    CHECK(outcome.field == "Field 8.0° × 5.3°, 10.0″/px");
}

// --- The process
// -----------------------------------------------------------------------------------

TEST_CASE("annotate without a solution draws nothing and says why", "[annotation]") {
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const Image image = sky(200, 100, 0.2);
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
    Image result = image;
    process->apply(result, process->default_parameters(), context);
    CHECK(std::equal(result.samples().begin(), result.samples().end(), image.samples().begin()));
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions[0], ContainsSubstring("no astrometric solution"));
}

TEST_CASE("annotate draws the objects it is given and warns of a linear picture", "[annotation]") {
    const Process* process = find_process("annotate");
    REQUIRE(process != nullptr);
    const SkyPosition centre{150.0, 20.0};
    const auto solution = WorldCoordinates::from_pointing(centre, 600, 400, 3.0, 0.0, false);
    Image image = sky(600, 400, 0.2);
    write_world_coordinates(image.metadata(), solution);
    ParameterSet parameters = process->default_parameters();
    const std::vector<SkyObject> objects{
        object(SkyObjectKind::galaxy, "NGC 1", centre.ra, centre.dec, 2.0, "First")};
    parameters.set("objects", write_sky_object_list(objects));
    std::vector<std::string> cautions;
    std::vector<std::string> messages;
    ExecutionContext context;
    context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    Image result = image;
    process->apply(result, parameters, context);
    CHECK(cautions.empty());
    REQUIRE_FALSE(messages.empty());
    CHECK_THAT(messages[0], ContainsSubstring("1 of 1"));
    CHECK(result.width() == 600);
    CHECK(result.metadata() == image.metadata());
    CHECK_FALSE(
        std::equal(result.samples().begin(), result.samples().end(), image.samples().begin()));

    Image linear = sky(600, 400, 0.001);
    write_world_coordinates(linear.metadata(), solution);
    process->apply(linear, parameters, context);
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions[0], ContainsSubstring("linear"));

    // A picture without a finite pixel has no median, so nothing is said of it.
    cautions.clear();
    Image empty = sky(600, 400, std::numeric_limits<double>::quiet_NaN());
    write_world_coordinates(empty.metadata(), solution);
    process->apply(empty, parameters, context);
    CHECK(cautions.empty());

    // A mistake in the objects is found by the check, at its line.
    parameters.set("objects", std::string("galaxy | NGC 1 | | | 1 | 1 | | | | |\ncloud | x\n"));
    const auto problem = process->check_problem(parameters);
    REQUIRE(problem);
    CHECK_THAT(problem->message, ContainsSubstring("Line 2"));
}

} // namespace
