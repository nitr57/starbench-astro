// SPDX-License-Identifier: GPL-3.0-or-later

// The letters of Annotation: outlines, advance widths and kerning of three faces, compiled into
// the engine so that the program, the command line and Python draw the same text without a font
// of the system. The table (glyph_table.cpp, under the OFL-1.1 of the fonts it comes from) is
// written by make_glyph_table.py beside it, which says what is taken from the fonts and how.
//
// Points are in the font's units per em, y upwards. A glyph's points are a run of
// point_coordinates (x, y pairs) and point_kinds: kind 0 starts a contour (a point on the curve),
// 1 is a point on the curve, 2 the control point of a quadratic Bezier segment; two control
// points in a row have the point on the curve halfway between them, and every contour closes
// from its last point back to its first.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace starbench::detail::glyphs {

/// The faces of the table, in its order.
enum class Face : std::uint8_t {
    /// Inter Regular: designations, the coordinate grid's labels, the caption's data.
    regular = 0,
    /// Inter Medium: the main labels and the caption's title.
    medium = 1,
    /// Noto Serif Italic: common names and the Greek letters of Bayer designations (Inter's nu
    /// looks like a v).
    serif_italic = 2,
};

inline constexpr std::size_t face_count = 3;

struct FaceMetrics {
    int units_per_em = 1000;
    int ascender = 0;
    int descender = 0;
    int cap_height = 0;
    int x_height = 0;
};

struct GlyphEntry {
    std::uint32_t code = 0;
    std::int16_t advance = 0;
    std::int16_t x_min = 0;
    std::int16_t y_min = 0;
    std::int16_t x_max = 0;
    std::int16_t y_max = 0;
    /// The glyph's first point in point_kinds (and twice that in point_coordinates).
    std::uint32_t first_point = 0;
    std::uint32_t point_count = 0;
};

struct KernPair {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::int16_t value = 0;
};

struct FaceTable {
    FaceMetrics metrics;
    /// Sorted by code.
    std::span<const GlyphEntry> glyphs;
    /// Sorted by first, then second.
    std::span<const KernPair> kerning;
};

struct GlyphTable {
    std::array<FaceTable, face_count> faces;
    std::span<const std::int16_t> point_coordinates;
    std::span<const std::uint8_t> point_kinds;
};

/// The table (glyph_table.cpp).
[[nodiscard]] const GlyphTable& glyph_table();

/// The checksum make_glyph_table.py computed over the table: FNV-1a with 64 bits over, for each
/// face, its five metrics (4 bytes each, little-endian), then for each glyph its code (4 bytes),
/// advance (2) and each point's x, y (2 each) and kind (1), then each kerning pair's codes (4
/// each) and value (2). The tests compute it from the table and compare.
[[nodiscard]] std::uint64_t glyph_table_checksum();

/// The glyph of a character in a face, or null when the face lacks it.
[[nodiscard]] const GlyphEntry* find_glyph(Face face, char32_t code);

/// The kerning of a pair in a face's units; 0 for none.
[[nodiscard]] int kerning(Face face, char32_t first, char32_t second);

} // namespace starbench::detail::glyphs
