<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Python

This page holds text moved from the former documentation and is not rewritten yet.

<!-- MOVED FROM README.md 2517-2559 -->

The build directory contains the package `starbench`, ready to import: put `<build>/python` on
`PYTHONPATH` (for the `dev` preset, `build/dev/python`). Nothing is installed. The package needs
numpy.

```python
import starbench

image = starbench.load_image("stacked.fits")
for channel in starbench.image_statistics(image):
    print(f"median {channel.median:.5f}, MAD {channel.mad:.5f}")

starbench.auto_stretch(image, background_target=0.2)
samples = image.samples  # numpy float32 array (channels, height, width), no copy
print(samples.shape, samples.mean())

starbench.save_image(image, "stretched.tif", samples="u16")
starbench.save_image(image, "stretched.jpg", quality=92, longest_side=2048)
```

`save_image` to a .png, .jpg or .jpeg file exports the image for sharing, as File › Export writes it
(`samples="u16"` for a 16-bit PNG; `help(starbench.save_image)` says what the file holds). Integer
samples that limit values outside 0 to 1 give a `UserWarning` with their counts.

Every process has a function of its name whose keyword arguments are its parameters, with their
defaults; `help(starbench.auto_stretch)` shows them. `starbench.apply(image, "auto_stretch")` does
the same by name, and `starbench.processes()` lists the declarations of all processes. Processes
change the image in place; `image.copy()` keeps the original. They take the keyword arguments
`device` (a GPU device from `starbench.open_gpu_device()`), `threads` and `progress` (a callable
that receives the fraction done), and `gpu_accuracy="fast"` for the fast variant of a process on a
GPU device (`declaration.fast_gpu_tolerance` gives its tolerance; the reference by default).
A process that fails, or is interrupted with Ctrl-C, leaves the
image as it was. `starbench.Image(array)` makes an image from a numpy array. An image keeps the
header keywords, the ICC profile and, from an XISF file, the display function of its file
(`image.display_function`, a `starbench.DisplayFunction` or `None`); saving as XISF writes it as
it is. `starbench.star_selection(image)` and `starbench.brightness_selection(image)` turn an image into
its weights (one channel, 0 to 1), which you can use with numpy as a mask, for example
`result = original + (processed - original) * weights`; the same holds for `starbench-cli apply`.
`starbench.image_statistics(image)` gives the statistics of each channel and
`starbench.luminance_statistics(image)` those of the luminance of a colour image; keyword
arguments add the statistics computed only on request (`average_deviation`,
`biweight_midvariance`, `noise`, `extreme_positions`) and choose a `region`, a `range` and a `mask`;
`minimum_count` and `maximum_count` tell how many samples equal the minimum and the maximum.
The docstring of the package (`help(starbench)`) gives the rules for views, threads and errors.

## Documents

<!-- MOVED FROM README.md 2561-2592 -->

A `starbench.Document` does with layers, masks and selections what the program does, with one
history for undo and redo:

```python
import starbench

document = starbench.Document(starbench.load_image("stacked.fits"))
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

starbench.save_image(document.flattened_image(), "result.tif", samples="u16")
```

Layers are named by identifiers (`document.layer_ids`); `document.layers` gives snapshots with
their name, kind, opacity, blend mode (`starbench.blend_modes()`), mask (and `mask_enabled`, which
`document.set_layer_mask_enabled(layer, False)` switches off without a step) and, for adjustment
layers, process and parameters. `document.add_pixel_layer(stars, name="Stars", blend_mode="add",
source="M42_stars")` puts a separate stars image back onto the starless one as one step
(`"screen"` for stretched data). Layer pixels, masks, the selection and `document.render()` are
read-only numpy arrays without a copy, valid after the document has changed; images given to a
document are copied. `starbench.HistoryStorage` sets how much memory the history may keep and a
directory for the rest.

## Frames

<!-- MOVED FROM README.md 2594-2648 -->

`starbench.register_frames(paths, folder, ...)` registers frames as `starbench-cli register`
does, with the same choices as keyword arguments, and `starbench.align_image(reference, image)`
aligns one image onto another and returns the result with its transformation.

`starbench.integrate_frames(paths, ...)` integrates registered frames as `starbench-cli
integrate` does, with the same choices as keyword arguments, and returns the image and a report:
every frame's statistics, noise and weight, the samples rejected, the noise of the result and its
reduction, and the two rejection maps as images. With `device=starbench.open_gpu_device()` the
rejection and combination run on the GPU device as well, with the same result, bit for bit:

```python
stack, report = starbench.integrate_frames(registered_paths, rejection="sigma_clipping",
                                           weights="noise", reference="best")
print(report["noise_reduction"], [frame["weight"] for frame in report["frames"]])
starbench.save_image(stack, "stack.xisf")
```

