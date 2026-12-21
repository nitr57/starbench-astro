<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Frame Review

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

<!-- MOVED FROM README.md 1070-1104 -->

Frame Review looks through many frames quickly before they are stacked, to find those with clouds,
trails, wind or lost guiding (the Processes list finds it under "blink" too). Opened from the
Processes list or Process › Preprocessing, it starts empty with a list of its own: Add Files..., Add
Folder... (with its subfolders), files and folders dropped on it and Review... of the File Browser
(the selected image files, or all shown) add frames after those there, never one twice, and Remove
Selected and Clear take frames out of the review, never off the disk. Review... above the list of
every window of frames (Preprocessing, Calibration, Cosmetic Correction, Debayer, Star Alignment,
Local Normalisation, Integration, Drizzle Integration) shows that window's list instead; it asks
first where the review's own list holds rejected frames, and frames added by hand to a window's list
ask too, since the review then has a list of its own and no longer acts on the window's. The line
above the list says which list it shows. Every frame is shown at the same zoom and place: Left and
Right (or the wheel over the list) go to the previous and next frame, Home and End to the first and
last, Space plays them at the rate set, F fits, 1 shows actual pixels. One stretch for all frames
(from the reference frame) makes a brighter sky or thin cloud stand out; Each frame stretches every
frame by itself. Colour channels are stretched linked or each by itself, and frames of a colour
camera that are not debayered are shown in grey or in a quick colour. The list shows time, exposure
and filter, the PSF signal weight and SNR where calibration or debayering wrote the PSF signal into
the header, and airmass and focuser temperature where the header has them; Measure adds FWHM,
eccentricity, stars, background, noise and weight, several frames at once and those in view first,
and keeps the numbers in the program's cache folder until a file changes (Measure Anew measures
again). Below the frames, up to three plots share one axis, in the order of the list or by time
with the pauses between nights: the median with a band of ± k σ, a histogram at the side, and a
click shows that frame. Rejection rules (FWHM above a value, stars below 0.6 × the median, noise
above the median + 2 σ, the worst 5 % by weight, and so on, per filter if you like) reject frames
as soon as they are measured; the limits are lines in the plots that you drag, and the list says
which rule rejects a frame, with its value and the limit. X rejects the frame shown by hand or keeps
it against the rules (C held shows the reference in its place); marks by hand stay when the rules
change, and Drop Hand Marks forgets them. Leave Out in ... unticks or removes the rejected frames in
the list the review was opened from, which Undo Review there takes back, Add Kept adds the kept
frames to a window of frames, and Move Rejected Files moves the rejected files into a subfolder
beside them ("rejected" unless you name another), after asking, never deleting or writing over a
file; Move Back moves them back while the window is open. Frames are read as reduced copies on
threads of their own, ahead of the frame shown, within half the memory of Edit › Settings for
rendering; the full frame is read when you zoom in beyond the copy. Marks by hand are kept while
the program runs, the rules and plots in the settings.

<!-- MOVED FROM docs/architecture.md 13955-14133 -->

Frame Review (`frame_review_window.{h,cpp}`) is one floating tool window for looking through many
frames quickly before they are stacked, at one zoom, place and stretch, with marks for the frames
to leave out. It works on files, never on open images. It is a `CatalogueCommand`
("frame_review", with a symbol of its own: a strip of three frames, the middle one played) at the
head of the group Preprocessing, since frames spoiled by cloud or guiding are best left out before
work is spent on them; its search words (`CatalogueCommand::search_words`, "blink") let the
search find it by that name while the label stays Frame Review. `MainWindow::open_entry` opens it
with `open_frame_review_window`: the one window, empty with a list of its own the first time, as
it was left afterwards. It keeps nothing as a process icon: its choices are views kept in the
settings. Review... of the File
Browser (`FileBrowserWindow::review_files`: the selected image files when two or more are, else
every image file shown, in the order of the rows) and Review... above the list of every window of
frames ask through the relay `FrameReviews` (`frame_review_link.{h,cpp}`), whose handler the main
window sets (`MainWindow::open_frame_review`, which passes the request to
`FrameReviewWindow::request`), so that no window of frames knows the review. There is one window
in the program; every request reuses it.

