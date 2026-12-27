// SPDX-License-Identifier: GPL-3.0-or-later

// Reading ICC colour profiles (starbench/colour_profile.h, io/matrix_profile.h): what counts as
// sRGB, as convertible and as neither, the tone curves, the name, and profiles that were cut or
// made to mislead the reader. The profiles are built by colour_profile_support.h.

#include "colour_profile_support.h"
#include "test_support.h"

#include "io/icc_profile.h"
#include "io/matrix_profile.h"

#include <starbench/colour_profile.h>
#include <starbench/image.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ColourProfile;
using starbench::ColourProfileKind;
using starbench::ColourProfileProblem;
using starbench::read_colour_profile;
using starbench::detail::read_matrix_profile;
using starbench::detail::ToneCurve;
using namespace starbench::test;

namespace {

ColourProfile read(const ProfileParts& parts) { return read_colour_profile(profile_bytes(parts)); }

/// The curve of sRGB (IEC 61966-2-1), written out here.
double decode(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }

/// A table of the curve of sRGB with shift(v) added to the encoded value.
std::string srgb_table(std::size_t entries, const std::function<double(double)>& shift = {}) {
    std::vector<double> values(entries);
    for (std::size_t i = 0; i < entries; ++i) {
        const double v = static_cast<double>(i) / static_cast<double>(entries - 1);
        values[i] = std::clamp(decode(v + (shift ? shift(v) : 0.0)), 0.0, 1.0);
    }
    return table_curve(values);
}

/// A table that rises evenly from 0 to 1.
std::vector<double> rising(std::size_t entries) {
    std::vector<double> values(entries);
    for (std::size_t i = 0; i < entries; ++i) {
        values[i] = static_cast<double>(i) / static_cast<double>(entries - 1);
    }
    return values;
}

/// The red tone curve of a profile whose three curves are this one.
ToneCurve curve_of(const std::string& curve) {
    const auto reading =
        read_matrix_profile(profile_bytes(matrix_profile("Test", adobe_rgb_colorants, curve)));
    REQUIRE(reading.matrix);
    return reading.matrix->curves[0];
}

ColourProfile with_curve(const std::string& curve) {
    return read(matrix_profile("Test", adobe_rgb_colorants, curve));
}

void set_u32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes.at(offset + i) = static_cast<std::byte>((value >> (24 - 8 * i)) & 0xFFU);
    }
}

/// Where the entry of a tag stands in the tag table, by its place in the parts.
std::size_t tag_entry(const ProfileParts& parts, const std::string& signature) {
    for (std::size_t i = 0; i < parts.tags.size(); ++i) {
        if (parts.tags[i].first == signature) {
            return 132 + 12 * i;
        }
    }
    FAIL("the profile has no tag " << signature);
    return 0;
}

} // namespace

TEST_CASE("colour profiles of other colour spaces are convertible and tell their names",
          "[colour_profile]") {
    // Version 2 with desc and curv, and version 4 with mluc and para.
    for (const auto& [parts, name] :
         {std::pair{adobe_rgb(), "Adobe RGB (1998)"}, std::pair{display_p3(), "Display P3"},
          std::pair{prophoto_rgb(), "ProPhoto RGB"}}) {
        CAPTURE(name);
        const ColourProfile profile = read(parts);
        CHECK(profile.kind == ColourProfileKind::convertible);
        CHECK(profile.name == name);
        CHECK(profile.problem == ColourProfileProblem::none);
        CHECK(profile.reason.empty());
    }
}

