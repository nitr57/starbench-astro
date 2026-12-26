// SPDX-License-Identifier: GPL-3.0-or-later

// What the ICC colour profile of an image says about its samples.
//
// Starbench takes the samples of every colour image as sRGB (IEC 61966-2-1). An image can carry
// an ICC profile (ImageMetadata::icc_profile) that says otherwise, such as one of Adobe RGB,
// Display P3 or ProPhoto RGB, and its colours are then shown and exported wrongly. The functions
// here read a profile and say what it is; the process convert_to_srgb converts the samples.
// Nothing here changes an image, and nothing converts by itself.
//
// A profile is judged by what it holds, never by its name:
//
// - srgb: a matrix and tone curve profile whose nine colorant numbers each differ from those of
//   sRGB by at most srgb_colorant_limit and whose three tone curves, encoded with the curve of
//   sRGB again, differ from the identity by at most srgb_curve_limit in 0..1, checked at 4096
//   places or more.
// - convertible: data colour space RGB, profile connection space XYZ, three colorants that span
//   a colour space and three tone curves (the types curv and para) that rise, and no table tags
//   (A2B*, D2B*).
// - not_convertible: everything else, with the reason.
//
// The bytes come from files of strangers. Every offset, size and count is checked before it is
// used, and the numbers of tags and of table entries are limited, so that no profile makes the
// reader read outside the bytes or run long.
//
// Sources: International Color Consortium, ICC.1:2001-04 (version 2.4) and ICC.1:2022 (version
// 4.4), https://www.color.org; see engine/src/io/matrix_profile.h.

#pragma once

#include <starbench/image.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace starbench {

/// What Starbench can do with a colour profile; see the top of this file.
enum class ColourProfileKind { srgb, convertible, not_convertible };

/// Why a profile is not convertible.
enum class ColourProfileProblem {
    /// It is srgb or convertible.
    none,
    /// It ends before its data does, has no profile signature, or a part lies outside it.
    damaged,
    /// A version of the format other than 2 and 4.
    version,
    /// It describes other colours than RGB, such as CMYK or grey.
    colour_space,
    /// It converts with tables.
    tables,
    /// Its profile connection space is not XYZ.
    connection_space,
    /// A colorant or a tone curve is missing.
    incomplete,
    /// A tone curve is of another type, falls somewhere, is constant or has no finite values.
    curve,
    /// The colorants span no colour space.
    colorants,
};

/// The most characters a profile's name has here.
inline constexpr std::size_t longest_profile_name = 80;

/// The largest difference of a colorant number (X, Y or Z under D50) from that of sRGB with
/// which a profile still is sRGB: sRGB profiles round the colorants differently.
inline constexpr double srgb_colorant_limit = 0.002;

/// The same for a tone curve: of the encoded value v from the value that sRGB encodes the same
/// light with.
inline constexpr double srgb_curve_limit = 1.0 / 255.0;

/// A colour profile as it is read from its bytes.
struct ColourProfile {
    ColourProfileKind kind = ColourProfileKind::not_convertible;
    /// The name the profile gives itself, in UTF-8: plain text of at most longest_profile_name
    /// characters, without control characters and without characters that change the direction
    /// of a text; empty where it has none that can be read. It comes from the file, so show it
    /// as plain text and take nothing from it: any profile can call itself sRGB.
    std::string name;
    /// Why the profile is not convertible; none for the other kinds.
    ColourProfileProblem problem = ColourProfileProblem::none;
    /// The same as one plain English sentence, such as "The profile describes CMYK colours, not
    /// RGB."; empty for the other kinds.
    std::string reason;

    friend bool operator==(const ColourProfile&, const ColourProfile&) = default;
};

/// Reads the bytes of an ICC profile. Never fails for what they hold: bytes that are no profile
/// give not_convertible with the problem damaged, so do no bytes at all. Throws std::bad_alloc
/// only.
[[nodiscard]] ColourProfile read_colour_profile(std::span<const std::byte> bytes);

/// What the profile of an image means for its colours: nothing for an image without a profile or
/// with fewer than 3 channels, whose profile Starbench passes on and says nothing about,
/// otherwise read_colour_profile of its bytes.
[[nodiscard]] std::optional<ColourProfile> image_colour_profile(const ImageMetadata& metadata,
                                                                std::size_t channels);
[[nodiscard]] std::optional<ColourProfile> image_colour_profile(const Image& image);

/// The profile for the middle of an English sentence: 'the colour profile "Display P3"', or 'a
/// colour profile without a name'.
[[nodiscard]] std::string colour_profile_text(const ColourProfile& profile);

} // namespace starbench
