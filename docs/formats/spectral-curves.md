<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Spectral curve files

A spectral curve gives the transmission of a filter, the efficiency of a sensor or the light of a white
reference for each wavelength. [Spectral curves](../procedures/spectral_curves.md) explains what Starbench
does with them. This page describes the four kinds of file: the text files you can import, the files in
which Starbench keeps imported curves, the files of its collections and the table of cameras. The origin
and the terms of the data stand in [Distribution review of bundled data](../data-licences.md) and
[Licensing](../licensing.md).

## Curve files

You import a curve from a text file with one point per line:

```text
# Example filter, made up
wavelength (nm);transmission (%)
380;0
400;92,5
700;95,1
720;0
```

### Lines and columns

- The text is UTF-8, with or without a byte order mark. Lines end with a line feed, with or without a
  carriage return.
- Empty lines and lines that start with `#` are skipped.
- The first other line is a header if its first field is not a number.
- The wavelength stands in the first column and the value in the second. The command line (`--column`) and
  Python can take another column for the value, such as the green of a file with red, green and blue in
  columns 2 to 4.
- The first line with numbers decides what separates the columns: a semicolon, if there is one; otherwise a
  tab; otherwise a comma; otherwise spaces. A line that has commas and also spaces between numbers counts as
  separated by spaces.
- Numbers have a decimal point and can have an exponent (`6.5e2`). If the columns are not separated by
  commas, a decimal comma is read too (`656,3;0,95`).

### Units

| Unit of | From the header | Without it |
|---|---|---|
| Wavelength | `nm`, `nanomet…`; `A`, `Å`, `angstr…`; `um`, `µm`, `micron…`, `micromet…`, alone or in brackets | micrometres if none is above 5, ångström if all are 1500 or more, otherwise nanometres |
| Value | percent, if the header of the column has `%` or the word `percent` | for a filter or a sensor percent, if any value is above 1; otherwise as written |

The header must reach the column of the values. Its columns can be separated by another mark than the
numbers, a comma, a semicolon or a tab, if there are as many of them. Otherwise its units are not read.
The names of units are read in capitals and small letters. The values of a
white reference are the energy per wavelength on any scale.

### Rules

- At least two points, with wavelengths from 100 to 3000 nm that never fall. Two points at one wavelength
  make a step.
- Values of at least 0, and not 0 everywhere. In a filter or a sensor no value above 1, or 100 %.

A file that breaks a rule is refused as a whole. The message names the line where there is one:

| Problem | Message |
|---|---|
| no numbers | "… has no lines of numbers" |
| too few columns | "2 columns, but the values are in column 3" |
| not a number | "'x' in column 2 is not a number" |
| two units | "the header names more than one unit of wavelength" |
| wavelength out of range | "the wavelength 50 nm is outside 100 to 3000 nm" |
| falling wavelength | "the wavelength comes after the larger one of line 4; wavelengths must rise" |
| third point at one wavelength | "the third point at the same wavelength" |
| value out of range | "the value -0.1 is below 0", "the value 120 is above 100 %" |

### What you add when importing

| Setting | Values | If you leave it out |
|---|---|---|
| Kind | `filter`, `sensor`, `white_reference` | must be given |
| Response, for the kind `filter` only | `filter` for the transmission of a filter, `colour_sensor` for one channel of a colour sensor, which has the efficiency of the sensor in it | it is not known which of the two the curve is |
| Identifier | 1 to 64 of the characters `a` to `z`, `0` to `9`, `_`, `-`, `.` | the file name without its extension in small letters, with one `_` for each run of other characters |
| Name | one line | the file name without its extension |

## Imported curves

Starbench keeps each imported curve in a file `<identifier>.csv`:

```text
# Starbench curve
# identifier: example_filter
# name: Example filter
# kind: filter
# response: filter
# source: Imported from example_filter.txt
wavelength_nm,value
380,0
400,0.925
700,0.951
720,0
```

| Line | Meaning | Can be missing |
|---|---|---|
| `identifier` | the identifier; the file must be named after it | no |
| `name` | the name shown | yes, then the file name |
| `kind` | `filter`, `sensor` or `white_reference` | no |
| `response` | `filter` or `colour_sensor`, for the kind `filter`; another value counts as missing | yes, as in files of versions before 0.2.1 |
| `source` | where the curve comes from | yes |
| `wavelength_nm,value` | header of the columns: nanometres; shares from 0 to 1, or any scale for a white reference | yes |