TEST_CASE("a colour profile is sRGB by its numbers, never by its name", "[colour_profile]") {
    // The engine's own.
    const ColourProfile own = read_colour_profile(
        starbench::detail::icc_profile(starbench::detail::IccProfileKind::srgb));
    CHECK(own.kind == ColourProfileKind::srgb);
    CHECK(own.name == "sRGB (IEC 61966-2-1)");
    // Published numbers, with the curve as a formula and as tables of several lengths.
    CHECK(read(matrix_profile("x", srgb_colorants, srgb_formula_curve())).kind ==
          ColourProfileKind::srgb);
    for (const std::size_t entries : {256U, 1024U, 4096U}) {
        CAPTURE(entries);
        CHECK(read(matrix_profile("x", srgb_colorants, srgb_table(entries))).kind ==
              ColourProfileKind::srgb);
    }
    // sRGB under a misleading name, and a foreign profile that calls itself sRGB.
    const ColourProfile misnamed =
        read(matrix_profile("Adobe RGB (1998)", srgb_colorants, srgb_formula_curve()));
    CHECK(misnamed.kind == ColourProfileKind::srgb);
    CHECK(misnamed.name == "Adobe RGB (1998)");
    const ColourProfile pretender =
        read(matrix_profile("sRGB IEC61966-2.1", adobe_rgb_colorants, gamma_curve(563)));
    CHECK(pretender.kind == ColourProfileKind::convertible);
    CHECK(pretender.name == "sRGB IEC61966-2.1");
    // One of the two alone is not enough: the colorants of sRGB with a power of 2.2 (8.5 / 255
    // from the curve of sRGB), and the curve of sRGB with the colorants of Display P3.
    CHECK(read(matrix_profile("sRGB", srgb_colorants, gamma_curve(563))).kind ==
          ColourProfileKind::convertible);
    CHECK(read(display_p3()).kind == ColourProfileKind::convertible);
}

TEST_CASE("a colour profile is sRGB up to a limit in each colorant number", "[colour_profile]") {
    // The colorants of sRGB computed with numpy from the primaries and the white of
    // IEC 61966-2-1 and the Bradford matrix, apart from the engine.
    constexpr Colorants exact{{{0.43604125, 0.38511291, 0.14304584},
                               {0.22248454, 0.71690508, 0.06061038},
                               {0.01392019, 0.09706724, 0.71391257}}};
    const auto kind_with = [](const Colorants& colorants) {
        return read(matrix_profile("Test", colorants, srgb_formula_curve())).kind;
    };
    CHECK(kind_with(exact) == ColourProfileKind::srgb);
    // The limit is 0.002; the numbers of a profile are rounded to 1 / 65536 = 0.000015.
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            for (const double sign : {-1.0, 1.0}) {
                CAPTURE(r, c, sign);
                Colorants near = exact;
                near[r][c] += sign * 0.00195;
                CHECK(kind_with(near) == ColourProfileKind::srgb);
                Colorants far = exact;
                far[r][c] += sign * 0.00205;
                CHECK(kind_with(far) == ColourProfileKind::convertible);
            }
        }
    }
    // As sRGB profiles in use differ: every number off by 0.0004, in changing directions. Judged
    // by the converted colours such a profile would fail, since the encoding multiplies a
    // difference near black by 12.92.
    Colorants rounded = exact;
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            rounded[r][c] += (r + c) % 2 == 0 ? 0.0004 : -0.0004;
        }
    }
    CHECK(kind_with(rounded) == ColourProfileKind::srgb);
    CHECK(read(matrix_profile("Test", rounded, srgb_table(1024))).kind == ColourProfileKind::srgb);
}

TEST_CASE("a colour profile is sRGB up to a limit in each tone curve", "[colour_profile]") {
    // Tables of the curve of sRGB shifted by up to the given share of 1 / 255 in the encoded
    // value, the most at one half.
    const auto shifted = [](double share) {
        return srgb_table(
            1024, [share](double v) { return share / 255.0 * std::sin(std::numbers::pi * v); });
    };
    const auto kind_with = [](const std::string& curve) {
        return read(matrix_profile("Test", srgb_colorants, curve)).kind;
    };
    CHECK(kind_with(shifted(0.0)) == ColourProfileKind::srgb);
    for (const double sign : {-1.0, 1.0}) {
        CAPTURE(sign);
        CHECK(kind_with(shifted(sign * 0.97)) == ColourProfileKind::srgb);
        CHECK(kind_with(shifted(sign * 1.03)) == ColourProfileKind::convertible);
    }
    // Every channel counts.
    for (const char* tag : {"rTRC", "gTRC", "bTRC"}) {
        CAPTURE(tag);
        ProfileParts parts = matrix_profile("Test", srgb_colorants, srgb_formula_curve());
        CHECK(read(parts.set(tag, shifted(0.97))).kind == ColourProfileKind::srgb);
        CHECK(read(parts.set(tag, shifted(1.03))).kind == ColourProfileKind::convertible);
    }
    // Between the entries of a table: nine entries lie on the curve of sRGB, but the straight
    // lines between them do not. Half way up the first, at 1 / 16, the light is
    // decode(1 / 8) / 2 = 0.0072, encoded 0.085 instead of 0.0625.
    CHECK(kind_with(srgb_table(9)) == ColourProfileKind::convertible);
}

