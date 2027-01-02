# Changelog

What changed in each version of Starbench, the newest first, in the manner of Keep a Changelog:
one section per version, with what was added, changed and fixed, and at the top the changes not
yet in a published version. Every version gets its section. The program shows this list under
Help › What's New.

## [0.2.9] - 2027-01-02

### Added

- View › Process Icons shows the process icons of the workspace as a list in a panel. Dragged out
  of the window it puts the icons on a second screen, where no window covers them. Hidden at first.
- In Annotation, the Poster style lets you centre a catalogue object, drag the photograph and
  zoom with the wheel, or fit the whole photograph between the margins.
- In the Layers panel, Ctrl+click and Shift+click select several layers. Duplicate, Group, Merge
  and Remove then act on all of them in one step; processes and painting still act on the active
  layer alone. The copies are selected afterwards, so Ctrl+J and Ctrl+E make one layer of the
  background and the stars to write on, and the originals stay.
- Duo Narrowband Calibration in the Colour group balances linear OSC images of H-alpha and O III
  using the sensor and filter curves, optionally with Gaia photometry. Keep a physical reference
  or balance the red and cyan contrasts of the nebula while retaining all three RGB channels.
- Edit › Settings › Tool Panel chooses which processes the tool panel at the left lists. Remove
  the tick of a process, or of a whole group, to hide it there. The search of the panel and the
  menus still have it.
- Sensor Noise Clipping in Integration and Drizzle Integration can take the gain from the headers of
  the frames (EGAIN): switch on Gain from the header. The noise measured on the frames then limits
  the read noise, so that fewer samples of stars are rejected by mistake. On the command line it is
  `--gain header`. The report of every run with this method names the gain and the read noise used,
  and whether the gain came from the header.

### Changed

- A process window opens with Preview on, so that the image shows at once what the process would
  do. Crop, your own scripts and the steps of the history open without it. To open every window
  with Preview off, as before, use the switch in Edit › Settings › Workspace.
- In Curves, the diagonal on which nothing changes is a yellow dashed line instead of a grey one.
- On the empty workspace, the images under Recently opened are listed in larger type.

### Fixed

- A panel shown from the View menu while its edge is folded unfolds the panels there as well, in
  the width they had.
- Renaming a process icon on the workspace no longer takes the keyboard back when you click
  elsewhere in the window.
- Calibration no longer applies a master upside down when its FITS file does not say in which order
  its rows are stored. Such masters left the hot pixels in the lights and added mirrored ones,
  without a warning. The hot pixels of the master dark now show which way up it lies, and a warning
  names every master that is turned.
- Make Master and Cosmetic Correction do the same with a master to subtract, a master dark or a
  defect map whose file does not say it. They read such a file from the top, and could correct the
  wrong pixels. Cosmetic Correction looks at up to 20 frames for that, and a warning says so if the
  order stays open.
- Calibration recognises a master dark free of its bias whose samples are counts up to 65535. Its
  median lies near 0, so it was taken for samples from 0 to 1 and ruined the calibrated lights.
- Calibration notices a master dark on the scale of another bit depth, such as 12-bit counts for
  lights that fill 16 bits. Such a dark took off a sixteenth of the dark current, often without a
  warning. Its hot pixels now show the factor. With the same exposure, temperature and gain in both
  headers the dark is multiplied by it, and a master bias on the same scale too; otherwise there is
  only a warning.
- Cosmetic Correction keeps the colours of raw colour frames whose files store their rows from the
  bottom up. The corrected frames named the wrong Bayer pattern, and Debayer mixed up their colours.
  Correct and debayer such frames again; those that went through Calibration first were right. XISF
  files that name the pattern only in their ColorFilterArray element lost it, and now keep it.
- Make Master, Integration and Local Normalisation name the right Bayer pattern for such frames too.
  Calibration warned of different patterns with their masters. If a flat was made by Integration, or
  with Scale Bayer sites separately off, the calibrated colours were wrong: make it and calibrate
  again. Integrating a rectangle that starts at an odd pixel now moves the pattern with it.
- The blinking lights of an aircraft and the pieces of a bright trail no longer count as stars in
  the PSF signal weight. They could give one frame several times the weight of the others. Frames
  calibrated before keep the values in their headers; calibrate them again to renew them.
- A favourite dragged downwards in the tool panel lands where the line shows it. It went one place
  too low.
- The tool panel keeps the favourites of scripts that are not loaded. They were lost as soon as
  another favourite was added, moved or removed.
- A message too long for its place, such as an error in a process window that cannot be resized,
  can now be read whole: it ends with Show All, and a click on it opens the whole text to select
  and copy. Until now only the tooltip showed the rest.
- The message over an image when a step or a preview fails is no longer cut off without a sign:
  it ends with Show All too, opens whole with a click, and breaks a long path instead of letting
  it run out of the box.
- After a run, the windows of Match Fields, Continuum Subtraction and the colour calibrations no
  longer grow beyond the workspace or the screen with their buttons out of sight, or cut off what
  they found. In a low window the findings scroll with the settings.

## [0.2.8] - 2026-12-28

### Changed

- Dynamic Range Compression, Unsharp Mask with Deringing or Star protection, Star Stretch and
  Arcsinh Stretch prepare only the parts of their computation on the graphics card that the
  settings need. Their first use after an installation or a new graphics driver takes less time,
  most of all for Dynamic Range Compression. The results are the same.

### Fixed

- On Windows, the Preprocessing window no longer opens far too high, and making it lower no longer
  leaves remnants of the window below it.

## [0.2.7] - 2026-12-27

### Added

- Convert to sRGB, a new process under Colour, converts an image with another colour profile, such
  as Display P3 or ProPhoto RGB, so that its colours are shown as they were meant.
  Starbench takes every colour image as sRGB, and until now such an image looked too pale. Colours
  that sRGB does not hold become paler until they fit, or keep their values below 0 or above 1 if
  you choose so. Profiles with tables and those for CMYK cannot be converted.
- Opening an image that is already stretched and whose colour profile is not sRGB now offers to
  convert it. Images opened together are asked about once. For an image that looks linear the
  console and the status line only name the profile.
- Exporting an image whose colour profile is not sRGB as PNG or JPEG now gives a warning, since the
  colours of the file come out wrong. An assistant gets it in the answer, as when it opens such an
  image.
- Image Header shows the name of an image's colour profile beside its size, and Python's
  `colour_profile` says whether the image needs converting.
- The new window Line Profile (Process › Information) shows the values of an image along a line
  that you draw on it, as a curve for each channel: how wide a filament is, how a gradient runs,
  where a seam lies.
- The line is drawn with one drag after Draw on Image. Its ends and the whole line can be moved
  with the mouse on the image or set as numbers.
- The width over which each value is averaged can be chosen. The distance is shown in pixels or, for
  a plate-solved image, in arcseconds.
- The values under the pointer, or at the place chosen with the arrow keys, are shown below the
  curve, and the image marks the place. All values can be copied as a table or saved as a CSV file.
- The command line and Python can measure image values along a line or path and across it.
  The command line can write the samples to CSV. Python returns NumPy arrays.

### Changed

- Dynamic Range Compression with Medians is about twice as fast on the graphics card with up to 7
  layers, because the image stays there from one layer to the next. The results are the same.

### Fixed

- Dynamic Range Compression with Overdrive and two or more iterations could give a clearly
  different result on the graphics card than on the processor, or fail there with an error, in
  images with pure white or black areas, such as burnt-out star cores or the borders of an aligned
  stack. The graphics card now gives the processor's result.
- Annotation keeps its settings: a new window and a new adjustment layer start with those it had
  last, also after a restart. Reset goes back to the defaults. What belongs to one picture, such as
  the caption's title and the objects to hide, is not kept.
- With Review before integrating on, a run of Preprocessing that stops for the review now opens
  Frame Review by itself on the lights of the first stack. Before, it only offered Review... on the
  Run page and seemed to hang. If Frame Review shows other frames, it asks before it replaces them.
- After the last step of a run, Preprocessing says that it reads the record of the run and its time
  goes on. Before, it said "The run starts." and its time stood still. Between two steps it no
  longer says "The run starts." either.
- Curves no longer hangs on the graphics card of some computers with Windows. A step with several
  curves computes them one after another again, as before 0.2.2, and takes longer on the graphics
  card. The results are the same.

## [0.2.6] - 2026-12-26

### Fixed

- Version 0.2.5 was tagged but never published: the last step of its release unpacked the package
  for Windows and then missed it. The step now keeps every package as it was built and tested. The
  program itself is the same as in 0.2.5.

## [0.2.5] - 2026-12-25

### Changed

- When the licence agreement of StarNet2 or DeepSNR differs from the one you accepted, a script can
  no longer accept it unseen: `starbench-cli tools accept` with `--i-accept-the-licence` then works
  only without `--path-only`, and Python's `accept_external_tool_licence` needs the fingerprint of
  the agreement that was shown.

### Fixed

- The check for updates and the requests to star catalogue services no longer send the languages
  set on your system.
- The packages now carry licence notices that were missing: those of the hash sets, the PixarLog,
  LogLuv and LZW compression and the fax decoder in libtiff and, on Windows, that of Qt's start-up
  code in the program.

## [0.2.4] - 2026-12-23

### Fixed

- On Windows, Starbench no longer crashes when a process or tool window opens, such as Faint
  Stars or Display Stretch.
- The tests of 0.2.3 failed in CI on a check of the documentation, and a system whose tests fail
  gets no package. The check passes again.

## [0.2.3] - 2026-12-23

### Fixed

- The update check on the Nightly channel reports a new package for your system as soon as it is
  ready, even if the CI run is still going or failed on another system.
- Gradient Removal by Reference with the H-alpha all-sky map as the reference and the background
  kept as a layer now writes the fitted surface into its step, as it does without the layer.
  Repeating the step needs neither the network nor the cached map any more.

## [0.2.2] - 2026-12-23

### Added

- New process Adaptive Histogram Equalisation in the Tone group brings out local contrast in a
  stretched image: every place gets a tone curve from the histogram of the region around it, with
  the steepness limited by Contrast Limit (contrast-limited adaptive histogram equalisation,
  also found by searching for "CLAHE"). Region sets the size of the surroundings, Amount mixes the
  result with the image, and in a colour image Brightness keeps the colours. It also runs on a GPU
  device and gives the processor's result bit for bit.
- Multiscale Detail has the setting Blend. Hard light is for stretched images: it strengthens
  detail less towards white and black and keeps values within 0 to 1. In a colour image it
  changes only the brightness and keeps the colours.
- Multiscale Detail has the presets Fine, Medium and Coarse. They strengthen structures of 1 to 4,
  8 and 16, or 32 and 64 pixels, keep the noise out and protect the stars.
- Python's `add_adjustment_layer` takes `mask_from_selection`.

### Changed

- A new adjustment layer takes an active selection as its mask and clears it, so that it acts only
  there. One undo brings the selection back.
- Star Alignment registers short series faster on processors with many threads: threads that were
  left idle now help. The registered frames are the same.
- Star Alignment and Preprocessing resample the frames on the graphics card chosen in the Device
  menu, with Lanczos-3 and bicubic and the same result as on the processor. The command line has
  `register --device`, Python `register_frames(device=...)`. The sine of the Lanczos kernel and
  the kernel's width are now computed the same way everywhere, so a registered frame can differ
  from one of an earlier version in the last digit of single samples. Where a frame is shifted by
  exactly half a pixel along both axes, a pixel at an outer corner of the area with values, where
  three quarters of the samples it would use are missing, now always gets the mean of those it has,
  not at times the nearest one.
- Applying a process and computing adjustment layers take less time and memory on large images,
  because the image is no longer copied first. The results are the same.
- Gaussian Blur up to radius 100, Unsharp Mask and other smoothings take less time on images with
  samples without a value, such as the empty borders of registered frames, on the processor and
  with the exact results of the graphics card. The results are the same.
- Curves with several curves in one step takes less time on the graphics card, which now computes
  them together instead of one after another. The results are the same.
- On the graphics card, Dynamic Range Compression takes less time on small images, and the fast
  preview of Masked Stretch takes a little less time. The results are the same.
- Image Integration with large-scale rejection takes less time, and the graphics card now helps
  with it. The results are the same.
- Dark Structure Enhancement, Multiscale Detail and Dynamic Range Compression with Medians take
  less time on the graphics card, which now computes most of their medians. The results are the
  same.
- The slider of an integer parameter now moves on the steps of the parameter, so it no longer
  gives values between them, such as a Region Size that is not a multiple of 4, or a number of
  stars such as Most stars of Flux Calibration that is not a multiple of 10.

### Fixed

- When a process that was running on a GPU device continues on the processor because the device
  refused memory, its progress no longer goes back.
- Closing or hiding Curves clears the clipping warnings switched on there, which stayed on the image
  before. Those switched on in the Histogram panel stay until it is folded or hidden, or shows
  another image.

## [0.2.1] - 2026-12-22

### Added

- A note, on opening too, names distortion terms of a header that are not read: `PVi_j`, and SIP
  terms where `CTYPE` does not end in `-SIP`.
- Python's `read_project` warns when it leaves something of a project out.
- Loading process icons of a newer Starbench says so, and saving over such a file asks first.
- The command line and Python name what a file format does not hold of the image, and which one
  does.
- XISF images and projects can be saved with checksums, so that damage to the file is noticed when
  it is read: **Add checksums** in Save As, `--checksums` on the command line, `checksums` in Python
  and for assistants. Off by default.
- After a save, the program says what the format does not hold of the image and which formats do,
  and what a replaced file held beside its image, such as tables or properties.
- Opening a project that was not read whole names what is missing, and saving over it asks first.
- Workspaces with process icons of a newer Starbench say so, and saving over them asks first.
- Assistants (MCP): `open_image` says what of a project was not read, and `save_image` returns notes
  on what is lost.
- Drizzle Integration names a replaced reference, a frame that dominates by its weight, and a PSF
  signal of an earlier profile.
- Preprocessing warns of settings of Calibration and Debayer that have no effect in a run.
- Take Suggestions sets the camera from the header in Flux Calibration too.
- The windows, Python and the MCP server name curve files and camera tables that were left out.
- Local normalisation data hold a fingerprint of their frame, and Integration warns if it changed.
- Integration and Drizzle Integration name a frame that dominates with a weight formula too.
- Calibration warns of a master flat that still holds its bias by its HISTORY.
- A superbias warns of its columns and rows without a value, which are NaN in calibrated frames.
- Reproject to Sky Grid: **Weigh star pairs by** chooses how strictly star pairs that lie off are
  weighed.
- Preprocessing notes that a stack and its drizzled stack are weighted differently.
- Drizzle Integration offers the cutoff of winsorised clipping and the values of linear fit clipping
  and generalised ESD, in the window, Preprocessing, the command line, Python and for assistants.
- `starbench-cli drizzle --reference` and Python's `reference` choose the frame the others are
  normalised to: that of the registration record or the best one.
- Drizzle Integration and Local Normalisation can use a GPU device when run on their own, for the
  integration they make on the way. The results are the same; many processor cores gain no time.
- Python: `starbench.convolve_with_image` convolves an image with another image as the kernel.
- Image Header warns when its edits change a part of the flux calibration in the header.
- Importing a curve asks whether to replace an imported one with the same identifier.
- Annotation: **From Files...** is always there, and the panel names the catalogues it took.
- The question before closing offers to save, where it is about one image and nothing runs.
- Restore Defaults in the settings says in its tooltip what it puts back.
- After a script that succeeds, the console shows the last lines of its error output.
- Gradient Removal shows and edits its sampling grid for an adjustment layer too.
- The command line's `describe` also shows the settings of the commands for frame files.
- A caution says when the result of an external program has samples without a finite value.

### Changed

- `stars` in a weight formula and in the automatic rejection rules of Preprocessing counts the
  detected candidates, as Integration and Frame Review already did. Registration still accepts
  frames by their fitted stars, and its record now holds both counts. A run resumed with older
  registrations counts fitted stars throughout the affected stack and says so in its log.
- Spectrophotometric Colour Calibration and Broadband Star Colour integrate the white reference
  over the same wavelengths as the stars, 336 to 1020 nm. A filter that reaches beyond them can
  give different colour factors; one inside them gives the same as before.
- In Wavelet Noise Reduction, Amount now acts on the colour over its whole range when Colour
  strength is below 1. Before, a low Amount could add colour noise there. Results at Colour
  strength 1 and above, the default included, are unchanged.
- Plate Solve keeps centring the solution of a very wide field for up to 256 rounds and reports
  when the fit does not converge, instead of accepting it with a remaining shift.
- Gradient Removal by Reference counts only positions that can be sampled when it checks that
  the reference covers enough of the image.
- Unclip Stars (Siril) removes a flux calibration from the header, because it scales the image.
- The documentation is reorganised. `README.md` is a short entry page, and `docs/` holds pages for
  users, the command line, Python, file formats and developers beside the legal documents. Every
  process and every method has a page of its own, and every command on frames is described on the
  page of its procedure. A page says what its subject does to an image and then gives its formulas
  with their sources, the meaning of each parameter, edge cases and what the tests check. The
  former `docs/architecture.md` is a short overview now.
- Integration says before the run, not after it, that a file it would write exists already.
- Image Header refuses an `EQUINOX` that would make the astrometric solution unreadable.
- Files of process icons have format version 1.6.
- `convert`, `apply`, `solve`, the images of `illumination` and `aberration`, and Python's
  `save_image` refuse to replace a Starbench project, and a file that holds several images, or
  tables beside its image.
- FITS and TIFF files of several images are counted, and saving over them asks, as for XISF.
- One question before a file is replaced names several images and tables in it, the layers of
  another project, and what of the image's own project was not read.
- Local Normalisation names a normalised frame of an earlier run that stays beside newer data.
- Assistants (MCP): `save_image` never replaces a file with several images or tables.
- Cancel is the default answer to "Save the flattened image?".
- The questions before deleting a snapshot or a variant say that it cannot be undone.
- Loading an arrangement in Preprocessing asks before it replaces one that is not saved.
- Closing a window while its run is going asks first; Close All Process Windows and quitting ask
  once and name everything that still runs.
- An image with applied steps stays marked as changed after a save as a plain picture, and closing
  it says that only the picture is saved.
- A workspace takes an image with applied steps only once it is saved as a Starbench project, and
  says so.
- Frame Review takes the total exposure of a stack in a weight formula, as Integration does.
- The windows of Debayer and Cosmetic Correction use as much memory as the other frame processes.
- Cosmetic Correction writes DEFHOT, DEFCOLD, DEFNAN and its sources and limits into the header.
- `calibrate --series-defects` prints how many defects were found and replaced.
- The report of Match Fields names the bends of a curved background that were held at 0.
- Plate Solve asks for more matching stars where chance could make them, so that it does not accept
  a wrong place in the sky.
- `solve --order 1` is refused; 0 fits no distortion.
- Star Measurement calls its count of measured stars **Stars fitted**.
- The help on the strength found by Arcsinh Stretch says when a colour image misses the target.
- Range Selection, Curves, Wavelet Noise Reduction, Calibration and Cosmetic Correction refuse a
  setting between 0 and its least value when it is set, not only when they run.
- Process icons with such a value are read with the least value, and a message says so.
- A preview of Annotation reads the objects again after Catalogues changed, as Apply does.
- Stars and spectra from VizieR and Gaia's files are kept one by one, also after a failure.
- Python: `starbench.apply` warns when a step removes the flux calibration.
- Broadband Star Colour warns when the white reference that the header names is missing.
- Local Normalisation rejects a trail in a reference of 6 to 9 frames; such references change.
- Integration and Drizzle Integration drop the flux calibration of the reference frame and say so.
- Integration's noise reduction counts frames alike with median, minimum and maximum.
- A frame with a date but no time belongs to the night of that date at western longitudes too.
- Calibration turns infinite samples into NaN, no longer into 0 or 1 or left infinite.
- Python's `calibrate_frames` adds an automatic output pedestal by default, as the command line
  does. Results change where samples would fall below 0; `pedestal=0.0` gives the former ones.
