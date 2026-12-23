<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preprocessing

Preprocessing takes all frames of one or more nights and makes finished stacks of them: masters,
calibrated and aligned frames, one stack for each target and filter, and if you like colour images with
an astrometric solution. It sorts the frames itself, chooses the masters, checks everything before it
starts and tells you what it did with every frame.

This page says what Preprocessing decides by itself: how it groups frames, which master goes to which
light, in which order the steps run and what it hands to them. What a step computes is described on the
page of that step.

## When to use it

- You have raw frames and want stacks without starting each command by hand.
- You have several targets, filters or nights. Preprocessing keeps them apart and combines what belongs
  together.
- You want to change one setting and run again. With existing results on `skip`, only the steps that
  depend on it are made again.
- Use the single commands instead if you want to look at the result of each step before the next, or if
  a step needs something that Preprocessing does not offer, for example weights from a keyword of the
  header or a reference file for Local Normalisation.

Which preset to take: **Balanced** is the default. **Quick**, for a first look, leaves out Local
Normalisation and the search for defective pixels in the lights, and debayers with `bilinear`.
**Thorough** adds a correction of distortion and the rejection of large trails.

## In the program

File › Preprocessing... opens the window. Add the frames, choose an output folder and a preset, look at
the page Check, and press Run. [Preprocessing in the window](../user/preprocessing.md) describes the
pages.

The frames, choices and settings together are the *arrangement*. You can save it as a file and load it
again; the command line and Python read the same file.

## The steps

A step runs only for what it applies to, and only if its process is switched on.

| Step | For each | What it does here |
|---|---|---|
| [Masters](masters.md) | group of raw bias, dark or flat frames | Combines them. Darks for flats come before the flats, because they are subtracted from them |
| [Calibration](calibration.md) | group of lights | Applies the masters. [Cosmetic Correction](cosmetic_correction.md) works inside this step |
| Line pattern | group of lights | Only if Cosmetic Correction is to remove a line pattern: a step of its own after Calibration |
| [Debayer](debayer.md) | group of colour lights | Makes colour images. Frames of a monochrome camera skip it |
| Reference | target | Takes your choice, or else chooses a light with many sharp stars |
| [Star Alignment](star_alignment.md) | group of lights | Aligns the lights to the reference of their target |
| [Frame Review](frame_review.md) | stack | Leaves out the lights that the rules reject |
| [Local Normalisation](local_normalisation.md) | stack | Matches the background and brightness of the lights kept |
| [Integration](integration.md) | stack | Makes the stack |
| [Drizzle Integration](drizzle_integration.md) | stack | Makes a second stack by drizzle from the lights that Integration took |
| [Combine Channels](channels.md) | target | Makes colour images of the stacks |
| [Plate Solve](plate_solve.md) | target | Solves each stack, drizzle result and colour image |

Some processes need others: Cosmetic Correction needs Calibration, Integration needs Star Alignment, and
Frame Review, Local Normalisation, Drizzle Integration, Combine Channels and Plate Solve need Integration.
If a needed one is off, the check says so and the run does not start. With Calibration off the lights go
on as they are.

Code: `engine/src/preprocessing/preprocessing_plan.cpp`, functions `make_plan`, `add_masters`,
`add_calibration`, `add_debayer`, `add_registration`, `add_stack`, `add_drizzle`, `add_colour_images`
and `add_plate_solving`.

## Presets and settings

A preset sets every value of every process and switches the processes on or off. What this section does
not name has the default of its process, and the other processes are on.

| Setting | Quick | Balanced | Thorough |
|---|---|---|---|
| Local Normalisation | off | on | on |
| Drizzle Integration, Combine Channels, Plate Solve | off | off | off |
| `masters.large_scale_flats` | `false` | `false` | `true` |
| `cosmetic_correction.detect` and `cosmetic_correction.series` | `false` | `true` | `true` |
| `debayer.method` | `bilinear` | `rcd` | `rcd` |
| `star_alignment.model` | `affine` | `projective` | `projective` |
| `star_alignment.distortion` | `false` | `false` | `true` |
| `integration.large_scale` | `none` | `none` | `high` |
| `integration.rejection_maps` | `false` | `false` | `true` |

