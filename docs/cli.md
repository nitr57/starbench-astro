<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Command line

`starbench-cli` runs the engine of Starbench without the program's window: the processes on image
files, the frame operations, preprocessing, the star catalogue and the external tools. This page
lists every command with its options; `starbench-cli <command> --help` prints the same from the
program. What a process computes and its parameters are on the pages under
[processes](processes/README.md), and the steps on several frames under
[procedures](procedures/README.md).

## Commands

| Group | Commands |
|---|---|
| About | `licences`, `devices`, `tools` |
| One image file | `info`, `stats`, `line-profile`, `header`, `convert`, `processes`, `describe`, `apply` |
| Frames | `combine`, `superbias`, `defect-map`, `calibrate`, `cosmetic-correction`, `debayer`, `normalise`, `register`, `integrate`, `drizzle`, `stars`, `aberration`, `illumination` |
| Colour channels | `combine-channels`, `lrgb`, `split-channels`, `extract-luminance`, `separate-dual-band` |
| Mosaics | `match-fields`, `join-fields` |
| Spectral curves | `curves` |
| Sky | `solve`, `catalogue`, `objects` |
| Everything in one run | `preprocess` |

## Conventions

`starbench-cli --help` (also without arguments) lists the commands. Options are written
`--name value`; a command given an unknown option or an option without its value ends with a usage
message. Numbers take `.` as the decimal separator.

| Exit code | Meaning |
|---|---|
| 0 | Done |
| 1 | A file could not be read or written, a process failed, a device or the catalogue failed, an output exists, a licence was not accepted or a catalogue download stopped |
| 2 | Wrong arguments (the message is followed by the usage of the command), or problems that keep a preprocessing run from starting |
| 3 | Some frames failed (`normalise`, `calibrate`, `stars`, `register`, `cosmetic-correction`, `debayer`), or a step of `preprocess` |
| 4 | A `preprocess` run was cancelled |

Errors go to the error stream as `starbench-cli: <message>`, warnings as
`starbench-cli: warning: <message>`, and progress too (rewritten in place on a terminal, else a
line every 10 %; `--quiet` silences it where a command has it). Ctrl-C cancels a run.