- Masters show their winsorised rejection as Robust winsorised sigma clipping, its name in
  Integration.
- Plate Solve keeps the last good round of its final fit when a later round fails.
- `solve` on the command line and in Python starts from an earlier solution of the image, as the
  window does; a centre or scale you give goes first.
- Placement refined from overlap stars weighs pairs less strictly; a mosaic refined anew can move
  slightly.
- Crop, Resample and Reproject to Sky Grid move the zero points of a flux calibration with the
  pixels.
- Drizzle Integration of raw colour frames rejects star cores in red and blue less readily, as it
  already did in green. Drizzled results of such frames change slightly.
- Dynamic Range Compression: with **Preserve hue** a grey or white pixel stays without colour, and
  a nearly grey one gets little. They got random hues before, often red.
- Auto Stretch, Range Selection and the display stretch measure only the channels shown. Results
  change for images with an alpha channel or more than three channels.
- Auto Stretch with **Link channels** off leaves channels after the third as they are.
- Histogram Stretch takes a grey image also when the points of a single colour channel, which it
  does not use, contradict each other.
- An adjustment layer whose settings do not suit the image is refused when it is added.
- Star Selection follows the halos of stars a little farther: selections can be slightly larger.
- Flux Calibration leaves out stars without a spectrum whose colour no star with one has.
- Flux Calibration can refuse a field with few spectra that it measured before.
- An entry in your own `cameras.tsv` replaces Starbench's entry for the same maker and camera.
- The message about a missing stars image of StarXTerminator gives the program's last output.
- The question before a script runs also shows the modules it imports from the script folder.
- A script that imports such modules is asked for once more, and again when one of them changes.
- Compiled Python modules in the script folder no longer run, since they cannot be shown.
- The console shows every call of an assistant, also checks, questions for a run and unknown tools.
- The question about a script writes characters that are not seen as their numbers.
- Join Fields with seam lines names for each overlap how many of its stars lie in a band.
- Help texts say what Rejection counts in, what a saturation level of 0 does and what Few labels.
- The table of header keywords names more of the keywords that Starbench reads.
- `starbench-cli describe` and Python (`used_when`) say when a parameter is used.
- Many help texts of processes and windows say more exactly what a setting does.
- A Python program that a script starts itself finds no modules beside it (`PYTHONSAFEPATH`).
- The credits of eleven processes name more exactly whose ideas and methods they take up.
- The import of a curve says if it would replace one of another kind, such as a filter by a sensor.
- If the stored file of an imported curve is damaged, the import asks whether to replace it.
- Star Alignment adapts pixel size and scale in the header where the scale differs by 0.5 % or more.
- Match Fields measures the stars of an overlap with the same circle in both fields. Over a bright
  nebula the gains of fields of unequal seeing were several percent off. Where the seeing differs,
  the gains can now be 1 % to 4 % off with star widths of 3 and 4 pixels, more where they differ
  more, also without a nebula.

### Fixed

- Continuum Subtraction uses the third continuum image's own filter when the second is left
  empty.
- Annotation no longer stops when a shared marker separates into two kinds and the legend is
  drawn without a caption, and reports only the legend entries it draws.
- Annotation finds the nearest matching entry of another catalogue also for large objects whose
  centres lie more than a degree apart.
- Plate Solve returns to the last successful catalogue depth when a deeper request fails, and
  leaves stars that cannot be projected back into the image out of the match count and the RMS.
- An observation date that does not exist, such as 31 February, is no longer read as a day of
  the following month.
- Broadband Star Colour takes the choice under Other stars when a black body gives no finite
  colour, and warns when the white reference or the typical star gives no usable colour.
- Field Illumination estimates the error at the centre of the map also when no cell could be
  measured there, where it showed 0 % before.
- New Flattened in Field Illumination sets the samples to NaN where the background cannot be
  divided out, keeps the rest of the image and reports how many pixels were affected. A
  background that is not positive at the centre is refused.
- Cosmetic Correction counts a cold pixel of the master dark that exceeds the hot level once,
  as hot.
- Cutoff in Integration and the limits on star width and elongation in Star Alignment no longer
  offer values between 0 and 1, which the commands cannot use: 0 switches the limit off, and
  the smallest setting is 1. A stored value in between falls back to the default with a notice
  when a Preprocessing arrangement is loaded.
- Star Alignment uses the right interpolation width where a perspective transformation and a
  distortion correction act together.
- Star Measurement leaves out a star whose Moffat window holds fewer than 12 usable pixels.
- On images taller than 65,536 rows, distances to the nearest selected pixel are right.
- The suggested display stretch stays valid when Shadow clipping is 0 and the background falls
  on the black point.
- Gradient Removal by Reference refuses a vignetting model whose mean scale is zero or not
  finite.
- Help texts and messages now say what the program does: Integration's linear fit clipping and
  generalised extreme deviate also run on the GPU; Skip empty frames in Calibration keeps a
  light with any finite sample other than 0; Strength in Add Narrowband ranges from 0 to 4;
  Flux Calibration's larger aperture ends at 5 FWHM; Spectrophotometric Colour Calibration can
  change the green factor; Midtone in Histogram Stretch lies between the black and the white
  point; Automatic in Gradient Removal by Reference leaves survey maps unchanged; the warning
  of Dual Band Separation about a weak channel no longer says that the channel takes no part;
  Arcsinh Stretch names Black point from when it suggests a lower black point; and Python's
  help of Wavelet Noise Reduction and Wavelet Sharpening describes their fast GPU variants.
- Drizzle Integration no longer replaces one of its own frames or the registration record, neither
  in the window nor over MCP.
- Local Normalisation keeps the normalised frame of an earlier run when the new data file cannot be
  written.
- Local Normalisation no longer replaces one of its frames, neither with the reference it saves nor
  with a normalised frame where a folder is reached through a link.
- Projects with two, four or more channels open again when they hold a snapshot or a variant.
- A project with a step of an unknown kind, written by a newer Starbench, opens as a flat picture.
- A project with damaged layers opens as its picture, if that is whole.
- The File Browser no longer says that Open opens every image of a FITS or TIFF file.
- An unknown process in a snapshot or variant leaves out only that one, not all layers.
- A file of process icons that could not be read whole is never overwritten without a copy.
- Switching on "Keep the process icons between runs" first copies the icons kept before.
- `catalogue clear-cache --cache` no longer deletes the downloaded catalogue in its standard folder.
- The command line and Python keep the right Bayer pattern of bottom-up FITS files and of XISF files
  that give it as an element.
- A save or export that fails after its image was closed is reported.
- Quitting waits for files being saved, and stays open if one could not be written.
- Crop, Rotate and Resample remove a record of the common area that belongs to another image size.
- Crop to the common area leaves out holes without values also inside a border of zeros.
- Drizzle Integration: the low and high limit can be set with every rejection method.
- Drizzle Integration resamples as Star Alignment does with a perspective and a distortion.
- Integration's message about a median or spread of 0 names the reference if that is the cause.
- Integration gives the right reason for frames left out because their weight is far too high.
- Integration leaves out frames marked invalid also when Global where missing takes effect.
- A process icon of Integration without an output folder leaves the folder of the window as it is.
- Debayer: files of one channel carry the PSF signal of their own channel, not that of red.
- Superpixel debayering doubles the pixel scale in PIXSCALE and SCALE too.
- Automatic neighbours no longer take a frame with `BAYERPAT = NONE` for a colour frame.
- No NaN in the PSF signal of a frame with samples at the end of the number range.
- Join Fields on an image keeps its layer masks and its selection: they move with the image.
- Crop, Rotate and Resample no longer claim to act through the selection.
- A click on the crop frame keeps a border set with Margins or Canvas size.
- Match Fields no longer asks the star catalogue when Gains from stars is off.
- Match Fields leaves out stars whose surroundings lack data in either of the two fields.
- The fine placement of mosaics with very wide fields no longer bends the whole mosaic.
- Star Alignment stops with a message when no star is found in the reference you chose.
- Star Alignment takes `RADECSYS` and `PSi_j` from the reference, and keeps keywords of the frame
  such as `B_GAIN`.
- The warning about a colour channel that cannot be aligned by itself gives the number of pairs.
- An astrometric solution at the celestial pole without `LONPOLE` is no longer read turned by 180°.
- Plate Solve no longer fails when focal length and pixel size of the header give an impossible
  scale.
- Images combined from channels with the same strongly distorted solution keep it without a warning.
- Plate Solve says at once that 8 stars are too few; it needs 9.
- Star Measurement draws the pixels of a star in a colour image to match its fitted profile.
- Arcsinh Stretch: **Background target** can be changed while **Strength from** is a given value.
- Arcsinh Stretch: the black point from the sky is 0 for an image whose sky has no noise.
- LRGB Combination: a linear image counts as linear after **Luminance ratio**.
- Pixel Math: `^` and `pow` give no value where one of the two numbers has none.
- Display Stretch: **Apply to the Image** is off, with the reason, where Auto Stretch would refuse.
- The record of a run on the GPU names the processor where a stretch was computed on it.
- Gradient Removal by Reference no longer advises a given scale that its vignetting part refuses.
- Stars taken out in the screened form are 1, not NaN, where the starless image is minus infinity.
- Star Selection gives a star its halo also when the core of the star has no values.
- GraXpert: a model version with two dots in a row is refused before the run.
- Line Pattern Removal no longer finds a pattern in noise where many lines are half empty or
  covered.
- Field Illumination calls corners that are brighter than the centre brighter, with the right sign.
- Field Illumination shows no figures of the falloff where it says that it cannot judge it.
- Assistants (MCP): the tools that can ask online services or start another program say so.
- The Process menu shows why Invert is greyed.
- Annotation, Poster: where leaders cross, one of those objects is left out, not another one.
- Annotation: the name of a constellation lies wholly inside it.
- Annotation: Boundaries is no longer shown as unused when only the names are drawn.
- Annotation: no warning of a linear picture for one without any finite value.
- Annotation: van den Bergh nebulae with only a red radius have their size.
- Cancel ends a star search at once while another one uses the network.
- Continuum Subtraction no longer warns of badly registered images at a scatter below 0.5 pixels.
- Continuum Subtraction takes a grey continuum image with all colour channels switched off.
- Python: `calibrate_colour` writes the curves and the white reference into the header.
- Curve files: units are read from a header whose columns are separated in another way.
- Resample keeps PIXSCALE and SCALE when only rounding to whole pixels makes the sides differ.
- Preprocessing shows the names of Integration's weights instead of their identifiers.
- Dynamic Range Compression: grey pixels with **Preserve hue** come out alike on CPU and GPU.
- A very dense part of the sky is fetched in several requests, down to the magnitude asked for.
- The help of StarNet2 and DeepSNR says when you are asked again to accept their licence.
- The help of the RC-Astro processes says what Starbench does and does not do with your licence.
- The help of Match Fields says that a narrowband field is known by its header.
- The help of Histogram Stretch says that Display Stretch uses "Each channel by itself" too.
- Closing the only open image no longer ends Starbench if the window of its adjustment layer is
  open.
- A module beside a script could run, or change, without the user having seen it.
- `catalogue --help` names all that is sent to the star catalogue services.
- The log window says that the last files are kept, not the last runs.
- The File Browser's preview divides data numbers by 65535, as opening the file does.
- Star Alignment adapts a flux calibration in the header to the pixel scale of the reference.
- Plate Solve without a scale searches up to 30 arcsec/pixel, as it says; it stopped at 28.6.
- An export that is too large names the right format in its message.
- The help of `starbench-cli apply` and `aberration` names every option they take.
- LRGB Combination names the luminance, not the lightness, when the luminance ratio is matched.
- Detail-Preserving Stretch reports correctly from where bright surroundings adapt the curve.
- The history entry of Debayer's Superpixel says which pixels become NaN for samples without a
  value.
- Help texts of the frame processes say what the settings do: limits, sizes, weights and Cancel.
- Star Alignment names an open reference image without stars by its name, not by an invented path.
- Broadband Star Colour states the error of the light it measures in a star in full. It was 1.3
  times too small, for saturated stars 2.1 times, so a few faint stars no longer take their own
  colour.
- A parallel build could lose the German texts of the program. It no longer does.
- Preprocessing reports the warnings that Local Normalisation gives for single lights.
- Image Header changes PHOTZP_G and other keywords whose comment is too long for a FITS record.
- In the packages, standard buttons such as Cancel and Save are German when the program is.
- Preprocessing reports the warnings of Debayer, each with the name of its light.
- Drizzle Integration gives the pixel size and pixel scale of the reference where the reference
  itself is not combined, and not those of the frame whose header it takes.
- Python's `calibrate_colour` warns when it removes a flux calibration from the header.
- Annotation in the style Poster no longer asks for the boundaries of the constellations, nor
  credits them, for names that it does not draw. A picture too small for Poster, drawn as in Quiet,
  has the names only if the borders are on too.
- `starbench-cli combine --subtract`, Make Master and Local Normalisation refuse a result that would
  be written over the master they subtract or the file their reference is read from.
- Generalised Hyperbolic Stretch with **Inverse** and a very strong stretch keeps pixels without a
  value. They became the value of Shadow protection, black by default.
- A superbias no longer keeps the measured noise (`MNOISE00` and so on) of the master it is made
  from.
- Calibration measures the noise and the PSF signal before the limit to 0 to 1 with a fixed pedestal
  too. For a background near 0 the noise came out too small, by up to half. The `NOISE` and PSF
  signal keywords change, and results weighted by them.
- Gradient Removal by Reference took a scale for certain that the noise of the reference alone had
  given. A large nebula could then be taken for a gradient. It now takes the scale from the
  headers there, or stops and says what helps. An even reference needs no scale, as before.
- As an adjustment layer Auto Stretch, Balanced Stretch and Statistical Stretch no longer stop when
  the sky of the picture below lies at or above white. They leave the picture as it is and say so,
  as Detail-Preserving Stretch does. The windows of Balanced Stretch and Statistical Stretch say it
  too.
- Given blur of Continuum Subtraction: a value above 0 and below 0.3 blurs nothing now, as a
  measured one; it counted as 0.3 before, so results with such values change. A value above 100 is
  refused; it counted as 100 without a word.
- Import Curve asks whether a curve is a filter or a channel of a colour sensor, also on the command
  line (--response) and in Python. Spectrophotometric Colour Calibration then refuses imported
  channels together with a curve under Sensor, which would count the sensor twice. Curves imported
  as filters do not stand in the list of colour sensors. For three curves imported before and named
  like channels it gives a warning; import them again to say what they are.

## [0.2.0] - 2026-12-21

### Added

- On first start, choose Stable (the default) or Nightly and whether to check GitHub at startup.
  Change these choices under Edit › Settings › Updates or check once with Help › Check for Updates.

### Changed

- Development builds now show 0.2.0 in Help › About Starbench, on the command line and in
  package filenames.

## [0.1.28] - 2026-12-21

### Added

- Linux x86_64 builds now include an AppImage alongside the tarball. Start it with
  `--cli` to use the command line or `--appimage-extract-and-run` to run without FUSE.
- File › Workspaces saves named layouts with references to saved images, small previews,
  panel positions, process windows and icons. Open another workspace from the recent list
  and load images from their previews as needed.
- History can branch into named variants of an image. Compare two results, reuse process
  settings and keep the tree in one XISF project. Projects with variants require a reader
  of project format 1.2. Other projects still use 1.1.
- Mark stars in the Faint Stars preview to protect individual objects or groups, add missed
  stars with a compact profile and inspect their measurements.
- New process Faint Stars in the Stretch group lifts the faint stars of a stretched image and
  leaves the bright stars, the nebula and the sky as they are: each star gains light in its
  own shape and colour, the more the fainter it is, and nothing from Limit on, so that it grows
  brighter without growing wider. Lifted stars shows the light added alone. Small galaxies and
  bright knots of a nebula can be taken for stars, and close stars count as one.
- New process Multiscale Detail in the Detail group strengthens, weakens, removes or denoises
  each scale from 1 to 128 pixels on its own. Its noise thresholds are measured from the image,
  also for the correlated noise of stacked images and for noise that grows with the light, and
  stars are kept out of the noise reduction, so that faint stars keep their peak and bright
  ones get no halo. Protect stars boosts everything but the stars. Median-wavelet layers, the
  default, draw far shallower dark rings than wavelet layers when boosting; they take a few
  minutes on a large image.
- Convolution's matrix is edited in a grid of number fields: odd sizes up to 15 x 15 that grow
  and shrink around the centre, templates, pasting from a spreadsheet, the sum of the weights,
  and a switch to the text. A small view below the choice of the kernel shows the kernel the
  computation uses, with its size; negative weights are marked by shape as well as by colour.
- Unsharp Mask can leave stars as they are: Star protection keeps bright compact objects from
  brightening and growing into white discs while fainter detail is still sharpened. It is off by
  default, and its preview is computed on the whole image. It judges brightness against the
  surroundings, not shape, so it also holds bright compact nebula detail and the cores of
  galaxies.
- New process Convolution convolves an image with a kernel given by a shape (a generalised
  Gaussian that may be elliptical and turned), by a matrix of up to 15 x 15 weights that you
  write, with templates for smoothing, sharpening and edge filters, or by another image such as
  a star. Borders are mirrored and pixels without a value are left out. Large kernels are
  computed by Fourier transform in tiles, by ranges of brightness, so that each result stays
  within a stated bound of the exact convolution even next to very bright stars.
  Where the processor sums a kernel directly, a chosen graphics card computes it with the same
  results to the bit, for kernels of up to 4096 weights; kernels computed by Fourier transform
  stay on the processor. Previews use a fast 32-bit variant within 1e-4.
- Unsharp Mask can limit the dark rings it draws around stars and other small bright objects
  (Deringing) and sharpen the brightness alone while keeping every pixel's colour (Colour:
  Brightness only). With the defaults, results are unchanged. Deringing, Star protection and
  Brightness only compute on the GPU as well, with the CPU's results to the bit; previews use a
  fast variant within a derived bound.
- The Astronomy menu adds Live Comparison with a movable divider and display difference,
  Image Quality Monitor, Exposure Analysis and Light Pollution Simulator.
- Compare and save palettes in Narrowband Studio, combine short and long exposures in HDR
  Composition and match stellar widths across colour channels with PSF Matching.
- Split Stack compares two halves of a series of registered lights. Comet Stacking combines a
  moving comet with stationary stars. Astro Detective marks possible changes between images.
- Starbench opens the raw files of cameras (DNG, CR2, CR3, NEF, ARW, RAF, ORF, RW2 and others), in
  the program, on the command line, in Python and as frames for the preprocessing. They open as the
  undebayered mosaic of the sensor, with its colour pattern, exposure, ISO, camera and date in the
  header; debayer them as the frames of an astronomy camera. Results are saved as FITS, XISF or
  TIFF. The files of X-Trans sensors of Fujifilm open too, but Debayer does not know their pattern,
  and preprocessing says so before it starts. A file with a series of exposures opens each of them.
  Frames of 12 and 14 bits are kept apart. Damaged files are refused.
- Star Stretch can keep the colour of the stars: Colour keeping mixes in a result that stretches
  the brightness and keeps the colour, and Shadow falloff weakens it in the dark parts, which
  calms colour noise. Profile hardness makes stars crisper or softer without changing their
  outline at half brightness. The defaults give the same result as before.

### Changed

- Saving pictures and projects is faster: the check of the saved file uses the processor's
  instructions for SHA-256 where it has them, which is about eight times as fast, so that a
  project of 24 layers of 24 megapixels is saved in about a third of the time. The progress
  reckons with the faster check.
