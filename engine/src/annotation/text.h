// SPDX-License-Identifier: GPL-3.0-or-later

// Text of Annotation: lines of letters of the glyph table (annotation/glyph_table.h) laid out
// with their advance widths and kerning and turned into outlines in pixels.

#pragma once

#include "annotation/glyph_table.h"
#include "annotation/raster.h"

#include <string_view>

namespace starbench::detail::annotation {

/// A line of text laid out at a size: its outline with the start of the baseline at (0, 0), y
/// downwards, and its extent.
struct TextLine {
    Path outline;
    /// The advance width of the whole line, in pixels.
    double width = 0.0;
    /// Above the baseline (the face's ascender) and below it (its descender), in pixels, both
    /// positive.
    double ascent = 0.0;
    double descent = 0.0;
    /// The height of capitals above the baseline, in pixels.
    double cap_height = 0.0;
};

/// Lays out the UTF-8 text in the face at the size (pixels per em). Characters the face lacks
/// are taken from the other faces (Greek letters from serif_italic, Latin from regular), and
/// ones no face has drawn as '?'. Quadratic curves become straight pieces that stay within a
/// twentieth of a pixel of them. Tracking above 0 spaces all letters by that much more (in em)
/// in place of the extra room between capitals.
[[nodiscard]] TextLine lay_out(std::string_view text, glyphs::Face face, double size,
                               double tracking = 0.0);

/// The advance width of the text, as lay_out gives it, without building its outline.
[[nodiscard]] double text_width(std::string_view text, glyphs::Face face, double size,
                                double tracking = 0.0);

/// The path moved by (dx, dy).
[[nodiscard]] Path moved(const Path& path, double dx, double dy);

} // namespace starbench::detail::annotation
