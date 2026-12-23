<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Process icon files

A process icon is a process with settings, kept on the workspace of the graphical program under a
name. It can also keep the settings of a command with a window of its own, such as Calibration or Plate
Solve. [Process windows](../user/process-windows.md#keep-a-process-as-an-icon) says how icons are used.

A file of process icons ends in `.sbicons`. File › Save Process Icons… writes one, File › Load Process Icons…
reads one, and such files can be dropped onto the workspace. Where the user switched on keeping the icons
between runs, the program keeps them in `process-icons.sbicons` in its data folder (see
[Writing](#writing)).

## Format

A file is a JSON object in UTF-8 with these fields:

- `format`: always `"starbench-process-icons"`.
- `format_version`: `"<major>.<minor>"`, now `"1.6"`.
- `program_version` (optional): the version of Starbench that wrote the file; it is kept for the reader
  and never checked.
- `icons`: an array of at most 1000 icons, from the back to the front.

Each icon is an object with these fields. Only `process` is required, or `command` in its place (below).

- `process`: the identifier of the process, such as `"midtone_stretch"`.
- `name`: the name shown on the icon. Without one, the icon is named after its process.
- `parameters`: an object from parameter identifiers to values. Every value is a JSON string in
  the text form of the parameter: numbers as `"0.15"`, whole numbers as `"3"`,
  switches as `"true"` or `"false"`, choices by their identifier, such as `"subtract"`.
- `position`: `{"x": …, "y": …}`, the top left corner on the workspace in pixels.
- `removed_part` (from version 1.1): for a process that takes a part out of the image, such as
  the stars of a star removal, what its window does with that part: `"discarded"`,
  `"layer_added"`, `"layer_screened"`, `"image_added"` or `"image_screened"`. Written only when it
  is not `"discarded"`, which is what a file without it means.
- `kept_model` (from version 1.4): for a process that fits a model to the image, such as the
  background of Gradient Removal, what its window does with the model: `"none"`,
  `"separate_image"` or `"layer"` (a layer that corrects). Written only when it is not `"none"`,
  which is what a file without it means.
- `selection` (from version 1.1): for a process that makes a selection, how the new selection
  combines with the image's: `"replace"`, `"add"`, `"subtract"` or `"intersect"`. Written only
  when it is not `"replace"`, which is what a file without it means.
- `result` (from version 1.3): for a process that makes a selection, what Apply makes: the
  selection in the image, `"selection"`, or a new mask image of it, `"mask_image"`, which leaves
  the image as it is. Written only when it is `"mask_image"`. A file without it means
  `"selection"`, what every icon did before the choice existed, although a new window and an
  icon kept from the tool panel make a mask image.

These four are choices of the process window rather than parameters of the process: the icon keeps
them so that it does what the window did.

### Icons of commands

From version 1.2 an icon can name a command instead of a process: Calibration, Cosmetic
Correction, Debayer, Star Alignment, Local Normalisation, Integration, Drizzle Integration, Plate
Solve or Display Stretch. Such an icon has these fields in place of `process`, `removed_part`,
`kept_model`, `selection` and `result`; `name` and `position` are the same:

- `command`: the identifier of the command, `"calibration"`, `"cosmetic_correction"`,
  `"debayer"`, `"star_alignment"`, `"local_normalisation"`, `"integration"`,
  `"drizzle_integration"`, `"plate_solve"` or `"display_stretch"`.
- `parameters`: the options of the command's window, in the same text form as the parameters of
  a process; it is also the form in which the window keeps its options in the program's settings. The
  identifiers and values are in the parameter tables of
  [Calibration](../procedures/calibration.md#parameters),
  [Cosmetic Correction](../procedures/cosmetic_correction.md#parameters),
  [Debayer](../procedures/debayer.md#parameters),
  [Star Alignment](../procedures/star_alignment.md#parameters),
  [Local Normalisation](../procedures/local_normalisation.md#parameters),
  [Integration](../procedures/integration.md#parameters) and
  [Drizzle Integration](../procedures/drizzle_integration.md#parameters); those of the other two follow below.
- `fields`: an object from keys to texts, the settings of the window that are no options:

  | Command | Field | Longest text | Meaning |
  |---|---|---|---|
  | `calibration` | `input_pedestal_keyword` | 68 | keyword of the pedestal, `PEDESTAL` in a new window |
  | | `suffix` | 255 | suffix of the results, `_calibrated` in a new window |
  | | `master_bias`, `master_dark`, `master_flat`, `master_flat_dark`, `defect_map`, `defect_list` | 4096 | path of a file, empty for none |
  | | `master_bias_image`, `master_dark_image`, `master_flat_image`, `master_flat_dark_image`, `defect_map_image` | 255 | name of an open image in place of the file, empty for none |
  | `cosmetic_correction` | `suffix` | 255 | suffix, `_cc` in a new window |
  | | `master_dark`, `defect_map`, `defect_list` | 4096 | path of a file, empty for none |
  | | `master_dark_image`, `defect_map_image` | 255 | name of an open image in place of the file |
  | `debayer` | `suffix` | 255 | suffix, `_debayered` in a new window |
  | `star_alignment` | `suffix` | 255 | suffix, `_registered` in a new window |
  | `local_normalisation` | `reference_file` | 4096 | path of the reference, empty for none |
  | | `reference_image` | 255 | name of an open image as the reference |
  | | `normalised_suffix` | 64 | suffix, `_n` in a new window |
  | `integration`, `drizzle_integration` | `weight_keyword` | 8 | keyword of the weights |
  | `plate_solve` | `right_ascension`, `declination` | 100 | the centre as the window's fields take it (`"10 00 00"`, `"+30 00 00"`, or degrees as plain numbers), both empty for the centre of the image the icon is applied to |

  `display_stretch` has no fields. Where a field names an open image, it wins over the file of the same
  row. The icon keeps the name only, and the image is looked up when the icon is opened.
- `destination` (optional): where the results go, `"files"`, `"memory"` (new images) or `"both"`. It belongs
  to the commands on lists of frames except `star_alignment`, which has its option `output` for this. An icon
  without it means new images for `integration` and files for the others. Any other value is ignored without
  a word.

The options of `"plate_solve"` are `scale` (`"image"`, `"pixel_scale"`, `"optics"` or
`"unknown"`; `"image"` takes the scale of the image the icon is applied to, from its header
keywords or its own solution, as a new window of Plate Solve does), `pixel_scale` (arcseconds per
pixel, 0.01 to 3600, used with `"pixel_scale"`), `focal_length` (mm, 1 to 100000) and `pixel_size`
(µm, 0.1 to 100), both used with `"optics"`, `search_radius` (degrees, 0 to 90),
`distortion_order` (`"none"` or `"order_2"` to `"order_5"`) and `blind`, when
[Blind solve](../procedures/plate_solve.md) looks for the position (`"when_needed"`, `"always"` or `"off"`).
A centre or a scale that the window
took from the image's header is not written as numbers: it stays the image's, so that the icon
applied to another image takes that image's.

The options of `"display_stretch"` are `mode` (`"automatic"` or `"by_hand"`), `background_target` (0.01
to 0.5) and `shadow_clipping` (0.5 to 10) for the automatic stretch, `link_channels` (one stretch for all
channels), and for the stretch by hand `black_point` and `white_point`, from 0 to 1, and `midtone`, from
0.0001 to 0.9999. With a `midtone` of 0 or 1 the whole icon is left out. The same three with `green_` and
`blue_` in front are used when `link_channels` is `"false"`.

The masters are fields, since a calibration is set up with the same masters night after night:
a file of icons with an icon of Calibration names the paths of its masters, which a reader on
another computer may not have. So do the source files of Cosmetic Correction and the reference
file of Local Normalisation.

From version 1.5 an icon of a command also holds the files its window works on, as the window
holds them, in two more fields; each is written only where the window had something, and an
icon without it (of an earlier version, or kept from an empty window) leaves the window's as it
is when it is opened.

- `lists`: an object from keys to arrays of files, in the order of the window's list. Each file
  is an object with `path` (at most 4096 characters) or `image` (below) and, where the list has them, `used`
  (`false` for a file switched off; written only then) and `marked` (`true` for the one file
  marked as the reference; written only then, at most one per list). At most 10000 files a list.
  The lists are `lights` of `"calibration"` and `frames` of the others; `"plate_solve"` and
  `"display_stretch"` have none;
  `used` belongs to the frames of `"star_alignment"`, `"local_normalisation"`, `"integration"`
  and `"drizzle_integration"`, `marked` to those of `"star_alignment"` and `"integration"`.
- `paths`: an object from keys to single paths (at most 4096 characters): `output_folder` of
  `"calibration"`, `"cosmetic_correction"`, `"debayer"`, `"star_alignment"`, `"local_normalisation"` and
  `"integration"`; `local_normalisation_folder` of `"integration"`, the folder of the
  local normalisation data; `record`, `weight_map_file` and `output_file` of
  `"drizzle_integration"`.

An entry of a list may have `image` in place of `path`, except in the list of `"drizzle_integration"`. It
holds the name of an open image, not empty and at most 4096 characters. An entry with both leaves the
icon out. The icon stores only the name. On opening the icon, a missing image stays in the list until it
is reopened, removed or switched off. The value `"open_images"` of the option `output` of
`"star_alignment"` opens the aligned frames as new unsaved images, including a reference that is part of
the list; `"images_and_open"` writes the files and opens them. Only the window has these two values. A
registration record requires files for every enabled frame. Its external reference may be an open image.

The frames of `"drizzle_integration"` come from its record: opening the icon reads the record
again and then switches off the frames the list says are not used. What a window measures of its
files (headers, the outcomes of a run) is not in the file. A file that is not there is reported
when the icon is opened, not when the file of icons is read: a master, a record or a folder stays
in its field; a file of a list is left out, and the others are loaded; a frame of Drizzle's record
stays in its list, marked as not found. An output folder or file is never reported, since the
run makes it.

An icon of a command that works on frames is never applied to an image. One of Plate Solve is: it solves the
image with the icon's settings and writes the solution into its header keywords as Plate Solve does. One of
Display Stretch sets the display stretch of the image and makes no step.

### Parameters and their defaults

The program writes every parameter of a process and every option and field of a command, including those at
their defaults, so that a file says exactly what the icon does, also if another version changes a default.
One kind is left out: what was painted on one image, the strokes of a mask brush (`mask_strokes`). A file
that gives it is read without it.

When reading, parameters the file does not list keep the defaults of the running version. For a process
there is an exception: a choice or switch for which the program knows an earlier default takes that one,
so that an icon written before the choice existed does what it did: the curve shape of Curves, Akima for
a new window, is Monotone in an icon that does not name it. The options of a command always take the
default of the running version. Calibration's section Cosmetic Correction (`cosmetic_correction` and the
`cosmetic_...` options under it) is off by default, so an icon written before it existed calibrates as
before. A choice given by an identifier it had in an earlier version is read as its present one.

The imported curves that Dual-Band Separation and Broadband Star Colour keep with a step or an adjustment
layer (`kept_curves`) are written empty. An icon names its imported curves by their identifiers and reads them
from the folder of imported curves where it is applied, as a new window does. If a file gives `kept_curves`,
the program empties it when it takes the icon onto the workspace.

## Example

```json
{
    "format": "starbench-process-icons",
    "format_version": "1.6",
    "icons": [
        {
            "name": "Gentle stretch",
            "parameters": {
                "black_point": "0",
                "midtone": "0.15",
                "white_point": "1"
            },
            "position": {
                "x": 1128,
                "y": 874
            },
            "process": "midtone_stretch"
        },
        {
            "name": "Flatten",
            "parameters": {
                "correction": "subtract",
                "degree": "3",
                "keep_level": "true",
                "samples_across": "24",
                "tolerance": "2.5"
            },
            "process": "gradient_removal"
        }
    ],
    "program_version": "0.1.0"
}
```

An icon of Calibration, with the options shortened:

```json
{
    "command": "calibration",
    "fields": {
        "defect_list": "",
        "defect_map": "",
        "input_pedestal_keyword": "PEDESTAL",
        "master_bias": "/data/masters/bias.xisf",
        "master_dark": "/data/masters/dark_300s.xisf",
        "master_flat": "",
        "master_flat_dark": "",
        "suffix": "_calibrated"
    },
    "name": "Darks at -10",
    "parameters": {
        "dark_includes_bias": "yes",
        "dark_optimisation": "always"
    }
}
```

An icon of Plate Solve that takes the centre and the scale from the image it is applied to:

```json
{
    "command": "plate_solve",
    "fields": {
        "declination": "",
        "right_ascension": ""
    },
    "name": "Wide field",
    "parameters": {
        "blind": "when_needed",
        "distortion_order": "order_3",
        "focal_length": "500",
        "pixel_scale": "1",
        "pixel_size": "3.76",
        "scale": "image",
        "search_radius": "5"
    }
}
```

## Writing

- **Only what can be read back is written.** With more than 1000 icons, an icon beyond a limit of this page
  or a text of more than 4 MiB nothing is written. The message says why and which icon it is.
- **An existing file is replaced only after a question**, and as a whole: if writing fails, it stays. For a
  file of a newer format version a second question says that saving loses what this version does not know of
  it. **Save As...** there goes back to choosing a name.
- **The program's own file** is written shortly after each change and when the program ends.
- **While a [named workspace](../user/workspace.md#save-and-switch-workspaces) is open**, the program's
  own file is not written. The icons shown then belong to the workspace: Save Workspace writes them into
  its `.sbworkspace` file, in the field `icons`, as an object of the form described here. Closing the
  workspace brings back the icons from before.
- **Switching on "Keep the process icons between runs"** does not read an existing `process-icons.sbicons`.
  The icons on the workspace replace its contents. With an empty workspace the file stays until the first icon
  is made, which then replaces it. If the contents differ, the file is first copied to
  `process-icons-unread-<date>-<time>.sbicons` beside it, and the program log names the copy. Load Process
  Icons… brings the icons of the copy back.

## Reading

Reading a file never runs a process: it only checks names and values against the declarations
of the processes.

The whole file is refused when it is larger than 4 MiB, is not JSON with an object at the top, has another
`format`, has a `format_version` that is not two whole numbers of at most six digits with a point between
them, has a major version other than 1 ("The file has format version 2.0, which this version of Starbench
cannot read; it reads format version 1.x."), has no `icons` array, or has more than 1000 icons. A file of a
newer minor version is read: fields that this version does not know, in the file or in an icon, are ignored,
and a message on loading says that the file is of a newer version. They are gone when the icons are saved
again.

Each icon is checked on its own. An icon is left out, and named in the report with its number and
name, when it is not an object, its name is not text, it names no process or one that this
version does not have, its parameters are not an object, it names a parameter that its process
does not have, or a value is not a string, is longer than 32000 characters, or is refused by
the process (out of range, not a number, not one of the choices). The report
gives every refused parameter with its reason. An icon is never loaded with some of its
values: either all of them are read, or it is left out. One kind of value is changed instead: a number
between 0 and the least positive number its setting takes, as an older version could keep it, is raised to
that number, and the report says so. An icon is left out too when it names both
a process and a command, names a command that this version cannot keep as an icon (such as
`"split_channels"`, or one it does not know), its `fields`, `lists` or `paths` are not an object, or an entry
in them is one its command does not have, is of the wrong kind or is beyond its limit. Options and fields
that an icon of a command does not list keep those of a new window.

A `removed_part`, `kept_model`, `selection` or `result` that is none of its words is reported, and the icon is
read as if the field were missing: the part is discarded, the model is not kept, the selection replaces, the
process makes the selection. An icon whose position is missing goes to a free place on the
workspace. A position that is not
two whole numbers between −100000 and 100000 is reported and the icon goes to a free place too.
Names are cleaned: control characters become spaces, runs of spaces become one, and names are cut
to 200 characters.

When the program's own file has problems or is of a newer version, the icons that could be read are shown,
and the file is copied to `process-icons-unread-<date>-<time>.sbicons` beside it: at the start of the program
if it has problems, else before it is first written again.
The program log names the copy. If the copy cannot be made, the log says so and the file is left as it is.
Each later change of an icon tries the copy again. Until one succeeds, changes of the icons are not kept for
the next start.

## Versions

- **1.6** adds `destination`, the fields that name an open image and `image` in a list. Files of version 1.5
  can have them too, since they were written before the version was raised. A reader of version 1.5 that does
  not know them ignores `destination` and leaves out an icon with one of the others.
- **1.5** adds the files a window of a command works on: `lists` and `paths`.
- **1.4** adds `kept_model`. A reader of version 1.3 reads such an icon as one that keeps no model.
- **1.3** adds `result`. A reader of version 1.2 reads an icon with `"result": "mask_image"` as one that makes
  the selection.
- **1.2** adds icons of commands. A reader of version 1.1 leaves them out, saying that they name no process.
- **1.1** adds `removed_part` and `selection`.
- **1.0** is the first.

Starbench writes 1.6 and reads every 1.x. A field is read in a file of any 1.x, whichever version added it.

## See also

- [Process windows](../user/process-windows.md)
- [GUI](../developer/gui.md#process-icons), for the code