- Lights that are registered without Debayer lose BAYERPAT, as registration mixes the colours of
  their filters. Star Alignment and the plan of Preprocessing say that the result is grey.
- Preprocessing keeps lights of Bayer, X-Trans and monochrome cameras in stacks of their own and
  names their groups by the colour filters.
- Drizzle Integration decodes compressed files once instead of for every row it measures.
- The quick preview of Unsharp Mask, Gaussian Blur and Convolution shows their real effect when
  zoomed out: the reduced copy is kept fine enough that the radius stays at least 0.75 pixels on
  it, where before a radius of 1.5 at a zoom of 1:4 showed less than a third of the sharpening
  while dragging and the picture jumped when the full preview arrived. Radii too small for any
  reduced copy go straight to the full preview, and so does Unsharp Mask with a Threshold above
  0 and a Radius below 5 pixels, where a reduced copy would show too little of the sharpening.

### Fixed

- Areas of one exact value, such as a border of zeros after registration, a mask or clipped
  star cores, no longer pull the measured noise down. Faint Stars lifted the noise of such
  images, and Brightness only in Unsharp Mask, Wavelet Sharpening and Multiscale Detail
  amplified their colour noise; the thresholds of Multiscale Detail did nothing there.
  This also holds for an image that is flat almost everywhere.
- Faint Stars mostly leaves hot pixels, pairs of them and short lines alone, on the
  correlated noise of a stack as on white noise; a star whose light falls into one or two
  pixels may gain nothing. It lifts broader stars in their whole shape and leaves the side of
  a brighter neighbour untouched, and the light it adds no longer jumps when Limit passes
  the height of a star nearby. In images of two or four channels it lifts the channels of
  light alone, it lifts nothing where no noise can be measured, and it refuses images in
  data numbers (more than half of the finite values of a channel above 1), except as an
  adjustment layer. A star you protect or add counts the same at every Detection threshold,
  so raising the threshold no longer drops a protection or makes the result jump, and
  nothing is added within 2 pixels of a protected star even where the light of a brighter
  neighbour reaches. The help says that a star at Limit gains nothing itself but can take a
  little light from a fainter star beside it, and that a hot pixel right beside a star can
  be lifted with it.
- Saving a large project no longer reports success when the disk fails to take a part of
  it while it is written: the error is shown, and no new file is left behind (a file that was
  there before stays as it was).
  Where the system cannot write a file in parts, the progress reckons from the start with
  the whole file going to the disk at the end.
  A wait for the disk that the system reports as interrupted counts as such a failure too,
  rather than being asked again.
- Quick previews work again for Unsharp Mask with Brightness only and for documents that
  hold it as an adjustment layer. The guard against colour noise measures the sky noise of
  the reduced copy it treats. The help for Colour in Unsharp Mask and Wavelet Sharpening
  again says that on a linear image the faint rim of a coloured star keeps the star's colour
  where it lies well above the sky noise.
- While a file is saved, the progress now covers the whole save: a project goes to the disk
  piece by piece as it is written, and reading the finished file back for its digest has a
  share of its own. The time left no longer stays at about one second for most of a long save.
- Sharpening the brightness alone (Multiscale Detail, Unsharp Mask, Wavelet Sharpening) no
  longer multiplies the colour noise of a sky close to black: bright pixels keep the ratios of
  their channels as before, and near black, between two and six widths of the sky noise, the
  rule goes over smoothly into adding the same change to all three channels. With Brightness
  only, Unsharp Mask now computes its previews on the whole image.
- Annotation marked the middle of the Pleiades as an emission nebula: the catalogue lists the
  Maia Nebula (NGC 1432) as one. It and the Merope Nebula (NGC 1435) are now reflection
  nebulae. An annotation made before keeps its kinds until its objects are found again.
- Convolution: next to pixels without a value, a result with very little or no usable weight
  is summed directly, where the Fourier way could return 1 for a result near 0. Each channel of
  a kernel image chooses its own way of computing. A kernel image without a weight other than
  0, weights whose sum passes the largest number and a tile limit above the work limit no longer
  fail on a graphics card or give infinite results. The stated error bound of large kernels is
  4e-8, not 2.5e-8: its derivation lacked a term.
- With the results Absolute and Rescaled of Convolution, the command line no longer saves the
  display stretch of the linear image with the result, and the descriptions say so.
- Changing the matrix of a Convolution adjustment layer several times in one step keeps or
  drops the flux calibration by the last settings.
- A matrix pasted into the grid of Convolution keeps the meaning its text has for the process;
  lines of values with semicolons between them are still read as a table.
- Unsharp Mask on a graphics card gave wrong values in images of more than four channels when
  only a channel from the fifth on held pixels without a value. Its fast preview with Star
  protection leaves images with extremely small values to the exact way.
- Previewing a change to an adjustment layer compares with the state before the change at the
  resolution those settings need, so that Clipping › New only no longer misses a highlight
  that the change newly burns out. A zoom change before the first quick result no longer
  starts a reduced preview that a short radius forbids.
- The help of Unsharp Mask states when Deringing and Brightness only do what it says, and no
  longer promises that Star protection at 1 leaves stars untouched.
- A weight stored in the header of a colour mosaic applies to each colour after Debayer and in
  Drizzle Integration.

## [0.1.27] - 2026-12-20

### Added

- Use the Spot Healing Brush (Shift+J) to remove a blemish or paint over a trail. It picks
  nearby texture and follows matching filaments across a wide stroke.
- In Gradient Removal, sample the sky inside or outside a selection, inspect the sampling grid
  in the full preview and exclude cells from the fit. Check the residuals and gaps per channel.
- Frame Review can plot weights from a formula. Use the same formula in Integration or Drizzle,
  export the weights as CSV or save copies of the frames with the weights in their headers.
- Preprocessing can correct overscan before stacking, scale the four Bayer positions of a flat
  separately and reject large patches in master flats.
- The MCP server can combine calibration frames and run file operations in the background.
  Use the run identifier to collect the result or request cancellation.

### Changed

- After a successful run the Apply button keeps its check and "Applied" until you close the
  process window. You can apply again. Warnings still appear in the message line.
- Even quick steps now confirm success on the image. When a process creates new images, each
  result shows the check and the brief highlight around its frame.
- Starbench loads snapshot pixels when you open or restore a snapshot or save the project.
- Applying a matching full reference preview reuses its result. Stretch and wavelet previews
  reuse measurements, and compatible adjustment layers can keep intermediate tiles on the GPU.
- When several programs share a folder, choose the licence file for the program you are using.
  You can also correct a file that Starbench found automatically.

### Fixed

- Preprocessing checks the header values used by Frame Review before reusing its decisions.
- The File Browser can finish checking drives while Starbench closes.
- Process windows without a live preview leave more room for their other controls.

## [0.1.26] - 2026-12-19

### Added

- A step that runs for more than a moment shows on its image: a mark at the top left says what
  runs, how far it is, how long it has run and about how long is left, and a line along the top
  edge grows with it. When the step is applied the mark says so with a check and the frame of
  the view lights up briefly; a failure stays with its reason until you click in the view.
- The status line shows the step that runs, on whichever image, with a button that cancels it.
- Process windows show below their bar how long the step has run and about how long is left,
  and the progress in their title bar, also when minimised. After an applied step the apply
  button says Done for a moment, and the message has a check before it.
- When a step that ran for 10 seconds or more ends while Starbench is in the background, its
  taskbar entry asks for attention and a notification of the system says how it ended. Edit ›
  Settings › Appearance switches this off.

### Changed

- Progress bars show the share done in the accent colour.

## [0.1.25] - 2026-12-19

### Changed

- Green Cast Removal (SCNR) now preserves CIE lightness in three smaller GPU shaders to
  reduce the work the graphics driver does when compiling them. The program log identifies
  each pass. Results remain bit for bit the same as on the CPU.

## [0.1.24] - 2026-12-19

### Added

- The process mask brush accepts the same size and hardness shortcuts as the layer brush.
  Drag with Alt held down to adjust either setting. Esc cancels the adjustment.
- Green Cast Removal records GPU memory use in the program log during processing.
- FITS files say when they were saved: every save writes the keyword DATE with the time in
  UTC. DATE-OBS and the other times of the exposure stay as they are. XISF files keep
  recording the time of the save as XISF:CreationTime.
- Starbench shows when a file says it was written (DATE of a FITS file, XISF:CreationTime of
  an XISF file): Image Header in the row DATE among the records the writer sets itself, for
  the file of the image, updated when you save; the File Browser as Written in the details of
  a file; the command line as written in the output of info.
- Python's `starbench.file_written(path)` returns the recorded FITS or XISF timestamp as text,
  or `None` if the file has no timestamp.
- Plate Solve can find images without a position in their header. With Skyshot, a free blind
  plate solver installed separately, it finds the rough position from the stars alone and then
  solves the field there as usual. Set Skyshot and its index in Edit › Settings › External
  Tools, and choose when it is asked under Blind solve: when needed, always or off. The command
  line (`solve --blind`), Python (`solve(blind=...)`), the MCP tool and preprocessing's plate
  solve step have the same choice.

### Changed

- A stretch applied to an image switches the display stretch of its window off, so that the
  result is no longer brightened a second time, whoever applied it: a process window, an icon,
  Apply to the Image, a script or an assistant. The message of the step says so. Undoing the
  stretch switches the display stretch on again and redoing it off again, until you set the
  switch yourself. A stretch of a mask and an adjustment layer of a stretch leave it as it is.
- The preview of a stretch is shown as the stretch leaves the image, without the display stretch
  on top: the preview is the picture that Apply gives. The cell in the image window's bar reads
  "display stretch off for the preview" meanwhile.
- Process windows always open with the defaults of their process. Process icons, steps of the
  history ("Open with These Settings") and adjustment layers still open with their own settings.
- The DATE of a FITS or XISF file that Starbench opens is no longer part of the image's
  header and can no longer be edited: it was the time another program wrote that file.
- Windows explain their controls in tooltips instead of a line at the bottom: rest the pointer
  on a control to see what it does. A control that says something of its own, such as why it
  cannot act now, shows that first and the explanation below it. The windows are lower by the
  room the line kept. What a process does is in the tooltip of its help button "?", in windows
  without one where the pointer rests on an empty part. The Tool, History and Layers panels
  explain their rows and lists in tooltips too; the status line still says what letting go of
  a dragged process does. What a click on the image does while Halo Removal or Colour Ranges
  picks on it, and what the frame of Crop under the pointer does, is in the status line. The
  keyboard focus no longer shows an explanation.

### Removed

- Process windows no longer open with the settings of the last time, and Edit › Settings ›
  Workspace no longer has the choice "Open with". What earlier versions kept for it is removed
  from the settings at the next start.

### Fixed

- Plate Solve tries blind solving when the position in the header falls outside the local
  catalogue. It stops before starting another search when its time budget has run out.
- The Layers tooltip follows the row under the pointer. Picking a hue in Colour Ranges leaves
  the status line free for the next tool hint.
- Stretch windows fit the workspace until you choose a size. They keep that size when you
  fold sections or reopen the window.
- The Gradient tool leaves room for all six colour values in the toolbar on a small screen.
- Star Removal (StarXTerminator) requests the newest model explicitly unless you select a
  version. The console shows the model reported during processing or, if unavailable, the
  version in the RC-Astro parameter report. Stars-only output now uses `--difference` and
  keeps `--stars` for older versions that advertise it.

## [0.1.23] - 2026-12-19

### Added

- The Healing Brush (J) matches the texture of a clean patch to the local brightness and
  colour. Ctrl+click to set the source, then paint over the artefact.
- Curves lets you soften transitions inside the selected range, blur the mask with a
  Gaussian and paint corrections directly on the preview.
- Curves and the Histogram panel share live preview histograms and clipping warnings.
  Choose New only to highlight pixels clipped by the current edit.

### Changed

- The tint for masks and selections now starts at 25 % opacity and keeps any saved choice.
  Adjust it from 0 to 100 % in the Layers panel. Press M to hide or show the active layer's
  mask overlay without changing the mask's effect.
- Stretch windows remember both their height and width.

### Fixed

- Auto Stretch shows the Shadow clipping hint inline without a duplicate tooltip.
- Save As confirms the final file name and protects files created during the export.

## [0.1.22] - 2026-12-19

### Added

- Star Alignment, Calibration, Make Master, Cosmetic Correction, Debayer, Local Normalisation
  and Integration can combine open images and files in one run. You can open results as new
  unsaved images, save them to files or do both.
- Drizzle Integration can use the original frames and transformations from the last run of
  Star Alignment while its window is open.

## [0.1.21] - 2026-12-18

### Fixed

- Changing the method in Gradient Removal keeps the workflow step and its target.
- Editing a workflow step with a missing or ambiguous target keeps the original binding
  until you choose another target.
- Apply to All Fields is disabled for workflow steps bound to a single layer or mask.
- The Check page of Preprocessing checks the new output folder as soon as you change it.

## [0.1.20] - 2026-12-18

### Changed

- The Check and Run pages of Preprocessing inspect previous runs in the background.
  Preprocessing flushes results and their log entries to storage before renaming files.
  This improves recovery after interruptions and can take longer on slow drives.

### Fixed

- Save warns when another window or program has changed the file. Save As asks before
  replacing the file at the final path, including any extension Starbench adds.
- Workflows keep pixel and mask edits separate. A step with a fixed target waits until
  you select that target again. New layers keep distinct identifiers after reopening a project.
- Recomputing a selection from a snapshot uses the layer visibility and mask switches
  from the original step. Starbench warns when an older project lacks those settings.
- Preprocessing checks recorded selections, counts and required results before reuse.
  It respects the chosen reference when two paths point to the same file and keeps the
  output folder fixed while preparing a run.

## [0.1.19] - 2026-12-18

### Added

- Help › Tutorials offers eight guided exercises, including layers, masks and stacking with
  simulated frames. Starbench remembers which tutorials you have completed.
- Starbench projects now keep earlier edits, comments and named snapshots. Open a snapshot
  as a new image or repeat compatible edits from it. Undo starts at the saved state.
- View › Workflows lets you build a guide from history or a template and save progress and
  process settings with the image.
- Rotate a rectangle or ellipse with Alt and move it with Ctrl while dragging. The selection
  tools show which keys to hold before the first click to add, subtract or intersect.

### Changed

- Save writes an open project directly. For an original picture it first opens Save As, then
  remembers the chosen file and format. Project format 1.1 requires a compatible reader to
  reopen the editable project. Older versions can still read the composite picture.
- Add Mask from Selection now turns the selection into a layer mask in one undoable step.
  Show or hide the mask overlay independently of whether you edit the mask or the pixels.
  The selection switch on the image frame stays visible when the overlay is hidden.

### Fixed

- Preprocessing checks recorded files again before reusing or removing them. It rejects
  incomplete or duplicate records and avoids overwriting unrelated temporary files when
  writing journals and reports.
- Saving a flat picture keeps the close warning for a selection, even on a single layer.

## [0.1.18] - 2026-12-17

### Added

- Choose Help › Tutorials or Start with a practice image in the empty workspace to explore
  Display Stretch on a simulated nebula. The Learn panel guides you through applying the
  stretch, undoing and redoing it, then offers a second field to practise on.
- Import a local BP−RP temperature table in Edit › Settings › Star Catalogue, on the command
  line or in Python. All three use the same table until you restore the default formula.

### Changed

- Starbench includes 16 collection curves. To use all 414, choose Download Siril SPCC
  Database in Star Catalogue settings or the Import Curve menu. The download needs your
  consent. Once installed, the curves work offline. Saved settings that use an additional
  profile need the download too.
- The default estimate of stellar temperature from Gaia BP−RP now uses a formula. This can
  change the colours of stars for which no spectrum is available.
- The Windows x64 ZIP now requires the Microsoft Visual C++ v14 Redistributable (x64) on the
  computer. See README-WINDOWS.txt in the ZIP for installation instructions.
- The MCP access key stays hidden in Settings until you choose Show access key. Both Copy buttons
  still include the full key. The program log masks common credentials.
- Starbench downloads the Bright Star Catalogue over HTTPS from the Harvard VizieR mirror.
  Existing cached copies still work.
- Package builds check the matching source archives and licence notices before uploading
  the binaries. The release workflow checks the assembled files before creating a draft.
- StarNet and DeepSNR need a licence agreement that can be read. If none is beside the program,
  choose its original text in Review Agreement. An acceptance given without a text no longer
  counts.
- Copy in About Starbench leaves out local paths. The question before the first online query
  names every service that Allow covers.

### Fixed

- Preprocessing checks which execution wrote each file before reusing it after an interruption.
  Skip leaves unclaimed files alone and refuses inconsistent records. Earlier record versions
  require Replace or another output folder if results already exist.
- Removing a group updates the combined registration record. Colour images wait for review of
  every stack that can supply a channel.
- Registration reports a failed fixed reference even if an old file remains. Resuming after
  moving the output folder rebuilds the registration records for drizzle.
- Cancellation works when steps are reused or waiting. If the final record cannot be saved,
  the report, log and window explain the failure and no review stop is announced.
- Run and Continue refresh changed frame headers before grouping. Frame Review shows only
  successful lights with their current measurements. Interrupting a command-line, Python or
  assistant run no longer bypasses a requested review in the window.
- Skip and Fail protect files that appear while a frame is being processed. Replace starts
  afresh even if an earlier run stopped while writing lights.
- A failed registration group leaves the other stacks available for review. Hand exclusions
  follow the original lights when registration runs again.
- Keeping your own list in Frame Review preserves its marks and measurements. Loading a
  waiting run on the Run page offers Continue as soon as the headers have been read.
- Editing the rules for a stack in Frame Review leaves the rules for your own list intact
  when you restart Starbench.

## [0.1.17] - 2026-12-17

### Added

- Preprocessing can stop before integrating, so that each stack's lights can be looked through in
  Frame Review and left out by hand (Frame Review, Review before integrating; off at first).
  Continue goes on, taking everything before the stop from the record. The command line, Python
  and assistants never stop; they leave lights out with `--leave-out`, `leave_out` and `left_out`.
- The report of a preprocessing run gives the run's own time.
- A process window can act on all layers of an image: where an image has more than one pixel
  layer, the target line chooses the active layer or "All layers (n)", which applies the process
  to every pixel layer as one step that one undo takes back. Scripts offer it too. The MCP tool
  `apply_process` and Python's `Document.apply` take `all_layers`.
- Statistical Stretch's row "Clipped to black" gives the clipped samples as a count beside each
  share.
