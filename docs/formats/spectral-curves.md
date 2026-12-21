<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Spectral curve files

This page holds text moved from the former documentation and is not rewritten yet.

## Curve files

<!-- MOVED FROM README.md 2411-2432 -->

A curve file has one point per line: the wavelength in the first column and the value in the
second (`--column` takes another, such as the green of a file with a colour sensor's red, green
and blue in columns 2 to 4). Columns are separated by a comma, a semicolon, a tab or spaces;
lines starting with `#` and empty lines are skipped, and the first line may be a header.
Numbers are written with a decimal point; with a semicolon, tab or space between the columns a
decimal comma is read as well (`656,3;0,95`). Wavelengths are in nm, unless the header of the
first column names `A`, `Å`, `angstrom`, `um`, `µm` or `micron`, or, without a unit, all of them
are at most 5 (micrometres) or at least 1500 (ångström). Transmissions and quantum efficiencies
are fractions from 0 to 1, or percent when the header of the value column has `%` or `percent` or
a value is above 1. Wavelengths must not fall (two points at one wavelength make a step) and lie
from 100 to 3000 nm. A file that cannot be read is refused with the line and the reason:

```text
wavelength (nm);transmission (%)
380;0
400;92,5
700;95,1
720;0
```

The kind is `filter`, `sensor` or `white_reference` (a spectrum, F_lambda on any scale, the colour
that is to come out neutral). The identifier is made from the file name unless given.

## Spectral colour calibration

<!-- MOVED FROM docs/architecture.md 5878-5905 -->

**Curve files.** `read_curve_text` reads the text files users give: one point per line, the
wavelength in column 1 and the value in the column asked for (2 by default, so that a file with
the red, green and blue response of a colour sensor in columns 2 to 4 gives three curves). Empty
lines and lines that start with `#` are left out; the first other line is a header if its first
field is not a number. The separator comes from the first data line: a semicolon if it has one,
otherwise a tab, otherwise a comma if the line has no space between two numbers other than next
to a comma, otherwise spaces. Numbers are those of C (`[sign] digits [. digits] [e [sign]
digits]`); with a semicolon, tab or space separator a single comma in a number is its decimal
point (`400;0,95`, `400 0,95`). Wavelengths are in nm unless the header of column 1 names a unit
(`nm`, `A`, `Å`, `angstrom`, `um`, `µm`, `micron`, alone or in brackets) or, without one, the
longest wavelength is at most 5 (micrometres) or the shortest at least 1500 (ångström). Values of
filters and sensors are fractions unless the header of the value column has `%` or `percent` or
a value is above 1; white references are taken as they are. Every problem is a `CurveError` with
the line: a field that is not a number, too few columns, wavelengths that fall, a negative value,
a value above 100 %, a wavelength outside 100 to 3000 nm, a header with two units, a file
without numbers or with one point.

Imported curves are kept in the folder `curves` of the user's data folder of Starbench, the one
the program uses for its data (Qt's `AppDataLocation` for "Starbench"/"Starbench":
`$XDG_DATA_HOME/Starbench/Starbench` or `~/.local/share/Starbench/Starbench` on Linux,
`~/Library/Application Support/Starbench/Starbench` on macOS, `%APPDATA%\Starbench\Starbench` on
Windows), or in the folder given to `set_curve_folder` or to the functions. Each is a file
`<identifier>.csv` in Starbench's own form: comment lines `# identifier:`, `# name:`, `# kind:`,
`# source:`, the header `wavelength_nm,value` and the points, numbers in the C locale written so
that they read back as the same doubles. `available_curves` lists the built-in curves, then the
curves of the collections and then the imported ones; an imported curve cannot take the
identifier of a built-in curve or of one of the collections, replaces an imported one only when
asked, and is written beside its file and renamed over it.
