<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Assistants

An AI assistant on your computer can work with the images you have open in Starbench, through a
server for the Model Context Protocol (MCP) in the graphical program. You set it up in **Edit ›
Settings... › Assistants**.

## Switching the server on

The graphical program has a server for the Model Context Protocol (MCP), through which an AI
assistant on the same computer drives what the user has open: it opens, looks at, measures,
changes, saves and closes images. It belongs to the running program, not to the engine, and is off
unless the user switches it on: in Edit › Settings ("Let assistants drive Starbench", stored), or
for one run with `--mcp` or `--mcp-port <port>` (0: a port the system chooses). The port is 7827
unless the settings choose another; when it is taken, the console and the terminal say so and
the server does not run.

The server is
off until you tick "Let assistants drive Starbench" in Edit › Settings, or start
`starbench --mcp` (`--mcp-port <port>` for another port than 7827). The dialog hides the access
key in both fields until you tick "Show access key". Both Copy buttons include the full key.
The client setup gives the assistant's MCP settings for a server of type
`http` at `http://127.0.0.1:7827/mcp` with the header `Authorization: Bearer <key>`.

The server speaks MCP revision 2026-07-28, and 2025-11-25 and 2025-06-18 for clients that start
with `initialize`.

## The Assistants tab

The tab has one group, **Assistants (MCP)**:

| Control | What it does |
|---|---|
| Let assistants drive Starbench | Switches the server on or off |
| Port | The port, 1024 to 65535 |
| Access key | The key a client needs. **Show access key** shows it, **Copy** copies it. **New Key** makes another, which applies at **OK** |
| Client setup | The settings for the assistant, as JSON, with **Copy** |

A line below says whether the server is running, at which address, and whether an assistant is
connected, or why it could not start. When the port is in use by another program, choose another
here or with `--mcp-port`.

## What an assistant can do

An assistant works on the images you have open, which it names by id or name. It can:

- open, look at, save, export (PNG and JPEG), rename, duplicate and close images;
- run processes, keep the part a process takes out (such as the stars) as a layer or an image, and
  undo and redo their steps;
- make and change selections;
- work with layers, including adjustment layers and masks, and paint, clone, fill and transform;
- read statistics, sample values, line profiles and header keywords, and edit the keywords;
- measure stars and judge the illumination, and plate solve;
- combine channels, and match and join the fields of a mosaic;
- preprocess frame files: make masters, calibrate, correct defective pixels, debayer, align,
  normalise, integrate and drizzle them, or run preprocessing as a whole (see
  [Preprocessing](../procedures/preprocess.md)).

The server answers in English whatever language the program shows.

A long step can be started in the background. The call answers at once, the assistant follows the
progress and fetches the full answer with `step_result`, also that of a call it stopped waiting for.
Operations on files, such as `combine_frames` (which makes a master from raw bias, dark or flat
frames), `integrate_frames` and `preprocessing_run`, can run in the background with
`background: true`: they then return a `run_id` for `run_result` and `cancel_run`. The server keeps
the last 16 completed file runs until it stops.

The assistant sees what runs on a busy image (since when, on which device, who started it) and can
stop it with `cancel_step`, as **Cancel** in the window does, whoever started it. A step goes on when
the assistant only stops waiting for its answer, and its result is added to the history. It stops
when the assistant cancels the call. In revision 2026-07-28 of the protocol, closing the connection
before the answer cancels the call too. A step started in the background goes on.

## Preprocessing

`preprocessing_arrangement` makes or changes an arrangement of preprocessing, and
`preprocessing_check` returns its plan.
`preprocessing_run` runs it on the device of the Device menu, with the
star catalogue as the program's Plate Solve uses it, can be cancelled, and returns the report with
`runnable`, `cancelled`, `seconds`, `waiting` (empty: it does not stop for the review), `log`,
`device_note` and `catalogue_note`; it refuses an arrangement whose check finds a problem.

The open images are not touched.

## You stay in charge

- The console says in plain words what an assistant does: who (as the client names itself), what and
  on which image, and a refusal with its reason. An assistant can ask again and again whether a file
  run in the background has ended (`run_result`): the console shows its first question and the one
  that brings the answer.
- A change to an open image is a step of its history, which you can undo. Showing or hiding a layer,
  switching a mask off or on and choosing the active layer are not steps. It is refused while a step
  runs on that image.
- The status bar shows the port while the server runs, and the name of the assistant while one is
  connected (it made a request in the last minute, or one of its calls is running).

## Security

The server listens only on this computer's loopback addresses. It checks the host and port,
rejects web origins outside loopback and requires an access key. Keep it like a password.
A client with the key can read images, edit them and overwrite files. Undoing edits in the
workspace cannot retract a shared image or restore a file overwritten on disk. The status bar
shows connected assistants. See [Privacy and support](../privacy.md) for key renewal and logs.

## See also

- [Settings](settings.md)
- [Command line](../cli.md)