**Files.** Images are read from FITS, XISF, TIFF and camera raw files. The output format follows
the name: `.fits`, `.fit`, `.fts`, `.xisf`, `.tif`, `.tiff`; commands that write many results or a
header take FITS and XISF only; PNG and JPEG are written by `convert` alone. A command that has
`--overwrite` refuses an existing output without it ("the file exists already; use --overwrite to
replace it") and never writes onto one of its inputs. `apply`, `convert`, `solve`,
`illumination`'s `--background` and `--flattened`, `aberration`'s `--mosaic` and `stars`' `--csv`
have no such option and replace an existing file, except that an image does not replace a Starbench
project, nor a file that holds several images, or tables beside its image. With `--overwrite` the
other commands replace such a file too. What the output format does not hold, and what was lost with
a replaced file, is said in warning lines; see [Image files](formats/image-files.md#what-a-file-keeps).

**Common options.** Where a command has them, `--threads <n>` limits the processor threads (0, the
default, is one per core), `--memory <MiB>` (at least 1) the memory budget (by default a quarter of
the installed memory, at least 2 GiB and at most 32 GiB), and `--device cpu|gpu|gpu:<index>` the
processor or a GPU device of `devices` (`cpu` by default). For a single quick step, such as a stretch,
the CPU is usually faster, because the image has to travel to the device and back.

**Lists of frames.** `combine`, `integrate`, `normalise`, `calibrate`, `stars`, `register`,
`cosmetic-correction` and `debayer` take frames as arguments and from `--list <file>`: a UTF-8
file with one path per line, empty lines and lines starting with `#` skipped, relative paths
against the current folder.

**Data numbers.** Some programs store counts of 0 to 65535 as floating-point numbers. When more than
half of the finite samples of such a file lie above 1, `convert`, `apply` and `illumination` divide
them all by 65535 and say so; `--as-stored` keeps them as stored, and the stretches and Curves then
refuse the image. An export to PNG or JPEG divides them in any case. DATAMIN, DATAMAX and a HISTORY
keyword record the division. `calibrate` and `preprocess` take such inputs back to 0 to 1 by a rule
of their own ([Calibration](procedures/calibration.md)); `--keep-data-numbers` of `calibrate` turns
that off. The other commands read the file as it is.

## About the program

`starbench-cli --version` prints the version. `starbench-cli licences` lists Starbench and the
software and data of other authors in this build, each with the name the command takes, its
version and licence; `starbench-cli licences <name>` prints that entry with its licence texts, and
`starbench-cli licences starbench` the GNU General Public License.

`starbench-cli licences <name>` with a name that is not listed ends with "no component is named".

### devices

```text
starbench-cli devices
```

`starbench-cli devices` lists the GPU devices Starbench can use and marks the one it chooses when
none is given, or explains why there is none. It prints a table of index, name, kind, driver, memory, Vulkan version and 64-bit support,
with `*` at the automatic choice, and the devices that cannot be used with the reason.

### tools

```text
starbench-cli tools [accept <tool> [--agreement <file>] [--path-only] [--i-accept-the-licence] | withdraw <tool>]
                    [--external-tool <tool>=<program>]... [--licence-file <file>]
```

Lists the external tools that bridges run: program, version, licence state, notes and the
environment variable (`STARBENCH_GRAXPERT`, `STARBENCH_STARNET`, `STARBENCH_SIRIL`,
`STARBENCH_RC_ASTRO`, `STARBENCH_DEEPSNR`, `STARBENCH_SKYSHOT`, `STARBENCH_PYTHON`). `accept` shows
the agreement of your installation and records your acceptance: you type `accept` at a terminal;
without a terminal it needs `--i-accept-the-licence`, and declining exits with 1. `withdraw`
removes the acceptance. `--path-only` prints the path of the agreement instead of its text, and
`--agreement <file>` selects the original text. If you accepted other terms before,
`--i-accept-the-licence` works only without `--path-only`, so that the new terms are shown. Which
tools there are and how to set them up: [External tools](user/external-tools.md); the terms:
[Licensing](licensing.md).

```sh
starbench-cli tools
starbench-cli tools accept starnet
```

## One image file

### info

```text
starbench-cli info <file> [--image <index or id>]
```

Reads an image file and prints the images it holds, the image used, the note of a project,
format, size, channels, sample format, keywords, when it was written, the display function, the
astrometric solution (centre, scale, rotation, radius, SIP order, and a note on distortion terms that
are not read) or why there is none, and the pointing, scale and epoch of the header. An `--image` that the file does not hold is an error
("--image names no image of ...").

### stats

```text
starbench-cli stats <file> [--with <statistic>,...] [--range <low,high>] [--region <x,y,width,height>]
                    [--luminance] [--image <index or id>]
```

Prints one row per channel: finite and non-finite samples, minimum, maximum, mean, standard
deviation, median and MAD, with six significant digits.

| Option | Values | Default |
|---|---|---|
| `--with` | `variance`, `average_deviation`, `biweight_midvariance`, `noise`, `extreme_positions`, `extreme_counts`, or `all`: more columns | none |
| `--range` | `low,high` with low below high: leaves out the samples at or outside it and counts them | all samples |
| `--region` | `x,y,width,height` inside the image: measures a rectangle | the image |
| `--luminance` | adds the luminance of a colour image | off |

See [Statistics](procedures/statistics.md).

```sh
starbench-cli stats input.xisf --with noise,extreme_counts
```

### line-profile

```text
starbench-cli line-profile <file> --points "x,y; x,y; ..." [--width <pixels>] [--spacing <pixels>]
    [--most-samples <n>] [--cross-at <pixels>] [--cross-length <pixels>]
    [--csv <file>] [--cross-csv <file>] [--overwrite] [--image <index or id>]
```

Reads each channel along a [line or path](procedures/line_profile.md). Give 2 to 1000 points in
order. The centre of the top left pixel is at `0.5,0.5`. The table gives the length, the spacing
used and the number of points read across the path. Each row gives the distance from the start,
the position, the number of points counted and the mean of each channel. Where the count is zero
the table shows `-`.

| Option | Meaning | Default |
|---|---|---|
| `--width` | Width to average across the path, 0.01 to 200 pixels | 1 |
| `--spacing` | Step along the path, 0.01 to 1000000 pixels | 1 |
| `--most-samples` | Limit per profile, 2 to 10000. The spacing grows if needed | 500 |
| `--cross-at` | Also take a perpendicular profile at this distance from the start, 0 to 1000000000 pixels and within the path | none |
| `--cross-length` | Length of the perpendicular line, 0.01 to 1000000 pixels. Needs `--cross-at` | 40 |
| `--image` | Image of a file that holds several, by index from 0 or by id | the first |

```sh
starbench-cli line-profile m31.xisf --points "10.5,20.5; 100.5,20.5; 100.5,80.5" \
    --width 5 --cross-at 90 --csv path.csv --cross-csv cross.csv
```

`--csv` writes the path to a file in place of its table. `--cross-csv` does the same for the
cross profile and needs `--cross-at`. The input and both outputs must refer to different files.
Both outputs are checked before writing. Use `--overwrite` to replace existing files.

The CSV is UTF-8 with a decimal point and a comma between fields. Lines starting with `#` give
the image and file names without folders, the path, width, spacing used and length. The columns
are `distance_px`, `x`, `y`, `count` and the values (`grey`, or `red`, `green`, `blue`, otherwise
`channel_1`, `channel_2`, …). A missing value is `nan`. With an astrometric solution the header
also gives the pixel scale and `distance_arcsec` follows `distance_px`. This distance is an
approximation using one scale for the whole image.

### header

```text
starbench-cli header <file> [--json] [--properties]
starbench-cli header <input> <output> --edit <edit>... [--edits <file>] [--samples u8|u16|u32|f32] [--overwrite]
```

With one file it prints every record of the header as a FITS header line; `--json` prints them as
JSON with typed values and the processes that read each keyword; `--properties` adds the typed
properties. With edits it writes a copy (FITS or XISF) with the header edited, as the process
[Image Header](processes/image_header.md) does. `--edits <file>` holds one edit per line and is
applied before the `--edit` options; the sample format of the output is that of the input if it is
u8, u16 or u32, else f32. A warning says so if the edits change a part of a
[flux calibration](methods/flux-scale.md#the-keywords). `--json` and `--properties` belong to showing, `--samples` and
`--overwrite` to editing.

```sh
starbench-cli header input.xisf --json
starbench-cli header input.fits output.fits --edit "set FILTER = 'Ha'"
```

### convert

```text
starbench-cli convert <input> <output> [--samples u8|u16|u32|f32] [--checksums]
                      [--quality <1-100>] [--longest-side <pixels>] [--as-stored]
                      [--image <index or id>]
```

| Option | Values | Default |
|---|---|---|
| `--samples` | `u8`, `u16`, `u32`, `f32`; a PNG takes `u8` or `u16`, a JPEG `u8` | `f32`; `u8` for PNG and JPEG |
| `--checksums` | XISF only: adds [checksums](formats/image-files.md#xisf) to the data blocks | off |
| `--quality` | 1 to 100, JPEG only | 92 |
| `--longest-side` | 1 to 65535 pixels, for JPEG to 65500; PNG and JPEG only | the image's size |

PNG and JPEG are exports for sharing: taken as sRGB and tagged so, without header keywords. Stretch
a linear image first. Integer samples limit values outside 0 to 1, with a warning that counts them.
If the ICC profile of a colour image is not sRGB, the colours of the file come out wrong. A warning says so,
names the profile and says whether `apply convert_to_srgb` can convert it; if so, run that on the
stretched image first. See [Image files](formats/image-files.md).

```sh
starbench-cli convert input.xisf output.jpg --longest-side 2048
```

### processes and describe

```text
starbench-cli processes
starbench-cli describe <process>
starbench-cli describe calibration|cosmetic_correction|debayer|star_alignment|local_normalisation|
    integration|drizzle_integration|plate_solve|masters
```

`processes` lists identifier and summary of every process of Starbench, marking with `*` those that
can run on a GPU device with the reference accuracy and with `+` those that run an external program.
`describe` prints a process's label, description, credits, whether it keeps the size, linearity,
selection, the GPU tolerance and fast variant, whether its external tool is found, and each
parameter with its option, type, allowed values, default, help and, if it is used only with some
values of other parameters, those values. An unknown name ends with
"unknown process 'X'; 'starbench-cli processes' lists them" (exit 2). A [script](scripts.md) you
allowed is named `script_...`; `processes` does not list it.

For the nine commands that work on frame files `describe` prints the settings only, by the names
that their windows, process icons and the [MCP server](developer/mcp-server.md) use, and names the
command. The options of the command can have other names and units; its `--help` lists them.

### apply

```text
starbench-cli apply <process> <input> <output> [--<parameter> <value>]...
    [--samples u8|u16|u32|f32] [--checksums] [--device cpu|gpu|gpu:<index>]
    [--gpu-accuracy reference|fast]
    [--external-tool <tool>=<program>]... [--external-time-limit <seconds>] [--licence-file <file>]
    [--local <folder>] [--cache <folder>] [--offline] [--bulk-limit <MB>]
    [--as-stored] [--common-area] [--image <index or id>]
```

Runs a process on an image and writes the result. Parameters not given keep their defaults; an
identifier such as `black_point` is given as `--black-point`. A value is `true` or `false`, a
number, the identifier of a choice, a text, or points written as `"x,y; x,y"`. A parameter that
takes images is given once per file, such as `--fields field1.xisf --fields field2.xisf`; an unknown or
repeated parameter is a usage error. Header keywords, the ICC profile (which `convert_to_srgb`
replaces by that of sRGB) and the display function are kept as far as the output format holds them, see
[What a file keeps](formats/image-files.md#what-a-file-keeps). A process whose result is not linear,
such as a stretch, drops the display function. Without `--samples` the output holds 32-bit floats.

| Option | Values and meaning | Default |
|---|---|---|
| `--samples` | `u8`, `u16`, `u32`, `f32` | `f32` |
| `--checksums` | Adds [checksums](formats/image-files.md#xisf) to the data blocks of an XISF output; a usage error for other formats | off |
| `--device` | A GPU device for processes that have a GPU implementation; others run on the CPU with a note. A failure of the device is an error, with no output; only if the device runs out of memory does the CPU compute the result, with a warning | `cpu` |
| `--gpu-accuracy` | `reference` or `fast` (the fast variant in 32-bit floats; needs a GPU device) | `reference` |
| `--external-tool` | `<tool>=<program>`; repeatable, one per tool | found by `tools` |
| `--external-time-limit` | Seconds a program may run, 0 for no limit | 3600 |
| `--licence-file` | The file of accepted licences | the shared one |
| `--local`, `--cache`, `--offline`, `--bulk-limit` | The catalogue, for processes that use it, as in [`catalogue`](#star-catalogue); other processes refuse them | |
| `--as-stored` | Keeps data numbers (see above) | off |
| `--common-area` | For `crop`: the area all frames cover, from the record of the stack or else its samples | off |
| `--image` | Which image of a file of several | the first |

Messages of the process go to the error stream, such as fitted factors or cautions. A tool that is
not found, or whose licence is not accepted, ends the command before the input is read.

Spectrophotometric colour calibration with the catalogue: see
[Colour calibration with the catalogue](#colour-calibration-with-the-catalogue).

Examples of other processes; each has a page under [processes](processes/README.md):

```sh
starbench-cli apply auto_stretch input.fits output.tif --background-target 0.2 --samples u16
starbench-cli apply midtone_stretch input.fits output.tif --black-point 0.002 --midtone 0.01
starbench-cli apply pixel_math input.xisf output.xisf --expression "v * 1.2 - 0.002"
starbench-cli apply graxpert_denoising input.fits output.fits --strength 0.5 \
    --external-tool graxpert=/path/to/program
```

## Frames

The procedure pages say what each command computes and explain every setting; this section gives
the call. `calibrate`, `cosmetic-correction`, `debayer` and `register` write their results under the
names of their inputs plus a suffix, and report a frame that fails and go on (exit 3) unless
`--stop-on-error`. `normalise` and `stars` go on too and have no such option. `combine`, `integrate`
and `drizzle` make one image from all frames.

### combine

```text
starbench-cli combine <output> <frame>... [--list <file>]
    [--rejection automatic|none|min_max|percentile_clipping|sigma_clipping|winsorised_sigma_clipping|robust_sigma_clipping]
    [--normalisation none|multiplicative|additive|additive_with_scaling]
    [--sigma-low <n>] [--sigma-high <n>] [--min-max-low <n>] [--min-max-high <n>]
    [--percentile-low <n>] [--percentile-high <n>] [--subtract <master>] [--no-cfa-sites]
    [--large-scale-flats] [--overscan <rectangles>] [--memory <MiB>] [--temporary-folder <folder>]
    [--threads <n>] [--device cpu|gpu|gpu:<index>] [--overwrite] [--quiet]
```

Combines frames of one size into a master ([Masters](procedures/masters.md)). Defaults:
`--rejection automatic` (none for 1 or 2 frames, percentile clipping for 3 to 5, or min/max with
normalisation `none`, robust sigma clipping for 6 to 9, robust winsorised from 10), `--normalisation
none`, `--sigma-low 4`, `--sigma-high 3` (both above 0), `--min-max-low 1`, `--min-max-high 1`,
`--percentile-low 0.2`, `--percentile-high 0.1` (0 or more). It prints the method, a table of the
frames (median, noise, scale, rejected, file) and warnings.

```sh
starbench-cli combine master_flat.xisf flats/*.fits --normalisation multiplicative \
    --subtract master_bias.xisf
```

### superbias

```text
starbench-cli superbias <master-bias> <output> [--rows] [--no-columns] [--transform median|starlet]
    [--layers <n>] [--keep-large-scale-in-means] [--trim <share>] [--threads <n>] [--overwrite] [--quiet]
```

Models the pattern of a master bias without its noise ([Masters](procedures/masters.md)).
Defaults: columns modelled and rows not, `--transform median`, `--layers 7` (1 to 10), `--trim
0.2` (0 to 0.4).

### defect-map

```text
starbench-cli defect-map <master-dark> <output> [--hot-sigma <k>] [--cold-sigma <k>] [--hot-share <q>]
    [--cold-share <q>] [--column-sigma <k>] [--neighbours automatic|adjacent|cfa] [--threads <n>]
    [--overwrite] [--quiet]
```

Writes the defective pixels of a master dark ([Cosmetic Correction](procedures/cosmetic_correction.md)).
Defaults: `--hot-sigma 20`, `--cold-sigma 20`, `--column-sigma 5` (0 turns a limit off),
`--hot-share 0`, `--cold-share 0`, `--neighbours automatic`.

### calibrate

```text
starbench-cli calibrate <output-folder> <frame>... [--list <file>]
    [--bias <master>] [--dark <master>] [--flat <master>] [--flat-dark <master>] [--overscan <rectangles>]
    [--dark-without-bias] [--detect-dark-bias] [--dark-scaling automatic|optimise|exposure_time|none]
    [--scale-dark] [--optimisation-threshold <k>] [--optimisation-window <pixels>]
    [--flat-normalisation automatic|per_channel|per_cfa_colour|per_cfa_site] [--flat-trim <share>]
    [--minimum-flat <n>] [--input-pedestal keyword|none|literal] [--input-pedestal-keyword <name>]
    [--input-pedestal-value <DN>] [--pedestal <DN>|automatic] [--pedestal-limit <share>]
    [--clip] [--no-clip] [--keep-data-numbers] [--keep-empty] [--no-noise]
    [--defect-map <file>] [--detect-defects] [--series-defects] [--hot-sigma <k>] [--cold-sigma <k>]
    [--star-fwhm <pixels>|automatic] [--defect-neighbours automatic|adjacent|cfa]
    [--cosmetic] [--cosmetic-dark] [--cosmetic-dark-hot-sigma <k>] [--cosmetic-dark-cold-sigma <k>]
    [--cosmetic-dark-hot-share <q>] [--cosmetic-dark-cold-share <q>] [--cosmetic-dark-hot-level <v>]
    [--cosmetic-dark-column-sigma <k>] [--cosmetic-defect-map <file>] [--cosmetic-defect-list <file>]
    [--cosmetic-no-detect] [--cosmetic-no-series] [--cosmetic-hot-sigma <k>] [--cosmetic-cold-sigma <k>]
    [--cosmetic-star-fwhm <pixels>] [--cosmetic-no-cfa-star-test] [--cosmetic-neighbours <rule>]
    [--format fits|xisf] [--sample-format float32|uint16|uint32] [--suffix <text>]
    [--existing fail|replace|skip] [--overwrite] [--stop-on-error] [--memory <MiB>] [--threads <n>] [--quiet]
```

Calibrates lights (or flats) with masters ([Calibration](procedures/calibration.md)); at least one
of `--bias`, `--dark`, `--flat` and `--overscan` is needed. `--overscan` takes
`"x,y,w,h; source > target; ..."`. Defaults: `--dark-scaling automatic`,
`--optimisation-threshold 3`, `--optimisation-window 0`, `--flat-normalisation automatic`,
`--flat-trim 0.05`, `--minimum-flat 0.005`, `--input-pedestal keyword` with keyword `PEDESTAL`,
`--pedestal automatic` (at most 1000 DN; 0 with `--no-clip`), `--pedestal-limit 0.0001`,
`--hot-sigma 5`, `--cold-sigma 5`, `--cosmetic-dark-hot-sigma 20`, `--cosmetic-dark-cold-sigma 20`,
shares 0, `--cosmetic-dark-column-sigma 5`, `--sample-format float32`, `--suffix _calibrated`,
`--format` that of the frame if it is FITS or XISF, else FITS, `--existing fail`.
`--series-defects` needs 8 frames or more; with fewer it finds nothing and the run goes on.
`--clip` excludes `--no-clip`, `--dark-without-bias` excludes `--detect-dark-bias`, and
`--scale-dark` excludes `--dark-scaling`. `--cosmetic` (cosmetic correction within the run, with
the `--cosmetic-...` options; `--cosmetic-dark` needs `--dark`) excludes `--defect-map`,
`--detect-defects` and `--series-defects`; `--overwrite` excludes `--existing`. Each frame is
reported as calibrated, failed, skipped, kept or not started.

```sh
starbench-cli calibrate calibrated/ lights/*.fits --dark master_dark.xisf --flat master_flat.xisf
```

### cosmetic-correction

```text
starbench-cli cosmetic-correction <output-folder> <frame>... [--list <file>] [--dark <master>]
    [--dark-hot-sigma <k>] [--dark-cold-sigma <k>] [--dark-hot-share <q>] [--dark-cold-share <q>]
    [--dark-hot-level <v>] [--dark-column-sigma <k>] [--defect-map <file>] [--defect-list <file>]
    [--no-detect] [--no-series] [--hot-sigma <k>] [--cold-sigma <k>] [--star-fwhm <pixels>|automatic]
    [--no-cfa-star-test] [--neighbours automatic|adjacent|cfa] [--line-pattern]
    [--line-pattern-lines rows|columns|both] [--line-pattern-step-limit <k>] [--line-pattern-pieces <n>]
    [--line-pattern-no-partial] [--line-pattern-object-limit <k>] [--line-pattern-scale <pixels>]
    [--line-pattern-not-per-colour] [--format fits|xisf] [--sample-format float32|uint16|uint32]
    [--suffix <text>] [--overwrite] [--stop-on-error] [--memory <MiB>] [--threads <n>] [--quiet]
```

Replaces defective pixels ([Cosmetic Correction](procedures/cosmetic_correction.md)). Defaults:
dark sigmas 20, `--dark-hot-share 0`, `--dark-cold-share 0`, `--dark-column-sigma 5`, `--hot-sigma
5`, `--cold-sigma 5`, `--line-pattern-lines both`, `--line-pattern-step-limit 8`,
`--line-pattern-pieces 1`, `--line-pattern-object-limit 3`, `--line-pattern-scale 64`,
`--sample-format float32`, `--suffix _cc`. A defect list has one line per defect, coordinates from
0, `#` for comments: `pixel X Y`, `column X [FIRST LAST]`, `row Y [FIRST LAST]`.

### debayer

```text
starbench-cli debayer <output-folder> <frame>... [--list <file>] [--method superpixel|bilinear|vng|rcd]
    [--pattern auto|RGGB|BGGR|GRBG|GBRG] [--output colour|channels|both] [--no-noise]
    [--format fits|xisf] [--sample-format float32|uint16|uint32] [--suffix <text>] [--overwrite]
    [--stop-on-error] [--memory <MiB>] [--threads <n>] [--quiet]
```

Makes colour images from raw mosaics ([Debayer](procedures/debayer.md)). Defaults: `--method rcd`,
`--pattern auto`, `--output colour`, `--sample-format float32`, `--suffix _debayered`.

### normalise

```text
starbench-cli normalise <output-folder> <frame>... [--list <file>]
    [--reference best_frames|best_frame|<file>] [--scale <pixels>] [--samples-per-scale <n>]
    [--no-brightness] [--no-outlier-rejection] [--frame-threshold <k>] [--reference-threshold <k>]
    [--lowest <v>] [--highest <v>] [--hot-pixel-radius <pixels>] [--fill-spacing <pixels>]
    [--faintest-snr <s>] [--rejection-limit <q>] [--growth <n>] [--most-stars <n>] [--saturation <q>]
    [--least-stars <n>] [--unmeasured skip|mark_invalid|offsets_only] [--reference-frames <n>]
    [--best-by star_signal|psf_signal_weight|stars] [--write-reference <file>] [--normalised-frames]
    [--suffix <text>] [--no-truncate] [--memory <MiB>] [--temporary-folder <folder>] [--threads <n>]
    [--device cpu|gpu|gpu:<index>] [--overwrite] [--quiet]
```

Writes `<name>.sbnorm` data files for [Local Normalisation](procedures/local_normalisation.md).
Defaults: `--reference best_frames` (a third of the frames, at least 3 and at most
`--reference-frames`, 20), `--scale 1024` (snapped to 32 to 8192 in fixed steps),
`--samples-per-scale 8`, `--frame-threshold 3.2`, `--reference-threshold 3`, `--lowest
0.000045`, `--highest 0.85`, `--hot-pixel-radius 2`, `--fill-spacing 32`, `--faintest-snr 40`,
`--rejection-limit 0.3`, `--growth 1`, `--most-stars 24576`, `--saturation 0.75`, `--least-stars
10`, `--unmeasured skip`, `--best-by star_signal`, `--suffix _n`. `--device` combines the reference of
`best_frames` on a GPU device, with the same data; the rest runs on the CPU.

```sh
starbench-cli normalise normalisation/ registered/*.fits
```

### register

```text
starbench-cli register <output-folder> <frame>... [--list <file>] [--reference <file>]
    [--model similarity|affine|projective] [--interpolation lanczos3|bicubic|bilinear|nearest]
    [--faintest <s>] [--largest <pixels>] [--minimum-pairs <n>] [--match-radius <pixels>]
    [--scale-tolerance <q>] [--allow-mirrored] [--distortion] [--align-channels] [--ringing-limit <q>]
    [--minimum-stars <n>] [--maximum-fwhm-ratio <r>] [--maximum-elongation <r>] [--maximum-rms <pixels>]
    [--record <file>] [--transforms-only] [--format fits|xisf] [--suffix <text>] [--overwrite]
    [--stop-on-error] [--memory <MiB>] [--threads <n>] [--device cpu|gpu|gpu:<index>] [--quiet]
```

Aligns frames by their stars ([Star Alignment](procedures/star_alignment.md)). Defaults: the
reference is chosen by the command, `--model projective`, `--interpolation lanczos3`,
`--faintest 5`, `--largest 16`, `--minimum-pairs 6`, `--match-radius 3`, `--scale-tolerance 0.1`, `--ringing-limit 0.3`,
`--suffix _registered`. `--record <file>` writes the registration record that `drizzle` reads, a
relative path inside the output folder; `--transforms-only` writes no frames and needs `--record`.
`--device` resamples the frames with Lanczos-3 and bicubic on a GPU device, with the same results; the
rest runs on the CPU.

```sh
starbench-cli register registered/ calibrated/*.fits --record registration.json
```

### integrate

```text
starbench-cli integrate <output> <frame>... [--list <file>] [--combination average|median|minimum|maximum]
    [--normalisation <mode>] [--rejection-normalisation <mode>]
    [--scale mad|average_absolute_deviation|biweight_midvariance]
    [--weights noise|snr|psf_signal|psf_snr|exposure_time|keyword|stored|formula|none]
    [--weight-keyword <name>] [--weight-formula <text>] [--minimum-weight <w>]
    [--weight-overshoot none|median|leave_out] [--overshoot-limit <r>] [--reference <n>|best]
    [--rejection <method>] [--sigma-low <k>] [--sigma-high <k>] [--min-max-low <n>] [--min-max-high <n>]
    [--percentile-low <q>] [--percentile-high <q>] [--cutoff <k>] [--fit-low <k>] [--fit-high <k>]
    [--esd-outliers <q>] [--esd-significance <a>] [--esd-low-relaxation <r>] [--gain <g>|header]
    [--read-noise <e>] [--scale-noise <q>] [--full-scale <DN>] [--no-clip-low] [--no-clip-high]
    [--large-scale low|high|both] [--large-scale-layers <n>|<low,high>]
    [--large-scale-growth <n>|<low,high>] [--range-low <v>|off] [--range-high <v>|off] [--maps]
    [--no-range-in-maps] [--no-noise] [--common-area-share <q>] [--crop-to-common-area]
    [--region <x,y,w,h>] [--local-normalisation <folder>] [--no-local-rejection] [--no-local-output]
    [--local-fallback] [--memory <MiB>] [--temporary-folder <folder>] [--threads <n>]
    [--device cpu|gpu|gpu:<index>] [--overwrite] [--quiet]
```

Integrates registered frames ([Integration](procedures/integration.md)). Normalisation modes are
`none`, `additive`, `multiplicative`, `additive_with_scaling`, `multiplicative_with_scaling` and
`local`; rejection methods `none`, `min_max`, `percentile_clipping`, `sigma_clipping`,
`winsorised_sigma_clipping`, `averaged_sigma_clipping`, `sensor_noise_clipping`,
`robust_sigma_clipping`, `robust_winsorised_sigma_clipping`, `linear_fit_clipping` and
`generalised_esd`. Defaults: average, `additive_with_scaling` for both normalisations, scale
`biweight_midvariance`, weights `noise`, `--minimum-weight 0.005`, `--weight-overshoot none`,
`--overshoot-limit 10`, `--reference 1`, rejection `winsorised_sigma_clipping`, `--sigma-low 4`,
`--sigma-high 3`, `--min-max-low 1`, `--min-max-high 1`, `--percentile-low 0.2`,
`--percentile-high 0.1`, `--cutoff 5` (0 none), `--fit-low 5`, `--fit-high 4`, `--esd-outliers
0.3`, `--esd-significance 0.05`, `--esd-low-relaxation 1`, `--gain 1` (`header` takes `EGAIN` of the frames), `--read-noise 10`,
`--scale-noise 0`, `--full-scale 65535`, large-scale rejection off (without `--large-scale`), its layers and growth 2, `--range-low 0`,
`--range-high off`, `--common-area-share 0.9`. `--maps` also writes `<name>_rejection_low` and
`<name>_rejection_high`, the share of the frames rejected at each pixel below and above the centre.

```sh
starbench-cli integrate output.xisf registered/*.fits --rejection sigma_clipping --reference best --maps
starbench-cli integrate output.xisf registered/*.fits --common-area-share 1 --crop-to-common-area
```

### drizzle

```text
starbench-cli drizzle <output> <record> [--scale <1-4>] [--drop-shrink <s>]
    [--kernel square|point|gaussian|circular] [--normalisation <mode>] [--rejection-normalisation <mode>]
    [--scale-estimator <name>] [--reference record|best] [--weights <name>] [--weight-keyword <name>] [--weight-formula <text>]
    [--minimum-weight <w>] [--weight-overshoot none|median|leave_out] [--overshoot-limit <r>]
    [--rejection <method>] [--sigma-low <k>] [--sigma-high <k>] [--min-max-low <n>] [--min-max-high <n>]
    [--percentile-low <q>] [--percentile-high <q>] [--cutoff <k>] [--fit-low <k>] [--fit-high <k>]
    [--esd-outliers <q>] [--esd-significance <a>] [--esd-low-relaxation <r>]
    [--no-clip-low] [--no-clip-high] [--gain <g>|header]
    [--read-noise <e>] [--scale-noise <q>] [--full-scale <DN>] [--range-low <v>] [--range-high <v>]
    [--tolerance <q>] [--no-grow] [--no-weight-map] [--common-area-share <q>] [--crop-to-common-area]
    [--memory <MiB>] [--temporary-folder <folder>] [--threads <n>] [--device cpu|gpu|gpu:<index>]
    [--overwrite] [--quiet]
```

Drizzles the frames of a registration record ([Drizzle
Integration](procedures/drizzle_integration.md)). Defaults: `--scale 2`, `--drop-shrink 0.8`
(above 0 up to 1), `--kernel square`, `--tolerance 0.8`, `--scale-estimator mad`, `--reference
record` (the reference frame of the record; `best` takes the frame of the highest weight); the other options have the defaults of
`integrate`, and `--range-low` and `--range-high` take `off` as there. It writes the image and a weight map
`<name>_weights`; rejection needs 3 frames. `--device` combines the first result, with
which the rejection compares the samples, on a GPU device, with the same image; the rest runs on the CPU.

```sh
starbench-cli drizzle output.xisf registered/registration.json --scale 2
```

### stars

```text
starbench-cli stars <frame>... [--list <file>] [--faintest <s>] [--largest <pixels>]
    [--profile gaussian|moffat] [--beta <b>] [--brightest <n>] [--csv <file>] [--threads <n>] [--quiet]
```

Measures the stars and prints per frame: stars, rejected, saturated, FWHM, arc seconds,
elongation, eccentricity, background, noise, weight ([Star measurement](procedures/star_measurement.md)).
Defaults: `--faintest 5`, `--largest 16`, `--profile gaussian`; `--beta` 1.5 to 10 needs
`moffat`. A frame that cannot be read, or a CSV that cannot be written, sets the exit code.

```sh
starbench-cli stars registered/*.fits --csv stars.csv
```

### aberration

```text
starbench-cli aberration <file> [--faintest <s>] [--largest <pixels>] [--profile gaussian|moffat]
    [--beta <b>] [--grid <n>] [--mosaic <file>] [--crop-size <pixels>] [--magnify <1-8>]
    [--reduce <1-8>] [--linear] [--separation <pixels>] [--threads <n>] [--quiet]
```

Tells what the stars say about the image and the optics and can write a mosaic of crops
([Star measurement](procedures/star_measurement.md)). Defaults: `--faintest 5`, `--largest 16`,
`--grid 3` (2 to 9), `--crop-size 256` (16 to 4096), `--magnify 1`, `--reduce 1` (one of the two
stays 1), `--separation 4` (0 to 64 pixels between the crops of the mosaic).

### illumination

```text
starbench-cli illumination <file> [--situation light|flat|corrected|stack] [--flat <file>]
    [--bias <file> | --dark <file>] [--cells <n>] [--tolerance <k>] [--no-dust] [--no-cfa]
    [--background <file>] [--flattened <file>] [--as-stored] [--threads <n>] [--quiet]
```

Measures how evenly an image is illuminated ([Field illumination](procedures/field_illumination.md)).
Defaults: `--cells 48` (16 to 128), `--tolerance 2.5` noise widths (2 to 10), the situation from the
header. `--bias` and `--dark` exclude each other. Without `--flat`, the master flat of a corrected
image or a stack is looked for as in the window; the command prints where it came from and which
files fit or do not and why, and of several that fit it takes none.

```sh
starbench-cli illumination input.fits --flat master_flat.fits
```

## Colour channels

### combine-channels

```text
starbench-cli combine-channels <output> [[<filter>=]<file>...]
    [--red <file>] [--green <file>] [--blue <file>] | [--preset rgb|sho|hso|hoo|h_ho_o|hs_o_o]
    | [--weights "a,b,..;...;..."] | [--colours <hue>[:<strength>[:<saturation>]],...] | [--colour <file>]
    [--space rgb|hsv|hsi|xyz|lab|lch] [--luminance <file>] [--strength <0-1>] [--threads <n>] [--overwrite]
```

Writes a colour image (FITS or XISF, 32-bit floats) from one-channel images of one size, in one way
of giving the channels: red, green and blue, a preset chosen by the filters of the sources,
weights, or colours; `--colour` changes a colour image and needs `--luminance`
([Combine Channels](procedures/channels.md)). `--space` defaults to `rgb`; `--strength` (1) goes
with `--luminance`. A colour of `--colours` is a hue in degrees (0 red, 120 green, 180 cyan, 240
blue) with an optional strength and saturation.

```sh
starbench-cli combine-channels output.xisf --red r.xisf --green g.xisf --blue b.xisf
starbench-cli combine-channels output.xisf --preset sho h_alpha=ha.xisf o_iii=oiii.xisf s_ii=sii.xisf
```

### lrgb

```text
starbench-cli lrgb <output> --red <file> --green <file> --blue <file> [--luminance <file>]
    [--<parameter> <value>]... [--threads <n>] [--overwrite]
```

[LRGB Combination](processes/lrgb_combination.md) on one-channel images; the parameters are those of
the process (`describe lrgb_combination`).

### split-channels

```text
starbench-cli split-channels <input> <output-folder> [--space <space>] [--format fits|xisf] [--overwrite]
```

Writes one file per channel or component, with suffixes such as `_R`, `_G`, `_B`. `--space` as in
`combine-channels`; `--format` is the input's if FITS or XISF, else FITS.

### extract-luminance

```text
starbench-cli extract-luminance <input> <output> [--kind lightness|luminance] [--threads <n>] [--overwrite]
```

Writes the brightness of a colour image as one channel; `--kind` is `lightness` by default.

### separate-dual-band

```text
starbench-cli separate-dual-band <input> <output-folder> [--<parameter> <value>]... [--format fits|xisf]
    [--threads <n>] [--overwrite]
```

Writes H-alpha and O III of a dual-band colour image as `_Ha` and `_OIII` files, with the parameters
of [Dual-Band Separation](processes/dual_band_separation.md).

## Mosaics

Mosaics on the command line: put every field onto the grid of all of them with `apply
sky_grid_reprojection`, naming all fields with one `--fields` each time, so that every run plans
the same grid (`--placement refined` refines the placements from the stars of the overlaps);
`starbench-cli match-fields` matches them to each other and saves each corrected field in a
folder under its own file name (`--reference catalogue` ties the gains to the star catalogue,
with `--local`, `--cache` and `--offline` as for the colour calibration); then `starbench-cli
join-fields` joins them, `--seam line` along seam lines, `--maps` also saving the coverage and
field index maps:

```sh
starbench-cli apply sky_grid_reprojection field1.xisf out/field1.xisf --fields field1.xisf --fields field2.xisf
starbench-cli apply sky_grid_reprojection field2.xisf out/field2.xisf --fields field1.xisf --fields field2.xisf
starbench-cli match-fields matched/ out/field1.xisf out/field2.xisf
starbench-cli join-fields output.xisf matched/field1.xisf matched/field2.xisf --maps
```

```text
starbench-cli match-fields <output-folder> <field> <field>... [--gains true|false]
    [--background constant|plane|curved] [--reference <field>|mean|catalogue] [--local <folder>]
    [--cache <folder>] [--offline] [--bulk-limit <MB>] [--threads <n>] [--overwrite]
starbench-cli join-fields <output> <field>... [--seam mean|line] [--feather <pixels>]
    [--noise-weights true|false] [--maps] [--threads <n>] [--overwrite]
```

`match-fields` needs at least two fields with different file names; the defaults are gains on,
`--background plane`, and the field with the most overlaps as reference. The catalogue options go
with `--reference catalogue`. `join-fields` defaults to `--seam mean`, `--feather 200` and noise
weights on; `--maps` also writes `_coverage` and `_fields`. See [Match
Fields](processes/field_match.md), [Join Fields](processes/field_join.md) and [Reproject to Sky
Grid](processes/sky_grid_reprojection.md).

## Spectral curves

```text
starbench-cli curves [--folder <folder>] [--search <text>] [--show <identifier>]
    [--import <file> --kind filter|sensor|white_reference [--response filter|colour_sensor]
     [--identifier <id>] [--name <text>] [--column <n>] [--replace]] [--remove <identifier>] [--suggest <image>]
    [--spcc-status | --download-spcc --allow-download]
    [--temperature-status | --import-temperature <file> | --reset-temperature]
```

`starbench-cli curves` lists the curves over wavelength that the colour calibration from star
spectra uses: filters (or the response of one channel of a colour sensor), sensor quantum
efficiencies and white references. Most built-in ones are computed from formulas: ideal red,
green, blue and luminance bands, narrowband filters of 3 and 7 nm for H-alpha, [O III] and
[S II], a flat quantum efficiency, black bodies of 5000, 5772 (the Sun's temperature) and 6500 K,
and spectra flat in energy, photons and frequency. Five white references are measured spectra:
the Sun (`sun_measured`) and the light of elliptical, S0, Sa and Sb galaxies (`galaxy_sb`, the
average spiral galaxy, is the recommended white for deep-sky images). They come from the
REFERENCE-ATLASES collection of the Mikulski Archive for Space Telescopes (the ReDCaT Team at
STScI, doi:10.17909/t9-khb7-4049): the CALSPEC solar reference spectrum (Bohlin, Dickinson and
Calzetti 2001; Colina, Bohlin and Castelli 1996) and the Kinney-Calzetti galaxy templates
(Kinney et al. 1996), used under CC BY 4.0, averaged to 2 nm and rescaled; `--show` prints each
one's source. Curves of your camera and filters you import from text files; they are kept in the
folder `curves` of Starbench's data folder and listed with the built-in ones:

```sh
starbench-cli curves
starbench-cli curves --search "H-alpha"
starbench-cli curves --import my_filter.csv --kind filter --identifier my_ha
starbench-cli curves --suggest input.xisf
```

`--column` is 2 or more (default 2). `--response`, for the kind `filter`, says whether the curve is
the transmission of a filter or a channel of a colour sensor, which has the efficiency of the sensor
in it; the list then says "imported, filter" or "imported, colour sensor". `--remove` removes an imported curve, `--show` prints one with
its source, `--suggest` says what the header of an image suggests for the camera.
`--spcc-status` and `--download-spcc --allow-download` check and fetch an optional collection of
curves; its terms are on [Distribution review of bundled data](data-licences.md), see
[Spectral curves](procedures/spectral_curves.md). The colour-temperature options manage the table of
[Star colour temperature](methods/star-colour-temperature.md) and are used on their own.

## Star catalogue

```text
starbench-cli catalogue query --centre <ra,dec> --radius <degrees> [--limit <G>] [--count <n>] [--epoch <year>]
    [--spectra] [--csv] [--local <folder>] [--cache <folder>] [--offline] [--bulk-limit <MB>]
starbench-cli catalogue download (--whole-sky | --centre <ra,dec> --radius <degrees>) --limit <G>
    [--spectra [--spectra-limit <G>] [--most-spectra <n>]] [--plan] [--local <folder>] [--cache <folder>]
    [--bulk-limit <MB>]
starbench-cli catalogue build <folder> --centre <ra,dec> --radius <degrees> --limit <G> [--spectra]
    [--spectra-limit <G>] [--cache <folder>]
starbench-cli catalogue coverage [<folder>] [--cache <folder>]
starbench-cli catalogue clear-cache [--cache <folder>]
```

`starbench-cli catalogue` gives stars of the Gaia catalogue
(see [Star catalogue](procedures/star_catalogue.md)): `query`
lists the stars in a cone, brightest first, `download` fills the downloaded catalogue (the whole
sky with `--whole-sky`, or a region with `--centre` and `--radius`, with `--spectra` if wanted;
`--plan` says what that takes and sends nothing; progress goes to stderr, and the same command
after Ctrl-C or a failure asks only for the rest), `build` fetches a region into a local
catalogue folder of your choice, `coverage` shows what a catalogue folder (or the cache) holds,
and `clear-cache` empties the cache, which the command line shares with the program. Queries use
the local catalogue (`--local`, by default the downloaded catalogue) and the cache first and ask
the Gaia archive (where it does not answer, the files of Gaia DR3 for bulk download and
then VizieR) with the system's `curl` program only for what is missing (`STARBENCH_CURL` names
curl if it is not on `PATH`); `--offline` sends nothing. `--centre` takes degrees or sexagesimal
text with the right ascension in hours:

```sh
starbench-cli catalogue download --whole-sky --limit 12 --plan
starbench-cli catalogue download --whole-sky --limit 12
starbench-cli catalogue download --centre 83.8,-5.4 --radius 3 --limit 15 --spectra
starbench-cli catalogue query --centre 05:35:17,-05:23:28 --radius 1 --limit 12 --offline
starbench-cli catalogue build field/ --centre 83.8,-5.4 --radius 2 --limit 16
```

Ranges and defaults: `--radius` above 0 up to 90 degrees; `--limit` G from -2 to 22 (12 for
`query`; `download` and `build` require it); `--count` 0 for all; `--spectra-limit` 15,
`--most-spectra` 20000; `--epoch` 2016.0 by default; `--bulk-limit` 0 to 10000000 MB (500). `--csv` prints the stars as CSV on the standard output; the summary then goes to the error stream.
A whole-sky download goes down to
G = 16 at most. An action refuses the options of another ("catalogue X does not take Y");
`download` takes no `--offline`. `clear-cache` never deletes the downloaded catalogue in its standard
folder, also not with `--cache`; to remove that catalogue, delete its folder yourself.
A download that fails or is stopped exits with 1. Terms: [Distribution review of bundled
data](data-licences.md); what is sent: [Privacy](privacy.md); the folders:
[Star catalogue](procedures/star_catalogue.md).

`--bulk-limit` is the most megabytes that one request may read of the files of Gaia DR3 for bulk
download. If the files it needs take more, they are left out and the next service is asked. The command
line has no question to ask, so 0 leaves these files out. In the program, 0 under **Ask before
downloading more than** asks at every query that needs them; the download window has no question either
and leaves them out. See [Star catalogue](procedures/star_catalogue.md).

## Plate solving

```text
starbench-cli solve <input> [<output>] [--centre <ra,dec>] [--scale <arcsec/pixel>]
    [--focal-length <mm> --pixel-size <um>] [--radius <degrees>] [--order <n>] [--timeout <seconds>]
    [--local <folder>] [--cache <folder>] [--offline] [--bulk-limit <MB>]
    [--blind when_needed|always|off] [--skyshot-index <folder>] [--external-tool skyshot=<program>]
```

`starbench-cli solve <file> [<output>]` plate solves an image with the same stars, searching
around the centre of an earlier solution, else the pointing of its header, unless `--centre` gives
one; `--scale` (arcsec/pixel) or
`--focal-length` (mm) with `--pixel-size` (µm) give the scale, `--radius` the search radius in
degrees (2), `--order` the SIP order (2, 0 for none), `--timeout` the most seconds (120, 0 for no
limit). It prints the solution, the stars matched, down to which G the catalogue's stars of the
last fit went and where they came from, and the residual, and writes the image with the solution
to `<output>` when given. Without a centre, or without a match around it, it asks Skyshot (see
[Plate Solve](procedures/plate_solve.md#blind-solving)) for the position:
`--blind when_needed|always|off` (when_needed),
`--skyshot-index <folder>` and `--external-tool skyshot=<program>` where they are not set in the
environment:

```sh
starbench-cli solve input.fits output.fits
starbench-cli solve input.fits --centre 83.8,-5.4 --scale 1.2
```

Ranges and defaults: `--scale` 0.01 to 3600, `--radius` up to 90 (2), `--order` 0 or 2 to 5 (2),
`--timeout` 0 to 1000000 (120). The written image holds 32-bit floats. `--centre` takes degrees or
sexagesimal text. An earlier solution of the image gives the centre and the scale before the other
keywords of the header do; the options go before both. Without a solution the command ends with "no
solution: ..." (exit 1). See [Plate Solve](procedures/plate_solve.md).

## Colour calibration with the catalogue

`starbench-cli apply spectrophotometric_colour_calibration` calibrates the colour of an image
with the same stars (see [Spectrophotometric Colour
Calibration](processes/spectrophotometric_colour_calibration.md)); it takes the catalogue
options `--local`, `--cache` and `--offline` besides its parameters, which `starbench-cli
describe spectrophotometric_colour_calibration` lists with the curves you can choose now. It
prints the factors it fitted, and `--factors given` with `--red-factor`, `--green-factor` and
`--blue-factor` applies factors without the catalogue:

```sh
starbench-cli apply spectrophotometric_colour_calibration input.xisf output.xisf
starbench-cli apply spectrophotometric_colour_calibration input.xisf output.xisf \
    --factors given --red-factor 1.1 --green-factor 1 --blue-factor 1.3
```

## Object catalogue

```text
starbench-cli objects status|sets|download|install <file>... [--set <name>,...] [--folder <folder>]
```

`starbench-cli objects status` shows whether the object catalogue of Annotation is stored,
`starbench-cli objects download` fetches it through curl (the files, servers and licences are in
`starbench-cli objects --help`), and `starbench-cli objects install <file>...` takes files fetched
by other means. `starbench-cli objects sets` lists the further catalogues, and `--set
sharpless,constellations,constellation_lines` fetches or shows those instead; `--catalogues
sharpless` of annotate
draws their objects. `starbench-cli apply annotate` then annotates a solved picture; `--objects`
gives the objects as text instead, one per line, as a layer keeps them:

```sh
starbench-cli objects download
starbench-cli objects install NGC.csv addendum.csv
starbench-cli apply annotate input.xisf output.tif --labels few --caption off
```

`--folder` (or the environment variable `STARBENCH_OBJECT_CATALOGUE`) names another folder; `sets`
takes no `--set`. See [Annotate](processes/annotate.md).

## preprocess

```text
starbench-cli preprocess [<arrangement>] [--frames <file or folder>]... [--bias <file or folder>]...
    [--darks <file or folder>]... [--flats <file or folder>]... [--lights <file or folder>]...
    [--output <folder>] [--preset quick|balanced|thorough] [--set <process>.<parameter>=<value>[@<scope>]]...
    [--on <process>[@<scope>]]... [--off <process>[@<scope>]]... [--existing fail|replace|skip]
    [--intermediate remove|keep-calibrated|keep-all] [--format input|fits|xisf] [--memory <MiB>]
    [--compare-content] [--device cpu|gpu|gpu:<index>] [--threads <n>] [--check | --plan] [--write <file>]
    [--report <file>] [--json] [--leave-out <light>]... [--take-back <light>]... [--quiet]
    [--local <folder>] [--cache <folder>] [--offline] [--bulk-limit <MB>]
starbench-cli preprocess --resume <output folder> [--check | --plan] [--device ...] [--threads <n>]
    [--leave-out <light>]... [--take-back <light>]... [--report <file>] [--json] [--quiet] [...]
starbench-cli preprocess --parameters <process>
```

Makes masters, calibrates, debayers, registers, reviews and integrates the frames of an arrangement
into the output folder, as the program's Preprocessing does; where switched on it normalises,
drizzles, combines colour and plate solves. The page [Preprocessing](procedures/preprocess.md) says
what the steps do; the file of an arrangement is that of `--write`.

| Option | Values and meaning | Default |
|---|---|---|
| `--frames`, `--bias`, `--darks`, `--flats`, `--lights` | Files and folders (with subfolders); `--frames` recognises the kind from IMAGETYP, folder and file names | |
| `--output` | The output folder: `masters/`, `stacks/`, `registered/<target>/registration.json`, `logs/` with `report.txt`, `report.json`, `run.log`, the arrangement as run and `journal.json`, and more folders by the steps that are on: [What is written](procedures/preprocess.md#what-is-written) | |
| `--preset` | `quick`, `balanced` or `thorough`: the values for all and which processes are on | `balanced` |
| `--set` | `<process>.<parameter>=<value>[@<scope>]`, repeatable | |
| `--on`, `--off` | Switch a process, for all or a scope | |
| `--existing` | `fail`, `replace`, or `skip` (takes steps whose frames and settings are unchanged, from the record of the run) | `fail` |
| `--compare-content` | With `skip`, compare frames by their content too | off |
| `--intermediate` | `remove`, `keep-calibrated` or `keep-all` | `remove` |
| `--format` | `input`, `fits` or `xisf` | `input` |
| `--memory` | 64 to 1048576 MiB per step | a quarter of the installed memory, 2 to 32 GiB |
| `--device` | For masters, the resampling of the registered lights, integrations, the reference of Local Normalisation and the first result of Drizzle Integration; the results are the same on a device | `cpu` |
| `--threads` | The threads of every step | one per core |
| `--check` | Prints the findings and runs nothing | |
| `--plan` | Also prints the steps and the keys of groups, targets and stacks | |
| `--write` | Writes the arrangement and runs nothing; with `--check` or `--plan` it also prints the findings or the plan | |
| `--report` | Writes the report into a file (JSON for a name ending in `.json`); not with `--check`, `--plan` or `--write` | |
| `--json` | The report, plan or findings as JSON | text |
| `--leave-out`, `--take-back` | Leave a light out by hand, or take it back; also with `--resume` | |
| `--resume` | Runs the last arrangement of an output folder with `skip`; takes no option that changes the arrangement and no arrangement file | |
| `--parameters` | Lists a process's parameters and prints nothing else; alone | |
| `--quiet` | No progress or log lines (`logs/run.log` keeps them) | |

The processes are `masters`, `calibration`, `cosmetic_correction`, `debayer`, `star_alignment`,
`frame_review`, `local_normalisation`, `integration`, `drizzle_integration`, `combine_channels` and
`plate_solve`. A scope is `kind:dark`, `group:<key>`, `target:<key>` or `stack:<key>`. Progress and
log go to the error stream, the report to the output. Ctrl-C cancels: the results of finished steps
stay, those of the step it stopped in and the intermediate files are removed, the logs are written,
and `--resume` goes on. One run at a time writes into an output folder.

Plate Solve takes
the catalogue options of `solve`: `--local <folder>`, `--cache <folder>`, `--offline` and
`--bulk-limit <MB>`. They are described under [`catalogue`](#star-catalogue).

Exit codes: 0 when every step was done (for `--check` and `--plan` when nothing keeps the run from
starting); 1 when a file could not be read or written; 2 for wrong arguments or problems that keep
the run from starting; 3 when a step failed, failed for some frames or was not run; 4 when cancelled.

```sh
starbench-cli preprocess --frames frames/ --output out/ --check
starbench-cli preprocess --frames frames/ --output out/ --set integration.rejection=sigma_clipping
starbench-cli preprocess --resume out/
```
