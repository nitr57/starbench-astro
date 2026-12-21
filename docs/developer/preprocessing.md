<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preprocessing

This page holds text moved from the former documentation and is not rewritten yet.

## Reading rows

<!-- MOVED FROM docs/architecture.md 1965-1978 -->

`ImageRowReader` (`starbench/image_io.h`) reads a range of rows of every channel of a file. For FITS
files (whose image arrays are never compressed) and XISF files whose data are attached to the file
without compression, it reads only those rows, at their offset in the file, in chunks of at most a
few MiB, and converts them with the functions `load_image` uses: a range equals the same rows of
the loaded image bit for bit, for every sample format, BSCALE/BZERO/BLANK, both FITS row orders,
big- and little-endian XISF and planar and interleaved XISF storage. Each read opens the file anew,
so one reader serves several threads; a file that became shorter fails with `ImageIoError`. For
other files (compressed or embedded XISF data, TIFF) `direct()` is false and each read decodes the
whole image.
`combine_frames` therefore decodes such frames once, before it starts, into raw 32-bit files
(`starbench-frames-<random>/frame-<n>.f32`) in the temporary directory of its options (the system's
by default), several at once as far as the budget allows, and removes them as soon as the last rows
are read, while the last strip is combined, or at the end after a failure or a cancellation. That
costs width x height x channels x 4 bytes of disk per such frame.

## Reading previews

<!-- MOVED FROM docs/architecture.md 1982-1994 -->

`ImagePreviewReader` (`starbench/image_preview.h`) reads a small picture of an image file for the
File Browser: every n-th pixel of every n-th row, n the smallest step that brings the longest side
to at most `PreviewOptions::longest_side` (384), the pixel in the middle of each n by n cell. A
one-channel image with a Bayer pattern (`read_cfa_pattern`, or a pattern not recognised) is a
mosaic: the step is even and each picture pixel is the mean of the 2 x 2 cell at the start of its
n by n cell, so that the colours of the mosaic do not stripe the picture. Rows are read through
`ImageRowReader` where it reads them directly, and for TIFF files whose strips are uncompressed in
the order they are shown through `open_tiff_rows` (`io/tiff_format.h`), which is not in the
format table so that `ImageRowReader` keeps decoding TIFF whole for `combine_frames`; anything
else (compressed XISF or TIFF) is loaded whole and sampled. `bytes_to_read()` and `memory()` say
beforehand what a read costs; `read()` stops between rows when its flag is set
(`ProcessCancelled`). Tests: `tests/image_preview_test.cpp`, and the TIFF variants of
`tests/tiff_test.cpp` for `open_tiff_rows`.

## The plan of preprocessing

<!-- MOVED FROM docs/architecture.md 2112-2175 -->

