<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Process icon files

A process icon is a process with settings, kept on the workspace of the graphical program under a
name. It can also keep the settings of Calibration, Cosmetic Correction, Debayer, Star
Alignment, Local Normalisation or Integration, which use frame lists in windows of their own, or of
Plate Solve, which works on an image in a window of its own. Where the user switched on keeping
the icons between runs, the program keeps them in
`process-icons.sbicons` in the user's data location (`QStandardPaths::AppDataLocation`), and File › Save Process Icons… and
Load Process Icons… write and read other files of the same format. Files ending in `.sbicons` can
also be dropped onto the workspace. The code is in `app/src/process_icon_file.h`.

## Format

A file is a JSON object in UTF-8 with these fields:

- `format`: always `"starbench-process-icons"`.
- `format_version`: `"<major>.<minor>"`, now `"1.5"`.
- `program_version`: the version of Starbench that wrote the file; it is kept for the reader and
  never checked.
- `icons`: an array of icons, from the back to the front.

Each icon is an object with these fields:

- `process`: the identifier of the process (`ProcessDeclaration::identifier`), such as
  `"midtone_stretch"`.
- `name`: the name shown on the icon. Without one, the icon is named after its process.
- `parameters`: an object from parameter identifiers to values. Every value is a JSON string in
  the engine's text form (`ParameterSet::to_text`): numbers as `"0.15"`, whole numbers as `"3"`,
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

From version 1.2 an icon can name a command instead of a process: Calibration, Cosmetic
Correction, Debayer, Star Alignment, Local Normalisation, Integration, Drizzle Integration or Plate
Solve (`app/src/command_icons.h`). Such an icon has these fields in place of `process`,
`removed_part` and `selection`:

- `command`: the identifier of the command, `"calibration"`, `"cosmetic_correction"`,
  `"debayer"`, `"star_alignment"`, `"local_normalisation"`, `"integration"`,
  `"drizzle_integration"` or `"plate_solve"`.
- `parameters`: the options of the command's window, in the same text form as the parameters of
  a process; it is also the form in which the window keeps its options in the program's settings.
- `fields`: an object from keys to texts, the settings of the window that are no options. For
  `"calibration"`: `input_pedestal_keyword` (at most 68 characters), `suffix` (at most 255),
  and the masters `master_bias`, `master_dark`, `master_flat`, `master_flat_dark`, `defect_map`
  and `defect_list`, each a path or empty for none (at most 4096 characters); an icon written
  before `defect_list` existed has none. For
  `"cosmetic_correction"`: `suffix` (at most 255 characters) and the source files
  `master_dark`, `defect_map` and `defect_list`, each a path or empty for none (at most 4096
  characters). For `"debayer"`: `suffix` (at most 255 characters). For `"star_alignment"`:
  `suffix` (at most 255 characters). For `"local_normalisation"`: `reference_file` (a path or
  empty, at most 4096 characters) and `normalised_suffix` (at most 64). For `"integration"`
  and `"drizzle_integration"`: `weight_keyword` (at most 8 characters). For `"plate_solve"`:
  `right_ascension` and `declination` (at most 100 characters each), the centre as the window's
  fields take it (`"10 00 00"`, `"+30 00 00"`, or degrees as plain numbers), both empty for the
  centre of the image the icon is applied to.

The options of `"plate_solve"` are `scale` (`"image"`, `"pixel_scale"`, `"optics"` or
`"unknown"`; `"image"` takes the scale of the image the icon is applied to, from its header
keywords or its own solution, as a new window of Plate Solve does), `pixel_scale` (arcseconds per
pixel, 0.01 to 3600, used with `"pixel_scale"`), `focal_length` (mm, 1 to 100000) and `pixel_size`
(µm, 0.1 to 100), both used with `"optics"`, `search_radius` (degrees, 0 to 90) and
`distortion_order` (`"none"` or `"order_2"` to `"order_5"`). A centre or a scale that the window
took from the image's header is not written as numbers: it stays the image's, so that the icon
applied to another image takes that image's.

The masters are fields, since a calibration is set up with the same masters night after night:
a file of icons with an icon of Calibration names the paths of its masters, which a reader on
another computer may not have. So do the source files of Cosmetic Correction and the reference
file of Local Normalisation.

From version 1.5 an icon of a command also holds the files its window works on, as the window
holds them, in two more fields; each is written only where the window had something, and an
icon without it (of an earlier version, or kept from an empty window) leaves the window's as it
is when it is opened:

- `lists`: an object from keys to arrays of files, in the order of the window's list. Each file
  is an object with `path` (at most 4096 characters) and, where the list has them, `used`
  (`false` for a file switched off; written only then) and `marked` (`true` for the one file
  marked as the reference; written only then, at most one per list). At most 10000 files a list.
  The lists are `lights` of `"calibration"` and `frames` of the others but `"plate_solve"`;
  `used` belongs to the frames of `"star_alignment"`, `"local_normalisation"`, `"integration"`
  and `"drizzle_integration"`, `marked` to those of `"star_alignment"` and `"integration"`.
- `paths`: an object from keys to single paths (at most 4096 characters): `output_folder` of
  `"calibration"`, `"cosmetic_correction"`, `"debayer"`, `"star_alignment"` and
  `"local_normalisation"`; `local_normalisation_folder` of `"integration"`, the folder of the
  local normalisation data; `record`, `weight_map_file` and `output_file` of
  `"drizzle_integration"`.

