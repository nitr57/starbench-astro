<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# MCP server

The server for the Model Context Protocol (MCP) belongs to the graphical program (`app/src/mcp_*`),
not to the engine. It offers a list of tools that act on the images the user has open. This page
says how the server is built, what each tool takes, how a call runs, and how to add a tool. How a
user switches the server on and connects an assistant is on the page
[Assistants](../user/assistants.md).

## Layers

Three layers in separate files, each tested alone:

| Layer | Files | What it does |
|---|---|---|
| Protocol core | `mcp_protocol.{h,cpp}` | Pure: the body and MCP headers of a POST go in, the HTTP status, headers and JSON body come out. JSON-RPC 2.0, version negotiation, header checks, sessions, errors with the codes and HTTP statuses of the specification. Knows the tools only through the interface `McpToolbox` (definitions, and a call that ends through a callback and can be cancelled). |
| HTTP transport | `mcp_http.{h,cpp}` | HTTP/1.1 on `QTcpServer`, on 127.0.0.1 and ::1 only, one endpoint `/mcp`; POST carries messages, DELETE ends a session, everything else is refused. Keep-alive and pipelined requests, `Expect: 100-continue`, limits on body (4 MiB) and header size, time limits for a request (30 s) and for an idle connection (120 s), at most 32 connections; chunked bodies are refused. |
| Tools | `mcp_tools.{h,cpp}`, `mcp_schema.{h,cpp}`, `mcp_workspace.{h,cpp}` | The tools below. They see the program only through `McpWorkspace` (the open images with their sessions, opening, closing, renaming and copying, the log, the devices, the thread pool); `MainWindowWorkspace` implements it over the main window. |

`McpServer` (`mcp_server.{h,cpp}`) puts them together over the main window, starts and stops the
server as the settings and the command line ask, and keeps the console and the status bar
informed; `McpSettings` and `McpSettingsPanel` are its stored settings and its part of the
settings dialog.

Everything lives on the GUI thread. The objects are destroyed in the order transport, protocol,
tools, because the transport calls the protocol and the protocol calls the tools
(`McpServer::~McpServer`).

## Starting and stopping

`McpServer::apply_settings` starts, restarts or stops the server. It runs when the window is built,
when `McpSettings::changed` is emitted, and from `McpServer::switch_on_for_this_run`, which `--mcp`
and `--mcp-port` call. A port of the command line goes before the stored one and is not stored; with
port 0 the system chooses one.

| Key in the settings | Meaning |
|---|---|
| `mcp/enabled` | whether the server runs; false without an entry |
| `mcp/port` | the port, 1024 or higher; 7827 without an entry (`McpSettings::default_port`) |
| `mcp/token` | the access key, 64 hexadecimal digits |

`McpHttpServer::listen` opens 127.0.0.1 and ::1 on the same port. A computer without IPv6 gets only
the first. When listening fails, `McpServer::problem` holds the reason, the console shows it, and the
settings page repeats it.

## Protocol

`McpProtocol::post` takes the body of a POST with its headers and calls `respond` with the status,
the headers and the JSON of the answer. It speaks two kinds of revisions of the specification:

| | Revision 2026-07-28 (`mcp_current_version`) | Revisions 2025-11-25 and 2025-06-18 (`mcp_session_versions`) |
|---|---|---|
| State | none: each request carries its version and the client's capabilities in `params._meta` | a session, opened with `initialize` and named by `Mcp-Session-Id` |
| Headers checked against the body | `MCP-Protocol-Version`, `Mcp-Method` and, for `tools/call`, `Mcp-Name` | `MCP-Protocol-Version` against the revision of the session, where it is sent |
| Methods | `server/discover`, `tools/list`, `tools/call` | `initialize`, `ping`, `tools/list`, `tools/call`, `notifications/initialized`, `notifications/cancelled` |
| Results | have `resultType` "complete" and name the server in `_meta` | as those revisions define them |
| A pending call is cancelled by | closing its connection | `notifications/cancelled` |
| End | nothing to end | DELETE, or the least recently used session when a 65th opens |