- **Journal** (`plan_reuse`, `read_journal`). Each run writes `logs/journal.json`: per step a
  digest of its settings and of what it reads (the raw files by path, size and time, with
  `compare_content` also by a digest of their content, read in parallel and kept per process
  while a file is unchanged; a plate solving also by `StarCatalogue::identity`), the files it read
  and made with size and time, the program's version, its state and its report; and the latest
  run with its identity, state and arrangement. Under Skip `plan_reuse` takes each step whose
  digest and files are unchanged and makes the others and every step that reads what they make
  again (no proof that a step made again made the same is taken); a record whose finished steps
  lack what their kind needs is damaged. Frame Review stores the header measurements used
  by its active rules, including missing values, so the journal can verify each exclusion.
  Skip takes a result only through a trusted record:
  without one (none, another version, damaged) nothing is taken, and where results of the plan
  are in the output folder (`ReusePlan::unrecorded`) the check has a problem and `run_plan`
  refuses the run before it reads or removes anything; Replace makes everything again. A step is
  recorded as running with a fresh generation before any publication. Frame writers call
  `BeforePublish` on the closed temporary file. Under a mutex the runner appends its stamp,
  destination, step key, digest and generation to `logs/published-<generation>.jsonl`.
  The worker flushes the result before taking the mutex and the log entry before rename.
  Failure prevents rename. Once workers finish, the runner confirms pending notes against the
  destination stamps before cancellation cleanup or a snapshot. A failed rename leaves the
  previous publication intact. A fresh start marks inherited running entries cancelled while
  retaining ownership. The runner synchronises output directories where supported, flushes
  the new snapshot and replaces the previous one before retiring the log. Recovery reads
  complete lines of the snapshot's active generation only, checking the destination stamp.
  A partial last line cannot have authorised publication. The last publication wins per path.
  An execution completing a per-light step adopts verified lights in its starting snapshot.
  Intentions alone authorise neither reuse nor removal.
  `detail::plan_sources` supplies the ordered graph for digests, review waits and reuse,
  including prior registrations in a combined record and all colour candidates. Only a failure
  among `Step::needs` keeps a step from running: a group that fails to register does not stop
  the target's other groups, nor a failed alternative stack the colour image. The
  complete set of producer keys and generations must match. In plan order, `plan_reuse` checks
  the reference, registered pairs, measures, review partition and integrated lights against
  the successful outputs of those generations. Stale generations cause recomputation.
  Inconsistent lists invalidate the record. The registration digest includes the output
  root because both forms of the registration record use absolute paths. A failed final
  snapshot sets `RunReport::record_error` before the log and reports are written.
  The Check and Run pages inspect the record on workers and discard replies for superseded
  requests. The space estimate and the findings share one reuse plan. The runner checks
  eligibility to continue a review under the output folder lock. The window checks cached
  header identities and prepares the plan on a worker. Cancelling
  preparation leaves the preceding record untouched. The Run page refreshes after the last
  header arrives. Execution errors take priority over the step summary in the report and log.
  Frame Review applies marks and stack measurements on acceptance. Leaving the stack restores
  the ordinary measurements and rules. The window builds
  each waiting review from the matching measures entry and its recorded source generations
  before coupling registration retries. The window keeps the raw paths from that plan.
  `JournalRun::accepted` records the measures digest and successful input positions for each
  stack continued after review. A retry delivering new lights stops again. A scheduled review
  demands registered files even when drizzle itself can read the original inputs.
  Where the run did not go on from a trusted record, what it decided at its start
  (`JournalFound`: the steps to make, the files Replace found in their way) is written before its
  first step and kept until the run is done, so that a resumed run decides as its start did.
  Every file the record lists (a step's files, `writing`, `replacing`, the files of the runs, the
  files found) is one the present plan makes or one of an earlier plan in the output folder,
  listed under a key and digest that are no present step's; one listed under a present step's key
  and digest is one that step makes. A record that lists another file is not trusted, its reason
  names the file, and the file stays. The record is of version 4; one of an older version is of
  another version. `run_plan` holds an
  exclusive lock of the system on `logs/run.lock` (`flock`, `LockFileEx`) from before it reads
  the record until it ends; `output_folder_in_use` is the check's problem. `resumed_arrangement`
  reads the arrangement of the latest run (or `logs/arrangement.json`) with Skip, to resume a
  run, also one that waits for the review (`JournalRun::waiting`, `stops_for_review`, `seconds`);
  `output_folder_path` makes an output folder absolute for every surface.

## Surfaces of the plan

<!-- MOVED FROM docs/architecture.md 2177-2190 -->

Three surfaces besides the window sit on these functions and add no logic of their own
([details](../procedures/preprocess.md)): `starbench-cli preprocess` (`cli/preprocess.cpp`), the Python
class `starbench.Arrangement` with `starbench.preprocess` (`python/src/preprocessing.cpp`) and the
MCP tools `preprocessing_arrangement`, `preprocessing_check` and `preprocessing_run`. Each reads
or builds an `Arrangement`, changes values through the processes' declarations
(`ParameterSet::set_from_text`, so a value is checked with the engine's own messages and own
settings are kept as text), plans it with `make_plan`, appends `system_findings`, and runs it with
`run_plan` only when the plan is runnable; plans and reports leave as `report_json` (with
`runnable`), `run_report_json` (with `cancelled`, `seconds`, `waiting` and the log) or
`findings_json`, and folders of frames are listed with `frame_files`. None of them stops for the
review before integrating; each changes `Arrangement::left_out` (`--leave-out`/`--take-back`,
`leave_out`/`take_back`, `left_out`/`taken_back`). The window decides the stop
(`PipelineWindow::run_stop`): it does not stop where it goes on with Skip from a run that waits,
or from one that went on after the review and did not end.