- Process windows open with the settings their process had the last time, also after a restart,
  and say so in their message line. Values that belong to one image (a crop's rectangle, a picked
  star, other images' names, what a step of one image found) start at their defaults, and Reset
  gives the defaults, for the window's own choices too (kept model, removed part). A Pixel Math
  expression that reads other open images opens at its default. Edit › Settings › Workspace can
  choose the defaults instead.
- Reading an XISF file whose floating-point samples are infinite or lie far outside the bounds it
  declares gives one warning that the file may be damaged and should be written again: in
  Calibration, Preprocessing, the program's Open and the command line.
- Previews in images whose other adjustment layers measure the image (Statistical Stretch) or
  work on neighbourhoods (a blur) show the quick reduced result first instead of only the full
  one. With Automatic, pointwise previews can be exact from 50 % zoom upwards if the
  measurements still apply. Below that they use block means, two per block when editing a
  pointwise adjustment in a pointwise stack. All layers can be previewed together too.
- Spectrophotometric Colour Calibration and Neutral Background can measure the sky on a rectangle
  (Measured on, in the Background section) for images that a nebula fills. The colour factors
  still use the stars of the whole field.
- Opening and saving an image show their progress in the status line.
- The MCP tool `save_image` takes `project` to save the layers, and `flattened_layers` in its
  answer says how many layers a flat file left out.
- A Debian package for Ubuntu 26.04 or newer can be built with `STARBENCH_DEB=ON`.

### Changed

- Saving a layered image as a flat picture leaves it marked as modified, so that closing it still
  asks about the layers. The MCP tool `save_image` saves float32 XISF files as a project where the
  image has layers or a selection or is a project already; `project: false` writes a flat picture.
- The histogram, the pointer's marks and "Clipped to black" of a process window show the layer or
  mask the process acts on instead of the composite of all layers.
- Renaming a layer computes nothing.
- Below 50 % the quick preview of a process that works pixel by pixel shows the means of blocks
  of pixels instead of single samples: the noise looks as in the finished picture and single
  bright pixels no longer show as white dots. The preview says "reduced to 1/k".
- The quick preview of an adjustment layer below 50 % keeps small stars in proportion under a
  strong stretch, and the full preview waits while a slider or curve point is held, so that the
  quick one follows sooner.
- Plate Solve's help suggests trying distortion order 3 for the fields of a mosaic.

### Fixed

- Closing an adjustment window while it stores a change keeps a subsequent Reset.
- Saving, exporting and flattening preserve the displayed samples after a GPU fallback.
- Reopening an adjustment preview retries the fast variant after a GPU fallback.
- The readout and colour picker follow the visible image across a quick preview's edge.
- Reduced adjustment previews give missing samples no weight in bright and dark groups.
- Cancelling replay before it enters the history preserves the redo branch.
- Cancelling a queued layer rename keeps the name and history unchanged.
- Opening a project honours cancellation in the last block. Loading reaches 100% only on success.
- Exact Curves previews, renders and history restoration avoid shortened calculations.
- Catalogue colour fitting rejects a background rectangle outside the image before fitting.
- MCP reports English origins for aberration mosaics, backgrounds and flattened images.
- XISF files with a quoted frame count now keep the total exposure separate from the exposure
  of one frame. Calibration and Preprocessing also recognise exposure times stored as text.
- After a GPU allocation fails, layers recompute their fast results when the device recovers.
- Cancelling an all-layers step just before it enters the history leaves the image unchanged.
- The pointer and colour picker follow the preview on screen while new settings are computed.
- Reset restores the initial result choice in Pixel Math, LRGB Combination, Dual-Band Separation
  and Join Fields.
- Quick previews safely display missing pixels and empty blocks in the no-value colour.
- Switching a pixel layer's mask preserves the measurements of adjustments clipped to it.
- Preview help now explains when the quick picture uses block means.
- Cosmetic Correction finds more of the weak hot pixels that show in only some frames, in sharp,
  undersampled images too: a candidate is also compared with its four direct neighbours, with
  the noise and a star's shot noise allowed for. Stars keep their light.
- XISF masters that give their exposure only as the property Instrument:FrameExposureTime now
  have it, so Calibration with dark optimisation on Automatic subtracts a fitting master dark 1:1
  instead of optimising it, also beside a total (TEXPTIME). Instrument:ExposureTime of a master
  counts as its total exposure. An empty or unreadable exposure keyword no longer hides a usable
  one, and a negative exposure property counts as none.
- In the window of an adjustment layer, Statistical Stretch's row "Clipped to black" measures on
  what the layer receives from the layers below it instead of showing a dash, and the histograms,
  "find from the sky" and the pointer's marks of a stretch or curves window show the layer's
  input, not its result.
- The picture no longer jumps back to the earlier settings for a moment while an adjustment
  layer's new settings are stored.
- Calibration takes the input pedestal from the first PEDESTAL keyword that holds a number, in the
  unit its own comment gives; an empty one before it no longer hides it.
- The quick preview no longer shows the unprocessed image after the view is moved away and back
  before the other part was computed.
- Reset in the window of an adjustment layer is kept when it is pressed while a change is being
  stored.
- The MCP server gives the descriptions of history steps and of what an image was made from in
  English also while the program runs in another language.

## [0.1.16] - 2026-12-15

### Added

- The Preprocessing window shows the time a run has taken so far beside its progress, and the
  run's whole time in the message and the log when it ends.
- The Preprocessing window has Clear below the list of frames, Reset in its command row (every
  setting, own setting, recognition switch and option of the run back to those of a new window,
  the frames and the output folder staying) and Reset Page on each process's page, which sets
  that process back to the preset's settings.
- Integration and Drizzle Integration can protect against a weight that overshoots: a frame
  whose weight is more than a chosen factor (10 by default) times the upper quartile of the
  weights counts with the median weight or is left out, and the report and HISTORY say so. It
  is off by default.
- Local Normalisation can rank the frames for its reference by their PSF signal weight or by
  their number of stars, besides their star signal.
- Drizzle Integration has a circular drop, a disc of the square drop's area whose overlap with
  each output pixel is computed exactly, and scales up to 4.
- Preprocessing runs without the window, from masters, calibration, cosmetic correction,
  debayering, registration and the rules of Frame Review through local normalisation,
  integration (its rejection chosen by the count of lights by default) and drizzle to colour
  images of a target's stacks; results that exist can be taken instead of made again:
  `starbench-cli
  preprocess` checks, plans, writes and runs an arrangement from an arrangement file or from
  frames and folders, with settings for all and own settings of a group, target or stack (exit
  codes 0 to 4). Python has `starbench.Arrangement` and `starbench.preprocess`, and the MCP
  server `preprocessing_arrangement`, `preprocessing_check` and `preprocessing_run`, all over
  the same engine functions (docs/preprocessing.md). From there the results are plate solved
  against the star catalogue as each surface's own plate solving does.
- A run of Preprocessing keeps a record of what each step was made from. With Skip, a run into
  the same folder takes every step whose frames and settings are unchanged and makes the rest
  with all that depends on it, so a cancelled or failed run goes on: `--resume <folder>`,
  `Arrangement.resume` or `resume`. A run stopped by a crash resumes too, and a record that
  lacks what a finished step needs is not trusted. Skip takes a result only through a trusted
  record: a run into a folder that holds results but no such record is refused, and the message
  names Replace or another output folder. The record knows a frame by its path, size and time of
  change;
  the run's option Compare frames by content (`--compare-content`, `compare_content`) also
  compares each raw frame and given master by its content.
- One run at a time writes into an output folder; another is refused with a clear problem.
- In Preprocessing, a process's settings can be kept as a process icon, and such an icon dropped
  on the window sets them. The run shows each step's state, time and report, and Open Results
  opens the stacks, colour images and solved results.
- Preprocessing and Calibration recognise a frame's kind from its folder or file name (darks,
  Flat_L, flatdarks) where its header has no IMAGETYP.
- Cosmetic Correction, Calibration's cosmetic correction and Preprocessing find faint hot and
  cold pixels that recur at the same place in a run of at least 8 frames, from the frames'
  average, and replace them in every frame; a single frame cannot tell them from a star. It
  is on by default and costs one more pass over the frames. The command line, Python and MCP
  carry the option (`--no-series`, `--cosmetic-no-series`, `--series-defects`) and report
  what the series found. In raw colour frames a candidate brighter than the hot limit of a
  single frame, or with light in the other colours beside it, is left alone, so that stars of
  frames taken in few positions are kept. With "stop on error" a frame that fails while the
  series reads the frames stops the run there.

### Changed

- File > Preprocessing... opens a new window over the same engine as the command line, Python
  and MCP. A rail of pages covers frames, masters, calibration, each process with its switch,
  Check and Run. Lights of colour cameras are debayered, and a run can normalise locally,
  drizzle, make colour images and plate solve its results. Each process has settings for all
  and own settings for one group, target or stack; the presets Quick, Balanced and Thorough set
  values and lock nothing, and every finding of the check leads to its place. Resume on the Run
  page goes on with a run that was cancelled or did not end, and the steps taken from the
  earlier run say so. Under Fine tuning the Frames page chooses where kinds and values are read
  from (folder and file names, the path, XISF properties), and a frame's tooltip names the
  source of each.
- Calibration's dark optimisation is a choice of Automatic, Always and Never. Automatic, the
  default, subtracts a master dark that fits the lights by exposure, temperature and gain as it
  is and optimises one that does not; where a fitting dark's measured factor lies clearly away
  from 1 (by more than 3 of its standard errors and more than 0.1), a warning names it.
- Drizzle Integration with rejection takes about a fifth less time, with the same result bit
  for bit: the first result's integration no longer measures the frames' statistics where
  nothing reads them, its resampling has a path of its own for the ordinary six taps, and
  samples well within their limits are judged more quickly, two at a time.
- An integration with winsorised sigma clipping takes 10 to 21 % less time, with the same
  result bit for bit: the median is found once per set of kept samples.

### Removed

- The earlier Preprocessing window. Its arrangement files are refused with a message; add
  their frames to Preprocessing anew.

### Fixed

- The log no longer shows every line of a Preprocessing run as a warning: a step that started or
  ended well is information, one with failed frames a warning and a failed one an error.
- The sources build again with Apple clang and libc++ on macOS: real numbers in scripts, frame
  review rules and arrangements are read without a library function that libc++ lacks, and three
  functions take the counts in the type the reports hold.
- The help of the integration's robust sigma clipping and robust winsorised sigma clipping says
  what they do, without pointing to the earlier Preprocessing window.
- Drizzle's rejection no longer takes out groups of frames that the integration keeps, such as
  a glow by a bright star that differs between the two sides of a meridian flip; before, it
  rejected the smaller group, or both groups when equal, leaving holes.
- With stop on error, Calibration and Cosmetic Correction stop at the first failing frame in
  the order of the list whatever the number of threads; before, frames after it could still be
  written when several threads worked.
- Drizzle's rejection takes a sample's own share out of the curvature with the samples the
  first result was made of, so that a lone outlier where a frame has no sample is rejected.

## [0.1.15] - 2026-12-14

### Changed

- Preprocessing has Look at the other colours switched on by default: without it, finding
  defects in raw colour lights kept every hot pixel as a star. An arrangement that stores
  the option keeps what it stores.
- Local normalisation says once per run that the aperture correction could not be measured
  when that holds for most of the frames, as in a crowded field, instead of with every frame.

## [0.1.14] - 2026-12-14

### Added

- Image windows show scroll bars as soon as the zoomed image is larger than the window: they show
  where the view lies and how much of the image it shows and move it, take their room without
  changing the zoom, and vanish again when the image fits.
- A sharpest-star width set by hand above the stars' measured width gets a warning.

### Changed

- The sharpest stars that Cosmetic Correction, Calibration and Preprocessing keep from defect
  detection are measured in each frame by default (0.8 x the median star width, at most 2 px;
  1 px with too few stars; raw colour frames keep 2 px where defects are found with the test
  across the colours, else 1 px), so sharp stars no longer lose their cores. The width used and
  how it was chosen are in the report, the console and HISTORY. Settings kept from before keep
  their number. Calibration and Preprocessing refuse a width between 0 and 0.5 px before they
  start, as Cosmetic Correction does.
- A minimised window goes back to the place it had when it was minimised last, also after the
  restored window was moved or resized.

### Fixed

- Drizzle's rejection also allows for the curvature of the first result, scaled to the stars'
  FWHM from the registration record, so that the cores of undersampled stars and of stars whose
  seeing changes from frame to frame are no longer rejected. The default tolerance is 0.8
  instead of 1.2, and the report and HISTORY name the FWHM used. A sample that would overflow
  the sums with its frame's weight, or that normalisation takes beyond what a float holds,
  counts as unusable, and samples beyond the bound as read are left out of the frames'
  statistics too.
- Local normalisation corrects the brightness scale for the share of the stars' light outside
  the aperture, measured on single stars in a wider aperture, so that frames whose seeing differs
  from the reference's are no longer off by up to 2 % (up to 3.6 % against an integrated
  reference); crowded fields, counted by the stars that can enter the correction, keep the
  scale as before and say so. The report names the factor
  per frame and whether the scale holds it. A normalised frame is removed again when its data
  file cannot be written beside it.
- Dark optimisation measures the factor on each hot pixel against the median of its neighbours,
  with star pixels and outliers left out, so that stars, nebulae and gradients no longer move it
  from frame to frame. No single pixel carries more than a small share of the estimate, and a
  colour light is measured against its own colour also when the master dark records no CFA
  pattern. The factor is reported with its standard error, and one too uncertain to use, or
  without the support of enough samples (at least 20 whose dark current differs from the
  median, none deciding the fit alone), leaves the dark unscaled with a warning that says
  whether the samples were too few or their dark current varied too little.

## [0.1.13] - 2026-12-14

### Added

- Keep as Icon can be dragged: onto the workspace to place the icon there, onto an image to apply
  the settings as one step, or onto another window of the same process to load them; commands
  that work on files are refused on images, as their icons are.
- A process dropped on the Layers panel (the Keep as Icon button, a process icon, or a process
  from the tool panel) becomes an adjustment layer directly above the layer it is dropped on, or
  at the top of the stack, as one step; processes that cannot be adjustment layers are refused
  with the reason.
- Save As can keep the layers: "XISF with layers (Starbench project)" writes one XISF file whose
  image is the composed picture, which every XISF reader opens, and which Starbench reopens with
  its layers, masks, groups, adjustment layers and selection. Starbench says when another program
  changed the picture of such a file, and opens a project of a newer version as its picture.
- XISF files of several images open every image in a window of its own (Open asks first above
  eight); the File Browser says how many a file holds, and the command line, Python and MCP take
  the image by index or id.
- Halo Removal takes the halos of several stars in one step, each measured with the others' halos
  taken out, and can measure one wing shape from all of them (Wing shape: Shared). Its window
  adds stars by click or proposes the brightest stars with a halo worth removing, and Python
  gains remove_halo and propose_halo_stars.
- Halo Removal gains Reflection disc (off by default): it finds the round reflection of the pupil
  about a bright star, with or without a hole, on or off the star and coloured, fits it together
  with the halo, and subtracts it only where its edge stands out all round. The window draws the
  disc found and its part of the profile, and a second Pick on Image sets where to look for it.

### Changed

- Calibration, Cosmetic Correction and Debayer say how long a finished run took, as the other
  commands on files do.
- The file browser's Places also name the desktop and the documents folder, and Recent no longer
  repeats folders that Places or the Favourites show.
- Process icons of Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation,
  Integration and Drizzle Integration also keep the lists of files (in their order, with the
  files switched off and the reference) and the output folder or file, so opening one gives the
  window back as it was. Files that are gone are named, and icons saved by earlier versions leave
  the window's files alone. The format of icon files is 1.5.
- Exact GPU processes compute in the device's own 64-bit floating point where the device offers
  the float controls this needs (and, for division, a fused multiply-add) and passes a self-test
  at first use; they then compile in a fraction of the time. Other devices keep the integer
  arithmetic. The results are identical either way.
- Masked Stretch on the GPU uses one kernel for all devices.
- In the History panel, after a click on the list, the arrow keys go one state back and forward,
  Home and End to the first and the last; keys pressed faster than the image moves add up.
- Runs of the program on one GPU device no longer push each other onto the processor: a step that
  needs memory a preview or another run holds waits for it and says so, and a step starts by
  stopping the preview it makes obsolete.
- The line of a step, the device the MCP tools name and the layer statistics name the CPU where a
  process left the GPU device for the image or for want of memory, not the device that was chosen.
- Dark Structure Enhancement starts with an amount of 1 instead of 1.5.
- Dark Structure Enhancement shows a quick reduced preview first, on block means with its scales
  divided, and then the exact result; with a smallest scale below 4 pixels it previews at full
  size.
- The median transform gives every thread a block of its own on small images at large radii, which
  makes the median smoothing of Dynamic Range Compression and Dark Structure Enhancement many
  times faster there, with the same results.
- Switching a process window's preview off and on again, or coming back to an image, shows the
  last preview at once without computing it again, as long as neither the settings nor the image
  changed; the same holds for the preview of an adjustment layer's settings.
- A process on a GPU device takes as much memory as the driver reports free, less a reserve of
  10 % of the device's memory (at least 512 MiB), instead of a fixed quarter; where the driver
  does not report it, half. Where another program takes the memory in the meantime, the process
  runs on the processor and says so.

### Fixed

- XISF images and project files that carry checksums of their data blocks are verified before
  use (SHA-1, SHA-256, SHA-512, SHA3-256, SHA3-512), and a damaged block is reported by name.
- A project file with a block that names no location is refused instead of ending the program; a
  project nested deeper than the reader takes is refused on saving, before the file is touched.
- Saving or dragging process icons that could not be read back (a list of more than 10000 files,
  for one) is refused with the icon and the limit named.
- Halo Removal on grey images measures overlapping halos as it does on colour ones.
- Runs on one GPU device: memory a nested request takes beyond its run's reservation is counted,
  a run that leaves the device gives its reservation up then, and a preview a step has paused
  starts again only when the step has ended.
- Changing the settings of an adjustment layer no longer computes the layers below it again with
  every preview: a project opens with the memory for layer composites set in Edit › Settings
  instead of 2 GiB, which held no composite of a large image, and what a preview computes below
  the changed layer (also one cut short by a newer change, and the quick preview) is kept for the
  next. The console says when that memory cannot hold the composites of all layers of an image.
- Compressed XISF data blocks of several subblocks are read correctly for every codec, and a
  data block in a place Starbench does not read makes only its own element unavailable instead
  of the whole file.
- Asking once for the full preview of a slow process no longer makes every later change compute
  the full preview on its own: it waits to be asked again unless the full preview proved quick.
- A hidden adjustment layer no longer switches off the quick preview of the image: only
  adjustment layers that take part in the picture decide whether a reduced copy may be shown
  first.

## [0.1.12] - 2026-12-14

### Added

- A sample script, Finishing: exposure, blacks, whites, shadows, highlights, contrast, clarity,
  vibrance and saturation for the last touches on a stretched image, written as a model for
  your own scripts and needing only numpy. Scripts › Add Sample Scripts copies the sample
  scripts into your script folder without writing over your own files; like every script, a
  sample runs only after you have allowed it.

- A master of Calibration, the reference file of Local Normalisation and the reference of Star
  Alignment (new choice Open image) can be an open image instead of a file. The run takes the
  image as it is when it starts, names it in its report and in the HISTORY of its results, and
  removes its temporary file when it ends. A registration record made onto an open image names
  the image and keeps its header, which Drizzle Integration takes.

- Histogram Stretch and Generalised Hyperbolic Stretch can stretch red, green and blue each on
  their own, chosen with RGB, R, G and B below the histogram as in Curves. The channel
  stretches act before the stretch of all channels, and one Apply applies them all. The
  target buttons and one Reset button, whose menu holds Reset Stretch and Reset All Stretches,
  sit in the row of the view's buttons, so the window is no taller than before. Settings
  stored before this, those made with Each channel by itself included, give the same result
  as before.

- Dark Structure Enhancement, which deepens dust lanes, dark nebulae and the dark rims of
  nebulae on a stretched image without darkening the sky around stars, brightening anything or
  deepening the noise; a value above 1 stays as it is. Its layers merge medians with the
  starlet, and it can show what it would darken as a structure mask.

- Colour Ranges, which turns the hue and changes the saturation and lightness of eight ranges
  of colours (Red to Magenta) and a free range, each on its own, in one step; neighbouring
  ranges blend without seams, nearly grey sky stays as it is, and lightness is never clipped.
  Its window shows the hues with the range edited and what the settings change, marks changed
  ranges, and picks the range from a click on the image.

### Changed

- An image opened from an XISF file whose colour filter array is named only in its own
  element, or from a FITS file stored bottom up, gets the keyword BAYERPAT with the pattern
  of its pixels, so what is made from the open image agrees with what is made from the file.
- Debayer reports, for a frame whose later file failed, the files it did write.
- The help of Saturation and Colour Ranges says correctly which pixels the brightness limits
  protect: those below the shadow limit and above the highlight limit.