TEST_CASE("the tone curves of colour profiles give the values of their definitions",
          "[colour_profile]") {
    // The expected numbers were computed with Python from the formulas of ICC.1:2022, 10.6 and
    // table 68, with the parameters rounded to 1 / 65536 as a profile stores them.
    SECTION("no entry is the identity") {
        const ToneCurve curve = curve_of(identity_curve());
        for (const double v : {-0.5, 0.0, 0.25, 1.0, 1.5}) {
            CHECK_THAT(curve(v), WithinAbs(v, 1e-15));
        }
    }
    SECTION("one entry is a power") {
        const ToneCurve curve = curve_of(gamma_curve(563));
        CHECK(curve(0.0) == 0.0);
        CHECK(curve(1.0) == 1.0);
        CHECK_THAT(curve(0.5), WithinAbs(0.21775552814, 1e-10));
        // Below 0 by symmetry, above 1 as the formula goes on.
        CHECK_THAT(curve(-0.5), WithinAbs(-0.21775552814, 1e-10));
        CHECK_THAT(curve(1.5), WithinAbs(2.43928867026, 1e-10));
    }
    SECTION("more entries are a table with straight lines") {
        const ToneCurve curve = curve_of(table_curve({0.0, 0.2, 1.0}));
        CHECK_THAT(curve(0.25), WithinAbs(0.1, 1e-12));
        CHECK_THAT(curve(0.5), WithinAbs(0.2, 1e-12));
        CHECK_THAT(curve(0.75), WithinAbs(0.6, 1e-12));
        CHECK(curve(1.0) == 1.0);
        CHECK_THAT(curve(-0.75), WithinAbs(-0.6, 1e-12));
        // The line of the last segment, slope 0.8 / 0.5.
        CHECK_THAT(curve(1.5), WithinAbs(1.8, 1e-12));
        // A table that does not start at 0 goes on below 0 without a jump: 2 * 0.2 - 0.6.
        const ToneCurve raised = curve_of(table_curve({0.2, 1.0}));
        CHECK_THAT(raised(0.0), WithinAbs(0.2, 1e-12));
        CHECK_THAT(raised(-0.5), WithinAbs(-0.2, 1e-12));
    }
    SECTION("a long table goes on with the slope of its end, not of its rounding") {
        // v^2 with 65536 entries: a segment is 2 / 65535 high, and its rounding to 1 / 65535
        // could make that anything from 1 to 3. Over the last thirty-second the slope is
        // 2 - 1 / 32.
        std::vector<double> values(65536);
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = std::pow(static_cast<double>(i) / 65535.0, 2.0);
        }
        CHECK_THAT(curve_of(table_curve(values))(2.0), WithinAbs(2.96875, 0.001));
    }
    SECTION("type 0") {
        CHECK_THAT(curve_of(formula_curve(0, {2.0}))(0.5), WithinAbs(0.25, 1e-12));
    }
    SECTION("type 1") {
        const ToneCurve curve = curve_of(formula_curve(1, {2.4, 1.1, -0.1}));
        CHECK_THAT(curve(0.5), WithinAbs(0.14713130299, 1e-10));
        // Below -b / a = 0.0909 it is 0.
        CHECK(curve(0.05) == 0.0);
        CHECK(curve(-0.05) == 0.0);
    }
    SECTION("type 2") {
        const ToneCurve curve = curve_of(formula_curve(2, {2.0, 0.8, 0.1, 0.05}));
        CHECK_THAT(curve(0.5), WithinAbs(0.30001068121, 1e-10));
        // Below -b / a it is c.
        CHECK_THAT(curve_of(formula_curve(2, {2.0, 0.8, -0.2, 0.05}))(0.1),
                   WithinAbs(0.05, 1.0 / 65536.0));
    }
    SECTION("type 3") {
        const ToneCurve curve = curve_of(srgb_formula_curve());
        CHECK_THAT(curve(0.5), WithinAbs(0.21404519269, 1e-10));
        CHECK_THAT(curve(0.02), WithinAbs(0.00154785156, 1e-10));
        CHECK_THAT(curve(-0.02), WithinAbs(-0.00154785156, 1e-10));
        CHECK_THAT(curve(1.5), WithinAbs(2.53713563866, 1e-10));
        CHECK(curve.difference_from_srgb() < 0.0002);
    }
    SECTION("type 4") {
        // g a b c d e f: the power with e above d, the line with f below.
        const ToneCurve curve =
            curve_of(formula_curve(4, {2.2, 0.9, 0.08, 0.2, 0.06, 0.01, 0.005}));
        CHECK_THAT(curve(0.5), WithinAbs(0.25739784431, 1e-10));
        CHECK_THAT(curve(0.05), WithinAbs(0.01500473022, 1e-10));
    }
    SECTION("within 0 to 1 the values stay in 0 to 1") {
        // (1.2 v)^2 passes 1 at 0.83; above 1 it goes on from there: 1 + (1.2 * 1.5)^2 - 1.44.
        const ToneCurve curve = curve_of(formula_curve(1, {2.0, 1.2, 0.0}));
        CHECK(curve(0.9) == 1.0);
        CHECK(curve(1.0) == 1.0);
        CHECK_THAT(curve(1.5), WithinAbs(2.8, 0.0001));
    }
}