A client that asks for another revision in `initialize` is offered 2025-11-25. A batch of messages is
refused.

Every answer to a request is one JSON object; an accepted notification and the end of a session get
an answer without a body; the server opens no event stream, sends no progress notifications and
makes no requests of its own.

Errors of the protocol are JSON-RPC errors with the codes of the namespace `mcp_error`. A tool that
fails or refuses is no protocol error: its result has `isError` and a text that says what to change.
A tool name that is not in the list gives `invalid_params`.

## Security

**Security.** The server listens on the loopback interface only. Every request must name a loopback
host in `Host`, with the server's port if it names a port (against DNS rebinding), must have no
`Origin` or a loopback one, and must carry `Authorization: Bearer <key>` with the access key,
compared in constant time. The key is 256 random bits from the system's cryptographic generator.
Settings hides it in both the key and client setup fields until the user asks to see it. Both Copy
buttons include the full key. It is renewed on request and stored in QSettings. For file-backed
settings the application requests owner-only access. The HTTP transport reports refused host, origin
and key checks by reason only. The console logs at most one such warning a minute. Neither the
rejected header values nor the key enter this signal.

## The checks of a request

`McpHttpServer` checks the head of a request in this order and answers with the first status that
applies. The protocol sees only a request that passes all of them.

Before that, `parse` reads the head. A malformed head gets 400, another version than HTTP/1.1 or
HTTP/1.0 gets 505, and a head with `Transfer-Encoding` gets 411.

| Check | Status |
|---|---|
| The `Host` header is there | 400 |
| `Host` is `localhost`, `127.0.0.1` or `[::1]`, without a port or with the port of the server (`valid_host`) | 403 |
| `Origin`, where it is sent, is an http or https address of a loopback host | 403 |
| `Authorization` is `Bearer` with the key (`mcp_constant_time_equal`) | 401 |
| The path is `/mcp` | 404 |
| The method is POST or DELETE | 405 |
| The body has at most 4 MiB | 413 |
| A POST has a `Content-Length` | 411 |
| Its `Content-Type` is `application/json` | 415 |
| Its `Accept` header, where it is sent, allows `application/json` | 406 |

A request that is not complete within 30 seconds gets 408, a head of more than 32 KiB gets 431, and a
connection beyond the 32nd gets 503. The numbers are the fields of `McpHttpLimits`. Requests on one
connection are answered one after another; one that arrives behind a running call waits.

## How a call runs

`McpTools::call` finds the member function of the tool in its map, wraps the call in a `Call` object
and runs the function. The answer goes through `Call::finish`, once, at once or later.

- **Arguments.** Each tool reads its arguments through the class `Arguments`, which keeps the first
  problem: an unknown argument, a wrong type, a value out of range. Nothing is clamped. The
  parameters of a process go through `mcp_parameters_from`, that is through `ParameterSet::set` and
  `Process::check`, and a refusal has the engine's words.
- **Images.** `image` is the id or the name of an open image. The name is compared without regard to
  case. A text that is the name of no image finds the image whose file has that name, if there is
  exactly one. Ids start at 1 and are never given again (`MainWindowWorkspace`).
- **Steps.** A change of an image goes through its `ImageSession`, as the user's own steps do: it is
  a step of the history, it is refused while a step runs on the image, and its message is the
  session's. `follow_steps` connects the call to the session and to the step it started; cancelling
  the call stops that step only.
- **Threads.** The tools run on the GUI thread and must not block it. Steps, opening and saving run
  on worker threads through the session. The longer measurements, renders and the frame tools run on
  the thread pool of the workspace through `run_in_background` (`app/src/background.h`).
  `line_profile` and `get_sample_values` compute on the GUI thread, and `image_statistics` without
  options gives the statistics that are there already. The answer is given on the GUI thread.
- **Exceptions.** `McpTools::contain` turns an exception that escapes a tool into a failure of the
  call and an error line in the console.
- **Language.** Each call runs in a `SourceTexts` scope (`app/src/source_texts.h`), so that its
  answer is English whatever language the interface shows. The lines a tool writes to the console
  use `tr` and stay in the language of the user.
