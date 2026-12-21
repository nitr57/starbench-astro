<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preprocessing

This page holds text moved from the former documentation and is not rewritten yet.

## When to use it

## In the program

## Method

## Frames, groups and masters of preprocessing

<!-- MOVED FROM docs/architecture.md 1998-2058 -->

`starbench/preprocessing_frames.h` and `starbench/preprocessing_masters.h`
(`engine/src/preprocessing/`, namespace `starbench::preprocessing`, without Qt) hold what a
preprocessing run decides about its files before anything is computed: what each file is, which
files go together, and which master each group gets. Calibration's check of its masters, the
File Browser, Frame Review, Make Master and the windows of frames read it through
`app/src/preprocessing_frames.h` and `master_assignment.h`, which turn its results into their
types and words; the Preprocessing window uses it as it is.

- **Recognition** (`recognise`). Each value comes with its source (`ValueSource`: the user, a
  header keyword, an XISF property, a folder name, the file name). The kind: what the user set;
  IMAGETYP (a text with "flat" and "dark" names a dark of flats); the words of the folder names
  along the path, the nearest first; the words of the file name. The words are bias, dark, flat
  and light, each also with an "s" and with "master" in front, and flatdark, darkflat, "flat dark"
  for darks of flats; words are runs of letters, split also where a lower-case letter meets an
  upper-case one ("MasterDark"); a name that names two kinds names none. Values: the keywords of
  the header (FILTER, DIT else EXPTIME or EXPOSURE unless only a total TEXPTIME is given, DARKTIME,
  CCD-TEMP else SET-TEMP, GAIN, OFFSET, XBINNING, YBINNING, READOUTM, NCOMBINE, OBJECT, the CFA
  pattern); where they lack a value, the standard properties of an XISF image (XISF Version 1.0
  Specification, chapter 8 and section 11.5: Instrument:FrameExposureTime, else
  Instrument:ExposureTime of a frame that is no integration, Instrument:Filter:Name,
  Instrument:Camera:Gain, Instrument:Camera:XBinning and YBinning, Instrument:Sensor:Temperature
  else TargetTemperature, Observation:Object:Name), which masters written by other programs often
  carry instead of keywords; then `KEY_value` or `KEY-value` in the file name and the folder names
  (FILTER, EXPOSURE/EXPTIME/EXP, BIN/BINNING as 2 or 2x2, GAIN, OFFSET, TEMP/TEMPERATURE, and every
  keyword asked for), the file name first. A number followed by "s" in the file name ("180s",
  "dark 300 s.fit") gives the exposure where nothing else does, whatever the switches (it did so
  before them); in a folder name only with the values of the path. Where the header and the path
  disagree the header wins, or the path with `path_before_header`, and `path_conflicts` says so.
  Each of the three sources after the header can be switched off (`RecognitionOptions`); switched
  off, none of its values counts, also not the exposure the reader of XISF files gives as EXPTIME
  or TEXPTIME from a property (its comment says so). Calibration takes the kind
  from the path but no values of the path and, of the properties, only the exposure, so that its
  groups and results stay as they were.
- **Nights** (`night_of`). A night runs from noon to noon local time, so that lights after midnight
  stay with the flats of the evening before: DATE-LOC, else DATE-OBS (UTC) moved by the site's
  longitude (SITELONG, OBSGEO-L or LONG-OBS, east positive) at 4 minutes per degree, else DATE-OBS;
  a date alone counts as noon. Dates are `CalendarDate`, computed by days of the proleptic
  Gregorian calendar.
- **Groups** (`group_frames`). Frames are grouped by kind, master or not, filter (flats and
  lights), exposure (not bias), binning, gain, offset, readout mode, size and, for flats and
  lights, the night; the key joins these values as text, so that a choice kept for a group
  survives as long as its values do. `GroupingOptions::keep_apart` adds keywords (header or path)
  that split groups, stacks or both (Keep apart by): their values are added to the key as
  `|KEYWORD=value`; a frame without the keyword joins the others where they have one value and
  stays apart where they have several, since a missing value is no difference. Exposures of a group
  are equal as six significant digits unless `group_exposure` gives a tolerance (a share, seconds or
  any). Frames of unknown kind make one group, listed first.
- **Targets and stacks** (`find_targets`, `find_stacks`). A light's target is the name the user gave
  its group, else OBJECT; names are compared by their letters and digits, case folded
  (`target_key`, which folds Latin, Greek and Cyrillic letters, keeps other letters and drops
  punctuation, symbols and spaces). The lights of a target are stacked by filter (letter case
  ignored) and exposure: a light joins the first stack whose first light's exposure agrees with
  its own within `stack_exposure` (1 % by default, since `combine_frames` does not weight frames of
  different exposures), then by the keywords kept apart in stacks.
- **Masters** (`assign_masters`, `offered_masters`). The rules of the Preprocessing window (section
  "Preprocessing" of the program), with every remark as data (`Remark`, a kind and its values) so
  that each surface says it in its own words; `remark_text` gives English. Each dark assigned to
  lights carries `DarkMatch`: whether it agrees with them in exposure (within 1 %), temperature
  (within 1 °C) and gain, each unknown where one side does not record it; it fits when the exposure
  agrees and neither the temperature nor the gain is known to differ. Choosing between subtracting
  a dark as it is and optimising it reads this (`DarkScaling::automatic`).

## The plan of preprocessing

<!-- MOVED FROM docs/architecture.md 2062-2111 -->

`starbench/preprocessing_settings.h`, `preprocessing_arrangement.h`, `preprocessing_plan.h`,
`preprocessing_run.h`, `preprocessing_journal.h` and `preprocessing_report.h`
(`engine/src/preprocessing/`, without Qt) turn
an arrangement (the frames, the choices of masters, targets and references, and the settings of
the processes) into a run that every surface carries out alike:

