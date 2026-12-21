<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preprocessing from the command line, Python and assistants

The Preprocessing window goes the whole way from raw frames to stacks: masters of the raw bias,
darks and flats, calibration of the lights with cosmetic correction, debayering of a colour
camera's lights, registration of each target's lights onto a reference, the rules of Frame Review
and the integration of each stack, and where they are on local normalisation, drizzle integration,
colour images and plate solving. `starbench-cli preprocess`, the Python functions
`starbench.Arrangement` and `starbench.preprocess` and the MCP tools `preprocessing_arrangement`,
`preprocessing_check` and `preprocessing_run` do the same with the same engine functions, so a
run from any of them gives the same files as the window.

## The arrangement

What to do is an arrangement: the frames, the output folder, the settings of each process and the
settings of the run. Its file is JSON (format `starbench-preprocessing`, version 2), as
`starbench-cli preprocess --write`, `Arrangement.write` and `preprocessing_arrangement` with `file`
write it, and each run keeps one in its logs; any of them reads what the others wrote. Only the
values that differ from the preset are written. A file of version 1 is refused and not converted;
a value that does not fit keeps its default with a remark.

The processes are named by their identifiers: `masters`, `calibration`, `cosmetic_correction`,
`debayer`, `star_alignment`, `frame_review`, `local_normalisation`, `integration`,
`drizzle_integration`, `combine_channels` and `plate_solve`. Their parameters are those of the
program's windows of the same names; `starbench-cli preprocess --parameters <process>` and
`starbench.preprocessing_parameters(process)` list them. A preset (`quick`, `balanced`, the
default, or `thorough`) sets the values for all of every process and which processes are on.

A value or a switch is for all, or an own setting of one scope, written `<kind>:<key>`:

| Scope | Processes | Key |
|-------|-----------|-----|
| `kind:bias`, `kind:dark`, `kind:flat` | masters | the kind of frames |
| `group:<key>` | masters, calibration, cosmetic_correction, debayer | the key of a group of frames, such as `light\|L\|60\|1x1\|100\|500\|Low Conversion Gain\|128x96x1\|2026-11-13` |
| `target:<key>` | star_alignment, combine_channels, plate_solve | the key of a target, such as `m31` |
| `stack:<key>` | frame_review, local_normalisation, integration, drizzle_integration | the key of a stack: target, filter and exposure, such as `m31\|L\|60` |

The plan gives the keys: each step names the group, target or stack it works on. An own setting of
a scope the plan does not have is noted and not used. Own settings stay when a preset is chosen.

A process that is off, for all or for a scope, does nothing there: Masters off makes no master of
those raw frames, Calibration off leaves those lights uncalibrated (they go on as they are) and
Star Alignment off leaves the target's stacks unregistered. Where a process that is on needs one
that is off, a problem says which: Cosmetic Correction needs Calibration, Integration needs Star
Alignment, and Frame Review, Local Normalisation, Drizzle Integration and a target's colour images
and plate solving need Integration. An own setting of a kind of scope that a process does not take
(a switch of Calibration for a stack) is noted and not used.

The run's settings are kept in the arrangement: what becomes of results that exist (`fail`, the
default, `replace`, or `skip`, which takes what an earlier run made, see below), what becomes of
the calibrated, debayered and registered lights (`remove`, the default, `keep_calibrated` or
`keep_all`), the file format of the results (that of the frames, FITS or XISF) and the memory
budget of each step in MiB, 64 to 1048576 (by default a quarter of the installed memory, at least
2 GiB and at most 32 GiB); every surface takes the same range.

## The check and the plan

Before a run the arrangement is planned and checked, as the window's Check page does. The
findings are problems, which keep the run from starting (no output folder, a group of lights
without any master, a setting that does not fit, too little room on the drive, results that
exist), warnings, which the run carries out anyway, and notes. The checks include the free room
on the drive and whether the output folder can be written: a small file of a name of its own is
made there and removed again. The room counts what the run writes at its peak with the temporary
files of the step running; with `skip` it leaves out what the run takes. The plan lists the steps
in the order they run, with what each reads and writes.

Check and Run inspect earlier runs in the background. Changing the output folder with Check
open starts a new check. The page discards pending results from the previous folder.
The output folder stays fixed while Starbench prepares and executes a run.

