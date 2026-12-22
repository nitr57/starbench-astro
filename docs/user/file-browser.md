<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# File browser

File › **Browse Files…** (Ctrl+Shift+O) opens the File Browser, a window that lists the files of a
folder with what their headers say. It also serves as Starbench's file dialog; see
[Opening and saving](opening-and-saving.md).

## Move around

- **Back**, **Forward** and **Up** (Alt+Left, Alt+Right, Alt+Up; the mouse's side buttons go back
  and forward, Backspace in the list goes up). Type a folder in the path field and press Enter.
- At the left are Places, your **Favourites**, recent folders and drives. The pin button (Ctrl+D)
  adds the folder shown to the Favourites under a name you give it. You can also drop folders there.
- **Reload** (F5) lists the folder again. **Subfolders** includes the folders below, **Hidden
  Files** includes hidden ones.
- A folder on a network drive that does not answer does not freeze the window. After a moment it
  says "No answer" and offers **Stop Waiting**; **Try Again** lists the folder again.

Browsing changes nothing in your folders. Used as a dialog to choose a folder or a file to save, the
window also has **New Folder…**.

## Read the list

The box at the left of the filter row chooses which files are listed: all image files, one format
(FITS, XISF, TIFF or camera raw), the program's own files, or all files. Columns show what the
headers say, such as type, object, filter, exposure, date, temperature, gain and offset, binning,
size and whether there is an astrometric solution (WCS). The right-click menu of the column headings
shows more columns.

- Filter by type, filter, exposure and night, or by a part of the name. **Clear Filters** undoes it.
- **Group by** night, filter, exposure, type, object or folder.
- A frame whose temperature, gain, offset, binning or size differs from the others of its kind is
  marked.
- A summary below says what you have selected.
- While headers are read, **Stop** ends the reading; what was read stays.
- The right-click menu of a row has **Import as …** for curves, **Copy Path** and, with a window
  chosen under To, **Open as Images** (into the workspace). A Favourite's menu has **Rename**,
  **Remove from Favourites**, **Move Up** and **Move Down**.

**Details** shows the header of the current file at the right. "Written" is when the file says it
was written, "Modified" when the file system says it changed. **Preview** adds a small picture,
stretched as the program shows images. A preview that would read more than 32 MB over a network,
more than 256 MB elsewhere, or need more than 1 GB of memory waits for you to click its button.

## Open images

**Open** (Enter or a double click) opens the selected images and closes the window. The **To** box
can instead send them to an open window that takes frames, such as Integration; the button then says
**Add** and the window stays open. You can also drag rows onto the workspace or onto such a window.
Those windows have a **Browse…** button that opens the File Browser with them as the target. Their
**Add Files** and **Add Folder** start in the folder they added from last, and Add Folder takes
several folders when the File Browser is the dialog: select them with Ctrl or Shift and a click. The
system's dialog takes one.

**Review…** opens the selected images in Frame Review, or, with fewer than two selected, all images
shown.

## Program files and scripts

Choose Process icons, Scripts, Arrangements and registration records, Curves or Texts and logs as
the kind. A column says what each file holds, and in place of the preview the details show its
contents. **Open** then does what the menus do:

| File | Open does |
|---|---|
| process icons | loads them onto the workspace |
| arrangement | loads it into Preprocessing, replacing the one there without a question |
| registration record | reads it in Drizzle Integration |
| curve | asks its kind, then imports it for Spectrophotometric Colour Calibration |
| script of the script folder | opens its process |

A script outside the script folder is not opened; the window says why.

A text, a log or another file Starbench has no use for is handed to the system's program (also
**Open with the System's Program** in a row's menu). Programs are never started. If you select
images together with other files, the images open and the others are left out, with a note.

Scripts › **Open Script Folder** and **Open Log Folder** in the program log show their folders here.

Scripts › Add Sample Scripts copies the sample scripts that come
with Starbench into the script folder: Finishing, familiar sliders for the last touches on a
stretched image (exposure, tones, contrast, clarity, vibrance and saturation), which is also a
model for writing your own. Like every script, it runs only after you have allowed it.

## Limits

- Headers are read in the background and kept until the program ends.
- The File Browser does not delete, move or rename files.

## See also

- [Opening and saving](opening-and-saving.md)
- [Scripts](../scripts.md)
- [Process windows](process-windows.md)
