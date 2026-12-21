<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Assistants

This page holds text moved from the former documentation and is not rewritten yet.

## What an assistant can do

<!-- MOVED FROM README.md 1129-1164 -->

### Assistants (MCP)

An AI assistant on your computer can drive Starbench through its MCP server (Model Context
Protocol, revision 2026-07-28, and 2025-11-25 and 2025-06-18 for clients that start with
`initialize`): it can open, look at, measure, process, undo, save, export (PNG and JPEG) and
close images, make,
change and look at their selections, list, change, flatten and merge their layers, including
adjustment layers, paint on them with the brush, the eraser, the clone stamp, gradients and
fills, move, scale, rotate and flip them, select similar pixels as the magic wand does, plate
solve them, read and edit their header keywords, correct the defective pixels of frame files
and debayer them into a folder, align frame files by their stars into a folder, normalise
registered frames locally, integrate them into a new image, drizzle the frames of a registration
record into a file, run preprocessing from raw frames to stacks
([details](../procedures/preprocess.md)), measure their stars and judge tilt, curvature and
elongation, read the
values along a line and across it, make new images with Pixel Math, LRGB Combination, dual-band
separation and Join Fields or combine one-channel images into a colour image, keep the part a
process takes out (such as the stars of a star removal) as a layer or an image, and rename and
duplicate images, which it can name by their names. Every answer that opens images names them by
id and name, and the server answers in English whatever language the program shows. It sees what
runs on a busy image (since when, on which device, who started it) and can stop it with
`cancel_step`, as Cancel in its window does, whoever started it; a step goes on when the
assistant only stops waiting for its answer, and its result lands in the history. A long step
(an external tool on a large image, a large save) can be started in the background: the call
answers at once, the assistant follows the step's progress and fetches the call's full answer
afterwards with `step_result`, which also gives the answer of a call it stopped waiting for.
Use `combine_frames` to make a master from raw bias, dark or flat frames. This and other file
operations such as `integrate_frames` and `preprocessing_run` also accept `background: true`.
They return a `run_id` for `run_result` and `cancel_run`. The server keeps the last 16 completed
file runs until it stops.
The server is
off until you tick "Let assistants drive Starbench" in Edit › Settings, or start
`starbench --mcp` (`--mcp-port <port>` for another port than 7827). The dialog hides the access
key in both fields until you tick "Show access key". Both Copy buttons include the full key.
The client setup gives the assistant's MCP settings for a server of type
`http` at `http://127.0.0.1:7827/mcp` with the header `Authorization: Bearer <key>`.

## Security

<!-- MOVED FROM README.md 1166-1170 -->

The server listens only on this computer's loopback addresses. It checks the host and port,
rejects web origins outside loopback and requires an access key. Keep it like a password.
A client with the key can read images, edit them and overwrite files. Undoing edits in the
workspace cannot retract a shared image or restore a file overwritten on disk. The status bar
shows connected assistants. See [Privacy and support](../privacy.md) for key renewal and logs.

## Switching the server on

<!-- MOVED FROM docs/architecture.md 14860-14868 -->

### MCP server

The graphical program has a server for the Model Context Protocol (MCP), through which an AI
assistant on the same computer drives what the user has open: it opens, looks at, measures,
changes, saves and closes images. It belongs to the running program, not to the engine, and is off
unless the user switches it on: in Edit › Settings ("Let assistants drive Starbench", stored), or
for one run with `--mcp` or `--mcp-port <port>` (0: a port the system chooses). The port is 7827
unless the settings choose another; when it is taken, the console and the terminal say so and
the server does not run.

## The user stays in charge

<!-- MOVED FROM docs/architecture.md 14979-14984 -->

**The user stays in charge.** Every call is written to the console in plain words: who (as the
client names itself), what, on which image, and refusals with their reason. Changes go through
the image's session like the user's own steps: they are steps of the history that the user can
undo, they are refused while a step runs on the image, and their errors are the session's own
messages. While an assistant is connected (it made a request in the last minute, or a call of it
runs), the status bar says so; otherwise it shows the port while the server runs.

## Preprocessing

<!-- MOVED FROM docs/preprocessing.md 406-417 -->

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
