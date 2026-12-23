// SPDX-License-Identifier: GPL-3.0-or-later

// World coordinates (starbench/world_coordinates.h). Known values come from the definitions:
// the projection is checked against the general formulas of Calabretta & Greisen (2002),
// section 2.3 and 5.1.3 (native spherical coordinates and the rotation to celestial ones), which
// the implementation does not use, and against values that follow from them by hand (a point
// one degree from the reference on the equator lies at tan(1 degree) in the tangent plane).

#include "test_support.h"

#include <starbench/document.h>
#include <starbench/header_keywords.h>
#include <starbench/image_io.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ApproximatePointing;
using starbench::HeaderKeyword;
using starbench::ImageMetadata;
using starbench::PixelPosition;
using starbench::SipPolynomial;
using starbench::SkyPosition;
using starbench::WorldCoordinates;

namespace {

constexpr double degree = std::numbers::pi / 180.0;

/// Pixel to sky by the general route of Paper II: native coordinates (phi, theta) of the TAN
/// projection, then the spherical rotation with the native pole at the reference and
/// phi_p = 180 degrees.
SkyPosition paper_two(const WorldCoordinates& wcs, double x, double y) {
    const double u = x - wcs.reference_pixel.x;
    const double v = y - wcs.reference_pixel.y;
    const double ix = wcs.matrix[0] * u + wcs.matrix[1] * v;
    const double iy = wcs.matrix[2] * u + wcs.matrix[3] * v;
    const double r = std::hypot(ix, iy);
    const double phi = std::atan2(ix, -iy);
    const double theta = std::atan2(180.0 / std::numbers::pi, r);
    const double dp = wcs.reference.dec * degree;
    const double dphi = phi - std::numbers::pi;
    const double ra =
        wcs.reference.ra + std::atan2(-std::cos(theta) * std::sin(dphi),
                                      std::sin(theta) * std::cos(dp) -
                                          std::cos(theta) * std::sin(dp) * std::cos(dphi)) /
                               degree;
    const double dec = std::asin(std::sin(theta) * std::sin(dp) +
                                 std::cos(theta) * std::cos(dp) * std::cos(dphi)) /
                       degree;
    return {std::fmod(ra + 720.0, 360.0), dec};
}

double arcsec(const SkyPosition& a, const SkyPosition& b) {
    return starbench::angular_distance(a, b) * 3600.0;
}

WorldCoordinates sample_solution() {
    WorldCoordinates wcs;
    wcs.reference = {83.8221, -5.3911};
    wcs.reference_pixel = {2011.25, 1503.75};
    wcs.matrix = {-2.1e-4, 3.2e-5, 3.1e-5, 2.05e-4};
    return wcs;
}

WorldCoordinates distorted_solution() {
    WorldCoordinates wcs = sample_solution();
    SipPolynomial a(3);
    a.set_coefficient(2, 0, 2.5e-6);
    a.set_coefficient(1, 1, -1.2e-6);
    a.set_coefficient(0, 2, 8.0e-7);
    a.set_coefficient(3, 0, 1.5e-10);
    a.set_coefficient(1, 2, -2.0e-10);
    SipPolynomial b(3);
    b.set_coefficient(2, 0, -6.0e-7);
    b.set_coefficient(1, 1, 1.9e-6);
    b.set_coefficient(0, 2, -2.2e-6);
    b.set_coefficient(2, 1, 1.0e-10);
    b.set_coefficient(0, 3, 3.0e-10);
    wcs.distortion.a = a;
    wcs.distortion.b = b;
    return wcs;
}

const HeaderKeyword* keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& k : metadata.keywords) {
        if (k.name == name) {
            return &k;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("Angular distances, offsets and position angles", "[world_coordinates]") {
    using starbench::angular_distance;
    CHECK(angular_distance({10.0, 0.0}, {11.0, 0.0}) == Catch::Approx(1.0).epsilon(1e-12));
    CHECK(angular_distance({0.0, 89.0}, {180.0, 89.0}) == Catch::Approx(2.0).epsilon(1e-12));
    // Across RA 0.
    CHECK(angular_distance({359.5, 10.0}, {0.5, 10.0}) ==
          Catch::Approx(angular_distance({0.0, 10.0}, {1.0, 10.0})).epsilon(1e-12));
    // Tiny separations keep their precision (one milliarcsecond).
    CHECK(angular_distance({45.0, 30.0}, {45.0, 30.0 + 1.0 / 3.6e6}) * 3.6e6 ==
          Catch::Approx(1.0).epsilon(1e-6));

    const SkyPosition from{100.0, 40.0};
    for (const double angle : {0.0, 45.0, 90.0, 200.0, 359.0}) {
        const SkyPosition to = starbench::offset_position(from, angle, 2.5);
        CHECK(angular_distance(from, to) == Catch::Approx(2.5).epsilon(1e-12));
        CHECK(starbench::position_angle(from, to) == Catch::Approx(angle).margin(1e-9));
    }
    // East is 90 degrees: right ascension grows.
    CHECK(starbench::offset_position(from, 90.0, 1.0).ra > from.ra);
}

TEST_CASE("The projection gives the values of its definition", "[world_coordinates]") {
    WorldCoordinates wcs;
    wcs.reference = {0.0, 0.0};
    wcs.reference_pixel = {100.0, 100.0};
    wcs.matrix = {1.0 / 3600.0, 0.0, 0.0, 1.0 / 3600.0};
    // 3600 pixels along the first axis: one degree in the tangent plane, tan(1 degree) from the
    // tangent point, which is the right ascension atan(tan 1 degree) = 1 degree on the equator.
    const SkyPosition east = wcs.pixel_to_sky({3700.0, 100.0});
    CHECK(east.ra == Catch::Approx(std::atan(1.0 * degree) / degree).epsilon(1e-14));
    CHECK(east.dec == Catch::Approx(0.0).margin(1e-14));
    const SkyPosition north = wcs.pixel_to_sky({100.0, 3700.0});
    CHECK(north.ra == Catch::Approx(0.0).margin(1e-14));
    CHECK(north.dec == Catch::Approx(std::atan(1.0 * degree) / degree).epsilon(1e-14));

    for (const WorldCoordinates& solution :
         {sample_solution(),
          WorldCoordinates{{350.0, 89.5}, {50.0, 60.0}, {-1e-3, 0, 0, -1e-3}, {}},
          WorldCoordinates{{0.2, -89.9}, {0.0, 0.0}, {3e-4, 1e-4, -1e-4, 3e-4}, {}},
          WorldCoordinates{{0.01, 12.0}, {500.0, 400.0}, {-5e-4, 0, 0, 5e-4}, {}}}) {
        for (const auto& [x, y] : {std::array{0.0, 0.0}, std::array{4000.0, 0.0},
                                   std::array{1234.5, 2999.0}, std::array{-500.0, 800.0}}) {
            const SkyPosition expected = paper_two(solution, x, y);
            const SkyPosition got = solution.pixel_to_sky({x, y});
            CHECK(arcsec(expected, got) < 1e-6);
            CHECK(got.ra >= 0.0);
            CHECK(got.ra < 360.0);
        }
    }
}

TEST_CASE("Pixel to sky and back are inverses", "[world_coordinates]") {
    for (const WorldCoordinates& wcs :
         {sample_solution(), distorted_solution(),
          WorldCoordinates{{359.99, 89.95}, {10.0, 10.0}, {-2e-4, 0, 0, 2e-4}, {}},
          WorldCoordinates{{0.0, -90.0}, {10.0, 10.0}, {2e-4, 1e-5, 1e-5, -2e-4}, {}}}) {
        REQUIRE(wcs.valid());
        for (double x = -100.0; x <= 4200.0; x += 430.0) {
            for (double y = -100.0; y <= 3100.0; y += 320.0) {
                const SkyPosition sky = wcs.pixel_to_sky({x, y});
                const auto pixel = wcs.sky_to_pixel(sky);
                REQUIRE(pixel.has_value());
                CHECK(std::abs(pixel->x - x) < 1e-7);
                CHECK(std::abs(pixel->y - y) < 1e-7);
                CHECK(arcsec(wcs.pixel_to_sky(*pixel), sky) < 1e-7);
            }
        }
    }
    // The far hemisphere has no pixel.
    const WorldCoordinates wcs = sample_solution();
    CHECK_FALSE(wcs.sky_to_pixel({wcs.reference.ra + 180.0, -wcs.reference.dec}).has_value());
    CHECK_FALSE(wcs.sky_to_pixel(starbench::offset_position(wcs.reference, 30.0, 91.0)));
}

TEST_CASE("The inverse distortion starts from AP and BP but does not depend on them",
          "[world_coordinates]") {
    WorldCoordinates wcs = distorted_solution();
    // A rough inverse: minus the forward terms.
    SipPolynomial ap(3);
    SipPolynomial bp(3);
    for (int p = 0; p <= 3; ++p) {
        for (int q = 0; p + q <= 3; ++q) {
            ap.set_coefficient(p, q, -wcs.distortion.a.coefficient(p, q));
            bp.set_coefficient(p, q, -wcs.distortion.b.coefficient(p, q));
        }
    }
    WorldCoordinates with_inverse = wcs;
    with_inverse.distortion.ap = ap;
    with_inverse.distortion.bp = bp;
    for (const PixelPosition pixel :
         {PixelPosition{0, 0}, PixelPosition{4022, 3007}, PixelPosition{1500, 2500}}) {
        const SkyPosition sky = wcs.pixel_to_sky(pixel);
        const auto plain = wcs.sky_to_pixel(sky);
        const auto seeded = with_inverse.sky_to_pixel(sky);
        REQUIRE(plain);
        REQUIRE(seeded);
        CHECK(std::abs(plain->x - seeded->x) < 1e-8);
        CHECK(std::abs(plain->y - seeded->y) < 1e-8);
        CHECK(std::abs(seeded->x - pixel.x) < 1e-8);
    }
    // The distortion moves pixels: without it, the far corner lands elsewhere.
    WorldCoordinates linear = wcs;
    linear.distortion = {};
    CHECK(arcsec(linear.pixel_to_sky({4022, 3007}), wcs.pixel_to_sky({4022, 3007})) > 1.0);
}

TEST_CASE("Scale, rotation, parity, centre and radius", "[world_coordinates]") {
    const SkyPosition centre{210.8, 54.35};
    for (const bool mirrored : {false, true}) {
        for (const double rotation : {0.0, 30.0, 90.0, 181.5, 315.0}) {
            const WorldCoordinates wcs =
                WorldCoordinates::from_pointing(centre, 6000, 4000, 1.25, rotation, mirrored);
            CHECK(wcs.pixel_scale() == Catch::Approx(1.25).epsilon(1e-12));
            CHECK(wcs.rotation() == Catch::Approx(rotation).margin(1e-9));
            CHECK(wcs.mirrored() == mirrored);
            CHECK(arcsec(wcs.field_centre(6000, 4000), centre) < 1e-9);
            // Half the diagonal is a distance in the tangent plane; on the sky it is its arc
            // tangent.
            const double half_diagonal = std::hypot(3000.0, 2000.0) * 1.25 / 3600.0;
            CHECK(wcs.field_radius(6000, 4000) ==
                  Catch::Approx(std::atan(half_diagonal * degree) / degree).epsilon(1e-9));
        }
    }
    // North up, not mirrored: up is north, east is to the left.
    const WorldCoordinates wcs = WorldCoordinates::from_pointing(centre, 100, 100, 2.0, 0.0, false);
    const SkyPosition top = wcs.pixel_to_sky({50.0, 0.0});
    const SkyPosition left = wcs.pixel_to_sky({0.0, 50.0});
    CHECK(top.dec > centre.dec);
    CHECK(starbench::position_angle(centre, left) == Catch::Approx(90.0).margin(1e-3));
    // East up.
    const WorldCoordinates east_up =
        WorldCoordinates::from_pointing(centre, 100, 100, 2.0, 90.0, false);
    CHECK(starbench::position_angle(centre, east_up.pixel_to_sky({50.0, 0.0})) ==
          Catch::Approx(90.0).margin(1e-3));
}

TEST_CASE("A solution survives the header keywords", "[world_coordinates]") {
    for (const WorldCoordinates& wcs : {sample_solution(), distorted_solution()}) {
        ImageMetadata metadata;
        metadata.keywords.push_back({"OBJECT", std::string("M42"), ""});
        metadata.keywords.push_back({"CTYPE1", std::string("GLON-CAR"), "an older solution"});
        metadata.keywords.push_back({"PC1_1", 1.0, ""});
        metadata.keywords.push_back({"EXPTIME", 120.0, ""});
        starbench::write_world_coordinates(metadata, wcs);
        CHECK(metadata.keywords[0].name == "OBJECT");
        CHECK(metadata.keywords[1].name == "EXPTIME");
        CHECK(keyword(metadata, "PC1_1") == nullptr);
        const auto reading = starbench::read_world_coordinates(metadata);
        REQUIRE(reading.solution);
        CHECK(reading.problem.empty());
        CHECK(*reading.solution == wcs);
        // FITS pixel coordinates count the first pixel's centre as 1.
        CHECK(std::get<double>(keyword(metadata, "CRPIX1")->value) == wcs.reference_pixel.x + 0.5);
        const bool sip = !wcs.distortion.empty();
        CHECK(std::get<std::string>(keyword(metadata, "CTYPE1")->value) ==
              (sip ? "RA---TAN-SIP" : "RA---TAN"));
        starbench::remove_world_coordinates(metadata);
        CHECK(metadata.keywords.size() == 2);
        CHECK_FALSE(starbench::read_world_coordinates(metadata).solution);
        CHECK(starbench::read_world_coordinates(metadata).problem.empty());
    }
}

TEST_CASE("A solution survives saving as FITS and XISF", "[world_coordinates][fits][xisf]") {
    const auto directory = starbench::test::fresh_directory("world_coordinates_files");
    starbench::Image image(64, 48, 3);
    image.metadata().keywords.push_back({"OBJECT", std::string("NGC 7000"), ""});
    const WorldCoordinates wcs = distorted_solution();
    starbench::write_world_coordinates(image.metadata(), wcs);
    for (const char* name : {"solved.fits", "solved.xisf"}) {
        const auto path = directory / name;
        const auto format = starbench::format_from_extension(path);
        REQUIRE(format);
        if (!starbench::format_available(*format)) {
            continue;
        }
        starbench::save_image(image, path);
        const auto loaded = starbench::load_image(path);
        const auto reading = starbench::read_world_coordinates(loaded.metadata());
        INFO(name);
        REQUIRE(reading.solution);
        CHECK(*reading.solution == wcs);
    }
}

TEST_CASE("Other forms of the linear transformation are read", "[world_coordinates]") {
    const auto base = [] {
        ImageMetadata metadata;
        metadata.keywords = {{"CTYPE1", std::string("RA---TAN"), ""},
                             {"CTYPE2", std::string("DEC--TAN"), ""},
                             {"CRVAL1", 150.0, ""},
                             {"CRVAL2", std::int64_t{2}, ""},
                             {"CRPIX1", std::string("512.5"), "a number as text"},
                             {"CRPIX2", 384.5, ""}};
        return metadata;
    };
    SECTION("PC with CDELT") {
        ImageMetadata metadata = base();
        metadata.keywords.push_back({"CDELT1", -2e-4, ""});
        metadata.keywords.push_back({"CDELT2", 2e-4, ""});
        metadata.keywords.push_back({"PC1_2", 0.5, ""});
        const auto wcs = starbench::read_world_coordinates(metadata).solution;
        REQUIRE(wcs);
        CHECK(wcs->matrix == std::array{-2e-4, -1e-4, 0.0, 2e-4});
        CHECK(wcs->reference_pixel == PixelPosition{512.0, 384.0});
        CHECK(wcs->reference == SkyPosition{150.0, 2.0});
    }
    SECTION("CDELT with CROTA2") {
        ImageMetadata metadata = base();
        metadata.keywords.push_back({"CDELT1", -2e-4, ""});
        metadata.keywords.push_back({"CDELT2", 2e-4, ""});
        metadata.keywords.push_back({"CROTA2", 30.0, ""});
        const auto wcs = starbench::read_world_coordinates(metadata).solution;
        REQUIRE(wcs);
        const double c = std::cos(30.0 * degree);
        const double s = std::sin(30.0 * degree);
        CHECK(wcs->matrix[0] == Catch::Approx(-2e-4 * c));
        CHECK(wcs->matrix[1] == Catch::Approx(-2e-4 * s));
        CHECK(wcs->matrix[2] == Catch::Approx(-2e-4 * s));
        CHECK(wcs->matrix[3] == Catch::Approx(2e-4 * c));
    }
    SECTION("Unsupported headers say why") {
        const auto problem = [&](const std::vector<HeaderKeyword>& extra) {
            ImageMetadata metadata = base();
            metadata.keywords.push_back({"CD1_1", -2e-4, ""});
            metadata.keywords.push_back({"CD2_2", 2e-4, ""});
            for (const HeaderKeyword& k : extra) {
                std::erase_if(metadata.keywords,
                              [&](const HeaderKeyword& old) { return old.name == k.name; });
                metadata.keywords.push_back(k);
            }
            const auto reading = starbench::read_world_coordinates(metadata);
            CHECK_FALSE(reading.solution);
            return reading.problem;
        };
        CHECK_THAT(problem({{"CTYPE1", std::string("RA---SIN"), ""},
                            {"CTYPE2", std::string("DEC--SIN"), ""}}),
                   ContainsSubstring("projection SIN"));
        CHECK_THAT(problem({{"CTYPE1", std::string("RA---TPV"), ""},
                            {"CTYPE2", std::string("DEC--TPV"), ""}}),
                   ContainsSubstring("projection TPV"));
        CHECK_THAT(problem({{"RADESYS", std::string("FK4"), ""}}),
                   ContainsSubstring("reference system FK4"));
        CHECK_THAT(problem({{"LONPOLE", 0.0, ""}}), ContainsSubstring("LONPOLE"));
        CHECK_THAT(problem({{"CRVAL1", std::string("north"), ""}}),
                   ContainsSubstring("CRVAL1 is not a number"));
        CHECK_THAT(problem({{"CD2_2", 0.0, ""}}), ContainsSubstring("degenerate"));
        CHECK_THAT(problem({{"CTYPE1", std::string("RA---TAN-SIP"), ""}}),
                   ContainsSubstring("A_ORDER"));
    }
    SECTION("FK5 J2000 is taken as ICRS") {
        ImageMetadata metadata = base();
        metadata.keywords.push_back({"CD1_1", -2e-4, ""});
        metadata.keywords.push_back({"CD2_2", 2e-4, ""});
        metadata.keywords.push_back({"RADESYS", std::string("FK5"), ""});
        metadata.keywords.push_back({"EQUINOX", 2000.0, ""});
        CHECK(starbench::read_world_coordinates(metadata).solution);
    }
}

TEST_CASE("LONPOLE counts as 0 for a reference point at the north pole", "[world_coordinates]") {
    // Right ascensions by the definition of Paper II (sections 2.2 and 2.3): with the native
    // longitude phi = atan2(x, -y) of a point of the plane, the one at the pole is CRVAL1 + phi -
    // LONPOLE - 180.
    const auto header = [](double dec, std::optional<double> lonpole) {
        ImageMetadata metadata;
        metadata.keywords = {{"CTYPE1", std::string("RA---TAN"), ""},
                             {"CTYPE2", std::string("DEC--TAN"), ""},
                             {"CRVAL1", 30.0, ""},
                             {"CRVAL2", dec, ""},
                             {"CRPIX1", 500.5, ""},
                             {"CRPIX2", 400.5, ""},
                             {"CD1_1", -1e-3, ""},
                             {"CD2_2", 1e-3, ""}};
        if (lonpole) {
            metadata.keywords.push_back({"LONPOLE", *lonpole, ""});
        }
        return metadata;
    };
    const auto ra_at = [](const ImageMetadata& metadata, const PixelPosition& at) {
        const auto wcs = read_world_coordinates(metadata).solution;
        REQUIRE(wcs);
        return wcs->pixel_to_sky(at).ra;
    };
    const PixelPosition above{500.0, 300.0};
    const PixelPosition right{600.0, 400.0};
    for (const std::optional<double> lonpole : {std::optional<double>(), std::optional(0.0)}) {
        CHECK(ra_at(header(90.0, lonpole), above) == Catch::Approx(210.0));
        CHECK(ra_at(header(90.0, lonpole), right) == Catch::Approx(120.0));
    }
    CHECK(ra_at(header(90.0, 180.0), above) == Catch::Approx(30.0));
    CHECK(ra_at(header(90.0, 180.0), right) == Catch::Approx(300.0));
    // Written again, with LONPOLE 180, the solution is the same.
    ImageMetadata again;
    write_world_coordinates(again, *read_world_coordinates(header(90.0, {})).solution);
    CHECK(ra_at(again, right) == Catch::Approx(120.0));
    // Elsewhere, the south pole included, the keyword counts as 180, and 0 is refused.
    CHECK(read_world_coordinates(header(-90.0, {})).solution ==
          read_world_coordinates(header(-90.0, 180.0)).solution);
    CHECK(read_world_coordinates(header(89.9, {})).solution ==
          read_world_coordinates(header(89.9, 180.0)).solution);
    CHECK_FALSE(read_world_coordinates(header(-90.0, 0.0)).solution);
    CHECK_FALSE(read_world_coordinates(header(90.0, 90.0)).solution);
}

TEST_CASE("Distortion terms that CTYPE does not announce are named", "[world_coordinates]") {
    ImageMetadata plain;
    write_world_coordinates(plain, sample_solution());
    const auto note = [](const ImageMetadata& metadata) {
        CHECK(read_world_coordinates(metadata).solution.has_value());
        for (const starbench::ImageProperty& property :
             starbench::image_properties(metadata, 100, 80, 1)) {
            if (property.identifier == "Astrometry:Note") {
                return property.value;
            }
        }
        return std::string();
    };
    const auto with = [&](std::vector<HeaderKeyword> keywords) {
        ImageMetadata metadata = plain;
        metadata.keywords.insert(metadata.keywords.end(), keywords.begin(), keywords.end());
        return metadata;
    };
    CHECK(note(plain).empty());

    // A polynomial in PVi_j, and SIP terms without -SIP; the first ones are named.
    CHECK_THAT(note(with({{"PV1_1", 1.0, ""}, {"PV1_5", 2.0e-4, ""}, {"PV2_1", 1.0, ""}})),
               ContainsSubstring("(PV1_5)"));
    CHECK_THAT(note(with({{"PV1_0", 1.0e-3, ""}, {"PV2_1", 1.001, ""}})),
               ContainsSubstring("(PV1_0, PV2_1)"));
    const ImageMetadata sip = with({{"A_ORDER", std::int64_t{2}, ""},
                                    {"B_ORDER", std::int64_t{2}, ""},
                                    {"A_2_0", 1.0e-6, ""},
                                    {"A_1_1", 1.0e-6, ""},
                                    {"A_0_2", 0.0, ""},
                                    {"B_2_0", 1.0e-6, ""},
                                    {"b_1_1", 1.0e-6, ""}});
    CHECK_THAT(note(sip), ContainsSubstring("(A_2_0, A_1_1, B_2_0 and 1 more)"));

    // No distortion: the reference point and the poles in PV1_1 to PV1_4, a polynomial that
    // changes nothing, terms of 0, and SIP terms that CTYPE announces.
    CHECK(note(with({{"PV1_1", 0.0, ""},
                     {"PV1_2", 90.0, ""},
                     {"PV1_3", 180.0, ""},
                     {"PV1_4", 90.0, ""}}))
              .empty());
    CHECK(note(with({{"PV2_1", 0.0, ""}, {"PV2_2", 0.0, ""}})).empty());
    CHECK(note(with({{"PV1_0", 0.0, ""},
                     {"PV1_1", 1.0, ""},
                     {"PV1_7", 0.0, ""},
                     {"PV2_1", 1.0, ""},
                     {"PV2_2", 0.0, ""}}))
              .empty());
    CHECK(note(with({{"A_ORDER", std::int64_t{2}, ""}, {"A_2_0", 0.0, ""}})).empty());
    ImageMetadata announced;
    write_world_coordinates(announced, distorted_solution());
    CHECK(note(announced).empty());

    // A step that writes the solution anew says that the terms are gone from the header.
    starbench::Image image(100, 80, 1);
    image.metadata() = sip;
    const starbench::Process* rotate = starbench::find_process("rotate");
    REQUIRE(rotate != nullptr);
    starbench::ParameterSet parameters(rotate->declaration());
    parameters.set("operation", starbench::ParameterValue{std::string("clockwise")});
    std::vector<std::string> cautions;
    starbench::ExecutionContext context;
    context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
    rotate->apply(image, parameters, context);
    CHECK(keyword(image.metadata(), "A_2_0") == nullptr);
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions.front(), ContainsSubstring("A_2_0, A_1_1, B_2_0 and 1 more"));
}

TEST_CASE("Crop keeps the solution on the sky", "[world_coordinates]") {
    const starbench::Process* crop = starbench::find_process("crop");
    REQUIRE(crop != nullptr);
    starbench::Image image(80, 60, 1);
    const WorldCoordinates wcs =
        WorldCoordinates::from_pointing({30.0, 45.0}, 80, 60, 3.0, 20.0, false);
    starbench::write_world_coordinates(image.metadata(), wcs);
    starbench::ParameterSet parameters = crop->default_parameters();
    parameters.set("left", std::int64_t{10});
    parameters.set("top", std::int64_t{7});
    parameters.set("width", std::int64_t{40});
    parameters.set("height", std::int64_t{30});
    crop->apply(image, parameters);
    const auto after = starbench::read_world_coordinates(image.metadata()).solution;
    REQUIRE(after);
    CHECK(arcsec(after->pixel_to_sky({5.5, 3.5}), wcs.pixel_to_sky({15.5, 10.5})) < 1e-9);
}

TEST_CASE("Reversing the rows keeps the solution on the sky", "[world_coordinates]") {
    WorldCoordinates wcs = distorted_solution();
    SipPolynomial ap(2);
    ap.set_coefficient(2, 0, -2.5e-6);
    ap.set_coefficient(0, 1, 1e-7);
    SipPolynomial bp(2);
    bp.set_coefficient(1, 1, -1.9e-6);
    bp.set_coefficient(0, 2, 2.2e-6);
    wcs.distortion.ap = ap;
    wcs.distortion.bp = bp;
    constexpr std::size_t height = 3000;
    const WorldCoordinates reversed = starbench::with_rows_reversed(wcs, height);
    CHECK(reversed.mirrored() != wcs.mirrored());
    CHECK(starbench::with_rows_reversed(reversed, height) == wcs);
    for (const PixelPosition pixel : {PixelPosition{0.5, 0.5}, PixelPosition{4000.0, 10.0},
                                      PixelPosition{120.0, 2999.5}, PixelPosition{2011.25, 7.0}}) {
        const PixelPosition flipped{pixel.x, static_cast<double>(height) - pixel.y};
        CHECK(arcsec(reversed.pixel_to_sky(flipped), wcs.pixel_to_sky(pixel)) < 1e-9);
        const auto back = reversed.sky_to_pixel(wcs.pixel_to_sky(pixel));
        REQUIRE(back);
        CHECK(std::hypot(back->x - flipped.x, back->y - flipped.y) < 1e-6);
        // AP and BP stay the starting point of the inverse: the first guess is as good.
        const double u = pixel.x - wcs.reference_pixel.x;
        const double v = pixel.y - wcs.reference_pixel.y;
        CHECK(reversed.distortion.ap(u, -v) == Catch::Approx(wcs.distortion.ap(u, v)));
        CHECK(reversed.distortion.bp(u, -v) == Catch::Approx(-wcs.distortion.bp(u, v)));
    }
}

namespace {

/// Saves the image as FITS and marks the file as stored bottom-up, as if another program had
/// written its rows from the bottom: the same bytes, read in the other order.
std::filesystem::path bottom_up_file(const starbench::Image& image,
                                     const std::filesystem::path& path) {
    starbench::save_image(image, path);
    std::string bytes = starbench::test::read_file(path);
    const auto at = bytes.find("ROWORDER= 'TOP-DOWN'");
    REQUIRE(at != std::string::npos);
    std::string record = "ROWORDER= 'BOTTOM-UP'";
    record.resize(80, ' ');
    bytes.replace(at, 80, record);
    starbench::test::write_file(path, bytes);
    return path;
}

} // namespace

TEST_CASE("A bottom-up FITS file's solution follows its rows", "[world_coordinates][fits]") {
    const auto directory = starbench::test::fresh_directory("world_coordinates_bottom_up");
    starbench::Image image(64, 48, 1);
    for (std::size_t y = 0; y < 48; ++y) {
        for (std::size_t x = 0; x < 64; ++x) {
            image.at(x, y) = static_cast<float>(y * 64 + x) / 4096.0F;
        }
    }
    image.metadata().keywords.push_back({"OBJECT", std::string("NGC 7000"), ""});
    WorldCoordinates stored = distorted_solution();
    stored.reference_pixel = {30.5, 20.25};
    starbench::write_world_coordinates(image.metadata(), stored);
    const auto path = bottom_up_file(image, directory / "bottom_up.fits");

    const starbench::Image loaded = starbench::load_image(path);
    // The rows are reversed, and the sky with them: the pixel that was stored at (x, y) shows
    // at (x, 48 - y) and looks at the same sky position.
    CHECK(loaded.at(3, 47) == image.at(3, 0));
    const auto reading = starbench::read_world_coordinates(loaded.metadata());
    REQUIRE(reading.solution);
    CHECK(*reading.solution == starbench::with_rows_reversed(stored, 48));
    CHECK(arcsec(reading.solution->pixel_to_sky({3.5, 47.5}), stored.pixel_to_sky({3.5, 0.5})) <
          1e-9);
    CHECK(keyword(loaded.metadata(), "OBJECT") != nullptr);
    CHECK(starbench::inspect_image(path).metadata == loaded.metadata());

    // Saved again, the file is top-down and the solution is written as it is.
    for (const char* name : {"again.fits", "again.xisf"}) {
        const auto again = directory / name;
        const auto format = starbench::format_from_extension(again);
        REQUIRE(format);
        if (!starbench::format_available(*format)) {
            continue;
        }
        starbench::save_image(loaded, again);
        const auto reloaded =
            starbench::read_world_coordinates(starbench::load_image(again).metadata());
        INFO(name);
        REQUIRE(reloaded.solution);
        CHECK(*reloaded.solution == *reading.solution);
    }

    // World coordinates that cannot be read cannot be reversed either; they are dropped.
    starbench::Image other(8, 6, 1);
    other.metadata().keywords = {{"CTYPE1", std::string("RA---SIN"), ""},
                                 {"CTYPE2", std::string("DEC--SIN"), ""},
                                 {"CRPIX2", 1.0, ""},
                                 {"OBJECT", std::string("M 31"), ""}};
    const auto unread = starbench::load_image(bottom_up_file(other, directory / "sin.fits"));
    CHECK(keyword(unread.metadata(), "CTYPE1") == nullptr);
    CHECK(keyword(unread.metadata(), "CRPIX2") == nullptr);
    CHECK(keyword(unread.metadata(), "OBJECT") != nullptr);
}

namespace {

/// A distorted solution with AP and BP, for an image of 4000 x 3000 pixels.
WorldCoordinates distorted_solution_with_inverse() {
    WorldCoordinates wcs = distorted_solution();
    SipPolynomial ap(2);
    ap.set_coefficient(2, 0, -2.5e-6);
    ap.set_coefficient(1, 1, 1.2e-6);
    SipPolynomial bp(2);
    bp.set_coefficient(1, 1, -1.9e-6);
    bp.set_coefficient(0, 2, 2.2e-6);
    wcs.distortion.ap = ap;
    wcs.distortion.bp = bp;
    return wcs;
}

/// Sky positions spread over an image of the size, as the solution gives them.
std::vector<SkyPosition> sky_over(const WorldCoordinates& wcs, double width, double height) {
    std::vector<SkyPosition> positions;
    for (double fy : {0.0, 0.13, 0.5, 0.77, 1.0}) {
        for (double fx : {0.0, 0.31, 0.5, 0.9, 1.0}) {
            positions.push_back(wcs.pixel_to_sky({fx * width, fy * height}));
        }
    }
    return positions;
}

/// The largest distance in pixels between where the solution after a map puts the sky positions
/// and the map of where the solution before puts them.
double moved_error(const WorldCoordinates& before, const WorldCoordinates& after,
                   const std::array<double, 4>& l, const PixelPosition& o,
                   const std::vector<SkyPosition>& sky) {
    double largest = 0.0;
    for (const SkyPosition& position : sky) {
        const auto p = before.sky_to_pixel(position);
        const auto q = after.sky_to_pixel(position);
        REQUIRE(p);
        REQUIRE(q);
        const PixelPosition expected{l[0] * p->x + l[1] * p->y + o.x,
                                     l[2] * p->x + l[3] * p->y + o.y};
        largest = std::max(largest, std::hypot(q->x - expected.x, q->y - expected.y));
    }
    return largest;
}

} // namespace

TEST_CASE("Moving the pixels keeps the solution on the sky", "[world_coordinates]") {
    const WorldCoordinates wcs = distorted_solution_with_inverse();
    const std::vector<SkyPosition> sky = sky_over(wcs, 4000.0, 3000.0);
    const double turn = 33.0 * degree;
    struct Map {
        const char* name;
        std::array<double, 4> l;
        PixelPosition o;
    };
    const std::vector<Map> maps{
        {"a crop by a fraction of a pixel", {1.0, 0.0, 0.0, 1.0}, {-120.25, -37.5}},
        {"a flip about the vertical axis", {-1.0, 0.0, 0.0, 1.0}, {4000.0, 0.0}},
        {"a flip about the horizontal axis", {1.0, 0.0, 0.0, -1.0}, {0.0, 3000.0}},
        {"a quarter turn clockwise", {0.0, -1.0, 1.0, 0.0}, {3000.0, 0.0}},
        {"half a turn", {-1.0, 0.0, 0.0, -1.0}, {4000.0, 3000.0}},
        {"binning by 2", {0.5, 0.0, 0.0, 0.5}, {0.0, 0.0}},
        {"a turn of 33 degrees with scales and a flip",
         {std::cos(turn) * -0.7, -std::sin(turn) * 1.3, std::sin(turn) * -0.7,
          std::cos(turn) * 1.3},
         {812.5, -233.0}},
    };
    for (const Map& map : maps) {
        CAPTURE(map.name);
        const WorldCoordinates moved = starbench::with_pixels_moved(wcs, map.l, map.o);
        CHECK(moved.valid());
        CHECK(moved_error(wcs, moved, map.l, map.o, sky) < 1e-6);
        // The distortion is still a polynomial of the same order.
        CHECK(moved.distortion.a.order() == 3);
        CHECK(moved.distortion.ap.order() == 2);
        // The first guess of the inverse is as good as before: AP and BP moved as well.
        const PixelPosition pixel{1234.0, 2345.0};
        const double u = pixel.x - wcs.reference_pixel.x;
        const double v = pixel.y - wcs.reference_pixel.y;
        const double u2 = map.l[0] * u + map.l[1] * v;
        const double v2 = map.l[2] * u + map.l[3] * v;
        CHECK(moved.distortion.ap(u2, v2) ==
              Catch::Approx(map.l[0] * wcs.distortion.ap(u, v) + map.l[1] * wcs.distortion.bp(u, v))
                  .margin(1e-12));
    }
    // A flip of the rows is the same as with_rows_reversed, up to rounding.
    const WorldCoordinates flipped =
        starbench::with_pixels_moved(wcs, {1.0, 0.0, 0.0, -1.0}, {0.0, 3000.0});
    CHECK(flipped == starbench::with_rows_reversed(wcs, 3000));
    // Flips and quarter turns are exact: four quarter turns give the solution back, bit for bit.
    WorldCoordinates turned = wcs;
    for (int i = 0; i < 4; ++i) {
        turned = starbench::with_pixels_moved(turned, {0.0, -1.0, 1.0, 0.0}, {3000.0, 0.0});
    }
    CHECK(turned.matrix == wcs.matrix);
    CHECK(turned.distortion == wcs.distortion);
    CHECK_THROWS_AS(starbench::with_pixels_moved(wcs, {1.0, 2.0, 2.0, 4.0}, {0.0, 0.0}),
                    std::invalid_argument);
}

TEST_CASE("Crop moves the reference pixel of a distorted solution exactly", "[world_coordinates]") {
    const starbench::Process* crop = starbench::find_process("crop");
    REQUIRE(crop != nullptr);
    starbench::Image image(400, 300, 1);
    WorldCoordinates wcs = distorted_solution_with_inverse();
    wcs.reference_pixel = {211.25, 103.75};
    starbench::write_world_coordinates(image.metadata(), wcs);
    const std::vector<SkyPosition> sky = sky_over(wcs, 400.0, 300.0);
    starbench::ParameterSet parameters = crop->default_parameters();
    parameters.set("left", std::int64_t{37});
    parameters.set("top", std::int64_t{120});
    parameters.set("width", std::int64_t{250});
    parameters.set("height", std::int64_t{150});
    crop->apply(image, parameters);
    const auto after = starbench::read_world_coordinates(image.metadata()).solution;
    REQUIRE(after);
    CHECK(after->distortion == wcs.distortion);
    CHECK(moved_error(wcs, *after, {1.0, 0.0, 0.0, 1.0}, {-37.0, -120.0}, sky) < 1e-6);
}

TEST_CASE("Transforming the only pixel layer moves the solution; one of several removes it",
          "[world_coordinates][document]") {
    starbench::Image image(400, 300, 1);
    image.metadata().keywords.push_back({"OBJECT", std::string("M 101"), ""});
    WorldCoordinates wcs = distorted_solution_with_inverse();
    wcs.reference_pixel = {180.0, 140.5};
    starbench::write_world_coordinates(image.metadata(), wcs);
    const std::vector<SkyPosition> sky = sky_over(wcs, 400.0, 300.0);
    starbench::Document document(image);
    const starbench::LayerId layer = document.layer_ids().front();
    const auto solution = [&] { return starbench::read_world_coordinates(document.metadata()); };

    // Each transform is checked against the map T of layer_transform.h.
    const auto check_moved = [&](const starbench::LayerTransform& transform) {
        const WorldCoordinates before = *solution().solution;
        REQUIRE(document.transform_layer(layer, transform, starbench::Interpolation::nearest));
        const auto after = solution().solution;
        REQUIRE(after);
        const starbench::ShapePoint o = starbench::transform_point(transform, {0.0, 0.0}, 400, 300);
        const starbench::ShapePoint x = starbench::transform_point(transform, {1.0, 0.0}, 400, 300);
        const starbench::ShapePoint y = starbench::transform_point(transform, {0.0, 1.0}, 400, 300);
        CHECK(moved_error(before, *after, {x.x - o.x, y.x - o.x, x.y - o.y, y.y - o.y}, {o.x, o.y},
                          sky) < 1e-6);
    };
    check_moved(starbench::LayerTransform::flip(false));
    check_moved(starbench::LayerTransform::flip(true));
    check_moved(starbench::LayerTransform::rotation_by(90.0));
    check_moved(starbench::LayerTransform::translation(12.5, -7.0));
    starbench::LayerTransform free;
    free.rotation = 17.0;
    free.scale_x = 0.8;
    free.scale_y = 1.1;
    free.dx = 3.0;
    free.pivot = starbench::ShapePoint{100.0, 50.0};
    check_moved(free);
    CHECK(keyword(document.metadata(), "OBJECT") != nullptr);
    CHECK(document.history().back().kind == starbench::StepKind::transform_layer);

    // With a second pixel layer, the transformed one no longer lies where the solution says
    // while the other still does: the solution goes, with the transform.
    document.add_pixel_layer(starbench::Image(400, 300, 1), "Other", 1);
    REQUIRE(document.transform_layer(layer, starbench::LayerTransform::flip(false)));
    CHECK_FALSE(solution().solution);
    CHECK(keyword(document.metadata(), "CTYPE1") == nullptr);
    CHECK(keyword(document.metadata(), "OBJECT") != nullptr);
    document.undo();
    CHECK(solution().solution);

    // World coordinate keywords that cannot be read cannot be moved: they go as well.
    starbench::Image other(40, 30, 1);
    other.metadata().keywords = {{"CTYPE1", std::string("RA---SIN"), ""},
                                 {"CTYPE2", std::string("DEC--SIN"), ""},
                                 {"OBJECT", std::string("M 31"), ""}};
    starbench::Document unread(other);
    REQUIRE(
        unread.transform_layer(unread.layer_ids().front(), starbench::LayerTransform::flip(true)));
    CHECK(keyword(unread.metadata(), "CTYPE1") == nullptr);
    CHECK(keyword(unread.metadata(), "OBJECT") != nullptr);
}

TEST_CASE("The approximate pointing comes from acquisition keywords", "[world_coordinates]") {
    SECTION("RA and DEC in degrees, focal length and pixel size") {
        ImageMetadata metadata;
        metadata.keywords = {{"RA", 83.82208, ""},
                             {"DEC", -5.39111, ""},
                             {"FOCALLEN", std::int64_t{530}, ""},
                             {"XPIXSZ", 3.76, ""},
                             {"XBINNING", std::int64_t{1}, ""},
                             {"DATE-OBS", std::string("2024-01-15T21:30:00.000"), ""}};
        const ApproximatePointing pointing = starbench::approximate_pointing(metadata);
        REQUIRE(pointing.centre);
        CHECK(pointing.centre->ra == 83.82208);
        CHECK(pointing.centre->dec == -5.39111);
        CHECK(pointing.centre_keywords == "RA/DEC");
        REQUIRE(pointing.pixel_scale);
        CHECK(*pointing.pixel_scale == Catch::Approx(206.264806247 * 3.76 / 530.0));
        REQUIRE(pointing.epoch);
        // 2024-01-15 21:30 is JD 2460325.395833.
        CHECK(*pointing.epoch ==
              Catch::Approx(2000.0 + (2460325.3958333 - 2451545.0) / 365.25).epsilon(1e-10));
    }
    SECTION("OBJCTRA and OBJCTDEC in sexagesimal form") {
        ImageMetadata metadata;
        metadata.keywords = {{"OBJCTRA", std::string("05 35 17.30"), ""},
                             {"OBJCTDEC", std::string("-05 23 28.0"), ""},
                             {"XBINNING", std::int64_t{2}, ""}};
        const ApproximatePointing pointing = starbench::approximate_pointing(metadata);
        REQUIRE(pointing.centre);
        CHECK(pointing.centre->ra == Catch::Approx((5.0 + 35.0 / 60 + 17.3 / 3600) * 15.0));
        CHECK(pointing.centre->dec == Catch::Approx(-(5.0 + 23.0 / 60 + 28.0 / 3600)));
        CHECK(pointing.centre_keywords == "OBJCTRA/OBJCTDEC");
        CHECK(pointing.binning == 2.0);
        CHECK_FALSE(pointing.pixel_scale);
        CHECK_FALSE(pointing.epoch);
    }
    SECTION("RA as sexagesimal text is in hours") {
        ImageMetadata metadata;
        metadata.keywords = {{"RA", std::string("12:00:00"), ""},
                             {"DEC", std::string("+45:30:00"), ""}};
        const auto pointing = starbench::approximate_pointing(metadata);
        REQUIRE(pointing.centre);
        CHECK(pointing.centre->ra == 180.0);
        CHECK(pointing.centre->dec == 45.5);
    }
    SECTION("Nothing usable") {
        ImageMetadata metadata;
        metadata.keywords = {{"RA", std::string("unknown"), ""}, {"DEC", 95.0, ""}};
        const auto pointing = starbench::approximate_pointing(metadata);
        CHECK_FALSE(pointing.centre);
        CHECK(pointing.binning == 1.0);
        CHECK(pointing.binning_keyword.empty());
        CHECK_FALSE(pointing.pixel_scale);
        CHECK(pointing.scale_keywords.empty());
    }
    SECTION("The reference point of a solution, PIXSIZE1 and the keyword names") {
        ImageMetadata metadata;
        metadata.keywords = {{"CTYPE1", std::string("RA---TAN"), ""},
                             {"CTYPE2", std::string("DEC--TAN"), ""},
                             {"CRVAL1", 210.8, ""},
                             {"CRVAL2", 54.3, ""},
                             {"FOCALLEN", 800.0, ""},
                             {"PIXSIZE1", 4.63, ""},
                             {"XBINNING", std::int64_t{2}, ""}};
        const auto pointing = starbench::approximate_pointing(metadata);
        REQUIRE(pointing.centre);
        CHECK(pointing.centre->ra == 210.8);
        CHECK(pointing.centre->dec == 54.3);
        CHECK(pointing.centre_keywords == "CRVAL1/CRVAL2");
        REQUIRE(pointing.pixel_scale);
        CHECK(*pointing.pixel_scale == Catch::Approx(206.264806247 * 4.63 / 800.0));
        CHECK(pointing.scale_keywords == "FOCALLEN/PIXSIZE1");
        CHECK(pointing.binning_keyword == "XBINNING");
        // A position from RA and DEC wins over the reference point.
        metadata.keywords.push_back({"RA", 211.0, ""});
        metadata.keywords.push_back({"DEC", 54.0, ""});
        CHECK(starbench::approximate_pointing(metadata).centre_keywords == "RA/DEC");
    }
    SECTION("CRVAL without celestial axes is no position") {
        ImageMetadata metadata;
        metadata.keywords = {
            {"CTYPE1", std::string("LINEAR"), ""}, {"CRVAL1", 210.8, ""}, {"CRVAL2", 54.3, ""}};
        CHECK_FALSE(starbench::approximate_pointing(metadata).centre);
    }
    SECTION("YPIXSZ when there is no XPIXSZ") {
        ImageMetadata metadata;
        metadata.keywords = {{"FOCALLEN", 400.0, ""}, {"YPIXSZ", 3.76, ""}};
        const auto pointing = starbench::approximate_pointing(metadata);
        REQUIRE(pointing.pixel_scale);
        CHECK(*pointing.pixel_scale == Catch::Approx(206.264806247 * 3.76 / 400.0));
        CHECK(pointing.scale_keywords == "FOCALLEN/YPIXSZ");
    }
    SECTION("The scale itself: PIXSCALE, else SCALE") {
        ImageMetadata metadata;
        metadata.keywords = {{"SCALE", 2.5, ""}, {"XBINNING", std::int64_t{2}, ""}};
        auto pointing = starbench::approximate_pointing(metadata);
        REQUIRE(pointing.pixel_scale);
        CHECK(*pointing.pixel_scale == 2.5);
        CHECK(pointing.scale_keywords == "SCALE");
        metadata.keywords.push_back({"PIXSCALE", 1.25, ""});
        pointing = starbench::approximate_pointing(metadata);
        CHECK(*pointing.pixel_scale == 1.25);
        CHECK(pointing.scale_keywords == "PIXSCALE");
        // Focal length and pixel size win over both.
        metadata.keywords.push_back({"FOCALLEN", 1000.0, ""});
        metadata.keywords.push_back({"XPIXSZ", 5.0, ""});
        CHECK(starbench::approximate_pointing(metadata).scale_keywords == "FOCALLEN/XPIXSZ");
        // A value outside 0.01 to 3600 is no scale.
        ImageMetadata odd;
        odd.keywords = {{"SCALE", 0.0, ""}};
        CHECK_FALSE(starbench::approximate_pointing(odd).pixel_scale);
        // So it is with one from the optics: a focal length that no optics has.
        odd.keywords = {{"FOCALLEN", 0.0001, ""}, {"XPIXSZ", 5.0, ""}};
        pointing = starbench::approximate_pointing(odd);
        CHECK_FALSE(pointing.pixel_scale);
        CHECK(pointing.scale_keywords.empty());
        CHECK(pointing.focal_length == 0.0001);
        odd.keywords.push_back({"PIXSCALE", 1.25, ""});
        CHECK(starbench::approximate_pointing(odd).pixel_scale == 1.25);
        CHECK(starbench::approximate_pointing(odd).scale_keywords == "PIXSCALE");
    }
}

TEST_CASE("Dates, epochs and sexagesimal values", "[world_coordinates]") {
    using starbench::julian_year_of_date;
    CHECK(julian_year_of_date("2000-01-01T12:00:00") == 2000.0);
    CHECK(julian_year_of_date("2016-01-01T12:00:00") == 2016.0);
    CHECK(*julian_year_of_date("2000-01-01") == Catch::Approx(2000.0 - 0.5 / 365.25));
    CHECK(*julian_year_of_date("2023-08-12T03:14:15.5") ==
          Catch::Approx(2000.0 + (2460168.6349016 - 2451545.0) / 365.25).epsilon(1e-11));
    CHECK(julian_year_of_date("2000-02-29"));
    CHECK_FALSE(julian_year_of_date("1900-02-29"));
    CHECK_FALSE(julian_year_of_date("2024-02-30T12:00:00"));
    CHECK_FALSE(julian_year_of_date("2023-04-31"));
    CHECK_FALSE(julian_year_of_date("2023-13-01"));
    CHECK_FALSE(julian_year_of_date("12/08/2023"));
    CHECK_FALSE(julian_year_of_date("2023-08-12T25:00:00"));

    ImageMetadata metadata;
    metadata.keywords = {{"MJD-OBS", 51544.5, ""}};
    CHECK(starbench::observation_epoch(metadata) == 2000.0);
    metadata.keywords.push_back({"DATE-OBS", std::string("2016-01-01T12:00:00"), ""});
    CHECK(starbench::observation_epoch(metadata) == 2016.0);

    using starbench::parse_sexagesimal;
    CHECK(parse_sexagesimal("05 35 17.3") == Catch::Approx(5.0 + 35.0 / 60 + 17.3 / 3600));
    CHECK(parse_sexagesimal("-00:30:00") == -0.5);
    CHECK(parse_sexagesimal("+41d16m09s") == Catch::Approx(41.0 + 16.0 / 60 + 9.0 / 3600));
    CHECK(parse_sexagesimal("12h30m") == 12.5);
    CHECK(parse_sexagesimal("83.5") == 83.5);
    CHECK_FALSE(parse_sexagesimal("05 61 00"));
    CHECK_FALSE(parse_sexagesimal("5.5 30 00"));
    CHECK_FALSE(parse_sexagesimal("abc"));
    CHECK_FALSE(parse_sexagesimal(""));
}