- Frame Review rejects frames by rules on FWHM, eccentricity, stars, noise, weight, PSF signal
  weight, airmass and more (a value, a factor of the median, k σ from the median or the worst
  n %, per filter if wanted), shows up to three plots by list order or by time with limits
  that can be dragged, and tells marks by hand from marks by rule. Measuring is about twice
  as fast: several frames at once, a sample of the stars in crowded fields, and numbers kept
  on disk between runs.
- Saving or exporting with integer samples (8, 16 or 32 bits, PNG and JPEG included) says
  how many samples above 1, below 0, infinite or without a value it limited, with the highest
  and the lowest, in the status line and the console, on the command line, as a warning in
  Python and in the MCP result; the frame tools say it per frame. The file is written as
  before, and a floating-point format keeps such samples.
- The Device menu no longer shows a software Vulkan driver such as lavapipe, which computes
  on the processor more slowly than the CPU path; a stored choice of one falls back to the
  automatic choice with a line in the console. The command line, Python and MCP reach it as
  before.

## [0.1.11] - 2026-12-13

### Changed

- The MCP result of `apply_process` and the step's message name the device that computed:
  the CPU where a process has no GPU implementation or leaves it for the given settings
  (Halo Removal, Gaussian Blur above its direct limit), although a GPU device was asked for.
- Python's `Document.apply` gives the warnings of a process as `starbench.apply` does.
- Gradient Removal and Gradient Removal by Reference are one window, Gradient Removal, with a
  choice Method at the top (Polynomial, Flexible surface, By reference). Result and what
  becomes of the background stay when the method changes, and icons, history steps and saved
  window places of either process open the one window with their method. Its warning about a
  model that may hold an object points to Method: By reference. The command line, Python and
  the MCP tools keep both processes as they were.
- Add Folder in the windows of frames takes several folders at once: select them in the File
  Browser with Ctrl or Shift and a click. The system's dialog gives one folder as before.
- Process icons are no longer kept between runs unless "Keep the process icons between runs" is
  switched on in the settings: the program starts with an empty workspace, and File › Save
  Process Icons… and Load Process Icons… keep icons and bring them back. Icons kept by an
  earlier version stay in their file in the data folder and can be loaded from there. Switching
  the setting on keeps the icons that are on the workspace at that moment; they replace the
  file's.
- The Calibration window leaves no empty line below a master that is not chosen.
- A minimised window that was moved on the workspace goes back to that place when it is
  restored and minimised again, as long as the restored window was not moved meanwhile.

### Added

- Halo Removal (Background group) removes the round halo of one bright star from a linear
  image, at the position given as Star x and Star y. It measures the glow in rings around
  the star with neighbours, spikes and clipped pixels left out, follows the rings near the
  star and a fitted power law farther out, and keeps the star's core, every clipped pixel
  and the structure beneath. A cap at every pixel keeps it from digging dark lanes deeper.
  It warns about a missing star, a reach across the frame's edge, stretched data and pixels
  pushed below the background, in the window, on the command line, as Python warnings and
  in the MCP result together with the measured profile. It works on the image itself and is
  not offered as an adjustment layer, since it needs the star's position first.
  In its window, Pick on Image and a click on the star set the position; the image shows the
  position and, once the Preview or Apply has measured, the centre, the core, the reach, the
  background ring and what was left out. A plot below the settings shows the measured
  profile on logarithmic axes (ring medians, fit, cap and model), greyed when the settings
  no longer match it or the image has changed since. The Preview shows the cautions of its
  measurement, and the MCP result gives each channel's fit.
- Gradient Removal warns when its polynomial background model may hold light of an object,
  such as a nebula that fills the frame: the darkest cells of its grid then lie well below
  the model. The warning gives the figures and what to try in the process window, on the
  command line, as a UserWarning in Python and in the result of `apply_process`; the image is
  corrected all the same, also when the correction is kept as a layer.
- `starbench-cli apply` prints the cautions of a process as warnings.
- Assistants working through the MCP server see what runs on a busy image (what, since
  when, on which device, who started it) and can stop it with the new `cancel_step` tool or
  with `close_image` and `cancel_step: true`. A call whose client merely stops waiting keeps
  running, and its result lands in the history.
- The MCP tools `apply_process`, `make_selection` and `save_image` take `background`, which
  answers as soon as a long step has started; the new tool `step_result` gives that call's
  full answer once the step has ended, also for a call whose client stopped waiting, and
  `list_images` shows how far a running step has got.
- StarNet, DeepSNR and the RC-Astro tools take samples from 0 to 1 only; when Starbench had
  to limit an image to that range for them, the step says how many samples were above 1
  (with the highest), below 0 or without a value, and how to keep values above 1 by scaling
  with Pixel Math.
- Pixel Math says when its expression gave samples outside 0 to 1, or infinite samples or
  samples without a value where the samples it names had values, without changing a pixel.
- External tools that use the graphics card run one at a time: a second run waits, says which
  run it waits for and can be cancelled while it waits. A run that ran out of graphics memory
  says so plainly, with what to try.
- File › Duplicate with History, also in the name tab's context menu, opens a copy that
  takes the image's history along: the same steps with undo and redo, independent of the
  original from then on. The MCP tool `duplicate_image` takes `history: true` for the same,
  and Python's `Document.copy(history=False)` copies the current state only.
- Gaussian Blur and the feather of selections reach a radius of 5000 pixels instead of 100.
  Above 100 they are computed by Fourier transform on the processor or, on small images, by
  folded direct sums; a result is as exact as float precision allows for the values within
  its reach, however bright samples elsewhere are, and exactly 0 where only zeros are in
  reach. Such a blur needs working memory beyond the image on very long, narrow images.

### Fixed

- A copy made while its source renders anew for another device choice follows that choice,
  a copy made through the MCP server shows its first history row in the user's language, and
  an image name that holds a marker such as %1 is copied as it is.
- A step's findings are no longer replaced by what the adjustment layers above it measure
  when they render.
- Broad, defocused stars whose top is not clipped are no longer taken for saturated: the
  number of pixels near the top that marks a flat star grows with the star's width, in the
  star measurement and in the aperture photometry. Such stars count again in the PSF signal,
  the figures of a frame, colour calibration and local normalisation. Measurements of focused
  frames are unchanged.

## [0.1.10] - 2026-12-13

### Added

- The Calibration window has a Reset button: it sets every setting back to its default and
  leaves the lights, the masters and the output folder.

- The Calibration window checks the lights against the masters before the run: the lights are
  grouped as in Preprocessing, each group says which masters fit, what does not fit is named
  with the way out, and lights of another size than the masters are left out.
- Existing results of a calibration are skipped, replaced or make the light fail, as chosen
  under Existing results; the `calibrate` command takes `--existing fail|replace|skip`, Python
  and the MCP tool `calibrate_frames` take `existing`.
- Whether the master dark contains the bias can be left to Starbench (Automatic, the default
  in the window; `--detect-dark-bias` on the command line).
- After a run the Calibration window offers Open Folder and Add Results to the next window,
  and lists each light's outcome with its remarks in plain words as the lights finish.

### Changed

- The Calibration window is laid out anew: the lights at the left with their headers' filter,
  exposure, temperature, gain and size, one set of masters at the right with what each file
  holds, the messages in a fixed place above the command row. It is far narrower than before.
- Make Master suggests a name and a folder for the master, takes the master bias for a flat's
  Subtract by default and no longer blocks the window it was opened from.
- Local normalisation measures the brightness scale as a plane over the frame where the stars
  show that it changes across it, as under haze or thin cloud that thickens towards one side,
  and keeps one scale otherwise; integration (also on the GPU), the normalised frames and the
  offsets apply it. Frames without such a change give the results they gave before.
- Local normalisation data files are now format 2.0, which adds the slopes of the brightness
  scale; files of format 1 are still read as a constant scale, with unchanged results.
- The `normalise` command, Python, the Local Normalisation window and the MCP tool
  `normalise_frames` report the brightness scale at the middle of the frame and how much it
  changes across the frame.
- A star fit wider than its window is fitted once more in a window sized for the width it
  found, so that a broad star whose width the detection underestimated is measured instead of
  lost. The second fit keeps its centre near the first and fails where the border of its
  window holds no usable pixel; a Moffat fit wider than its own window still fails, and a
  failed fit always returns an empty star.
- The credit line above the settings of a window names another program only where the method
  or code comes from it or where its data are used. Where an idea was taken up or defaults are
  followed, the credit stands in the help of the process, on the Acknowledgements tab of About
  Starbench and in the other interfaces, as before; the Calibration, Cosmetic Correction and
  Preprocessing windows and several process windows have no such line any more.

- Resampling with Lanczos-3, bicubic, Mitchell or Lanczos-4 (Star Alignment, Preprocessing, the
  sky mosaic and Sky Grid Reprojection, layer transforms, Rotate and Resample) now keeps the
  light of stars: what the clamp against dark rings changes at a pixel is given back to the
  pixels near by. Before, the clamp added about 9 % to stars of 1 pixel FWHM and 5 % at 1.2
  pixels and shifted colour ratios by several per cent. Registered results therefore differ
  from those of earlier versions; the peaks of stars narrower than about 1.5 pixels come out
  a little lower.
- The ringing limit is 0.3 by default everywhere, also in the engine, in Python, in the
  Preprocessing plan and in Sky Grid Reprojection, where it was 1.
- Star Alignment and Preprocessing warn where the stars of the reference are undersampled
  (median FWHM below 1.6 pixels) and point to Drizzle Integration; the `register` command
  prints the warning, Python and the MCP tool return it.

### Fixed

- Local normalisation uses the plane of the brightness scale where the stars show one even
  when the rejection for a single scale would leave too few stars. It no longer fits a plane
  to stars that lie along or near one line, or in groups that leave most of the frame empty,
  and it leaves out ratios that are not finite.
- Local normalisation data that could not be read back are refused before a file is replaced,
  and by integration when they are handed over directly; a frame whose normalised frame cannot
  be written keeps its earlier data file. Format versions such as "2." or "2.0.1" are refused.
- Integration with a brightness scale that changes across the frames reports the propagated
  noise (`NOISE00` and so on) for the region integrated instead of for the middle of the
  frames.
- Where a frame is reduced by two or more, the ringing limit takes as many of the nearest
  samples as the widened kernel covers, so that a reduced pattern or noise no longer gains
  light (rows of 0, 1, 1, 0 reduced by four gave 0.7 instead of 0.5).
- Calibrating without replacing existing results, and making a superbias without overwriting,
  no longer replace a file of that name that appears while the work runs.
- Make Master asks each time whether to replace an existing master and, separately, an
  existing superbias; it no longer replaces them unasked because the name was chosen in the
  file dialogue or an earlier Make succeeded.
- When the superbias model is cancelled or fails after the master was written, Make Master
  says so and takes the master instead of reporting that no master was made.
- Closing Make Master while it models a superbias no longer loses the master it has already
  written: the work is cancelled and the master is taken.
- Writing a file without replacing (calibration results, a superbias, exports that must not
  overwrite) fails with a message on a file system that has neither exclusive renames nor
  hard links, where another program's file of the same name could be written over before.
- The help of dark scaling names the keywords that give the time in the order the engine
  uses them: DARKTIME, else DIT, else EXPTIME or EXPOSURE where no TEXPTIME is given.
- Calibration refuses a result that would be written over one of its masters or the defect
  map, and Make Master a superbias that would be written over one of the frames.
- Make Master no longer crashes when it is opened from the main window.
- A star fit takes its height from the brightest pixel at its peak that belongs to no other
  star; a brighter pixel of a neighbouring star beside the peak no longer sets it.

## [0.1.9] - 2026-12-13

### Added

- File › Close All Images closes every open image, asking once about unsaved changes, and
  File › Close All Process Windows every process and tool window.

### Changed

- Averaged sigma clipping of Image Integration measures its noise factor once per image row,
  from all pixels of the row, so that it finds outliers in stacks of 3 to 10 frames; measured
  per pixel it could reject nothing at the usual limits. Results of this rejection change. A
  row with too few samples to measure the factor is not clipped, and a region narrower than
  the frames runs this rejection on the CPU.
- Image Integration, Drizzle Integration, Star Alignment, the masters and Stacking take a
  quarter of the computer's memory for their frames unless told otherwise, at least 2 GiB and
  at most 32 GiB, as calibration and local normalisation did already: on machines with more
  memory the files are read in fewer passes and more frames are aligned at once. No result
  changes. `--memory` and `memory_budget` set another amount.
- Image Integration advises calibrating the frames again where their headers carry the PSF
  signal of the earlier profile: the present one gives steadier weights.

### Fixed

- A star fit that runs wider than the window it is fitted in fails instead of reaching the
  widest profile allowed. Such a fit, on a faint star beside a slope of the sky or the wings of
  a bright neighbour, sat on a background below the sky: it could multiply the PSF signal
  weight of its frame, and it came first in the star list as the frame's brightest star.
- The undo history deletes the files it gives up before it writes the one that takes their
  room, so its files stay within the disk budget and leave the free space they must leave. A
  file that cannot be deleted keeps counting until it is gone.
- A write that fails in a history folder left meanwhile no longer switches off the new one, a
  larger memory budget set while room is made on disk keeps the image in memory, and files
  that could not be deleted are tried again when the settings change.
- On a device, a row of averaged sigma clipping that the CPU does again is done again whole.
- A state for which the history folder has no room, or a file that cannot be deleted, is
  reported once in the log.
- The history drops back within its memory budget once an image held elsewhere is released.
- A step that fails while a saved sequence is replayed no longer uses up a layer identifier.

## [0.1.8] - 2026-12-13

### Fixed

- Drizzle Integration measures every colour of raw colour frames of any size: with frames of
  some heights, 2048 and 4096 rows among them, the rows measured held no sample of one colour
  and the drizzle stopped.
- Drizzle Integration refuses local normalisation data instead of leaving them unused, and
  passes on the caution that the noise measured does not fit the sensor's noise model.
- Drizzle Integration makes its first result also from frames without a measurable spread where
  the rejection normalisation needs none.
- A limit set from a saved arrangement with more decimals than its field shows no longer comes
  back when the field is changed and set back to the value shown.
- The options of `combine_frames` keep their order: the limits of percentile clipping come last.
- The profile of a PSF signal is found whatever the spelling of its keyword, as a file format
  that keeps the spelling may hold it, so that estimates of different profiles are told apart
  there too.

## [0.1.7] - 2026-12-13

### Added

- `combine` (command line, Python, Make Master and the Preprocessing window) has percentile
  clipping, with its low and high limits as shares of the median, on the CPU and on a GPU.
  Automatic rejection takes it for 3 to 5 frames that are normalised, such as flats and lights;
  bias and dark frames keep min/max, since their level says nothing about their noise.
- View › Lock Arrangement holds the panels and the tool bars where they are and at their sizes,
  so that nothing is moved by accident while working: their headers, handles, the lines between
  them and the frames of floating panels no longer drag, and the status line says so. Folding,
  showing and hiding them still work; the lock is kept for the next start.
- Assistants can make new images the way the process windows do: Pixel Math, LRGB Combination,
  dual-band separation and Join Fields with `new_image` in `apply_process`, and the new tool
  `combine_channels`, which puts one-channel images together into a colour image with a
  narrowband preset, weights per colour or colours by hue.
- Assistants can keep the part a process takes out, such as the stars of a star removal, as a
  layer to add or to screen or as an image of its own (`keep_removed` in `apply_process`), so
  that one run gives both the starless image and the stars.
- The new tool `line_profile` reads the values of an image along a line, with a width and a
  profile across it.

### Changed

- The PSF signal weights fit every star with a Moffat profile of exponent 4 instead of fitting
  the exponent of each star. This makes them repeatable from one noise pattern to the next and
  faster, and the header names the profile in `PSFSGTYP` (`Moffat4`). Integration measures
  again the frames whose PSF signal was measured with another profile than the rest, so that
  estimates of different methods are not mixed; frames calibrated earlier get the new estimate
  when they are calibrated again.
- The PSF signal of calibration and debayer is measured faster: the star fits sum their normal
  equations in fewer steps, the starlet smoothing of star detection takes one pass per sum, and
  the background level the PSF signal does not read is no longer measured. The results are the
  same to the bit.
- Drizzle takes about half the time it took: the resampling of the first result, the clipping
  of the drops, the rejection and the reading of the next frame are faster or overlap, and the
  result stays the same. It holds up to two frames more in memory while it works.
- Calibration measures the noise and the PSF signal of each light with less memory and on more
  threads, and the last frames of a batch take the threads of those that are done; the results
  are unchanged.
- The memory budget of calibration counts the masters, the samples of the dark optimisation
  and the memory the noise and PSF measurement take for the light that needs the most, so that
  a run stays within it; a budget too small for the masters and one
  frame calibrates one frame at a time and says so.
- `starbench-cli calibrate` gives every frame the automatic output pedestal unless `--pedestal`
  or `--no-clip` says otherwise. With a pedestal of 0, limiting the results to 0 to 1 cut the
  lower half of the noise of a dark background.
- `starbench-cli calibrate --overscan` works without a master.
- `describe_process` answers in a compact form by default, which keeps the description of even
  the largest process small enough for an assistant; `detail: "full"` gives everything as
  before, and `choices_of` lists the options of one parameter, with a filter.
- Every answer of the MCP server that opens images names them by id and name, and the server
  answers in English whatever language the program shows.
- Star Alignment registers frames that overlap the reference only partly, down to about a
  tenth of the field, such as the panels of a mosaic; a frame that fails says that too little
  overlap may be the cause.
- Star Alignment and `starbench-cli register` share their defaults: the distortion model is off
  in the window too, the ringing limit is 0.3 on the command line too, and the window writes the
  registration record beside the registered frames, which a drizzle integration needs. Options
  kept from an earlier version stay as they were.
- The distortion model is kept only where it also predicts the stars it was not fitted to
  better than the transformation alone.
- The header of an integration or a drizzle integration says what is true of the result:
  `EXPTIME` and `TEXPTIME` are the total exposure of the frames combined, `DIT` the exposure of
  each where they all have the same, `DATE-OBS` the start of the earliest frame and `DATE-END`
  the end of the last; the PSF signal keywords of the reference frame are gone. Calibration,
  the Calibration and Integration windows and the caption of Annotation read `DIT` as the
  exposure of a master's frames.
- An integration whose reference frame falls below the minimum weight leaves it out and takes
  the frame of the highest weight as the reference, with a warning, instead of stopping. A frame
  of more than three times the median weight is named in a warning.
- Local normalisation sizes its memory by the machine, as calibration does (a quarter of the
  installed memory, from 2 to 32 GiB), so that more frames are worked on at once.

### Fixed

- The MCP server answers a tool that fails unexpectedly, or a field that does not fit, as a
  failed tool call instead of an error of the server.
- `save_image` without `overwrite` never replaces a file, also one that another save writes at
  the same time.
- `apply_process`, `match_fields` and cancelling a call concern only the call's own steps and
  images, also while the user works on the same images.
- An empty image name no longer names an image without a file.
- Explicit nulls and arguments the schema does not allow are refused before anything happens,
  and the published schemas give the limits the tools check.
- A frame tool of the MCP server whose every frame failed reports an error.
- The HTTP transport of the MCP server applies its size limits per request, closes a
  connection left idle after a blank line sent in two parts, honours `q=0`, and sends no
  `Content-Length` with 204.
- A floating panel no longer reads events that are not the pointer's as such while the
  arrangement is locked.
- Star Alignment no longer takes two different fields of some hundred stars for the same one,
  which happened about once in five hundred such pairs: the best of the many transformations a
  search tries has to pair more stars than chance explains for the best of them.
