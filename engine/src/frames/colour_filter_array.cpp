// SPDX-License-Identifier: GPL-3.0-or-later

// The Bayer pattern of raw colour data. BAYERPAT names the colours of the first two pixels of the
// first two rows of the file, XBAYROFF and YBAYROFF move the pattern by that many columns and
// rows (the colour at x, y of the file is that of the pattern at x + XBAYROFF, y + YBAYROFF), and
// ROWORDER says whether the first row of the file is the top or the bottom row of the image.
// These keywords are conventions documented publicly by capture programs, not part of the FITS
// Standard. XISF records the pattern of the image as it is stored, top row first, in its
// ColorFilterArray element (XISF 1.0, section 11.5).

#include <starbench/colour_filter_array.h>

#include "frames/acquisition.h"

#include <cmath>
#include <variant>

namespace starbench {

std::string CfaPattern::text() const { return {colours.begin(), colours.end()}; }

std::size_t CfaPattern::colour_index(std::size_t place) const noexcept {
    switch (colours[place % 4]) {
    case 'R':
        return 0;
    case 'B':
        return 2;
    default:
        return 1;
    }
}

CfaPattern CfaPattern::shifted(std::size_t dx, std::size_t dy) const noexcept {
    CfaPattern result;
    for (std::size_t y = 0; y < 2; ++y) {
        for (std::size_t x = 0; x < 2; ++x) {
            result.colours[place(x, y)] = colours[place(x + dx, y + dy)];
        }
    }
    return result;
}

std::optional<CfaPattern> parse_cfa_pattern(std::string_view text) {
    while (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
    while (!text.empty() && text.back() == ' ') {
        text.remove_suffix(1);
    }
    if (text.size() != 4) {
        return std::nullopt;
    }
    CfaPattern pattern;
    for (std::size_t i = 0; i < 4; ++i) {
        const char c = text[i];
        pattern.colours[i] = c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
    }
    for (const char* known : {"RGGB", "BGGR", "GRBG", "GBRG"}) {
        if (pattern.text() == known) {
            return pattern;
        }
    }
    return std::nullopt;
}

namespace {

const HeaderKeyword* find_keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

/// An offset keyword as 0 or 1; absent or not a whole number counts as 0.
std::size_t offset(const ImageMetadata& metadata, std::string_view name) {
    const auto value = detail::numeric_keyword(metadata, name);
    if (!value || *value != std::floor(*value)) {
        return 0;
    }
    return static_cast<std::size_t>(std::abs(static_cast<long long>(*value)) % 2);
}

} // namespace

CfaReading read_cfa_pattern(const ImageMetadata& metadata, std::size_t channels, std::size_t height,
                            const ImageFileInfo* file) {
    CfaReading reading;
    if (channels != 1) {
        return reading;
    }
    if (file != nullptr && !file->cfa_pattern.empty()) {
        reading.source = CfaSource::xisf;
        reading.pattern = parse_cfa_pattern(file->cfa_pattern);
        reading.unrecognised = !reading.pattern;
        if (!reading.pattern) {
            reading.source = CfaSource::none;
        }
        return reading;
    }
    const HeaderKeyword* bayer = find_keyword(metadata, "BAYERPAT");
    if (bayer == nullptr) {
        return reading;
    }
    const auto* text = std::get_if<std::string>(&bayer->value);
    const auto pattern = text != nullptr ? parse_cfa_pattern(*text) : std::nullopt;
    if (!pattern) {
        reading.unrecognised = true;
        return reading;
    }
    std::size_t dy = offset(metadata, "YBAYROFF");
    if (file != nullptr && file->row_order == RowOrder::bottom_up && height > 0) {
        // Row y of the image is row height - 1 - y of the file, which has the parity of
        // y + height - 1.
        dy += height - 1;
    }
    reading.pattern = pattern->shifted(offset(metadata, "XBAYROFF"), dy);
    reading.source = CfaSource::bayerpat;
    return reading;
}

} // namespace starbench
