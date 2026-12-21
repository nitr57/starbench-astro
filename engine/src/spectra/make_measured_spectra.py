# SPDX-License-Identifier: GPL-3.0-or-later

"""Writes engine/src/spectra/measured_spectra_data.cpp, the measured white references built into
Starbench, from the original files of the REFERENCE-ATLASES collection of the Mikulski Archive
for Space Telescopes (MAST), doi:10.17909/t9-khb7-4049, which MAST licenses under CC BY 4.0:

    https://archive.stsci.edu/hlsps/reference-atlases/cdbs/current_calspec/
        sun_reference_stis_002.fits
    https://archive.stsci.edu/hlsps/reference-atlases/cdbs/grid/kc96/
        elliptical_template.fits, s0_template.fits, sa_template.fits, sb_template.fits

Put the five files into one folder and run, from the top of the repository,

    python3 -I engine/src/spectra/make_measured_spectra.py <folder> \\
        --output engine/src/spectra/measured_spectra_data.cpp

The files are checked against the SHA-256 sums below; a file that differs is refused, since the
tests compare values of the tables. The original files are not part of the repository
(docs/provenance.md). Only the Python standard library is used: the files are FITS binary tables,
read by the small reader here (FITS Standard 4.0, sections 3, 4 and 7.3).

What is done to each spectrum, in this order:

1. The table's WAVELENGTH (angstrom, turned into nm) and FLUX (F_lambda) columns are read; the
   spectrum is the straight lines between those points.
2. It is averaged over 2 nm around every even nanometre from 300 nm to its last point (the exact
   mean of the straight lines): 1100 nm for the Sun, whose file goes on to 2695 nm, and 992 nm
   for the galaxy templates, whose data are good up to 993 nm: after that their files have two
   points falling off to half and then zeros, the edge of the spectrum rather than light of the
   galaxy (the elliptical template simply ends at 993.5 nm). 2 nm is the spacing of the Gaia
   spectra the calibration compares with (336 to 1020 nm), with a margin where the data reach.
   Averaging rather than picking values keeps absorption lines narrower than 2 nm from being
   over- or under-counted. Nothing is extrapolated: a curve ends where its data end, and the
   program counts no light of a white reference beyond its last point.
3. It is scaled so that its mean from 500 to 600 nm (the trapezoidal rule on the 2 nm points) is 1,
   and each value is written with six significant digits.

The templates' wavelengths are left as the files give them: those of the solar spectrum are in
vacuum; the templates' header does not say. The two differ by about 0.15 nm at 550 nm, far below
the 2 nm of the tables.
"""

import argparse
import hashlib
import math
import pathlib
import struct
import sys

COLLECTION = (
    "the REFERENCE-ATLASES collection of the Mikulski Archive for Space Telescopes "
    "(Spectral Atlas Files for Synphot Software, the ReDCaT Team at STScI, "
    "doi:10.17909/t9-khb7-4049, https://archive.stsci.edu/hlsp/reference-atlases), "
    "licensed under CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/)"
)

KINNEY = (
    "A. L. Kinney, D. Calzetti, R. C. Bohlin, K. McQuade, T. Storchi-Bergmann and "
    "H. R. Schmitt, Astrophysical Journal 467 (1996), 38-60"
)

FIRST_WAVELENGTH = 300.0
STEP = 2.0
NORMALISATION_BAND = (500.0, 600.0)

SPECTRA = [
    {
        "identifier": "sun_measured",
        "name": "Sun (G2V), measured",
        "file": "sun_reference_stis_002.fits",
        "sha256": "20133cdf2a402655e3726de6b334bf09d05c9429ebd27ebf5492dc37fc89cfd8",
        "last_point": 1100.0,
        "work": "the CALSPEC solar reference spectrum sun_reference_stis_002 (R. C. Bohlin, "
        "M. E. Dickinson and D. Calzetti, Astronomical Journal 122 (2001), 2118-2128; "
        "L. Colina, R. C. Bohlin and F. Castelli, Astronomical Journal 112 (1996), 307-315), "
        "measured up to 960 nm and a model spectrum of the Sun beyond",
    },
    {
        "identifier": "galaxy_elliptical",
        "name": "Elliptical galaxy (E)",
        "file": "elliptical_template.fits",
        "sha256": "a0c1c3e1c1e97cdf121bc39636ecfb23f38679a36bdfd9efc2bb619fc40a7eea",
        "last_point": 992.0,
        "work": "the Kinney-Calzetti template of elliptical galaxies elliptical_template ("
        + KINNEY + ")",
    },
    {
        "identifier": "galaxy_s0",
        "name": "Lenticular galaxy (S0)",
        "file": "s0_template.fits",
        "sha256": "3d13014b29a525134d1dca10c9465244c250be0a50803180eac670caadc944e9",
        "last_point": 992.0,
        "work": "the Kinney-Calzetti template of S0 galaxies s0_template (" + KINNEY + ")",
    },
    {
        "identifier": "galaxy_sa",
        "name": "Early-type spiral galaxy (Sa)",
        "file": "sa_template.fits",
        "sha256": "845d32e294a6fd493922cda828dabcbe67bfd8d92b8ab6659755b0e55ec2262b",
        "last_point": 992.0,
        "work": "the Kinney-Calzetti template of Sa galaxies sa_template (" + KINNEY + ")",
    },
    {
        "identifier": "galaxy_sb",
        "name": "Average spiral galaxy (Sb)",
        "file": "sb_template.fits",
        "sha256": "3be21b13fec806d9657d17989da8cd988333509970041b68670796a64916b639",
        "last_point": 992.0,
        "work": "the Kinney-Calzetti template of Sb galaxies sb_template (" + KINNEY + ")",
    },
]


