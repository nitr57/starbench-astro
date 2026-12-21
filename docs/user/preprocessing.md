<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preprocessing

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM docs/architecture.md 13753-13827 -->

File › Preprocessing opens one floating window of the workspace (`pipeline_window.{h,cpp}`, its
pages in `pipeline_pages.cpp`) that turns frame files into masters, calibrated and registered
lights, stacks, colour images and solved results in an output folder. It holds an arrangement of
the engine (section "The plan of preprocessing"); the engine makes its plan, checks it and runs it,
so that the window, the command line, Python and MCP do the same. It is in the File menu, not in
the Process menu: it works on files, not on the active image. Chosen again, it brings the open
window to the front; there is only one.

- **Rail and pages.** At the left a list of pages under FRAMES (Frames, Masters, Calibration),
  PROCESSES (the nine processes after calibration, each with its switch for all) and RUN (Check,
  Run). Each row says its state ("20 frames", "off", "2 own", "4 stacks", "running 3 of 16") and
  carries the warning symbol, with the findings in its tooltip, where the check has something to say
  about its page.
- **Frames.** Add Files..., Add Folder... (with subfolders, the engine's `frame_files`, whose
  reasons stand in the message line) and Browse... (the File Browser with the window as its target)
  add frames; files and folders dropped on the window are added too, on a kind's row as that kind.
  Headers are read on the pool, 32 files per task, with the engine's `read_frame`; the tree shows
  the kinds, the engine's groups (`group_title`) and the files. Its menu sets a kind, a finished
  master or one to combine, or removes files; a double-click names the target of a group of lights;
  a file's tooltip says where its kind and values come from (`recognised_lines`). Keep Apart By and
  Exposures together within (a share, seconds or any, chosen or typed: `tolerance_from_text`) set
  the engine's grouping options. Fine tuning, folded, holds the switches of `RecognitionOptions`; a
  change reads the headers again. Review... runs Frame Review on the lights (`frame_review_link.h`),
  whose rejected lights are removed.
- **Masters and Calibration.** The tables show the engine's assignment (`assign_masters`): what is
  subtracted from each group of flats, and the dark, flat and bias of each group of lights with how
  it fits; a double-click offers Automatic, the masters of `offered_masters` (with the reasons one
  does not fit) and None, kept as a choice of the arrangement. Below the table of Calibration, the
  calibration path of the chosen group in words.
- **Processes and own settings.** Each process page shows the summary of its declaration, the table
  of the groups, targets or stacks it works on (with a switch for each where it can be off for one),
  Settings For (all, or one of them) and the form generated from the engine's declaration
  (`process_declaration`), so that no setting is declared twice (`scoped_parameter_form.{h,cpp}`). A
  value that differs from the wider settings is an own setting of the scope, marked before its label
  by a filled diamond in the text colour, whose menu sets it as for all; All as for All takes every
  own setting of the scope away. Keep as Icon keeps the settings shown as an icon of the process's
  command, and such an icon dropped on the window sets them.
- **Presets.** Quick, Balanced and Thorough set the values for all and the switches
  (`apply_preset`), never own settings, and lock nothing; once values differ the chooser says
  "Balanced, changed" with the differences (`preset_differences`) in its tooltip.
- **Check.** The room the run needs and the room free on that drive; the findings of `make_plan`
  and, when Check opens or a run starts, `system_findings` (which tries the output folder and, with
  Existing results Skip, reads the record of an earlier run), under Problems, Warnings and Notes
  with their places; a double-click or Enter goes to the place. The first problem stands above the
  command row and opens Check when clicked; Run is enabled only for a runnable plan.
