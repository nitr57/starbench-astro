# SPDX-License-Identifier: GPL-3.0-or-later

"""Writes engine/src/annotation/glyph_table.cpp, the outlines, advances and kerning of the letters
that Annotation draws, from three font files under the SIL Open Font License 1.1:

    Inter 4.1 Regular and Medium (The Inter Project Authors, https://github.com/rsms/inter), the
        files app/fonts/Inter-Regular.ttf and app/fonts/Inter-Medium.ttf of this repository;
    Noto Serif Italic 2.015 (The Noto Project Authors,
        https://github.com/notofonts/latin-greek-cyrillic), the file
        NotoSerif/unhinted/ttf/NotoSerif-Italic.ttf of the release archive NotoSerif-v2.015.zip,
        https://github.com/notofonts/latin-greek-cyrillic/releases/tag/NotoSerif-v2.015.

Run, from the top of the repository, with fontTools (MIT licence) installed in the Python used:

    python3 -I engine/src/annotation/make_glyph_table.py <NotoSerif-Italic.ttf> \\
        --output engine/src/annotation/glyph_table.cpp

The files are checked against the SHA-256 sums below; a file that differs is refused, since the
tests compare a checksum of the table. Neither font has a Reserved Font Name, so the table, a
Modified Version of the fonts in the sense of the OFL, may keep their names; it stays under the
OFL-1.1 (SPDX line and notice in the generated file). The font files themselves are not part of
the generated file and Noto Serif is not part of the repository (docs/provenance.md).

What is taken from each face, in its own units per em:

1. The characters of CHARACTERS below that the face has: the outlines with every composite
   glyph resolved into its parts, as contours of points that are on the curve or the control
   point of a quadratic Bezier segment (TrueType's form: two control points in a row have the
   on-curve point halfway between them), each coordinate an integer as in the font.
2. The advance width of each, and the face's ascender, descender, cap height and x height.
3. Kerning: for every pair of the characters that kerned() names, the horizontal adjustment
   that the pair positioning lookups (GPOS type 2, formats 1 and 2, also behind extension
   lookups) of the feature 'kern' give it for the script latn (DFLT where latn is missing), first
   match per lookup, summed over the lookups; only pairs whose sum is not 0 are written.

Nothing else of the fonts is kept: no hinting, no other features, no other characters.
"""

import argparse
import hashlib
import pathlib
import sys

from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.ttLib import TTFont

REPOSITORY = pathlib.Path(__file__).resolve().parents[3]

FACES = [
    # (name in the table, file, SHA-256, copyright line)
    ("regular", REPOSITORY / "app/fonts/Inter-Regular.ttf",
     "40d692fce188e4471e2b3cba937be967878f631ad3ebbbdcd587687c7ebe0c82",
     "Copyright (c) 2016 The Inter Project Authors (https://github.com/rsms/inter)"),
    ("medium", REPOSITORY / "app/fonts/Inter-Medium.ttf",
     "97ad806f526e41546d46365bb3a393145f75b7b1568913db74549ad8b8dba872",
     "Copyright (c) 2016 The Inter Project Authors (https://github.com/rsms/inter)"),
    ("serif_italic", None,
     "c4b3c971741ecdb40f5a443bce754e8fe91efe761b6ea10c92be7c3597cdadc4",
     "Copyright 2022 The Noto Project Authors "
     "(https://github.com/notofonts/latin-greek-cyrillic)"),
]

# Printable ASCII, Latin-1, Latin Extended-A (names a user types into the caption), the signs of
# coordinates and sizes, typographic punctuation, and the Greek letters of Bayer designations.
CHARACTERS = (
    [chr(c) for c in range(0x20, 0x7F)]
    + [chr(c) for c in range(0xA0, 0x100)]
    + [chr(c) for c in range(0x100, 0x180)]
    + list("ʰᵐˢ′″−–—‘’“”•"
           "…  ")
    + [chr(c) for c in range(0x391, 0x3AA) if c != 0x3A2]
    + [chr(c) for c in range(0x3B1, 0x3CA)]
)


def kerned(code):
    """Whether the pairs of the character are kerned: ASCII, the signs of coordinates and the
    Greek letters. The other letters are those of names typed into the caption, set without
    kerning, which keeps the table small."""
    return code < 0x7F or code in (0xB0, 0x2032, 0x2033) or 0x391 <= code <= 0x3C9


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def outline(glyph_set, name):
    """Contours as lists of (x, y, on_curve), every composite resolved."""
    pen = DecomposingRecordingPen(glyph_set)
    glyph_set[name].draw(pen)
    contours, current = [], None
    for operator, operands in pen.value:
        if operator == "moveTo":
            current = [(operands[0][0], operands[0][1], True)]
        elif operator == "lineTo":
            current.append((operands[0][0], operands[0][1], True))
        elif operator == "qCurveTo":
            points = list(operands)
            if points[-1] is None:
                # A contour of control points only: start it on the curve halfway between the
                # last and the first.
                points = points[:-1]
                (x0, y0), (x1, y1) = points[-1], points[0]
                current = [((x0 + x1) / 2, (y0 + y1) / 2, True)]
                for x, y in points:
                    current.append((x, y, False))
                current.append(((x0 + x1) / 2, (y0 + y1) / 2, True))
                continue
            for x, y in points[:-1]:
                current.append((x, y, False))
            current.append((points[-1][0], points[-1][1], True))
        elif operator == "curveTo":
            raise SystemExit(f"{name}: cubic outlines are not expected in a TrueType font")
        elif operator in ("closePath", "endPath"):
            if current:
                contours.append(current)
            current = None
    if current:
        contours.append(current)
    return [[(int(round(x)), int(round(y)), on) for x, y, on in contour] for contour in contours]