- **Opened images.** A result that opens images names them in `opened_images`, a list of `id` and
  `name`, and its text ends with a sentence about them (`with_opened_images`, `with_opened_text`).

### Device and accuracy

`apply_process` and `make_selection` take `device`: `cpu`, `gpu`, or without it the device of the
Device menu. The `device` of the result names the device that computed the process, which is the CPU
where the process has no implementation for a GPU device or leaves these parameters to the CPU
(`Process::computes_on_gpu`). For a process that runs an outside program, `tool_device` says `cpu`,
`gpu` or `tool_chooses` instead, and `device` is null unless it is the CPU.

`accuracy` is `reference` unless the call asks for `fast`. With `fast`, a process whose declaration
says that its fast variant may be kept (`may_be_kept` of `fast_gpu`) is computed with that variant
if the device is a GPU device, and the image keeps the result. The other processes are computed with
the reference in both cases. What the two paths promise is on the page
[GPU exactness](../methods/gpu-exactness.md).

### The console

A tool writes what it does to the console, with the client as it names itself (`who`) and the image.
`McpTools::refuse` writes a warning with the tool and the reason, and answers with the same reason.
Every call has a line, with one exception: `run_result` writes the first question of a client for a
run and each question that brings the answer, not those that repeat while the run goes on. A tool that
works on files writes a second line when it has ended, with the client; the lines of the reports of
`integrate_frames`, `register_frames` and `drizzle_frames` follow that line without it. A wrong
`background` of a file tool and an unknown tool are written as refusals. `McpProtocol` answers an
unknown tool itself and tells the tools of it (`McpToolbox::unknown_tool`). A request that is no
well-formed call of a tool has no line.

`McpServer` adds lines when the server starts, stops or cannot start, when an assistant connects,
and when the transport refuses a request. The label in the status bar shows the port, or the names
of the assistants that made a request in the last 60 seconds (`McpServer::presence`). While a call
runs, no name is taken away.

## Calls that take long