- **Run.** `run_plan` runs on one task of the pool with the device of the Device menu and, for Plate
  Solve, the catalogue the Plate Solve window uses. Its observer's calls go into a feed that a timer
  of the window reads ten times a second, so that the run never waits on the window and the window
  never on the run. The Run page has what to do with existing results, intermediate files and the
  format, the steps under their processes with frames, state and time, and the report of the chosen
  step; a step taken from an earlier run says so with that run's time (`StepReport::earlier`).
  Resume is enabled when the record of the last run into the output folder (`plan_reuse`,
  `logs/report.json`) says it was cancelled or did not end: it sets Existing results to Skip and
  runs, so that the record decides which steps are taken. Star Alignment offers the reference that
  run chose, mapped back to its light. Copy Report, Show Output Folder and Open Results. Cancel
  stops the run after the step that runs; closing the window while it runs asks whether to cancel.
- **Words.** The engine's texts are English; the window says them in the user's language: the
  findings by their forms (`plan_message_forms`), the titles, notes and reports of the steps by the
  forms the engine writes them with (`pipeline_texts.{h,cpp}`), the declarations through
  `translated_command_declaration`. A text the window does not know stays as the engine wrote it.
- **Arrangement.** Load... and Save... read and write the engine's JSON of version 2; one of version
  1, which the earlier window wrote, is refused with the engine's reason, translated. Loading the
  `logs/arrangement.json` of a run's output folder opens that run (`resumed_arrangement`): its
  arrangement, its folder and Existing results Skip. The arrangement is kept in the settings
  (`preprocessing/arrangement_v2`) as it changes and comes back when the window opens again; the
  earlier window's (`preprocessing/arrangement`) is removed.