## Combining frames

<!-- MOVED FROM docs/architecture.md 2198-2219 -->

**Memory.** The frames are read in strips of rows: the budget holds `rows_per_strip = clamp(budget /
(frames x channels x width x 4), 1, height)` rows of every frame (the report's `strip_count` strips
of them cover the height). These rows are two buffers of `rows_per_strip / 2` rows each, used by
turns (`read_strips` in `frames/frame_set.h`): while the strip in one buffer is combined, the next
is read into the other on other threads. The first strip, which nothing overlaps, holds a sixteenth
of a buffer, and each after it twice the rows of the one before until a buffer is full. With
`rows_per_strip` 1 the rows are read and combined one at a time. A strip is read by up to as many
threads as the context allows, a slice of rows of a frame each, into buffers made without
initialisation, so that the threads that read a slice touch its memory first (on Linux the buffers
ask for large pages, which the system may grant); a buffer is released, and the decoded copies of
the frames removed, on another thread as soon as nothing reads them any more. A strip is combined
with one block per row of one channel, in tiles of 64 pixels gathered from all frames. The memory is
the budget (a quarter of the installed memory by default, at least 2 GiB and at most 32 GiB), the
result image, the master to subtract, and the statistics: per frame measured at once, at most 2^21
samples per channel as floats and doubles; frames are measured in parallel only as far as the budget
allows, and the threads left over work within each frame. This memory is made once for each frame
measured at once and kept for the frames its thread measures next; besides it, each worker of the
pool keeps at most 2 MiB for the rows it decodes ("Working memory of the loops"). For 100 frames of
9576 x 6388 pixels with one channel a row of all frames takes 3.8 MB, so 2 GiB hold 560 rows per
strip (12 strips, read as 26 strips of up to 280 rows); with the 245 MB result the process needs
about 2.4 GB besides a master to subtract. The fewer rows per strip, the more often each file is
visited; the result does not change.

<!-- MOVED FROM docs/architecture.md 2343-2345 -->

**Determinism.** Every value that enters a pixel comes from the samples of that pixel, in frame
order, and from statistics measured on rows that depend only on the size; so the result and the
counts are the same, bit for bit, for every budget and number of threads (tested).

## Weighting frames by their PSF signal

<!-- MOVED FROM docs/architecture.md 2752-2769 -->

**Memory.** As for `combine_frames`: strips of `clamp(budget / (frames x channels x width x 4), 1,
height)` rows within the budget (a quarter of the installed memory by default, at least 2 GiB and at
most 32 GiB), read in two buffers of half as many rows, the next strip while one is combined, plus
the result and both maps (3 x width x height x channels x 4 bytes, made without initialisation and
first touched by the threads that combine), the statistics (per frame measured at once at most 2^21
x (4 channels + 16) bytes) and the noise (per frame at most 2^22 x (4 channels + 13) bytes, as many
frames at once as the budget allows), each made once for each frame measured at once and kept for
the frames its thread measures next. The buffers of the strips are released and the decoded copies
removed while the result is evaluated. For 100 frames of 6000 x 4000 pixels with one channel a row
of all frames takes 2.4 MB, so 2 GiB hold 894 rows per strip (5 strips); with the result and the
maps (288 MB) the integration needs about 2.4 GB. For 1000 such frames a strip holds 89 rows (45
strips); for 1000 frames of 9576 x 6388 pixels 56 rows (115 strips) and 734 MB for the result and
the maps. More frames than the budget allows for one row each still work, one row at a time.

**Determinism.** As for `combine_frames`, every value that enters a pixel comes from the samples
of that pixel in frame order and from statistics on rows that depend only on the size: the result,
the maps and the counts are the same, bit for bit, for every budget and number of threads, with the
strips read one after the other or while the one before is combined (tested).

## Normalising frames locally

<!-- MOVED FROM docs/architecture.md 3292-3309 -->