TEST_CASE("tone curves that fall, stand still or are of another kind are refused",
          "[colour_profile]") {
    const std::vector<std::pair<const char*, std::string>> curves{
        {"a table that falls once", table_curve({0.0, 0.5, 0.4999, 1.0})},
        {"a table that falls all the way", table_curve({1.0, 0.5, 0.0})},
        {"a table that stands still", table_curve({0.5, 0.5, 0.5})},
        {"a table that is too long", table_curve(rising(65537))},
        {"an exponent of 0", gamma_curve(0)},
        {"a formula with an exponent of 0", formula_curve(0, {0.0})},
        {"a negative exponent", formula_curve(0, {-2.0})},
        {"a formula that falls", formula_curve(1, {2.0, -1.0, 1.0})},
        {"a formula without a slope", formula_curve(1, {2.0, 0.0, 0.5})},
        {"a line that falls", formula_curve(3, {2.4, 0.9479, 0.0521, -0.1, 0.5})},
        {"a line that ends above the power", formula_curve(3, {2.4, 0.9479, 0.0521, 1.0, 0.5})},
        {"a power without a real value", formula_curve(3, {2.4, 1.0, -0.5, 0.0, 0.1})},
        {"a value too large for a number", formula_curve(1, {32767.0, 32767.0, 0.0})},
        {"nothing but white", formula_curve(2, {1.0, 1.0, 0.0, 2.0})},
        {"an unknown function", formula_curve(5, std::vector<double>(10, 1.0))},
        {"no curve", xyz_tag(0.1, 0.2, 0.3)},
    };
    for (const auto& [what, curve] : curves) {
        CAPTURE(what);
        const ColourProfile profile = with_curve(curve);
        CHECK(profile.kind == ColourProfileKind::not_convertible);
        CHECK(profile.problem == ColourProfileProblem::curve);
        CHECK(profile.reason.ends_with('.'));
        CHECK(profile.name == "Test");
    }
    // The longest table that is read.
    CHECK(with_curve(table_curve(rising(65536))).kind == ColourProfileKind::convertible);
}

TEST_CASE("a colour profile has at most 1024 tags", "[colour_profile]") {
    // The profile is complete either way; the tags after its own share their data.
    ProfileParts parts = adobe_rgb();
    for (std::size_t i = 0; parts.tags.size() < 1024; ++i) {
        std::string signature = std::to_string(i);
        signature.insert(0, 4 - signature.size(), 'x');
        parts.set(signature, text_tag("one more"));
    }
    CHECK(read(parts).kind == ColourProfileKind::convertible);
    parts.set("last", text_tag("one more"));
    REQUIRE(parts.tags.size() == 1025);
    CHECK(read(parts).problem == ColourProfileProblem::damaged);
}