- **Two kinds of list.** The review shows its own list or the list of a window of frames
  (`own_list`). Its own list takes frames by Add Files... and Add Folder... (`file_dialogs`, the
  folder remembered under `frame_folders/frame_review`), by files and folders dropped on the
  window, and by the File Browser's Review...; `add_frames` finds the image files of folders and
  their subfolders with `preprocessing::image_files`, as the windows of frames do, on a thread of
  its own (`listing`), and appends those not in the review already (by path, also the path a
  moved file came from): the frames there keep their marks, numbers and places, the cache its
  copies (`FrameCache::add_files`), and a sorted list sorts the new rows in. Remove Selected and
  Clear take frames out of the review only (`remove_frames`: the cache drops their entries with
  `FrameCache::remove`, runs that were under way are made again, headers not read yet are read
  again, measuring goes on); a file on the disk is never touched. The rule between the kinds,
  which the line above the list says (`source_line`): Review... of a window shows that window's
  list, after the question Replace or Keep Own List in the message line where the own list holds
  rejected frames; frames added by hand to the review of a window's list ask Add or Cancel, and
  added, the review has a list of its own and no longer acts on the window's, which keeps what
  Leave Out did there with its Undo Review; Remove Selected keeps the review on the window's
  list; Clear leaves an empty own list. Marks are kept by path for the session, so frames taken
  out and added again come back with them. One question is asked at a time; while it waits,
  frames are neither added nor taken out.

- **What is read.** `frame_review_frames.{h,cpp}` holds what needs no widgets. A frame is shown
  from a reduced copy (`read_reduced`): blocks of step x step pixels, each the mean of its finite
  samples (area means, so that a thin trail or faint cloud stays as visible as on the screen),
  step the least whole number that brings the longest side within 2048 pixels. Files whose rows
  lie in the file as they are (`ImageRowReader::direct`) are read a band of step rows at a time,
  others decoded whole first. A colour mosaic (one channel and a pattern by `read_cfa_pattern`)
  has an even step, so that blocks hold whole cells: grey is the mean of the block, quick colour
  the means of its red, green and blue sites (a superpixel debayer followed by the same means).
  Only the channels a display shows are kept. The full frame (`read_full`) is read only where the
  view shows more than the copy holds; a mosaic in colour is debayered bilinearly for it.
- **The cache.** `frame_review_cache.{h,cpp}` (`FrameCache`) keeps copies and full frames and
  reads them on a pool of its own (half the cores, two to four threads, never destroyed), never on
  the thread of the window. `show` orders what is wanted: the frame shown, eight ahead in the
  direction of travel (wrapping as playing does), the reference, one behind; full frames for the
  frame shown and two ahead while the view needs them. Reads of frames no longer wanted stop
  between bands. The budget is half the render cache budget of Edit › Settings, at least 256 MB
  (`set_memory_budget`, followed when the setting changes). Reading ahead drops copies not wanted
  any more, then copies wanted farther ahead, and stops where a copy would still not fit; over
  the budget, full frames other than the one shown go first, then copies not wanted (least
  recently used first), then wanted ones farthest first. The frame shown and the reference are
  never dropped, and the frame shown is always read. Each copy remembers the size and time of
  change of its file; showing a frame looks at the file again on a thread of its own (`check`),
  and a changed file is forgotten and read anew, also one that had failed. A file moved by the
  review is renamed in the cache and keeps its copy.
- **The window.** A row of First, Previous, Play, Next, Last, the rate (0.5 to 30 frames a second),
  Fit and Actual Pixels, the stretch, Link Channels, Mosaics and Set as Reference; the list
  (`review::FrameModel`: keep box, number, name, local time, exposure, filter, FWHM,
  eccentricity, stars, background, noise and the weight relative to the best frame) beside the
  picture (`FrameReviewView` in `frame_review_view.{h,cpp}`, drawn by `render_display` from the
  copy or the full frame with one scale and centre in pixels of the frame, kept from frame to
  frame and clamped to its size; Fit fits each frame); two lines below the picture say which
  frame is shown and how (`SteadyText`); the plot (`FrameReviewPlot`) of one number over the rows
  marks rejected frames and the frame shown, jumps on a click and rejects above or below a value
  from its menu. The header's facts are read on a thread of their own. Sorting is by a click on
  a column title (frames without the value last); travel follows the list. Keys: Left and Up,
  Right and Down, Home, End, Space, X, C held, F and 1; the wheel over the list goes one frame a
  notch, over the picture it zooms by whole ratios (`next_whole_ratio`). Next and Previous stop at
  the ends. Play is a timer at the rate whose beat (`play_tick`) shows the next frame that can be
  read; a frame not read yet holds the play (the second line says for which), one that failed is
  passed over. The window never waits for a read: until a frame is read the picture before it
  stays and says so.
