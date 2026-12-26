<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Preprocessing

Preprocessing turns raw frames into masters, calibrated and aligned lights, stacks, colour images and
solved results in an output folder. **File › Preprocessing...** opens its window. It works on frame
files, not on the image in front. There is one window; choosing the command again brings it to the
front. What it decides by itself, and the order of its steps, is described under
[Preprocessing](../procedures/preprocess.md).

## The order of work

1. **Frames.** Add the lights, darks, flats and bias frames, or finished masters.
2. **Masters** and **Calibration.** Check which master goes to which group.
3. Choose a preset and an output folder, and set what you want to change in the process pages.
4. **Check.** Read what stands against the run and what may surprise.
5. **Run.** Watch the steps and read their reports.

The pages are listed at the left of the window under **FRAMES**, **PROCESSES** and **RUN**. Each row
says its state and carries a warning symbol where the check has something to say about its page. The
tooltip holds the findings.

At the bottom are **Load...**, **Save...**, **Preset**, **Output folder** with **Choose...**,
**Reset**, **Cancel** (during a run) and **Run**.

## Add frames

On the page **Frames**, use **Add Files...**, **Add Folder...** (with its subfolders), **Browse...**
(the [File browser](file-browser.md)), or drop files and folders on the window. A drop on the row of a
kind adds them as that kind. Starbench reads the headers and sorts the frames into kinds and groups.

The menu of a file or group sets its **Kind**, **Use as Finished Master** or **Combine into a
Master**, or removes files. A double-click on a group of lights names its target. A file's tooltip
says where its kind and values come from. **Review...** opens [Frame
Review](../procedures/frame_review.md) on the lights; those you leave out there are taken off the
list. **Keep Apart By** and **Exposures together within** set how frames are grouped, and **Fine
tuning** how they are recognised.

Look through the kinds and groups before you go on. A frame in the wrong kind changes the whole run.

## Check the masters

**Masters** shows what is subtracted from each group of flats. **Calibration** shows the dark, flat
and bias of each group of lights and how each fits, with the calibration path of the chosen group in
words below. A double-click offers **Automatic**, the masters that can be chosen (with the reason
where one does not fit) and **None**. See [Masters](../procedures/masters.md) and
[Calibration](../procedures/calibration.md).

## Set the processes

**Preset** (**Quick**, **Balanced** or **Thorough**) sets the settings for all and which processes
run. Own settings of a group, target or stack stay. It does not lock anything. Once values differ,
the chooser says so, such as "Balanced, changed", with the differences in its tooltip.

Each process has its page, with a switch for the whole process:

[Cosmetic Correction](../procedures/cosmetic_correction.md),
[Debayer](../procedures/debayer.md), [Star Alignment](../procedures/star_alignment.md),
[Frame Review](../procedures/frame_review.md),
[Local Normalisation](../procedures/local_normalisation.md),
[Integration](../procedures/integration.md),
[Drizzle Integration](../procedures/drizzle_integration.md),
[Combine Channels](../procedures/channels.md) and [Plate Solve](../procedures/plate_solve.md).

**Settings for** chooses all, or one group, target or stack. A value set for one of them is its own
setting and is marked by a filled diamond; its menu sets it as for all, and **All as for All** takes
all own settings of that one away. **Keep as Icon** keeps the settings shown as a process icon, and
an icon dropped on the window sets them. **Reset Page** sets the page's settings back to those of
the preset and takes its own settings away.

## Check before you run

**Check** shows the room the run needs and the room free on the drive, and lists **Problems**,
**Warnings** and **Notes**. A double-click or Enter goes to the place a finding is about. **Run** is
enabled only when nothing stands against the run. Check inspects earlier runs in the output folder in
the background.

## Run

The page **Run** says what to do with existing results (**Fail**, **Replace** or **Skip**), which
intermediate files to keep, and the format of the results. The run uses the device of the **Device**
menu. The steps are listed with their frames, state and time, and you can read the report of the
chosen step. **Copy Report**, **Show Output Folder** and **Open Results** are there too. The output
folder stays fixed once the run has started preparing.

- **Cancel** stops the step that is running as soon as it can, and the run with it. The new files of
  that step and the intermediate files that would not be kept are removed; the results of finished
  steps and the logs stay. **Resume** makes the stopped step and the steps not done yet, and makes
  removed intermediate files again where they are needed. Closing the window while it runs
  asks whether to cancel the run; **Keep Running** leaves it open.
- **Resume** goes on with the last run into the output folder, when it was cancelled, failed or did not end.
- With **Review before integrating** switched on for Frame Review, the run stops after the lights are
  aligned and measured, and [Frame Review](../procedures/frame_review.md) opens on the lights of the
  first stack, where you can leave some out. If it shows other frames, it asks first. **Review...**
  opens it on the stack chosen beside it; **Continue** goes on.

Check what a step wrote before you rely on the stack: the report of each step, and the integrated
images with [Display Stretch](../procedures/display_stretch.md) or
[Auto Stretch](../processes/auto_stretch.md).

## Keep an arrangement

The frames, choices and settings together are the arrangement. **Save...** writes it to a file and
**Load...** reads it. Loading `logs/arrangement.json` from a run's output folder that still has its
`logs` opens that run, with Existing results set to Skip. The window also keeps it and brings it
back when you open it again. If the arrangement in the window is not saved in a file as it is, loading another asks
first. An arrangement of the earlier window is refused. The command line reads
the same file with `starbench-cli preprocess`, see [Command line](../cli.md).

## One step at a time

If you want to look at each result before the next step, use the windows under **Process ›
Preprocessing**: Frame Review, Calibration, Cosmetic Correction, Line Pattern Removal, Debayer, Star
Alignment, Local Normalisation, Integration and Drizzle Integration. Masters are made with
**Make...** beside the master fields of Calibration. Plate Solve is under **Process › Astrometry**,
and channels are combined with **File › Channels**. [Line Pattern
Removal](../processes/line_pattern_removal.md) has its own page; the others are linked above.

### Open images instead of files

The lists of frames in these windows, except that of Drizzle Integration, take open images with
**Add Open Images...**, and the results can then become new images. The four masters of Calibration,
the reference file of Local Normalisation and the reference of Star Alignment can also be an open
image. **Choose...** lists the open images; Star Alignment has **Reference: Open image** and a box
of them. The run takes the image as it is when it starts, with its layers composed and its header,
directly from memory, and names the image in its report and in the header of its results. A closed
image is shown as "(not open)", and the run is refused until it is open again or you choose another.

The Preprocessing window itself takes files only.

## See also

- [Preprocessing](../procedures/preprocess.md)
- [Frame review](../procedures/frame_review.md)