TEST_CASE("the matrix of a colour profile is freed of rounding only where white is white",
          "[colour_profile]") {
    // The largest distance of the sum of a row from 1.
    const auto off = [](const Colorants& colorants, const std::string& red) {
        ProfileParts parts = matrix_profile("Test", colorants, identity_curve());
        const auto reading = read_matrix_profile(profile_bytes(parts.set("rTRC", red)));
        REQUIRE(reading.matrix);
        double largest = 0.0;
        for (const auto& row : starbench::detail::linear_to_srgb(*reading.matrix)) {
            largest = std::max(largest, std::abs(row[0] + row[1] + row[2] - 1.0));
        }
        return largest;
    };
    const auto ending_at = [](double last) { return table_curve({0.0, last / 65535.0}); };
    // The colorants of ROMM RGB add up to D50 but for the rounding of three numbers.
    CHECK(off(prophoto_colorants, identity_curve()) < 1e-12);
    CHECK(off(prophoto_colorants, srgb_formula_curve()) < 1e-12);
    // A curve may end 4 / 65536 from 1, which is a little less than four steps of a table.
    CHECK(off(prophoto_colorants, ending_at(65532)) < 1e-12);
    CHECK(off(prophoto_colorants, ending_at(65531)) > 1e-7);
    // Formulas that end 3 / 65536 and 5 / 65536 lower.
    CHECK(off(prophoto_colorants, formula_curve(1, {1.0, 1.0 - 3.0 / 65536.0, 0.0})) < 1e-12);
    CHECK(off(prophoto_colorants, formula_curve(1, {1.0, 1.0 - 5.0 / 65536.0, 0.0})) > 1e-7);
    // The sum of the colorants may lie 0.001 from D50.
    Colorants near = prophoto_colorants;
    near[0][0] += 0.0009;
    CHECK(off(near, identity_curve()) < 1e-12);
    Colorants far = prophoto_colorants;
    far[0][0] += 0.0011;
    CHECK(off(far, identity_curve()) > 0.001);
}

TEST_CASE("colour profiles that Starbench cannot convert say why", "[colour_profile]") {
    const auto check = [](const ProfileParts& parts, ColourProfileProblem problem,
                          const std::string& words) {
        CAPTURE(words);
        const auto reading = read_matrix_profile(profile_bytes(parts));
        CHECK(reading.profile.kind == ColourProfileKind::not_convertible);
        CHECK(reading.profile.problem == problem);
        CHECK_THAT(reading.profile.reason, ContainsSubstring(words));
        CHECK(reading.profile.name == "Adobe RGB (1998)");
        CHECK_FALSE(reading.matrix);
    };
    // Tables to the connection space, beside the matrix or without it. The numbers of a matrix
    // beside them do not make a profile sRGB either: the tables come first.
    for (const char* tag : {"A2B0", "A2B1", "A2B2", "D2B0", "D2B3"}) {
        CAPTURE(tag);
        ProfileParts tables = adobe_rgb();
        check(tables.set(tag, "mft2"), ColourProfileProblem::tables, "tables");
        ProfileParts srgb =
            matrix_profile("Adobe RGB (1998)", srgb_colorants, srgb_formula_curve());
        check(srgb.set(tag, "mft2"), ColourProfileProblem::tables, "tables");
    }
    // Tables from the connection space alone say nothing about reading the image.
    ProfileParts back = adobe_rgb();
    CHECK(read(back.set("B2A0", "mft2")).kind == ColourProfileKind::convertible);

    for (const auto& [space, words] :
         {std::pair{"CMYK", "CMYK colours, not RGB"}, std::pair{"GRAY", "grey colours, not RGB"},
          std::pair{"Lab ", "L*a*b*"}, std::pair{"6CLR", "other colours than RGB"}}) {
        ProfileParts other = adobe_rgb();
        other.colour_space = space;
        check(other, ColourProfileProblem::colour_space, words);
    }
    ProfileParts lab = adobe_rgb();
    lab.connection_space = "Lab ";
    check(lab, ColourProfileProblem::connection_space, "XYZ");
    for (const char* tag : {"rXYZ", "gXYZ", "bXYZ", "rTRC", "gTRC", "bTRC"}) {
        CAPTURE(tag);
        ProfileParts parts = adobe_rgb();
        check(parts.remove(tag), ColourProfileProblem::incomplete, "lacks");
    }
    ProfileParts newer = adobe_rgb();
    newer.version = 5;
    check(newer, ColourProfileProblem::version, "version 5");
    // Two colorants alike span no space.
    ProfileParts flat = adobe_rgb();
    check(flat.set("gXYZ", xyz_tag(0.60974, 0.31111, 0.01947)), ColourProfileProblem::colorants,
          "colour space");
}

