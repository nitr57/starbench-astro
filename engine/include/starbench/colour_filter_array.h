// SPDX-License-Identifier: GPL-3.0-or-later

// The colour filter array (CFA) of raw data from a one-shot colour sensor: which filter colour
// each pixel of a single-channel frame saw. docs/architecture.md (section "Calibrating frames",
// "Colour filter array") gives the keywords read and the rule for files stored bottom up.

#pragma once

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace starbench {

/// A Bayer pattern of 2 x 2 cells as it lies on an image as loaded (top row first): the colours
/// of the places top left, top right, bottom left and bottom right of every cell whose top left
/// pixel has even coordinates, each 'R', 'G' or 'B'. There are four such patterns, RGGB, BGGR,
/// GRBG and GBRG: one red, one blue and two greens on a diagonal.
struct CfaPattern {
    std::array<char, 4> colours{'R', 'G', 'G', 'B'};

    /// The pattern as four letters, such as "RGGB".
    [[nodiscard]] std::string text() const;

    /// The place (0 to 3, as colours) of the pixel at x, y.
    [[nodiscard]] static constexpr std::size_t place(std::size_t x, std::size_t y) noexcept {
        return (y % 2) * 2 + x % 2;
    }

    /// The colour of a place as an index: 0 red, 1 green, 2 blue.
    [[nodiscard]] std::size_t colour_index(std::size_t place) const noexcept;

    /// The pattern moved by dx columns and dy rows: the colour at x, y of the result is the
    /// colour at x + dx, y + dy of this one.
    [[nodiscard]] CfaPattern shifted(std::size_t dx, std::size_t dy) const noexcept;

    friend bool operator==(const CfaPattern&, const CfaPattern&) = default;
};

/// A pattern from four letters (letter case and surrounding spaces ignored), such as BAYERPAT
/// holds it; nothing for anything but the four Bayer patterns.
[[nodiscard]] std::optional<CfaPattern> parse_cfa_pattern(std::string_view text);

/// Where the pattern of an image was read.
enum class CfaSource {
    /// The image records none (or one that is not a Bayer pattern of 2 x 2 cells).
    none,
    /// BAYERPAT, moved by XBAYROFF and YBAYROFF.
    bayerpat,
    /// The ColorFilterArray element of an XISF image.
    xisf,
};

struct CfaReading {
    std::optional<CfaPattern> pattern;
    CfaSource source = CfaSource::none;
    /// BAYERPAT (or the XISF element) is present but its pattern is not one of the four.
    bool unrecognised = false;
};

/// The pattern of a single-channel image as loaded. Read from the XISF ColorFilterArray element
/// of the file (file->cfa_pattern, when file is given and has one) or else from BAYERPAT, which
/// names the colours of the first pixels of the file: the pattern is moved by XBAYROFF columns
/// and YBAYROFF rows, and for a FITS file stored bottom up (file->row_order) by height - 1 rows,
/// since its first row in the file is the bottom row of the loaded image. Nothing for an image
/// with more than one channel. file is the description of the file the image was loaded from
/// (inspect_image); without it the image is taken as loaded from a top-down file.
[[nodiscard]] CfaReading read_cfa_pattern(const ImageMetadata& metadata, std::size_t channels,
                                          std::size_t height, const ImageFileInfo* file = nullptr);

} // namespace starbench