All three set `calibration.dark_optimisation` and `calibration.output_pedestal_mode` to `automatic`,
`star_alignment.output` to `images_and_record`, `integration.weights` to `psf_signal` and
`integration.rejection` to `automatic`.

Code: `engine/src/preprocessing/preprocessing_settings.cpp`, function `apply_preset`.
Starbench's choice: the code gives no reason for the values.

**Own settings.** Every value and switch can also be set for one part of the run: Masters for a kind of
frames or a group, Calibration, Cosmetic Correction and Debayer for a group, Star Alignment, Combine
Channels and Plate Solve for a target, the others for a stack. The window has such a switch only for
Debayer, Local Normalisation, Drizzle Integration, Combine Channels and Plate Solve; the command line and
Python have it for every process. An own setting stays when you choose another preset. One that fits
nothing in the run is named by the check and not used.

## How frames are recognised

**Kind.** Your own choice comes first, then IMAGETYP, then words in the names of the folders, the nearest
first, then words in the file name: bias, dark, flat or light, also with an "s" or with "master" in front,
and flat dark or dark flat for the darks of flats. A name with words for two kinds says nothing. Files of
unknown kind and files that cannot be read are left out with a warning.

**Values** such as filter, exposure, temperature, gain, offset and binning come from the keywords of the
header. If a keyword is missing, the standard properties of an XISF file [S1] and then `KEY_value` or
`KEY-value` in the names of the file and its folders fill the gap. An exposure such as `180s` in the file
name counts too. If header and name disagree, the header wins, unless you set it the other way round.

**Master or raw.** A bias, dark or flat counts as a finished master if NCOMBINE is above 1, IMAGETYP says
master, or its samples are floating point. You can decide it for each file.