- **Settings** (`ProcessSettings`, `Settings`). Each process of preprocessing (Masters,
  Calibration, Cosmetic Correction, Debayer, Star Alignment, Frame Review, Local Normalisation,
  Integration, Drizzle Integration, Combine Channels, Plate Solve) has a switch, the values of its
  declaration for all, and own settings of a scope (`scope_kinds_of`: a kind of frames or a group
  for Masters; a group for Calibration, Cosmetic Correction and Debayer; a target for Star
  Alignment, Combine Channels and Plate Solve; a stack for the others). `effective` applies the
  scopes in their order over the values of all. The presets Quick, Balanced (the default) and
  Thorough set values of all (`apply_preset`) and keep own settings; `preset_differences` lists
  what differs from one.
- **Arrangement** (`arrangement_json`, `parse_arrangement`). JSON of version 2, with only the
  values that differ from the preset written. Version 1, which the earlier Preprocessing window
  wrote, is refused with a message and not converted.
- **Plan** (`make_plan`, a pure function of the arrangement and the facts of its frames). Masters,
  calibration with the cosmetic correction inside (the dark's fit from the assignment passed as
  `dark_fits`), debayering of a colour camera's lights, per target a reference and the registration
  of each group with the target's registration record, per stack the measures and rules of Frame
  Review (`starbench/frame_review_rules.h`, which the Frame Review window uses as well), the local
  normalisation, the integration with `integrate_frames` (rejection Automatic by count:
  `automatic_integration_rejection`) and the drizzle integration; per target the colour images of
  its stacks (`combine_channels_declaration`) and the plate solving of each result. The line
  pattern is removed in a step of its own after the calibration; Debayer's Channels and Both write
  the stacks' channels. Results go to `masters/`, `calibrated/<group>/`, `debayered/<group>/`,
  `registered/<target>/<group>/` with `registered/<target>/registration.json`,
  `normalised/<target>/<stack>/`, `stacks/`, `drizzled/`, `colour/`, `logs/` (report.txt,
  report.json, run.log, arrangement.json) and `.temporary/`.
  Checks give findings (problems keep the plan from running, warnings, notes) as message forms
  with values (`plan_message_forms`), so that each surface translates them; `system_findings` adds
  the room on disk (at the peak and at the end), whether the folder can be written and results that
  exist.
- **Run** (`run_plan`). Step by step within the memory budget and the GPU of the context, a
  `RunObserver` told of each step's start, progress and end, a report per step. Masters and
  stacks are written as `.partial` and renamed when complete; a cancelled run removes the results
  of the step it stopped in and every intermediate file, and leaves the logs. Plate solving uses
  the star catalogue passed to `run_plan`. With `RunStop::for_review`, which only the window
  passes, the local normalisation, integration and drizzle of each stack whose measures step has
  Frame Review's `review` (`Step::review`) and is to be made wait (`StepState::waiting`, as does
  every step that needs one of them): the run ends with `RunReport::waiting`, the stacks' keys,
  in the record's state `waiting`, frees the lock and removes no intermediate file the waiting
  steps read. The lights left out by hand (`Arrangement::left_out`, raw paths) reach the local
  normalisation and the integration as `Step::left_out_by_hand` (their registered files); the
  journal's `plan_text` names them, so that they are in those steps' digests and in none before,
  and `review` is left out of the settings' digest. The run measures its own time
  (`RunReport::seconds`, in report.txt as `run_report_text` writes it, report.json and the
  record), without the steps it takes from earlier runs.

## Calibrating frames

<!-- MOVED FROM docs/architecture.md 3631-3637 -->

**Preprocessing** calls `calibrate_frames` with the options that keep its results as they were
before this process: no input pedestal, the plain mean of the flat (`flat_trim = 0`), the inputs
taken as they are (`detect_data_numbers` and `skip_empty_frames` off), its pedestal of 0 to 1 given
in DN, the dark scaled by the exposures or not at all (its own choice), results not limited to 0
to 1 and `minimum_flat` 0.01. The flat of a colour sensor is normalised per CFA colour, as by the
Calibration process (`automatic`). It records PEDESTAL in DN and writes the noise keywords like the
Calibration process.

## From the command line, Python and assistants

<!-- MOVED FROM docs/preprocessing.md 3-12 -->

### Preprocessing from the command line, Python and assistants

The Preprocessing window goes the whole way from raw frames to stacks: masters of the raw bias,
darks and flats, calibration of the lights with cosmetic correction, debayering of a colour
camera's lights, registration of each target's lights onto a reference, the rules of Frame Review
and the integration of each stack, and where they are on local normalisation, drizzle integration,
colour images and plate solving. `starbench-cli preprocess`, the Python functions
`starbench.Arrangement` and `starbench.preprocess` and the MCP tools `preprocessing_arrangement`,
`preprocessing_check` and `preprocessing_run` do the same with the same engine functions, so a
run from any of them gives the same files as the window.

## The arrangement

<!-- MOVED FROM docs/preprocessing.md 16-55 -->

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

<!-- MOVED FROM docs/preprocessing.md 59-74 -->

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

## The results

<!-- MOVED FROM docs/preprocessing.md 146-164 -->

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

<!-- MOVED FROM docs/preprocessing.md 168-187 -->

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

<!-- MOVED FROM docs/preprocessing.md 248-262 -->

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

<!-- MOVED FROM docs/preprocessing.md 266-305 -->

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

## Mathematics

## Edge cases, NaN and colour

## From the command line and Python

## Sources

## See also