The server sets no time limit on a call. A call stops its work only when its client cancels it, in
the way of its revision (see [Protocol](#protocol)). When a client only stops waiting, its step runs
on and its result becomes a step of the history. The comment at the top of `app/src/mcp_tools.h`
gives the reason: the result is there then, which is cheaper than to do the work again.

These calls cannot be cancelled: `open_image`, `close_image`, `duplicate_image`,
`new_image_from_layer`, `combine_channels`, `join_fields`, `apply_process` with `new_image`,
`make_selection` with a mask image, `selection_as_image`, `save_image`,
`preprocessing_arrangement`, `preprocessing_check`, and those that answer at once. A client that
cancels `close_image` with `cancel_step` while it waits for the step leaves the image open.

### Steps in the background

`apply_process`, `make_selection` and `save_image` take `background`. The call then answers as soon
as its step has started, or waits for its turn on the graphics card; refusals come at once as without
it. It is refused with `new_image` and with a mask image, which run no step on the image.

Whenever a step of a call outlasts the call's function, the answer is kept when the step ends, with
`background` or without it (`McpTools::settle_running_call`). `step_result` gives it. One answer is
kept for each image. Fetching it does not drop it. It goes when the next step on the image starts or
the image closes, since its statistics and its place in the history then describe a state that is
gone. A `step_result` that waits answers with the end of the step that ran when it began, also when
the next step starts at once; `running_now` then describes that next step.

The progress of a step is asked for with `list_images` or `step_result`. The comment at the top of
`app/src/mcp_protocol.h` gives the reason: the server never opens an event stream, so it sends no
progress notifications.

`list_images` and `step_result` describe a running step with `step`:

| Field | Meaning |
|---|---|
| `text`, `started`, `seconds` | what runs, since when, for how long. `text` is null for a step of the program whose English words are not known |
| `device`, `tool_device` | where it runs |
| `started_by`, `client`, `tool` | `mcp` with the client and the tool, `program`, or `unknown` for a step without an owner |
| `can_cancel`, `cancel_asked_seconds_ago` | whether `cancel_step` can stop it, and how long ago it was asked to. A save or an export cannot be stopped once it writes |
| `progress` | the share done, 0 to 1, where the step reports it |
| `waiting_for` | the run on the graphics card it waits for: `process`, `image`, `seconds` behind that run, `total_seconds`, and `runs`, how many it waited for; or `device_memory` with `seconds` |

### File runs

The tools that work on frame files run on no open image. Ten of them take `background`
(`supports_file_run`): `combine_frames`, `make_superbias`, `calibrate_frames`,
`cosmetic_correct_frames`, `debayer_frames`, `register_frames`, `normalise_frames`,
`integrate_frames`, `drizzle_frames` and `preprocessing_run`. The call answers with a `run_id` once
its work is queued (`McpTools::detach_run`). `run_result` waits for the answer or gives the state
`running` or `stopping`; `cancel_run` asks the run to stop. The answers of the last 16 runs that
ended can be fetched again. Files that a run has already written can remain.

A frame tool answers with an error when it made no frame and at least one failed (`frame_result`).

## The tools

`make_definitions` in `app/src/mcp_tools.cpp` builds the list of the 58 tools once, when `McpTools` is
made. A definition has a name, a title, a description, an input schema and annotations such as
`readOnlyHint`. The schemas refuse arguments they do not name. The schemas of the parameters of a
process come from its declaration (`mcp_parameters_schema`), so a new process needs no code here.

The table gives the arguments; those after "optional" can be left out. Paths are absolute; only
`flat_file` of `inspect_illumination` may also be a file name. A point list is an array of pairs
`[x, y]`; as the parameter of a process it can also be a text such as `"0,0; 0.5,0.6; 1,1"`. The
descriptions in the definitions say more, and they are what an assistant reads.

| Tool | What it does |
|---|---|
| `list_images` | Lists the open images: id, name, file, size, channels, unsaved changes, the step that runs, the place in the history, the selection, the astrometric solution. No arguments. |
| `open_image` | Opens a file. `path`; optional `image`, the index or id of the image in a file of several. `file_not_read` says what of a project was not read, `colour_profile` that the image has a colour profile other than sRGB and whether it looks stretched, which `convert_to_srgb` needs. The program shows no box about it then. |
| `save_image` | Saves an image, or exports it for `.png`, `.jpg` and `.jpeg`. `image`, `path`; optional `project`, `sample_format`, `overwrite`, `checksums` (XISF only), `background`, and for exports `quality`, `longest_side`, `as_shown`. `notes` says what the format does not hold and what a replaced file held, and for an export that the image has a colour profile other than sRGB. |
| `close_image` | Closes an image. `image`; optional `discard_changes`, without which an image with unsaved changes stays open, and `cancel_step`, without which a busy one does. It waits 10 seconds for a step to end. |
| `cancel_step` | Stops the step on an image, whoever started it. `image`; optional `wait_seconds`, 10 unless given and at most 60. The state is `cancelled`, `finished`, `stopping` or `idle`. |
| `step_result` | Gives the kept answer of the last step on an image, or what runs. `image`; optional `wait_seconds`, 10 unless given and at most 60. `step_state` is `running`, `ended` or `none`. |
| `rename_image` | Renames an image, without a step. `image`, `name`. |
| `duplicate_image` | Opens a copy. `image`; optional `history`, to take the history along. |
| `image_statistics` | Statistics of each channel from every sample. `image`; optional `statistics` (`average_deviation`, `biweight_midvariance`, `noise`, `extreme_positions`), `region`, `range`, `selection`, `luminance`. |
| `image_header` | The header keywords, who reads each, the records the file writer adds, and the typed properties. `image`. |
| `edit_image_header` | Applies edits of the header as one step. `image`, `edits`, one edit on a line, as the process [Image Header](../processes/image_header.md) takes them. |
| `inspect_stars` | Measures the stars and judges the field. `image`; optional `profile`, `beta`, `grid`, `stars`. |
| `inspect_illumination` | Measures how evenly the image is illuminated. `image`; optional `situation`, `flat`, `flat_file`, `offset`, `cells`, `dust`. |
| `list_processes` | Lists the processes of the engine. No arguments. |
| `describe_process` | Describes one process. `process`; optional `detail` (`compact` or `full`), or `choices_of` with `filter` for the choices of one parameter. The compact form gives only the count of more than 12 options. |
| `apply_process` | Applies a process as a step. `process`, and `image` except for `lrgb_combination` and `field_join` with `new_image`; optional `parameters`, `device`, `accuracy`, `background`, `all_layers`, `keep_model`, `keep_removed`, `common_area`, `new_image`, `name`. |
| `make_selection` | Makes the selection with a process that makes one. `image`, `process`; optional `parameters`, `device`, `accuracy`, `background`, `combination` (`replace`, `add`, `subtract`, `intersect`), `result` (`selection` or `mask_image`). |
| `selection_as_image` | Opens the selection as a new grey image. `image`. |
| `change_selection` | Changes the selection as a step. `image`, `action` (`invert`, `clear`, `enable`, `disable`, `feather`, `grow`, `shrink`, `from_image`); optional `radius`, `source`. |
| `select_shape` | Selects a shape as a step. `image`, `shape` (`rectangle`, `ellipse`, `polygon`); optional `left`, `top`, `width`, `height`, `points`, `feather`, `combination`. |
| `history` | Lists the steps and says what the first state is. `image`. |
| `undo` | Undoes steps in one move. `image`; optional `count`, at most 100. |
| `redo` | Redoes steps in one move. `image`; optional `count`, at most 100. |
| `render_view` | Gives a PNG of the image. `image`; optional `region`, `max_size` (1024 unless given, at most 2048), `display_stretch` (`true`, `false`, `"window"`), `selection` (`none`, `tint`, `only`). A small region is enlarged by a whole factor of at most 8. A PNG of more than 8 MiB is refused (`McpTools::largest_png`). |
| `get_sample_values` | Reads samples. `image`, `x`, `y`; optional `width`, `height`, at most 16 each. |
| `line_profile` | Reads the values along a path. `image`, `points`; optional `width`, `spacing`, `most_samples`, `selection`, `cross_at`, `cross_length`. |
| `list_layers` | Lists the layers from the top. `image`. |
| `add_adjustment_layer` | Adds an adjustment layer above the active layer. A selection that is switched on becomes its mask. `image`, `process`; optional `parameters`, `name`, `clipped`. The processes are those `suits_adjustment_layer` accepts. |
| `add_group` | Adds a group, empty or around a layer. `image`; optional `name`, `layer`. |
| `add_layer_from_image` | Adds the composite of another open image as a pixel layer. `image`, `source`; optional `name`, `blend_mode`, `opacity`, `clipped`. |
| `set_mask_from_image` | Makes the grey of another open image the mask of a layer. `image`, `source`; optional `layer`. |
| `change_layer` | Does one action on a layer. `image`, `layer`, `action`, and what the action takes: `mask`, `opacity`, `blend_mode`, `name`, `index`, `parent`, `parameters`. The actions are listed below. |
| `flatten_image` | Makes one pixel layer of all layers. `image`. |
| `new_image_from_layer` | Opens the pixels of a layer or a group as a new image. `image`; optional `layer`. |
| `combine_channels` | Makes a colour image of one-channel images. `images`; optional `filters`, `preset`, `weights`, `colours`, `space`, `lightness`, `lightness_strength`, `name`. |
| `join_fields` | Joins open images on one sky grid into a new image. `images`; optional `feather`, `noise_weights`, `seam`, `maps`. |
| `match_fields` | Brings such images to one brightness and background, with a step in the history of each. `images`; optional `gains`, `background`, `reference`. |
| `paint_stroke` | Paints or erases along a path. `image`, `points`, and `value` or `erase`; optional `diameter`, `hardness`, `opacity`, `flow`. |
| `clone_stroke` | Paints with samples from elsewhere. `image`, `points`, and `offset` or `source_point`; optional `diameter`, `hardness`, `opacity`, `flow`, `source`. |
| `paint_gradient` | Paints a gradient. `image`, `start`, `end`, `start_value`, `end_value`; optional `shape`, `opacity`, `smooth`. |
| `fill` | Fills a layer or its mask. `image`, `value`; optional `opacity`. |
| `select_similar` | Selects the pixels similar to one. `image`, `x`, `y`; optional `tolerance`, `softness`, `contiguous`, `measure`, `smoothing`, `feather`, `combination`. |
| `transform_layer` | Moves, scales, rotates or flips a layer. `image`; optional `layer`, `dx`, `dy`, `scale_x`, `scale_y`, `rotation`, `pivot`, `interpolation`. |
| `plate_solve` | Finds the astrometric solution of an image from its stars and those of the Gaia DR3 catalogue about an approximate centre (from the header unless given), as Process › Astrometry › Plate Solve does, and writes it into the header keywords as one step; the pixels stay. Online services only as the settings allow. Returns the solution, the stars matched, the residual and how far the hint was off, or why none was found. |
| `combine_frames` | Makes a master of raw frames. `frames`, `output`; optional `subtract`, `overscan`, `normalisation`, `overwrite`, `background`, and the parameters of `masters_declaration`. |
| `make_superbias` | Writes a model of a master bias. `master_bias`, `output`; optional `columns`, `rows`, `transform`, `layers`, `exclude_large_scale`, `trim`, `overwrite`, `background`. |
| `calibrate_frames` | Calibrates light frames into a folder. The arguments are listed below. |
| `cosmetic_correct_frames` | Replaces defective pixels of frames into a folder. The arguments are listed below. |
| `debayer_frames` | Makes colour images of raw colour frames. `frames`, `folder`; optional `method`, `pattern`, `output`, `measure_noise`, `suffix`, `format`, `sample_format`, `overwrite`, `stop_on_error`, `background`. |
| `register_frames` | Aligns frames by their stars; the device of the Device menu resamples them, and the result has `device`, `device_frames` and `device_note`. `frames`, `folder`; optional `reference`, `suffix`, `stop_on_error`, `background`, and the other parameters of `star_alignment_source_declaration` except `reference_image`. |
| `normalise_frames` | Writes the local normalisation data of registered frames; the device of the Device menu combines the reference of `best_frames`. The arguments are listed below. |
| `integrate_frames` | Integrates registered frames and opens the result with its rejection maps. The arguments are listed below. |
| `drizzle_frames` | Drizzles the frames of a registration record; the device of the Device menu combines the first result. `record`, `output`; optional `weight_map_file`, `weight_keyword`, `background`, and the parameters of `drizzle_source_declaration` except `open_result`. |
| `preprocessing_arrangement` | Makes or changes an arrangement and gives its plan. The arguments are listed below. |
| `preprocessing_check` | Plans an arrangement and gives the findings. `arrangement` or `resume`; optional `left_out`, `taken_back`. |
| `preprocessing_run` | Runs an arrangement on the device of the Device menu. `arrangement` or `resume`; optional `left_out`, `taken_back`, `background`. |
| `run_result` | Gives the answer of a file run, or its state. `run_id`; optional `wait_seconds`, 10 unless given and at most 60; 0 does not wait. |
| `cancel_run` | Asks a file run to stop. `run_id`. |

**`plate_solve`** takes `image`, and optional `ra`, `dec`, `pixel_scale`, `search_radius`,
`distortion_order` and `blind` (`when_needed`, `always`, `off`).

**`change_layer`** has these actions (`layer_actions`): `set_active`, `show`, `hide`, `disable_mask`,
`enable_mask`, `set_opacity`, `set_blend_mode`, `rename`, `move`, `remove`, `duplicate`,
`add_mask_from_selection`, `add_mask_showing_all`, `invert_mask`, `remove_mask`, `set_parameters`,
`flatten`, `merge_down`, `ungroup`, `merge_group`, `clip` and `release`. The first five are no steps of
the history. An argument that belongs to another action is refused.

**`apply_process`** refuses combinations that say two things at once: `all_layers`, `keep_model`,
`keep_removed`, `common_area` and `new_image` with each other, `device` or `accuracy` `fast` with
`new_image`, and `name` without `new_image`. Only `pixel_math`, `lrgb_combination`,
`dual_band_separation` and `field_join` take `new_image` (`ChannelCommands::makes_new_images`), and
only `crop` takes `common_area`. `keep_removed` needs a process that takes a part out with these
parameters (`Process::takes_out`), `keep_model` one that fits a model (`Process::fitted_model`), and
both need the pixels of a layer as the target. A process that always acts on every layer
(`ProcessDeclaration::every_layer`, `convert_to_srgb`) does so with and without `all_layers`. A process
whose outside program `licence_pending` reports is refused.

What a process measured comes back under a name of its own, such as `found` for `linear_fit` or
`halo` for `halo_removal`: `run_process` looks at the type of the findings of the step and turns it
into JSON.

### The arguments of the frame tools

`calibrate_frames`: `lights` and `folder`; optional `master_bias`, `master_dark`, `master_flat`,
`master_flat_dark`, `defect_map`, `dark_includes_bias`, `detect_dark_bias`, `dark_scaling`,
`scale_dark`, `dark_optimisation_threshold`, `dark_optimisation_window`, `overscan`,
`flat_normalisation`, `flat_trim`, `minimum_flat`, `input_pedestal`, `input_pedestal_keyword`,
`input_pedestal_value`, `output_pedestal_mode`, `output_pedestal`, `automatic_pedestal_limit`, `clip`,
`detect_data_numbers`, `skip_empty_frames`, `measure_noise`, `detect_defects`, `series_defects`,
`cosmetic_correction`, `suffix`, `format`, `sample_format`, `existing`, `overwrite`, `stop_on_error`
and `background`. `cosmetic_correction` is an object with `from_master_dark`, `dark_hot_sigma`,
`dark_cold_sigma`, `dark_hot_level`, `dark_column_sigma`, `defect_map`, `defect_list`, `detect`,
`series`, `hot_sigma`, `cold_sigma`, `star_fwhm`, `cfa_star_test` and `neighbours`
(`read_calibration_cosmetic`).

`cosmetic_correct_frames`: `frames` and `folder`; optional `master_dark`, `dark_hot_sigma`,
`dark_cold_sigma`, `dark_hot_level`, `dark_column_sigma`, `defect_map`, `defect_list`, `detect`,
`series`, `hot_sigma`, `cold_sigma`, `star_fwhm`, `cfa_star_test`, `neighbours`, `line_pattern`,
`suffix`, `format`, `sample_format`, `overwrite`, `stop_on_error` and `background`. `line_pattern` is
an object with `lines`, `partial`, `partial_limit`, `pieces`, `protection`, `background_scale` and
`per_colour`.

`normalise_frames`: `frames` and `folder`; optional `scale`, `samples_per_scale`, `match_brightness`,
`outlier_rejection`, `frame_threshold`, `reference_threshold`, `lowest_usable`, `highest_usable`,
`hot_pixel_radius`, `fill_spacing`, `faintest_star_snr`, `rejection_limit`, `growth`, `most_stars`,
`saturation_level`, `least_stars`, `unmeasured_scale`, `reference`, `reference_frames`,
`reference_criterion`, `reference_output`, `normalised_frames`, `normalised_suffix`, `truncate`,
`overwrite` and `background`.

`integrate_frames`: `frames`; optional `combination`, `normalisation`, `rejection_normalisation`,
`scale_estimator`, `weights`, `weight_keyword`, `weight_formula`, `minimum_weight`,
`weight_overshoot`, `weight_overshoot_limit`, `reference` (an index or `"best"`), `rejection`,
`sigma_low`, `sigma_high`, `min_max_low`, `min_max_high`, `percentile_low`, `percentile_high`,
`clip_low`, `clip_high`, `sensor_gain`, `sensor_gain_from_header`, `sensor_read_noise`, `sensor_scale_noise`,
`sensor_full_scale`, `winsorisation_cutoff`, `linear_fit_low`, `linear_fit_high`, `esd_outliers`,
`esd_significance`, `esd_low_relaxation`, `large_scale`, `large_scale_low_layers`,
`large_scale_low_growth`, `large_scale_high_layers`, `large_scale_high_growth`, `range_low`,
`range_high`, `rejection_maps`, `map_range_rejection`, `evaluate_noise`, `common_area_share`,
`crop_to_common_area`, `region`, `local_normalisation`, `local_rejection`, `local_output`,
`local_fallback` and `background`.

`preprocessing_arrangement`: all optional. `arrangement` is the arrangement to start from, as the path
of a file or as the object such a file holds; without it the tool starts a new one. `frames`,
`output_folder`, `preset`, `settings` (objects of `process`, `parameter`, `value` and `scope`),
`switches` (objects of `process`, `on` and `scope`), `existing`, `intermediate`, `memory`, `format`,
`compare_content`, `left_out` and `taken_back` change it. `file` writes it to a file, over an existing
one only with `replace_file`. The answer holds the arrangement and its plan.

`preprocessing_check` and `preprocessing_run` take the arrangement, or with `resume` the output folder
of an earlier run. The report of a run has `runnable`, `cancelled`, `seconds`, `waiting`, `log`,
`device_note` and `catalogue_note` beside the steps (`run_report_json`). A run whose check finds a
problem is refused with the findings and writes nothing. What the settings mean is on the pages of the
[procedures](../procedures/README.md).

## How to add a tool

A new process needs no tool: it appears in `list_processes`, `describe_process` and `apply_process`
from its declaration. For anything else:

1. Add the definition to `make_definitions` in `app/src/mcp_tools.cpp`, with `tool`, `object_schema`
   and `annotations`. Name every argument, its range and its default in the schema.
2. Declare a member function that takes a `Call&` in `app/src/mcp_tools.h`, say in the comment at the
   top of that file what the tool does, and enter the function in the map `tools_` in the
   constructor.
3. In the function, read the arguments with `Arguments`, first `only` with the same names as the
   schema. Answer every problem with `refuse`. Find the image with `image_argument`.
4. Write a line to `workspace_.log()` with `who(call.client)`, in `tr`.
5. Change an image only through its session: connect the call with `follow_steps` and set
   `call.step_running`. Run other long work with `run_in_background`, and set `call.on_cancel` if it
   can stop. A frame tool that can be cancelled and gives one answer can be added to
   `supports_file_run`.
6. What the tool needs of the program and `McpWorkspace` does not offer goes into that interface and
   into `MainWindowWorkspace`.
7. Name the tool in `McpTools::instructions` if an assistant should know of it before it reads the
   list, and add a row to the table on this page.

## Tests

| File | What it covers |
|---|---|
| `app/tests/mcp_protocol_test.cpp` | the protocol with a toolbox of its own: both kinds of revisions, headers, sessions, cancelled and abandoned calls, malformed and random messages |
| `app/tests/mcp_http_test.cpp` | the transport over real sockets: keep-alive, the checks of a request, slow clients, the limits |
| `app/tests/mcp_tools_test.cpp` | the tools without sockets, through `McpTools::call` |
| `app/tests/mcp_end_to_end_test.cpp` | the server in a main window: settings, command line, a client over HTTP |

`app/tests/mcp_tools_test.cpp` compares the names in the first column of the table above with the
definitions, so a tool without a row fails a test. It also holds the list of the names in their
order, and `app/tests/mcp_end_to_end_test.cpp` their number.

Code: `app/src/mcp_server.cpp` (`McpServer`), `app/src/mcp_http.cpp` (`McpHttpServer`),
`app/src/mcp_protocol.cpp` (`McpProtocol`), `app/src/mcp_tools.cpp` (`McpTools`, `make_definitions`),
`app/src/mcp_schema.cpp` (`mcp_parameters_schema`, `mcp_process_description`),
`app/src/mcp_workspace.cpp` (`MainWindowWorkspace`), `app/src/mcp_settings.cpp` (`McpSettings`).