Where a target has several stacks of a filter, its colour images take the one whose integration
holds the most exposure: the plan names the one of the most planned, and the run takes the one
whose integration took the most once Frame Review and the integration have left lights out.

## Master flats and overscan

With `masters.cfa_sites` on (the default), a Bayer flat is scaled separately at the four
positions of its repeating cell, including the two green positions. The median at each
position after subtraction is brought to that of the first flat. A mixture of known and
missing or different Bayer patterns fails this check. Frames without a pattern use one
factor per channel. Switch this option off to use a single factor for a mosaic.

`masters.large_scale_flats` is on in Thorough and off in Quick and Balanced. For flats
with rejection, a second CPU pass extends coherent low and high rejection areas, using
two smoothing layers and growth of two. It keeps the original estimate if the enlarged
areas would remove every remaining sample. Allow an extra two bits per sample for masks
with each row rounded up to whole bytes.

Set `calibration.overscan` to the image rectangle followed by up to four source and target
pairs. For example, `8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000` keeps 4000 columns after
subtracting the median of the first eight. Rectangles use x, y, width and height in raw
pixels starting at zero. The same text works with `combine --overscan` and Make Master.

Each input is corrected and cropped before master subtraction, scaling and rejection.
The cropped frames use temporary storage as 32-bit samples. A crop shifts the Bayer
pattern by its origin. Groups sharing a master must agree on the correction. The master
records it in `SBOVCNT` and successive `SBOV00`, `SBOV01` fields. A different requested
correction is rejected. For older masters, Calibration still uses the size of the image
rectangle to recognise a corrected frame. Keep the overscan setting for raw lights.

A camera raw file opens as the visible area of its sensor, without the masked borders. It never
counts as corrected already. Rectangles that reach into the masked borders lie outside the frame
and are refused.

## Formulas and saved weights

Choose `formula` for `integration.weights` or `drizzle_integration.weights` and set
`weight_formula`. Try `stars / max(fwhm, 0.1)^2` in Frame Review to see the plot change.
The window remembers the last valid formula. Clearing it restores the usual weight.
A stack opened from a paused run shows the weights that the run used.
The arrangement stores the review formula separately as `frame_review.weight_formula`.

The scalar operations of Pixel Math take the following measurements.

| Name | Value |
| --- | --- |
| `stars`, `fwhm`, `eccentricity` | Star count, median FWHM in pixels and median eccentricity |
| `background`, `noise` | Background and noise from star measurement |
| `exposure` | Exposure in seconds |
| `psf_signal`, `snr` | PSF signal weight and PSF signal-to-noise ratio |

Review uses the PSF measurements in the headers and plots weights relative to the
largest value. Missing values leave gaps. Use `if(finite(snr), snr, 1)` to specify a
fallback. Integration can measure missing PSF data, evaluates the expression for each
channel and reports weights relative to its reference. A zero in any channel excludes
the frame. A negative or non-finite result stops integration and identifies the frame.

Two optional Integration outputs are off by default.

* `weights_csv` writes `stacks/<stack>_weights.csv` with the file, inclusion flag,
  zero-based channel and weight for each light presented to integration.
* `weighted_copies` saves the included registered lights in `weighted/<stack>/`. The
  originals stay untouched. FITS keywords `SBWGT00`, `SBWGT01` and so on hold individual
  weights and `SSWEIGHT` holds their mean. XISF copies also carry a double precision
  `PCL:ImageWeight` vector.

Choose `stored` as the weighting method to use these weights again. A single or double
precision XISF vector takes precedence over channel keywords. A lone `SSWEIGHT` applies
to every channel. For example, use `integrate stack.fits weighted/L/*.fits --weights stored`
with the appropriate folder. The exports follow the same replacement and reuse checks
as the stack.

## The results

A run writes into the output folder: `masters/`, `stacks/`, `registered/<target>/registration.json`
and `logs/` with the report (`report.txt`, `report.json`), the run's log (`run.log`) and the
arrangement as run (`arrangement.json`), which runs again as it is, and the record of the run
(`journal.json`). The report gives the time of the run as the engine measured it (`Time of this
run` in `report.txt`, `seconds` in `report.json`): of this run alone, so that a run that goes on
after a stop or a review counts its own time, and the time of the steps taken from earlier runs is
not counted. Cancelling keeps the results of the steps done; those of the step it stopped in
and the intermediate files are removed, and the logs are written. A run keeps its temporary files
in a folder of its own in the output folder (`.starbench-temporary-` and a random name), which it
makes and removes; it removes nothing else it did not make.