- Frames with many single hot pixels or cosmic ray hits no longer lose most of their stars in
  Star Alignment, Star Selection and the star measurements: such sharp spots no longer set the
  measure of what a star looks like.
- `starbench-cli register` names a frame that failed or was left out once instead of twice.
- Panels that share a column keep their heights when the edge is folded and unfolded, also
  with four of them in the column.
- The exposure time of an XISF file that names it as a property only, as masters written by
  other programs do, is read, so that a dark can be scaled by exposure time with such masters.
- A master written as XISF says in the file's image type what it is, as its `IMAGETYP` does.
- The noise and SNR weights of Integration, and the scale of its normalisation, no longer
  reward a gradient of the sky: the scale of a frame is measured without its smooth background.
  A frame with a gradient of the sky's level got many times the weight of the others.
- Integration and Drizzle Integration report their progress on the calling thread only and
  without going back while they measure the PSF signal of the frames; `starbench-cli` and the
  Python interface could be called from several threads at once.
- Large-scale rejection keeps to the threads the run was given and can be cancelled.
- An integration on the GPU no longer waits without end when its device thread fails to start
  its work.
- An integration whose reference frame has no weight in a channel, as a frame without stars
  has with the PSF signal weights, takes the frame of the highest weight as the reference
  instead of giving a result without numbers.
- Undo and redo of a state that is still in memory can be cancelled, as the others can.
- The history keeps the image later states are recomputed from in memory when the room for its
  files is smaller than that image, instead of dropping it first.
- Going back in a long history of selections made from the image and steps through them no
  longer takes longer with every such pair.
- Drizzle Integration measures each frame's scale without its smooth background, as Integration
  does, so that a sky gradient no longer raises a frame's weight.
- The rejection of Drizzle Integration judges the samples in the chosen rejection normalisation,
  with sensor noise clipping in each frame's own units, rather than in the output normalisation.
- The noise an integration reports for its result counts each frame only where it has data:
  samples that are not numbers, as beside the edge of a registered frame, no longer count as
  taking part.
- An integration understands a start of the exposure written with a "Z" or an offset from
  universal time when it looks for the earliest frame and the end of the observation.
- The clean-up of history folders left by a crash touches only folders named as the program
  names them, not every folder that begins the same way.
- Detail Preserving Stretch on a GPU agrees with the CPU for a sky that lies closer to the black
  point than single precision tells apart.
- Min/max rejection with counts beyond any number of frames rejects nothing instead of reading
  beyond the samples.
- A drizzle integration of which fewer than three frames are left after the minimum weight no
  longer rejects.
- Sensor noise clipping evaluates the noise model in each frame's own units, scaled to the noise
  measured on the frame, and keeps at least the spread of the stack, so that it no longer rejects
  several per cent of the samples of registered frames and the cores of stars.

## [0.1.6] - 2026-12-12

### Added

- View › Compare Images chooses open images that keep one zoom and position: zooming or
  panning one of them shows the others alike, whether their windows lie side by side or one on
  top of the other. While the active image is compared, Next Image and Previous Image
  (Ctrl+Tab, Ctrl+Shift+Tab) go through the compared images only, to blink between them. The
  context menu of an image's name tab has Compare too.
- View › Arrange Windows puts the image windows side by side, in a grid that fills the
  workspace, or cascaded with every title showing, and fits each image into its window.
  Minimised windows, process windows and process icons stay where they are.

## [0.1.5] - 2026-12-12

### Changed

- Parallel work now runs on one set of threads kept for the whole session instead of starting
  new threads for every step, which makes integration, masters, calibration and drizzle faster,
  most of all with a small memory budget.
- Integration, masters, calibration and drizzle reuse their working buffers from frame to
  frame, so they allocate far less without using more memory at their peak.

### Fixed

- The Windows package could not be built from Linux since the program has translations: the
  build called the translation compiler of the Windows Qt, which does not run on the build
  machine. A cross build now takes it from the Qt of the build machine, as it takes the other
  build tools.

## [0.1.4] - 2026-12-12

### Fixed

- A failure of GraXpert on the graphics card left the user without a way out: on older cards
  or drivers GraXpert shows the reason in a window of its own and logs nothing, so the message
  was empty. The message of GraXpert Background Extraction and GraXpert Denoising now says to
  switch Use the GPU off, which runs the model on the processor.

## [0.1.3] - 2026-12-12

### Added

- Layers gain nine blend modes: Colour dodge, Colour burn, Linear burn, Linear light, Vivid
  light, Pin light, Exclusion, Hue and Saturation, defined for linear data beyond 0 to 1 so that
  a neutral layer never clips bright cores.
- Statistical Stretch brings the sky of a linear image to a chosen brightness from its
  statistics, its black point a number of noise widths below the sky (5 by default, which
  clips next to nothing of plain noise), each channel on its own, linked or through the
  luminance with the colours kept. It says how many samples its black point clips: in the
  console, in its window below Shadow clipping before Apply, on the command line, in Python
  (`statistical_stretch_clipping`) and over MCP (`black_points`).
- Star Stretch lifts an image of stars alone, as star removal leaves it, with one strong curve.
  Both follow the tools of the same names in Seti Astro Suite Pro.
- Continuum Subtraction, a new process in Channels, takes the starlight and the rest of the
  continuum out of a linear narrowband image with one or more registered broadband images, or
  the channels of a colour image, at weights measured from the stars; references that do not
  help get the weight 0. It can subtract the images as they are, starless images you give, or
  run Star Removal (StarNet) or Star Removal (StarXTerminator) on each image in the same step,
  and gives the line with or without the narrowband image's own stars. Its window shows the
  weights with their errors, the stars used and left out, the alignment and a plot of the fit;
  the history keeps the weights, so the step applies again without measuring. Python gains
  `starbench.subtract_continuum`, and the MCP tool apply_process returns what was measured.
- Combine Channels gives each source a colour by hue and strength, with a swatch; presets fill
  the colours and the weights are shown on demand. `--colours` and `colours=` do the same on
  the command line and in Python.
- Add Narrowband, a new process in Channels, puts a one-channel image such as H-alpha or O III
  into a colour image in a chosen colour as one step of its history, with the source's
  background taken off and Add, Screen or Lighten.
- Field Illumination (Process › Information) shows how evenly an image is illuminated: the
  falloff towards the corners in per cent and magnitudes, where it is centred, a slope, each
  colour, 3 x 3 tiles, profiles, a map with contour lines, and dust shadows, for a light, a
  flat or a flat-corrected image. For a flat-corrected image and its master flat it tests
  whether the flat corrected too much or too little and names the offset that would explain
  it, or says why it cannot judge. The command line has `illumination`, Python
  `inspect_illumination`, and the MCP server a tool `inspect_illumination`.
- Mosaics (Process › Mosaic): Reproject to Sky Grid puts plate-solved fields onto one sky grid,
  each keeping only its own box, and Apply to All Fields does it for every chosen field at
  once. Join Fields joins them into a new image by a feathered mean weighted by noise, with
  coverage and field maps and a report of the steps between fields. The command line has
  `join-fields`, Python `sky_grid` and `join_fields`, and the MCP server a tool `join_fields`.
- Annotation (Process › Astrometry) marks and names the galaxies, nebulae, clusters and bright
  stars of a plate-solved picture, with a coordinate grid, a compass, a scale bar and a caption,
  best used as an adjustment layer at the top of a finished picture. Labels are placed where they
  cover no star and as little bright sky as possible, each nearer its own marker than any other.
  Few shows only the notable objects and named stars, Normal and Many add more, Many also
  fainter stars and smaller objects. An object larger than the picture is named across it in
  spaced capitals, and the caption goes to the top or the bottom, whichever hides less of the
  main objects, or into a corner. Markers and designations have a colour for each kind.
- The object catalogue that Annotation reads (OpenNGC, the IAU Catalog of Star Names, the Bright
  Star Catalogue) is not shipped: the program asks before downloading it once, checks every
  file against its checksum, and also takes files given by hand; `starbench-cli objects` and
  `starbench.download_object_catalogue()` do the same. A layer of Annotation keeps the objects
  of its picture, so it draws the same after a crop or a rotation and on a computer without the
  catalogue.
- Integration can weigh frames by their PSF signal or their PSF signal-to-noise ratio, measured
  from the fitted profiles of the stars; Calibration (mono frames) and Debayer (colour frames)
  write the measurement into the headers. Noise weighting stays the default.
- Integration offers multiplicative normalisation with scaling, and local normalisation as a
  choice for the rejection and for the result, with the data taken from beside the frames when
  no folder is given.
- Integration can reject large areas, such as the faint halo of a trail or a cloud, separately
  below and above the centre, with adjustable layers and growth; an isolated rejected pixel is
  not grown.
- Calibration can repair defective pixels within the run: the cosmetic correction, with its
  master dark, defect map, defect list and detection, runs after the flat and before the
  automatic pedestal, and reports the repaired samples of each frame. The separate Cosmetic
  Correction stays as it is.
- Make Master can model a master bias as a superbias, which keeps the pattern of the columns and
  rows without the noise; also as `starbench-cli superbias`, Python `make_superbias` and the
  MCP tool `make_superbias`.
- Calibration takes a defect list, and Preprocessing can look at the other colours when it finds
  defects in raw colour lights.
- Match Fields (Process › Mosaic) brings the fields of a mosaic to one brightness and background
  before they are joined: one gain per channel from the stars of the overlaps and a constant,
  plane or gently curved background per field, from one solution over all overlaps, with what
  the overlaps cannot pin held and reported. Apply to All Fields corrects every field in a step
  of its own history, and every step keeps the whole solution, so undo, replay and a process
  icon need none of the other fields. Also as `starbench-cli match-fields`, Python
  `match_fields` and the MCP tool `match_fields`.
- Reproject to Sky Grid can refine where each field lands from the stars of its overlaps, all
  fields in one solution and each resampled once. The console gives every field's correction
  with its error and every overlap's star distances before and after.
- Join Fields can join along seam lines: each pixel of an overlap and each star come from one
  field, mixed only over a band of 8 pixels, at the cost of up to 1.41 times the noise of the
  mean where two fields overlap.
- Match Fields can take the stars of the star catalogue as its reference, so that fields no
  overlap ties share one brightness; a field the catalogue cannot measure is refused, never
  matched another way.
- Masters are combined on the GPU chosen in the Device menu (Make Master and the Preprocessing
  window, `combine --device` on the command line and `device=` in Python), sharing the rows with
  the CPU, and give the CPU's master bit for bit; a note says so whenever the CPU does the work
  instead.
- Field Illumination recognises stacks (NCOMBINE, STACKCNT, NSTACK, SNAPSHOT, STACKED, a master
  light, or the HISTORY of Integration, Drizzle Integration and Join Fields), or takes Stack as
  chosen, and gives a verdict for a stack: what its header says about a flat, an unknown zero
  point, errors as lower limits, blurred dust, and no judgement of a mosaic.
- Field Illumination looks for the master flat in the image's folder, the folder above and their
  subfolders with the usual names, within stated bounds; of several flats that fit it takes none
  and offers them to choose, and the window, command line, Python and MCP say where the flat
  came from.
- Field Illumination takes a single frame for flat-corrected also when Siril's or Seti Astro
  Suite Pro's calibration HISTORY or CALSTAT says it was divided by a flat, and looks for its
  master flat as for one of its own.
- Dynamic Range Compression can smooth with medians instead of wavelets (Smoothing: Medians),
  with Starbench's own exact multiscale median transform: the dark rings around stars on the sky
  are much shallower and sharp edges stay sharp. It takes longer, about 3 times as long with 6
  layers and 30 times with 10, and runs on the processor.
- Annotation offers further catalogues as optional sets (Sharpless, van den Bergh, Barnard,
  Lynds, Strasbourg-ESO, Arp, Hickson, UGC, Abell), each fetched only with consent; an object
  listed in several is drawn once, under its best-known designation.
- Annotation draws the borders and names of the constellations and a legend, each optional.
- The Selection menu chooses the opacity of the tint that shows a selection or a layer's mask
  (Overlay Opacity: 25, 50, 75 or 100 %), beside its colour.
- A layer's or group's mask can be switched off and on without removing it: Shift+click its
  picture in the layers panel, or Layer › Disable Mask and Enable Mask. The layer then shows as
  without its mask, whose picture is crossed out; the switch is no step of the history. Merging
  and flattening take a mask that is off for none. `change_layer` of the MCP server and the
  Python module switch it too.
- Curves can be limited to a range of tones: drag the two handles below the plot (with Shift for
  the softness) or type the limits in the section Range, and the curves change only the pixels
  between the limits, fading out over the softness beyond them. Limit by chooses the value of the
  pixel that counts, Invert Range acts outside the limits instead, and Show Range tints on the
  image what the range leaves as it is.
- Frame Review looks through many frames quickly before stacking, at one zoom, position and
  stretch: Review... in the File Browser and above the list of every window of frames opens it.
  It plays the frames at a chosen rate, stretches them all from one reference frame or each by
  itself, shows mosaics in grey or quick colour, and holds the reference frame up for comparison.
  It can measure FWHM, eccentricity, stars, background, noise and weight, sorted in its list and
  plotted over the frames.
- Frames rejected in Frame Review are unticked or removed in the list they came from, and Undo
  Review there takes that back; kept frames can be added to any window of frames. Rejected files
  can be moved into a subfolder beside them after a question, never deleting or overwriting a
  file, and moved back while the review is open.
- Annotation has a Style: Quiet (as before), Poster and Chart. Poster keeps the picture nearly
  clean with small corner brackets and sets the names as callouts in dark margins, joined by
  lines that bend once at the frame and never cross; the coordinates are ticks on the frame and
  the caption sets its data in columns. It holds 8, 16 or 24 callouts by Labels and says which
  objects it leaves out. Chart draws the symbols of a star atlas, one shape and colour per kind,
  with the grid, the constellations and a legend of the symbols.
- Flux Calibration (Process › Colour) measures, from the Gaia DR3 stars of a plate-solved linear
  image and its filter and sensor curves, the AB zero point and the janskys one sample unit
  stands for in each channel, and records them in the header (`PHOTZP`, `PHOTZP_R/G/B` and
  related keywords) without changing a sample; as an option it scales the samples to Jy/arcsec².
  Statistics then shows the surface brightness of each channel's median in mag/arcsec². Python
  has `starbench.calibrate_flux` and `starbench.read_flux_scale`.
- Detail-Preserving Stretch (Process › Stretch) takes a linear image to finished tones in one
  step. It sets the black point a few noise widths below the sky, brings the sky to a chosen
  brightness, and adapts the curve to the surroundings of each pixel, so that galaxy cores,
  bright nebulae and stars stay below white with their structure while faint parts keep the
  contrast of the plain stretch. Highlight protection, Contrast recovery, Scale separation,
  Colour saturation and Neutral background set how. It runs on a GPU device and can be an
  adjustment layer; `starbench.detail_preserving_stretch_settings(image)` and the MCP result
  `measured_stretch` give what it measures.
- View › Preview Resolution chooses how finely a preview first follows a change: Automatic,
  Full, 1/2, 1/4 or 1/8. The title bar and the process window say what is shown, and Apply always
  computes the whole image. Where the full preview would take more than two seconds, it waits
  for Full Preview in the process window.
- Gradient Removal by Reference (Process › Background) removes the gradients of a plate-solved
  linear image by comparing it with a plate-solved reference image of the same sky, such as a
  wide-field frame, a stack from a darker site or a survey image: large faint nebulae that the
  reference shows are kept where Gradient Removal would take them for background. The reference
  may differ in scale, rotation, resolution, filter and level; where the structures do not fix
  its scale, the flux calibrations of both headers do. The fitted surface is stored in the step,
  so undo, redo and process icons work without the reference. On the command line it takes
  `--reference`; Python has `starbench.remove_gradient_by_reference`.
- Ctrl+P (View › Preview On or Off) switches the Preview of the process window in front on and
  off, also while an image window is in front.
- Frame Review is listed in the Processes panel and under Process › Preprocessing (the search
  finds it as "blink" too) and opens empty with a list of its own. Frames come in by Add
  Files..., Add Folder... with subfolders, by dropping files or folders on the window and from
  the File Browser; Remove Selected and Clear take them out of the review without touching a
  file. Review... of a window of frames still shows that window's list and acts back on it; the
  review asks before its own list with rejected frames gives way, and before frames added by
  hand end the link to a window's list.
- The window Display Stretch (View › Adjust Display Stretch, the group Stretch of the Processes
  panel, or a right-click on the display stretch cell of an image window) shows the histogram of
  what the image window shows and sets its display stretch: black point, midtone and white point
  by hand, for all channels or each, or the automatic stretch's background target and shadow
  clipping; Stronger brings out faint structure. Apply to the Image turns the display stretch
  into a step (Auto Stretch or Histogram Stretch) and switches it off, so the picture stays;
  Copy To and process icons give it to other image windows. A file saved with a stretch set by
  hand opens with it.
- Histogram Stretch can stretch each channel by itself, and `starbench.display_stretch_settings`
  in Python gives the settings of the automatic display stretch for Auto Stretch. The MCP tool
  `render_view` can render with the window's display stretch.
- Gradient Removal by Reference can take the H-alpha all-sky map of D. P. Finkbeiner (2003, from
  the surveys VTSS, SHASSA and WHAM) as its reference for an H-alpha image: Reference › H-alpha
  all-sky map fetches a cutout for the image's field from the service hips2fits of the CDS,
  through the star catalogue's cache and online switch; the console says what is sent (the
  field's centre, size, scale and orientation). The map resolves 6 arcminutes where VTSS or
  SHASSA cover the sky and about a degree elsewhere, so fields under 3.2 degrees, colour images
  and images of another filter are refused with the reason. The command line has
  `--reference-source halpha_survey`, Python takes `"halpha_survey"` in place of the reference
  image. A reference whose header states its resolution (`BMAJ`) is taken as a map without
  stars. About names the map, its surveys and the service.
- Star Alignment can align the red, green and blue of colour frames each by itself (Channels
  separately, `register --align-channels`, `align_channels=True` in Python), so that the
  dispersion of the air and the lateral colour of the optics leave no coloured fringes on the
  stars of a stack. Each channel gets a shift and a scale against the frame's transformation
  onto the reference's green, shown per frame in the console and the result; a channel with too
  few stars keeps the frame's transformation and says so. Off by default: it takes two to three
  times as long.
- Registration records keep the channels' shifts and scales (version 2, written only for frames
  that have them), and Drizzle Integration drops each colour with its own transformation, from
  debayered frames and colour mosaics alike.
- Annotation draws the figure lines of the constellations: on by default in Chart, a setting in
  Quiet and Poster. The lines are thin, solid and a calm blue under every marker and label, stop
  short of the stars they join, and follow the sky through the image's solution, distortion
  included. The lines are an optional download in Annotation's Catalogues menu
  (`starbench-cli objects download --set constellation_lines`,
  `starbench.download_object_catalogue(sets=["constellation_lines"])`): the lines of the IAU and
  Sky & Telescope (CC BY 4.0) as d3-celestial of Olaf Frohn publishes them. Without the file a
  picture is drawn without its lines and says what to fetch. A layer of Annotation keeps the
  lines of its field, so it draws the same without the file, and steps saved earlier replay
  unchanged. Python has `starbench.field_constellation_lines(image)`.
- Integration and Drizzle Integration find the area all frames cover: the largest upright
  rectangle in which at least a share of the frames (0.9 unless changed, so that one stray frame
  does not shrink it) has data. They name the frames that limit it and record it in the stack's
  header (`CAREAX` and the keywords with it); the samples of the stack are as before. Crop's new
  button To the Area All Frames Cover takes the recorded area as an ordinary step that Undo takes
  back; for an image without a record, such as a mosaic of Join Fields, it finds the largest
  rectangle whose pixels all hold values, and refuses where a border of zeros cannot be told from
  black sky. With Crop to the area all frames cover, Integration and Drizzle Integration write
  the stack, its rejection maps and its weight map cropped at once, the astrometric solution
  moved along. The command line has `integrate` and `drizzle` with `--common-area-share` and
  `--crop-to-common-area`, and `apply crop --common-area`; Python has `crop_area()` and the two
  options; `apply_process` of the MCP server takes `common_area` for Crop. Asking for a share of
  the frames is an idea of Seti Astro Suite Pro's stacking, credited in both processes.