def kern_lookups(font):
    gpos = font["GPOS"].table
    script_index = None
    for i, record in enumerate(gpos.ScriptList.ScriptRecord):
        if record.ScriptTag == "latn":
            script_index = i
    if script_index is None:
        for i, record in enumerate(gpos.ScriptList.ScriptRecord):
            if record.ScriptTag == "DFLT":
                script_index = i
    script = gpos.ScriptList.ScriptRecord[script_index].Script
    language = script.DefaultLangSys
    lookups = set()
    for feature_index in language.FeatureIndex:
        record = gpos.FeatureList.FeatureRecord[feature_index]
        if record.FeatureTag == "kern":
            lookups.update(record.Feature.LookupListIndex)
    result = []
    for index in sorted(lookups):
        lookup = gpos.LookupList.Lookup[index]
        subtables = []
        for subtable in lookup.SubTable:
            if lookup.LookupType == 9:
                if subtable.ExtensionLookupType != 2:
                    continue
                subtable = subtable.ExtSubTable
            elif lookup.LookupType != 2:
                continue
            subtables.append(subtable)
        if subtables:
            result.append(subtables)
    return result


def pair_value(subtables, first, second):
    """The x advance adjustment of the first match among the subtables of one lookup."""
    for sub in subtables:
        index = sub.coverage_index.get(first)
        if index is None:
            continue
        if sub.Format == 1:
            record = sub.pairs[index].get(second)
            if record is None:
                continue
            value = record.Value1
            return (getattr(value, "XAdvance", 0) or 0) if value else 0
        if sub.Format == 2:
            class1 = sub.ClassDef1.classDefs.get(first, 0)
            class2 = sub.ClassDef2.classDefs.get(second, 0)
            value = sub.Class1Record[class1].Class2Record[class2].Value1
            return (getattr(value, "XAdvance", 0) or 0) if value else 0
    return 0


def index_subtables(lookups):
    """Gives each subtable a dictionary of its coverage, and of the pairs of format 1."""
    for subtables in lookups:
        for sub in subtables:
            sub.coverage_index = {glyph: i for i, glyph in enumerate(sub.Coverage.glyphs)}
            if sub.Format == 1:
                sub.pairs = [{record.SecondGlyph: record for record in pair_set.PairValueRecord}
                             for pair_set in sub.PairSet]


def face_data(name, path):
    font = TTFont(path)
    cmap = font.getBestCmap()
    glyph_set = font.getGlyphSet()
    hmtx = font["hmtx"]
    os2 = font["OS/2"]
    glyphs = []
    for character in CHARACTERS:
        code = ord(character)
        if code not in cmap:
            continue
        if name != "serif_italic" and 0x391 <= code <= 0x3C9:
            continue  # Greek letters come from the serif italic only.
        glyph = cmap[code]
        glyphs.append((code, glyph, hmtx[glyph][0], outline(glyph_set, glyph)))
    glyphs.sort(key=lambda glyph: glyph[0])
    kerning = []
    lookups = kern_lookups(font)
    index_subtables(lookups)
    names = {code: glyph for code, glyph, _, _ in glyphs if kerned(code)}
    for first_code, first in names.items():
        for second_code, second in names.items():
            total = sum(pair_value(subtables, first, second) for subtables in lookups)
            if total:
                kerning.append((first_code, second_code, total))
    kerning.sort()
    metrics = (font["head"].unitsPerEm, os2.sTypoAscender, os2.sTypoDescender,
               getattr(os2, "sCapHeight", 0), getattr(os2, "sxHeight", 0))
    return metrics, glyphs, kerning


