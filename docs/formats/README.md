<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Formats

These pages specify the files Starbench reads and writes. How to open and save
images in the program is on [Opening and saving](../user/opening-and-saving.md).

## Images and projects

| Page | Which file, and who writes and reads it |
|---|---|
| [Image files](image-files.md) | FITS, XISF, TIFF and camera raw files: what Starbench opens and saves of each |
| [Header keywords](header-keywords.md) | The keywords in FITS and XISF files that Starbench reads by name or writes itself |
| [Export](export.md) | PNG and JPEG pictures for sharing: written by Starbench, which cannot open them |
| [Project files](project.md) | One image with its layers, masks and history: written by File › Save As and read by File › Open |
| [Process icon files](process-icon.md) | Processes with settings (`.sbicons`): written by File › Save Process Icons… and read by File › Load Process Icons… |

## Files of preprocessing

| Page | Which file, and who writes and reads it |
|---|---|
| [Registration record files](registration-record.md) | The transformation of each frame (`registration.json`): written by Star Alignment and Preprocessing, read by Drizzle Integration |
| [Local normalisation data files](local-normalisation.md) | The correction found for one frame (`.sbnorm`): written by Local Normalisation and Preprocessing, read by Integration |

## Curves and catalogues

| Page | Which file, and who writes and reads it |
|---|---|
| [Spectral curve files](spectral-curves.md) | Curves of filters, sensors and white references: text files you import, and the files Starbench keeps them in |
| [Star catalogue files](star-catalogue.md) | Catalogue stars on disk, one file for each tile of the sky: written and read by Starbench as local catalogue and as cache |