One run at a time writes into an output folder. A run holds `logs/run.lock` with a lock of the
system from before it reads the record until it ends; the system frees it when the run ends, also
when the program stops. While it is held, the check of another run into the folder has a problem,
and that run is refused, on every surface. Closing the Preprocessing window while it runs cancels
the run, and the lock is held until the run has ended.

Plate Solve solves the results against the star catalogue as each surface's own plate solving
does: the local catalogue, the cache and, where that surface allows them, online queries.

## Taking an earlier run, and resuming

The record of a run (`logs/journal.json`) holds, for each step, the frames and files it read
with their size and time of change, a digest of its settings and of what it reads, the program's
version, its state and what it made: the files with their size and time of change, and its
summary, results and measures; for a plate solving, also the star catalogue it solved against
(the release, a digest of the names, sizes and times of the files of a local catalogue, and
whether online queries were allowed). With `existing` `skip` a run into the same folder takes each
step whose digest is unchanged and whose files are there unchanged; the other steps are made
again, and so is every step that reads what one made again makes: nothing proves that a step made
again made the same as before. A changed setting therefore makes its own steps and those after
them again, and a light added, removed or changed makes the steps of its group, target and stack
again. Intermediate files that a step made again needs are made again by the steps that made them.
A step that failed, was cancelled or was not run is made again.

The record knows a raw frame and a given master by its path, its size and its time of change: a
file replaced by another of the same size whose time of change is kept is not seen. The run
option "Compare frames by content" (`compare_content` in the arrangement, `--compare-content`,
`Arrangement.compare_content`, `compare_content` of `preprocessing_arrangement`), off by default,
adds a digest of the content of each raw frame and given master. Each of them is read once per
change, in parallel within the memory budget; the check's note says by what the frames were
compared.

The record (version 4) identifies the latest run, its arrangement, state and times. Each step
gets a new execution identifier before it writes anything. Skip checks the exact set of steps
it read and the execution of each, including all candidate stacks for a colour channel and all
groups in a combined registration record. Removing a group therefore updates the record.
For matching steps the reference, registration, measurements, kept and excluded lights and
integrated lights must agree with the plan and the successful results of their producers.
Skip checks the order of the lights and repeats the selection rules using recorded measurements.
Frame counts and recorded star counts must be non-negative integers in range. The star count
for each registered frame must match its [registration record](formats/registration-record.md).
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

Resuming is a run of the arrangement that started the latest run into the output folder (as its
record, or else `logs/arrangement.json`, holds it), with `skip`: a run that was cancelled, failed
or stopped goes on where it stopped (`starbench-cli preprocess --resume <folder>`,
`starbench.Arrangement.resume(folder)`, `resume` of `preprocessing_check` and
`preprocessing_run`). The check says how many steps will be taken, and the report gives each step
taken the time of the run it comes from (`earlier`).

`skip` takes a result only through a trusted record of the run that made it. A record of another
version of the program, one that cannot be read or one that is not trusted is not used: the check
warns, and no result is taken from it. Without a trusted record (also without any, as in a folder
of an older run or one made otherwise) a run with `skip` into a folder that holds results of the
plan is refused: the check has a problem, and the run reads and removes nothing. Choose `replace`
to make everything again, or another output folder. Into a folder without results every step is
made. A file in the way of a step that a trusted record does not know is a problem, rather than
being replaced.

## Review before integrating