**Memory and threads.** The reference is held whole (width x height x channels x 4 bytes) with
its model; frames are worked on whole, as many at once as the memory budget (`memory_budget`,
by default `default_local_normalisation_memory_budget`: a quarter of the installed memory, at
least 2 GiB and at most 32 GiB, as for calibration; the command line's `--memory`, the window
and Python's and the assistants' `memory_budget` take the same default; tested) holds besides
the reference at width x height x (40 + 4 channels) bytes each
(`local_normalisation_frame_memory`: the planes of the star detection, the outlier mask and the
normalised frame), at least one; the threads left over work within each frame. The stars found
in each frame for the star signal are kept for the brightness scale while they take less than a
quarter of the budget. The integration of the reference reads its frames a strip at a time
within the same budget. A 24-megapixel frame of one channel takes about 1.06 GB, so the default
budget works on one such frame at a time, with all threads within it.

**Determinism.** Every value of a frame's data depends only on the frame and the reference, and
every step computes each value from its inputs alone in a fixed order (the medians, the fills in
rounds, the plane fit and the rejection in the order of the samples), so neither the memory
budget nor the number of threads changes a bit of a file (tested with 1 and 7 threads and with a
budget for all frames and for one).

## Calibrating frames

<!-- MOVED FROM docs/architecture.md 3568-3629 -->