`starbench.drizzle_frames(record, ...)` drizzles the frames of a registration record as
`starbench-cli drizzle` does and returns the image, the weight map and a report:

```python
image, weights, report = starbench.drizzle_frames("registered/registration.json", scale=2)
print(report["empty_share"], [frame["included"] for frame in report["frames"]])
```

Both take `common_area_share` and `crop_to_common_area` and give the area all frames cover as
`report["common_area"]`; `starbench.crop_area(image)` gives the rectangle of a stack's record, or
of its samples without one, with crop's parameters for it:

```python
area = starbench.crop_area(stack)
if area["usable"]:
    starbench.apply(stack, "crop", **area["parameters"])
```

`starbench.Arrangement` and `starbench.preprocess` do the same as `starbench-cli preprocess`
([details](procedures/preprocess.md)):

```python
arrangement = starbench.Arrangement()
arrangement.add("night_1")
arrangement.output_folder = "out"
plan = arrangement.check()
report = starbench.preprocess(arrangement)
```

`starbench.read_header(path)` gives the header keywords of a file without its pixels,
`starbench.image_properties(image)` (or a path) the typed properties Starbench holds, and
`starbench.keyword_uses(name)` which process reads a keyword; `starbench.image_header(image,
edits="set FILTER = 'Ha'\nremove AIRMASS")` edits the header as the process does.
`starbench.file_written(path)` returns FITS `DATE` or XISF `XISF:CreationTime` as text without
time zone conversion, or `None` if absent. The exposure time keyword `DATE-OBS` stays in the header.
`starbench.list_images(path)` lists the images of a file. The functions `load_image`, `read_header`
and `file_written` take `image=` (an index or an id). `starbench.save_project(document, path)` and
`starbench.read_project(path)` write and read a document with its layers as a Starbench project.

## Astrometry and the catalogue

<!-- MOVED FROM README.md 2650-2681 -->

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

`starbench.solve(image, centre=..., scale=..., radius=2.0, order=2)` plate solves an image as
`starbench-cli solve` does (the centre and scale default to the header's; `blind="when_needed"`
asks Skyshot without a centre, with `starbench.set_skyshot_index(folder)`), writes the solution
into its keywords unless `apply=False`, and returns it with the stars matched, the residual, the
blind solver if it gave the position (`blind_solver`) and
the depth of the catalogue's stars (`catalogue_depth`, `catalogue_source`);
`starbench.PlateSolveError` says why it failed, with its `status`:

```python
image = starbench.load_image("M42.fits")
solved = starbench.solve(image, centre=(83.82, -5.39), scale=1.2, online=False)
print(solved["centre"], solved["pixel_scale"], solved["rotation"], solved["rms_arcsec"])
```

## Calibration, annotation and external tools

<!-- MOVED FROM README.md 2683-2726 -->

`starbench.calibrate_colour(image, **parameters)` runs Spectrophotometric Colour Calibration
with the catalogue (`local=`, `cache=`, `online=` as for `solve`), applies the fitted factors
unless `apply=False`, and returns them with the stars used and rejected, the scatter, the
warnings and every star's expected and measured colour; `result["parameters"]` applies the same
factors to another image without the catalogue. A refusal (no solution, too few stars with a
spectrum)
raises `starbench.ProcessError` with the reason:

```python
result = starbench.calibrate_colour(image, white_reference="galaxy_sb", local="gaia-orion")
print(result["factors"], result["stars_used"], result["scatter"])
starbench.spectrophotometric_colour_calibration(other, **result["parameters"])
```

`starbench.calibrate_flux(image, **parameters)` runs Flux Calibration the same way: it writes the
zero points into the header unless `apply=False` and returns them per channel with their errors,
the factors in janskys, the pivot wavelengths, the sky's brightness and the stars;
`starbench.read_flux_scale(image)` reads them back from a header, or gives `None`:

```python
result = starbench.calibrate_flux(image, local="gaia-orion")
print(result["zero_points"], result["sky_brightness"], starbench.read_flux_scale(image))
```

