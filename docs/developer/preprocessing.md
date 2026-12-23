<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preprocessing

How the engine turns frame files into stacks: the run that plans and carries out every step, the record that
lets a later run go on, and the commands that work on lists of frames. What each command computes is on its
page under [Procedures](../procedures/README.md); how a run is used is on
[Preprocessing](../procedures/preprocess.md).

## Files

The run, in `engine/src/preprocessing` with a header of the same name in `engine/include/starbench`:

| File | What it holds |
|---|---|
| `starbench/preprocessing_frames.h` | What a file is; groups, targets and stacks |
| `starbench/preprocessing_masters.h` | Which master each group gets, and how it fits |
| `starbench/preprocessing_settings.h` | The settings of the processes, own settings of a scope, presets |
| `starbench/preprocessing_arrangement.h` | What the user put together, and its file |
| `starbench/preprocessing_plan.h` | The steps, and the findings of the checks |
| `starbench/preprocessing_run.h` | Carrying out a plan |
| `starbench/preprocessing_journal.h` | The record of the runs into an output folder |
| `starbench/preprocessing_report.h` | Findings and reports as text and as JSON |
| `starbench/frame_review_rules.h` | The rules that leave lights out |

The commands, in `engine/src/frames`:

| Command | Function | Header |
|---|---|---|
| Masters | `combine_frames` | `starbench/frame_combination.h` |
| Calibration | `calibrate_frames` | `starbench/calibration.h` |
| Cosmetic Correction | `cosmetic_correct_frames` | `starbench/cosmetic_correction.h` |
| Debayer | `debayer_frames` | `starbench/debayer.h` |
| Star Alignment | `register_frames`, `align_image` | `starbench/registration.h` |
| Local Normalisation | `compute_local_normalisation` | `starbench/local_normalisation.h` |
| Integration | `integrate_frames` | `starbench/integration.h` |
| Drizzle Integration | `drizzle_frames` | `starbench/drizzle.h` |

Three commands work on one image:

| Command of `starbench-cli` | Function | Header |
|---|---|---|
| `superbias` | `make_superbias`, a model of a master bias without its noise; `write_superbias` from file to file | `starbench/superbias.h` |
| `defect-map` | `make_defect_map`, the defective pixels of a master dark | `starbench/defects.h` |
| `stars` | `measure_stars`, which finds and measures the stars of an image; its code is in `engine/src/stars` | `starbench/star_measurement.h` |