TEST_CASE("bytes that are no colour profile are a damaged one", "[colour_profile]") {
    for (const std::size_t size : {0U, 1U, 3U, 127U, 128U, 131U, 132U, 5000U}) {
        CAPTURE(size);
        const ColourProfile profile =
            read_colour_profile(std::vector<std::byte>(size, std::byte{0x42}));
        CHECK(profile.kind == ColourProfileKind::not_convertible);
        CHECK(profile.problem == ColourProfileProblem::damaged);
        CHECK(profile.name.empty());
    }
}

TEST_CASE("a colour profile cut at any length is a damaged one", "[colour_profile]") {
    ProfileParts table = adobe_rgb();
    for (const char* tag : {"rTRC", "gTRC", "bTRC"}) {
        table.set(tag, srgb_table(33));
    }
    for (const ProfileParts& parts : {adobe_rgb(), display_p3(), table}) {
        const std::vector<std::byte> whole = profile_bytes(parts);
        REQUIRE(read_colour_profile(whole).kind == ColourProfileKind::convertible);
        std::size_t accepted = 0;
        for (std::size_t length = 0; length < whole.size(); ++length) {
            // Bytes of their own, so that a read past the end leaves the allocation.
            const std::vector<std::byte> cut(whole.begin(),
                                             whole.begin() + static_cast<std::ptrdiff_t>(length));
            const ColourProfile profile = read_colour_profile(cut);
            accepted += profile.kind != ColourProfileKind::not_convertible ||
                                profile.problem != ColourProfileProblem::damaged
                            ? 1U
                            : 0U;
        }
        CHECK(accepted == 0);
        // Bytes after the profile are not its own.
        std::vector<std::byte> longer = whole;
        longer.resize(longer.size() + 7, std::byte{0xFF});
        CHECK(read_colour_profile(longer).kind == ColourProfileKind::convertible);
    }
    // The name is still told where it is there.
    std::vector<std::byte> cut = profile_bytes(adobe_rgb());
    cut.resize(cut.size() - 8);
    CHECK(read_colour_profile(cut).name == "Adobe RGB (1998)");
}