`starbench.download_object_catalogue()` fetches the object catalogue of Annotation (see
Annotation above; `object_catalogue_files()` lists the files and whether they are stored,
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

`starbench.external_tools()` lists the external tools, `starbench.external_tool_status("graxpert")`
says whether its program was found, `starbench.probe_external_tool("graxpert")` also asks it for
its version, and `starbench.set_external_tool_path("graxpert", path)` sets its program
(`starbench.set_external_time_limit(seconds)` the time limit).

## Spectra

<!-- MOVED FROM README.md 2728-2755 -->

The colour calibration from star spectra can be tried with arrays: `starbench.spectral_curves()`
lists the curves as dicts with numpy arrays (`import_spectral_curve` imports a file),
`starbench.synthetic_signals(wavelength, fluxes, channels, sensor=...)` gives the photon counts of
spectra in a camera's channels (the integral of F T Q lambda / (h c)),
`starbench.fit_colour(measured, expected, white)` fits the three channel factors robustly from
the measured and expected signals of stars, and `starbench.calibrate_colour_from_spectra` does
all of it on an image, from star positions and their spectra:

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

## Python interface

<!-- MOVED FROM docs/architecture.md 9705-9820 -->

The package `starbench` lives in `python/`: the Python files in `python/starbench` and the
extension module `starbench._engine`, compiled from `python/src` with pybind11 and linked
statically with the engine. The build directory holds an importable package in `<build>/python`
for every configuration, so `PYTHONPATH=<build>/python` is all a test or a user needs; nothing is
installed. The CMake option `STARBENCH_WITH_PYTHON` (on by default) builds it. Because the engine
and every library linked into it end up in a shared library, all of them are compiled as
position-independent code when the option is on; installed static libraries that are not
(zstd, glslang) are detected with a test link and then downloaded and built instead, and the
module keeps the symbols of the static libraries to itself (`--exclude-libs` on ELF linkers).

- **Images.** `starbench.Image` holds an engine image through a shared pointer. `Image.samples`
  is a writable numpy array of float32 with the shape (channels, height, width) over the engine's
  own buffer, without a copy; the array keeps the buffer alive, also after the image is deleted.
  `Image(array)` converts any real dtype of shape (height, width) or (channels, height, width) to
  float32 and copies it once. `load_image` moves the loaded image into place without a copy.
  Header keywords are `Keyword` objects (name, typed value, comment, in file order), the ICC
  profile is `bytes`.
- **Processes in place.** A process replaces the image's buffer with the result. When no numpy
  view of the image exists, the engine works on the image directly. When views exist, the buffer
  they point to must not be freed: the engine works on a copy, and a result of the same size is
  copied back into the buffer, so the views show it; a result of another size (crop) becomes the
  image's new buffer, and the views keep the samples from before. Either way a process that
  fails, is cancelled or is interrupted leaves the image and its views as they were.
- **Generated functions.** For every process in the engine's list the package creates a function
  of its identifier with a real signature (the image, then the parameters as keyword-only
  arguments with their defaults and types, then the execution options `device`, `threads`,
  `progress` and `max_tile_pixels`) and a docstring built from the declaration.
  `starbench.apply(image, identifier, **parameters)` is the same by name; an unknown identifier
  raises `KeyError`. A new process needs no Python code; a test checks that no code of the
  package names a process and that no parameter takes the name of an execution option.
- **Parameter values** must have the declared type: a bool for boolean, an int for integer, a
  float or an int for real, a str for choice and text parameters, and a sequence of (x, y) pairs
  of numbers for point lists (lists, tuples or a numpy array of shape (n, 2); declarations give
  point lists back as tuples of tuples). numpy scalars of these kinds count. Nothing is converted
  between kinds or clamped.
- **Errors.** `ParameterError` (a `ValueError`, with the attributes `parameter` and `problem`),
  `ProcessError` (a `RuntimeError`), `ImageIoError` (an `OSError`) and `GpuError` (a
  `RuntimeError`), translated from the engine's exceptions of the same names.
- **Threads.** Loading, saving, statistics, processes and listing or opening GPU devices release
  the GIL, so several Python threads can work on different images at the same time. Every
  operation on one image holds a lock of that image; a thread waits for it without the GIL, so the
  lock and the GIL cannot deadlock. A progress callback that uses the image it reports on gets a
  `RuntimeError` instead of a deadlock. An external tool that uses the graphics card waits for its
  turn (one such run at a time) with its image locked: a callback of the run that holds the turn
  that uses the image of a run waiting behind it waits forever, as two callbacks that use each
  other's images do; a run that the callback starts on its own thread fails at once.
- **Progress and cancellation.** The progress callback is called on the calling thread with the
  GIL: with 0 before the engine starts, with the engine's reports at most every 100 ms, and with 1
  once the result is in place. An exception from the callback sets the engine's cancellation flag
  and is raised once the engine has stopped. On the main thread the same reports run Python's
  signal handlers, so Ctrl-C raises `KeyboardInterrupt` within a fraction of a second.
- **GPU devices.** `open_gpu_device` returns a `GpuDevice` that holds the engine's device through
  a shared pointer; a process keeps its own pointer for its duration, so closing the device in
  another thread is safe. With validation, the device collects the layer's messages, also those
  reported while it is destroyed.
- **Documents.** `starbench.Document` wraps the engine's `Document`: layers (pixel and
  adjustment layers and groups, masks and their switch (`Layer.mask_enabled`,
  `set_layer_mask_enabled`), visibility, opacity, blend modes by
  `blend_mode_identifier`; `add_pixel_layer` takes `blend_mode`, `opacity` and `source` as
  `NewPixelLayer`, so a stars image goes back onto a starless one as one step;
  `Layer.parent` and `children(group)` give the tree, `add_group`,
  `group_layer`, `ungroup`, `merge_group` and `move_layer(layer, position, group=...)` change
  it; `Layer.clipped`, `clipped=` of `add_pixel_layer` and `add_adjustment_layer`,
  `set_layer_clipped`, `clip_problem`, `clip_base` and `clipped_layers` for clipping), the
  active layer and the target rule, the selection (from an array, inverted, switched, made by a
  process or a shape, feathered, grown and shrunk, with its combination modes), processes on a
  layer, a mask or the whole image, merging layers (`flatten_adjustment_layer`, `merge_down`,
  `flatten_image`), brush, eraser and clone strokes (`paint_stroke`, `erase_stroke`,
  `clone_stroke`), gradients and fills (`paint_gradient`, `fill`), selections by similarity
  (`select_similar`), moves and transforms of layers (`transform_layer`), rendering, and the history with undo, redo, `move_to` and
  `state_info`; `copy()` takes the history along, `copy(history=False)` only the current state.
  `HistoryStorage` exposes the settings of `history.h` (memory budget, directory,
  disk budget, recompute limit), its usage and its events. Nothing the document hands out refers
  into it: `Layer`, `Selection`, `HistoryStep` and `Target` are copies of the engine's values,
  and layer pixels, masks, the selection's samples and the composite of `render()` are read-only
  numpy arrays over the engine's immutable images, which they keep alive; so they stay valid
  after the document changes, undoes or is deleted. Layers are addressed by identifier, which
  never comes to mean another layer. Images given to a document are copied. `DocumentError`
  (a `RuntimeError`) is translated from the engine's exception of that name. Each document has
  a lock like an image's; processes, rendering and undo run with the GIL released.
