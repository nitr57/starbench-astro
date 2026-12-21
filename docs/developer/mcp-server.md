<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# MCP server

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM docs/architecture.md 14882-14914 -->

**Layers.** Three layers in separate files, each tested alone:

| Layer | Files | What it does |
|---|---|---|
| Protocol core | `mcp_protocol.{h,cpp}` | Pure: the body and MCP headers of a POST go in, the HTTP status, headers and JSON body come out. JSON-RPC 2.0, version negotiation, header checks, sessions, errors with the codes and HTTP statuses of the specification. Knows the tools only through the interface `McpToolbox` (definitions, and a call that ends through a callback and can be cancelled). |
| HTTP transport | `mcp_http.{h,cpp}` | HTTP/1.1 on `QTcpServer`, on 127.0.0.1 and ::1 only, one endpoint `/mcp`; POST carries messages, DELETE ends a session, everything else is refused. Keep-alive and pipelined requests, `Expect: 100-continue`, limits on body (4 MiB) and header size, time limits for a request (30 s) and for an idle connection (120 s), at most 32 connections; chunked bodies are refused. |
| Tools | `mcp_tools.{h,cpp}`, `mcp_schema.{h,cpp}`, `mcp_workspace.{h,cpp}` | The tools below. They see the program only through `McpWorkspace` (the open images with their sessions, opening, closing, renaming and copying, the log, the devices, the thread pool); `MainWindowWorkspace` implements it over the main window. |

`McpServer` (`mcp_server.{h,cpp}`) puts them together over the main window, starts and stops the
server as the settings and the command line ask, and keeps the console and the status bar
informed; `McpSettings` and `McpSettingsPanel` are its stored settings and its part of the
settings dialog.

**Security.** The server listens on the loopback interface only. Every request must name a
loopback host with the server's port in `Host` (against DNS rebinding), must have no `Origin` or
a loopback one, and must carry `Authorization: Bearer <key>` with the
access key, compared in constant time. The key is 256 random bits from the system's
cryptographic generator. Settings hides it in both the key and client setup fields until the
user asks to see it. Both Copy buttons include the full key. It is renewed on request and stored
in QSettings. For file-backed settings the application requests owner-only access. The HTTP
transport reports refused host, origin and key checks by reason only. The console logs at most
one such warning a minute. Neither the rejected header values nor the key enter this signal.

**Tools.** Input schemas are JSON Schema; those of the processes are generated from their
declarations (`mcp_schema.h`), as are the descriptions of `describe_process`. A point list is an
array of `[x, y]` pairs with the least and most number of points (`minItems`, `maxItems`) and
the ranges of x and y, or the engine's text form (`"0,0; 0.5,0.6; 1,1"`); a text is a string
with `maxLength`; both carry the declaration's examples. `describe_process` also gives their
limits, decimals, how the points are joined (`curve`, and `curve_choice` where a choice parameter
chooses the curve: its identifier and the curve of each option), and a text's reference. Results
give point lists as arrays of pairs. Arguments are checked strictly: unknown arguments, wrong
types and values out of range are refused with a text that says what to change; process
parameters are checked by the engine (`ParameterSet::set`, `Process::check`) and never clamped.

## Protocol revisions

<!-- MOVED FROM docs/architecture.md 14870-14880 -->

**Protocol revisions.** The server implements revision 2026-07-28 of the specification
(`mcp_current_version` in `mcp_protocol.h`), which is stateless: every request carries its
protocol version and the client's capabilities in `params._meta`, and the HTTP headers
`MCP-Protocol-Version`, `Mcp-Method` and, for `tools/call`, `Mcp-Name` must agree with the body.
Its methods are `server/discover`, `tools/list` and `tools/call`; every result has `resultType`
"complete" and names the server in its `_meta`. For clients that still open with `initialize`,
the server also speaks revisions 2025-11-25 and 2025-06-18 in sessions (`Mcp-Session-Id`,
`ping`, `notifications/initialized`, `notifications/cancelled`, DELETE ends a session); a client
that asks for another revision in `initialize` is offered 2025-11-25. Batches belong to none of
these revisions and are refused. Every answer is one JSON object; the server opens no event
stream, sends no progress notifications and makes no requests of its own.