def fail(message):
    sys.exit("make_measured_spectra.py: " + message)


def read_header(data, offset, path):
    """The keywords of the header at offset and the offset after it (FITS 4.0, section 4)."""
    keywords = {}
    while True:
        if offset + 2880 > len(data):
            fail(f"{path}: the file ends inside a header")
        block = data[offset:offset + 2880]
        offset += 2880
        for i in range(36):
            card = block[i * 80:(i + 1) * 80].decode("ascii")
            name = card[:8].strip()
            if name == "END":
                return keywords, offset
            if card[8:10] == "= ":
                value = card[10:]
                if value.lstrip().startswith("'"):
                    value = value.lstrip()[1:].split("'")[0].strip()
                else:
                    value = value.split("/")[0].strip()
                keywords[name] = value


def data_size(keywords):
    axes = int(keywords.get("NAXIS", "0"))
    if axes == 0:
        return 0
    size = abs(int(keywords["BITPIX"])) // 8
    for axis in range(1, axes + 1):
        size *= int(keywords[f"NAXIS{axis}"])
    return size + int(keywords.get("PCOUNT", "0"))


def read_table(path):
    """The WAVELENGTH and FLUX columns of the first binary table of a FITS file, with checks of
    the layout this script expects (FITS 4.0, section 7.3)."""
    data = path.read_bytes()
    keywords, offset = read_header(data, 0, path)
    offset += (data_size(keywords) + 2879) // 2880 * 2880
    keywords, offset = read_header(data, offset, path)
    if keywords.get("XTENSION") != "BINTABLE":
        fail(f"{path}: the first extension is not a binary table")
    row_size = int(keywords["NAXIS1"])
    rows = int(keywords["NAXIS2"])
    sizes = {"E": (4, ">f"), "D": (8, ">d")}
    columns = {}
    position = 0
    for field in range(1, int(keywords["TFIELDS"]) + 1):
        form = keywords[f"TFORM{field}"].strip()
        repeat, code = (int(form[:-1]) if form[:-1] else 1), form[-1]
        if code not in sizes or repeat != 1:
            fail(f"{path}: column {field} has the format {form}, not E or D")
        columns[keywords[f"TTYPE{field}"].strip()] = (
            position, sizes[code][1], keywords.get(f"TUNIT{field}", "").strip().lower())
        position += sizes[code][0]
    if position != row_size:
        fail(f"{path}: the columns do not fill a row")
    if offset + row_size * rows > len(data):
        fail(f"{path}: the file ends inside the table")
    for name, unit in (("WAVELENGTH", "angstroms"), ("FLUX", "flam")):
        if name not in columns or columns[name][2] != unit:
            fail(f"{path}: no column {name} in {unit}")

    def column(name):
        start, form, _ = columns[name]
        return [struct.unpack_from(form, data, offset + row * row_size + start)[0]
                for row in range(rows)]

    return [w / 10.0 for w in column("WAVELENGTH")], column("FLUX")


def interval_mean(wavelengths, fluxes, lower, upper):
    """The exact mean from lower to upper of the straight lines between the points."""
    total = 0.0
    for i in range(len(wavelengths) - 1):
        a, b = wavelengths[i], wavelengths[i + 1]
        left, right = max(a, lower), min(b, upper)
        if right <= left:
            continue
        fa = fluxes[i] + (fluxes[i + 1] - fluxes[i]) * (left - a) / (b - a)
        fb = fluxes[i] + (fluxes[i + 1] - fluxes[i]) * (right - a) / (b - a)
        total += 0.5 * (fa + fb) * (right - left)
    return total / (upper - lower)