- **Tests.** `app/tests/pipeline_window_test.cpp` drives the window on small synthetic frames: the
  rail and every page, own settings shown, changed and taken back, presets and their differences,
  findings at their places and the jump to them, a run to a stack with its progress and report, a
  cancelled run and the question on closing, the arrangement saved, loaded and kept, version 1
  refused, process icons, German, a narrow and a wide window and the keyboard, a cancelled run
  resumed and its steps taken, a run's folder opened with its reference, the recognition switches,
  the exposures typed, the own mark's colour and the reasons of the listing. `starbench_app_tour
  --preprocessing <directory>` shows the window with about 1400 synthetic frames at 1366 × 768 and
  1920 × 1080.

## Preprocessing window

<!-- MOVED FROM README.md 935-945 -->

File › Preprocessing... goes the whole way from raw frames to stacks, colour images and solved
results in one window, with the same engine as `starbench-cli preprocess`. Its pages, listed at
its left, are the frames (added, dropped or browsed, sorted into kinds and groups), the masters and
their use for each group of lights, each process with its switch, Check and Run. Each process has
its settings for all and, where one group, target or stack needs them, own settings for that one;
the presets Quick, Balanced and Thorough set the values for all and lock nothing. Check lists what
keeps the run from starting and what may surprise, each finding leading to its place; Run shows
each step with its state, time and report. Load... and Save... read and write the arrangement
([details](../procedures/preprocess.md)); an arrangement of the earlier window is refused.
Check and Run inspect earlier runs in the background. Changing the output folder with Check
open refreshes its findings. Once preparation starts, the output folder stays fixed for the run.

## Open images as files

<!-- MOVED FROM README.md 947-968 segment 5 -->

A master of Calibration, the reference file of Local Normalisation and the reference of Star
Alignment can be an open image instead of a file: Choose... lists the open images (Star Alignment
has Reference: Open image and a box of them). The run takes the image as it is when it starts,
with its layers composed and its header, writes it to a temporary file that it removes when it
ends, and names the image in its report and in the header of its results.

## Open images as inputs of the frame windows

<!-- MOVED FROM docs/architecture.md 14241-14301 -->

Where a frame window asks for exactly one image file, an open image can be chosen in its place
(`open_image_input.{h,cpp}`): the four masters of Calibration (bias, dark, flat, flat-dark), the
reference file of Local Normalisation and the reference of Star Alignment. The lists of lights and
frames stay files, and so do the defect map and list, the master dark of Cosmetic Correction and the
reference of Integration, a frame of its list. `MainWindow` hands each of these windows the open
sessions (`OpenSessions`, sorted by name) and tells them when the open images change
(`notify_open_images_changed`, also for renames and history steps).

Calibration and Local Normalisation give the file's Choose... a menu: Choose... for a file, then a
section Open images with each image by name (ticked when chosen; "No image is open" when there is
none) and Clear. The image chosen stands in the field, read-only, as "M31 (open image)", with a
tooltip saying that it is taken as it is when the run starts; an `OpenImageChoice` follows the
session (`QPointer`), its renames too, and when the image is closed the field says "M31 (not open)"
and the problem line refuses the run until it is open again or another input is chosen. What
Calibration reads of a master's header before a run (the facts below the field, the check of the
lights) it reads of the document (`open_image_frame`): its size and header keywords, as a file of
32-bit floats. The pattern of a colour filter array is in those keywords: where the file records
it otherwise, in the ColorFilterArray element of an XISF file or as BAYERPAT of a FITS file stored
bottom up, opening the file sets BAYERPAT to the pattern of the pixels as loaded, without XBAYROFF
and YBAYROFF (`name_cfa_pattern_as_loaded`), so that the file written for a run, the steps that
move pixels and a file saved of the image keep it, and the masters' facts, the flat's
normalisation and the greens Star Alignment aligns onto are those of the file. An element whose
pattern is no Bayer pattern known overrides a BAYERPAT of the header in the file, and opening
sets BAYERPAT to the element's pattern: the image, as its file, has no pattern known. Star Alignment has a third option of Reference, Open image, with the parameter
Reference image (`TextParameter::names_image`) used only then, the box of open images that the
processes which read another image have; no frame of the list is marked, every frame is aligned
onto the image's grid and written (none is "reference" in the result column), and the summary and
the console name the reference "M31 (open image)". The MCP tool `register_frames` keeps its
`reference` path and refuses `reference_image`; the other MCP tools, the command line and Python
take files as before. A registration record written onto an open image names no file of it, as
that file goes when the run ends (`RegistrationOutput::reference_image`): its reference has the
path `null`, the image's name (`open_image`) and its header keywords as the run took them, with
the astrometric solution (`header`, docs/formats/registration-record.md). A drizzle integration of
such a record takes that header for its result and says so in a warning that names the image.

When a run starts, on the interface's thread, `IntermediateFiles::add` takes each chosen image as
it is then, the document's render (every layer composed, no preview) and its header keywords; a
step running on it refuses the run (`open_image_problem`). The run's worker writes the images
first (`IntermediateFiles::write`, with the run's cancellation between files) as FITS files of
32-bit floats into a folder "starbench-open-image-XXXXXX" of the system's temporary directory, as
the exchange folders of the external tools lie there, and hands their paths to the engine, which
is unchanged. Each file is named after the image, without an extension (the engine reads the
format from the content), so that the HISTORY of a calibrated light names the master by the
image's name. An `IntermediateFiles::Removal` in the worker removes the folder when the work ends,
after success, failure and cancellation alike, before the window hears of it; a folder left by a
program that ended without that is left to the system's clean-up of its temporary directory. The
window then replaces each file's path in the failure, the warnings and the report by the image's
name (`IntermediateFiles::named`); Local Normalisation's reference reads "the open image M31".

A process icon keeps an open image by its name: Calibration's icon has the fields
`master_bias_image`, `master_dark_image`, `master_flat_image` and `master_flat_dark_image`, Local
Normalisation's `reference_image` (`IconField::image`; empty while a file is chosen), and Star
Alignment's options hold `reference_image`. Opening the icon looks the name up among the open
images; one that is not open stays named "(not open)" and is listed as missing. The settings keep
files only: a reference file of Local Normalisation is stored empty while an open image is chosen,
and Star Alignment's stored options leave out `reference_image`.
`app/tests/open_image_inputs_test.cpp` drives the three windows with small synthetic images: the image taken as it is when the run
starts and not as it changes after, the run refused while a step runs on it and after it is
closed, the HISTORY and console naming it, the folder removed after success, failure and
cancellation, the icons kept and opened again with the image open and closed, a rename followed,
and the German texts.
