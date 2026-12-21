<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Opening and saving

This page holds text moved from the former documentation and is not rewritten yet.

## Export

<!-- MOVED FROM README.md 485-501 -->

File › Export writes the image as it is composed, its layers flattened, to a PNG or JPEG file for
sharing; the image keeps its own file, name and unsaved changes. After the file, a small dialog
asks for 8 or 16 bits per sample (PNG) or the quality (JPEG, 92 at first; from 90 up the colours
keep their full resolution, which small stars need), the longest side in pixels (empty for the
image's size; the image is resampled to it) and As shown, which applies the window's display
stretch so that the file looks as the window does. While the window shows the image stretched and
As shown is off, the dialog says in one line that the file will look darker than the screen. The
samples are taken as sRGB and the file is tagged so: PNG with its sRGB chunk, JPEG with a small ICC
profile that Starbench makes from the numbers of the sRGB standard (IEC 61966-2-1). Values outside
0 to 1 are clipped, and an image in data numbers is divided by 65535 first. Whenever a file is
written with integer samples (Save As with 8, 16 or 32 bits, Export, the frame windows' integer
outputs), the status line and the console say how many samples were limited, with the highest and
lowest; a floating-point format keeps them. No header keyword goes
into the file, since FITS headers can name observers, sites and instruments; only a comment names
the program. The dialog keeps its choices, the format and the folder for the next export. Starbench
does not open PNG and JPEG files, so Save As keeps to FITS, XISF and TIFF, which hold the samples,
the header and the display function the program works with.

## Saving

<!-- MOVED FROM README.md 503-527 -->

**File › Save** updates an open Starbench project. For a new image or a picture opened from
disk, the first save opens **Save As**. Subsequent saves use the file and sample format you
chose. If another window or program has changed the file, choose **Save As** and a different
name to keep both versions. Save As asks before replacing an existing file, including when
Starbench adds or changes the extension.

For XISF, tick **Compress losslessly** in **Save As** or choose a losslessly compressed
format in the system file dialog. This preserves the samples in the chosen format. Choose
32-bit floating point to avoid rounding or clipping to 16-bit integers. **Save** keeps the
compression choice.

Choose **XISF with layers (Starbench project)** to keep the composite and the editable
project in one file. Compatible XISF readers can open the composite as a 32-bit floating-point
image. If you enable **Compress losslessly**, the reader also needs to support Zstandard with
byte shuffling (`zstd+sh`). Leave it off for direct row access or for readers without that
support. Layers, masks and snapshots are always compressed.

Starbench reopens the [project](../formats/project.md) with its layers, masks, groups,
adjustment layers, selection and view. The title bar marks it "(project)". Saving a flat picture
leaves the image marked as modified if it has a selection, even when the selection is switched
off. Save a project to keep the selection. Saving the file in another program may discard the
layers. If the layers remain but the composite has changed, Starbench asks whether to
open the layers as saved or the changed picture. An XISF file of several images, or a camera raw
file with a series of exposures, opens each in a window of its own, named after the file and the
image's id; above eight images Open asks first.

## Camera raw files

<!-- MOVED FROM README.md 1040-1048 -->

The raw files of cameras (DNG, CR2, CR3, NEF, ARW, RAF, ORF, RW2 and others) open wherever images
and frames are chosen, as what the sensor recorded: an image of one channel with the colour pattern,
exposure, ISO, camera and date in its header, not debayered and not white balanced. Calibrate,
debayer and stack them as the frames of an astronomy camera; the frame tools write FITS or XISF
files, File › Save also TIFF, and the raw files are never written or replaced. The ISO setting
stands in GAIN, so that darks are matched by it. Debayer knows the 2 × 2 Bayer patterns; the 6 × 6
pattern of the X-Trans sensors of Fujifilm opens but is refused there. Registering such lights
without Debayer mixes the colours of their filters, so their stack is grey. Lights of Bayer, X-Trans
and monochrome cameras are stacked apart from each other.

## File dialogs

<!-- MOVED FROM README.md 1120-1127 -->

Wherever the program asks for files, a folder or a program (opening and saving, frames, output
folders, masters, curves, arrangements, process icons, external tools, also from Settings and other
dialogs), it asks with the File Browser, in a dialog of its own: Open, Choose, Choose This Folder or
Save, a name and a format to save, New Folder, and a question in the window before a file is
replaced. Asked for files that are no images, it shows name, size and date and, where it can tell,
what the file holds; asked for a program, it lists the programs and says why another file cannot
be one. Edit › Settings › Appearance › Files chooses the system's file dialog instead; it is the
default where the program runs in a sandbox.

## Dropped files

<!-- MOVED FROM docs/architecture.md 11734-11740 -->

- **Dropped files.** Image files dragged from a file manager onto the main window open as with
  File › Open (`MainWindow::dropped_image_files`, `open_files`): the local files whose extension
  names a format the engine reads (FITS, XISF, TIFF, camera raw), in the order given; folders, other
  files and addresses that are not local files are left out, and the console says how many. A drag
  without such a file is not taken. The window takes the drop wherever the widget under the pointer
  does not take the data itself, as the layer of the process icons does for files of icons and the
  preprocessing window for frames. Tested in `main_window_test.cpp`.

## The graphical program

<!-- MOVED FROM docs/architecture.md 11986-11995 -->

- **Saving.** Save updates an open project directly. For a picture, the first save opens
  Save As and a successful save sets the path, format and sample type for subsequent saves.
  `propose_save_file` prefers a project for editable data and otherwise follows the file's
  extension where possible. `with_save_extension` adds or replaces the extension before the
  user confirms replacement. Save checks the destination against the file identity recorded
  when the image was opened or last saved. A change prompts the user to replace the file,
  save elsewhere or cancel. For an existing destination, `ImageSession::save_as` serialises
  the final check, rename and capture of the new identity across sessions in the application.
  A new destination requires exclusive creation. The [project format](../formats/project.md)
  describes the remaining race with external writers.