- Line Pattern Removal (Processes › Preprocessing) removes banding: an offset of each row and
  each column, measured against the sky beside it and outside objects, so that stars, a bright
  object that fills part of a line and the gradient across the image stay, and lines that sit
  higher or lower from some point on. A frame of a colour filter array is treated colour by
  colour, and an image without a pattern is left as it is. Result can show the pattern that
  was taken off. A pattern broader than about half the Background scale stays, since it cannot
  be told from sky of that size.
- Cosmetic Correction can remove the line pattern of each frame in the same pass over the files
  (section Line Pattern; `--line-pattern` and its options on the command line, `line_pattern` in
  Python and in `cosmetic_correct_frames` of the MCP server), after the defects are replaced,
  and measures the noise keywords again. With the option off its files are as before.
- The program speaks German: Edit › Settings › Appearance › Language chooses the system's
  language, English or Deutsch, from the next start. The menus, the main window with its panels,
  tools and image windows, the settings, the process windows with their messages, and the names,
  parameters and descriptions of the processes are translated. Messages of a run of a process,
  the command line and Python stay English.
- The File Browser lists the program's own files too (process icons, scripts, arrangements and
  registration records, curves, texts and logs), shows what each holds in the place of the
  preview, and opens each as the program's menus do: process icons onto the workspace, an
  arrangement into Preprocessing, a registration record into Drizzle Integration, a curve into
  the curves of Spectrophotometric Colour Calibration, and a script of the script folder as its
  process. A text, a log or another file the program has no use for opens in the system's
  program for it, also from a row's menu (Open with the System's Program); programs are never
  started from the browser.
- Dynamic Range Compression has two new advanced options, Fine ringing correction and Broad
  ringing correction. They lift the dark rims a strong compression leaves around stars and
  edges, and the dark halo around a bright core, on the CPU and on GPU devices. Both are off
  by default, so existing results are unchanged.
- Curves keeps a curve for each of its targets and applies every changed curve in one step,
  in a fixed order (channels, RGB, luminance, L*, a*, b*, chroma, relative chroma, hue,
  saturation). A row of buttons below the plot chooses the curve to edit, underlines changed
  ones and draws them pale behind it. Settings saved with Acts on keep their meaning: the
  points become the curve of that target.
- Curves has a new target, relative chroma (c*%): the chroma as a share of the most a colour
  of its lightness and hue can have, which keeps lightness and hue.
- A process window can show the whole description of its process and what each setting
  does: the ? button beside Reset, or F1, opens it below the settings as text to read and
  copy; Escape closes it. Help in the context menu of the tool panel, or F1 there, opens a
  window with it showing.
- Processes that take up the method, an idea, default settings or code of another free
  program say so in a quiet line above their settings, and About › Acknowledgements lists
  them all under Methods and code from other projects. The command line (`describe`, and the
  help of `debayer` and `cosmetic-correction`), Python (`ProcessDeclaration.credits`,
  `starbench.Credit`, the docstrings) and MCP (`credits` in describe_process) give the same
  credits.
- Calibration can subtract a sensor's overscan regions and crop the frames to the image
  area.
- Integration offers linear fit clipping and the generalised extreme Studentised deviate
  test (both on the CPU), and a cutoff of 5 deviations for winsorised sigma clipping.
- Integration gives one caution when it has to measure the noise of frames without noise
  keywords.
- `STARBENCH_PACKAGE_ANY_QT=ON` makes a package to try the program with from the Qt that is
  installed, where a package otherwise needs the Qt release its notices were written for.
- Curves acts on the CIE axes a* (green to red) and b* (blue to yellow), each kept apart from
  the other and from the lightness, and on the hue and the saturation of HSV with the CIE
  lightness of each pixel kept.
- Curves offers two more curve shapes: the cubic spline, the smoothest curve through the points,
  and straight lines from point to point.
- The curve editor shows a strip of colours along the axes for the hue, a* and b*, and marks the
  grey in the middle of a* and b*.