TEST_CASE("sizes, offsets and counts made to mislead do not lead out of a colour profile",
          "[colour_profile]") {
    const ProfileParts parts = adobe_rgb();
    const std::vector<std::byte> whole = profile_bytes(parts);
    const auto problem_with = [&](std::size_t offset, std::uint32_t value) {
        std::vector<std::byte> bytes = whole;
        set_u32(bytes, offset, value);
        return read_colour_profile(bytes).problem;
    };
    // The profile's own size, too large and too small.
    CHECK(problem_with(0, 0xFFFFFFFFU) == ColourProfileProblem::damaged);
    CHECK(problem_with(0, 100) == ColourProfileProblem::damaged);
    CHECK(problem_with(0, 132) == ColourProfileProblem::damaged);
    // The number of tags.
    CHECK(problem_with(128, 0xFFFFFFFFU) == ColourProfileProblem::damaged);
    CHECK(problem_with(128, 1000) == ColourProfileProblem::damaged);
    CHECK(problem_with(128, 0) == ColourProfileProblem::incomplete);
    for (const char* tag : {"rXYZ", "bXYZ", "rTRC", "bTRC"}) {
        CAPTURE(tag);
        const std::size_t entry = tag_entry(parts, tag);
        // Offsets and sizes past the end, alone and with a sum that wraps in 32 bits.
        CHECK(problem_with(entry + 4, static_cast<std::uint32_t>(whole.size())) ==
              ColourProfileProblem::damaged);
        CHECK(problem_with(entry + 4, 0xFFFFFFFFU) == ColourProfileProblem::damaged);
        CHECK(problem_with(entry + 4, 0xFFFFFFF0U) == ColourProfileProblem::damaged);
        CHECK(problem_with(entry + 8, 0xFFFFFFFFU) == ColourProfileProblem::damaged);
        CHECK(problem_with(entry + 8, 0) == ColourProfileProblem::damaged);
        CHECK(problem_with(entry + 8, 11) == ColourProfileProblem::damaged);
    }
    // A curve that says it has more entries than bytes; twice 0x80000000 wraps to 0.
    for (const std::uint32_t count : {2U, 65536U, 0x7FFFFFFFU, 0x80000000U, 0xFFFFFFFFU}) {
        CAPTURE(count);
        std::string curve = gamma_curve(563);
        for (std::size_t i = 0; i < 4; ++i) {
            curve[8 + i] = static_cast<char>(static_cast<unsigned char>(count >> (24 - 8 * i)));
        }
        CHECK(with_curve(curve).problem == ColourProfileProblem::damaged);
    }
    CHECK(with_curve(formula_curve(4, {2.4, 1.0})).problem == ColourProfileProblem::damaged);

    // Names: sizes that lead out of the tag cost the name at most.
    const auto name_with = [](std::string description, std::size_t offset, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) {
            description[offset + i] =
                static_cast<char>(static_cast<unsigned char>(value >> (24 - 8 * i)));
        }
        ProfileParts named = adobe_rgb();
        const ColourProfile profile = read(named.set("desc", description));
        CHECK(profile.kind == ColourProfileKind::convertible);
        return profile.name;
    };
    CHECK(name_with(text_description("Name"), 8, 0xFFFFFFFFU) == "Name");
    CHECK(name_with(text_description("", u"Name"), 16, 0xFFFFFFFFU) == "Name");
    const std::string localised = localised_description({{"enUS", u"Name"}});
    CHECK(name_with(localised, 8, 0xFFFFFFFFU) == "Name");
    CHECK(name_with(localised, 12, 0) == "");
    CHECK(name_with(localised, 12, 0xFFFFFFFFU) == "Name");
    CHECK(name_with(localised, 20, 0xFFFFFFFFU) == "Name");
    CHECK(name_with(localised, 24, 0xFFFFFFFFU) == "");

    // Every byte of the header, the tag table and the data in turn at the values that sizes
    // break at: whatever comes out, it comes out.
    std::size_t read_count = 0;
    for (const ProfileParts& each : {adobe_rgb(), display_p3()}) {
        const std::vector<std::byte> good = profile_bytes(each);
        for (std::size_t offset = 0; offset < good.size(); ++offset) {
            for (const unsigned value : {0x00U, 0x01U, 0x7FU, 0x80U, 0xFFU}) {
                std::vector<std::byte> bytes = good;
                bytes[offset] = static_cast<std::byte>(value);
                const auto reading = read_matrix_profile(bytes);
                const bool consistent =
                    reading.matrix.has_value() ==
                        (reading.profile.kind != ColourProfileKind::not_convertible) &&
                    reading.profile.reason.empty() == reading.matrix.has_value() &&
                    (reading.profile.problem == ColourProfileProblem::none) ==
                        reading.matrix.has_value();
                read_count += consistent ? 1U : 0U;
            }
        }
        read_count -= 5 * good.size();
    }
    CHECK(read_count == 0);
}