def convert(folder, spectrum):
    path = folder / spectrum["file"]
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != spectrum["sha256"]:
        fail(f"{path}: SHA-256 {digest}, expected {spectrum['sha256']}")
    wavelengths, fluxes = read_table(path)
    first, last = FIRST_WAVELENGTH, spectrum["last_point"]
    if any(b <= a for a, b in zip(wavelengths, wavelengths[1:])):
        fail(f"{path}: the wavelengths do not rise")
    if wavelengths[0] > first - STEP / 2 or wavelengths[-1] < last + STEP / 2:
        fail(f"{path}: the data do not cover {first - STEP / 2} to {last + STEP / 2} nm")
    used = [f for w, f in zip(wavelengths, fluxes) if first - STEP <= w <= last + STEP / 2]
    if not all(math.isfinite(f) and f > 0.0 for f in used):
        fail(f"{path}: a flux from {first - STEP / 2} to {last + STEP / 2} nm is not above 0")

    count = round((last - first) / STEP) + 1
    grid = [first + STEP * i for i in range(count)]
    values = [interval_mean(wavelengths, fluxes, w - STEP / 2, w + STEP / 2) for w in grid]

    lower, upper = NORMALISATION_BAND
    band = [v for w, v in zip(grid, values) if lower <= w <= upper]
    mean = (sum(band) - 0.5 * (band[0] + band[-1])) * STEP / (upper - lower)
    values = [float(f"{v / mean:.6g}") for v in values]
    return grid, values


def cpp_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def wrapped_string(text, indent, width=100):
    """A long C++ string literal as adjacent literals of lines at most width characters."""
    words = text.split(" ")
    lines, line = [], ""
    for word in words:
        candidate = word if not line else line + " " + word
        if len(indent) + len(cpp_string(candidate + " ")) + 1 > width and line:
            lines.append(line + " ")
            line = word
        else:
            line = candidate
    lines.append(line)
    return "\n".join(indent + cpp_string(part) for part in lines)


def source_note(spectrum, grid):
    return (
        f"Measured: {spectrum['work']}, from {COLLECTION}. Changed for Starbench: averaged over "
        f"2 nm around every 2 nm from {grid[0]:g} to {grid[-1]:g} nm, where the data used end "
        f"(nothing beyond), and scaled to a mean of 1 from 500 to 600 nm."
    )


HEADER = """// SPDX-License-Identifier: CC-BY-4.0

// Generated by engine/src/spectra/make_measured_spectra.py; do not edit. The tables are adapted
// from files of the REFERENCE-ATLASES collection of the Mikulski Archive for Space Telescopes
// (the ReDCaT Team at STScI, doi:10.17909/t9-khb7-4049), licensed under CC BY 4.0
// (https://creativecommons.org/licenses/by/4.0/): restricted in wavelength, averaged to 2 nm and
// rescaled as the script describes. The original files and their SHA-256 sums:"""


def generate(folder):
    out = HEADER.split("\n")
    for spectrum in SPECTRA:
        out.append(f"//   {spectrum['file']}")
        out.append(f"//     {spectrum['sha256']}")
    out.append("")
    out.append('#include "spectra/measured_spectra.h"')
    out.append("")
    out.append("#include <array>")
    out.append("#include <span>")
    out.append("")
    out.append("namespace starbench::detail {")
    out.append("")
    out.append("namespace {")
    out.append("")
    # The tables are kept as written here, so that formatting the tree leaves them unchanged.
    out.append("// clang-format off")
    entries = []
    for spectrum in SPECTRA:
        grid, values = convert(folder, spectrum)
        name = spectrum["identifier"] + "_values"
        out.append(f"// {spectrum['file']}: {grid[0]:g} to {grid[-1]:g} nm every {STEP:g} nm.")
        out.append(f"constexpr std::array<double, {len(values)}> {name}{{")
        per_line = 8
        for i in range(0, len(values), per_line):
            out.append("    " + ", ".join(f"{v:.6g}" for v in values[i:i + per_line]) + ",")
        out.append("};")
        entries.append((spectrum, grid, name))
    out.append("")
    out.append(f"constexpr std::array<MeasuredSpectrum, {len(entries)}> spectra{{{{")
    for spectrum, grid, name in entries:
        out.append("    {")
        out.append(f"        {cpp_string(spectrum['identifier'])},")
        out.append(f"        {cpp_string(spectrum['name'])},")
        out.append(wrapped_string(source_note(spectrum, grid), "        ") + ",")
        out.append(f"        {grid[0]:.1f},")
        out.append(f"        {STEP:.1f},")
        out.append(f"        {name},")
        out.append("    },")
    out.append("}};")
    out.append("// clang-format on")
    out.append("")
    out.append("} // namespace")
    out.append("")
    out.append("std::span<const MeasuredSpectrum> measured_white_references() { return spectra; }")
    out.append("")
    out.append("} // namespace starbench::detail")
    return "\n".join(out) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("folder", type=pathlib.Path, help="the folder with the original files")
    parser.add_argument("--output", type=pathlib.Path, help="the file to write (default: stdout)")
    arguments = parser.parse_args()
    text = generate(arguments.folder)
    if arguments.output:
        arguments.output.write_text(text, encoding="utf-8", newline="\n")
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