- Edit › Settings › History › Layer Composites sets one memory budget for the layer composites
  of all open images: Automatic (a quarter of the computer's memory, at least 2 GiB) or a value
  in GiB; the image in front keeps its composites first.
- Spectrophotometric Colour Calibration and Dual-Band Separation read the image's header and
  suggest the camera's kind, sensor and filters, from a table of 161 astronomy cameras and your
  own `cameras.tsv`; Take Suggestions sets them, and only the colour camera of a mosaic pattern
  is set by itself in an untouched window. `starbench-cli curves --suggest`,
  `starbench.camera_suggestions` and the MCP tool `image_header` show the suggestions.
- Combine Channels records each channel's filter as FILTER_R, FILTER_G and FILTER_B.
- Gradient Removal can keep the background it fits (Background in its window): as a separate
  image beside the corrected one, or as a layer named Background above the untouched layer that
  corrects it with Subtract or Divide, so that merging it down gives exactly the corrected
  image. Result also gives the correction layer itself, for the command line.
- New blend mode Divide: the composite below divided by the layer.
- Curves can act on the red, green or blue channel alone, leaving the others exactly as they
  are, on the CIE lightness while keeping the colour, or on the chroma (how colourful a pixel
  is) while keeping lightness and hue; colours that would leave 0 to 1 get only as much colour
  as fits. The histogram behind the curve, the pointer marker and the tooltips show the
  quantity the curve acts on.
- Integration rejects and combines on the GPU chosen in the Device menu (or with `--device` on
  the command line and `device=` in Python), sharing the rows with the CPU, and gives the CPU's
  result bit for bit; a device without 64-bit floating point leaves the run to the CPU and says
  so.
- Pixel Math reads other open images of the same size: `image("Ha")` for an image,
  `image("Ha", r)` for one of its channels and `median(image("Ha"))` for its statistics; a grey
  image gives its one channel to every channel. With Result set to "Make a new image" it leaves
  the target as it is, so a colour palette can be built from grey images. The expression editor
  lists the open images of the target's size and writes their names correctly quoted, and the
  Examples menu names each example by what it does and adds palettes, star screening and
  continuum subtraction. On the command line Pixel Math reads the files its expression names,
  and Python gains `starbench.pixel_math_images`.
- File › Export writes the image, its layers flattened, to a PNG (8 or 16 bits) or JPEG file for
  sharing, tagged as sRGB and without header keywords, optionally as the window shows it ("As
  shown") and resampled to a longest side; the image keeps its own file. `starbench-cli convert`,
  Python's `save_image` and the MCP tool `save_image` export to .png, .jpg and .jpeg the same
  way, with options for bit depth, quality and longest side.
- The empty workspace lists up to four of the images opened last under "Recently opened", and
  File › Open Recent lists up to ten and can be cleared; an image that is no longer there leaves
  the list with a message.
- The title bar of a process window shows the symbol of its process before the title, also when
  the window is minimised.
- View › Stretch Channels Together, on by default, lets the display stretch brighten the colours
  of a colour image each by itself, which shows the background of an image with a colour cast
  neutral before colour calibration; the window's bar then reads "display stretch on, per
  channel", copies of the window take the choice, an XISF file saved so opens so again, and the
  MCP tool `render_view` follows it and says so (`linked_channels`).
- Releases are made from a version tag by a workflow of their own, which drafts the release with
  the packages, their checksums, the version's section of this file, and the sources of the
  libraries compiled into the programs and of the Qt modules in the packages.
- Floating-point files that store counts (more than half of their samples above 1) are scaled to
  0 to 1 on opening, with a notice in the console and a record in the header. Edit › Settings ›
  Files, `--as-stored` on the command line and `as_stored=True` in Python keep them as stored.
- Deconvolution (BlurXTerminator) gains a lunar/planetary mode for images without stars, which
  sharpens details by a PSF diameter you give.
- Noise Reduction (NoiseXTerminator) gains intensity/colour separation and frequency separation,
  each with its own strengths; the rows a combination does not use are hidden.
- The three RC-Astro bridges let you choose the model version among their advanced settings: the
  newest one your licence covers, or an earlier one, listed once Test in Edit › Settings ›
  External Tools has asked the program.
- Asked for files that are no images, the File Browser shows name, size and date and says what a
  file holds where it can: the processes of a file of process icons, the kind and the number of
  frames of a Preprocessing arrangement or a registration record.
- Edit › Settings › External Tools asks for a program with the File Browser, which lists the
  programs of a folder and says why another file cannot be chosen.
- The File Browser can stand in for the system's file dialog. File › Open, File › Save As,
  Integration's Add Files and Add Folder and the masters of Calibration ask through it, in a
  dialog of its own: Open, Choose, Choose This Folder or Save, with New Folder, a name and a
  format to save under, and a question in the window before a file is replaced. Edit › Settings ›
  Appearance › Files chooses the system's dialog instead, which is the default where the program
  runs in a sandbox. The other places still use the system's dialog.
- The File Browser shows a preview of the current file, stretched as the program shows images
  and read in the background from every n-th row and column, so that a large file costs a few
  megabytes; a file that would be costly to read over the network waits for a click.
- Favourites in the File Browser: folders you add, name and order yourself, by the button beside
  the path, the context menu or dragging. They replace Pinned, and pinned folders are taken over.
- Back and Forward in the File Browser, by the mouse's side buttons, Alt+Left and Alt+Right and
  buttons beside the path; Alt+Up and Backspace go to the folder above. Returning to a folder
  restores its selection and scroll position.
- Your own Python scripts are processes. A script in the script folder (Scripts › Open Script
  Folder) declares its name and parameters in a short block at its top. It gets a process
  window with preview, progress and cancel, runs in your own Python after you have seen and
  allowed it, and becomes one undoable history step that names the script and its version.
- Scripts written for Siril's Python module that read the image, compute with numpy and write it
  back run unchanged. Siril commands and other calls are refused with a message that names them.
- `STARBENCH_START_PICTURE_STEP_TIME` holds every step of the start for that many milliseconds
  in one run, to look at the start picture; a click or a key ends the holding.
- File Browser (File › Browse Files, Ctrl+Shift+O): lists the FITS, XISF and TIFF files of a
  folder with what their headers say. They can be filtered and grouped by type, filter, exposure
  and night, and frames whose temperature, gain, offset, binning or size differ from their
  siblings are marked. Files are opened, added to a window of frames, or dragged out; folders on
  network drives are read in the background, and the window says when one does not answer.
- The windows of frames have a Browse... button, and their Add Files and Add Folder start in the
  folder each window used last.
- Statistics shows how many pixels sit at the minimum and at the maximum, so a clipped image or a
  single hot pixel is plain to see; the command line, Python and the MCP tools give the counts
  too.
- Star Measurement shows widths in pixels or arcseconds as you choose and remembers the choice,
  while copies and CSV files always carry both units.
- The Star Measurement map draws contour lines at round values with their labels, and says when
  the field is flat within the scatter of the stars instead of drawing lines from noise.

### Changed

- Poster's leaders keep clear of the other objects' markers: a callout moves up or down its
  margin, or to the other margin, so that its leader passes beside a marker rather than through
  it. Where no such way exists, the less important of the two objects is left out with its
  marker, and the message names it. A joint designation wider than the margin is shortened
  instead of running out of the picture.
- The display stretch cell of an image window says how the image is shown: auto, set by hand or
  from file, with "per channel" where the channels are stretched apart.
- A step that changes what one unit of the samples stands for (a colour balance or calibration,
  a stretch, Curves, also as an adjustment layer) now removes a flux calibration from the header
  instead of leaving it behind wrong, with a warning in the console; undo brings it back. Steps
  that move, crop, resample, blur, sharpen or denoise the image, take out stars or remove a
  gradient keep it. `starbench-cli apply` says the same on the error stream.
- Ctrl+A switches the display stretch on and off again; View › Display Stretch On is gone.
- Previews of Curves and the other pointwise processes follow a slider at once on images with
  several layers, layer masks or adjustment layers, as they did on a single layer. Gaussian Blur
  and Unsharp Mask preview on a reduced copy with their radius scaled, so that they follow a
  slider on large images.
- Integration and the masters on a GPU device send the device's next rows while it combines the
  ones before, where the processor can write the device's memory directly (resizable BAR, or an
  integrated or software device): runs in which the device does most of the work are faster, and
  they need far less device memory. A device that fails while it uploads, computes or downloads
  still costs no result: the processor combines the rows it had not finished.
- In Annotation, overlapping nebula markers no longer close into one large box: alike markers
  join under one label, and a larger marker gives way to a smaller one.
- Annotation never draws a marker without its label: an object whose label finds no place is
  left out with its marker, and the message names the objects left out. The credit line wraps
  and names only the catalogues the picture shows.
- Calibration computes several samples side by side (with AVX2 where the processor has it),
  finds the flat's means once and needs no extra pass over the frame before measuring the noise;
  its results are the same to the bit.
- The noise measurement of frames (the NOISE keywords of Calibration and Debayer, and frames
  without them in Integration) is faster, with the same results.
- Star measurement reuses the profile values of each accepted step of its fits, which makes the
  PSF signal of Calibration faster with the same results.
- Integration shares each strip between the GPU device and the threads by the speeds of both
  measured during the run, so that a slow device, or a device beside few threads, no longer
  holds up the run; where the device would not make it faster, the CPU combines every row and
  the report says so.
- Choosing another device in the Device menu renders again at once every open image whose
  Masked Stretch layers it changes, so that the image shows what saving and exporting write;
  other images are left as they are, and no history step is computed again.
- A device that fails while rendering layers is reported again after it has worked in between,
  and a render failure after a step falls back to the processor with exact accuracy too,
  instead of failing the step.
- With Solution "given", the solving settings of Match Fields are greyed out.
- Margins and spacings throughout the program follow five named steps on a 4-pixel grid, so
  related controls sit closer together and sections stand clearly apart; process windows are a
  little lower.
- At its least height a process window scrolls its settings instead of squeezing its panels, so
  the note of the colour calibration is never cut. The windows of the colour calibrations,
  Continuum Subtraction and Match Fields keep no empty room for findings before the first run.
- Reproject to Sky Grid credits Siril for the idea of the smallest-area rotation.
- Linear fit clipping and the generalised ESD test run on the GPU, with the same result bit for
  bit as on the processor.
- Calibrated mono frames and debayered frames carry the PSF signal keywords and a HISTORY line
  when the noise is measured, which takes longer for the fits of the stars.
- With a GPU chosen in the Device menu, adjustment layers of Masked Stretch are computed with the
  fast 32-bit variant that its steps already use (every sample within 0.0001 of the exact
  result). What the image shows while a layer is edited is exactly what flattening, merging,
  saving and exporting write. The processor, or the exact accuracy, computes the exact result,
  and when the device fails the processor takes over with a single warning in the console.
- Open Script Folder and Open Log Folder show their folders in the File Browser instead of the
  system's file manager.
- Scripts is a menu of its own in the menu bar, after Process, instead of a submenu of Process.
- Masked Stretch computes its preview and its step on a GPU device in 32-bit floating
  point, several times faster at many steps, with every sample within 0.0001 of the exact
  result; the console says so, and choosing the processor in the Device menu gives the exact
  result. The command line, Python and MCP stay exact unless asked for the fast variant
  (`--gpu-accuracy fast`, `gpu_accuracy="fast"`, `accuracy: "fast"`).
- Masked Stretch computes each distinct value of a one-channel image of 8 or 16 bits only
  once, many times faster at many steps and with the same result to the last bit.
- Calibration fits the dark current to each light by default (dark optimisation on the hot
  pixels, threshold 3, whole frame). A dark that contains the bias needs a master bias for
  this; without one it is subtracted as it is. Scaling by exposure time and no scaling
  remain as choices, and settings or icons that asked for exposure scaling keep it.
- Calibrated results are limited to 0 to 1 by default (turn `clip` off to keep values below
  0), and the least usable flat value is 0.005 of the flat's mean.
- A PEDESTAL keyword is always read in 16-bit data numbers, fractions included. Only files
  that earlier versions of Starbench marked "units of the samples" are read in units of the
  samples.
- Preprocessing scales the flat of a colour sensor per CFA colour.
- Integration uses the biweight midvariance as its scale; winsorised sigma clipping stays
  the default rejection. The rejection maps count the samples that range rejection left out
  (switchable).
- The NOISE keywords of an integration are propagated from the frames' noise, weights and
  kept samples. The noise measured on the result, which reads low after registration, is
  kept as MNOISE.
- Curves joins its points with Akima's curve by default, in new windows, new adjustment
  layers and in calls from the command line, Python, scripts and MCP that name no curve
  shape; name `interpolation=monotone` to keep the earlier result. Process icons and history
  steps saved without a curve shape keep the monotone curve.
- The list of blend modes is grouped by what the modes do, with separators, and every mode has
  a tip saying what it does to the picture below.
- In Curves, the choice that acts on every channel alike is now shown as RGB and the curve
  shape Rounded as Akima; stored settings keep their meaning.
- The notices and the About dialog of a package carry the acknowledgements that the licences of
  libjpeg-turbo and FreeType in Qt ask for, and the sentence on the names of other programs is
  the same in the README, the About dialog and the notices.
- A locally built package says plainly whether the build was told where its sources are
  published; packages of a pull request name the pull request's own commit.
- A release requires that continuous integration passed on the tagged commit, and making a
  package stops if it holds Qt libraries or plugins of a module it does not know.
- The help of Dynamic Range Compression says why it alternates its iterations.
- Dynamic Range Compression applies the midtones balance in every iteration, before the
  lightness mask, bringing each iteration's median back to that of its input. Results change
  with two or more iterations, and with the lightness mask, when the balance is Automatic or
  Manual.
- Dynamic Range Compression treats a layer whose smoothing is wider than the shorter side of
  the image as reaching no further: the result then follows the image's large-scale
  brightness. Results change only for images shorter than 2^(Layers + 1) + 1 pixels on a side
  (129 for 6 layers); the help of Layers names the sizes.
- Dynamic Range Compression: in RGB the lightness mask protects each pixel by its lightness L*,
  the same for its three channels, instead of each channel by its own value. Results with the
  mask on colour images in RGB change; everything else stays the same.
- Result in Gradient Removal stands with the main settings, below Correction, and no longer
  under Fine tuning.
- Gradient Removal's corrected image rounds its correction once, so it may differ from before
  by about one unit in the last place.
- Masked Stretch runs its steps in 64-bit floating point on GPU devices that have it, several
  times as fast as before and still bit for bit the CPU's result, and its measurements take
  about half the time.
- Masked Stretch computes several pixels side by side on the processor (two, four with AVX2,
  eight with AVX-512F, chosen at run time), several times as fast as before with the same
  result to the last bit. On the GPU it runs in larger tiles, splits many steps over several
  runs and corrects the device's quotients with fewer operations, still bit for bit the
  processor's result.
- A Pixel Math expression that reads another image is kept in the history as it was made and
  cannot be an adjustment layer; expressions without other images stay adjustment layers and
  now preview on a region.
- Building Starbench needs libpng and libjpeg-turbo, used when installed and otherwise built
  from source (`STARBENCH_FETCH_PNG`, `STARBENCH_FETCH_JPEG`); the notices of a package list
  both.
- Every list shares one row: 20 pixels high, the current row with a tint and a bar at its left
  edge, symbols and details quieter until pointed at; an empty Layers or History panel says in
  one grey line what it will show.
- The Histogram panel fills each channel's curve lightly, puts values on its axis, says how much
  is clipped at 0 and at 1, marks each median with its channel's colour, and has Log as a switch
  in its header.
- Titles are set in medium weight instead of semibold, and process windows, the Settings dialog
  and the list of processes share one kind of section title.
- Sections of process windows and groups of the list of processes fold with a short slide of 120
  milliseconds, which is off where the system's animations are off; the window takes its new
  size at once, so its buttons never move during the slide.
- Every row of the list of processes can be dragged, the commands too: Plate Solve, Statistics,
  Star Measurement, Aberration Inspector, Split Channels and Extract Luminance dropped on an image
  are opened for that image, and Plate Solve and the preprocessing commands dropped on the
  workspace become a process icon with their default settings; the status line says where the
  dragged row can be dropped.
- A star removal keeps the stars as a layer above the starless image, to screen, unless the row
  Stars of its window says otherwise; "Not kept" gives the starless image alone as before.
- The notices of a package say where the source of everything in it is, list the code of third
  parties inside Qt with its licence texts in `licenses/qt`, name only the Qt modules the package
  holds, and show the versions of LZ4 and pugixml as libXISF bundles them.
- The descriptions and help texts of Masked Stretch, Linear Fit and LRGB Combination are reworded;
  what the processes do and their defaults are unchanged.
- "Sigma clipping" of the master dialog and of `combine` is now the classic form, as in
  Integration: the median as centre and the standard deviation as spread. The former form with
  the median absolute deviation is kept as "Robust sigma clipping", and Automatic chooses as
  before. Stored settings that name "sigma_clipping" now mean the classic form, which rejects
  fewer good samples and cannot reject a single outlier among fewer than about ten frames.
- Arcsinh Stretch, Histogram Stretch, Generalised Hyperbolic Stretch, Curves, Dynamic Range
  Compression and Masked Stretch refuse an image in data numbers with the message of Auto
  Stretch, where they turned it white or left it unchanged without a word.
- Masked Stretch refuses an image whose sky lies above Ceiling, names the measured sky and
  suggests a Ceiling, where it stretched such an image far too bright.
- Colour calibration, Broadband Star Colour and the plate solver use the stars of a catalogue
  that ends above the automatic depth, and say how deep it went, where they refused offline.
- Deconvolution (BlurXTerminator) greys out the settings that Correct only, the lunar/planetary
  mode and Automatic PSF leave unused.
- Every place that asks for files, a folder or a program now asks with the File Browser: the
  frame lists and output folders of the preprocessing windows, the master dialog, Combine
  Channels, curves, arrangements, process icons, CSV files, the program log and the folders in
  Settings. Asked from a dialog, the File Browser stands in front of it and gives the focus back;
  closing the window that asked cancels the request. Edit › Settings › Appearance › Files still
  chooses the system's dialog instead.
- The noise estimate now comes from the multiresolution support (Starck and Murtagh 1998): stars,
  nebulae and hot pixels no longer count as noise, and uniform or quantised noise is measured
  correctly. It is the figure of Statistics, the NOISE keywords of calibrated and debayered
  frames, the noise weights of Integration and the thresholds of Wavelet Noise Reduction, Wavelet
  Sharpening and the colour noise reduction of LRGB Combination. On images rich in stars the
  figures are lower than before, and a noise reduction with stored settings is gentler there and
  keeps more of the light of faint stars.
- The star catalogue no longer asks the VizieR mirror in Russia; after the CDS it asks the
  mirrors in the USA, South Africa and India. The help of the command line and of Python says
  where the mirrors stand.
- The processes that run another program are named by what they do, with the program in brackets:
  Star Removal (StarXTerminator), Noise Reduction (NoiseXTerminator), Deconvolution
  (BlurXTerminator), Star Removal (StarNet), Noise Reduction (DeepSNR), Background Extraction
  (GraXpert), Denoising (GraXpert), Green Noise Removal (Siril), Denoise (Siril) and Unclip Stars
  (Siril). Saved icons and steps keep working. Help › About, the notices and the README say that
  such names belong to their owners and that Starbench is not connected with them.
- The File Browser lists all image files, one format or all files by choice, shows the details of
  the current file by default with the fields that matter on top, opens wider, and closes when
  Open has handed its files over; added to a window of frames, it stays open.
- The map of Star Measurement is graded more finely: up to fifteen contour lines and bands
  instead of six, as close as the scatter of the map's values allows. A field with FWHM from
  1.17 to 1.73 pixels gets a line every 0.05 pixels where it got one every 0.1.
- Process windows no longer snap: they lie exactly where you put them, in the workspace or
  floating, and image windows no longer snap to them. Image windows snap to each other and to
  the workspace as before.
- A process window let go low in the workspace, where its lower part would reach below it, is
  now in the workspace as one opened there is (its settings scroll) and stacks with the images,
  instead of floating in front of them.
- Select Stars and Select by Range make a grey mask image by default, and Selection › Selection as
  Image opens any selection as one, to work on with every process; dragged by its name onto a
  layer it becomes the layer's mask, with Shift onto an image its selection. The windows' Result
  choice still makes the selection in the target image at once. A layer mask chosen in the
  layers panel is shown with the selection overlay.
- The process panel is quieter and easier to scan: groups are set apart by space, the current
  row is marked as in the Layers and History panels, folded groups stay folded, and the title of
  the group in view stays at the top while scrolling. Favourites (by dragging or from the
  context menu) and Recently used sit at the top, bridges whose program is not found say so, a
  search without a match offers a close spelling, and a dragged process shows its process icon.
- The colour calibration, Broadband Star Colour and Dual-Band Separation ask for the camera as
  its owner knows it: the kind of camera, a colour sensor as one entry or a mono sensor with its
  filters, the protective glass and the filter in front, each picked by maker and model, with
  the rows the camera does not need hidden. Steps, icons and scripts of earlier versions give
  the same results, and the new CALGLASS keyword records the glass.
- Reading the header of an XISF file no longer reads and decodes the file's attached properties,
  so masters with large properties are described in a fraction of the time.
- An open process or tool window over the workspace stacks with the image windows: a click on an
  image brings the image in front, a click on the tool window or calling it again brings the
  tool window back. Moved beside the main window or onto another screen, it floats above the
  main window as before, and it joins the workspace again when let go inside it.
- A tool window that grows near the lower edge of its room stays where it is and lets its
  settings scroll; it no longer moves up over what lies above it.
- Plate Solve explains the field under the pointer in the place below its buttons, where the
  progress and the solution are shown; with no solution yet, it says there what the command does.
- Tool windows show their tooltips also while another window of the program is the active one.
- The Image Header window is resized in both directions and keeps the size it is given; its
  height no longer returns to that of its contents.
- Statistics shows its figures beside their labels instead of at the far side of the window.
- The optional test of installed external tools no longer runs StarNet or DeepSNR, whose
  agreements forbid using them to test other software; the licensing notes say so, and say that
  the terms of fetched catalogue data are for the user to keep.

### Fixed

- A long title of a group of settings is no longer cut off at its end.
- A step applied as a layer now settles a process that reads other images, as other steps
  already did, so that the layer no longer needs those images.
- The programs no longer keep up to several gigabytes of freed working memory after a few
  integrations, masters, calibrations or drizzle runs on machines with many processor threads;
  results are unchanged.
- A saved sequence or process icon with a settled step of the colour calibration or of
  Continuum Subtraction replays after an imported curve it names was removed: the step holds
  its numbers and reads no curve. A new fit or measurement that would read the curve says to
  import it again.
- Broadband Star Colour keeps the imported curves a step read, including those the image's
  colour calibration named, so that undo, redo and replay give the same result after a curve
  is imported again or removed; an imported curve that is no longer available is refused
  unless the step keeps it.
- Dual-Band Separation: a step or an adjustment layer keeps the imported curves it uses, as they
  were when it was made, so that importing a curve again or removing it no longer changes its
  pixels, its undo and redo, or a recomputed history step. The window of such a layer names the
  kept curves, says when the imported curve of the same name differs or is gone, and Take
  Imported Curves takes the imported one as a new step. Process icons keep only the names of
  imported curves and read them where they are used.
- The count of calibrated samples below 0, and the warning about a bias subtracted twice,
  work with clipping on.
- Showing a hidden layer again no longer computes it: its composite is kept while it is hidden
  and still valid, so only the layers above it are computed, and hiding and showing the top
  layer computes nothing.
- A clipped layer that becomes the top of its unit when the clipped layers above it are hidden
  now shows the unit's mixing correctly.
- The histogram panel no longer counts an image again when a layer is shown and hidden back and
  forth.
- The console no longer marks what a process measured or fitted as a warning (the black point
  and background of Masked Stretch, the settings Arcsinh Stretch found, the lines of Dual-Band
  Separation); only what a process could not do as asked is one.
- The process list stays where it was scrolled to when a process is opened from it, and the
  current row stays the one that was clicked.
- Masked Stretch no longer leaves a linear image unchanged as stretched already when its sky
  lies wholly above Ceiling; it says that the sky lies above Ceiling and suggests a value, on
  the CPU and the GPU alike.
- The defect map no longer marks good columns as cold at the edges of a master dark or beside a
  defective column.
- A frame whose stars are all drawn out, by a tracking error or the optics, keeps its stars: the
  roundness of a star is judged against the other stars of the frame. Before, such a frame lost
  most of its stars, the bright ones first, in Star Measurement, the star selection and the
  registration of frames. On frames with round stars the limit is a few hundredths wider than
  before, so a registration can differ in its last digits.
- Spectrophotometric Colour Calibration refuses, with what to do, two or three channels with the
  same filter curve or narrowband line, which gave every star the same expected colour, and a
  sensor curve together with the channel curves of a colour sensor, which counted the sensor's
  efficiency twice.
- A change of the image's header (Image Header, a plate solution, a recorded white reference)
  recomputes the adjustment layers whose process reads the header, and only those; all other
  layer composites stay cached. A replayed sequence that selects after a header step selects
  from the picture with the new header.

## [0.1.2] - 2026-12-11

### Added

- Calibration is a process of its own: it calibrates frames with bias, dark, flat and flat-dark
  masters, with pedestals, flat scaling for each channel, checks for common mistakes, integer or
  floating-point results and a noise keyword in every frame. It runs from its window, the
  command line, Python and the MCP tools.
- Integration is a process of its own: it combines frames by average, median, minimum or maximum,
  with separate normalisation for rejection and for the result, frame weights, further rejection
  methods, rejection maps and statistics for each frame. It runs from its window, the command
  line, Python and the MCP tools.
- Calibration and Integration are listed in the Preprocessing group of the tool panel and the
  Process menu; their windows float, minimise and keep their options as process windows do.
- Calibration and Integration can be kept as process icons, which hold their options and masters
  and open the window with them.
- Plate Solve can be kept as a process icon; applied to an image, the icon solves that image.
- Masked Stretch brightens a linear image to a chosen background level in many small steps
  that spare bright pixels, so that stars stay small and keep their colour.
- A Statistics window under Process › Information shows exact statistics of the image for each
  channel and the luminance (counts, mean, median, extremes with their positions, deviations, MAD,
  biweight midvariance and the noise estimate), for the whole image or the selection, with an
  optional range and several number formats; it copies them as text and saves them as CSV.
- Rotate turns the image by any angle on an expanded or kept canvas, or by quarter and half
  turns and mirror images, which copy the pixels without loss.
- Resample changes the number of pixels by a scale or to a width and height, bins by average,
  median, minimum or maximum, or enlarges by whole pixels, with anti-aliased interpolation and
  an automatic choice of kernel.
- Linear Fit (Process › Colour) matches the levels of an image to a reference image of the same
  field, channel by channel, with a robust straight-line fit, or the channels of a colour image
  to one of its own.
- Image Header (Process › Information) shows the header keywords of an image and edits them
  (values, comments, names, order, COMMENT and HISTORY) as one step that can be undone, kept as
  an icon and applied to other images; also as `starbench-cli header`, in Python and through
  MCP.
- Star Alignment (Process › Preprocessing) aligns frames by their stars into a folder, with an
  optional distortion model and a ringing limit; it can leave out frames by star count, FWHM,
  elongation or residual and keep the transformations in a registration record. The command
  line, Python and MCP can do the same, and Python can also align one image onto another.
- LRGB Combination (Process › Channels) gives a colour image the lightness of a luminance image
  and the colour of red, green and blue images, with lightness and saturation curves, colour
  noise reduction and a luminance-ratio method for linear images; it can also make a new colour
  image.
- Local Normalisation (Process › Preprocessing) matches the brightness and the background of
  registered frames to a reference locally, so that gradients that differ from frame to frame
  no longer disturb the rejection and the result of Integration, which can use the data it
  writes; also on the command line, in Python and through MCP.
- Star Measurement (Process › Information) measures the stars of an image (FWHM, half flux
  diameter and eccentricity with their spread, in pixels and arcseconds) with a Moffat or
  Gaussian profile, shows them as a map and a sortable list, and compares image files with a
  weight for each frame; also as `starbench-cli stars`, in Python and through MCP.
- Aberration Inspector (Process › Information) shows the stars of the corners, edges and centre
  side by side with their FWHM and eccentricity, tells sensor tilt, field curvature and
  elongation apart in words with figures, and can open the mosaic as an image; also as
  `starbench-cli aberration` and in Python.
- Cosmetic Correction (Process › Preprocessing) replaces hot, cold and dead pixels and defective
  columns of calibrated frames from a master dark, a defect map, a defect list and what it finds
  in each frame; in raw colour frames it tells sharp stars from hot pixels by the pixels of the
  other colours around them.
- Debayer (Process › Preprocessing) makes the raw frames of one-shot colour cameras into colour
  images with RCD, VNG, bilinear or superpixel, from the Bayer pattern of the header or a chosen
  one, also as separate channel files, and measures each colour's noise on the raw samples for
  the weights of Integration.
- Broadband Star Colour (Process › Colour) gives the stars of narrowband images the colours they
  would have through broadband filters, from their Gaia spectra, their colour BP − RP or their
  own light, keeping their brightness and leaving the nebula as it is.
- Dual-Band Separation (Process › Channels) separates H-alpha and O III in a colour image taken
  through a dual-band filter: it removes the crosstalk of the camera's channels from the
  channel, sensor and filter curves or from six given numbers, weights the channels by their
  measured noise and says what the separation costs in noise. It can take the curves and
  factors of the image's colour calibration, and gives an HOO colour image or the two lines as
  plate-solved images of their own; also as `starbench-cli separate-dual-band`, in Python and
  through MCP.
- Drizzle Integration (Process › Preprocessing) combines the frames of a registration record
  onto a finer grid without interpolating them, and drizzles the raw frames of a colour camera
  straight from their mosaic, with the normalisation, the weights and the rejection of
  Integration and a weight map beside the result; also as `starbench-cli drizzle`, in Python
  and through MCP.
- Help › What's New lists what each version added, changed and fixed.
- Help › Show Program Log shows the messages of the run with the details a problem report needs,
  to read, search, copy and save. Each run also writes its log to a file, so that it is there
  after a crash.

### Changed

- The light theme has a mid-grey workspace, beside which the dark background of a stretched image
  no longer looks washed out.
- Dynamic Range Compression runs on the GPU on devices that compute in 64-bit floating point.
- Adjustment layers are computed on the device chosen in the Device menu; when that fails, they
  are computed on the processor and the console says so.
- When the Gaia archive does not answer, stars and spectra are asked of VizieR and its mirrors;
  when every service fails, one message names each with its reason.
- Calibrating and integrating frames on the processor is faster, with the same results.
- What a process says about its run appears in the console.
- Spectrophotometric Colour Calibration records its white reference and its curves in the
  header, so that later steps can use them.
- Arcsinh Stretch can find its strength for a chosen background brightness and its black point
  from the sky; its window has the histogram editor, which offers both at a click. New colour
  options let bright stars turn white and mix colour keeping with a stretch of each channel.
  It also runs on the GPU.
- Gradient Removal has a second model, Flexible surface, that follows light domes and vignetting
  a polynomial cannot, passing under stars and nebulae; Stiffness sets how closely it bends. A
  new Result option shows the fitted background model.
- Spectrophotometric Colour Calibration also uses catalogue stars without a Gaia spectrum, as
  black bodies of the temperature their colour BP − RP gives, corrected by the relation the
  field's stars with a spectrum show and weighted less; stars whose BP and RP disagree with G
  are left out. The result says how many stars of each kind were used, and a field without any
  spectrum is still calibrated, with a warning ("Use stars without a spectrum", on by default).
- Crop can cut by fractions or margins, enlarge the canvas with an anchor and a fill, and keep a
  turned, scaled or mirrored rectangle. Its window draws the frame on the image to move, resize
  and turn by dragging; Enter applies and Escape takes changes back. Earlier settings give the
  same results.
- Crop, Rotate and Resample show the size of the result and keep the plate solution with its
  distortion, the pixel size, the binning and the Bayer pattern correct. Their group in the tool
  panel is called Geometry.
- Select by Brightness is now Range Selection: it selects by luminance, lightness, a colour
  channel, the brightest or darkest channel or saturation, can scale the selection by the value,
  shows the histogram of the values with handles for the two limits and can link them. Selections
  made before give the same result.
- Gaia stars and spectra are also read from the files that the European Space Agency publishes
  for bulk download, where the archive does not answer and for downloads of spectra; the program
  asks before it downloads more than a limit set under Edit › Settings › Star Catalogue.

### Fixed

- Windows no longer resize or jump when an explanation, a message or a status in them changes.

## [0.1.1] - 2026-12-10

### Added

- Images in FITS, XISF and TIFF are opened and saved, several at once, each in a window of the
  workspace with a name of its own; files can be dropped on the main window.
- Zoom by whole ratios from 1:50 to 50:1, and a display stretch that only you switch on and off.
- Stretches: Histogram Stretch, the automatic stretch, the arcsinh stretch and the generalised
  hyperbolic stretch, set on the image's histogram.
- Processes for curves, Pixel Math, crop, colour balance, neutral background, gradient removal,
  SCNR, saturation, Dynamic Range Compression, multiscale noise reduction and sharpening, unsharp
  mask, blur and Invert, each with a preview before it is applied.
- Every step can be undone; long histories are kept, with older states written to disk.
- Layers with blend modes, opacity, masks, groups and clipping; adjustment layers that act
  continuously; merging, flattening, moving and free transform.
- Selections with the rectangle, ellipse, lasso, polygon lasso and magic wand, by stars or by
  brightness, with an overlay that shows them.
- Painting with the brush, the eraser, the clone stamp, gradients and fills.
- Combining one-channel images into a colour image and splitting channels in several colour
  spaces.
- Preprocessing of whole nights in one window: masters, calibration, defective pixels,
  registration by stars and stacking.
- A plate solver with the Gaia catalogue, asked online or downloaded for use without the network;
  the solution is carried over to images made from solved ones.
- Spectrophotometric Colour Calibration from the spectra of Gaia stars, with sensor curves and
  white references.
- Bridges to external tools: GraXpert, StarNet, Siril, the RC-Astro tools and DeepSNR. Where a
  tool's licence asks for it, its agreement is accepted in the program first.
- Processes run on the processor or on a graphics device; the Device menu chooses, and the
  program starts on the graphics card when the computer has one.
- Process icons keep the settings of a process on the workspace, are applied by dropping them on
  an image and are saved to files.
- Process windows float above the main window, snap to each other and to the workspace, and can
  be minimised onto it.
- The tool panel, layers, history, histogram and console can be docked, shown as tabs or floated,
  and the arrangement is kept for the next start.
- A dark and a light theme, and teal or violet as the accent colour.
- A Python interface, a command line program and an MCP server through which assistants work in
  the running program.
- The Help menu with the version, the licences and the acknowledgements.
- Packages for Linux, Windows and macOS.