These three read their options in `cli/main.cpp`. The settings of the commands of the first table
are declared like those of a process, in `starbench/frame_commands.h`: see
[Commands on frame files](process-declarations.md#commands-on-frame-files).

## From frames to a run

All of this is in the namespace `starbench::preprocessing` and without Qt. Each stage takes the result of
the one before:

1. `read_frame` reads a header, and `recognise` says what the frame is.
2. `group_frames`, `find_targets` and `find_stacks` say which frames belong together.
3. `assign_masters_by_group` gives each group its masters.
4. `make_plan` makes the steps and checks them. `system_findings` adds the checks that need the file system.
5. `plan_reuse` compares the plan with the record of earlier runs.
6. `run_plan` carries the steps out one after the other and writes the record.

The rules a user sees, with the header keywords, stand on
[Preprocessing](../procedures/preprocess.md#how-frames-are-recognised).

### Recognition and groups

- A recognised value carries its source (`Recognised`, `ValueSource`): the user, a header keyword, an XISF
  property, a folder name or the file name. `RecognitionOptions` switches off the sources after the header.
- Where the header and the path differ, `FrameFacts::path_conflicts` lists both.
- The key of a group joins the values that make the group, as text. A choice the user made for a group
  therefore lasts as long as those values do. A keyword of `GroupingOptions::keep_apart` adds
  `|KEYWORD=value`.
- Lights with a Bayer pattern, lights without colour filters and lights of an unknown pattern
  (`FrameFacts::unknown_cfa_pattern`) would not fit into one stack. Where they would otherwise form one
  group, `colour_filters_of` tells them apart and the key gets `|CFA=`. Stacks are split in the same way.
- The remarks about a master are data (`Remark`: a kind and its values), so that each surface can say them in
  its own words. `DarkMatch` says whether a dark agrees with its lights in exposure, temperature and gain.

### Settings and arrangement

- `ProcessSettings` holds for each process a switch, the values for all, and own settings of a scope: a kind
  of frames, a group, a target or a stack (`scope_kinds_of`). `effective` lays the own settings over the
  values for all, the wider scope first.
- `apply_preset` sets the values for all and the switches, never own settings. `preset_differences` says what
  differs from a preset.
- An `Arrangement` holds the frames, the user's choices and the settings. `arrangement_json` and
  `parse_arrangement` write and read its file, a JSON of version 2 that holds only what differs from the
  preset. The comment at the top of `starbench/preprocessing_arrangement.h` gives the format. An arrangement
  of version 1 is refused.

### The plan

`make_plan` is a pure function of the arrangement and the facts of its frames. Every program that runs an
arrangement therefore gets the same steps.

A `Step` names its files (`Step::inputs`, `Step::outputs`), the steps whose results it reads (`Step::needs`),
the files that nothing reads after it (`Step::remove_after`) and the options of its engine function. The
comment at the top of `starbench/preprocessing_plan.h` lists the steps in their order:

| Kind (`StepKind`) | Works on | Writes to |
|---|---|---|
| `master` | A group of raw frames | `masters/` |
| `calibration`, `line_pattern` | A group of lights | `calibrated/<group>/` |
| `debayer` | A group of lights | `debayered/<group>/` |
| `reference` | A target | Nothing |
| `registration` | A group of a target | `registered/<target>/<group>/`, and the target's `registration.json` |
| `measures` | A stack | Nothing |
| `local_normalisation` | A stack | `normalised/<target>/<stack>/` |
| `integration` | A stack | `stacks/` |
| `drizzle` | A stack | `drizzled/` |
| `colour` | A target | `colour/` |
| `plate_solve` | A result | Into that result |

- **The calibration corrects defects inside its run** (`CalibrationOptions::cosmetic_correction`). Removing
  the line pattern is a step of its own after it.
- **One transformation holds for the three colours.** Registration and integration work on colour images also
  where Debayer's output is Channels; the channels of the stack are written afterwards.
- **The checks** give a `Finding`: a severity, a place and a message form with its values
  (`plan_message_forms`). A plan with a problem does not run (`Plan::runnable`).

### What a step reads of an earlier one

| Step | Reads |
|---|---|
| Calibration | The masters, and for the fit of the dark how it matches (`DarkMatch`) |
| Reference and registration | The calibrated or debayered lights that were written |
| Measures | What the registration measured of each light; the weight only if a rule asks for it |
| Local normalisation | The registered lights that Frame Review kept, less those left out by hand |
| Integration | The same lights, and the data of the local normalisation |
| Drizzle | The calibrated mosaics or the debayered lights, the target's registration record, and the lights the integration took |
| Colour | The stacks; of several stacks of a filter the one with the most exposure |

A calibration or registration in which some lights failed counts as succeeded for the others. A step runs if
the steps in `Step::needs` succeeded. A group that fails to register does not stop the other groups of its
target.

## Carrying out a plan

Files: `starbench/preprocessing_run.h`, `engine/src/preprocessing/preprocessing_run.cpp`.

`run_plan` runs the steps on the calling thread, each with the threads, the memory budget and the device of
the context. A `RunObserver` hears of each step's start, progress and end; every call comes from that
thread.

- **Files.** Results are written under a temporary name and renamed when complete. The temporary files of the
  engine go into a folder of the run's own, `.starbench-temporary-` and a random number, in the output
  folder.
- **Removal.** After each step the files of its `Step::remove_after` go. The run removes nothing in the
  output folder but files of the plan and its own temporary files. Before it removes an intermediate file, it
  checks that the file is still the one it published.
- **Cancellation.** The running step stops as soon as the engine can. Then two kinds of files are removed,
  each only if it is still the file the run published:
  - the outputs and the record of the cancelled step, except at a path where a file stood when the step
    began. So a frame that an earlier run finished stays, and under Replace a new file that has replaced an
    old one stays too;
  - the intermediate files that the run has written or taken over (`Step::remove_after` of every step).

  The other results of the finished steps and the logs stay.
- **Time.** `RunReport::seconds` is the time of this run alone.
- **Logs** go to `logs/`: `report.txt`, `report.json`, `run.log`, `arrangement.json` and the record,
  `journal.json`. If the final record cannot be written, `RunReport::record_error` says so.

### The review before integrating

Frame Review's setting `review` lets a run stop after the measures of a stack, so that lights can be left out
by hand. What happens is decided by `RunStop`:

- The command line, Python and the MCP tools pass `RunStop::never`.
- The Preprocessing window passes `RunStop::continue_review`. The engine then goes on only with stacks
  whose lights were there for a review, and stops for the others.

The local normalisation, integration and drizzle of a stack to review wait (`StepState::waiting`), and so
does every step that needs one of them. A stack waits only if one of these steps is to be made rather than
taken. The run ends with the keys of the stacks in `RunReport::waiting`, frees the lock and keeps the
intermediate files that the waiting steps read.

The lights left out by hand are part of the arrangement (`Arrangement::left_out`). They reach the local
normalisation and the integration as `Step::left_out_by_hand`, so they enter the digests of these steps and
of none before. The setting `review` itself enters no digest, since it bears on no result.

## The record of the runs

Files: `starbench/preprocessing_journal.h`, `engine/src/preprocessing/preprocessing_journal.cpp`,
`engine/src/preprocessing/preprocessing_journal_detail.h`.

`logs/journal.json` holds, in version 4: the latest run with its arrangement and state, every step with its
digests, execution, state and results, and who last wrote each output file.

### Digests

`step_digests` gives each step a digest of:

- the version of the program and the key of the step;
- the settings that bear on it, for a plate solving with the identity of the star catalogue;
- its raw files and given masters by path, size and time of change; with `RunSettings::compare_content` also
  by a digest of their content, which is kept while the program runs and the file is unchanged;
- the digests of the steps whose results it reads (`plan_sources`).

`plan_sources` gives the graph for the digests, the review and the reuse. It includes every stack that could
stand for a colour channel, and the earlier registrations whose parts a target's record holds.

Two files of the same size and time of change count as the same unless the content is compared.

### What a later run takes

`plan_reuse` decides under Skip, for each step (`StepReuse`):

| Value | The step is |
|---|---|
| `make` | Made whole |
| `take` | Taken, with its files |
| `take_without_files` | Taken; its intermediate files are gone and nothing that runs reads them |
| `complete` | Completed: the lights that are there are taken, the others made. Calibration, debayering and line pattern only |

- **A step is taken** if its digest, its files and the executions of its sources are unchanged. A step that
  reads from one that is made again is made again as well: nothing proves that the second result equals the
  first.
- **The record is checked against itself.** The reference, the registered lights, the measures, the kept and
  excluded lights and the integrated ones must agree with the plan and with the results of the steps that
  made them. The rules of Frame Review are repeated on the recorded values. A contradiction makes the record
  untrusted.
- **Without a trusted record** Skip takes nothing (`JournalTrust`). If results of the plan are in the folder
  (`ReusePlan::unrecorded`), `run_plan` refuses the run before it reads or removes anything.
- **A listed file must belong.** Each file in the record is one the present plan makes, or one of an earlier
  plan. A record that lists another file is not trusted, and that file stays.
- **Paths are absolute** in the registration records, so moving the output folder makes the registrations
  and what follows them again.

`resumed_arrangement` returns the arrangement of the latest run with Skip set. Resuming is running that.

### How a result is recorded

A crash may come between any two writes, so the order matters:

1. The step gets a new random identifier of its execution (`JournalStep::generation`), and the record says
   that it runs.
2. A writer closes its temporary file and calls `BeforePublish` (`starbench/publication.h`). The run flushes
   the file. Under a lock it appends a line to `logs/published-<generation>.jsonl`: the destination, the size
   and time of the temporary file, the step, its digest and its execution.
3. The writer renames the file. If the append failed, there is no rename.
4. When the step's threads have ended, the run takes the lines whose destination has the recorded size and
   time (`confirm_publications`) and writes the next record.

After an interruption the complete lines of the running execution are read again. A line is written before
its rename, so a torn last line belongs to a file that was never renamed. A list of files a step meant to
write (`JournalStep::writing`) proves nothing: only a recorded publication does.

Where a run did not go on from a trusted record, `JournalFound` keeps what its start decided: the steps to
make and the files Replace found. A resumed run then decides alike.

### The lock

`run_plan` holds a lock of the operating system on `logs/run.lock` from before it reads the record until it
ends (`FolderLock`). The system frees it when the program ends in any way. `output_folder_in_use` is the
check for it.

## The surfaces of a run

The window, `cli/preprocess.cpp`, `python/src/preprocessing.cpp` and the MCP tools
`preprocessing_arrangement`, `preprocessing_check` and `preprocessing_run` (`app/src/mcp_tools.cpp`) call
`make_plan`, `system_findings` and `run_plan`. They add no rules of their own. Values pass through the
declarations, so the engine checks them and words the messages.

The window `PipelineWindow` (`app/src/pipeline_window.h`) is described on
[GUI](gui.md#the-preprocessing-window). For the run:

- It prepares the plan and runs it on the pool. An observer writes into a `RunFeed`, which a timer of the
  window reads, so neither waits for the other.
- `app/src/scoped_parameter_form.h` shows the declaration of a process for one scope at a time.
- `app/src/pipeline_texts.h` translates the engine's English: findings by their form, the free sentences of a
  run by a table of their forms. A text without a form stays as the engine wrote it.
- `app/src/preprocessing_frames.h` and `app/src/master_assignment.h` turn the engine's groups and masters
  into the types and words of the other windows of frames.

## The commands on frame files

### Files and images in memory

`FrameIO` (`starbench/frame_io.h`) is where a command gets its frames and leaves its results. It is a member
`io` of the options of the commands. By default every input is a file and every result is written.

- `FrameIO::images` maps a key to a `FrameImage`, the pixels and the header of an open image. A path that is
  such a key is read from memory; every other path is a file.
- With `FrameIO::receive` the results go to the caller, and `FrameIO::write_files` off writes none.

The program uses this for open images. `FrameNames::add` (`app/src/open_image_input.cpp`) puts the render of a
session and its header under a key when the run starts. No file is written, and the report names the image
instead of the key. `app/src/frame_workspace.h` does so for lists of frames. The Preprocessing window takes
files only.

A registration record onto an open image holds the image's name and header instead of a path
(`RegistrationOutput::reference_image`); see [Registration record](../formats/registration-record.md).

### Common rules of a batch

- **Refused before anything is read:** a result that would replace an input, and two inputs with the same
  result. `calibrate_frames` also refuses a result over one of `CalibrationOutput::protected_files`.
- **Existing results.** `ExistingResults` in calibration, `overwrite` elsewhere. Without permission to
  replace, a file is put in place by an exclusive rename or a hard link (`engine/src/io/image_io.cpp`). A
  file system that offers neither gets an error, not a check followed by a rename.
- **A frame that fails** is reported with its message, and the others go on.
- **Stop on error.** In calibration and cosmetic correction no frame after the first failure in the order of
  the list takes effect, whatever the threads. `detail::FirstFailure`
  (`engine/src/process/first_failure.h`) makes a frame wait until those before it are decided.
- **Cancellation** leaves only complete files.
- **HISTORY** entries of a result name what was applied.

### Memory budgets

`frame_memory_budget` gives the default: a quarter of the installed memory, at least 2 GiB and at most
32 GiB, and 2 GiB if the installed memory is unknown. The budget changes how many frames or rows are held
at once and never the result.

| Command | What the budget holds |
|---|---|
| Masters, Integration | A strip of rows of every frame |
| Calibration | The masters, then whole frames, each with the most it holds at one time |
| Cosmetic Correction | Whole frames, each four times its samples, eight with the line pattern; before them the series and its frames |
| Debayer | Whole frames, each twelve times its mosaic |
| Star Alignment | Whole frames: per pixel 8 bytes for each channel and 48 for the detection, with `align_channels` 8 more |
| Local Normalisation | The reference, then whole frames: per pixel 40 bytes and 4 for each channel, besides the frame |
| Drizzle Integration | The frames measured at once for their statistics, and the integration of the first result; the drizzle itself holds one or two frames |

At least one frame, or one row of each frame, is always held, also with a smaller budget.
`integration_memory`, `drizzle_memory`, `calibration_frame_memory` (`engine/src/frames/frame_memory.h`) and
`local_normalisation_frame_memory` give the figures that are not the strips.

Frames worked on at the same time share the threads; the threads left over work inside each frame. See
[Compute layer](compute-layer.md#the-worker-pool).

## Reading frames in strips

Files: `engine/src/frames/frame_set.h`, `engine/src/frames/frame_set.cpp`.

A `FrameSet` is a list of frames of equal size. `ImageRowReader` reads rows directly from files that are not
compressed ([Images](images.md#rows)). `decode_indirect_frames` decodes any other frame once into a file of
raw 32-bit samples in a new temporary folder. The folder goes when the last rows are read, or with the
`FrameSet`.

`read_strips` reads a strip of all frames and hands it to `combine`:

- **Two buffers by turns.** The next strip is read into one while the strip in the other is combined. Both
  together hold the rows of the budget.
- **Short strips first.** The first strip overlaps with nothing. It holds a sixteenth of a buffer, and each
  after it twice the rows of the one before, until a buffer is full.
- **One row in the budget** means reading and combining row by row.
- **Buffers without initialisation**, so the threads that read a slice touch its memory first.
- **Release in the background** (`BackgroundTasks`), so that freeing large buffers does not hold up the run.

A frame's location, scale and noise are measured on rows that depend on its size alone
(`integration_statistics_rows`, `integration_noise_band`). Every value of a pixel comes from the samples of
that pixel in the order of the frames. So the result is the same, bit for bit, for every budget and number of
threads. For a device see [Combining frames](gpu.md#combining-frames).

## Rejecting samples

Files: `engine/src/frames/pixel_rejection.h` for the masters, `engine/src/frames/integration_pixel.h` for
integration. The methods are on [Pixel rejection](../methods/pixel-rejection.md). What the code adds:

- **The median while winsorising** is not searched for again in each pass. Clamping keeps the order of the
  samples, so the two middle values, clamped alike, give it.
- **Averaged sigma clipping** needs a sum over a row. The terms are added in runs of 512 columns
  (`averaged_run_columns`) and the runs in their order, so threads may share a row.
- **Linear fit clipping** finds its line by descent from point to point. A spread within $10^{-12}$ of the
  largest sample ends the pixel.
- **Rejecting around rejected areas** takes a second pass. Between the passes each frame and channel has
  masks with whole bytes per row, so threads on different rows never share a byte: two bits per sample for the
  masters, one for each side switched on in integration. They come on top of the budget.
- **Generalised ESD** computes Student's t from a continued fraction. The comment at the top of
  `engine/src/frames/integration_pixel.cpp` cites the sources of linear fit clipping and of Student's t.
- **Two implementations agree.** `robust_sigma_clipping` and `robust_winsorised_sigma_clipping` of
  integration give the bits of `combine_frames` for the same normalisation, equal weights and no range
  rejection (`tests/integration_test.cpp`).

## Calibration

Files: `engine/src/frames/calibration.cpp`, `engine/src/frames/calibration_vector.h`,
`engine/src/frames/calibration_lanes.h`. The arithmetic is on [Calibration](../procedures/calibration.md).

- `CalibrationMasters` loads, prepares and checks the masters once for any number of frames.
- The arithmetic goes by rows of a channel (`detail::calibrate_row`) and counts the samples below 0 in the
  same pass. The means a flat divides by are found once, per channel and place in the 2 x 2 cell. The rows
  use [vector instructions](compute-layer.md#several-samples-side-by-side).
- A frame counts for the budget as the most it holds at one time: the frame, and the largest of what reading,
  correcting defects, the noise and the PSF signal need. The noise and the PSF signal take the threads
  divided by the frames in progress, so the last frames of a batch get more.
- The fit of an optimised dark takes 58 bytes per measured sample, or 16 where the samples are not
  measured against neighbours (`optimisation_frame_size`). Of two sets of samples the larger counts.
  Its sums run in the order of the samples, so the factor does not depend on the threads.
- There is no kernel for a device.

## Defective pixels

Files: `engine/src/frames/defects.cpp`, `engine/src/frames/defect_statistics.h`,
`starbench/defects.h`.

**One frame.** A pixel is compared with the median of its eight neighbours. Where all are valid, a network of
19 comparisons sorts them, four pixels at once with SSE2. If a middle value is a zero, the network may have
swapped its sign, and the pixel is done by insertion, as at the borders and beside defects. The spread of the
differences comes from exact selections over the bits of the samples, for the plane and for tiles of 64 x 64.
The comment in the file cites the network (D. E. Knuth, The Art of Computer Programming, vol. 3,
section 5.3.4).

**A series.** `SeriesDefectFinder` finds defects that recur:

- It sums whole multiples of a share of the noise, so the order of frames and threads does not matter.
- It holds `series_bytes_per_sample`, 10 bytes per sample, and takes at most 65535 frames. The end of the
  series holds more (`series_finishing_bytes`).
- A frame is measured first, which may be cancelled. Then its samples are added at once, in about 64 bands of
  rows with a lock each, without a point of cancellation. A frame that throws leaves the series as it was.
- A frame of another size, channels or CFA pattern than the first fails, and the others go on. The pattern
  compared is the one on the pixels as loaded (`read_cfa_pattern`).
- Calibration decides before the pass over the series which existing results it keeps. Kept lights take no
  part in the series.

## Star Alignment

Files: `engine/src/frames/registration.cpp`, `engine/src/frames/star_matching.cpp`,
`engine/src/frames/distortion.h`, `engine/src/frames/registration_record.cpp`.

- Without a given reference every frame is measured first, and `choose_reference` picks one. The measurements
  take the first 40 % of the progress.
- Each frame is measured once. The brightest 2000 stars are kept for the matching.
- The reference is written without resampling, also a colour mosaic. Only with `align_channels` a reference
  of three channels is resampled, its red and blue onto its green. The keywords of the world coordinates of a
  result are replaced by those of the reference. A resampled mosaic is no mosaic any more, so the results lose
  BAYERPAT.
- `FrameAcceptance` leaves frames out (`RegisteredFrame::Status::rejected`). A frame left out does not count
  as a failure and never stops the run.
- With `RegistrationOutput::write_images` off, no frames are written. A record must then be named,
  unless the images are returned (`return_images`) or handed over (`receive` of the option `io`).
  `write_registration_record` and `read_registration_record` (`starbench/registration_record.h`)
  write and read it.
- The correction of the distortion is computed on a grid and interpolated between its points while a frame is
  resampled; see [Distortion spline](../methods/distortion-spline.md).
- The frames worked on at once share the threads of the run (`engine/src/frames/thread_shares.h`). Before a
  frame is measured, and again before it is resampled, it takes an even share, rounded up, of the threads
  that are free. So few threads stay idle in short series and for the last frames of a run.
- With a device in the context, `DeviceResampling` resamples the frames there; see
  [Resampling frames](gpu.md#resampling-frames).
- `align_image` aligns one image in memory onto another with the same steps, on the CPU.

## Local normalisation

Files: `engine/src/frames/local_normalisation.cpp`, `engine/src/frames/normalisation_model.h`.

`compute_local_normalisation` writes a [data file](../formats/local-normalisation.md) for each frame, and
`integrate_frames` applies them. The reference is held whole with its model.

- The stars found for the star signal are kept for the brightness scale while they take less than a quarter of
  the budget.
- While integrating, the coefficients of the offset spline are made once per row, frame and channel. The taps
  of a column are shared by all frames.
- Every value of a data file depends on its frame and the reference alone.
- `save_local_normalisation` and `load_local_normalisation` write and read a data file.
- **The two files of a frame stay a pair.** The data file replaces an earlier one only after the normalised
  frame is written. If the data file cannot be put in place, the normalised frame of this run is removed
  again. If that fails too, the report names it alone.

## Drizzle Integration

Files: `engine/src/frames/drizzle.cpp`, `engine/src/frames/drizzle_geometry.h`,
`engine/src/frames/drizzle_rejection.h`, `engine/src/frames/drizzle_vector.h`.

- **Order.** The output is cut into tiles of 128 x 128. A thread fills a tile from the frames in the order of
  the record, so each output pixel gets its drops in the same order whatever the threads.
- **From frame to reference.** `FrameToReference` inverts the matrix exactly. With a distortion model it
  interpolates between exact inversions every 16 frame pixels (`FrameTransform::invert`). In a cell that an
  edge of the model's bounds crosses, every point is inverted exactly.
- **The frames of the record** are looked for under their path, a relative one also in the folder of the
  record (`find_recorded_frame`).
- **The first result.** The rejection needs an integration of the same frames.
  `detail::resample_first_pass` resamples them, and `detail::integrate_frames_with_spread` integrates them
  and returns the spread of the kept samples and their number. It takes the statistics the drizzle has
  measured already. The registered frames are not used for it.
- **Early decision.** A sample well inside its limits is judged without the spread and the curvature, which
  only widen the limits. The test keeps the plain form of the judgement and compares the masks.
- **Sums that do not overflow.** A sample counts as missing if it lies beyond $2^{100}$ as read,
  normalised, or normalised and weighted. In the weighted test a value below 1 counts as 1, and the
  Gaussian kernel also counts the area of the drop if it is above 1. That leaves the 32-bit sums,
  largest about $2^{128}$, room for the drops of many frames.
- **Memory.** The sums and the weights of the output become the result and the weight map in place. One frame
  is read while another is worked on. The frames resampled for the first result go to temporary files. With
  open images or results in memory only, they stay in memory if they fit into half the budget.

## The common area

Files: `engine/src/frames/common_area.cpp`, `starbench/common_area.h`.

The footprint of a frame is one run of columns per row of the grid, exact for the convex outline of a
registered frame. Integration takes it from the samples as it reads them. Drizzle Integration takes the
outline from the record's transformation, shrunk by a margin that depends on the kernel. `find_common_area`
counts the footprints per pixel and finds the largest rectangle row by row with a stack of rising column
heights. See [Common area](../procedures/common_area.md).

## Adding a command

1. Write the function in `engine/src/frames` with a header in `engine/include/starbench`. Take options with a
   `FrameIO`, an output with a `BeforePublish`, and an `ExecutionContext`. Return a report with one entry per
   frame.
2. Declare its settings in `starbench/frame_commands.h` and add the declaration to
   `frame_command_declarations`.
3. If a run is to carry it out, add a `ProcessId` and its scopes in `starbench/preprocessing_settings.h`, a
   `StepKind` and its steps in `make_plan`, its execution in `run_plan`, and its settings in the digests
   (`settings_text` in `preprocessing_journal.cpp`). A setting missing there would let Skip take an outdated
   result.
4. Give new message forms to `plan_message_forms` and their translation to `app/src/pipeline_texts.cpp`.
5. Add the window, the command line, the binding and the MCP tool, each from the same declaration.
6. Write its page under `docs/procedures`.

## Tests

| Test | What it covers |
|---|---|
| `tests/preprocessing_frames_test.cpp`, `tests/preprocessing_masters_test.cpp` | Recognition, groups, stacks; which master fits |
| `tests/preprocessing_settings_test.cpp` | Scopes, presets, the arrangement as a file, the rules of Frame Review |
| `tests/preprocessing_run_test.cpp` | Whole runs of a mono and a colour camera; same bits with one and four threads and on a device; Skip, Fail and Replace |
| `tests/preprocessing_journal_test.cpp` | A run cancelled in each kind of step and resumed gives the bits of an uninterrupted one; a change makes again exactly the steps that depend on it |
| `tests/cli_preprocess.cmake` | The command from raw frames to stacks, resuming, lights left out |
| `tests/frame_strips_test.cpp` | Strips, failures and cancellation while reading |
| `tests/frame_memory_test.cpp` | The memory of a frame, a calibration batch and a drizzle, counted, against the figures of the budget |
| `tests/calibration_budget_test.cpp`, `tests/calibration_arithmetic_test.cpp`, `tests/calibration_cosmetic_test.cpp` | Same bits for every budget; each vector path; correction inside the calibration |
| `tests/defect_statistics_test.cpp`, `tests/series_defects_test.cpp` | Statistics against a plain form; recurring defects |
| `tests/frame_combination_test.cpp`, `tests/integration_test.cpp`, `tests/drizzle_test.cpp` | The combinations |
| `tests/registration_test.cpp`, `tests/star_alignment_test.cpp`, `tests/local_normalisation_test.cpp`, `tests/common_area_test.cpp` | Alignment, normalisation, common area |
| `tests/frame_commands_test.cpp` | Each declared setting reaches the options of the engine |

`detail::run_seam` lets a test stop a run at a chosen point as a crash would.

## See also

- [Images](images.md)
- [Compute layer](compute-layer.md)
- [GPU](gpu.md#combining-frames)
- [GUI](gui.md)