In a Star Alignment frame list, an entry may have `image` in place of `path`. It holds the
name of an open image. The icon stores only the name. On opening the icon, a missing image
stays in the list until it is reopened, removed or switched off. The window's `output` value
`"open_images"` opens the aligned frames as new unsaved images, including a reference that is
part of the list. A registration record requires files for every enabled frame. Its external
reference may be an open image.

The frames of `"drizzle_integration"` come from its record: opening the icon reads the record
again and then switches off the frames the list says are not used. What a window measures of its
files (headers, the outcomes of a run) is not in the file. A file that is not there is reported
when the icon is opened, not when the file of icons is read: a master, a record or a folder stays
in its field; a file of a list is left out, and the others are loaded; a frame of Drizzle's record
stays in its list, marked as not found. An output folder or file is never reported, since the
run makes it.

The program writes every option and every field, including those at their defaults. An icon of a
command is not a step of a process sequence. An icon of Calibration, Cosmetic Correction,
Debayer, Star Alignment, Local Normalisation, Integration or Drizzle Integration is never applied
to an image; one of
Plate Solve is, by the command itself: it solves the image with the icon's settings and writes the
solution into its header keywords as Plate Solve does.

The program writes every parameter of the process, including those at their defaults, so that a
file says exactly what the icon does, also if another version changes a default. When reading,
parameters the file does not list keep the defaults of the running version, but a choice whose
default a version changed keeps the default it had before (`ChoiceParameter::stored_default`), so
that an icon written before the choice existed does what it did: the curve shape of Curves,
Akima for a new window, is Monotone in an icon that does not name it. Calibration's section
Cosmetic Correction (`cosmetic_correction` and the `cosmetic_...` options under it) is off by
default, so an icon written before it existed calibrates as before.

A parameter that the process fills in itself when a step or an adjustment layer is made
(`TextParameter::settled`: `kept_curves` of Dual-Band Separation and of Broadband Star Colour,
the imported curves kept with the settings) is written empty, whatever the window or the step
showed: an icon names its imported curves by their identifiers and reads them from the folder of
imported curves where it is applied, as a new window does. A file that gives such a parameter is
read as it is; the program empties it when it takes the icon.

## Example

```json
{
    "format": "starbench-process-icons",
    "format_version": "1.1",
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
        "dark_includes_bias": "true",
        "dark_optimisation": "optimise"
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
        "distortion_order": "order_3",
        "focal_length": "500",
        "pixel_scale": "1",
        "pixel_size": "3.76",
        "scale": "image",
        "search_radius": "5"
    }
}
```

## Reading

Reading a file never runs a process: it only checks names and values against the declarations
of the processes.

The whole file is refused, with a sentence that says why, when it is larger than 4 MiB, is not
JSON, is not a JSON object, has another `format`, has a `format_version` that is not two whole
numbers with a point, has a major version other than 1, has no `icons` array, or has more than
1000 icons. A file of a newer minor version (such as `"1.5"`) is read: what this version does not
know of it, such as fields it does not name, is ignored. Files of versions 1.0 to 1.3 are read as
before; a reader of version 1.1 leaves an icon of a command out, saying that it names no process,
a reader of version 1.2 reads an icon with `"result": "mask_image"` as one that makes the
selection, and a reader of version 1.3 reads an icon with `kept_model` as one that keeps no
model.

Each icon is checked on its own. An icon is left out, and named in the report with its number and
name, when it is not an object, its name is not text, it names no process or one that this
version does not have, its parameters are not an object, it names a parameter that its process
does not have, or a value is not a string, is longer than 32000 characters, or is refused by
`ParameterSet::set_from_text` (out of range, not a number, not one of the choices). The report
gives every refused parameter with the engine's words. An icon is never loaded with some of its
values: either all of them are read, or it is left out. An icon is left out too when it names both
a process and a command, names a command that this version cannot keep as an icon (such as
`"split_channels"`, or one it does not know), its `fields` are not an object, or a field is one
its command does not have, is not a string or is longer than the field allows. Options and fields
that an icon of a command does not list keep those of a new window.

A `removed_part` or `selection` that is none of its words is reported, and the icon is read with
the choice a new window has; a `result` that is none of its words is reported, and the icon makes
the selection. An icon whose position is missing goes to a free place on the
workspace. A position that is not
two whole numbers between −100000 and 100000 is reported and the icon goes to a free place too.
Names are cleaned: control characters become spaces, runs of spaces become one, and names are cut
to 200 characters.

When the program's own file has problems, the icons that could be read are shown, and the file
is copied to `process-icons-unread-<date>-<time>.sbicons` beside it before it is written again, so
that nothing in it is lost.

## Relation to the engine

An icon is a `ProcessStep` of `starbench/process_sequence.h` with a name and a position: the
process identifier and the parameter values, which the step keeps as `ParameterAssignment`s, are
written with `parameter_value_text` and read with `ParameterSet::set_from_text`, the text form
that `process_sequence.h` names for writing a sequence to a file. The engine has no file format
for sequences of its own; this format is the program's, and it adds only what the workspace
needs (names, positions, the window's choices, the file's version, and the icons of commands,
which are no steps). An icon applied to an image
runs through a process window of its process, which takes the icon's settings and choices and
applies them as Apply does; "Apply selected in order" does that for the icons one after the other,
each a step of the image's history. An icon of Plate Solve among them runs through the window of
Plate Solve, which solves the image with the icon's settings as Run does; its step is the one
Plate Solve writes, which changes the header keywords and not the pixels.