## Tool table

<!-- MOVED FROM docs/architecture.md 14916-14970 -->

| Tool | What it does |
|---|---|
| `list_images` | The open images with id, name, file (null for a copy not saved yet), size, channels, unsaved changes, whether busy (and with what: `running`, and `step` with its text in English (null for a step the program started in another language whose English the session does not know), device (null where Starbench does not choose it: for an external tool `tool_device` says `cpu`, `gpu` or `tool_chooses`, as the result of `apply_process` does; the CPU for a change on the CPU of an image without adjustment layers), start, seconds, who started it (`mcp` with client and tool, or `program`), `can_cancel`, `progress` (the share of its work done, 0 to 1, as the step last reported it; absent for a save or an export), how long ago it was asked to stop, and the run it waits for), whether active, history position, for a copy the image it was copied from (and `history_copied: true` for a copy that took the history along), and `file_display_function: true` for an image whose XISF file stores a display function other than the identity (its window opened with the display stretch on), and for a copy that keeps that function for its first state (a copy of the state the file holds, or a copy with the history). Ids are given in opening order, also to images the user opens, and never twice. Every tool takes an image (`image`, and `source` of `change_selection`) by its id or by its name, compared without regard to case ("M31" for an image opened from M31.fits); a text that is no image's name finds the image whose file has that name ("M31.fits"), if only one open image has such a file. |
| `open_image`, `save_image`, `close_image` | As File › Open, Save As and Close. Paths must be absolute; opening takes `image` (an index from 0 or an id) for an XISF file of several images, opens that one alone (the first by default) and lists the file's images in its answer, and opens a Starbench project with its layers; saving float32 XISF defaults to a project for layers, a selection or an existing project (override with `project`), and a flat save of layers reports `flattened_layers` and leaves the image modified. Saving checks the folder and the extension, takes the sample format, writes into an XISF file the display function of the display stretch the image's window applies, as Save As does, and replaces an existing file only with `overwrite: true` (`background` as for `apply_process`); closing an image with unsaved changes needs `discard_changes: true`, closing a busy one `cancel_step: true`, which stops its step (a save or an export is waited for) and closes the image when the step has ended, waiting at most 10 s (an end that the program hears of only after that, its event loop busy, leaves the image open); a client that cancels the call meanwhile leaves the image open. |
| `cancel_step` | Stops the step that runs on an image, whoever started it (a call that ended or timed out, another assistant, the user in a window), as Cancel in its window does (`ImageSession::cancel_step`). Answers when the step has ended or after `wait_seconds` (10 by default, at most 60, rounded up to milliseconds; a precise timer and the deadline, so never sooner) with its state: `cancelled`, `finished` (it ended by itself first, with its outcome and its message in English where the session knows it: `StepResult::english_message`), `stopping` (asked, still running), or `idle`. Cancelling the call ends the wait, not the stop. A save or an export cannot be stopped; the call says so. Named after the steps of the instructions, of which one runs on an image at a time. |
| `step_result` | The answer of the call of this server that ran the last step on an image (Background steps, below): while a step runs, after `wait_seconds` (10 by default, at most 60, never sooner unless the step ends first) `step_state` `running` with the step as `list_images` describes it; once it has ended, `ended` with the call's own text and structured content (a failure or a cancellation as an error) and `result_of` (image, tool, client, `background`, started, ended, `fetched_before`); for a step the program or a call on several images started only its outcome, its message where it is English and who started it (with `running_now` when the next step has started); `none` when nothing runs and no answer is kept. Cancelling the call ends the wait, not the step. |
| `rename_image` | Gives an image a name of its own, by the rules of renaming in the image window; not a step, not a change. |
| `duplicate_image` | Opens a copy of an image, as File › Duplicate does, and returns its id; the copy becomes the active image. With `history` true it takes the history along, as File › Duplicate with History does. |
| `image_statistics` | The engine's exact statistics of each channel (from every sample), with `noise_sigma` = 1.4826 × MAD, `count` and `variance`; the result says it is exact. Optional `statistics` (`average_deviation`, `biweight_midvariance`, `noise`, `extreme_positions`), `region`, `range`, `selection` (the image's selection chooses the pixels) and `luminance` measure anew on the workspace's pool, as the Statistics window does; without them the statistics kept with the render are returned at once. |
| `image_header` | The header keywords of an image in file order (typed value, value text, comment, or text of a commentary record), who reads each keyword, whether it belongs to the solution, the records the FITS writer writes itself with the reasons, and the image's typed properties. |
| `edit_image_header` | Applies header edits (one per line, as the process Image Header takes them) as one step; checked first, so that a refusal names the edit and the reason and changes nothing. Returns the header after the step. |
| `inspect_stars` | The stars of the image with `profile` (`gaussian`, `moffat`) and `beta`, as Star Measurement and Aberration Inspector measure them on the workspace's pool: the summary, the zones of a `grid`, the evaluation with its findings and verdict, and the brightest `stars`, with the field names of the Python function `inspect_stars`. Changes nothing. |
| `inspect_illumination` | How evenly the image is illuminated, as Field Illumination measures it on the workspace's pool: the `situation` (`light`, `flat`, `corrected`, else from the header), with an open master `flat` for the correction test (else the one the HISTORY names next to the image file) and an open master bias or dark as `offset`, `cells` from 16 to 128 and `dust`; the parts with falloff, corners, centre and slope, the tiles, the profiles, the dust shadows, the correction test, the findings and the verdict, with the field names of the Python function `inspect_illumination`. Changes nothing. |
| `list_processes`, `describe_process` | The processes of the engine, and one with its parameters. `describe_process` is compact by default (`detail: "compact"`): per parameter its identifier, label, type, default, range or unit, the identifiers of a choice of at most 12 options (else `options_count`), the count of a text's reference and `used_when`; with `takes_out` and `fits_model`, what `keep_removed` and `keep_model` can keep. An agent's first call must not overflow its context: the full description of the processes with lists of sensors and filters runs to more than a megabyte, their compact form to a few kilobytes. `detail: "full"` adds the help texts, every option with its help, the reference, the credits and the JSON Schema; `choices_of` lists the options of one choice or the reference of one text in full, narrowed by `filter` (a text in an identifier, label, help or group, without regard to case). |
| `apply_process` | Any process of the list, with its parameters, on the CPU, the GPU device, or the device of the Device menu. The result's `device` names the device that computed the process, as the step's text and message do: the CPU for a process without a GPU implementation and where the implementation leaves the parameters to the CPU (`Process::computes_on_gpu`, Gaussian Blur beyond the kernels it smooths directly), whatever device was asked for. A process that reads other images (`linear_fit`, `lrgb_combination`, `pixel_math` with `image("name")`) reads the open images its parameters name, and the result of `linear_fit` holds what it fitted (`found`). `keep_removed` keeps the part a process takes out (the stars of a star removal) as the process window offers it: `discarded` (the default), `layer_added`, `layer_screened`, `image_added`, `image_screened`; the result's `kept_part` names the part and the layer. It is refused for a process that takes nothing out with its parameters, together with `keep_model`, and, as `keep_model` is, while the target is a mask or an adjustment layer. `new_image: true` makes new images as the windows of `pixel_math`, `lrgb_combination`, `dual_band_separation` and `field_join` do with their result "new image", with an optional `name`; the image stays as it is, and LRGB Combination and Join Fields need none. `background: true` answers as soon as the step has started, or waits for its turn on the graphics card, with `step_state` `running`, the image and the step as `list_images` describes it; `step_result` gives the call's answer afterwards (Background steps, below). Refused together with `new_image`, which makes no step on the image. |
| `make_selection` | A process that makes a selection (such as `star_selection`), with its parameters and how it combines with the selection there is (`replace`, `add`, `subtract`, `intersect`), as a step; the image's pixels do not change. With `result: "mask_image"` it opens the selection as a new grey mask image instead, without a step, and returns the new image. Takes `background` as `apply_process` does, except with a mask image. |
| `selection_as_image` | The image's selection as it acts, opened as a new grey mask image as Selection › Selection as Image does; no step. |
| `change_selection` | Invert, clear, enable, disable, feather, grow or shrink the selection (with a radius), or set it from the grey of another open image of the same size, as a step. `list_images` gives each image's selection (null, or whether it is enabled and inverted). |
| `select_shape` | A selection from a rectangle or ellipse (`left`, `top`, `width`, `height`) or a polygon (`points`, `[x, y]` pairs) in image pixels, with `feather` and `combination`, as a step, as the selection tools make it. |
| `history`, `undo`, `redo` | The steps of the image's history, and what its first state is (`Opened`, or `Copy of <name>`, either followed by ` (history of <name>)` for a copy that took the history of that image along); undo and redo of one or more steps (`count`) as one move to the state that many steps away; if the history has fewer steps or that state cannot be restored any more, to the farthest state that can be, and the result says why it stopped. |
| `render_view` | A PNG of the image or a region of it through `starbench/display.h`, with the display stretch by default (the colour channels together or each by itself as the image's window has them, `linked_channels` in the result); at most 2048 pixels on its longest side (enlarged at most 8 times) and 8 MB, returned as MCP image content. With `selection` `tint` or `only` it shows the selection as the selection overlay of the image windows does. |
| `get_sample_values` | The raw samples of a pixel or a region of at most 16 × 16 pixels. |
| `line_profile` | The values along a path of `points` (`[x, y]` in image pixels; a pixel covers [i, i+1), the centre of the top-left one is (0.5, 0.5)), every `spacing` pixels, interpolated bilinearly between pixel centres, each the mean of the points across a `width` (`starbench/line_profile.h`); at most `most_samples`, the spacing widened to keep to it. Points outside the image are not read; `selection` reads only the selected pixels. `cross_at` adds a profile of `cross_length` across the path at that distance along it, from its left to its right. Refused while the image is shown reduced. |
| `list_layers` | The layers from the top: id, name, kind (pixel, adjustment with its process and parameters, or group with the number of its layers), position from the bottom, parent (the group it is in, 0 at the top level), depth, index among the layers of its group, visibility, `mask_enabled` (false while the mask is switched off), opacity, mask, which is active, and the target processes act on (or why there is none). |
| `add_adjustment_layer` | An adjustment layer above the active layer, of a process that `suits_adjustment_layer` accepts (enum and per-process parameter schemas generated as for `apply_process`), as a step. |
| `add_group` | An empty group above the active layer, or, with `layer`, a new group around that layer at its place, with an optional `name`, as a step. |
| `add_layer_from_image` | The composite of another open image (`source`) as a pixel layer above the active layer, with an optional `name` (the source's by default), `blend_mode` (`add` for stars onto a linear starless image, `screen` onto a stretched one) and `opacity`, as one step; a source of another size, or of another pixel scale where both give one, is refused, a grey source fills every channel of a colour image, a colour source goes into a grey one as its luminance, which the result's `as_grey` says. |
| `set_mask_from_image` | The grey of another open image (`source`) of the same size as the mask of a layer (the active one by default; also an adjustment layer or a group), as Layer › Mask from Another Image does, as one step: what the source's window shows, its visible layers flattened, a colour image by its luminance, limited to 0 to 1. The mask is a copy. Returns the layers. |
| `change_layer` | One action on a layer: `set_active` (with `mask`; not a step), `show` and `hide`, `disable_mask` and `enable_mask` (not steps either; undo and redo leave visibility and the switch of a mask as they are), `set_opacity`, `rename`, `move` (to `index` among the layers of the group `parent`, 0 at the bottom; without `parent` within its own group, 0 for the top level), `remove`, `duplicate`, `add_mask_from_selection` (clears the selection in the same step), `add_mask_showing_all`, `invert_mask`, `remove_mask`, `set_parameters` (given values over those stored in the adjustment layer; one step per call), `flatten` (an adjustment layer into the pixels), `merge_down`, `ungroup`, `merge_group`; each other action is a step. Arguments of another action are refused, and so are flatten and merge down where the picture would change, with the reason. Group properties (visibility, opacity, name, mask) use the same actions as layers. |
| `flatten_image` | All layers become one pixel layer of the composite, as one step; hidden layers are dropped. |
| `combine_channels` | One-channel `images` into a new colour image, as Channels › Combine Channels does: red, green and blue in their order, a `preset` by the images' `filters` (from their headers or names, or given), `weights` per colour channel, or `colours` by hue; another colour `space`; a `lightness` image with `lightness_strength`; an optional `name`. |
| `join_fields` | Joins open images on one sky grid (put there first with `apply_process` and `sky_grid_reprojection`) into a new image, the mosaic, as the Join Fields window does with "Make a new image": a feathered mean of the fields (with `noise_weights`, weighted by their noise), or with `seam` `line` each pixel of an overlap from one field along lines where the fields agree; with `maps` also the coverage and the field index open. The fields stay as they are (section "The join"). |
| `match_fields` | Brings the fields of a mosaic on one sky grid to one brightness and background, as Match Fields does with Apply to All Fields: a step of `field_match` in each field's history, all solved together from their overlaps (gains from the stars, then a constant, plane or curved background per field), against a `reference` field, the `mean` or the star `catalogue`. |
| `new_image_from_layer` | Opens a new image of the pixels of a `layer` (the active one by default), as Layer › New Image from Layer does: a pixel layer's own samples without its mask and opacity, a group's composite over black; refused for an adjustment layer and an empty group. The image itself does not change. Returns the new image as `list_images` describes it. |
| `paint_stroke` | A stroke of the brush (`value`: a number or one per channel, a grey for a mask) or, with `erase`, of the eraser on the active layer or its mask, along `points` (`[x, y]` pairs in image pixels) with `diameter`, `hardness`, `opacity` and `flow`, as one step, as the painting tools make it. |
| `clone_stroke` | A stroke of the clone stamp on the active layer's pixels along `points` with the brush's arguments, taking from `offset` (`[dx, dy]` in whole pixels) or from `source_point` (the pixel where the first point takes from), with `source` `layer` or `image`, as one step. |
| `paint_gradient` | A linear or radial gradient from `start` to `end` (`[x, y]` in image pixels), from `start_value` to `end_value` (a number or one per channel, a grey for a mask), with `opacity` and `smooth`, on the active layer or its mask, as one step, as the Gradient tool makes it. |
| `fill` | One `value` with an `opacity` on the active layer or its mask, limited by the selection, as one step, as Layer › Fill does. |
| `select_similar` | A selection of the pixels similar to the one at `x`, `y` within `tolerance` (and `softness`), `contiguous` or everywhere, measured `as_shown` or on `samples` after a Gaussian `smoothing` (pixels, default 2), with `feather` and `combination`, as a step, as the Magic Wand makes it. |
| `transform_layer` | A move (`dx`, `dy`), scale (`scale_x`, `scale_y`, negative flips), rotation (`rotation` in degrees, clockwise) about `pivot` (the centre of the image by default) of a `layer` (the active one by default), with `interpolation` `nearest`, `bilinear`, `bicubic` or `lanczos3`, as one step, as the Move tool and Layer › Transform make it. |
| `plate_solve` | Finds the astrometric solution of an image from its stars and those of the Gaia DR3 catalogue about an approximate centre (from the header unless given), as Process › Astrometry › Plate Solve does, and writes it into the header keywords as one step; the pixels stay. Online services only as the settings allow. Returns the solution, the stars matched, the residual and how far the hint was off, or why none was found. |
| `combine_frames` | Writes a Float32 FITS or XISF master from raw frames. |
| `run_result` | Waits for a background file run or returns its saved answer by `run_id`. |
| `cancel_run` | Asks a background file run to stop by `run_id`. |
| `make_superbias` | Models a master bias file without its noise into a file (`write_superbias`), as the Make Master dialogue does: `master_bias` and `output` (absolute paths), `columns`, `rows`, `transform`, `layers`, `exclude_large_scale`, `trim`, `overwrite`. Runs on the thread pool and can be cancelled. Returns per channel the noise left out and the spreads of the patterns. |
| `calibrate_frames` | Calibrates light frame files with master files into a folder, as the Calibration window does, without opening them: `lights` and `folder` (absolute paths), `master_bias`, `master_dark`, `master_flat`, `master_flat_dark`, `defect_map`, and the engine's options under their own names, the choices as the engine's identifiers (`flat_normalisation`, `input_pedestal`, `output_pedestal_mode`), pedestals in data numbers of 16 bits; `format` (`input`, `fits`, `xisf`), `sample_format`, `suffix`, `existing` (`fail`, `replace`, `skip`; `overwrite` read where it is not given), `detect_dark_bias`, `series_defects`; `cosmetic_correction`, an object of the options of `cosmetic_correct_frames` with `from_master_dark` in place of `master_dark`. Runs on the thread pool and can be cancelled. Returns the counts (`kept` among them), the master-level warnings, the counts of the cosmetic correction's sources, what the series found (`series`) and per frame the status, result, error, dark factor, pedestals, noise, defects replaced and warnings. Its description ends with the credit of the test across the colours. |
| `cosmetic_correct_frames` | Replaces the defective pixels of frame files into a folder, as the Cosmetic Correction window does, without opening them: `frames` and `folder` (absolute paths), `master_dark` with `dark_hot_sigma`, `dark_cold_sigma`, `dark_hot_level` and `dark_column_sigma`, `defect_map`, `defect_list`, `detect` with `hot_sigma`, `cold_sigma`, `star_fwhm` (0 automatic) and `cfa_star_test`, `series` (on), `neighbours`; `format`, `sample_format`, `suffix`, `overwrite`, `stop_on_error`. Refuses a call with nothing to correct. Runs on the thread pool and can be cancelled. Returns the counts of the sources, what the series found (`series`) and per frame the status, result, error, the counts of the samples replaced, the sharpest stars kept (`star_width`) and warnings. |
| `debayer_frames` | Makes raw colour frame files into colour images in a folder, as the Debayer window does, without opening them: `frames` and `folder` (absolute paths), `method` (`rcd`, `vng`, `bilinear`, `superpixel`), `pattern` (`auto` or a Bayer pattern), `output` (`colour`, `channels`, `both`), `measure_noise`; `format`, `sample_format`, `suffix`, `overwrite`, `stop_on_error`. Runs on the thread pool and can be cancelled. Returns per frame the status, results, error, method, pattern and its source, the noise per colour and the warnings. |
| `register_frames` | Aligns frame files (absolute paths) onto a reference by their stars into a folder, as the Star Alignment window does: `frames`, `folder`, an optional `reference` path (otherwise chosen as the window does), `suffix`, `stop_on_error`, and the window's options by their identifiers (model, distortion, interpolation, ringing limit, the limits of the frame acceptance, output with or without a registration record, format, overwrite). Returns the reference and per frame its status (registered, failed, rejected, not_started), output, error, stars, FWHM, elongation, and for a registered frame the model, the matrix, the distortion model in brief, pairs, residuals, shift, rotation and scale. Changes no open image. |
| `normalise_frames` | Normalises registered frame files locally (`frames` and `folder`, absolute paths), as the Local Normalisation window does, and writes their data files into the folder: the engine's options under their own names (`scale`, `samples_per_scale`, `match_brightness`, `outlier_rejection`, the thresholds, the usable range, `hot_pixel_radius`, `fill_spacing`, the star options and `unmeasured_scale`), `reference` (`best_frames`, `best_frame` or an absolute image path), `reference_frames`, `reference_criterion` (`star_signal`, `psf_signal_weight` or `stars`), `reference_output` (an absolute FITS or XISF path), `normalised_frames`, `normalised_suffix`, `truncate`, `overwrite`. Runs on the thread pool and can be cancelled. Returns the scale, the grid, the reference and its stars, the counts, the warnings and per frame the status, message, weight (the measure of `reference_criterion`), brightness scales (at the middle) and their change across the frame (`brightness_change`), stars, offsets, outliers and files. Opens nothing. |
| `integrate_frames` | An integration of registered frame files (absolute paths) with the options of `integrate_frames` (combination, both normalisations, scale estimator, weights, `weight_overshoot` and `weight_overshoot_limit`, reference by index or `"best"`, rejection with its limits, range limits or null, maps, noise, region), as the Integration window runs it, and `local_normalisation` (`"beside"` the frames or an absolute folder of data files) with `local_rejection`, `local_output` and `local_fallback`; the result and its rejection maps open as new unsaved images. Returns their ids and the report: per frame the location, scale, noise and its source, weight, whether it overshot, whether it was used and the samples rejected; for the result the noise, its reduction, the pixels where every sample was rejected and the warnings. Writes no file and changes no open image. |
| `drizzle_frames` | Drizzles the frames of a registration record (`record`, an absolute path) into `output` (an absolute FITS or XISF path), as the Drizzle Integration window does: `weight_map_file` (by default beside the output with `_weights`), `weight_keyword`, and the window's options by their identifiers (scale, drop shrink, kernel, both normalisations, scale estimator, reference, rejection with its limits, tolerance and growing, range, weights, least weight, weight map, overwrite; not `open_result`). Returns the files, the size and channels, whether the rejection was applied and the stars' FWHM its curvature term was scaled to, per channel the share of empty output pixels and the median weight, per frame whether it was drizzled or why not, its weight, noise, rejected and dropped samples, and the warnings. Changes no open image. |
| `preprocessing_arrangement` | Makes or changes an arrangement of preprocessing (`starbench/preprocessing_arrangement.h`), as the Preprocessing window puts one together: from `arrangement` (the path of an arrangement file or its object) or a new one, `frames` (absolute paths of files and folders, or `{path, kind, master}`), `output_folder`, `preset`, `settings` (`{process, parameter, value, scope}`, the value checked with the engine's own messages) and `switches` (`{process, on, scope}`), for all or as own settings of a scope `kind:`, `group:`, `target:` or `stack:<key>`, and `existing`, `intermediate`, `memory`, `format`, `compare_content`; writes it to `file` (not over a file without `replace_file`). Returns the arrangement as its file holds it, the remarks of reading it and the plan as `preprocessing_check` gives it. |
| `preprocessing_check` | Plans an arrangement (path or object, or `resume`, an output folder whose arrangement is read with Skip) with `make_plan` and appends `system_findings` (free room, a test file written into the output folder and removed): returns `report_json` of the plan with every step waiting (room at the peak and at the end, the findings with severity, place, process and scope, the steps with their kind, scope and key, title, inputs and outputs), `runnable` and the remarks. Runs nothing. |
| `preprocessing_run` | Runs an arrangement (path or object, or `resume`, an output folder whose arrangement is read with Skip) with `run_plan` on a worker, on the GPU device of the Device menu (the CPU, with `device_note`, when it cannot be opened), with the star catalogue of Plate Solve (`McpWorkspace::star_catalogue`; `catalogue_note` when it cannot be opened), cancellable; refuses an arrangement whose check finds a problem, with the findings, and writes nothing then. Returns `run_report_json` of the plan and the step reports (state, summary, reason, warnings, failures, details, results, left-out lights, earlier, seconds) with `runnable`, `cancelled` and the lines of `run.log`, and `device_note` and `catalogue_note`. Writes masters, stacks, registration records and logs with the journal into the output folder; changes no open image. |

## Opened images and language

<!-- MOVED FROM docs/architecture.md 14972-14977 -->

Every result of a call that opens images names them in `opened_images` (`[{"id", "name"}]`, in the
order they opened) and its text ends with "Opened image 7 (M31_stars).": `open_image`,
`duplicate_image`, `selection_as_image`, `make_selection` with a mask image, `new_image_from_layer`,
`combine_channels`, `join_fields`, `integrate_frames`, and `apply_process` (empty when it opened
none). Everything the server returns is English, whatever language the interface shows (Language,
above).

## Threads and calls whose client stops waiting

<!-- MOVED FROM docs/architecture.md 14986-15035 -->

**Threads.** The protocol, the transport and the tools live on the GUI thread and never block it:
the sockets work through their signals, and a tool call that takes time (opening, a step,
saving, a render) runs on worker threads through the session or the thread pool and answers
through its callback when it has finished. Meanwhile the connection waits for its answer, and
other connections and the user's own work go on.

**Calls whose client stops waiting.** One rule: the server sets no time limit on a call, and a
call stops its work only when its client cancels it, as its revision defines cancelling. In
revision 2026-07-28 closing the connection of a pending call cancels it; in the session revisions
`notifications/cancelled` does, and a closed connection does not (as those revisions ask: a
disconnection is no cancellation). A client that only times out leaves its step running: a step
that ran for minutes (an external tool, an integration) is worth its result, which lands in the
image's history as any step's does, while doing it again after a cancellation would run into the
same time-out. Meanwhile `list_images` shows the step with its start, device, owner and whether it
can be stopped, and `cancel_step` stops it. A "The operation timed out." is the client's own
message (its HTTP request ran into its own time limit); the server never answers so. The
instructions of the server say all of this to the assistant.

**Background file runs.** `combine_frames`, `make_superbias`, `calibrate_frames`,
`cosmetic_correct_frames`,
`debayer_frames`, `register_frames`, `normalise_frames`, `integrate_frames`, `drizzle_frames`
and `preprocessing_run` accept `background: true`. After validation the server returns a
`run_id` once the worker is queued. `run_result` waits up to `wait_seconds` (0 to poll, 10 by
default, at most 60). Its `run_state` is `running`, `stopping` or `ended`. The last 16 completed
runs retain their full answers, including errors, for repeated retrieval while the server runs.
Cancelling a wait leaves the worker running. `cancel_run` requests cancellation by `run_id`.
Files already written can remain.

**Background steps.** `apply_process`, `make_selection` and `save_image` take `background:
true`: the call answers as soon as its step has started on the image (or waits for its turn on
the graphics card), with the image, what runs and how to follow it, and the request is no
pending call any more. Refusals come at once, word for word as without it. The other tools that
run steps run short ones (layers, selections, painting, header edits, undo and redo), or no
step of one image: `new_image` and a mask image open new images, `match_fields` runs a step on
each field and `plate_solve` solves before its step. Every call
that is still running a step on an image when its tool returns has its answer kept when it ends,
with `background` or without (a call whose client stopped waiting): one answer per open image,
as large as the answer (a few kilobytes: statistics per channel, findings, messages), kept until
the next step on that image starts, whoever starts it, or the image closes. A fetch does not drop
it, since the answer to `step_result` can be lost as the first one was; the next step does, since
the answer's statistics and history position describe a state that is gone then. While a step
runs, `list_images` and `step_result` give its `progress`, the fraction the session last heard
from the work (an external tool reports what its program prints), and its text, which says what
it does at the moment where the session knows it (waiting for a run on the graphics card, reading
a state from disk). A `step_result` that waits answers with the end of the step that
ran when it began, also when the next step started at once (a process icon), with that one as
`running_now`; a step of `match_fields` is named as that call's (`started_by` `mcp`), whose own
answer covers every field, and one the program started has its message in English where the
session words it so (a process, a save, an export) or the program shows English, else none.
A save or an export cannot be stopped, and their answers say so.

## Long calls and the protocol

<!-- MOVED FROM docs/architecture.md 15037-15046; 15047-15052 segment 1 -->

**Long calls and the protocol.** The revisions the server speaks define progress notifications
(a `progressToken` in a request's `_meta`, answered with `notifications/progress`), but they can
only travel on an event stream that answers the request, which this server never opens; and a
client resets its own time limit on progress only where it chooses to, as the specification
leaves it to the client and asks it to keep a limit in any case. So progress notifications
alone would not keep a client from timing out. Revision 2025-11-25 added tasks as an
experimental part of the core (a `tools/call` augmented with `task`, `tasks/get`,
`tasks/result`, `tasks/list`, `tasks/cancel`); revision 2026-07-28 moved them into the extension
`io.modelcontextprotocol/tasks`, where the server answers a long request with a task handle
(`resultType` `task`, an id, a status, a time to live and a poll interval), which the client
polls with `tasks/get` and stops with `tasks/cancel`. `background` and `step_result` are the same
pattern in plain tools, which every client can call.
