<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Opening and saving

This page is about File › Open, Save, Save As and Export, and what each file keeps.

## Open images

- File › **Open…** (Ctrl+O) opens FITS, XISF, TIFF and camera raw files. Starbench does not open PNG
  or JPEG.
- File › **Open Recent** holds the last 10 files.
- Open starts in the folder you last opened or saved an image in, also after a restart.
- Drop image files from your file manager onto the main window. Folders and other files dropped with
  them are left out, and the console says how many. A drop without any image file is ignored without
  a message.
- An XISF or raw file with several images opens each in its own window. With more than 8, Starbench
  asks whether to open all or only the first. Of a FITS or TIFF file only the first image is opened.

A file that cannot be opened is reported. Floating-point files with counts up to 65535 are scaled to
0 to 1 with a notice; see [Value ranges](../methods/value-ranges.md). Which forms of each format are
read is on [Image files](../formats/image-files.md).

### Colour profiles

Starbench shows every colour image as sRGB. An image whose ICC colour profile describes another colour
space, such as Display P3, therefore shows wrong colours. Starbench tells you so when you open it:

| Image | What happens |
|---|---|
| Stretched already | A message box names the image and its profile. **Convert to sRGB** converts it with [Convert to sRGB](../processes/convert_to_srgb.md), as a step you can undo. **Leave as It Is** or Escape changes nothing |
| Linear by its looks | A note in the console and the status line. The tone curve of a profile does not fit linear data. If the image is stretched already, apply Convert to sRGB yourself |
| With samples in data numbers | A note in the console and the status line. Scale the image to 0 to 1 first |
| With a profile that Starbench cannot convert | A note that says why. Convert the image in the program it comes from |
| In a project, or brought back by a [workspace](workspace.md) | A note in the console only. You decided about it when you opened the image first |

- Starbench judges by the background: an image counts as stretched if the median of its samples is at 0.25
  or above, where the automatic display stretch would put it. A finished picture with a dark sky therefore
  looks linear to it.
- Several images opened together are named in one box, and its button converts all of them. Images that
  are still loading join the box while it is open. An image that you close leaves it. An image that no
  longer has the profile it was opened with is not converted, and the console says so.
- Nothing is said about an image without a profile, with an sRGB profile, or with one channel.
- Saving keeps the profile of the image in XISF and TIFF files.

### Camera raw files

A raw file opens as one channel with the sensor's colour filter pattern, without debayering and
without white balance. The header gets the capture data, such as exposure, ISO, camera and date. The
ISO setting stands in GAIN, by which darks are matched. Starbench never writes or replaces raw
files. Debayer does not know the 6×6 filter pattern, so such frames cannot be turned into colour.
Without debayering they give a grey stack. See [Debayer](../procedures/debayer.md).

## Save

- **Save** (Ctrl+S) writes an opened project straight back into its file. For any other picture the
  first Save opens Save As; later Saves use the same file, format and sample type.
- **Save As…** starts in the image's own folder; for an image without a file, in the folder you last
  opened or saved an image in. It offers:

| Format | Samples |
|---|---|
| FITS | 32-bit floating point or 16-bit integer |
| XISF | 32-bit floating point or 16-bit integer |
| XISF with layers (Starbench project) | keeps the layers |
| TIFF | 16-bit integer or 32-bit floating point |