def checksum(faces):
    """FNV-1a (64 bits) over the table as the engine's test reads it back (glyph_table.h)."""
    value = 0xCBF29CE484222325

    def feed(number, size):
        nonlocal value
        for i in range(size):
            value ^= (number >> (8 * i)) & 0xFF
            value = (value * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF

    for metrics, glyphs, kerning in faces:
        for number in metrics:
            feed(number & 0xFFFFFFFF, 4)
        for code, _, advance, contours in glyphs:
            feed(code, 4)
            feed(advance & 0xFFFF, 2)
            for contour in contours:
                for index, (x, y, on) in enumerate(contour):
                    feed(x & 0xFFFF, 2)
                    feed(y & 0xFFFF, 2)
                    feed(0 if index == 0 else (1 if on else 2), 1)
        for first, second, amount in kerning:
            feed(first, 4)
            feed(second, 4)
            feed(amount & 0xFFFF, 2)
    return value


def write(output, faces, sums):
    lines = []
    out = lines.append
    out("// SPDX-License-Identifier: OFL-1.1")
    out("")
    out("// Generated by engine/src/annotation/make_glyph_table.py; do not edit. Outlines, advance")
    out("// widths and kerning of the characters Annotation draws, taken from fonts under the SIL")
    out("// Open Font License 1.1 (https://openfontlicense.org), which this table stays under as a")
    out("// Modified Version of them; neither font has a Reserved Font Name.")
    for (face, path, _, copyright_line), digest in zip(FACES, sums):
        out(f"//   {face}:")
        out(f"//     {copyright_line}")
        out(f"//     SHA-256 of the font file {digest}")
    out("// The licence texts are in app/fonts/LICENSE.txt (Inter) and")
    out("// packaging/licenses/noto-serif/OFL.txt (Noto Serif), and in the notices of every")
    out("// package.")
    out("")
    out('#include "annotation/glyph_table.h"')
    out("")
    out("#include <array>")
    out("#include <cstdint>")
    out("")
    out("namespace starbench::detail::glyphs {")
    out("")
    out("namespace {")
    out("")
    out("// clang-format off")
    all_points, all_kinds, entries, kern_rows, face_rows = [], [], [], [], []
    glyph_offset = kern_offset = 0
    for (metrics, glyphs, kerning), (face, _, _, _) in zip(faces, FACES):
        for code, _, advance, contours in glyphs:
            first = len(all_kinds)
            xs = [x for contour in contours for x, _, _ in contour] or [0]
            ys = [y for contour in contours for _, y, _ in contour] or [0]
            for contour in contours:
                for index, (x, y, on) in enumerate(contour):
                    all_points.extend((x, y))
                    all_kinds.append(0 if index == 0 else (1 if on else 2))
            entries.append((code, advance, min(xs), min(ys), max(xs), max(ys), first,
                            len(all_kinds) - first))
        for first, second, amount in kerning:
            kern_rows.append((first, second, amount))
        face_rows.append((face, metrics, glyph_offset, len(glyphs), kern_offset, len(kerning)))
        glyph_offset += len(glyphs)
        kern_offset += len(kerning)

    def block(name, kind, values, per_line):
        out(f"constexpr std::array<{kind}, {len(values)}> {name}{{")
        for i in range(0, len(values), per_line):
            out("    " + ", ".join(str(v) for v in values[i:i + per_line]) + ",")
        out("};")
        out("")

    block("point_coordinates", "std::int16_t", all_points, 16)
    block("point_kinds", "std::uint8_t", all_kinds, 32)
    out(f"constexpr std::array<GlyphEntry, {len(entries)}> glyph_entries{{{{")
    for e in entries:
        out("    {" + ", ".join(str(v) for v in e) + "},")
    out("}};")
    out("")
    out(f"constexpr std::array<KernPair, {len(kern_rows)}> kern_pairs{{{{")
    for i in range(0, len(kern_rows), 4):
        out("    " + " ".join("{%d, %d, %d}," % row for row in kern_rows[i:i + 4]))
    out("}};")
    out("// clang-format on")
    out("")
    out("} // namespace")
    out("")
    out("const GlyphTable& glyph_table() {")
    out("    static const GlyphTable table{")
    out("        {{")
    for face, metrics, g0, gn, k0, kn in face_rows:
        out(f"            // {face}")
        out("            {{%d, %d, %d, %d, %d}," % metrics)
        out(f"             std::span<const GlyphEntry>(glyph_entries).subspan({g0}, {gn}),")
        out(f"             std::span<const KernPair>(kern_pairs).subspan({k0}, {kn})}},")
    out("        }},")
    out("        point_coordinates,")
    out("        point_kinds,")
    out("    };")
    out("    return table;")
    out("}")
    out("")
    out(f"std::uint64_t glyph_table_checksum() {{ return 0x{checksum(faces):016X}ULL; }}")
    out("")
    out("} // namespace starbench::detail::glyphs")
    output.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("serif_italic", type=pathlib.Path, help="NotoSerif-Italic.ttf")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    arguments = parser.parse_args()
    faces, sums = [], []
    for face, path, expected, _ in FACES:
        path = path if path is not None else arguments.serif_italic
        digest = sha256(path)
        if digest != expected:
            sys.exit(f"{path}: SHA-256 {digest} is not the expected {expected}")
        faces.append(face_data(face, path))
        sums.append(digest)
    write(arguments.output, faces, sums)
    for (face, _, _, _), (metrics, glyphs, kerning) in zip(FACES, faces):
        print(f"{face}: {len(glyphs)} glyphs, {len(kerning)} kerning pairs, metrics {metrics}")
    print(f"checksum 0x{checksum(faces):016X}")


if __name__ == "__main__":
    main()