Frame Review's parameter `review` (Review before integrating), off by default, stops a run of the
Preprocessing window once every target is registered and the lights of every stack are measured,
before local normalisation and integration, so that the lights of each stack can be looked through
in Frame Review and left out by hand. The run ends in a state of its own, waiting (not failed, not
cancelled): the steps after the measures of the stacks it waits for are not run and wait, the
report says `Waiting for the review of N stack(s)` with their names (`waiting` in `report.json`,
the stacks' keys), the record holds the state and the stacks, the lock of the output folder is
freed and nothing after the stop is made. The command line, Python and assistants never stop for
it: they integrate the lights the rules keep, and the check notes that. Any of them goes on with a
run that waits, as resuming does.

The lights left out by hand are part of the arrangement (`left_out`, the paths of raw lights,
written only where there are any), besides what the rules of Frame Review leave out: the window's
Leave Out writes them, `--leave-out` and `--take-back`, `Arrangement.leave_out` and `take_back`, and
`left_out` and `taken_back` of the MCP tools change them. They are an input of the local
normalisation and the integration of their stack (and so of what reads those): they enter those
steps' digests, while the measures of the stack do not depend on them, and neither does the
setting `review` itself enter any digest. Going on after the review takes the steps that still
qualify for reuse. Local normalisation and integration omit the lights left out by hand and those
rejected by the rules.
A stack whose every light is left out fails with a message that says so. A light left out by hand
that is in no stack of the plan is noted and changes nothing.

Run and Continue check file identities and refresh changed headers in the background before
planning. Cancelling during preparation leaves the previous record intact.
Review shows the successfully registered lights of the waiting stack in plan order,
with the recorded measurements and weights of the executions it read. The stack's filters and
rules apply even if the review has cached older measurements. Keep Own List preserves its marks
and measurements. Stack weights stay out of the ordinary cache. An interrupted run that never
passed a review does not suppress the next review in the window.

What the record holds decides when frames or settings changed between the stop and going on, as
for any run with `skip`: a step whose digest changed is made again, with every step that reads what
it makes (a changed rule of Frame Review makes the measures again, a light added or removed the
steps of its group, target and stack). Continue checks each stack separately. If a failed group
succeeds on retry, its new lights wait for review. A stack already offered for review can go on
when its measures digest and successful lights still match, even if another group forced a new
registration. A missing registered light is rebuilt before review, including when only drizzle
needs new results. Hand exclusions follow the raw lights from the plan shown in Frame Review.
A new run waits again wherever a step after the review needs to run.

## Command line

```sh
starbench-cli preprocess [<arrangement>] [--frames <file or folder>]... [--output <folder>]
    [--preset quick|balanced|thorough] [--set <process>.<parameter>=<value>[@<scope>]]...
    [--on|--off <process>[@<scope>]]... [--check | --plan] [--write <file>] [<options>]
starbench-cli preprocess --resume <output folder> [--check | --plan] [<options>]
    [--leave-out <light>]... [--take-back <light>]...
starbench-cli preprocess --parameters <process>
```

The command starts from the arrangement file if one is given, or a new one, and changes it in this
order: `--preset`; `--frames` adds files, and every FITS, XISF, TIFF and camera raw file of a folder
and its subfolders, whose kind is recognised from IMAGETYP, the folder names and the file name, and
`--bias`, `--darks`, `--flats` and `--lights` add files of that kind; `--output`; `--existing
fail|replace|skip`, `--intermediate remove|keep-calibrated|keep-all`, `--format input|fits|xisf`,
`--memory <MiB>` and `--compare-content`; `--on` and `--off`; `--set`. A value is text as for
`apply`: `true` or `false`, a number with `.` as decimal separator, or the identifier of a choice.
Paths are made absolute.

`--check` prints the findings and `--plan` the findings, the steps and the keys of the groups,
targets and stacks; neither runs anything. `--write <file>` writes the arrangement and runs
nothing unless `--check` or `--plan` is given too. Without them the command runs the arrangement:
progress and the lines of the run's log go to the error stream (`--quiet` shows neither), the
report to the output, and `--report <file>` writes it into a file as well (JSON for a name ending
in `.json`). `--json` prints the report as `report.json` holds it, with `runnable`, `cancelled` and
`log`; for `--plan` the plan, and for `--check` the findings alone with their counts.
`--device cpu|gpu|gpu:<index>` runs the masters and the integrations on a GPU device with the
same results, `--threads <n>` limits the threads. Ctrl-C cancels the run; `--resume <output
folder>` goes on, and takes none of the options that change the arrangement. Plate Solve takes
the catalogue options of `solve`: `--local <folder>`, `--cache <folder>`, `--offline` and
`--bulk-limit <MB>`. `--leave-out <light>` leaves a light of the arrangement out of its stack by
hand and `--take-back <light>` takes it back, also with `--resume`; a light that is no frame of the
arrangement is refused.

```sh
# Look at the plan and the keys of its scopes.
starbench-cli preprocess --frames night_1 --frames night_2 --output out --plan
# Keep an arrangement with a preset, a process off and own settings of a stack.
starbench-cli preprocess --frames night_1 --output out --preset thorough --off frame_review \
    --set "integration.sigma_high=2.5@stack:m31|L|60" --write night_1.json
# Run it, and again into the same folder, replacing the results.
starbench-cli preprocess night_1.json
starbench-cli preprocess night_1.json --existing replace --report report.json
# Go on with a run that was cancelled.
starbench-cli preprocess --resume out
# Go on with a run that waits for the review, with a light left out by hand.
starbench-cli preprocess --resume out --leave-out night_1/lights/L_0012.fits
```

| Exit code | Meaning |
|-----------|---------|
| 0 | every step was done; for `--check` and `--plan`, nothing keeps the run from starting |
| 1 | a file could not be read or written: frames, the arrangement file, the report |
| 2 | wrong arguments, or problems keep the run from starting (nothing is written then) |
| 3 | a step failed, failed for some frames or was not run, or the final record was not saved |
| 4 | the run was cancelled |

## Python

```python
import starbench

arrangement = starbench.Arrangement()            # or starbench.Arrangement.read("night_1.json")
arrangement.add("night_1")                       # files and folders; kind="light" sets the kind
arrangement.output_folder = "out"
arrangement.preset = "thorough"
arrangement.switch("frame_review", False)
arrangement.set("integration", "sigma_high", 2.5, scope="stack:m31|L|60")

plan = arrangement.check()                       # the plan as a dict, with "runnable"
for finding in plan["findings"]:
    print(finding["severity"], finding["text"])
arrangement.write("night_1.json")

report = starbench.preprocess(arrangement, device=None, threads=0, progress=print)
for step in report["steps"]:
    print(step["title"], step["state"], step["results"])

report = starbench.preprocess(starbench.Arrangement.resume("out"), online=False)
```

`Arrangement` also has `remove`, `reset` (the own settings of a scope), `value` and `is_on`,
`choose_master(group, role, master)`, `name_target(group, name)`, `choose_reference(target,
light)`, `existing`, `intermediate`, `memory`, `format`, `compare_content`, `frames`, `to_json`
and `from_json`, and `left_out`, `leave_out(paths)` and `take_back(paths)` for the lights left out
by hand.
`check()` returns the plan as `report.json` holds it, every step waiting, with `runnable`.
`Arrangement.resume(folder)` reads the arrangement of the last run into an output folder, with
`existing` `skip`. `preprocess` takes an arrangement or the path of its file, and for Plate Solve
the arguments of `solve`: `local`, `cache`, `online` and `transport`; it returns the report with
`runnable`, `cancelled`, `seconds`, `waiting` (always empty: it does not stop for the review) and
`log`; it raises `ProcessError` with the findings where a problem
keeps the run from starting, `ParameterError` comes from a value that does not fit and
`ValueError` from an unknown process, scope, preset or file. It releases the GIL; Ctrl-C or an
exception of `progress` cancels the run.

## Assistants (MCP)

`preprocessing_arrangement` makes an arrangement or changes one (`arrangement`, the path of a file
or its object) by `frames`, `output_folder`, `preset`, `settings` (`[{process, parameter, value,
scope}]`), `switches` (`[{process, on, scope}]`), `existing`, `intermediate`, `memory`, `format`
and `compare_content`, writes it to `file` (over an existing file only with `replace_file`), and returns the
arrangement object and its plan. `preprocessing_check` returns the plan of an arrangement with its
findings and `runnable`. `preprocessing_run` runs it on the device of the Device menu, with the
star catalogue as the program's Plate Solve uses it, can be cancelled, and returns the report with
`runnable`, `cancelled`, `seconds`, `waiting` (empty: it does not stop for the review), `log`,
`device_note` and `catalogue_note`; it refuses an arrangement whose check finds a problem. Both take
`resume`, the output folder of a run, instead of `arrangement`. All three take `left_out` and
`taken_back`, lists of absolute paths of lights to leave out by hand and to take back.
The open images are not touched.