**Batches.** `calibrate_frames` loads the masters once and writes each result into the output
directory as the input's name without extension, the suffix (`_calibrated`) and `.fits` or `.xisf`
(the input's format if it is one of them, unless given), in `sample_format` (32-bit floating point
by default; `uint16` or `uint32`; other formats are a `ProcessError`). Before any frame is read it
refuses a result that would be one of the inputs (the same file, or the same absolute path) or one
of `protected_files` (the window's lights left out of the run), and two inputs with the same
result. An existing result is, by `existing`, a failure of that frame (`fail`, the default of the
engine), written again (`replace`) or kept without opening the frame (`skip`, reported as `kept`).
Which results exist is looked at once before any frame is read, for the memory, and again as work
on each frame begins, so that a frame whose result appeared by then is not opened either; without
`replace` a result that appears while its frame is calibrated is not replaced: the frame keeps it
or fails as before. Results are written to a temporary file and renamed when complete, without
`replace` in one step no other writer can come between (`renameat2` with `RENAME_NOREPLACE`,
`renamex_np` with `RENAME_EXCL` or `MoveFileExW` without replacing, else a hard link). A file
system that offers neither an exclusive rename nor hard links gets no check-then-rename: such a
write fails and says so, which `save_image` and `export_image` without `replace_existing` share.
A frame that fails (unreadable, another size, no exposure time for scaling, an existing result)
is reported with its message and the others go on, unless `stop_on_error`, which leaves the
frames not yet started; a skipped empty frame counts as neither calibrated nor failed. Frames run
in parallel: as many at once as the budget holds besides the masters and the defect map (held
whole), at most one per thread and one per frame.
A frame counts as the most it holds at one time (`frames/frame_memory.h`, from the first
light that can be read): the frame, calibrated in its own samples (with overscan the raw frame and
its cut-out), and the most of what its steps need besides, one after the other: as much again for
reading and writing a file; five bytes a pixel of one plane for defect correction; for the noise
the planes of the noise estimate of one channel (`noise_support_memory`); and for the PSF signal
what star detection holds, about 21 bytes a pixel of one plane, 25 where samples are not finite,
which is counted since a frame shows it only once calibrated (`psf_signal_memory`,
`star_candidates_memory`), with the selection of medians and the lists of the candidates. A test counts the memory each step takes and checks it against these figures, and
that a batch stays within the budget. The peak is then the budget at most, besides the program and
the memory the allocator keeps; a budget below the masters and one frame calibrates one frame at a
time and warns. Each frame works on an equal share of the threads; its noise and PSF signal take
the threads divided by the frames in progress when they start, so the last frames of a batch get
the threads of those that are done. The budget (`CalibrationOutput::memory_budget`, the command line's
`--memory` in MiB, Python's `memory_budget` in bytes) is by default a quarter of the installed
memory, at least 2 GiB and at most 32 GiB, and 2 GiB where the installed memory is unknown
(`calibration_memory_budget`, `default_calibration_memory_budget`; tested); a budget that is set
is used as it is. Preprocessing passes the budget of its Run page. A cancellation stops after the
frames in progress; the results written are complete files. Every result depends only on its frame
and the masters, so the batch size, the budget and the threads do not change a bit of it (tested).
The command line exits with 3 when some frames were neither calibrated nor skipped.

**Passes.** The scan for empty frames, data numbers and samples above the range is one parallel
pass. The arithmetic goes by rows of a channel (`detail::calibrate_row`,
`engine/src/frames/calibration_vector.h`), in blocks of rows over the threads, and counts the
samples below 0 and below the bias limit in the same pass, unless defects or the automatic pedestal
change the samples after it; the automatic pedestal adds itself and counts again in one pass. The
mean each flat sample is divided by depends on the channel and the place in the 2 x 2 cell only,
so the masters find it once, per channel, row parity and column parity. The rows and the counts
run several samples side by side where the processor allows (`calibration_lanes.h`: two doubles
per register on every x86-64 and AArch64 processor, four with AVX2, chosen at run time, the rest
of a row scalar): each lane does the operations of the scalar code on the same doubles in the same
order, a sample without a usable flat is divided as well and replaced by NaN, the limit to 0 to 1
selects as `std::clamp` does, and the counts are sums of whole numbers; every path gives the bits
of the scalar code (tested). The noise needs no mask of finite samples when the counts say that
every result is finite, and the four planes of a CFA cell are taken out in parallel. FITS rows
stored bottom up are turned over, and the samples libXISF decodes converted, by several threads.
The scaled flat is not kept as a plane of its own: only in double precision would it give the same
bits, and reading twice the bytes of the flat costs more than the division saves when several
frames share the memory bandwidth. There is no GPU path: the arithmetic is a few operations per
sample and bound by memory, and copying a frame to a device and back costs more than computing it,
while the noise, the PSF signal and the file need the samples on the CPU.

## Defective pixels

<!-- MOVED FROM docs/architecture.md 3890-3903 -->

**Implementation.** The measurements above live in `engine/src/frames/defect_statistics.h`, and
`tests/defect_statistics_test.cpp` compares them bit for bit with a plain implementation on planes
with NaN, infinities, zeros of both signs, subnormal numbers, defects, borders, planes of 1 x N and
2 x 2 and the four CFA views. Validity (finite and not a defect) is computed once per block of
rows. A pixel inside the plane whose eight neighbours are all valid takes its two middle values
from a sorting network of 19 comparisons, the fewest for eight inputs (D. E. Knuth, The Art of
Computer Programming, vol. 3, section 5.3.4), four pixels at once with SSE2 and one at a time
elsewhere; when a middle value is a zero the network may have swapped its sign, and the pixel is
done by insertion as at the borders and next to defects. The spread of the whole plane comes from
a parallel exact selection over the bits of the samples (the median, then the median of the
deviations rounded to float, whose order is that of the exact deviations), and that of a tile from
a selection of three radix passes over the same keys; only where the MAD is 0 are the values
collected for the standard deviation, in their order. The noise of the tiles is interpolated from
weights computed once per column and row.

## Registering frames

<!-- MOVED FROM docs/architecture.md 4797-4827 -->

- *Reference.* A given reference may be one of the frames or another file. Otherwise every frame
  is measured first and the reference is, among the frames with at least three quarters of the
  most stars, the one with the smallest median FWHM, then the smallest elongation, then the first:
  a sharp frame gives the most precise positions and the sharpest grid to resample onto, and the
  star count keeps out a sharp frame thinned by clouds or a short exposure. The report says why it
  was chosen.
- *Each frame* is loaded, measured (once; the brightest 2000 stars are kept for matching, which
  covers any field and keeps the matching time bounded), matched with the reference and resampled
  onto the reference's size. The reference itself is written as it is (with its colour channels
  aligned each by itself, below, its red and blue are resampled onto its green). The world
  coordinate keywords (CTYPE, CRPIX, CRVAL, CDELT, CD, PC, PV, the distortion terms) of a result
  are replaced by the reference's, since the pixels now lie on its grid. HISTORY entries name the
  reference, the model, the pairs and residuals, the shift, rotation and scale, the matrix and
  the interpolation.
- *Warnings* in the frame's report: fewer than 20 stars, fewer than 10 pairs, a residual above 1
  pixel (distortion or trailing), a scale that differs by more than 1 %, a mirrored frame, stars
  wider by more than 1.5 times than the reference's.
- *Memory and threads.* A frame takes width x height x (8 x channels + 48) bytes at once: the frame,
  the result and the planes of the star detection. As many frames run at once as the budget (a
  quarter of the installed memory by default, at least 2 GiB and at most 32 GiB) holds, at least one
  and at most one per thread, each on its share of the threads; a frame of 26 megapixels with one
  channel takes about 1.5 GB, so a budget of 2 GiB runs one at a time on all threads. 33 frames of
  3840 x 2160 pixels (465 MB each, four at once) take 8.3 s on 64 threads, 0.25 s per frame; on 10
  threads 0.7 s per frame.
- *Progress and cancellation* as for calibration; without a given reference the measurements take
  the first 40 %.

**Determinism.** The stars of a frame do not depend on the threads, the matching and the fit run
in a fixed order on the star lists, and each result pixel is computed from the frame alone; so the
reports and the results are the same, bit for bit, for every number of threads and every budget
(tested).

## Drizzle integration

<!-- MOVED FROM docs/architecture.md 5233-5279 -->

**Memory and speed.** Frames are read one at a time (`FrameSet`); held at once are the output's sums
and weights (2 floats per output sample, whose storage becomes the result, the sums divided by the
weights in place, and the weight map, so that neither is allocated beside them), for the rejection the first result, the spread of its
kept samples, their number and their mean's offset and the blotting's planes (5 floats and a
16-bit count per reference sample), and the frame with its
mask (`drizzle_memory`, made at the
first frame and used for the frames after it); the next frame is read on a worker of the pool while
one is worked on, and a frame resampled for the first result is written while the next is resampled,
so each step holds one frame more. The statistics of the common sky take as many frames at once as
the threads and `memory_budget` allow, and the first result's integration keeps to `memory_budget`
as `integrate_frames` does; a larger budget makes no drizzle faster, since no step of its own waits
for memory. The output is cut into tiles of 128 x 128; each thread fills one tile at a time from the
frame's pixels that can reach it, row by row, and the frames are taken in the record's order, so
every output pixel receives its drops in the same order whatever the threads and the budget: the
result is the same bit for bit (tested for 1, 3 and 8 threads and budgets of 200 kB and 1 GiB). The
engine benchmark measures it (`engine_benchmark integration <folder> drizzle=yes`, scales 1 and 2,
with and without the rejection): the drizzle of a frame takes a few times as long as its share of an
integration, about twice as long at scale 2 as at scale 1, and the rejection's first result and
blotting more than double it. Of what the rejection adds, on 20 frames of 12 megapixels on 8
threads, about half is the first result's resampling with Lanczos-3 (most of it the kernel's
weights, two sines and a division per tap, which a frame turned against the reference needs at
every pixel), a fifth its integration and a quarter the blotting and judging. The first result's
integration takes the frames' statistics the drizzle measured with their normalisations instead
of measuring them again on the resampled frames, and a sample within half of the limits that its
noise and the change of F across the pixel make alone is judged without the curvature and the
spread, which only widen the limits; neither changes a bit of the result (the engine benchmark's
hashes, tests/integration_gpu_test.cpp; tests/drizzle_test.cpp keeps the plain form of the
judgement, every tap tested and the full limits always made, and finds the same rejection masks
and counts on mono and mosaic frames with holes, borders and samples just about half and all of
their limits). The frames the registration wrote are not taken for the
first result: they were resampled with the light of the clamp given back, which the first result
leaves out, so the result would differ, and the record does not say how they were resampled.
Together the two make a drizzle with rejection 4 to 9 % faster on the benchmark's series of 20
frames of 12 and 60 megapixels. Three more changes keep every bit as well (the hashes of every case
of the engine benchmark, with frames shifted, turned by 3 degrees and by 180 degrees, its option
`turn`): the ordinary Lanczos-3 kernel of the first result, six taps along both axes all inside
the frame and none at a whole distance or next to the source point, has a way of its own without
the tests of each tap, which takes a sixth off the resampling (tests/drizzle_test.cpp keeps the
plain form and compares bit for bit over borders, holes, whole and half shifts, points within
1/16 of a tap, slightly widened kernels and a perspective); the samples whose 16 taps lie inside
the first result and are finite are judged two side by side in the vector instructions
(frames/drizzle_lanes.h, the same operations in the same order in each lane; four with AVX2 were
slower, the taps costing more to gather than the arithmetic saved), which halves the blotting;
and the first result's integration gains what winsorised sigma clipping gains (above). With them
a drizzle with rejection takes 14 to 20 % less time on the same series, on 8 and 64 threads,
shifted and turned alike; a drizzle without rejection is unchanged. The square overlap of the drops, the first result's resampling
and the blotting are what a GPU would speed up most; all of it runs on the processor.