**Night.** A night runs from noon to noon, so lights after midnight belong to the flats of the evening
before. See [the night of a frame](#the-night-of-a-frame).

Code: `engine/src/preprocessing/preprocessing_frames.cpp`, functions `recognise`, `kind_from_name`,
`says_master` and `night_of`.

## How frames are grouped

**Groups** hold frames that are calibrated alike: the same kind, filter (flats and lights), exposure (not
for bias), binning, gain, offset, readout mode, size and night (flats and lights). Each finished master is
a group of its own. You can let exposures differ by a share or by seconds.

**Targets.** The target of a light is the name you give its group, or else OBJECT. `M 31` and `m31` are
the same: only letters and digits count.

**Stacks.** The lights of a target go into one stack if they have the same filter, whatever the case of
its letters, and exposures that agree within 1 %. You can change this tolerance. Lights of several nights
come together here.

**Keep Apart By** names keywords whose values split groups, stacks or both, for example the panel of a
mosaic. A frame without the keyword joins the others if they have one value, and stays apart if they have
several.

Code: `engine/src/preprocessing/preprocessing_frames.cpp`, functions `group_frames`, `target_key`,
`find_targets` and `find_stacks`.

## Which master goes to which frames

A master fits if its size is right and binning, gain, offset and readout mode agree wherever both sides
record them. On top of that:

| For | Preprocessing takes |
|---|---|
| raw flats | a dark with the exposure of the flats, or else a bias |
| lights, dark | a dark with the exposure of the lights; one of any exposure if `scale_dark` is on and `dark_optimisation` is `never` |
| lights, flat | a flat of the same filter, from the nearest night |
| lights, bias | a bias if there is no dark, if the dark does not hold the bias, or if the dark is scaled or optimised |

A bias that fits is also taken in two cases where the lights can do without it: with
`dark_optimisation` on `automatic` and a dark that fits, to measure the factor of the dark, and with
`never`, if only the medians can tell whether a finished master dark holds the bias. If there is none,
nothing is missing then.

Of several that fit, the one that agrees in the most recorded values wins, then the nearest in exposure
and then in temperature. For flats the nearest night comes before all this, and the earlier of two nights
decides last. Exposures agree within 1 %.

A master is marked as doubtful if its temperature differs by more than 1 °C, if a flat is of another night
or one of the nights is not known, if the exposure of the lights or of their dark is not recorded, or if
another master fits just as well. For raw flats, and for a dark scaled by exposure, a dark does not fit at
all without both exposures. The check names the doubt, and you can choose another master or none.

With `calibration.dark_optimisation` on `automatic`, a dark that agrees in exposure and is not known to
differ in temperature or gain is subtracted as it is. Any other dark, such as one that you chose, is
fitted to each light.

Code: `engine/src/preprocessing/preprocessing_masters.cpp`, functions `compare`, `preference`, `choose`,
`fits` and `bias_need`.
Starbench's choice: the code gives no reason for the 1 % and the 1 °C.

## What Preprocessing hands to the steps

The steps are the same commands that you can run alone. These points differ:

- **Masters.** Flats are always normalised with `multiplicative`, bias and dark frames with `none`.
- **Calibration.** Some of its settings have no effect in a run. The table on
  [its page](calibration.md#parameters) names them. If Cosmetic Correction is on, its settings decide
  about defective pixels.
- **Debayer.** Some of its settings act otherwise in a run. The table on
  [its page](debayer.md#parameters) names them. The aligned lights are always colour images. `channels`
  and `both` say which stacks are written: red, green and blue as separate files, or these besides the
  colour image.
- **Star Alignment.** The reference is chosen for each target, not by `reference`. The aligned images are
  always written.
- **Local Normalisation.** `reference` cannot be a file. If `scale` is too large for the lights, the
  largest one is taken that fits twice into the shorter side; if none does, the stack is made
  without it. Both give a warning. If Integration is itself set to use local normalisation, the
  second is a problem instead.
- **Integration.** `rejection` has `automatic`, and `weights` cannot be `keyword`. A light without data
  from Local Normalisation is left out, unless `local_fallback` is on. The parameter `weights_csv` writes a
  table of the weights, `weighted_copies` copies of the lights that carry their weight.
- **Drizzle Integration.** It takes the lights that Integration took. For a colour camera it starts from the
  calibrated frames before Debayer, unless the method is `superpixel` or the weights need the PSF signal.
  It has weights of its own, `noise` in every preset, while Integration has `psf_signal`. If the two weight
  the lights differently, a note among the findings says so.
- **Plate Solve.** The search starts from the header of each result. A result that cannot be solved stays
  as it is, and the step counts as failed.
- **All steps.** Output folder, file format, existing results, memory, threads and GPU device are those of
  the run. A frame that fails does not stop the others. A setting of Calibration or Debayer that is
  not at its default although it has no effect gives a warning in the check.

Code: `engine/src/preprocessing/preprocessing_plan.cpp`, functions `add_masters`, `calibration_of`,
`add_registration`, `add_normalisation`, `add_stack`, `add_drizzle` and `add_plate_solving`;
`engine/src/preprocessing/preprocessing_run.cpp`, functions `integrate`, `drizzle` and `solve`.

**Colour images.** With the palette `automatic` a target with red, green and blue stacks gives an RGB
image. If it has a luminance stack too, a second image takes its lightness from there. A target with
S II, H-alpha and O III stacks gives them to red, green and blue in this order; with H-alpha and O III
alone, H-alpha goes to red and O III to green and blue. If a filter has several stacks, the one whose
integration took the most exposure is used. The stack of a colour camera is in colour already and takes
part only if Debayer writes its channels.

## What is written

| In the output folder | Content |
|---|---|
| `masters/` | Masters made in the run |
| `stacks/` | Stacks, named by target and filter, with rejection maps and tables of weights. The name has the exposure if the filter has several stacks, and the values and filter patterns that keep stacks apart |
| `drizzled/`, `colour/` | Drizzle results, colour images |
| `registered/<target>/registration.json` | The transformations of the lights |
| `normalised/` | Data of Local Normalisation |
| `calibrated/`, `debayered/`, `registered/` | Lights between the steps. Each is removed after the last step that reads it, unless you keep them (`--intermediate`); one that no later step reads stays |
| `weighted/` | Copies of lights with their weight, if asked for |
| `logs/` | `report.txt`, `report.json`, `run.log`, `arrangement.json` and `journal.json` |

A file gets its name only when it is complete. Temporary files stand in a folder of the run's own, whose
name begins with `.starbench-temporary-`; the run removes it. The format is that of the frames, or FITS or
XISF as you choose.

Plate Solve solves the results against the star catalogue as each surface's own plate solving
does: the local catalogue, the cache and, where that surface allows them, online queries.

## What keeps a run from starting, and what stops it

The check plans the run and lists what it finds:

- **Problems** keep the run from starting. Examples: no output folder, lights without any master, a needed
  process that is off, a setting that does not fit, too little room on the drive, results that exist, or
  another run in the same folder.
- **Warnings** do not. Examples: a doubtful or missing master, fewer than 3 lights in a group, or stacks for
  a colour image that are each cropped to their own area.
- **Notes** tell you what will happen.

The room is what the run needs at its peak, with temporary files.

During a run a failure stops only what depends on it. If some frames of a step fail, the others go on. A
step whose input could not be made is not run, with the reason in the report. A stack from which every light
is left out fails. If you cancel, the new files of the running step and the intermediate files are removed;
a file that stood at its path before the step began stays, also where the step replaced it. Finished
results and the logs stay.

Code: `engine/src/preprocessing/preprocessing_plan.cpp`, functions `make_plan` and `system_findings`;
`engine/src/preprocessing/preprocessing_run.cpp`, function `run_plan`.

## Running again

The setting for existing results (`existing`) decides what happens to results that are there:

- `fail`, the default: the check refuses.
- `replace`: every step is made again.
- `skip`: steps whose frames and settings are unchanged are taken from the earlier run. The others are
  made, and so is every step that reads what they make.

The record of a run (`logs/journal.json`) holds, for each step, the frames and files it read
with their size and time of change, a digest of its settings and of what it reads, the program's
version, its state and what it made: the files with their size and time of change, and its
summary, results and measures; for a plate solving, also the star catalogue it solved against
(the release, a digest of the names, sizes and times of the files of a local catalogue, and
whether online queries were allowed).

`skip` takes a result only if this record can be trusted. If results are there but the record is missing,
damaged or of another version of the program, the check refuses: choose `replace` or another folder. It
also refuses if a step would write a file that is there but that a trusted record does not know. `skip`
never replaces such a file.

A frame that was replaced by another of the same size and the same time of change is not noticed, unless
you let the run compare frames by content (`compare_content`).

**Resume** goes on with a run that was cancelled, that failed or that waits. It is a run of the same
arrangement with `skip`.

**Review before integrating** (`frame_review.review`, off at first) stops a run of the window after the
lights are aligned and measured. You look through the lights of each stack, leave some out by hand, and
Continue goes on. The command line, Python and assistants never stop there; they go on with the lights that
the rules keep. Lights left out by hand are part of the arrangement (`left_out`).

## Method

Preprocessing reads the headers (`read_frame`), makes the decisions above in the order of this page, and
plans every step with its input, output and settings. If existing results are to be taken, it compares the
plan with the record of the earlier run (`plan_reuse`). Then it runs the steps one after another and writes
the record after each.

Code: `engine/src/preprocessing/preprocessing_frames.cpp`, function `read_frame`;
`engine/src/preprocessing/preprocessing_journal.cpp`, function `plan_reuse`.

## Mathematics

The mathematics of each step stands on its page. Preprocessing itself computes little:

| Symbol | Meaning |
|---|---|
| $d$ | Date of the time in the header, counted in days |
| $t$ | Time of day of that time, in seconds |
| $\lambda$ | Longitude of the site in degrees, positive to the east; 0 if it is not used |
| $D$ | The night, as a date |
| $e_1$, $e_2$ | Two exposures in seconds |
| $\tau$ | Tolerance between exposures, as a share |

### The night of a frame

$$D = d + \left\lfloor \frac{t + 240 \lambda - 43200}{86400} \right\rfloor$$

$d$ and $t$ come from DATE-LOC, the local time, with $\lambda = 0$. Without it they come from
DATE-OBS, which is in UTC, and the longitude from SITELONG, OBSGEO-L or LONG-OBS moves it by 240
seconds for each degree, rounded to whole seconds. Without a longitude from −180 to 180 degrees
DATE-OBS is taken as it is. A date without a time counts as noon local time in both keywords, so
$\lambda$ is 0 and the night is that date.

Code: `engine/src/preprocessing/preprocessing_frames.cpp`, functions `night_of` and `night_from_local`.
Starbench's derivation: the earth turns by one degree in 240 seconds, and the 43200 seconds move the change
of the date from midnight to noon.

### When exposures agree

$$\lvert e_1 - e_2 \rvert \le \tau \max(\lvert e_1 \rvert, \lvert e_2 \rvert)$$

$\tau$ is 0.01 for masters and, unless you change it, for stacks (`stack_exposure`). In a group exposures
must be equal to six significant digits, unless `group_exposure` gives a tolerance. A tolerance can also be a
number of seconds.

Code: `engine/src/preprocessing/preprocessing_frames.cpp`, function `within`;
`engine/src/preprocessing/preprocessing_masters.cpp`, function `same_exposure`.
Starbench's choice: the code gives no reason.

### Rejection by the number of lights

`automatic` chooses the method by the number of lights: see
[Pixel rejection](../methods/pixel-rejection.md#automatic-choice) for the table and the reasons.
The lights that the stack really integrates count. If Integration leaves some out and the smaller number
calls for another method, it runs again with that method.

Code: `engine/src/preprocessing/preprocessing_settings.cpp`, function
`automatic_integration_rejection`; `engine/src/preprocessing/preprocessing_run.cpp`, function `integrate`.
Starbench's choice: the bounds are those of Masters, says the comment of the code.

## Edge cases, NaN and colour

- **Several images in a file.** The first is used, with a warning.
- **Few lights.** A stack of 1 or 2 lights is made without rejection, with a warning for the group.
- **Colour lights with Debayer off** are stacked grey, with a warning. An unknown filter pattern with
  Debayer on is a problem. Lights of one channel without a filter pattern count as monochrome and never
  share a stack with colour lights. Lights with a Bayer pattern and lights that are in colour already can
  share one.
- **NaN and samples without a value** are treated as each step treats them.
- **Threads and GPU.** Masters, the resampling of Star Alignment, Integration, the reference of Local
  Normalisation and the first result of Drizzle Integration can use a GPU device; the other steps run on
  the CPU. A test finds the same bits
  with one thread, four threads and a device (`tests/preprocessing_run_test.cpp`); see
  [GPU exactness](../methods/gpu-exactness.md).
- **Memory.** The budget of the run limits how much of the frames a step holds at a time: by default
  a quarter of the installed memory, at least 2 GiB and at most 32 GiB. It is not a limit for the
  whole program: the results and the masks of large-scale rejection, for example, come on top.

## From the command line and Python

```sh
# Look at the plan, then run it.
starbench-cli preprocess --frames night_1 --frames night_2 --output out --plan
starbench-cli preprocess --frames night_1 --frames night_2 --output out
# Another preset, one process off, one value for all and one for a single stack.
starbench-cli preprocess --frames night_1 --output out --preset thorough --off frame_review \
    --set integration.sigma_high=2.5 --set "integration.sigma_high=2@stack:m31|L|60"
# Go on with a run that was cancelled.
starbench-cli preprocess --resume out
```

`--plan` prints the names of the groups, targets and stacks for own settings.
`starbench-cli preprocess --parameters integration` lists the parameters of a process.

```python
arrangement = starbench.Arrangement()
arrangement.add("night_1")
arrangement.output_folder = "out"
arrangement.set("integration", "sigma_high", 2.5)
report = starbench.preprocess(arrangement)
```

See [Command line](../cli.md) and [Python](../python.md). Assistants have the tools
`preprocessing_arrangement`, `preprocessing_check` and `preprocessing_run`.

## Sources

- [S1] XISF Version 1.0 Specification, revision 2 (version 1.02, October 2026), chapter 8 and
  section 11.5. Used for: the standard properties that stand in for missing keywords.

The rules for groups, masters and the order of the steps name no other source in the code. The sources of the
methods stand on the pages of the steps.

## See also

- The pages of the steps in the table [above](#the-steps)
- [Frame weights](../methods/frame-weights.md), [Pixel rejection](../methods/pixel-rejection.md) and
  [Normalisation model](../methods/normalisation-model.md)
- [The area all frames cover](common_area.md), to crop the stacks
