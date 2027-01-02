<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Python

The package `starbench` gives Python the engine of Starbench: images as numpy arrays, every
process, documents with layers and history, the frame operations and the star catalogue. It does
not drive the program's window. This page lists what the package offers; `help()` of a class or
function has the full text of each argument. Give optional arguments by name. What a process computes and what its parameters mean
is on its page under [processes](processes/README.md), and the steps of several frames are under
[procedures](procedures/README.md).

## Import

The build directory contains the package `starbench`, ready to import: put `<build>/python` on
`PYTHONPATH` (for the `dev` preset, `build/dev/python`). Nothing is installed. The package needs
numpy.

The CMake option `STARBENCH_WITH_PYTHON` (on by default) builds it; see
[Building](developer/building.md). `starbench.__version__` is the version of the engine.

```python
import starbench

image = starbench.load_image("input.xisf")
for channel in starbench.image_statistics(image):
    print(f"median {channel.median:.5f}, MAD {channel.mad:.5f}")

starbench.auto_stretch(image, background_target=0.2)
samples = image.samples  # numpy float32 array (channels, height, width), no copy
print(samples.shape, samples.mean())

starbench.save_image(image, "output.tif", samples="u16")
starbench.save_image(image, "output.jpg", quality=92, longest_side=2048)
```

## Images

An `Image` holds 32-bit floating-point samples, nominally 0 to 1 (values outside and NaN are
kept), header keywords, an ICC profile and, from an XISF file that has one, a display function.

| Member | What it is |
|---|---|
| `Image(array)` | A new image from an array of shape (height, width) or (channels, height, width) of any integer or floating-point dtype, converted to float32 and copied |
| `width`, `height`, `channels` | The size; `channels` is 1 for mono and 3 for colour |
| `shape` | (channels, height, width) |
| `samples` | A writable numpy view of the memory, without a copy: channel after channel, rows from the top, pixels from the left. It stays valid when the image is deleted |
| `keywords` | The header keywords as a new list of `Keyword`; assign a list of `Keyword` objects or tuples (name, value) or (name, value, comment) to replace them |
| `icc_profile` | `bytes`, `b""` for none. `colour_profile(image)` says what it means |
| `display_function` | A `DisplayFunction` or `None`; how the image is meant to be shown. It never changes the samples, processes do not change it, and XISF saves it |
| `copy()` | An independent copy |

`Keyword(name, value=None, comment="")` has the value `None`, a `bool`, an `int`, a `float` or a
`str`. `DisplayFunction(*, m, s, h, l, r, name="")` takes four values for each of `m`, `s`, `h`,
`l` and `r` (red or grey, green, blue, lightness); the defaults are the identity.

After a process, a view taken before shows the result if the size stayed the same; otherwise it
keeps the samples from before.

### Files and headers