The rest are the points, with numbers that read back exactly. The rules for curve files hold here too.
Other lines with `#` are skipped.

**Where the files are.** In the folder `curves` of Starbench's data folder:

| System | Folder |
|---|---|
| Linux | `$XDG_DATA_HOME/Starbench/Starbench/curves`, or `~/.local/share/Starbench/Starbench/curves` |
| macOS | `~/Library/Application Support/Starbench/Starbench/curves` |
| Windows | `%APPDATA%\Starbench\Starbench\curves` |

The command line (`--folder`) and Python can use another folder.

**Writing.** The file is written under the name `<identifier>.partial` and then renamed. An imported curve
of the same identifier is replaced only when you ask for it. An identifier that a built-in curve or a curve of
a collection has is refused.

**Reading.** Every file with the extension `.csv` in the folder is read. One that cannot be read is left out
with a message, and the others are used. Messages are "… is not a stored curve (it has no identifier or
kind)", "unknown kind '…'" and "the file is not named after the identifier '…' of its curve". If a collection
brings a curve with the identifier of an imported one, the imported curve is left out with a message.

## Files of a collection

A collection is a folder with JSON files. A file holds one object or a list of
them, and each object is one curve, which `proxyFor` can give to further models. Files whose name
ends in `schema.json` are not read as curves.

| Member | Type | Meaning | Can be missing |
|---|---|---|---|
| `type` | text | `MONO_SENSOR`, `OSC_SENSOR`, `MONO_FILTER`, `OSC_FILTER`, `OSC_LPF` or `WB_REF` | no |
| `name` | text | name of the curve | no, nor empty |
| `model` | text | model; empty means the name | no |
| `manufacturer` | text | maker; empty or `n/a` means "Generic" | no |
| `dataSource` | text | where the values come from | no |
| `dataQualityMarker` | whole number, 1 to 5 | quality of the values | no |
| `version` | number, 1 or more | version of the curve | no |
| `channel` | text | colour of the channel; for `OSC_SENSOR` `RED`, `GREEN` or `BLUE` | only for the types other than `OSC_SENSOR` and `MONO_FILTER` |
| `comment` | text | remark | yes |
| `wavelength` | object | `units` (`nm`, `micrometer`, `angstrom` or `m`) and `value`, a list of numbers | no |
| `values` | object | `range` (1 or 100: the value that stands for the whole light) and `value`, a list of as many numbers | no |
| `proxyFor` | list of texts | only in the Starbench collection: other models of mono sensors that use this curve as an approximation | yes |

```json
{
  "type": "MONO_FILTER",
  "name": "Example red",
  "model": "Example set",
  "manufacturer": "Example",
  "dataSource": "made up",
  "dataQualityMarker": 3,
  "version": 1,
  "channel": "RED",
  "wavelength": {"units": "nm", "value": [580, 590, 690, 700]},
  "values": {"range": 1, "value": [0, 0.95, 0.94, 0]}
}
```

Members that are not in the table are ignored, and so is `proxyFor` in the Siril database. In the
Starbench collection it is allowed only in a file with a single object of the type `MONO_SENSOR`,
and the name of each model must give an identifier that differs from those of the file and of the
other models:

```json
"proxyFor": ["Example sensor B (mono)", "Example sensor C (mono)"]
```

A file with an object that breaks the format is left out as a whole. What the types mean, how values
are read that contradict their `range`, and how the identifiers are formed stands under
[How a file of a collection is read](../procedures/spectral_curves.md#how-a-file-of-a-collection-is-read).

## The table of cameras

`cameras.tsv` tells which sensor a camera has. It is a text with five fields per line, separated by tabs:

| Field | Meaning |
|---|---|
| 1 | maker |
| 2 | camera |
| 3 | sensor, as the collections name it |
| 4 | `colour` or `mono` |
| 5 | page that states the sensor |

Empty lines and lines that start with `#` are skipped. You can put a table of your own with the same name into
the folder of your imported curves;
[Which sensor a camera has](../procedures/spectral_curves.md#which-sensor-a-camera-has) says how both are used.