TEST_CASE("the name of a colour profile is plain text", "[colour_profile]") {
    const auto name = [](const std::string& description) {
        ProfileParts parts = adobe_rgb();
        return read(parts.set("desc", description)).name;
    };
    const auto text = [](std::u8string_view u8) { return std::string(u8.begin(), u8.end()); };
    CHECK(name(text_description("  Adobe\tRGB\r\n\x1b[31m (1998)\x7f ")) == "AdobeRGB[31m (1998)");
    CHECK(name(text_description("")) == "");
    CHECK(name(text_description(" \n ")) == "");
    CHECK(name(text_description("", u"Ünicode")) == text(u8"Ünicode"));
    CHECK(name(text_description("ASCII", u"Ünicode")) == "ASCII");
    // Bytes the specification does not allow: UTF-8 as it is, anything else as Latin-1.
    CHECK(name(text_description(text(u8"Größe"))) == text(u8"Größe"));
    CHECK(name(text_description("Gr\xF6\xDF"
                                "e")) == text(u8"Größe"));
    // At most 80 characters, counted as characters.
    CHECK(name(text_description(std::string(200, 'x'))) == std::string(80, 'x'));
    const std::string umlauts = name(localised_description({{"enUS", std::u16string(200, u'ä')}}));
    CHECK(umlauts.size() == 160);
    // Blanks of every kind are no name, and none stand at its ends: the no-break space, the wide
    // space, the filler of Hangul, the empty braille cell.
    const std::u16string blanks = u" \u00A0\u3000\u3164\u2800\u2003\u202F\u1680";
    CHECK(name(localised_description({{"enUS", blanks}})) == "");
    CHECK(name(localised_description({{"enUS", blanks + u"A\u00A0B" + blanks}})) ==
          text(u8"A\u00A0B"));
    CHECK(name(localised_description({{"deDE", u"Eins"}, {"enUS", blanks}})) == "Eins");
    CHECK(name(text_description(text(u8"\u00A0\u3000"), u"Name")) == "Name");
    // Only the first 1024 bytes of a text are read. Where that is inside a character of UTF-8,
    // for one of two, three and four bytes at every place, the text still is UTF-8.
    for (const std::u8string_view letter : {u8"ä", u8"例", u8"\U0001F30C"}) {
        for (std::size_t before = 0; before < 4; ++before) {
            CAPTURE(letter.size(), before);
            std::string expected(before, 'x');
            std::string longer = expected;
            for (std::size_t i = 0; i < 1100 / letter.size(); ++i) {
                longer += text(letter);
                expected += before + i < 80 ? text(letter) : "";
            }
            CHECK(name(text_description(longer)) == expected);
        }
    }
    // English of any country, otherwise the first; without English text, the first too.
    CHECK(name(localised_description({{"deDE", u"Eins"}, {"enGB", u"Two"}, {"enUS", u"Three"}})) ==
          "Two");
    CHECK(name(localised_description({{"deDE", u"Eins"}, {"frFR", u"Deux"}})) == "Eins");
    CHECK(name(localised_description({{"deDE", u"Eins"}, {"enUS", u""}})) == "Eins");
    CHECK(name(localised_description({})) == "");
    // Pairs of UTF-16, and halves of pairs, which are left out.
    CHECK(name(localised_description({{"enUS", u"A\U0001F30C"}})) == text(u8"A\U0001F30C"));
    const std::u16string halves{u'A', char16_t{0xD83C}, u'B', char16_t{0xDF0C}, char16_t{0xD83C}};
    CHECK(name(localised_description({{"enUS", halves}})) == "AB");
    // Characters that would turn the text around them, or hide in it.
    CHECK(name(localised_description({{"enUS", u"a\u202Eb\u2066c\u200Bd\uFEFFe\u0085f\u2028g"}})) ==
          "abcdefg");
    // A description of another type, and none.
    CHECK(name(xyz_tag(1, 1, 1)) == "");
    ProfileParts nameless = adobe_rgb();
    const ColourProfile profile = read(nameless.remove("desc"));
    CHECK(profile.kind == ColourProfileKind::convertible);
    CHECK(profile.name.empty());
    CHECK(starbench::colour_profile_text(profile) == "a colour profile without a name");
    CHECK(starbench::colour_profile_text(read(adobe_rgb())) ==
          "the colour profile \"Adobe RGB (1998)\"");
}

TEST_CASE("the colour profile of an image counts from three channels on", "[colour_profile]") {
    for (const std::size_t channels : {1U, 2U, 3U, 4U}) {
        CAPTURE(channels);
        starbench::Image image(4, 3, channels);
        CHECK_FALSE(starbench::image_colour_profile(image));
        image.metadata().icc_profile = profile_bytes(adobe_rgb());
        const auto profile = starbench::image_colour_profile(image);
        REQUIRE(profile.has_value() == (channels >= 3));
        if (profile) {
            CHECK(profile->kind == ColourProfileKind::convertible);
        }
    }
}