**Compress losslessly** and **Add checksums** apply to XISF files, pictures and projects, and the image keeps
both for its next saves. With checksums, damage to the file is noticed when it is read; without them, a
damaged file can open with wrong samples. The [system's file dialog](#which-file-window-opens) offers the
compression as formats of their own. It cannot switch the checksums: an image keeps them if its file has
them.

An integer format limits values outside 0 to 1, and
the status line and the console say how many; see [Value ranges](../methods/value-ranges.md).

For a file chosen in Save As, Starbench asks before it replaces an existing one. A later Save writes
over the same file without that question, but Starbench warns if the file on disk changed since you
opened or saved it, or if more than the image would be lost with it. The question and the warning
name what would be lost:

- several images in the file, or tables beside its image, whichever file you replace,
- the layers of another Starbench project,
- when you save over the file the image came from: the layers of a project that was opened as a flat
  picture, or the parts of a project that Starbench did not read (see [Project files](#project-files)).

It then offers **Save**, **Save As…** and **Cancel**, which is the default.

After a save, the status line and the console say what the format does not hold of this image, such as
the header keywords in TIFF, and which formats do. The same loss is told once for an image, and again
when it or the format changes. They also name what a replaced file held beside its image. See
[What a file keeps](../formats/image-files.md#what-a-file-keeps).

## What counts as unsaved

An image has unsaved changes when

- its history stands at another state than at opening or at the last save,
- a layer is shown or hidden, or a mask switched off or on, otherwise than then,
- a snapshot, a history comment, a variant or the workflow was changed since, or
- it is a new image that was never saved.

A changed display stretch or view does not count, although a project stores them.

**Project data** are the selection, applied steps (also those saved by an earlier session),
snapshots, variants and a workflow. An image **has layers** if it has more than one, or if its one
layer has a mask, an opacity below 100 %, another blend mode than Normal, or is hidden. With layers
or project data, Save As proposes the project format.

### What a plain picture file loses

A FITS, plain XISF or TIFF file holds one picture: the layers are flattened. It does not keep
layers, masks, the selection, history, snapshots, variants or the workflow. FITS and XISF keep the
header keywords and the astrometric solution. TIFF keeps neither.

- If the image has layers, Starbench asks "Save the flattened image?"
- If it has project data but no layers, it asks "Save just the picture?"

The default answer to both is **Cancel**.

After such a save, an image with layers or project data still counts as having unsaved changes: the
title keeps its mark, and closing the image asks, because only the picture is in the file. Save it
as a project to keep the rest. An image without layers and project data counts as saved.

### Project files

A project is one XISF file that holds the layers, masks, blend modes, groups, adjustment settings,
selection, display stretch, view settings, history of applied steps, comments, snapshots, variants
and workflow. It does not hold undone steps, and undo does not carry over. Compatible XISF readers
can open the composite; saving the file in another program may discard the layers. If another
program cannot open it, save with **Compress losslessly** off. Details are on 
[Project files](../formats/project.md).

- If the composite was changed elsewhere, Starbench asks whether to open the layers as saved or the
  changed picture.
- A project whose format needs a newer Starbench, or with an adjustment layer whose process or
  setting this one does not know, opens as a flat picture. Saving over that file loses its layers,
  after a question.
- If only a snapshot or a variant has such an adjustment layer, just that one is left out, and a
  message names it. It is gone from the file when you save the project over it. Save asks before
  that.
- A project of a newer Starbench can open with its layers although this one does not know everything
  in it. A message says so, and Save asks before it writes over the file.
- If the layers are damaged but the picture is not, the picture opens as a flat picture, with a
  message that says why. Save it under another name, so that the layers might still be recovered.
  See [Project files](../formats/project.md#reading).
- The title bar of an opened project says "(project)".

## Export

File › **Export…** writes a PNG or JPEG copy of the picture you see, layers flattened. The image
itself does not change. In the window you choose:

- **Bits per sample** (PNG: 8 or 16),
- **Quality** (JPEG, 1 to 100, default 92; from 90 up the colours keep their full resolution, which
  small stars need),
- **Longest side** in pixels, to make a smaller copy,
- **As shown**, which applies the display stretch (off by default, and greyed out if the window
  shows no stretch). Without it, a linear image looks much darker than on screen.

An export loses layers, masks, history, the selection, header keywords and the astrometric solution.
Without As shown, an image whose samples are counts up to 65535 (data numbers) is divided by 65535
first. Values are then cut to 0 to 1 and rounded to 8 or 16 bits, and undefined pixels become black.
The file is tagged as sRGB. The status line and the console say how many values were cut. They also warn
if the image has a colour profile other than sRGB, since the colours of the file are then wrong. If the
warning advises it, apply [Convert to sRGB](../processes/convert_to_srgb.md) to the stretched image and
export again. Some profiles cannot be converted; the warning then gives the reason. See [Export](../formats/export.md).

## Closing and quitting

Closing an image window, **Close All Images** and quitting ask once about everything that would be
lost:

- images with unsaved changes (see above),
- images of which only the picture is saved, not the steps, layers and other project data,
- steps still running on these images; closing cancels them,
- when quitting, runs of tool windows, such as Preprocessing or Integration; quitting cancels them.

The buttons are **Discard** and **Cancel**, or, while something runs, **Cancel and Close** and **Keep
Running**. Enter and Escape close nothing. The undo history ends when the image closes.

If the question is about one image and nothing runs, it also has **Save**. That saves as File › Save
does, with the same questions, and closes only after the file is written; **Close All Images** and
quitting then go on as well. If you cancel the saving, or the file cannot be written, everything stays
open. An image of which only the picture is saved gets **Save As...** instead, which proposes a
Starbench project. For several images, cancel and save them first.

After a save as a plain picture, closing asks nothing once you undo back to the state as opened, as
long as the file you opened is still there unchanged.

An image that is being saved or exported can be closed; the file is still written. If that fails, a
message and the console say so. Quitting waits until the files are written, and Starbench stays open
if one could not be. **Keep Open** stops the waiting, not the saving.

Quitting also asks about unsaved process icons of the workspace and about a running star catalogue
download.

## Which file window opens

Where Starbench asks for files or folders, it opens its [File Browser](file-browser.md) as a dialog.
Edit › Settings › Appearance › Files, **Choose files with**, selects the system's file dialog
instead. In a sandboxed installation that is the default.

## See also

- [History and variants](history-and-variants.md)
- [Layers and masks](layers-and-masks.md)
- [File browser](file-browser.md)
- [Settings](settings.md)