- **The stretch.** `review_transfers` gives the transfers `choose_display_stretch` decides for a
  new image, from the statistics of the copy. One for all, the default, takes those of the
  reference frame (the first, or the one Set as Reference chose) for every frame with the same
  channels, so that a change of sky brightness or transparency shows as such; Each frame takes
  each frame's own. Link Channels (on by default) stretches colour channels together, so that a
  colour cast shows. Mosaics are grey by default: nothing is interpolated, and the quick colour
  is a choice. The choices are kept under `frame_review/` in the settings.
- **Numbers.** Measure runs `measure_frame` on several frames at once (a quarter of the cores'
  count, from 1 to 6, together on half the cores, within the memory budget by
  `measuring_memory`), the rows in view of the list first, then on from the frame shown:
  `measure_stars`, `summarise_star_field` and `frame_star_weight` as the Frames page of Star
  Measurement uses them, but with `StarDetectionOptions::sample_stars` at
  `review_sample_stars` (500): where more stars are found, a sample spread over the frame and
  over the ranks of brightness is fitted, with the brightest stars and their neighbours for
  the weight (`MeasuredStar::extra`: they take no part in the medians, which would lean towards
  the bright stars' widths and shapes; the brightest are fitted until 40 of them are likely
  used, so that crowded ones, spots as sharp as a pixel and poor fits, judged by the sample's
  stars that the summary would judge them by (neither crowded nor at the edge), do not end the
  search); the count of stars is still every star
  found (`StarMeasurement::candidates`). Finding the stars costs most of the time, so several
  frames at once gain more than the sample; the tests "a sample of the stars keeps the medians
  ..." and "a sample keeps the medians where the stars' width and shape depend on their
  brightness ..." (`[star_field]`) bound the sample's FWHM and weight within 2 % of every
  star's and its eccentricity within 0.02. A mosaic
  is measured on cells of 2 x 2 pixels, its widths given in pixels of the frame. Stop Measuring
  stops between and inside frames (`ExecutionContext::cancel`); Measure goes on with the frames
  not measured. A frame whose header has not told its size is measured alone (whatever the
  budget becomes while it runs), and a measurement
  holds its share of the budget until it has ended, also after a stop or with the window
  closed (`review::MeasuringLoad`, one in the program), so that a run started again waits for
  it. Numbers are kept by path, size and time of change in
  `frame_review_numbers.json` of the program's cache folder (`numbers_version`; a file of another
  version is written over; a record not whole or of the wrong kinds is left out), with the
  time, by the clock as it is, when they were measured, and the order of their last use (the
  clock's time, or one more than the last use where the clock has not moved on), at most
  `most_numbers_kept` files, those used last (found or measured), written a few seconds after
  measuring and when the window closes. Writing holds a lock file beside it (`QLockFile`, taken
  over when stale; where another run holds it longer, the lock cannot be made, the file is there
  but cannot be read, or it cannot be written, nothing is written, the numbers wait for the next
  save and the log says why) while it merges what other runs wrote meanwhile, path by path the
  newer by the time measured (`review::NumbersStore`); Measure Anew forgets those of the review,
  also on disk, with a mark of its time that the file keeps for 30 days, also beside numbers
  measured after it and when those leave the file, so that numbers measured before it do not
  come back from another run (where its save fails, the log says that they may).
  What arrives (numbers, headers) is gathered for a quarter of a second, then the rules, the
  list and the plots are brought up to date once.
- **Header figures.** `read_facts` takes from the header the PSF signal that calibration and
  debayering write (`read_psf_signal`) with the noise (NOISEnn), from which `psf_figures` gives
  the PSF signal weight and SNR of Integration (`psf_signal_weight`, `psf_snr`, the mean over
  the channels; the noise measured stands in for a frame of one channel without NOISE00); the
  airmass (AIRMASS, else from CENTALT or OBJCTALT by Pickering's formula) and the focuser's
  temperature (FOCTEMP, else FOCUSTEM). A frame without them has none: the PSF signal is not
  measured for the review.
- **Rules.** `frame_review_rules.{h,cpp}` holds what needs no widgets: the measures, robust
  statistics (median, 1.4826 x the median absolute deviation), the frames grouped by filter or
  all as one, and `apply_rules`. A rule is a measure, above or below, and a limit: a value, a
  factor of the median, k sigmas from the median, or the worst n % (the limit is the value of the
  last frame kept). A rule that is off has its limit but rejects nothing; frames without a value
  are never rejected. The outcome gives per frame the bits of the rules that reject it, per rule
  its count and the frames it alone rejects, and the limit per group. `HandMark` (none, kept,
  rejected) is kept by path for the session; `combined_rejection` rejects a frame rejected by
  hand, or one a rule rejects unless it is kept by hand. X and the box mark by hand: rejected, or
  kept where a rule rejects the frame. Rules are kept as text (`rule_key`) under
  `frame_review/rules`. The panel (`frame_review_rules_panel.{h,cpp}`) lists them with their
  counts and edits the chosen one at once; a change of kind keeps the limit where it was
  (`amount_at`).
- **Plots.** `FrameReviewPlot` (`frame_review_plot.{h,cpp}`) draws up to three strips over one
  x axis: the list's order, or the time with pauses of more than two hours drawn as a narrow gap
  with the date. Each strip has the median and a band of ± k sigma per group (k of the strip's
  first sigma rule, else 2), the limits of its rules as dashed lines (the chosen rule's solid),
  which a drag moves (`limit_dragged`, turned into the rule's amount by `amount_at`), the points
  in the colour of their mark, the frame shown, and a histogram at the side on the strip's
  scale. A click shows a frame, the pointer reads it and its value, the menu adds a rule or
  rejects by hand at a value. The window's frames sit above a vertical splitter, the numbers
  below (the plot choices over the rules beside the plots), so the picture keeps the most room
  and the window fits a screen of 1366 x 768.
- **Marks.** Rejected is a mark of the review, by hand or by the rules. Leave Out in ...
  hands the rejected paths to the `FrameReviewButtons` of the list it was opened from: lists
  with a box per frame (Star Alignment, Local Normalisation, Integration, Drizzle Integration)
  untick them, the others (Preprocessing, Calibration, Cosmetic Correction, Debayer) remove them,
  as one action; Undo Review, shown beside Review... while it can, gives the list back as it was
  before (ticks, or the frames removed in their places), as long as the list has not changed
  since (the hooks compare a state string of paths and ticks). The hooks of the usual lists are
  the templates `review_hooks::ticking` and `removing`; Preprocessing (its lights only) and
  Calibration have their own. Without a list (the File Browser) Add Kept adds the kept frames to
  a window chosen among `FileTargets`, by where their files are now. Leave Out, Add Kept and
  Move Rejected Files apply what was gathered first (`flush`), and the answer Move moves the
  files rejected at the answer into the subfolder named then, or asks again where either changed
  since the question. The plots' menu rejects by hand every frame beyond its value, also those
  a rule rejects, so that they stay rejected when the rule goes.
- **Moving.** Move Rejected Files... asks in the message line (Move, Cancel) with the count, the
  subfolder and its folder, then `move_into_subfolder` runs on a thread of its own: it refuses a
  name that is no folder name (`subfolder_problem`), refuses everything when a subfolder cannot
  be made or a file stands where it would be, makes the subfolders, and moves each file with
  `QFile::rename`, which never writes over a file; a file whose name the subfolder holds, or that
  is gone, stays and is named. Move Back (`move_back`) moves the files moved while the window is
  open back unless their old place was taken since, then removes the subfolders it made if they
  are empty. Nothing is ever deleted. A move runs on past its window closed
  (`review::MovesRunning`, one in the program): a window opened anew keeps its file actions off
  until it has ended. A frame moved is read and measured at its new place again where its
  header read or measurement failed or was dropped for the old path.

<!-- MOVED FROM docs/architecture.md 14158-14171 -->

- **Sources.** The airmass from the altitude: G. G. Pickering, "The Southern Limits of the
  Ancient Star Catalogues", DIO 12 (2002), 3-27. Read for comparison, at their versions of
  2026-12: Siril's documentation of sequences, the plot and the list of images (Team free-astro,
  GPL-3.0-or-later, https://siril.readthedocs.io/en/stable/Sequences.html,
  https://siril.readthedocs.io/en/stable/Plot.html,
  https://free-astro.org/siril_doc-en/co/Images_list.html) and Seti Astro Suite Pro (Franklin
  Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro,
  `src/setiastro/saspro/docs/blink.html` and `src/setiastro/saspro/blink_comparator_pro.py`).
  No code was taken. For the image list and its entry among the processes, at their versions
  of 2026-12: Siril's documentation of conversion (Team free-astro, GPL-3.0-or-later, 1.4.4,
  https://siril.readthedocs.io/en/stable/preprocessing/conversion.html) and Seti Astro Suite Pro
  (Franklin Marek, GPL-3.0, commit f7ae9f4 of 2026-12-09,
  `src/setiastro/saspro/blink_comparator_pro.py`, `src/setiastro/saspro/gui/main_window.py`,
  `src/setiastro/saspro/stacking_suite.py`).

## Method

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

## See also
