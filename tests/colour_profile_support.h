// SPDX-License-Identifier: GPL-3.0-or-later

// ICC colour profiles made for the tests, byte by byte as ICC.1:2001-04 and ICC.1:2022 describe
// them, from published numbers. They are written independently of the engine's writer
// (io/icc_profile.cpp) and reader; no profile file of anyone is used.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::test {

/// Row by row: X, Y and Z of red, green and blue under D50.
using Colorants = std::array<std::array<double, 3>, 3>;

/// sRGB. The primaries of IEC 61966-2-1 adapted from D65 to D50 with the Bradford transformation
/// as B. Lindbloom publishes them (http://www.brucelindbloom.com, "RGB/XYZ Matrices", sRGB D50).
inline constexpr Colorants srgb_colorants{{{0.4360747, 0.3850649, 0.1430804},
                                           {0.2225045, 0.7168786, 0.0606169},
                                           {0.0139322, 0.0971045, 0.7141733}}};
/// Adobe RGB (1998) Color Image Encoding, version 2005-05: the matrix to the XYZ of the profile
/// connection space.
inline constexpr Colorants adobe_rgb_colorants{
    {{0.60974, 0.20528, 0.14919}, {0.31111, 0.62567, 0.06322}, {0.01947, 0.06087, 0.74457}}};
/// Display P3: the primaries of SMPTE RP 431-2 (0.680, 0.320; 0.265, 0.690; 0.150, 0.060) with
/// the white D65 (0.3127, 0.3290), adapted to D50 with the Bradford transformation; computed
/// with numpy, apart from the engine.
inline constexpr Colorants display_p3_colorants{{{0.51512146, 0.29197693, 0.15710449},
                                                 {0.24119568, 0.69224548, 0.06657410},
                                                 {-0.00105286, 0.04188538, 0.78407288}}};
/// ROMM RGB, known as ProPhoto RGB (ISO 22028-2:2013), whose white is D50.
inline constexpr Colorants prophoto_colorants{
    {{0.7977, 0.1352, 0.0313}, {0.2880, 0.7119, 0.0001}, {0.0, 0.0, 0.8249}}};

/// The data of a tag, as the bytes of a string.
std::string xyz_tag(double x, double y, double z);
/// curv without an entry: the identity.
std::string identity_curve();
/// curv with one entry: a power with the exponent given / 256.
std::string gamma_curve(std::uint16_t exponent_times_256);
/// curv with a table of values from 0 to 1.
std::string table_curve(const std::vector<double>& values);
/// para with the function type and its parameters.
std::string formula_curve(std::uint16_t type, const std::vector<double>& parameters);
/// The curve of sRGB as a function of type 3.
std::string srgb_formula_curve();
/// desc of version 2 with a text in ASCII and, if given, one in Unicode.
std::string text_description(std::string_view text, std::u16string_view unicode = {});
/// text of version 2: a line of ASCII.
std::string text_tag(std::string_view text);
/// mluc of version 4: language and country ("enUS") with the text.
std::string localised_description(const std::vector<std::pair<std::string, std::u16string>>& texts);

/// What a profile is made of; the defaults give a profile of version 2 without colorants.
struct ProfileParts {
    std::uint8_t version = 2;
    std::string colour_space = "RGB ";
    std::string connection_space = "XYZ ";
    /// Signature and data, in this order in the file. Equal data of neighbours is written once
    /// and shared, as profiles do with their curves.
    std::vector<std::pair<std::string, std::string>> tags;

    /// Replaces the data of a tag, or adds it.
    ProfileParts& set(const std::string& signature, std::string data);
    ProfileParts& remove(const std::string& signature);
};

/// A matrix profile with one curve for the three channels, and with all tags that ICC.1:2001-04
/// (6.3.1.2, table 25) requires of a display profile: desc, cprt, wtpt, colorants and curves.
ProfileParts matrix_profile(std::string_view name, const Colorants& colorants,
                            const std::string& curve);

std::vector<std::byte> profile_bytes(const ProfileParts& parts);

/// Adobe RGB (1998), exponent 563 / 256 = 2.19921875; version 2.
ProfileParts adobe_rgb();
/// Display P3 with the curve of sRGB as a formula; version 4 with a localised name.
ProfileParts display_p3();
/// ProPhoto RGB with the exponent 461 / 256, close to 1.8; version 2.
ProfileParts prophoto_rgb();

} // namespace starbench::test
