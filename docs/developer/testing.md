<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Testing

For everyone who changes the code. The page says how the test suites are organised, how to run them or a
part of them, what they need, and what the tests of each area check.

## The suites

CTest runs everything. The first part of a test's name says which suite it belongs to.

| Folder | Program or script | Names in CTest | What it tests |
|---|---|---|---|
| `tests/` | `starbench_tests` (Catch2) | the title of the test case | the engine, through its public headers and its internal ones |
| `tests/` | `frame_memory_tests` (Catch2, Linux only) | the title of the test case | the memory that work on a frame takes |
| `tests/` | `starbench-cli`, run by `tests/run_cli.cmake` | `cli.` | the command line: exit codes, output, files |
| `app/tests/` | `starbench_app_tests` (Catch2) | `app.` | the graphical program and its MCP server |
| `python/tests/` | pytest, one test of CTest per file | `python.` | the Python package |
| `tests/packaging_test.cmake`, `tests/CMakeLists.txt` | CMake scripts | `packaging.` | what the packages hold |
| `tests/docs/` | `check_docs.py`, `generate_blocks` | `docs.` | the documentation |

- A suite is built only with its part of the program, see the options in
  [Building](building.md#options). The tests of XISF, TIFF, raw files and project files are left out of a
  build without the format, `tests/spirv_float_controls_test.cpp` of one without Vulkan.
- `frame_memory_tests` is a program of its own, because it measures the memory of its process.
- The command-line tests are registered in `tests/CMakeLists.txt`, most of them with the function
  `starbench_cli_test()`. Tests that need the files of others name them as CTest fixtures.
  `compare_cli_results` compares two result files.
- The CTest names have no labels. An area is chosen by the name or by a tag of Catch2.

## Running the tests

After a build with a preset (see [Building](building.md#presets)):

```sh
. build/xdg/env.sh                                  # see below
ctest --preset dev                                  # everything
ctest --preset dev -R '^app\.'                      # one suite
ctest --preset dev -R '^cli\.integrate'             # the names that match
build/dev/tests/starbench_tests "[integration]"     # the engine's tests with a tag
build/dev/tests/starbench_tests --list-tags         # the tags
build/dev/app/tests/starbench_app_tests "[whats_new]"
PYTHONPATH=build/dev/python python3 -m pytest python/tests/test_io.py
```

`ctest --preset` prints the output of the tests that fail. The folders of the programs hold for
generators with one configuration, such as Ninja. The files that tests write are in the build folder,
in the folders `output` under `tests`, `app/tests` and `python/tests`.

### The file `build/xdg/env.sh`

Programs and tests read and write the user's folders for settings, data and caches. On Linux the XDG
variables name these folders. A file in the build folder points them elsewhere, so that no run touches
the settings, the downloaded catalogue or the scripts of the person who develops. The repository does
not hold the file, because `build/` is ignored by git. A script makes it, with the folders it names:

```sh
sh tests/make_environment.sh
```

It sets `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME`, `XDG_STATE_HOME` and `XDG_RUNTIME_DIR` to
folders under `build/xdg/`, and `STARBENCH_EXTERNAL_TOOL_DISCOVERY` to 0.

Read it with `. build/xdg/env.sh` in every shell that runs `ctest`, a test program or the program itself.

The tests of the graphical program have a second guard, `app/tests/test_main.cpp`:

- Settings, data and caches go to temporary folders where the variables are not set.
- Accepted licence agreements are kept in memory.
- A request for a file is cancelled when the test does not answer it, and no file is handed to a program
  of the system.
- The search for outside programs is off.
- Qt runs on its `offscreen` platform, so that no window appears. `ctest` always sets it; a test
  program started by hand sets it only where `QT_QPA_PLATFORM` is empty.

## What a test run needs

- **No network.** The star catalogue, the surveys and the downloads are played by stand-ins. Two test
  cases ask real services, and only when they are told to (`STARBENCH_LIVE_CATALOGUE_TESTS`).
- **No outside program.** The bridges run a stand-in.
- **A GPU device** for the tests of the GPU code. Each runs on every usable device, with the Vulkan
  validation layer when it is installed (`vulkan-validationlayers` on Debian and Ubuntu), and fails when
  the layer reports something. Without a device they are skipped.
- **NumPy and pytest** for the Python tests, in the Python the build uses. Without them they are skipped.
  `python/tests/pytest.ini` turns warnings into errors.
- **GNU tar and xz** for `packaging.third_party_sources`. Without them it is skipped.

### Environment variables

| Variable | Effect |
|---|---|
| `STARBENCH_REQUIRE_GPU=1` | the GPU tests fail instead of being skipped when there is no usable device |
| `STARBENCH_REQUIRE_VALIDATION=1` | they fail when the validation layer is not installed |
| `STARBENCH_REQUIRE_PYTHON_TESTS=1` | the Python tests fail instead of being skipped when NumPy or pytest is missing |
| `STARBENCH_EXTERNAL_TOOL_DISCOVERY=0` | the engine does not look for outside programs; CTest sets it for tests that could find one |
| `STARBENCH_SYNTHETIC_CURVES` | made-up curves of cameras and filters; CTest sets it |
| `STARBENCH_FAKE_TOOL` | how the stand-in of the outside programs behaves; the tests set it |
| `STARBENCH_LIVE_CATALOGUE_TESTS` | set to anything: two test cases, in `tests/catalogue_services_test.cpp` and `tests/gaia_bulk_test.cpp`, ask the real services. They need the network and curl |
| `STARBENCH_REAL_TOOL_TESTS` | which of two installed outside programs the last test of `tests/external_bridge_test.cpp` runs, see [Bridges](bridges.md); without it that test is skipped |
| `STARBENCH_PRINT_DUAL_BAND=1` | `tests/dual_band_test.cpp` prints its measured values |
| `STARBENCH_WRITE_ENGINE_TEXTS` | `app/tests/language_test.cpp` writes the list of the engine's texts anew, see [Translations](translations.md) |
| `STARBENCH_TEST_ACCENT=teal` or `violet` | the accent colours the program's tests run with |
| `STARBENCH_TEST_THEME=light` | they run with the light theme |

The workflow of continuous integration requires the Python tests on every system, and the GPU and the
validation layer on Linux (`.github/workflows/ci.yml`).

## Stand-ins, references and test data

**Stand-ins** are programs or classes of the tests that answer in place of something outside:

| File | Plays |
|---|---|
| `tests/fake_external_tool.cpp` | the outside programs behind the bridges. It reads the command lines the bridges build and writes 0.5 × input + 0.25 as the result and 0.5 × input as the stars. `STARBENCH_FAKE_TOOL` makes it print progress, fail, crash, wait or write something wrong; the list is at the top of the file |
| `tests/fake_curl.cpp` | the program curl. Some host names make it fail, wait or ignore a range |
| `tests/catalogue_test_support.h` | the archive of the star catalogue, with a made-up sky, and a writer of FITS tables |
| `tests/survey_test_support.h` | the service of sky surveys |
| `tests/spcc_fixture.cmake` | the installation of the spectral curves |

**References.** A result is compared with something that does not use the code under test: values worked
out by hand, a plain and slow form written in the test, or a truth the image was made from. Some
references have files of their own:

- `tests/make_dynamic_range_compression_reference.py` is an implementation of the method in NumPy. It
  writes `tests/dynamic_range_compression_reference.h`.
- `tests/make_adaptive_histogram_equalisation_reference.py` does the same for Adaptive Histogram
  Equalisation. It writes `tests/adaptive_histogram_equalisation_reference.h`.
- `tests/make_noise_narrowing_reference.py` computes with NumPy the factors by which the
  [noise estimate](../methods/noise-estimation.md) corrects for what it leaves out, and compares them with
  those in the code. No test runs it.
- `tests/multiscale_reference.h` has the wavelet decomposition and the convolution in their direct form.
- `tests/export_reading.h` reads PNG and JPEG files with libpng and libjpeg, not through the engine.
- `tests/raw_test_support.h` builds DNG files byte by byte, `FitsBuilder` in `tests/test_support.h` FITS
  files record by record.
- `tests/median_transform_test.cpp` keeps a routine that sorts every window, `tests/integration_test.cpp`
  a slower form of winsorising, which searches the samples anew in every pass.

**Test data.** Images are made in the tests, many from a seeded generator (`tests/test_random.h`). The
answers of the catalogue services in `tests/data/catalogue/` are made up, see
[Star catalogue services](star-catalogue-services.md#tests). Helpers that make data:

| File | Makes |
|---|---|
| `tests/test_support.h` | random images with special values, comparison bit for bit, a run on every GPU device (`on_each_device`) or in each form of 64-bit arithmetic (`on_each_float64_way`), the list of processes (`builtin_processes`) |
| `tests/star_field_support.h`, `tests/star_psf_support.h` | star fields with known positions, widths and fluxes |
| `tests/frame_test_support.h`, `tests/drizzle_support.h` | raw frames, masters and dithered series |
| `tests/preprocessing_test_frames.h`, `tests/preprocessing_test_sky.h` | whole small nights with their files |
| `tests/plate_test_support.h`, `tests/mosaic_test_support.h` | fields with a known astrometric solution, and cut-outs of one large sky |
| `tests/document_test_support.h`, `tests/external_test_support.h` | documents with layers; the set-up of the bridges |
| `app/tests/app_test_support.h`, `app/tests/star_image_support.h` | settings, sessions and images for the tests of the program |

## Generic process tests

`tests/process_test.cpp` runs over the processes of the engine. The bridges, and the processes that need
an astrometric solution, have files of their own. A new process gets these tests by being registered. They
check that

- identifiers are unique, and the declaration is complete and consistent, with its group, its flags for
  linear images and stretches, and its defaults, which the process accepts;
- the size of the result and its header are as declared, and the keywords of a flux calibration stay only
  where the declaration says so (`keeps_flux_scale`), against a list of the processes that keep them;
- wrong parameters and empty images are refused;
- progress is reported, and cancelling works before the start, during the run and shortly before the end;
- the number of threads does not change the result;
- the GPU agrees with the CPU within the tolerance the declaration gives, and a GPU run that is cancelled
  or fails leaves the image as it was;
- the English text is kept beside its translation.

Two processes get a parameter for these tests, from `example_parameter_sets` in this file and from
`settings_for` in the Python tests: Masked Stretch its ceiling, and Halo Removal the position of the
star.

Further tests go over the processes for one property: `tests/pointwise_test.cpp`,
`tests/reduced_preview_test.cpp`, `tests/removed_part_test.cpp`, `tests/credits_test.cpp`,
`tests/parameter_of_image_test.cpp`, `tests/document_storage_test.cpp`, and in the program
`app/tests/parameter_form_test.cpp`, `app/tests/process_icon_settings_test.cpp`,
`app/tests/process_window_defaults_test.cpp` and `app/tests/process_symbols_test.cpp`.

## Tests of the engine by area

The files are in `tests/`, and the list leaves the ending `_test.cpp` out. Nearly every file says in its
first lines what it checks and where its expected values come from.

| Area | Files |
|---|---|
| Images, files and headers | `image`, `image_io`, `fits`, `fits_table`, `tiff`, `xisf`, `raw`, `project_file`, `image_export`, `image_preview`, `image_header`, `colour_profile`, `result_metadata`, `row_reader`, `data_numbers`, `saved_sample_range` |
| Processes in general | `process`, `parameter_set`, `parameter_of_image`, `pointwise`, `reduced_preview`, `removed_part`, `credits`, `script`, `documentation_blocks` |
| Tone | `adaptive_histogram_equalisation`, `arcsinh_stretch`, `auto_stretch`, `balanced_stretch`, `curves`, `detail_preserving_stretch`, `display`, `dynamic_range_compression`, `generalised_hyperbolic_stretch`, `invert`, `masked_stretch`, `midtone_stretch`, `star_stretch`, `statistical_stretch` |
| Colour and channels | `add_narrowband`, `broadband_star_colour`, `channel_colours`, `channel_spaces`, `channels`, `colour_balance`, `colour_ranges`, `continuum_subtraction`, `convert_to_srgb`, `dual_band`, `dual_band_kept_curves`, `green_cast_removal`, `linear_fit`, `lrgb_combination`, `neutral_background`, `pixel_math`, `pixel_math_images`, `saturation` |
| Colour from the star catalogue | `camera_description`, `camera_suggestions`, `flux_calibration`, `spectral_calibration`, `spectral_curve_collection`, `spectral_curves`, `spectrophotometric_colour_calibration`, `star_colour` |
| Noise, detail and morphology | `constant_area_noise`, `convolution`, `dark_structure_enhancement`, `fourier`, `gaussian_blur`, `median_transform`, `median_wavelet`, `morphology`, `multiscale_building_blocks`, `multiscale_detail`, `noise_estimate`, `starlet`, `unsharp_mask`, `wavelet_noise_reduction`, `wavelet_sharpening` |
| Background, halos and lines | `gradient_removal`, `gradient_removal_flexible`, `halo_removal`, `illumination`, `illumination_stack`, `line_pattern_removal`, `reference_gradient_removal` |
| Geometry, plate solving and mosaics | `blind_solver`, `clamped_light`, `common_area`, `crop`, `field_anchor`, `field_match`, `field_placement`, `geometry`, `join_seam`, `plate_solver`, `sky_mosaic`, `sky_survey`, `world_coordinates` |
| Star catalogue and annotation | `annotation`, `annotation_figures`, `annotation_sets`, `annotation_styles`, `catalogue_download`, `catalogue_services`, `gaia_bulk`, `star_catalogue` |
| Stars and measurements | `faint_stars`, `line_profile`, `psf_signal`, `star_field`, `star_measurement`, `statistics`, `statistics_options` |
| Selections and masks | `brightness_selection`, `mask_image`, `selection_shape`, `star_selection` |
| Documents: layers and history | `document` and the files whose names start with `document_` |
| Calibration and defects | `calibration`, `calibration_arithmetic`, `calibration_budget`, `calibration_cosmetic`, `calibration_options`, `cosmetic_correction`, `cosmetic_star_width`, `dark_optimisation`, `debayer`, `defect`, `defect_statistics`, `series_defects`, `superbias` |
| Alignment and integration | `channel_alignment`, `drizzle`, `frame_combination`, `integration`, `integration_large_scale`, `local_normalisation`, `registration`, `star_alignment` |
| Work on frame files | `frame_commands`, `frame_memory`, `frame_strips`, `preprocessing_frames`, `preprocessing_journal`, `preprocessing_masters`, `preprocessing_run`, `preprocessing_settings` |
| GPU | `adaptive_histogram_equalisation_gpu`, `arcsinh_stretch_gpu`, `document_gpu`, `dynamic_range_compression_gpu`, `exact_gpu_processes`, `fast_gpu_processes`, `float64_gpu`, `frame_combination_gpu`, `gpu`, `integration_gpu`, `masked_stretch_fast`, `midtone_transfer_gpu`, `spirv_float_controls`, `tile_plan`, `tiled_kernel` |
| Outside programs | `external_bridge`, `external_licence`, `external_subprocess` |
| Foundations | `memory_allocator`, `notices`, `parallel`, `sha256`, `version`, `worker_pool` |

The sections below give what the tests allow in the areas that compute with measured quantities. In the
tables, σ is the standard deviation of the noise.

### Star measurement and weights

`tests/star_field_test.cpp` measures synthetic fields of 1024 × 768 pixels with 900 stars:

| Quantity | Allowed |
|---|---|
| FWHM of Gaussian stars, against the profile widened by the pixel's area | 1.5 % |
| FWHM of Moffat stars; their exponent | 2 %; 15 % |
| Eccentricity measured for round stars | below 0.3 |
| Tilt: its size; its direction | 12 %; 8° |
| Curvature | 0.12 pixels |
| Shared elongation: its direction; its eccentricity | 3°; 0.04 |
| Frame weight, for an expected 0.25 | 10 % |

It also covers a field with nothing to report, elongation that points to or around the centre, stars that
must not be used (saturated, blended, hot pixels, an extended object), the mosaic of crops, the
independence of the threads and cancellation.

`tests/psf_signal_test.cpp` checks the PSF signal and the weights made from it:

| Case | Expected | Allowed |
|---|---|---|
| Sum of the light against the true light of the stars | 1 | 0.75 to 1.05 |
| M* and N* in Gaussian noise | 0.6745 σ and σ | 10 % |
| Weight at half the light | 0.25 | 15 % |
| Weight with stars 1.5 times as wide | 0.44 | 15 % |
| Weight with twice the noise | 0.25 | 15 % |
| Weight with another noise pattern | 1 | 5 % |
| Weight of a frame through cloud, a third of the light, in Integration | 0.11 | 20 % |
| Noise weight of the same frame | 1 | 5 % |

- Over six noise patterns of a crowded field, the lowest `psf_signal` and the lowest `psf_snr` weight are
  at least 1/1.15 of the highest.
- Beside bright pairs and on a sloping sky the bound is 1/1.15 for `psf_signal` and 1/1.3 for `psf_snr`.
- Frames measured with different profiles are measured anew; frames that share one older profile keep it.
- Calibration writes the keywords, and the number of threads changes nothing.

`tests/star_measurement_test.cpp` checks positions, widths and fluxes against the truth. It also holds
`detail::MoffatPower`, which forms the power of the Moffat profile by products, to `std::pow` within 1e-9.

`tests/statistics_options_test.cpp` compares the statistics with a plain implementation, on planes with
NaN, infinities, ties, ranges, regions and masks. `tests/statistics_test.cpp` holds the values without
options.

### Integration

`tests/integration_test.cpp` compares the methods of rejection with plain forms written in the test.

| Quantity | Allowed |
|---|---|
| Scale factors of the additive normalisation with scaling, with each of three estimators | 2 % |
| Change of a noise weight by gradients of the sky | 2 % |
| Noise of the average with noise weights, against the least possible | 5 % |
| Quantiles of Student's t against tables; one near 64 | 1e-6; 1e-4 |
| Critical values λ of generalised ESD for 54, 53 and 52 samples | 0.001 |

Winsorised sigma clipping has to reject the same samples as the slower form kept in the test.

`tests/integration_large_scale_test.cpp` integrates eight frames. One has a trail with a faint halo,
another a single hot pixel. Pixel rejection alone leaves more than 0.6 of an eighth of the halo in the
result, large-scale rejection less than a quarter of an eighth. The hot pixel is not grown, and the maps
agree with the counts. The number of threads and the memory budget do not change the result. The areas are
compared with those of the smoothing in floats, for every number of layers and growth, over empty, full,
sparse and dense masks down to a single pixel.

`tests/integration_gpu_test.cpp` compares the device with the CPU bit for bit. It covers

- every rejection with every combination, every normalisation and weighting, grey and colour, random
  stacks of 3 to 40 frames, and stacks of 1, 2, 70 and 150 frames;
- frames with NaN, infinities and zeros, and pixels with no, one or two finite samples;
- large-scale rejection, for any width, chunk and share of the rows, with local normalisation, and with a
  device that fails in either pass;
- the split of the rows between the device and the CPU, in chunks smaller than a strip and with different
  numbers of threads;
- a device without 64-bit arithmetic, one with too little memory, a slow one, which is given at most one
  row and then none, one that fails at each step of a chunk, and cancellation.

`cli.integrate_gpu_result` and the tests whose names start with it compare the files that the command line
writes.

### Local normalisation

`tests/local_normalisation_test.cpp` uses synthetic star fields. The noise of the frames is 0.002 where
nothing else is said.

| Case | Allowed |
|---|---|
| Even, sloped and curved skies: brightness scale | 0.3 % |
| The same: offsets | 0.002 at most, 0.00075 as root mean square |
| FWHM of 0.6 to 1.6 times that of the reference, noise 0.00025: brightness scale | 0.3 % |
| Transparency changing by 9.2 % from corner to corner: brightness scale at the corners | 0.6 % |
| Star signal at half the noise, expected twice as high; under twice the sky, expected half | 10 %; 3 % |

In the case of changing transparency, one number in place of the plane is more than 4 % off at a corner.
The share of a round Gaussian brightening that is matched to the reference has to lie in these ranges:

| Standard deviation in units of the scale | 1/8 | 1/4 | 1/2 | 1 | 2 |
|---|---|---|---|---|---|
| Share | -0.05 to 0.08 | 0.03 to 0.2 | 0.4 to 0.65 | 0.75 to 0.95 | 0.9 to 1.03 |

The same file checks local normalisation inside the integration:

- Choosing it gives the same bits as the single switches.
- Gradients integrate to the flat sky of the reference within 0.001, where the global normalisation leaves
  more than five times as much.
- A trail is rejected. Missing data give the error or the fallback.
- For a region and scales that vary across the frame, the result equals, bit for bit, that of frames
  normalised beforehand with the plain formula.

### Alignment, drizzle and coordinates

- `tests/registration_test.cpp` has shifts, turns by any angle, scales, mirror images, affine and
  projective maps, with noise, hot pixels, missing stars and other exposures, and the rules for files.
- `tests/resampling_gpu_test.cpp` compares the resampling on a device with the CPU bit for bit: shifts,
  turns, scales, perspectives and distortions, missing samples, ringing limits, strips and pieces of a frame,
  both ways of the 64-bit arithmetic, little memory, a device that fails, several frames at once and whole
  runs. It also holds the sine and the widening of the kernels to those of the library.
- `tests/channel_alignment_test.cpp` shifts and scales the channels of colour frames by known amounts. The
  error of a channel and the distance between the colours stay below 0.04 pixels with many stars and below
  0.15 with few. With the option off the results equal hashes taken before the option existed. They
  depend on the mathematical library, so they are compared on Linux on x86-64 only.
- `tests/drizzle_test.cpp` compares the overlap of a drop with a pixel with a count by brute force, and
  colour mosaics with the truth the frames were made from. The way through a distortion model to the frame
  stays within 0.0001 pixels of the exact inverse on a frame of 6000 × 4000 pixels, and within 0.07 on a
  small frame with a distortion that is strong for its size.
- `tests/world_coordinates_test.cpp` maps known positions through a solution before and after it is moved
  with the image. The pixels agree within 1e-6.
- `tests/blind_solver_test.cpp` uses blind solvers of its own for the modes, and the stand-in for the
  command line and the answers. No test runs a real blind solver.

### Calibration

- `tests/dark_optimisation_test.cpp` finds the factor of the dark on synthetic nights with moving stars, a
  nebula and a gradient within 1 % of the true 0.72, and other factors (0.5, 1 and 3) within 2 %. The
  plain slope, computed for comparison, scatters by more than 0.1 there. The errors of the factor fit the
  standard errors it states.
- `tests/defect_test.cpp`, `tests/cosmetic_correction_test.cpp` and `tests/series_defects_test.cpp` plant
  hot and cold pixels in synthetic frames and check that they are found and that stars stay. The first
  covers a single frame and the defect map, the second the sources and the batch, the third a series.

`tests/line_pattern_removal_test.cpp` adds offsets of rows and columns to a sky with a gradient, stars, a
galaxy and a nebula:

| What is left of the pattern, or changed | Bound |
|---|---|
| Rows narrower than 16 lines, root mean square | 0.07 σ |
| Columns narrower than 16 lines, root mean square | 0.08 σ |
| Rows in all | 0.20 σ |
| A partial column and a partial row, against their neighbours | 0.25 σ |
| Dark band in the rows beside the galaxy | 0.05 σ; a plain median per row makes more than 1 σ |
| Gradient, worst mean of a block | 0.15 σ; a plain median per row makes more than 2 σ |
| Frame without a pattern | unchanged, bit for bit |
| Noise about the background afterwards, against the true noise of the sky | 0.95 to 1.1 (before: more than 1.2) |
| Raw colour: rows narrower than 8 lines, share left | 0.2 |
| Raw colour: level of a colour | 0.02 σ |

### Halos and dark structures

`tests/halo_removal_test.cpp` builds halos with a power law and compares what was subtracted with the
known halo, in zones of the distance from the star:

| Case | Bound |
|---|---|
| Smooth sky: bias in the three zones, from the inner one out | 0.3, 0.25 and 0.2 σ |
| Structure beneath the halo: the same | 0.6, 0.35 and 0.2 σ |
| Light of a filament that is kept | 0.92 to 1.08 |
| Centre of the halo, when it is searched | 0.5 pixels |
| Disc around the star: bias; root mean square | 0.3 σ each; without the option more than 0.6 σ |
| Two halos that overlap, measured together | root mean square in the inner zone (15 to 40 pixels) below 0.7 of that of one after the other |
| Stars far apart | the result of each alone, bit for bit |

It also has clipped cores, holes, neighbours, spikes, a star near the edge, the limit against digging into
a nebula, stars that share a shape, and the cautions and refusals with their texts.

`tests/dark_structure_enhancement_test.cpp` checks both transforms against their definition. Stars must
get no dark ring while a lane of the same width is deepened, and the noise of a flat field stays nearly
untouched.

### Colour and channels

| File | Checks |
|---|---|
| `tests/lrgb_combination_test.cpp` | An image combined with its own lightness comes back within 2e-6. The result has the lightness of the luminance within 2e-6, its hue within 1e-4 radians and its chroma after the curve within 2e-3. The luminance ratio holds within 1e-6. The noise reduction brings colour noise below a fifth; a small coloured star keeps more than 0.4 of its colour with protected layers and less than 0.1 without |
| `tests/add_narrowband_test.cpp` | Each combination against values by hand, the measured background, special values, the refusals and their messages |
| `tests/channel_colours_test.cpp` | Hues to weights and back, and the presets as colours, equal to the presets as weights bit for bit |
| `tests/dual_band_test.cpp` | The matrix against a computation by hand within 1e-12. The noise of the lines within 4 %, the stated noise within 8 %, the background within 0.15 σ. No trace of one line in the other beyond 4 standard errors. The leaks of a plain split equal the matrix within 5 %. No ring around stars deeper than the plain split's by more than 1 % of the peak |
| `tests/continuum_subtraction_test.cpp` | A known weight within 3 standard errors or 0.3 %, whichever is larger; with two continuum images 4 standard errors or 0.5 %. A channel that does not belong gets less than 0.01. Stars with a line of their own are left out. Matching the star sizes at least halves the residual. The recorded weights repeat the step bit for bit. Star removal runs through the stand-in |
| `tests/broadband_star_colour_test.cpp` | A field of stars with known spectra: spectra within 0.003, with noise too; black bodies within 0.0001, other types within 0.08; measured colours of bright stars within 0.03, of faint ones 0.06 as root mean square, and those of type A off by what their hydrogen line makes |

**Tests.** `tests/camera_suggestions_test.cpp` checks the normalisation, the spellings of capture
programs and drivers against a table of its own, names that fit cameras with different sensors
and names nobody knows, the colour sensors of the collections without the table, the certain
colour camera of BAYERPAT, COLORTYP, the XISF element and the debayer's record, a pattern on a
mono camera's header, the filters in front, the channels' filters (narrowband, curves, a bare
letter, a mix, some only, one FILTER), the keywords Combine Channels writes, the settings taken
into both processes, the reader of the table and the user's own table, and that every camera of
the shipped table finds itself with a sensor the collections hold.

### Detail

- `tests/dynamic_range_compression_test.cpp` compares the defaults and every setting with the NumPy
  reference.
- `tests/adaptive_histogram_equalisation_test.cpp` compares the results with its NumPy reference bit for
  bit. It also checks what follows from the rule without it, such as the limit of the slope and that no
  edges appear along the lines of the nodes.
- `tests/median_transform_test.cpp` compares the transform with sorting every window, bit for bit.
- `tests/multiscale_detail_test.cpp` compares both transforms and the colour modes with the reference
  form, also with Hard light, and measures small scenes with known truth: noise on the sky, halos around stars, dark lanes, the
  colour of stars.

### Keywords

`tests/image_header_test.cpp` checks the edits of a header. It also keeps the table of the keywords
Starbench reads complete: it scans the sources of the engine and of the program's preprocessing for the
ways a keyword is read by a fixed name, and fails for a name the table does not have. It cannot see a
name that a source builds from parts or that the user chooses, such as the weight keyword of Integration.

### Times of document operations

The tests of selections, strokes, clone strokes, gradients, similarity and transforms (`tests/selection_shape_test.cpp`,
`tests/document_paint_test.cpp`, `tests/document_clone_test.cpp`, `tests/document_gradient_test.cpp`,
`tests/document_similarity_test.cpp`, `tests/document_transform_test.cpp`) also run on an image of
6000 × 4000 pixels, print the times and fail above a wide limit.

## Tests of the graphical program

The files are in `app/tests/`, and the list leaves the ending `_test.cpp` out. Many tests make real
windows on the `offscreen` platform and send them mouse and key events.

| Area | Files |
|---|---|
| Main window, look and texts | `about_dialog`, `accent_scheme`, `icons`, `language`, `learning_panel`, `list_rows`, `main_tool_bar`, `main_window`, `numbers`, `panel_dock`, `process_symbols`, `program_font`, `program_icon`, `program_log`, `section_title`, `settings`, `spacing`, `start_picture`, `status_line`, `steady_text`, `step_feedback`, `style`, `theme`, `tool_panel`, `update_checker`, `whats_new`, `workspace_background` |
| Image windows and display | `display_function`, `display_stretch`, `display_stretch_channels`, `display_stretch_window`, `histogram_panel`, `image_comparison`, `image_drops`, `image_scroll_bars`, `image_view`, `image_window`, `live_comparison`, `minimised_windows`, `size_change`, `stretch_editor` |
| Arrangement of windows | `floating_windows`, `window_arrangement`, `window_edge_grip`, `window_snap`, `workspace_file` |
| Files | `camera_raw`, `command_line`, `export`, `file_browser`, `file_browser_uses`, `file_choosing`, `file_requests`, `project_open`, `recent_images`, `saved_samples`, `saving_losses` |
| Sessions, history and layers | `copy_history`, `history_move`, `history_panel`, `history_text`, `image_session`, `layer_cache`, `layer_device`, `layer_from_image`, `layer_selection`, `layers`, `mask_images`, `mask_switch`, `new_image_from_layer`, `render_cache_budget`, `variants` |
| Previews and devices | `compute_devices`, `fast_preview`, `preview_keep`, `preview_resolution`, `quick_preview`, `quick_preview_layers` |
| Tools on the image | `clone_stamp`, `free_transform`, `gradient_tools`, `move_tool`, `paint_tools`, `selection`, `selection_tools` |
| Process windows and icons | `command_icons`, `curve_editor`, `direct_processes`, `expression_editor`, `fine_adjustment`, `matrix_editor`, `parameter_form`, `process_icon_file`, `process_icon_panel`, `process_icon_settings`, `process_icon_workspace`, `process_icons`, `process_window`, `process_window_defaults`, `script_processes` |
| Windows of single processes | `add_narrowband_window`, `channel_matching`, `channels`, `colour_calibration`, `colour_ranges_window`, `continuum_window`, `dual_band_window`, `faint_star_panel`, `geometry_window`, `gradient_background`, `gradient_window`, `halo_window`, `image_header_window`, `linear_fit_window`, `lrgb_window`, `narrowband_studio`, `object_catalogue_panel`, `pixel_math_window`, `plate_solve`, `plate_solve_icon`, `sky_mosaic_window`, `statistical_stretch_window` |
| Measuring windows | `astro_detective`, `field_contours`, `field_illumination_window`, `line_profile_window`, `observation_tools`, `profile_line`, `stack_analysis`, `star_field_windows`, `statistics_window` |
| Preprocessing | `calibration_window`, `drizzle_window`, `frame_batch_window`, `frame_review`, `frame_review_rules`, `integration_window`, `local_normalisation_window`, `open_image_inputs`, `pipeline_window`, `preprocessing`, `star_alignment_window` |
| Star catalogue and outside programs | `catalogue_download`, `catalogue_settings`, `external_tools`, `licence` |
| MCP server | `mcp_end_to_end`, `mcp_http`, `mcp_protocol`, `mcp_tools` |

### Image windows

`app/tests/image_window_test.cpp` checks the zoom and the size of the window for images larger than the
workspace, very wide, very tall and tiny ones, for several opened at once and for one opened before the
workspace is shown, and that the view goes on fitting when the window is resized.

`app/tests/minimised_windows_test.cpp` checks the picture of a minimised window against a view of the same
size, and that nothing is converted while the window is not minimised. It further checks dragging, the
limits of the workspace, restoring by double click and menu, the switch of the picture, and the selection
of several minimised windows with clicks and with the band, with the commands they share.

### Windows of the frame commands

The tests of Star Alignment, Local Normalisation and Drizzle Integration follow one pattern. They make
small synthetic frames in a folder of the test and check

- the list of frames, the options that a choice enables, and what keeps a run from starting;
- a run, whose files are those the engine writes for the same options;
- a cancelled run, which writes nothing;
- the options kept for the next window and in a process icon;
- the tool of the MCP server, with its report and its refusals.

`app/tests/open_image_inputs_test.cpp` checks open images in the place of files, in the windows of
Calibration, Star Alignment, Local Normalisation, Integration and Drizzle Integration. An image is taken
as it is when the run starts: `FrameNames::add` in `app/src/open_image_input.cpp` keeps its samples and
its header in memory, and later changes to the image do not enter the run. The test checks that

- the messages, and the HISTORY of a calibrated frame, name the image and not the key it has in a run;
- a run is refused while a step works on the image, and after the image was closed;
- a cancelled Calibration writes no result;
- the choice follows an image that is renamed;
- process icons keep an image by its name, and list it as missing when it is not open.

`app/tests/pipeline_window_test.cpp` drives the Preprocessing window from end to end: its pages, own
settings and presets, the findings and the jump to them, a run to stacks with its report, a cancelled run
and its resumption, saved arrangements, an earlier format that is refused, icons, both languages, a narrow
and a wide window and the keyboard.

### Measuring windows

The tests of Statistics, Line Profile, Star Measurement, Aberration Inspector and Field Illumination
compare what is shown with the figures of the engine, for the active image and for a pinned one. The
tests decide themselves when a computation ends. So they can check, without relying on timing, that
a late result of an older request never appears. `app/tests/statistics_window_test.cpp` and
`app/tests/star_field_windows_test.cpp` also check that the cells keep their size and place whatever
values they show, and the texts for copying and for CSV files.

`app/tests/line_profile_window_test.cpp` drives the line on the image with events of the mouse that
go to the widget under the pointer. It checks

- drawing, dragging and Escape with every tool, and that a press beside the line reaches the tool;
- zoom and pan over the line and while drawing;
- that the line and the pick of another window exclude each other, also when one of them goes to
  another image;
- that Copy and Save give nothing that is not measured yet;
- a crop, its undo, a closed image and a closed window while a computation runs.

`app/tests/profile_line_test.cpp` checks the geometry of the line, the plot and the CSV file without
the window.

### Requests for files

`app/tests/file_choosing_test.cpp` scans `app/src` and fails when a source other than
`app/src/file_dialogs.cpp` uses `QFileDialog`. Every request for a file goes through that file, where a
hook lets a test answer. `app/tests/file_requests_test.cpp` checks what the places in the program ask.

## Benchmarks and the tour

### Hidden test cases

These cases measure or print something. Catch2 hides them, so CTest does not run them. The tag runs one:

```sh
build/release/tests/starbench_tests "[multiscale_detail_values]"
```

| Tag | Program | Prints |
|---|---|---|
| `[multiscale_detail_values]` | `starbench_tests` | the measures of the scenes of Multiscale Detail |
| `[dark_structure_study]` | `starbench_tests` | made-up scenes against the plain starlet form |
| `[dark_structure_preview_study]`, `[dark_structure_preview_time]` | `starbench_tests` | errors and times of the reduced preview. With `DSE_NOISE_ONLY` set to anything, the first prints only the noise of the layers |
| `[.constant_area_table]` | `starbench_tests` | tables and times for areas without noise |
| `[star_measurement_benchmark]` | `starbench_tests` | the time of a star measurement on 6000 × 4000 pixels |
| `[.display_speed]` | `starbench_tests` | the speed of the display conversion |
| `[display_stretch_benchmark]` | `starbench_app_tests` | the display stretch on an image of `STARBENCH_STRETCH_BENCH_MP` megapixels (60) |
| `[quick_layers_timing]` | `starbench_app_tests` | the quick pass of previews with layers |
| `[frame_review_benchmark]` | `starbench_app_tests` | the time to the first picture of Frame Review, pictures per second and memory |
| `[frame_review_measure_benchmark]` | `starbench_app_tests` | the time Frame Review takes to measure frames of 6000 × 4000 pixels |

The two cases of Frame Review write their frames to the folder that `STARBENCH_REVIEW_BENCH` names, which
must exist. Without the variable they are skipped. `STARBENCH_REVIEW_BENCH_FRAMES` sets the number of
frames (24, and 12 in the second case), `STARBENCH_REVIEW_BENCH_MP` the megapixels of the first (24), and
`STARBENCH_REVIEW_STARS` the number of stars in the second (3000).

### `engine_benchmark`

The program measures the engine on large images. Its first argument chooses the part: `interactive`,
`chain`, `history`, `process`, `integration`, `calibration` or `save`. The comments at the top of
`tests/engine_benchmark.cpp`, `tests/engine_benchmark_integration.cpp` and
`tests/engine_benchmark_save.cpp` give the arguments. `interactive` exists only in builds with the
graphical program (`app/tests/interactive_benchmark.cpp`).

```sh
build/release/tests/engine_benchmark integration <folder> devices=cpu,gpu
```

`integration` prints the time of each part and a hash of the result, to compare builds, and the CPU's
results with the GPU's.

`interactive <process> cpu|gpu 24|60 1|3 [profile|sweep]` takes a process, the device, the megapixels and
the number of channels. It runs five synthetic images through a preview, a change of a parameter and
Apply. The parameter is `background_target` of `auto_stretch`, and `amount` of any other process, such as
`wavelet_sharpening`. With `profile` the program waits for each dispatch of the device, to measure transfers and kernels separately.
Compare times without it. With `sweep` it times five changes in a row on one image instead.

### `starbench_app_tour`

The program drives the main window and saves pictures of it for review. For most tours the first argument
chooses what it shows, the second is the folder for the pictures and the third an image. Without such an
argument the program runs the full tour, with two images:

```sh
build/release/app/tests/starbench_app_tour --channels <folder> <RGB image>
build/release/app/tests/starbench_app_tour <folder> <large RGB image> <large mono image>
```

There are tours for the icons (`--icons`, `--symbols`), the look (`--style`, `--window`), the windows and
tools (`--editors`, `--external`, `--selection`, `--previews`, `--layers`, `--groups`, `--transform`,
`--painting`, `--cloning`, `--gradient`, `--colour`), File › Channels (`--channels`), the File Browser
(`--browser`), the MCP server (`--mcp`) and the start (`--startup`). `--preprocessing` writes about 1400
small synthetic frames itself and shows the Preprocessing window with them at 1366 × 768 and 1920 × 1080.
The top of `app/tests/app_tour.cpp` describes the tours. `STARBENCH_TOUR_ACCENT=violet` and
`STARBENCH_TOUR_THEME=light` choose the colours.

## Packaging and documentation

| Tests | Check |
|---|---|
| `packaging.qt_licences`, `packaging.package_source`, `packaging.names_notice`, `packaging.qt_modules` | the texts and lists that the scripts of a package write |
| `packaging.third_party_sources` | the archive of the sources of the bundled libraries |
| `packaging.release_check`, `packaging.release_check_other_version`, `packaging.release_check_not_a_version` | `cmake/StarbenchReleaseCheck.cmake`, with the tag of the version, another version and no version |

What the scripts do is in [Packaging](packaging.md). The checks of the documentation (`docs.*`) and how to
run them are in [Documentation](documentation.md).

## See also

- [Building](building.md)
- [Documentation](documentation.md)
- [GPU](gpu.md)
- [Recorded figures](recorded-figures.md)
- [Star catalogue services](star-catalogue-services.md)