## The record of a run

<!-- MOVED FROM docs/preprocessing.md 189-246 -->

The record (version 4) identifies the latest run, its arrangement, state and times. Each step
gets a new execution identifier before it writes anything. Skip checks the exact set of steps
it read and the execution of each, including all candidate stacks for a colour channel and all
groups in a combined registration record. Removing a group therefore updates the record.
For matching steps the reference, registration, measurements, kept and excluded lights and
integrated lights must agree with the plan and the successful results of their producers.
Skip checks the order of the lights and repeats the selection rules using recorded measurements.
Frame counts and recorded star counts must be non-negative integers in range. The star count
for each registered frame must match its [registration record](../formats/registration-record.md).
For every active header rule the record includes the value used for each frame, or an explicit
null when unavailable. Older reviews with active header rules run again, together with the
steps that depend on them. A finished integration must include all requested stacks.
A successful plate solution must identify the single file it replaced.
A contradiction makes the record untrusted. Records of earlier versions are not converted.

Each writer closes its temporary file and records its destination, size and modification time
before renaming it. A note takes effect only when the destination matches the recorded stamp.
If the rename fails, the previous publication remains recorded. Skip and Fail refuse a file
that appears at the destination during processing. After an interruption only complete entries
for the active execution count.
The latest publication at a path must match the step, its digest, execution and file stamp.
A path the step planned to write establishes no claim. A step that processes lights individually
can keep verified results and complete the rest. Other interrupted steps start again. A failure
to record the start or a publication prevents the corresponding write. As with raw frames,
a replacement that preserves both size and modification time cannot be detected by the stamp.