| Call | Returns and raises |
|---|---|
| `load_image(path, *, as_stored=False, image=None)` | The `Image` of a FITS, XISF, TIFF or camera raw file. Integer samples are divided by the largest number of the unsigned type of their size; signed ones can give negative samples. Floating-point samples stored as data numbers (more than half of the finite samples above 1) are divided by 65535 with a `UserWarning`; `as_stored=True` keeps them. `image` is an index from 0 or an id (`IndexError` if absent). A project loads as its composite. `BAYERPAT` of a raw colour frame names the colours [as loaded](formats/image-files.md#the-colour-pattern-of-a-raw-frame). `ImageIoError` |
| `save_image(image, path, *, samples=None, format=None, quality=None, longest_side=None, checksums=False)` | Writes FITS, XISF, TIFF, PNG or JPEG, the format from `format` or the extension. A `UserWarning` names what the format does not hold and what a replaced file held beside its image; see [Image files](formats/image-files.md#what-a-file-keeps). `ImageIoError`, also for an existing Starbench project and for an existing file with several images or tables; a failed save leaves an existing file untouched |
| `list_images(path)` | Per image of the file a dict with `index`, `id`, `width`, `height`, `channels`, `samples`, `problem` |
| `read_header(path, *, image=None)` | The keywords without the pixels |
| `file_written(path, *, image=None)` | FITS `DATE` or XISF `XISF:CreationTime` as text without time zone conversion, or `None`; `DATE-OBS` stays in the header |
| `image_properties(image_or_path)` | The typed properties Starbench holds, as dicts with `identifier`, `type`, `size`, `value`, `description` |
| `keyword_uses(name)` | (reader, purpose) tuples of what reads a keyword |
| `colour_profile(image)` | What the ICC profile of an image says, judged by its numbers: a dict with `kind` (`"srgb"`, `"convertible"` or `"not_convertible"`), `name` (`""` for none) and `reason` (why it cannot be converted, otherwise `""`). `None` without a profile or with fewer than three channels |
| `available_formats()` | The formats this build reads and writes, of `"fits"`, `"xisf"`, `"tiff"` |

`samples` of `save_image` is `"u8"`, `"u16"`, `"u32"` or `"f32"` (the default for FITS, XISF and
TIFF). Integer formats map 0 to 1 to the full range of the type and limit values outside, with a
`UserWarning` that counts them. PNG and JPEG are exports for sharing, written as File › Export
writes them: `"u8"` (PNG also `"u16"`), `quality` 1 to 100 for JPEG (default 92), `longest_side`
in pixels, no header keyword; stretch a linear image first. A colour image whose ICC profile is not sRGB
gives a `UserWarning`, which says whether `convert_to_srgb` can convert it; if so, do that on the stretched
image first. `checksums=True`, for XISF only
(`ValueError` otherwise), adds checksums to the data blocks. See
[Image files](formats/image-files.md). To edit a header, apply the process
[Image Header](processes/image_header.md):
`starbench.image_header(image, edits="set FILTER = 'Ha'\nremove AIRMASS")`.

## Processes

Every process has a function of its name. The image is positional, its parameters are keyword
arguments with their defaults, and `help(starbench.auto_stretch)` shows them.

| Call | Returns and raises |
|---|---|
| `processes()` | The `ProcessDeclaration` of every process of Starbench, as a tuple |
| `process(identifier)` | One declaration; `KeyError` if unknown |
| `apply(image, process, /, **parameters)` | The same as the process's function, by identifier or declaration. Changes the image in place and returns `None` |
| `EXECUTION_OPTIONS` | The names of the arguments below |

| Argument | Default | Meaning |
|---|---|---|
| `device` | `None` | A `GpuDevice`; `None` is the CPU. A failure of the device raises `GpuError`; only if the device runs out of memory does the CPU compute the result, with a `UserWarning` |
| `threads` | `0` | CPU threads, 0 for one per core; the result does not depend on it |
| `progress` | `None` | A callable that receives the fraction done: 0 first, values at most every 0.1 s, and 1 once the image holds the result |
| `max_tile_pixels` | `0` | On a device, the most pixels at once; 0 chooses from its memory. Dynamic Range Compression does not follow it while its planes stay on the device |
| `gpu_accuracy` | `"reference"` | `"fast"` runs the fast GPU variant of a process that has one (`declaration.fast_gpu_tolerance`), in 32-bit floating point |

Parameter values must have the declared type: a `bool` for boolean, an `int` for integer, a
`float` or an `int` for real, a `str` for choice and text, and a sequence of (x, y) pairs for point
lists. numpy scalars of these kinds count. Nothing is converted between kinds or clamped.

A process that fails, is cancelled or is interrupted with Ctrl-C leaves the image as it was. A
caution of [Gradient Removal](processes/gradient_removal.md) or
[Halo Removal](processes/halo_removal.md), and a count of samples limited to 0 to 1 by a bridge or
left outside by Pixel Math, comes as a `UserWarning` once the image holds the result.

`star_selection` and `brightness_selection` turn an image into its weights (one channel, 0 to 1),
which you can use with numpy as a mask,
`result = original + (processed - original) * weights`; the same holds for `starbench-cli apply`.
Where `processed` is NaN or infinite, this gives NaN also at weight 0.

A [script of your own](scripts.md) that you have allowed in the program runs with
`starbench.apply(image, "script_name", ...)`. `processes()` does not list scripts, and they have
no function of their name.

Its `credits` are `Credit` objects (`kind`, `work`, `program`, `author`, `licence`, `address`,
`part`, `text`). A `ProcessDeclaration` has `identifier`, `label`, `summary`, `description`, `credits`,
`keeps_size`, `every_layer`, `keeps_linearity`, `linearity_depends_on_settings`, `pointwise`, `repeatable`,
`external_tool`, `uses_catalogue`, `uses_images`, `makes_selection`, `gpu_tolerance`,
`fast_gpu_tolerance`, `parameters` and `folded_groups`. A `ParameterDeclaration` has
`identifier`, `label`, `help`, `type`, `default`, the limits (`minimum`, `minimum_positive`,
`maximum`, `maximum_length`, `minimum_count`, `maximum_count`, `x_range`, `y_range`), `step`,
`scale`, `unit`, `decimals`, `examples`, `choices` (`ChoiceOption` objects), `advanced`,
`group` and `used_when`, a `dict` that says with which values of other parameters it is used, or
`None` for one that is always used.

## Errors

| Exception | Base | Meaning |
|---|---|---|
| `ParameterError` | `ValueError` | A value or combination that is not allowed, or an unknown parameter; `parameter` and `problem` |
| `ProcessError` | `RuntimeError` | A process or run failed; the image is unchanged |
| `ImageIoError` | `OSError` | A file cannot be read or written |
| `GpuError` | `RuntimeError` | A GPU device could not do what was asked |
| `DocumentError` | `RuntimeError` | A document refused an operation; it is unchanged |
| `CatalogueError` | `RuntimeError` | Stars or catalogue files cannot be had |
| `PlateSolveError` | `RuntimeError` | No solution; `status` says why, such as `"no_match"` |

## Threads and interruption

Loading, saving, statistics, line profiles, processes, long document operations and frame runs
release the GIL, so threads can work on different images at once. Calls on one image or one document
are serialised. A progress callback that uses the image it reports on gets a `RuntimeError`, and it
should not use one that another thread is processing. External tools that use the graphics card run
one at a time, and a run waits for its turn with its image locked: a callback of the running tool
must not use the image of a run that waits behind it. Writing to a view while another thread
processes the image is a data race, as with any shared numpy array.

The progress callback is called on the calling thread. An exception from it stops the run and is
raised to the caller; on the main thread Ctrl-C raises `KeyboardInterrupt` within a fraction of a
second. An `atexit` handler cancels engine calls that daemon threads still run, waits for them and
closes the open GPU devices.

## Statistics and selections

| Call | Returns |
|---|---|
| `image_statistics(image, *, threads=0, progress=None, median=True, mad=True, average_deviation=False, biweight_midvariance=False, extreme_positions=False, noise=False, region=None, range=None, mask=None, mask_inverted=False)` | A list of `ChannelStatistics`, one per channel |
| `luminance_statistics(image, ...)` | The `ChannelStatistics` of the luminance of a colour image, same arguments |
| `grey_weights(image, *, threads=0, progress=None)` | A one-channel `Image` of weights for `Document.set_selection` |

`region` is (x, y, width, height), `range` (low, high) leaves out samples at or outside them, and
`mask` chooses pixels by their weight. A `ChannelStatistics` has `count`, `finite_count`,
`non_finite_count`, `out_of_range_count`, `minimum`, `maximum`, `mean`, `standard_deviation`,
`variance`, `median`, `mad`, `average_deviation`, `biweight_midvariance`, `noise`,
`minimum_count`, `maximum_count` (the samples equal to the extreme), `minimum_position` and
`maximum_position`. See [Statistics](procedures/statistics.md).

The following measure what a process would do, without changing the image:
`statistical_stretch_clipping(image, ...)` (a list of dicts with `subject`, `black_point`,
`clipped`, `counted`, `share`), `detail_preserving_stretch_settings(image, ...)` (a dict with
`black_point`, `midtone`, `knee`, `sky`, `noise` and more) and
`display_stretch_settings(strong=False)`, the parameters of `auto_stretch` that give the picture
of the window's display stretch.

## Line profiles

`line_profile(image, points, width=1.0, spacing=1.0, most_samples=500, cross_at=None, cross_length=...)`
reads an `Image` or an array along a line or path. Give `points` as a sequence of 2 to 1000
`(x, y)` pairs or a numpy array of shape (n, 2). The top left pixel centre is at (0.5, 0.5).
For the same samples as the [command line](cli.md#line-profile), load the file with
`as_stored=True`.

```python
image = starbench.load_image("m31.xisf", as_stored=True)
profile = starbench.line_profile(image, [(10.5, 20.5), (100.5, 20.5), (100.5, 80.5)],
                                 width=5, cross_at=90)
print(profile["distances"], profile["values"][:, 0])
print(profile["cross"]["values"][:, 0])
```

`width` (0.01 to 200 pixels) is the width averaged across the path. The step along it,
`spacing` (0.01 to 1000000 pixels), grows when needed to keep at most `most_samples` samples
(2 to 10000). `cross_at` adds a perpendicular profile at that distance from the start in pixels,
up to the end of the path and at most 1000000000. Only then can you give `cross_length`
(0.01 to 1000000 pixels, default 40). Both profiles use the same settings. See
[Line profile](procedures/line_profile.md) for how the samples are taken.

The result is a dict. `length` and `spacing` give the path length and the step used, in pixels.
`across` is the number of points read across the path at each step. The one-dimensional numpy
arrays `distances`, `x` and `y` give distances from the start and positions in pixels. The integer
array `counts` gives the number of points that contributed to each sample. `values` has shape
(samples, channels), even for a grey image. Distances, positions and values are float64. Where
the count is zero the values are NaN. `cross` is a dict of the same form or `None`.

## Documents

A `Document` is an image as a stack of layers with masks and blend modes, a selection and one
history with undo and redo, as the program shows it.

```python
import starbench

document = starbench.Document(starbench.load_image("input.xisf"))
stretch = document.add_adjustment_layer("midtone_stretch", midtone=0.15)
document.set_layer_opacity(stretch, 0.8)

document.select("star_selection")                 # select the stars of the composite
document.grow_selection(2.0)
document.invert_selection()
document.apply("wavelet_noise_reduction", layer=document.layers[0], strength=2.0)

document.select_ellipse(400, 300, 1200, 900, feather=20, combination="intersect")
document.transform_layer(document.layers[0], dx=0.5, rotation=0.25)  # also scale_x, scale_y
print([step.description for step in document.history])
document.undo()

starbench.save_image(document.flattened_image(), "output.tif", samples="u16")
```

`Document(image, *, history_storage=None)` holds one pixel layer named `Image`, a copy. Layers are
named by identifiers, integers that never come to mean another layer. Layer pixels and masks, the
selection's `samples` and `render()` are read-only numpy views without a copy that keep their
values when the document changes; images given to a document are copied. `Layer`, `Selection`,
`HistoryStep` and `Target` are snapshots:

| Type | Attributes |
|---|---|
| `Layer` | `id`, `name`, `kind`, `parent`, `visible`, `opacity`, `blend_mode`, `clipped`, `has_mask`, `mask_enabled`, `mask`, `pixels`, `process`, `parameters` |
| `Selection` | `weights`, `samples`, `inverted`, `enabled`, `weight(x, y)` |
| `Target` | `layer`, `part` |
| `HistoryStep` | `kind`, `description`, `target`, `process`, `parameters`, `selection_combination`, `kept_model`, `all_layers`, `on_selection`, `replayable` |
| `RenderStatistics` | `computed_layers`, `reused_layers`, `processed_layers`, `device_layers`, `dropped_composites` |
| `StateInfo` | `location`, `recompute_seconds`, `disk_bytes` |
| `HistoryUsage` | `memory`, `disk`, `disk_usable`, `process_directory` |
| `HistoryEvent` | `kind`, `message` |

| Area | Members |
|---|---|
| Image | `width`, `height`, `channels`, `shape`, `keywords`, `icc_profile`, `display_function`, `copy(history=True)` |
| Layers | `layer_count`, `layers`, `layer_ids`, `children(group=0)`, `layer`, `layer_at`, `position_of`, `has_layer`, `add_pixel_layer(pixels, name="Layer", position=None, blend_mode="normal", opacity=1.0, source=None, clipped=False)`, `add_adjustment_layer(process, name=None, position=None, clipped=False, mask_from_selection=False, **parameters)`, `set_adjustment_parameters`, `add_group`, `group_layer`, `group_layers`, `ungroup`, `merge_group`, `duplicate_layer`, `duplicate_layers`, `remove_layer`, `remove_layers`, `move_layer(layer, position, group=None)`, `rename_layer` |
| Layer settings | `set_layer_visible` and `set_layer_mask_enabled` (not steps), `set_layer_opacity`, `set_layer_blend_mode`, `set_layer_mask`, `remove_layer_mask`, `set_layer_clipped`, `clip_problem`, `clip_base`, `clipped_layers` |
| Target | `active_layer`, `mask_selected`, `set_active_layer(layer, mask=False)`, `target` |
| Selection | `selection`, `set_selection`, `clear_selection`, `invert_selection`, `set_selection_enabled`, `select(process, combination="replace")`, `selection_mask_image`, `selection_image`, `apply_to_selection`, `feather_selection`, `grow_selection`, `shrink_selection`, `select_rectangle`, `select_ellipse`, `select_polygon`, `select_lasso`, `select_similar` |
| Painting and moving | `paint_stroke`, `erase_stroke`, `clone_stroke`, `paint_gradient`, `fill`, `transform_layer` ([Retouching](procedures/retouching.md)) |
| Processing and merging | `apply(process, layer=None, mask=False, all_layers=False, keep_model="none", ...)`, `flatten_adjustment_layer`, `flatten_problem`, `merge_down`, `merge_down_problem`, `merge_layers`, `merge_layers_problem`, `flatten_image` |
| Composite | `render()`, `flattened_image()`, `last_render_statistics`, `render_cache_memory`, `render_cache_limit`, `drop_render_cache()` |
| History | `history`, `history_position`, `can_undo`, `can_redo`, `undo()`, `redo()`, `move_to`, `can_move_to`, `state_info`, `history_memory`, `history_disk`, `history_storage` |

`render`, `flattened_image` and the merging functions take `gpu_accuracy` too; `"fast"` computes
the adjustment layers whose fast variant may be kept
([Masked Stretch](processes/masked_stretch.md)) with it. `blend_modes()` lists the blend modes and
`blend_mode_name(identifier)` names one. `save_project(document, path, *, checksums=False)` and
`read_project(path)` write and read a document with its layers as a Starbench
[project](formats/project.md); `checksums=True` adds checksums to its data blocks.

```python
document.add_pixel_layer(stars, name="Stars", blend_mode="add", source="stars")
```

puts a separate stars image back onto the starless one as one step (`"screen"` for stretched
data). `HistoryStorage(*, memory_budget=None, directory=None, disk_budget=None,
recompute_limit=None)` sets how much memory the history may keep and a directory for the rest;
`HistoryStorage.shared()` is the one documents use unless given another. Its members are those
four settings, `usage`, `take_events()` and `wait_until_idle()`. See
[History and variants](user/history-and-variants.md).

## Frames

These read files, or take images where stated; reports are dicts. Their arguments are keywords with
the engine's names, which often differ from the options of the matching [command](cli.md); the
procedure pages list the calls, and `help()` gives every argument. A switch that the command line
turns off with `--no-...` is a boolean here, methods are given by identifiers, `memory_budget` is in
bytes and frames are counted from 0. The long ones take `threads` and `progress`.

| Call | Returns |
|---|---|
| `combine_frames(frames, ..., subtract=None, device=None)` | (image, report) of a master ([Masters](procedures/masters.md)) |
| `calibrate_frames(frames, output_directory, master_bias=None, master_dark=None, master_flat=None, ...)` | A report; writes the results. `cosmetic_correction` is a dict of the arguments of `cosmetic_correct_frames` (`master_dark=True` for the calibration's own dark) ([Calibration](procedures/calibration.md)) |
| `make_superbias(bias, ...)` | (superbias, report) |
| `make_defect_map(dark, ...)` | (map, report); give the saved map to `calibrate_frames` as `defect_map` |
| `cosmetic_correct_frames(frames, output_directory, ...)`, `cosmetic_correct_image(image, ...)` | A report, or (image, report) ([Cosmetic Correction](procedures/cosmetic_correction.md)) |
| `debayer_frames(frames, output_directory, method="rcd", pattern=None, ...)`, `debayer_image(image, ...)` | A report, or (image, report) ([Debayer](procedures/debayer.md)) |
| `measure_stars(image_or_path, faintest=5.0, largest=16.0)` | Counts, medians and a dict of numpy arrays of the stars ([Star measurement](procedures/star_measurement.md)) |
| `inspect_stars(image_or_path, profile="gaussian", beta=None, faintest=5.0, largest=16.0, grid=3)` | What the stars say about image and optics |
| `star_mosaic(image_or_path, grid=3, crop_size=256, magnify=1, reduce=1, separation=4, stretch=True)` | (image, crops) |
| `inspect_illumination(image_or_path, situation=None, flat=None, offset=None, cells=48, tolerance=2.5, dust=True, cfa_places=True, images=False)` | A report ([Field illumination](procedures/field_illumination.md)) |
| `register_frames(frames, output_directory, ...)` | A report; writes the frames, a record, or both ([Star Alignment](procedures/star_alignment.md)) |
| `align_image(reference, image, ...)` | A dict with `image` and its transformation |
| `normalise_frames_locally(frames, output_directory, ...)` | A report; writes the data files ([Local Normalisation](procedures/local_normalisation.md)) |
| `measure_star_signal(image)`, `load_local_normalisation(path)`, `apply_local_normalisation(image, data)`, `local_normalisation_path(frame, folder=None)` | A dict; a dict with `channels`; a new image; a path |
| `integrate_frames(frames, ...)` | (image, report) ([Integration](procedures/integration.md)) |
| `drizzle_frames(record, ...)` | (image, weight_map, report) ([Drizzle Integration](procedures/drizzle_integration.md)) |
| `crop_area(image)` | A dict with `rectangle`, `source`, `usable` and `parameters` for `crop` ([Common area](procedures/common_area.md)) |

The functions that read many frames take `memory_budget` in bytes (by default a quarter of the
installed memory, 2 to 32 GiB). The `pedestal` of `calibrate_frames` is a number of data numbers
or `"automatic"` (with `pedestal_limit`). Without it the pedestal is automatic, and 0 with
`clip=False`, as on the command line. `integrate_frames` returns its two rejection maps as
images in `report["low_rejection_map"]` and `report["high_rejection_map"]`. The record of
`register_frames` is relative to `output_directory`, and `transforms_only` needs one.
`combine_frames`, `register_frames` (for the resampling), `integrate_frames`,
`normalise_frames_locally` (for the reference of `best_frames`) and `drizzle_frames` (for the first
result) can use a `device`, with the same result bit for bit; where a device cannot, the CPU does the
work and `report["device_note"]` says so.

A frame that fails is treated as follows. `calibrate_frames`, `cosmetic_correct_frames`,
`debayer_frames` and `register_frames` report it in its entry's `status` and `error` and go on,
unless `stop_on_error=True`. `normalise_frames_locally` reports it in `status` and `message` and
goes on. `combine_frames` and `integrate_frames` raise `ImageIoError` or `ProcessError` for a frame
that cannot be used. `drizzle_frames` says per frame whether it was `included`, and the `reason`.

```python
stack, report = starbench.integrate_frames(registered_paths, rejection="sigma_clipping",
                                           weights="noise", reference="best")
print(report["noise_reduction"], [frame["weight"] for frame in report["frames"]])
starbench.save_image(stack, "output.xisf")

image, weights, report = starbench.drizzle_frames("registered/registration.json", scale=2)
print(report["empty_share"], [frame["included"] for frame in report["frames"]])

area = starbench.crop_area(stack)
if area["usable"]:
    starbench.apply(stack, "crop", **area["parameters"])
```

`integrate_frames` and `drizzle_frames` take `common_area_share` and `crop_to_common_area` and give
the area all frames cover as `report["common_area"]`.

## Colour channels and mosaics

Each returns new images and leaves the sources as they are.

| Call | Returns |
|---|---|
| `combine_channels(sources, weights=None, colours=None, preset=None, filters=None, names=None, space="rgb")` | A colour image ([Combine Channels](procedures/channels.md)) |
| `split_channels(image, space="rgb")`, `extract_luminance(image, kind="lightness")` | Three one-channel images; one |
| `replace_lightness(colour, luminance, strength=...)`, `lrgb_combine(red=None, green=None, blue=None, luminance=None, colour=None, parameters={})` | A colour image ([LRGB Combination](processes/lrgb_combination.md)) |
| `separate_dual_band(image, **parameters)` | A dict with `h_alpha`, `oiii` and the figures ([Dual-Band Separation](processes/dual_band_separation.md)) |
| `add_narrowband_image(image, source, hue=0.0, strength=1.0, blend="add", background="measured")` | A colour image ([Add Narrowband](processes/add_narrowband.md)) |
| `subtract_continuum(image, images, **parameters)` | A dict with `image`, `parameters` and the figures ([Continuum Subtraction](processes/continuum_subtraction.md)) |
| `pixel_math_images(image, expression, images, new_image=False)` | A new image ([Pixel Math](processes/pixel_math.md)) |
| `colour_weights(hue, strength=1.0)`, `colour_of_weights(red, green, blue)` | Weights; (hue, strength, saturation) or `None` |
| `channel_presets()`, `channel_filters()`, `colour_spaces()`, `image_filter(image)` | The choices; the filter an image's header records |
| `sky_grid(fields, orientation="north_up")` | The sky grid of plate-solved fields |
| `refine_placement(fields, grid=None, model="affine", gauge="mean", scatter="both_axes")` | Placement corrections for [Reproject to Sky Grid](processes/sky_grid_reprojection.md) |
| `match_fields(fields, gains=True, background="plane", reference=None, local=None, cache=None, online=True, transport=None)` | A dict with the corrected `fields` ([Match Fields](processes/field_match.md)) |
| `join_fields(fields, feather=200.0, noise_weights=True, seam="mean", maps=False)` | A dict with `mosaic` ([Join Fields](processes/field_join.md)) |

These functions run a process and return what it found: `fit_to_reference(image, reference,
low_limit=0.0, high_limit=0.92, clip=False, apply=True)` ([Linear Fit](processes/linear_fit.md)),
`remove_halo(image, apply=True, **parameters)` and `propose_halo_stars(image)`
([Halo Removal](processes/halo_removal.md)), and
`remove_gradient_by_reference(image, reference, apply=True, cache=None, online=True,
transport=None, **parameters)`
([Gradient Removal by Reference](processes/reference_gradient_removal.md)), whose `reference` is
an image with a solution or the name of a survey.

`convolve_with_image(image, kernel, kernel_centre="centroid", remove_background=True,
keep_brightness=True, result="as_computed")` convolves the image in place with another one as the
kernel ([Convolution](processes/convolution.md)). It takes `device` and the other options of a
process and returns nothing.

## Astrometry and the catalogue

`starbench.read_world_coordinates(image)` gives the astrometric solution in an image's header
keywords as a `starbench.WorldCoordinates` (pixel to sky and back, scale, rotation, parity) and
`starbench.write_world_coordinates` puts one there; `starbench.approximate_pointing(image)` reads
the pointing of acquisition keywords. `starbench.query_catalogue(centre, radius, limit=...)` gives
the stars of Gaia DR3 in a cone as the command line does (local catalogue, cache, then the online
services through urllib or a transport you give; `online=False` sends nothing), and
`starbench.plan_catalogue_download`, `download_catalogue`, `build_local_catalogue`,
`catalogue_coverage` and `clear_catalogue` match `download --plan`, `download`, `build`,
`coverage` and `clear-cache` (`starbench.download_catalogue(12, whole_sky=True)`,
`starbench.download_catalogue(15, centre=(83.8, -5.4), radius=3, spectra=True)`):

```python
import starbench

result = starbench.query_catalogue((83.82, -5.39), 1.0, limit=12, spectra=True, epoch=2025.1)
for star in result["stars"][:5]:
    print(star["source_id"], star["ra"], star["dec"], star["g"], star["flux"] is not None)
```

The terms of the catalogue data are on [Distribution review of bundled data](data-licences.md), what
the requests carry on [Privacy](privacy.md); [Star catalogue](procedures/star_catalogue.md) describes
the folders.

| Call | Signature after the positional arguments |
|---|---|
| `query_catalogue(centre, radius)` | `limit=12.0, count=0, epoch=None, spectra=False, local=None, cache=None, online=True, transport=None, progress=None` |
| `plan_catalogue_download(limit)`, `download_catalogue(limit)` | `whole_sky=False, centre=None, radius=None, spectra=False, spectra_limit=15.0, most_spectra=20000, folder=None, cache=None`; the download also `transport`, `progress`, `wait` |
| `build_local_catalogue(folder, centre, radius, limit)` | `spectra=False, spectra_limit=15.0, cache=None, transport=None, progress=None` |
| `catalogue_coverage(folder)`, `clear_catalogue(folder=None)` | `clear_catalogue` deletes the stars of the folder, by default the cache; given the folder of the downloaded catalogue, it deletes that |
| `local_catalogue_folder()`, `catalogue_cache_folder()` | |

`SPECTRUM_WAVELENGTHS` is the numpy array of the wavelengths, in nm, of the sampled spectra.
`urllib_transport` is the default transport. `parse_sexagesimal(text)` reads an angle written in
sexagesimal form.

A `WorldCoordinates` has `reference`, `reference_pixel`, `matrix`, `a`, `b`, `ap`, `bp`,
`pixel_to_sky(x, y)`, `sky_to_pixel(ra, dec)`, `pixel_scale`, `rotation`, `mirrored`,
`field_centre(width, height)`, `field_radius(width, height)` and
`from_pointing(centre, width, height, pixel_scale, rotation=0.0, mirrored=False)`.
`remove_world_coordinates(image)` takes a solution out of the header.

`starbench.solve(image, centre=..., scale=..., radius=2.0, order=2)` plate solves an image as
`starbench-cli solve` does (the centre and scale default to those of an earlier solution, else to
the header's; `blind="when_needed"` asks Skyshot without a centre, or without a match around it, with
`starbench.set_skyshot_index(folder)`), writes the solution
into its keywords unless `apply=False`, and returns it with the stars matched, the residual, the
blind solver if it gave the position (`blind_solver`) and
the depth of the catalogue's stars (`catalogue_depth`, `catalogue_source`);
`starbench.PlateSolveError` says why it failed, with its `status`:

```python
image = starbench.load_image("input.xisf")
solved = starbench.solve(image, centre=(83.82, -5.39), scale=1.2, online=False)
print(solved["centre"], solved["pixel_scale"], solved["rotation"], solved["rms_arcsec"])
```

The other arguments of `solve` are `focal_length`, `pixel_size`, `timeout=120.0`, `local`,
`cache`, `online=True`, `transport`, `progress`, `apply=True` and `threads=0`. `order` is 2 to 5,
or 0 for none. An earlier solution of the image gives the centre and the scale before the other
keywords of the header do. See [Plate Solve](procedures/plate_solve.md).

## Calibration and annotation

`starbench.calibrate_colour(image, **parameters)` runs Spectrophotometric Colour Calibration
with the catalogue (`local=`, `cache=`, `online=` as for `solve`), applies the fitted factors
unless `apply=False`, and returns them with the stars used and rejected, the scatter, the
warnings and every star's expected and measured colour; `result["parameters"]` applies the same
factors to another image without the catalogue. A refusal (no solution, too few stars with a
spectrum)
raises `starbench.ProcessError` with the reason:

```python
result = starbench.calibrate_colour(image, white_reference="galaxy_sb")
print(result["factors"], result["stars_used"], result["scatter"])
starbench.spectrophotometric_colour_calibration(other, **result["parameters"])
```

`starbench.calibrate_flux(image, **parameters)` runs Flux Calibration the same way: it writes the
zero points into the header unless `apply=False` and returns them per channel with their errors,
the factors in janskys, the pivot wavelengths, the sky's brightness and the stars;
`starbench.read_flux_scale(image)` reads them back from a header, or gives `None`:

```python
result = starbench.calibrate_flux(image)
print(result["zero_points"], result["sky_brightness"], starbench.read_flux_scale(image))
```

See [Spectrophotometric Colour Calibration](processes/spectrophotometric_colour_calibration.md)
and [Flux Calibration](processes/flux_calibration.md).

`starbench.download_object_catalogue()` fetches the object catalogue of Annotation (see
[Annotation](processes/annotate.md); `object_catalogue_files()` lists the files and whether they are
stored,
`install_object_catalogue_files(paths)` takes files fetched by other means), and
`starbench.annotate(image, labels="few")` annotates a solved image. `starbench.field_objects(image)`
gives the objects of its field as the text of the parameter `objects`, which keeps them with a
script; `object_catalogue_sets()` lists the further catalogues, `download_object_catalogue(sets=
["sharpless"])` fetches one, and `field_objects(image, catalogues="sharpless")`,
`field_constellations(image)` and `field_constellation_lines(image)` keep their objects, the
boundaries and the figure lines (`download_object_catalogue(sets=["constellation_lines"])`
fetches those):

```python
starbench.download_object_catalogue()
starbench.annotate(image, objects=starbench.field_objects(image), caption="off")
```

`object_catalogue_folder()` names the folder, `object_catalogue_credit(catalogues="")` gives the
credit line, and `download_object_catalogue` takes `folder`, `transport`, `progress` and `sets`.
See [Annotate](processes/annotate.md).

## Spectral curves and colour from spectra

The colour calibration from star spectra can be tried with arrays: `starbench.spectral_curves()`
lists the curves as dicts with numpy arrays (`import_spectral_curve` imports a file; with
`response="colour_sensor"` as a channel of a colour sensor, with `response="filter"` as a filter),
`starbench.synthetic_signals(wavelength, fluxes, channels, sensor=...)` gives the photon counts of
spectra in a camera's channels (the integral of F T Q lambda / (h c), with the flux F, the
transmission T of the channel, the quantum efficiency Q of the sensor and the wavelength lambda, see
[Synthetic photometry](methods/synthetic-photometry.md#the-signal-of-a-channel)),
`starbench.fit_colour(measured, expected, white)` fits the three channel factors robustly from the
measured and expected signals of stars, and `starbench.calibrate_colour_from_spectra` does all of it
on an image, from star positions and their spectra:

```python
import numpy as np
import starbench

wavelength = np.arange(336.0, 1021.0, 2.0)          # nm
fluxes = ...                                         # (n, m) F_lambda of the n stars
positions = ...                                      # (n, 2) x, y in pixels
channels = ["ideal_red", "ideal_green", "ideal_blue"]  # or your imported curves
result = starbench.calibrate_colour_from_spectra(image, positions, wavelength, fluxes, channels,
                                                 sensor="flat_qe", white="galaxy_sb")
if result["refusal"] is None:
    red, green, blue = result["factors"]
    starbench.colour_balance(image, red=red, green=green, blue=blue, keep_brightness=False)
    starbench.neutral_background(image)
else:
    print(result["refusal"])
```

The result also holds the fitted lines, the residual of every star and why stars were left out
(not found, saturated, blended, at the edge, too faint).

Further calls: `spectral_curve(identifier)`, `read_spectral_curve(path, kind, identifier="",
name="", column=2, response=None)`, `import_spectral_curve(..., replace=False, folder=None)`,
`curve_signals(spectrum, channels, sensor=None)`, `camera_suggestions(image_or_path)`,
`measure_star_fluxes(image, positions, ...)`, `spectral_curve_folder()` and
`set_spectral_curve_folder(folder)`. The optional collection of curves is fetched with
`download_spcc_database(allow_download=True)` and checked with `spcc_database_installed()`; see
[Spectral curves](procedures/spectral_curves.md) and
[Distribution review of bundled data](data-licences.md).
The colour temperature table of a user is set with `import_temperature_table(path)`, shown with
`temperature_table_status()` and removed with `reset_temperature_table()`;
`temperature_from_bp_rp(colour)` and `bp_rp_from_temperature(kelvin)` convert
([Star colour temperature](methods/star-colour-temperature.md)).

## External tools and GPU devices

`starbench.external_tools()` lists the external tools, `starbench.external_tool_status("graxpert")`
says whether its program was found, `starbench.probe_external_tool("graxpert")` also asks it for
its version, and `starbench.set_external_tool_path("graxpert", path)` sets its program
(`starbench.set_external_time_limit(seconds)` the time limit).

| Call | What it does |
|---|---|
| `external_tool_path(identifier)` | The path set, or `None` |
| `set_external_tool_discovery(on)`, `external_tool_discovery()` | Whether programs are searched on `PATH` and in the usual places |
| `external_time_limit()` | Seconds, 0 for none |
| `unavailable_reason(process)` | Why a process cannot run here, or `None` |
| `external_tool_agreement(identifier, agreement_file=None)` | The agreement of the installation (`text`, `file`, `fingerprint`, `problem`) |
| `external_tool_licence(identifier)` | Where its acceptance stands (`state`, `accepted_on`) |
| `accept_external_tool_licence(identifier, fingerprint=None, agreement_file=None)`, `withdraw_external_tool_licence(identifier)` | Records or removes the acceptance. When other terms were accepted before, `fingerprint` is required: that of the agreement that was shown |
| `set_licence_acceptance_file(file)`, `licence_acceptance_file()` | The file of acceptances, shared with the program and the command line |
| `set_skyshot_index(folder)`, `skyshot_index()` | The folder of the blind solver's index |

Which tools need an agreement and what an acceptance states is on
[External tools](user/external-tools.md) and [Licensing](licensing.md). The environment variables
`STARBENCH_<TOOL>` name programs as `set_external_tool_path` does. These calls return
`ExternalTool`, `ExternalToolStatus` (`found`, `program`, `source`, `problem`, `version`, `notes`,
`probe_problem`), `ExternalToolAgreement` and `ExternalToolLicence` objects.

`gpu_devices()` returns a `GpuDeviceList` (a sequence of `GpuDeviceInfo`, with `unusable`,
`problem` and `automatic_choice`) and never raises. `open_gpu_device(index=None,
validation="off")` returns a `GpuDevice` with `info`, `index`, `name`, `close()`, `closed` and the
use as a context manager; `validation` is meant for tests. It raises `GpuError`.

## Preprocessing

`starbench.Arrangement` and `starbench.preprocess` do the same as `starbench-cli preprocess`
([Preprocessing](procedures/preprocess.md)).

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

`preprocessing_parameters(process)` gives the parameter declarations of a step of preprocessing.

## Differences from the command line and the window

| In Python | See |
|---|---|
| Processes, `combine_frames`, `register_frames`, `integrate_frames`, `normalise_frames_locally`, `drizzle_frames` and `preprocess` take `device=None` for the CPU; nothing picks a GPU by itself. Statistics and the other frame runs have no `device` | |
| `convolution` refuses `kernel="image"`; use `convolve_with_image` | [Convolution](processes/convolution.md) |
| Broadband Star Colour has no catalogue, so it takes measured colours only | [Broadband Star Colour](processes/broadband_star_colour.md) |
| `pixel_math` refuses a formula that names other images; use `pixel_math_images` | [Pixel Math](processes/pixel_math.md) |
| `drizzle_frames` has no `local` normalisation and no `open_result` or `overwrite` | [Drizzle Integration](procedures/drizzle_integration.md) |
| Removing stars gives one result per call, not stars and starless at once | [Star Removal (StarNet)](processes/starnet_star_removal.md), [Star Removal (StarXTerminator)](processes/rc_astro_star_removal.md) |
| Statistics are given as measured, without the display factors of the window | [Statistics](procedures/statistics.md) |
| Preprocessing never stops for the review of the lights | [Frame Review](procedures/frame_review.md) |
| `integrate_frames` has `rejection_maps=True`, the command line writes maps only with `--maps` | [Integration](procedures/integration.md) |
| The brush of a document starts with 20 pixels and hardness 0.8, not as in the program | [Retouching](procedures/retouching.md) |