- **Frames.** `combine_frames(paths, ...)` returns the master as an `Image` and the report as a
  dict; `calibrate_frames(paths, folder, ...)` and `register_frames(paths, folder, ...)` write the
  results and return their reports as dicts (`register_frames` with the distortion model, the
  ringing limit, the limits of the frame acceptance, a `record` and `transforms_only`);
  `drizzle_frames(record, ...)` drizzles the frames of a record and returns the image, the weight
  map (or None) and the report as a dict;
  `align_image(reference, image, ...)` aligns one image onto another and returns the result with
  its transformation; `measure_stars(image)` takes an `Image`, an array or
  a path and returns the measurements with the stars as numpy arrays (see "Frame lists and
  calibration"). `calibrate_frames` has the defect options `defect_map`, `detect_defects`,
  `hot_sigma`, `cold_sigma`, `star_fwhm` and `defect_neighbours`, and `cosmetic_correction`, a
  dict of the arguments of `cosmetic_correct_frames` (`master_dark=True` for its own master dark),
  and gives the counts per frame as `"defects"` and those of the sources as `"cosmetic_sources"`;
  `make_defect_map(image, ...)` returns the map of a master dark as an `Image` and
  its report as a dict, `make_superbias(image, ...)` the superbias of a master bias and its
  report. The `pedestal` of `calibrate_frames` is a number of data numbers or
  `"automatic"` (with `pedestal_limit`), and its `sample_format` is `"float32"`, `"uint16"` or
  `"uint32"`; each frame's report has its pedestals, data-number factor, noise and CFA pattern,
  and empty frames are `"skipped"`. `normalise_frames_locally(frames, output_directory, ...)` writes
  the data files of local normalisation (`reference` is `"best_frames"`, `"best_frame"` or a path)
  and returns its report as a dict; `measure_star_signal(image)` gives a frame's star signal,
  `load_local_normalisation(path)` a data file as a dict with the offsets of each channel as a
  numpy array of rows and columns, `apply_local_normalisation(image, data)` the normalised image
  and `local_normalisation_path(frame, folder)` where a frame's file is; `integrate_frames` takes
  `local_normalisation` (True for the files beside the frames, or a folder), `local_rejection`,
  `local_output` and `local_fallback` (see "Normalising frames locally"). Options are keyword
  arguments with the names of the engine's options; methods are given by their identifiers, such as
  `"sigma_clipping"` or `"affine"`. They release the GIL and take `threads` and `progress` as
  processes do.
- **Shutdown.** An `atexit` handler cancels engine calls that daemon threads still run, waits for
  them, refuses new ones and closes the open GPU devices, so that Vulkan is torn down before the
  interpreter and the process end.

The rules for ownership, lifetimes and locks are written down at the top of
`python/src/module.cpp`. The tests (`python/tests`, run by ctest as `python.*`) need numpy and
pytest; without them they are reported as skipped, unless `STARBENCH_REQUIRE_PYTHON_TESTS=1`.

## Preprocessing

<!-- MOVED FROM docs/preprocessing.md 367-402 -->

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