Skip takes only files verified when planning the run. It checks their stamps again before
using them. A removed intermediate stays out of the run even if a new file or folder appears
at its path. Before removing an intermediate, the run checks that it is still a regular file
with the recorded stamp. Incomplete publication identities and duplicate paths in a file list
invalidate the record.

The journal and reports are written under fresh temporary names beside their destinations.
Each step creates its own publication log exclusively and keeps it open while writing.
Before renaming a result, Starbench asks the operating system to flush both the file and its
log entry to storage. It also flushes the record before replacing the previous one and
synchronises directories where supported. This can slow down runs with many files. Recovery
after power loss depends on the guarantees of the file system and storage device.

Where a run did not go on from a trusted record (Replace, Fail, or Skip into a folder without
results), what it decided at its start (the steps to make, the files Replace found in their way)
is written into the record before its first step, so that resuming decides as the start did.
A fresh start ends earlier unfinished executions. Their publications remain known for replacement,
but only lights made since that start can be adopted on resumption.
Every file the record lists is one the present plan makes, or one of an earlier plan in the
output folder (listed under a step whose key and digest are not those of a step of the present
plan); a file listed under a step of the present plan is one that step makes. A record that lists
another file is not trusted, and that file is not removed.

A fixed registration reference made by a preceding step must have succeeded in this run or
been taken from the record. An old file left after a failure cannot stand in for it. Moving
the output folder invalidates the registrations and their dependants, because the public and
embedded registration records refer to absolute paths. Cancellation is checked before each
step, including a step taken from the record or waiting for review.

If the final state cannot be saved, the report and log explain the failure. No review stop is
announced. The JSON report includes `record_error` and the command returns a failure status.
Completed steps retain their own results.
