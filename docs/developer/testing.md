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
not hold the file, because `build/` is ignored by git. Make it once, at the top of the repository:

```sh
mkdir -p build/xdg/runtime && chmod 700 build/xdg/runtime
cat > build/xdg/env.sh <<END
export XDG_CONFIG_HOME="$PWD/build/xdg/config"
export XDG_DATA_HOME="$PWD/build/xdg/data"
export XDG_CACHE_HOME="$PWD/build/xdg/cache"
export XDG_STATE_HOME="$PWD/build/xdg/state"
export XDG_RUNTIME_DIR="$PWD/build/xdg/runtime"
export STARBENCH_EXTERNAL_TOOL_DISCOVERY=0
END
```

Read it with `. build/xdg/env.sh` in every shell that runs `ctest`, a test program or the program itself.

The tests of the graphical program have a second guard, `app/tests/test_main.cpp`:

- Settings, data and caches go to temporary folders where the variables are not set.
- Accepted licence agreements are kept in memory.
- A request for a file is cancelled when the test does not answer it, and no file is handed to a program
  of the system.
- The search for outside programs is off.
- Qt runs on its `offscreen` platform, so that no window appears.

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
| `STARBENCH_REAL_TOOL_TESTS` | which of three installed outside programs the last test of `tests/external_bridge_test.cpp` runs, see [Bridges](bridges.md); without it that test is skipped |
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
| `tests/fake_external_tool.cpp` | the outside programs behind the bridges. It reads the command lines the bridges build and writes 0.5 × input + 0.25 for every sample. `STARBENCH_FAKE_TOOL` makes it print progress, fail, crash, wait or write something wrong; the list is at the top of the file |
| `tests/fake_curl.cpp` | the program curl. Some host names make it fail, wait or ignore a range |
| `tests/catalogue_test_support.h` | the archive of the star catalogue, with a made-up sky, and a writer of FITS tables |
| `tests/survey_test_support.h` | the service of sky surveys |
| `tests/spcc_fixture.cmake` | the installation of the spectral curves |

**References.** A result is compared with something that does not use the code under test: values worked
out by hand, a plain and slow form written in the test, or a truth the image was made from. Some
references have files of their own:

- `tests/make_dynamic_range_compression_reference.py` is an implementation of the method in NumPy. It
  writes `tests/dynamic_range_compression_reference.h`.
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
| Images, files and headers | `image`, `image_io`, `fits`, `fits_table`, `tiff`, `xisf`, `raw`, `project_file`, `image_export`, `image_preview`, `image_header`, `result_metadata`, `row_reader`, `data_numbers`, `saved_sample_range` |
| Processes in general | `process`, `parameter_set`, `parameter_of_image`, `pointwise`, `reduced_preview`, `removed_part`, `credits`, `script`, `documentation_blocks` |
| Tone | `arcsinh_stretch`, `auto_stretch`, `balanced_stretch`, `curves`, `detail_preserving_stretch`, `display`, `dynamic_range_compression`, `generalised_hyperbolic_stretch`, `invert`, `masked_stretch`, `midtone_stretch`, `star_stretch`, `statistical_stretch` |
| Colour and channels | `add_narrowband`, `broadband_star_colour`, `channel_colours`, `channel_spaces`, `channels`, `colour_balance`, `colour_ranges`, `continuum_subtraction`, `dual_band`, `dual_band_kept_curves`, `green_cast_removal`, `linear_fit`, `lrgb_combination`, `neutral_background`, `pixel_math`, `pixel_math_images`, `saturation` |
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
| GPU | `arcsinh_stretch_gpu`, `document_gpu`, `dynamic_range_compression_gpu`, `exact_gpu_processes`, `fast_gpu_processes`, `float64_gpu`, `frame_combination_gpu`, `gpu`, `integration_gpu`, `masked_stretch_fast`, `midtone_transfer_gpu`, `spirv_float_controls`, `tile_plan`, `tiled_kernel` |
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
agree with the counts. The number of threads and the memory budget do not change the result, and a run
with a GPU device gives the CPU's result with a note.

`tests/integration_gpu_test.cpp` compares the device with the CPU bit for bit. It covers

- every rejection with every combination, every normalisation and weighting, grey and colour, random
  stacks of 3 to 40 frames, and stacks of 1, 2, 70 and 150 frames;
- frames with NaN, infinities and zeros, and pixels with no, one or two finite samples;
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
- `tests/channel_alignment_test.cpp` shifts and scales the channels of colour frames by known amounts. The
  error of a channel and the distance between the colours stay below 0.04 pixels with many stars and below
  0.15 with few. With the option off the results equal hashes taken before the option existed. They
  depend on the mathematical library, so they are compared on Linux on x86-64 only.
- `tests/drizzle_test.cpp` compares the overlap of a drop with a pixel with a count by brute force, and
  colour mosaics with the truth the frames were made from. The way through a distortion model to the frame
  stays within 0.001 pixels of the exact inverse on a frame of 6000 × 4000 pixels, and within 0.1 on a
  small frame with a distortion that is strong for its size.
- `tests/world_coordinates_test.cpp` maps known positions through a solution before and after it is moved
  with the image. The pixels agree within 1e-6.
- `tests/blind_solver_test.cpp` uses blind solvers of its own for the modes, and the stand-in for the
  command line and the answers. No test runs a real blind solver.

### Calibration

- `tests/dark_optimisation_test.cpp` finds the factor of the dark on synthetic nights with moving stars, a
  nebula and a gradient within 1 % of the true 0.72, and other factors (0.5, 1 and 3) within 2 %. The
  plain slope, computed for comparison, scatters by more than 0.1 there.
- `tests/defect_test.cpp`, `tests/cosmetic_correction_test.cpp` and `tests/series_defects_test.cpp` plant
  hot and cold pixels in synthetic frames and check that they are found and that stars stay. The first
  covers a single frame and the defect map, the second the sources and the batch, the third a series.

`tests/line_pattern_removal_test.cpp` adds offsets of rows and columns to a sky with a gradient, stars, a
galaxy and a nebula:

| What is left of the pattern, or changed | Bound |
|---|---|
| Rows, and columns, narrower than 16 lines, root mean square | 0.10 σ |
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
| `tests/broadband_star_colour_test.cpp` | A field of stars with known spectra: spectra within 0.005, or 0.02 with noise; black bodies within 0.03, other types within 0.08; measured colours of bright stars within 0.03, of faint ones 0.06 as root mean square |

### Detail

- `tests/dynamic_range_compression_test.cpp` compares the defaults and every setting with the NumPy
  reference.
- `tests/median_transform_test.cpp` compares the transform with sorting every window, bit for bit.
- `tests/multiscale_detail_test.cpp` compares both transforms and the colour modes with the reference
  form, and measures small scenes with known truth: noise on the sky, halos around stars, dark lanes, the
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
| Files | `camera_raw`, `command_line`, `export`, `file_browser`, `file_browser_uses`, `file_choosing`, `file_requests`, `project_open`, `recent_images`, `saved_samples` |
| Sessions, history and layers | `copy_history`, `history_move`, `history_panel`, `history_text`, `image_session`, `layer_cache`, `layer_device`, `layer_from_image`, `layers`, `mask_images`, `mask_switch`, `new_image_from_layer`, `render_cache_budget`, `variants` |
| Previews and devices | `compute_devices`, `fast_preview`, `preview_keep`, `preview_resolution`, `quick_preview`, `quick_preview_layers` |
| Tools on the image | `clone_stamp`, `free_transform`, `gradient_tools`, `move_tool`, `paint_tools`, `selection`, `selection_tools` |
| Process windows and icons | `command_icons`, `curve_editor`, `direct_processes`, `expression_editor`, `fine_adjustment`, `matrix_editor`, `parameter_form`, `process_icon_file`, `process_icon_settings`, `process_icon_workspace`, `process_icons`, `process_window`, `process_window_defaults`, `script_processes` |
| Windows of single processes | `add_narrowband_window`, `channel_matching`, `channels`, `colour_calibration`, `colour_ranges_window`, `continuum_window`, `dual_band_window`, `faint_star_panel`, `geometry_window`, `gradient_background`, `gradient_window`, `halo_window`, `image_header_window`, `linear_fit_window`, `lrgb_window`, `narrowband_studio`, `object_catalogue_panel`, `pixel_math_window`, `plate_solve`, `plate_solve_icon`, `sky_mosaic_window`, `statistical_stretch_window` |
| Measuring windows | `astro_detective`, `field_contours`, `field_illumination_window`, `observation_tools`, `stack_analysis`, `star_field_windows`, `statistics_window` |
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

- the messages, and the HISTORY of a calibrated frame, name the image and no intermediate file;
- a run is refused while a step works on the image, and after the image was closed;
- a cancelled Calibration writes no result;
- the choice follows an image that is renamed;
- process icons keep an image by its name, and list it as missing when it is not open.

`app/tests/pipeline_window_test.cpp` drives the Preprocessing window from end to end: its pages, own
settings and presets, the findings and the jump to them, a run to stacks with its report, a cancelled run
and its resumption, saved arrangements, an earlier format that is refused, icons, both languages, a narrow
and a wide window and the keyboard.

### Measuring windows

The tests of Statistics, Star Measurement, Aberration Inspector and Field Illumination compare what is
shown with the figures of the engine, for the active image and for a pinned one. The tests decide
themselves when a computation ends. So they can check, without relying on timing, that a late result of an
older request never appears. `app/tests/statistics_window_test.cpp` and
`app/tests/star_field_windows_test.cpp` also check that the cells keep their size and place whatever
values they show, and the texts for copying and for CSV files.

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
- [Star catalogue services](star-catalogue-services.md)

## Figures recorded in the former documentation

No test asserts the measured figures in this section. They were taken over from the former documentation
without being checked again. Each passage stands word for word, with the page it was taken from and its
lines in the former `docs/architecture.md` (commit `26a083b`). […] marks words left out, and other words
in square brackets are added here. Some passages name a bound of a test beside the figures; the bounds
that count are those in the sections above and in the tests.

### Stars and matching

**Second fit of the Gaussian profile.** From [Star profiles](../methods/star-profiles.md), `docs/architecture.md` lines 4438-4515:

> […] One
> second fit suffices: its window holds three times the width found, and in 4341 second fits on
> 6480 synthetic frames a third, larger window was never possible below `largest`. The limit on the
> centre keeps out a faint pair on a slope of the sky that the larger window took as one profile of
> three times their light. On synthetic broad stars (FWHM 10 to 32 pixels, `largest` 16) whose
> region was cut to a radius of 2 to 6 pixels or whose border lay on a bright neighbour, the second
> fit measured 82 % of the Gaussian stars that the first lost for its width, with a median error of
> 0.2 % in FWHM and 0.7 % in flux; of Moffat stars 59 % (exponent fixed) and 36 to 39 % (fitted),
> whose Moffat fits are often wider than their own window, which `largest` caps at 33 pixels. With
> `largest` 32 and FWHM up to 55 pixels it measured 99 % of them. On ordinary synthetic frames it
> adds about one star in 1700 and changes no other, and registration finds the same
> transformations within 0.01 pixels.
>
> […] of synthetic unclipped stars of 15 pixels and more that stand 100 noise
>   widths high, the fixed 5 took most for saturated, and they were then left out of the PSF
>   signal and the figures of the frame.

**Second fit of the Moffat profile.** From [Star profiles](../methods/star-profiles.md), `docs/architecture.md` lines 5475-5499:

> […] Tried on 6480 synthetic frames, a
> second Moffat fit let such runaway fits back in (17 more frames in which one star gave over 5 % of
> the PSF signal with more than twice its light, and the weights of the sloping field of
> `tests/psf_signal_test.cpp` no longer agreed), while no broad star's Moffat window could grow.

**Chance matches and small overlap.** From [Star matching](../methods/star-matching.md), `docs/architecture.md` lines 4517-4557:

> […] the limit
> keeps the chance that a wrong proposal passes below about 2e-4 for any E (for E = 1 a Poisson
> count reaches 7 with a probability of 8e-5), and further below for larger E. Frames of another
> part of the sky (synthetic, four fields) paired at most 9 stars where E was 2.6 to 3.6 and the
> limit 15 to 17; true matches pair more than 60 stars in the tests and about 1900 on real frames.
>
> […] On synthetic fields of 1000 to 3000 stars it
> registers frames turned by 180 degrees that overlap the reference by 33, 20, 15 and 10 % (0.01 to
> 0.03 pixels from the true map), where the first search found frames below about 33 % none; in
> 7000 trials of random lists of 20 to 2000 stars against each other it accepted none, as the first
> search alone.

**Weights and models of the alignment.** From [Star Alignment](../procedures/star_alignment.md), `docs/architecture.md` lines 4559-4601:

> […] So the faint stars, many but each uncertain by 0.1 to 0.2 pixels, do not outweigh the
> bright ones: in the test with a third of the stars missing and half the exposure the unweighted
> fit was up to 0.14 pixels off the true map, the weighted one stays below 0.1.
>
> […]
>
> Differential atmospheric refraction compresses the field along the vertical by an amount that
> changes with the altitude, which a similarity cannot follow and an affine map does to well below a
> pixel over the frames of amateur instruments. A sensor tilted a little against the focal plane
> maps the sky onto the pixels through a perspective; frames taken on one side of the meridian share
> it, so an affine map between them suffices, but after a meridian flip the camera is turned by 180
> degrees against the sky and the perspective of the two frames differs. On real frames of a small
> refractor (3840 x 2160 pixels, about 1900 pairs each) the affine map left an RMS residual of 0.14 to
> 0.15 pixels across the flip against 0.04 to 0.06 on the same side; the projective map brought the
> flipped frames to 0.06 to 0.08 and left the others as they were. So `projective` is the default,
> and it means: projective where the stars show perspective, affine otherwise.
>
> […]
>
> Perspective terms the stars do not measure would
> only add noise towards the corners: in the test with a third of the stars missing and half the
> exposure (about 27 pairs) an unconditional projective fit was 0.15 pixels off the true map at the
> corners, the affine one below 0.1.

**Undersampled stars.** From [Star Alignment](../procedures/star_alignment.md), `docs/architecture.md` lines 4750-4795:

> - *Undersampled stars.* Where the reference's median FWHM is below 1.6 pixels (`undersampled_fwhm`)
>   and at least one frame is resampled (not a single reference written as it is, nor a run whose
>   other frames all failed before), `register_frames` and `align_image` warn once
>   (`undersampled_warning`; Star Alignment's console, the Preprocessing report, the command line,
>   Python and MCP): resampling
>   widens such stars and lowers their peaks (Lanczos-3 with t = 0.3, over sub-pixel shifts: FWHM
>   +36 % and peak 0.81 of the pixel-integrated truth's at 1 pixel, +21 % and 0.86 at 1.2, +7 % and
>   0.94 at 1.6, +2 % and 0.97 at 2), while it keeps their light, and Drizzle Integration works from
>   the frames without resampling them. 1.6 pixels is where the widening falls to about 7 % and the
>   plain clamp's error in star light to 0.5 % on average.

**Reach of the kernel under a distortion.** From [Star Alignment](../procedures/star_alignment.md), `docs/architecture.md` lines 4750-4795:

> […] the reach of the clamp's light takes the derivative of the correction into
>   account, the widest over the cells of the grid, so that a map gets the same reach whether the
>   matrix or the distortion expresses it (an enlargement by 2 along x expressed by the distortion
>   reached 3 pixels instead of 6 before) […]

**Channels aligned each by itself.** From [Channel alignment](../methods/channel-alignment.md), `docs/architecture.md` lines 4857-4955:

> […] A full transformation per
>   channel was measured against it on synthetic frames whose channels have their own shifts and
>   scales (`tests/channel_alignment_test.cpp`): with 600 stars the largest error of the map over
>   the frame is 0.0105 pixels for the shift and scale against 0.0122 for a full transformation
>   per channel, and the colours lie 0.0064 against 0.0139 pixels apart; with 30 stars 0.062
>   against 0.077 and 0.039 against 0.054.
>
> […] The limit
>   of 8 was measured on 8 random fields of 3 frames with three channels each (map error over the
>   frame, mean and worst):
>
>   | Stars (pairs) | shift and scale | shift only |
>   |---|---|---|
>   | 16 (10) | 0.105 / 0.176 px | 0.197 / 0.334 px |
>   | 20 (13) | 0.084 / 0.156 px | 0.176 / 0.293 px |
>   | 30 (21) | 0.039 / 0.073 px | 0.147 / 0.258 px |

**Cost of aligning the channels.** From [Star Alignment](../procedures/star_alignment.md), `docs/architecture.md` lines 4857-4955:

> - *Cost.* Three more star measurements per frame and a resampled reference: 4 frames of 640 x 480
>   pixels take 0.62 to 0.69 s instead of 0.28 to 0.36 s, 4 frames of 4000 x 3000 pixels on 64
>   threads 11.0 s instead of 3.7 s. A frame holds 2 x width x height floats more at once (the
>   plane of a channel and its result).

**Last fit of the plate solver.** From [Plate Solve](../procedures/plate_solve.md), `docs/architecture.md` lines 8711-8871:

> On synthetic fields with a distortion of order 3 or 4 and stars moved by 0.2 to 0.3 pixels at
>    random, the last fit with the deeper stars paired 5 to 40 times as many stars as with the
>    search's (2250 instead of 440 on a field of 1600 by 1200 pixels; 18000 instead of 2500, and
>    17000 instead of 450 in a sparser sky, on fields of 6000 by 4000 pixels) and cut the largest
>    error of the solution across the image, at the corners, to between a tenth and two thirds of
>    that of the fit to the search's stars, mostly to a quarter or a third. Beyond 20000 image
>    stars the corners gained little: the model
>    rather than the number of pairs limits them, and a SIP order below the distortion's leaves
>    errors of pixels however many stars there are. Weighting the pairs by the signal to noise of
>    their image stars (the Cramér–Rao bound of a profile's position in white noise) did not
>    improve the corners there: the rejection of pairs beyond 3.5 standard deviations already leaves
>    out the few faint stars with poor positions, and the common scatter of all stars dominates.

**Distortion spline: accuracy.** From [Distortion spline](../methods/distortion-spline.md), `docs/architecture.md` lines 4633-4635:

> In the test with a cubic distortion of up to 1.8 pixels and a turn of 179.3 degrees the
> matrix alone is 0.9 pixels off the true map at worst and 0.2 as root mean square; with the spline
> 0.06 and 0.02.

**Distortion spline: lopsided stars.** From [Distortion spline](../methods/distortion-spline.md), `docs/architecture.md` lines 4645-4656:

> […] on synthetic frames with coma growing to the corners around an axis off the
> centre, turned by 180 degrees, the projective matrix was 0.06 pixels off the true map as root mean
> square (0.17 at worst), with the spline 0.065 (0.23 at worst). The
> paired test […] [of the spline against the matrix, on pairs the spline was not fitted to]
> now leaves the matrix there on frames of the usual noise and keeps a spline for
> a real lens distortion across the flip (0.01 to 0.02 pixels from the true map against 0.05 to 0.1
> for the matrix), but on frames of very low noise the coma's field is measured as clearly as a
> distortion and the spline is kept. Positions measured on the core alone (a centroid weighted by a
> Gaussian narrower than the star) take less of the coma: a window of 0.85 times the star's width
> lowered the error across the flip from 0.033 to 0.028 pixels, one of 0.5 times to 0.020, but on
> symmetric stars the same windows widened the scatter of each position by 5 to 60 % (a window as
> wide as the star is the maximum-likelihood position of a Gaussian, as the fit), so the positions
> stay those of the fit.

**Clamp of a widened kernel.** From [Interpolation](../methods/interpolation.md), `docs/architecture.md` lines 4685-4703:

> The value of a
> widened kernel is an average over that lobe [its central lobe]; held to the four nearest samples it
> could lie far
> from it ([…] the light made
>   could not be taken back: the mean of binary noise rose by 0.047 of its standard deviation at a
>   reduction by 4, 0.006 at 3; periodic patterns of periods 2 to 10 rose by up to 0.11 at 4, 0.05
>   at 3 and 0.004 at 2, nothing measurable below 2). With floor(f) [samples on each side, f the widening]
>   every one of those patterns and
>   noises keeps the unclamped kernel's sum to rounding, at reductions by 1.3 to 4. Below a
>   widening of 2, which covers registration at ordinary scales, the result is the same as with the
>   four nearest samples, bit for bit; round(f) would also take samples from the negative lobes from
>   1.5 on, ceil(f) already at 1.03 (rings next to a 500 σ star 5 % deeper there). Measured with
>   Lanczos-3 and t = 0.3 [t is the ringing limit] at reductions by 1.5 / 2 / 3 / 4 (by 1.5 the rule is
>   that of the four
>   nearest): the level of Gaussian and Poisson noise within 0.0001 of the result's standard
>   deviation of the unclamped kernel's and its standard deviation within 0.1 % of it (0.9995
>   of it at 4 with the four nearest); the light of Gaussian stars of FWHM 1.2 to 8 on a flat sky
>   kept exactly (with the plain clamp 1.18 / 1.34 / 1.52 / 1.59 at FWHM 1.2); next to 500 σ stars
>   of FWHM 1.2 on noise the darkest pixel within 6 result pixels −3.5 / −5.6 / −8.8 / −13.3 times
>   the result's noise (the four nearest −3.5 / −4.9 / −7.0 / −10.4, the clamp alone −4.5 / −6.5 /
>   −10.1 / −14.8, the unclamped kernel −25 / −29 / −26 / −21), the light within 8 pixels that of the
>   unclamped kernel (the four nearest kept 0.4 % more at 3).

**Compensated clamp: where nothing is taken.** From [Compensated clamp](../methods/compensated-clamp.md), `docs/architecture.md` lines 4715-4721:

> Where less lies above the bound [the lower bound of the clamp, within the reach]
>   in all than the light to be taken, nothing is taken and the pixel keeps the clamped value, rather
>   than going below the bound: where a star's core lies beyond the result's edge or in a hole, and
>   in the interior wherever a pixel is lifted to its bound among pixels that all lie at or near
>   theirs. The rule does not exclude the last, but none was found: on periodic patterns of periods 2
>   to 10, binary and uniform noise at reductions by 1.3 to 4, Gaussian and Poisson noise, Gaussian
>   stars and 500 σ stars on noise the sum of the result is the unclamped kernel's to rounding.

**Compensated clamp: pixels below their own bound.** From [Compensated clamp](../methods/compensated-clamp.md), `docs/architecture.md` lines 4724-4729:

> Keeping every pixel at its own bound would take a plane of bounds as large as
>   the result and leave made light untaken (0.01 to 0.06 % of the light of 500 σ stars of FWHM 1 to
>   1.2), while the pixels that end below their own bound (0.1 to 1.6 % of them) lie little below
>   it: on a real frame of 2048 × 2048 pixels shifted, turned and scaled, at most 1.1 times the noise
>   for pixels whose bound lies near the sky (3.2 times on the flank of a star, 12 times the noise
>   above the sky), next to 500 σ stars of FWHM 1 to 2 at most 0.17 times.

**Compensated clamp: light and shape of the stars.** From [Compensated clamp](../methods/compensated-clamp.md), `docs/architecture.md` lines 4732-4749:

> It [the pass that gives the light back] keeps the sum of every channel to rounding
>   (the unclamped kernel's), the light of every star (a
>   shift exactly, a turn or a scale within the aliasing of the kernel itself, half a per cent per
>   star for a star of 1 pixel), a hot pixel's light and the ratios of colour channels, and adds no
>   ring: next to a 500 σ star of FWHM 1.2 on noise the darkest pixels lie where the clamp put them
>   (−1.58 σ with t = 0.3 [t is the ringing limit]), and the light within 8 pixels is kept to 0.06 %
>   (the plain clamp kept
>   7.5 % more). Measured on Gaussian stars over sub-pixel shifts (`tests/clamped_light_test.cpp` and
>   the measurements behind this section), with t = 0.3: peak against the plain clamp's 0.92 at FWHM
>   1, 0.96 at 1.2, the same from 1.6 on (1 % higher at 2), the FWHM within 1 % of the plain clamp's;
>   sky level unbiased (within 0.0003 σ, also on Poisson noise of mean 3, which the plain clamp raised
>   by 0.003 to 0.004 σ) and noise estimate unchanged (within 0.1 %). Whole-pixel moves, flips and
>   quarter turns still copy the samples bit for bit. Frames registered or reprojected before differ
>   in star light: with the plain clamp a Gaussian star of 1 pixel kept on average 9 % more light than
>   it had (−1 to +21 % per star), of 1.2 pixels 5 % (−2 to +14 %), of 1.6 pixels 0.5 % (−7 to +3 %),
>   from 2 pixels on −0.4 % (down to −5 %); stars of Moffat profile (β = 4) less than half of that;
>   only stars brighter than about 100 times the noise at the peak. Bicubic changed about half as
>   much. The colour ratios of stars changed where the channels' seeing differs (red against green
>   +3 % in a stack with 1.2, 1.5 and 1.9 pixels).

### Background

**Black point from the darker half.** From [Sky background](../methods/sky-background.md), `docs/architecture.md` lines 349-370:

> On
>     synthetic skies (12 seeds; narrow, quantised and dark sky peaks, nebulae, gradients) the
>     statistic of the darker half met the pedestal less k noise widths within 0.4 noise widths
>     except under a gradient […]

**Pull of the noise on the scale.** From [Background surfaces](../methods/background-surfaces.md), `docs/architecture.md` lines 6819-6822:

> […] the reference's noise e in X [the reference, with H the smoother that gives the gradient and
> sigma_i the noise at place i] adds E[e_i (e - H e)_i] = sigma_i^2 (1 -
> H_ii) to every diagonal product and would pull the scale towards 0 (by 10 to 20 % in the noisy
> synthetic references of the tests).

**The reference's own gradient.** From [Gradient Removal by Reference](../processes/reference_gradient_removal.md), `docs/architecture.md` lines 6846-6848:

> In the synthetic test (rho = 4 [the reference's field is rho times as wide as the image's], a
> reference gradient of a
> plane plus a dome), as shares of the nebula's peak: As it is 0.41 against the bound A_R [the amplitude
> of the reference's gradient over its field] / rho of
> 0.40, a plane 0.31 against the dome's A_R / rho^2 term of 0.32, a curved surface 0.07.

**Error of the scale and the vignetting part.** From [Gradient Removal by Reference](../processes/reference_gradient_removal.md), `docs/architecture.md` lines 6879-6892:

> Noise in the reference is corrected for in the mean, but not all of its effect is in the
>   stated error: in the synthetic colour test with the default reference's noise, the channels
>   with 0.8 and 0.6 of the structure's contrast came out 9 and 11 % high, several stated errors
>   (2 % for the full contrast; within 1 % without noise). […]
>
> Vignetting part: the fall of B [the scale, which this part lets vary over the field] is fixed by
> the structures, which in a field with one central
>   nebula weigh unevenly; in the test the fitted range 0.76 to 1.10 stands against 0.78 to 1.11,
>   and a field without vignetting gives 0.96 to 1.02 rather than 1.

**Accuracy with an open reference image.** From [Gradient Removal by Reference](../processes/reference_gradient_removal.md), `docs/architecture.md` lines 6898-6907:

> […] one invented sky of a large faint nebula, clumps
> and stars seen as a 900 x 600 image at 4 arcseconds with a gradient and as a reference four times
> as wide at 12 arcseconds, turned, with wider stars, 0.6 times the gain, saturated stars and noise.
> As shares of the nebula's peak, the departure of the fitted background from the gradient added
> (largest, rms): 0.07, 0.010 here against 0.64, 0.28 for Gradient Removal's flexible surface and
> 1.05, 0.27 for its polynomial; saturation in either image 0.07; about 60 % coverage 0.05 over the
> covered part; a mirrored reference whose solution says so 0.04. […]
> vignetting (largest departure 0.06 with the part, 0.11 without) […]

**Accuracy with a survey as the reference.** From [Gradient Removal by Reference](../processes/reference_gradient_removal.md), `docs/architecture.md` lines 7015-7021:

> […] The process, [in the tests, with an invented sky and an invented map in place of the survey's,]
> on a field of 4.5 x 3 degrees at 18 arcseconds with a nebula of 0.67 degrees (sigma), stars,
> noise and a gradient, against the map of the same sky without stars at 6': the departure of the
> fitted background from the gradient (largest, rms, as shares of the nebula's peak) is 0.05,
> 0.015, against 0.95, 0.28 for Gradient Removal's flexible surface and 0.52, 0.15 for its
> polynomial; the scale comes out 0.00105 for 0.001 (0.00101 on the Python test's field of 5 x 3.4
> degrees at 90 arcseconds, where the clumps of 4' to 8' are near the size of a star).

### Calibration and cosmetic correction

**Hot pixels in a series: few positions.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 4057-4214:

> The study of few positions (192 x 192 pixels, 20 frames, 4 runs
> each, seeing 0.95 to 1.05 times FWHM 1.2, 1.5, 2 and 3 pixels; a star counts as cut where it loses
> more than 1 % of its peak in the stack, the mean over the frames of the most the marks take from one
> of its pixels): two positions 0.3, 1 and 3 pixels apart, in half the frames each or nine of ten in
> one; a meridian flip (the second half, or the last two, of the frames turned by 180 degrees about
> the centre, with an offset of 0 or 0.6 pixels, stars near the centre); undithered narrowband raw
> colour (bright undersampled stars on red photosites, a hundredth of their light in green and blue, 6
> or 40 stars); undithered monochrome with 6 stars. Without the protections, raw colour lost a star in
> four cases: the flip with an offset at 1.2 and 1.5 pixels (one faint star each, 53 and 54 % of its
> peak; kept by (2) [its pixels of the other colours hold the light of a star]), two positions 1 pixel apart in half the frames each at 3 pixels (one star more
> than its peak; kept by (1) [too far above its neighbours in the average of the series]), narrowband with 40 stars at 3 pixels (13 stars of four runs, up to 80
> %; kept by (1)) and narrowband with 6 stars at 1.2 and 1.5 pixels without cosmic-ray hits (22 and 23
> stars, their whole peak; kept by (1) and by (3) [too few stars to measure their width]). With them no star lost more than 1 % in any case,
> and the hot pixels of 3 noise units found stayed the same in every case (none, before as after, in
> the runs of 6 stars and at 1.2 pixels).

**Hot pixels in a series: the choices.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 4057-4214:

> The study behind these choices (synthetic, 512 x 512 pixels, sky levels 0.8 to 1.5 times one
> another with gradients, pedestals in two frames, seeing 0.85 to 1.15 times the FWHM per frame, 260
> stars of 4 to 3000 noise units, a few saturated, 60 hot pixels each of 2, 3, 5, 8, 12 and 25 noise
> units at fixed places (5 of each in the flanks of stars), cold pixels of -5 and -10, 40 cosmic-ray
> events per frame, dithering of up to 4 pixels or none): with 35 dithered monochrome frames the
> series finds 77 to 88 % of the hot pixels of 3 noise units (FWHM 3 to 1.2 pixels; the test of a
> single frame finds none of them and at most 6 % of those of 5), with 20 frames 77 to 90 %; raw
> colour frames 75 to 83 %. Undithered, the stars hold the width of A down: 2 % at 1.2 pixels, 35 %
> at 1.5, 85 to 87 % at 2 and 3, and 63 to 92 % of the hot pixels of 5 noise units. No star lost
> more than 1 % of its peak to the series' marks, dithered or not, monochrome or raw colour (one
> faint star in one raw colour run of 20 frames excepted, beside a mark of the noise; frames in few
> positions, above [the passage before this one], are the cases where the vote alone did not keep stars); marks of no
> defect were 0 to 12 in a quarter of a million pixels. The noise of a clipped mean stack of
> undithered frames of 1.2 pixels fell from 1.59 to 0.96 (in thousandths, clean 0.92). A trimmed
> mean or a median for A broke the shapes of dithered stars in A and gave hundreds of false marks;
> limits of 4, 5 or 6 noise units gave the same marks, since the stars and the vote bind; without
> the vote 1100 to 2200 false marks, with eight frames of ten 1 to 3, with nine 0 to 3.

**Detection in a frame.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 3662-3888:

> On synthetic frames of Gaussian stars of FWHM 1.2, 1.5, 2 and 3 pixels (each star 0.9 to 1.1
> times it, ellipticity up to 1.3, centres anywhere within a pixel, 5000 stars with peaks of 3 to
> 3000 noise units, two of three below 40) with the shot noise of a sky of 4 and of 400 electrons,
> and 3000 isolated hot pixels of 4 to 10 noise units between them, the automatic f is 1.07, 1.28,
> 1.65 and 2. The share of the hot pixels found rises from 0, 0.1, 12 and 40 % to 17, 31, 53 and
> 63 % with the dark sky (22, 37, 55 and 63 % with the bright one); of those of 6 to 8 units from
> 0, 0, 8 and 36 % to 17, 29, 59 and 72 %. No star's peak lost more than 5 % except one of FWHM 3
> with the dark sky; the light taken from stars stays below 2 parts in a million. In a stack of 12
> frames shifted by whole pixels, with the dark sky and warm pixels of 5 to 8.5 units that show in
> one to three frames, the noise the warm pixels add to the stack falls by a fifth at f = 1.2 and
> by four fifths at f = 3; between 2 and 8 of about 4500 stars (0.04 to 0.18 %) lose more than 10 %
> of their peak, faint stars of 3 to 8 noise units per frame whose peak noise lifted it past the
> test in a frame, against none before. On calibrated narrowband frames of 61 megapixels with a
> dark sky, undersampled (automatic f of 1.14 to 1.2), the isolated pixels more than 5 noise units
> above the median of the 7 x 7 square around them and away from stars fall by 20 to 24 % (by less
> than 1 % before); of about 21 400 measured stars per frame, 2 to 9 lost more than 10 % of their
> peak, and those looked at were elongated groups of separate single pixels or a lone pixel beside
> a faint star, not a star's own core.

**Automatic star width.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 3662-3888:

> Hot pixels do not enter it: the measurement rejects spots narrower than
> half the median width of its stars, and a thousand planted hot pixels beside 64 stars move it by
> less than 0.02 pixel. For pixel-integrated stars that fit is wider than the profile's own FWHM
> (Gaussian 1.2 → 1.37, 1.5 → 1.64, 2 → 2.10; Moffat β = 4: 1.2 → 1.51, 1.5 → 1.78), and the share of
> light the test takes begins between 1.0 and 1.1 times it; 0.8 x keeps all the light of every star
> of FWHM 1.2 to 3 pixels, Gaussian and Moffat (β 2.5 and 4), in synthetic fields and finds the
> strong hot pixels and all cold ones, while 2 pixels took 22 to 30 % of the light of Gaussian stars
> of FWHM 1.2.

**Plain slope of the dark.** From [Calibration](../procedures/calibration.md), `docs/architecture.md` lines 3313-3512:

> A plain slope of the light on D over these samples lets every star, nebula and gradient under
> them enter with its full signal, and moves from frame to frame with the field: on a synthetic
> night of 10 frames of one factor 0.72 with moving stars, a nebula and a gradient
> (`dark_optimisation_test.cpp`) it ranges from 0.68 to 0.86, and a bright star core on each of 40
> of the strongest hot pixels takes it to 1.5.

**Error of the dark factor.** From [Calibration](../procedures/calibration.md), `docs/architecture.md` lines 3313-3512:

> On the
> synthetic night k lies within 0.3 % of 0.72 in every frame (standard error 0.0013 to 0.0015, the
> leverage adding up to 10 % to the classic error); on frames without stars it agrees with the
> plain slope within their errors.

**Line pattern removal: results.** From [Line Pattern Removal](../processes/line_pattern_removal.md), `docs/architecture.md` lines 4281-4352:

> **Tested** (`tests/line_pattern_removal_test.cpp`, `python/tests/test_preprocessing.py`, the CLI
> test `cli.cosmetic_correction_line_pattern`, the app tests "Cosmetic Correction removes the line
> pattern when asked" and "cosmetic_correct_frames removes the line pattern"), on a synthetic sky of
> 480 x 360 pixels with noise sigma, a gradient of 6 sigma, 150 stars, a galaxy of 40 sigma that
> fills half the width of 100 rows and a faint nebula, and offsets of 0.9 sigma per row (white and a
> wave of 7 rows), 0.4 sigma per column, a column offset by 4 sigma from row 200 and a row by
> 3 sigma from column 300:
>
> | Measure                                                     | Bound          | Result        |
> |-------------------------------------------------------------|----------------|---------------|
> | Rows narrower than 16 lines, rms of what is left            | < 0.10 sigma   | 0.06 sigma    |
> | Columns narrower than 16 lines                              | < 0.10 sigma   | 0.07 sigma    |
> | Rows in all (the broad part of white offsets stays)         | < 0.20 sigma   | 0.15 sigma    |
> | Partial column and row, each part against its neighbours    | < 0.25 sigma   | 0.02 to 0.13  |
> | Rows beside the galaxy (dark band)                          | < 0.05 sigma   | 0.025 sigma   |
> | The same with a plain median per row                        | below -1 sigma | -1.9 sigma    |
> | Gradient: worst mean of 60 x 60 blocks of what is left      | < 0.15 sigma   | 0.05 sigma    |
> | The same with a plain median per row                        | above 2 sigma  | 3.1 sigma     |
> | Frame without a pattern, mono and raw colour                | unchanged      | bit for bit   |
> | Noise about the background after / before (of sigma)        | 0.95 to 1.1    | 1.00 / 1.38   |
> | Raw colour frame, each colour: rows narrower than 8 lines,  | < 0.2          | 0.06 to 0.11  |
> | what is left over what there was                            |                |               |
> | Raw colour frame: level of each colour moved                | < 0.02 sigma   | < 0.002 sigma |

**Star test: least sharpness of a star.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 3752-3757:

> For a given FWHM a Gaussian puts more light into its centre than
> the profiles of A. F. J. Moffat (Astronomy and Astrophysics 3, 1969, 455-461), so it is the safe
> bound: at f = 1 [f is the FWHM in pixels], ρ [the smallest ratio of the third brightest neighbour to
> the pixel itself in a star] is 0.086 for a Gaussian and 0.164 for a Moffat profile with β = 2.5. ρ is
> 0.019
> at f = 0.7, 0.154 at 1.2, 0.27 at 1.5 and 0.59 at 2.5. With 0.8 ρ and the margin 2σ, a lone hot
> pixel on a flat background is found only above 2 / (0.8 ρ) noise units: 29 at f = 1, 9 at 1.5,
> 4.3 at 2.5.

**Weak hot pixels in undersampled frames.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 3763-3768:

> In undersampled frames the test […] [of the third brightest neighbour, without the finer one of the
> direct neighbours] finds almost
> none of the weak hot pixels: at the automatic f [the FWHM in pixels] of 1.1 to 1.2 that such frames
> get, a lone pixel
> needs about 20 noise units, and the third brightest of eight neighbours lies about half a noise
> unit above the background by noise alone, which raises the bound further. Pixels of 5 to 9 noise
> units, which a sensor's warm pixels give in some frames and not in others (so that the series
> detection rightly leaves them out), stay in each frame and add to the noise of the stack.

**The finer star test.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 3775-3791:

> q(f) is the smallest ratio of the mean of the four direct neighbours to the pixel in a star of
> FWHM f, found as ρ is [for a Gaussian star, the least over all positions of its centre in a pixel]
> (0.157 at f = 1, 0.240 at 1.2, 0.365 at 1.5, 0.539 at 2, 0.746 at 3) […]
>
> The
> test is left out where one of the four is missing or not valid or lies more than 3 noise units
> below the background: a dead or cold pixel beside a star's peak pulls m [the mean of the four direct
> neighbours] down, and the third
> brightest neighbour alone keeps the star as before. A median of the four instead of the mean
> finds more pairs of hot pixels but fails in that case too; weighting the diagonal neighbours in
> raised the share of weak pixels found by at most 3 points.

**Map pixels in stars.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 3843-3845:

> Stars drift and are dithered over the sensor, so some fall on a hot pixel
> of the map. Its median of neighbours then cuts the star's peak: in a test on real frames, pixels
> of the map in the cores of faint stars took up to a third of the star's flux.

**Hot pixels in a series: fewer than 8 frames.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 4113-4115:

> […] with 6
> frames the vote no longer kept a chance agreement of the noise apart from a defect (false marks 10
> and a star cut in the study [the passage "Hot pixels in a series: the choices"]).

### Normalisation, weights and integration

**Automatic rejection of the masters: simulations.** From [Pixel rejection](../methods/pixel-rejection.md), `docs/architecture.md` lines 2296-2324:

> […] The choice
> from 6 frames on rests on simulations of the
> methods with normally distributed samples (limits 4 and 3), clean, with 1 % of the samples hit
> by cosmic rays of 5 to 100 σ, and with one frame 5 σ too bright. `sigma_clipping` leaves out
> almost no good sample (0.1 % or less) and gives the noise of the plain mean on clean data, but
> one outlier among n samples lies at most (n - 1) / sqrt(n) of their standard deviations from
> their mean, below 3 up to 10 frames: up to 9 frames it leaves every cosmic ray in, with 10 it
> leaves 27 %, with 15 4 % and with 30 0.4 %. With few samples the MAD varies much from pixel to
> pixel, so `robust_sigma_clipping` leaves out more good samples than the nominal tails (0.14 %),
> mostly from the high side: 4.8 % with 6 frames, 3.7 % with 9, 1.9 % with 15, a noise 8 to 10 %
> above the plain mean's up to 9 frames; but it leaves only 1 to 2 % of the cosmic rays in.
> `winsorised_sigma_clipping` leaves out 0.2 to 0.4 % of good samples, and from 10 frames on
> leaves fewer cosmic rays in than `sigma_clipping` (1.6 % with 10) with a noise within 1.5 % of
> the plain mean's from 12 frames on; below 9 frames it misses 5 to 25 % of them. Fewer than 6
> frames give no usable spread. […]
> Its limits are shares of the pixel's level, not of its noise. On frames whose level L lies far
> above the noise σ, such as flats, it keeps the good samples. In runs of `combine_frames` on 3 to
> 5 frames of normally distributed samples (the error of the master measured from the truth)
> with L/σ = 100 or more it leaves out none, and the noise is that of the plain mean, where
> `min_max` (of one sample at each end) is 16 % noisier with 3 frames, 9 % with 4 and 7 % with
> 5; an outlier is left out once it lies more than 0.1 L above the median, so with L/σ = 1000
> one of 100 σ, at that limit, stays in about half the time. With L/σ = 30 it leaves out 0.2 to
> 0.3 % of good samples and the noise is about 2 % above the plain mean's. With L/σ = 10 it
> leaves out 13 to 16 %, more above the median than below, and the error is 9 % (3 frames) to
> 25 % (5 frames) above `min_max`'s. For frames whose median is near 0 (L/σ = 0.5, a dark with
> the bias subtracted) it leaves out 16 to 74 % of the samples, and with 4 frames, where every
> sample of a pixel would go and none does, three of four outliers stayed in.

**Weights of resampled frames.** From [Frame weights](../methods/frame-weights.md), `docs/architecture.md` lines 2465-2529:

> The measuring comes with one caution:
> on frames resampled by registration the stars are softened and the noise reads low, and on
> synthetic frames (six frames with small shifts and rotations, Lanczos-3) the weight of a frame
> identical to the reference moved by a third (1.075 to 0.718) where the noise weight moved by 8 %.
> That is why the noise weight stays the default.

**A scale that changes across the frame.** From [Local Normalisation](../procedures/local_normalisation.md), `docs/architecture.md` lines 2966-3221:

> The choice was made on synthetic frames of 1024 x 1024 pixels, with stars of FWHM 3 measured as
> above, with and without 5 % of the ratios made outliers by up to a factor of 2.5, and 64 to 128
> frames of other seeds per row; the errors are of k against the truth (the root mean square over
> the frames of the error at their corners):
>
> | stars measured | change across | one k | plane where it applies | plane always |
> |---|---|---|---|---|
> | 10 to 16 | none | 0.79 % | 0.80 % (1 frame of 80 has one) | 0.84 % |
> | 15 to 37 | none | 0.50 % | 0.50 % (none has one) | 0.77 % |
> | 15 to 37 | 10 % | 3.94 % | 1.05 % | 0.73 % |
> | 49 to 101 | none | 0.37 % | 0.37 % (none has one) | 0.53 % |
> | 49 to 101 | 2 % | 0.81 % | 0.77 % | 0.52 % |
> | 49 to 101 | 10 % | 4.03 % | 0.57 % | 0.57 % |
> | 230 to 410 | none | 0.22 % | 0.22 % (none has one) | 0.26 % |
> | 230 to 410 | 10 % | 3.88 % | 0.28 % | 0.28 % |
> | 230 to 410 | 20 % | 7.82 % | 0.57 % | 0.57 % |
> | 830 to 1310 | 10 % | 4.05 % | 0.28 % | 0.28 % |
>
> Without a gradient 1 frame of the 464 got a plane and the rest keep the mean unchanged; with
> one the plane takes the place of the mean once the change stands out from the scatter of the
> stars. A plane fitted always would double the error of sparse frames without a gradient, and a
> surface of the second order, tried as well, was worse than the plane wherever the change is linear
> and with few stars (up to 60 % at a corner from 10 to 16 stars). A change that is not linear, such
> as the edge of a cloud across the frame, the plane follows in part: from 230 to 410 stars, for a
> change of 10 % it leaves 2.2 % at the corners instead of 6.6 %, where a surface of the second
> order would leave 0.6 %. A change that rises from the middle to every edge, which no plane has,
> keeps the mean. Stars in one corner of the frame alone (a third of it each way) never carry a
> plane: without the test of their spread a plane from them would be wrong by up to 25 % at the
> opposite corner. Their spread each way is about 0.1 of the frame. Stars in four small groups at
> the corners of that third (at 0.01 and 0.33 of each side, a standard deviation of 0.01 each) pass
> the test each way with 0.16, but their leverage at the far corner is about 54, and the plane from
> them is not safe: on star ratios with the scatter of signal-to-noise ratios from 40 to 400 and 5 %
> outliers, 40 to 600 stars and 200 frames per case, the worst error of k over the frame went from
> the mean's 3 to 14 % to the plane's 15 to 59 % for a change that rises from the middle to every
> edge, and from 4 to 18 % to 6 to 32 % for the edge of a cloud on the far side, while it improved
> on a linear change (from 9 % to 2 % for 10 % across and 600 stars). The limit of the leverage
> keeps them out, as it keeps out stars within 3 pixels of a diagonal, whose planes were off by 60
> to 130 % at worst; for stars spread over the whole frame it changes nothing. Stars that cover
> only 55 % of the width (leverage about 25) mostly lose the plane too: it improved a linear change
> and doubled the error of one that rises to every edge. The fit takes about one and a half times as
> long as the rejection for the mean, little beside the rest of a frame's model.

**Aperture correction.** From [Local Normalisation](../procedures/local_normalisation.md), `docs/architecture.md` lines 2966-3221:

> **Aperture correction.** An aperture of a fixed number of each image's own FWHMs does not hold the
> same share of a star's light in a frame whose seeing differs from the reference's: the FWHM of the
> fitted Gaussian follows the width of a star only in part where the pixels sample it coarsely or the
> profile has wings, and the pixels that the edge of the aperture cuts count with the share of their
> area, which for a narrow star is not the share of its light. On synthetic frames (400 stars on 768
> by 768 pixels, reference FWHM 3 pixels, stars integrated over the pixels, 8 fields, frame FWHM 0.6
> to 1.6 times the reference's) k was off by +1.9 to -0.7 % for Gaussian stars, -0.2 to +0.4 % for
> Moffat stars of beta 4 and -1.8 to +1.2 % for beta 2.5; a growth of 2 brought the Gaussian error
> under 0.1 % but left beta 2.5 at -0.9 to +0.8 %. Measuring both images with the radius of the wider
> one is far worse (-11 to +11 % at growth 1), as a narrow star's aperture then holds nearly all its
> light and a wide star's not. So the reference's stars and each frame's are measured a second time,
> at the same positions and with the same stars found, in a wide aperture of 2.5 FWHMs (at least half
> a FWHM beyond the aperture of the ratios; the annulus from 1 to 3 FWHMs beyond it), and k and its
> slopes are multiplied by
>
>     Q = (sum of wide_R / sum of small_R) / (sum of wide_T / sum of small_T)
>
> over the single stars: usable in all four measurements, with a signal to noise ratio of at least 40
> in the reference's wide aperture (the quiet reference alone chooses, so that the frame's noise does
> not choose the stars), and no other star that the reference shows within the outer edge of the wide
> annulus of the wider image. A star whose own ratio lies more than 4 robust standard deviations from
> the median is left out (one merged neighbour moved Q by 0.7 % in a test). Q is the classic aperture
> correction of stellar photometry (P. B. Stetson, "On the growth-curve method for calibrating
> stellar photometry with CCDs", PASP 102, 1990, 932), here as the ratio of the two images'
> corrections. It is applied only where it differs from 1 by more than 3 of its standard errors
> (linearised in each star's share of the four sums), so that a frame of the reference's seeing, or a
> noisy one, keeps the k of the small aperture rather than taking on the noise of the wide one, which
> is 2 to 3 times larger. With fewer than 10 single stars (those that enter Q: isolated, usable in
> all four measurements, above the signal to noise ratio and not left out by their ratio), or single
> stars fewer than 20 % of the stars that could enter Q, single or not (usable in all four
> measurements and above the signal to noise ratio: a crowded field, where the light of neighbours,
> merged ones too, reaches the wide annulus, and an applied Q made k worse, by up to 27 % without
> this limit and 0.6 % with 10 %), or a Q outside 1 / 1.1 to 1.1, k is not corrected and the frame
> has a warning that says so, with the count of the single stars and their share of those that
> could enter (from 3 such frames on that are more than half of the frames that did not fail,
> the run says it once instead and the frames no longer do). The share is taken of these and not of all the reference's usable stars, whose
> faint ones the signal to noise ratio leaves out of Q, single or not: a field whose bright stars
> all have neighbours could pass with its single faint ones. In the test fields the share is 43 to
> 80 % (of all usable stars the single ones were 24 to 71 %). The star
> signal is not corrected: it ranks frames, and the share of the light in its aperture changes it by
> 1 to 2 % at most.
>
> On the same frames at growth 1, the mean error of k in % before/after over the 8 fields, for
> frame FWHMs of 0.6 to 1.6 times the reference's (Gaussian noise of 0.0005 on a sky of 0.1 in the
> frame, a quarter of it in the reference):
>
> | Stars | 0.6 | 0.8 | 1 | 1.25 | 1.6 |
> |---|---|---|---|---|---|
> | Gaussian | +1.87/-0.02 | +0.65/-0.02 | 0.00/0.00 | -0.41/-0.11 | -0.65/-0.25 |
> | Gaussian, FWHM 2 | +3.72/+0.23 | +1.20/-0.02 | 0.00/0.00 | -0.84/0.00 | -1.45/+0.02 |
> | Moffat 4 | -0.15/-0.12 | -0.22/-0.18 | -0.01/-0.01 | +0.12/+0.12 | +0.37/+0.37 |
> | Moffat 3 | -1.00/-0.32 | -0.60/-0.11 | -0.02/-0.02 | +0.33/+0.33 | +0.83/+0.83 |
> | Moffat 2.5 | -1.76/-0.59 | -0.94/-0.20 | -0.03/+0.01 | +0.52/+0.52 | +1.24/+1.24 |
> | Moffat 4, mean reference | -3.64/-0.38 | -3.69/-0.32 | -3.50/-0.28 | -3.38/-0.20 | -3.13/-0.73 |
>
> The last row has a reference that is the mean of frames of 0.8, 1 and 1.25 times its FWHM, as an
> integration is: its profile is not one of the frames', and k was 3.5 % low at every seeing; at
> 1.6 times its FWHM the crowding limit kept the correction off in 2 of the 8 fields. The scatter
> after is 0.04 to 0.16 % except there and for Gaussian stars at ratios 1.25 and 1.6 (0.25 and
> 0.44 %), where Q fell short of 3 standard errors in some fields and k kept the error of the small
> aperture. For a frame of poorer seeing than the reference's, stars with wings keep the error they
> had (up to 0.4 % for beta 4, 1.2 % for beta 2.5): there Q stays within its 3 standard errors or the
> crowding limit, as the wide annulus reaches more neighbours. At four times the noise the Gaussian
> error after is -0.1 to -0.8 % (before +1.9 to -0.8 %; scatter up to 0.4 %), Q mostly being within
> its 3 standard errors. In fields of 1500 and 4000 stars on the same area the correction stays off
> in nearly every frame (a warning in each), and k is as before: up to +1.4 to +3.4 % for frames of
> 1.6 times the FWHM, as neighbours lift the annulus background. The correction measures each
> frame's stars once more in the wide aperture at positions already known; it adds about a tenth to
> the time of a frame's model. The plane of the scale takes Q as it is, which is the same over the
> frame.

**Nodes and scatter of the stars.** From [Local Normalisation](../procedures/local_normalisation.md), `docs/architecture.md` lines 2966-3221:

> […] Nodes
> s / 8 apart whose values are medians over windows up to one node wider than s follow structures
> of about the scale and larger: in synthetic frames at 8 samples per scale, a Gaussian bump of
> standard deviation s / 8 is matched to about 2 %, s / 4 to about 12 %, s / 2 to about 50 %, s
> to about 87 % and 2 s to about 97 %.
>
> […] With 200 stars and a scatter of 2 % in their ratios, k is
> known to about 0.14 %; a frame whose stars are fainter by haze gets a k above 1. Steep local
> gradients widen the scatter of the annulus backgrounds and so lower the signal to noise ratio of the
> stars: fewer pass the limit.

**Time of winsorised rejection.** From [Pixel rejection](../methods/pixel-rejection.md), `docs/architecture.md` lines 2550-2576:

> The fates are the same bit for bit (tests/integration_test.cpp keeps the search on every pass
>   as the reference, over odd and even counts, ties, signed zeros and few samples), and the
>   rejection and combination of a winsorised integration on the CPU take a fifth to a quarter
>   less time on the engine benchmark's 20 frames of 12 and 60 megapixels.

**Drizzle integration.** From [Drizzle Integration](../procedures/drizzle_integration.md), `docs/architecture.md` lines 5025-5231:

> For frames that see the same sky the difference is the outer blocks: four frames shifted by whole
> pixels, two with a gradient of 25 times the noise across them, get scales within 0.3 % and
> weights within 0.6 % of `integrate_frames`' on the same frames, and the gradient moves them by
> less than 0.2 % (mosaics 1 %).
>
> […]
>
> On synthetic series of 32
> dithered frames (drop 0.9,
> FWHM 1.2 to 5 pixels) undersampling alone harmed the cores of up to 5 % of the stars at FWHM 1.2
> with the earlier rule (the change across the pixel alone, tolerance 1.2) and none from 3 up, a
> FWHM varying by ±20 % alone none up to 2 and up to 37 % at 5, both together 10 to 44 %; the
> curvature term keeps all of them up to FWHM 5 at ±20 % (at ±30 %, 9 % at FWHM 4), and of RGGB
> mosaics all from FWHM 1.5 up, at 1.2 all but 1.8 % (22 % before).
>
> […]
>
> On 66 and 67
> dithered frames in two groups, the second turned by 180 degrees with a smooth patch of 10 to 60 %
> of the sky: groups of 39 and 28 at 10 % and of 33 and 33 at 30 and 60 %, which the integration
> keeps, kept 17 %, 0 and 0 % of the patch's light before and all of it now; 60 and 7 at 60 % and a
> cloud's edge darkening a third of the frames by 30 %, which the integration rejects, are rejected
> as before (1 % and 0.5 % of the patch left before, 1 % and 1.2 % now); where the integration
> rejects a group only in part, the first result, made from resampled frames whose noise is
> smoothed, may keep more of it (44 and 22 at 10 %: the integration 81 %, the drizzle 99 %). The
> outlier tests below [those of `tests/drizzle_test.cpp`] leave exactly the outliers they left before.

**Drizzle integration: the first result.** From [Drizzle Integration](../procedures/drizzle_integration.md), `docs/architecture.md` lines 5066-5231:

> […] giving it back [the light that the clamp of the kernel takes]
> lowers the cores of undersampled stars, whose samples are then rejected; on the drizzle tests'
> undersampled stars the worst star lost 5.3 % of its light with it, 2.0 % without) […]
>
> […] leaves the weights [of the resampling for the first result] within a few units in the last place of a
> double of `resample_frame`'s: of 4.3 billion samples of synthetic mono, colour and mosaic frames
> of 8 and 26 megapixels, 8 differ, each by one unit in the last place of its float.

**Drizzle integration: the way back through a distortion.** From [Drizzle Integration](../procedures/drizzle_integration.md), `docs/architecture.md` lines 5066-5231:

> With one [a distortion spline], the error against the exact inverse is 7.6e-5 pixels for a distortion
> of 3 pixels on a 6000 x 4000 frame turned by 33 degrees, and 0.06 pixels on a 96 x 80 frame with
> 1.5 pixels of distortion, where the spline bends hard within a few cells […]

**Common area: times.** From [Common area](../procedures/common_area.md), `docs/architecture.md` lines 5359-5405:

> […] The scan starts at both ends of the row and stops at
>   the first data, so it costs nothing measurable (0.16 ms for 12 frames of 2000 x 1500, against
>   175 ms for their integration).
>
> […] the largest rectangle of the
>   mask is found row by row from the heights of the columns above each pixel with a stack of
>   rising heights (the largest rectangle under a histogram), O(W H) in all: 75 ms for 6000 x 4000
>   pixels with 50 or 200 frames.

**Noise that is correlated.** From [Statistics](../procedures/statistics.md), `docs/architecture.md` lines 1791-1793:

> It [the noise estimate of Statistics] assumes noise that is independent from pixel to pixel, as in a
> linear image before
> any smoothing: noise correlated by interpolation (demosaicing, registration, resampling) has less
> power in the first layer and reads low, by about half after bilinear-like interpolation.

**Noise of registered frames.** From [Integration](../procedures/integration.md), `docs/architecture.md` lines 2401-2403:

> Registered frames were resampled, which correlates their noise from pixel to
> pixel, so that a measurement on them reads low (by 10 to 30 % for a Lanczos-3 shift of half a
> pixel).

**Star fits that ran wide.** From [Frame weights](../methods/frame-weights.md), `docs/architecture.md` lines 2513-2517:

> That fit [with β fitted per star, of a faint star beside bright ones] had already run wide at the
> Gaussian stage (FWHM 21 pixels in a window of 11), and so did fits with β = 4 on other scenes: a
> star fitted with its background below the sky sums the sky over its wide ellipse, and one such
> star doubled Σf [the sum of the light of the stars] of its frame, beside the wings of a bright pair,
> and gave up to 8 times Σf on a
> sky that rises by half across the frame.

**Averaged sigma clipping.** From [Pixel rejection](../methods/pixel-rejection.md), `docs/architecture.md` lines 2601-2609:

> On synthetic rows of 4000 pixels with Poisson noise and 0.2 % of the pixels carrying one outlier
>   of 6 to 60 noise widths, 3 to 10 frames at limits 4 and 3: measured per pixel no outlier went;
>   measured per row 98 to 100 %, and 0.07 to 0.14 % of the good samples (winsorised sigma clipping:
>   10 % of the outliers with 3 frames, 97 to 100 % from 4, and 0.7 to 1.6 % of the good samples).
>   Outliers raise g [the noise over the root of the signal, measured on each row] of their row: with 2
>   % of the pixels carrying one, 93 to 100 % went; a trail
>   along a row raises it most. About the median of few samples g reads low, 0.89 of the noise for
>   four frames, so that without outliers 0.7 % (3 frames) to 0.3 % (10 frames) of the good samples go
>   at limits of 4 and 3 (winsorised sigma clipping: 0.8 to 1.6 %), and outliers, which raise g, lower
>   that share.

**Sensor noise model.** From [Pixel rejection](../methods/pixel-rejection.md), `docs/architecture.md` lines 2623-2626:

> On synthetic
>   registered frames with the exact model and seeing from 2.2 to 5 pixels this [clipping by the
>   sensor's noise model] rejects 0.11 to
>   0.14 % of clean sky samples (0.14 % for limits 4 and 3) and keeps the stars' flux within 1 %
>   of no rejection.

**Noise under a sloped local normalisation.** From [Integration](../procedures/integration.md), `docs/architecture.md` lines 2780-2782:

> Taken at the frames'
> middle instead, the noise of the right tenth of four frames of 1000 pixels whose k rises by 0.1 %
> per pixel [k is the factor of the local normalisation] would read 0.005 where it is 0.00725 […]

**Drizzle integration: the total light.** From [Drizzle Integration](../procedures/drizzle_integration.md), `docs/architecture.md` lines 5041-5043:

> […] the result keeps the level of the
> samples (a sky of 0.1 stays 0.1 at every scale) and the total light, the integral of I [the result] over the
> grid, is that of the frames (tested to 2e-3, 2e-4 in practice).

**Drizzle integration: normalisation of the rejection.** From [Drizzle Integration](../procedures/drizzle_integration.md), `docs/architecture.md` lines 5135-5137:

> On three exposures of a flat sky at 0.1, 0.2 and 0.3
> with additive rejection normalisation and none for the output, a hot pixel is the only sample
> rejected (judged as they are, two thirds of the samples would be).

**Drizzle integration: what the rejection leaves.** From [Drizzle Integration](../procedures/drizzle_integration.md), `docs/architecture.md` lines 5230-5231:

> Satellite trails, cosmic-ray hits and hot pixels
> are gone in the tests, a faint blob keeps 99 % of its light and the stars lose less than 0.5 %.

### Illumination, halos and dark structures

**Dust shadows.** From [Field Illumination](../procedures/field_illumination.md), `docs/architecture.md` lines 5605-5706:

> On synthetic flats with rings of 0.8 to 3 % depth all were found with their depths within
> 0.1 %; in real master flats of one camera taken through several filters, shadows of 0.6 to 0.9 %
> appeared at the same places from filter to filter, as dust on the sensor's window does, which is
> why the verdict names them.

**Halo removal.** From [Halo Removal](../processes/halo_removal.md), `docs/architecture.md` lines 7059-7327:

> **Bounds.** On the study's synthetic scenes (1024 x 1024, 8 realisations each, channel green, zones
> 20-60, 60-150 and 150-320 pixels, errors in sky noise widths, mean / spread), with a reach of 320
> pixels: bright nebula bias 0.65 / 1.66, 0.24 / 0.75, -0.04 / 0.11, ring artefacts at 60-150 pixels
> 0.29, nebula removed -0.6 / 5.5 %; faint nebula 0.47, 0.01, -0.07, 0.15, -5.4 %; mixed wings 0.49,
> 0.17, -0.02, 0.26, -0.7 %; deep data (noise times 0.3) 1.46, 0.77, -0.11, 1.12, -0.7 %. The study's
> best single method (half-sample-mode profile and power-law fit) gave on the bright nebula 1.8 / 2.1,
> 0.6 / 0.9, 0.05 / 0.14, 0.36, 3 / 6 %. With the reach found from the profile the bright nebula gives
> 1.13, 0.47, 0.13, 0.39 and 2.2 %. The error floor is the radial average of the structure under the
> star, which no round statistic tells from the halo.
>
> […]
>
> The disc (amplitude 4 noise widths, outer radius 60, edges
> 1.5 pixels soft): on the star's centre with and without a hole, 14 pixels off with a hole of 22,
> coloured, on a sloped sky, with a neighbour on its edge, faint (1.2 widths) and from a given
> position beyond the default bound; measured centres within 0.1 pixels, outer radii within 0.2,
> holes within 0.3 (a faint hole may stay unseen), amplitudes within 3 % (5 % for a hole on the
> star's centre, whose wing takes part of it, 7 % for the faintest colour), and what is left against
> the truth at most 0.16 noise widths of bias and 0.18 root mean square from the core's ramp to 180
> pixels (0.9 for the disc off the star without the option); over clouds of about two noise widths
> the disc is found and the root mean square left is 0.36 (0.25 without a disc, 0.87 with the
> option off); on plain sky and on clouds without a disc nothing is found and the image is that of
> the option off, bit for bit; threads, and model plus corrected image equal to the input. Several
> stars, on 768 x 768 frames of saturated stars over faint clouds: two halos alike 50 pixels apart,
> measured together, err within 40 pixels by 0.4 to 0.9 noise widths rms against 1.2 to 1.7 with one
> star removed after the other, the bias within 0.52, 0.30 and 0.14 from the inner zone out; two
> stars far apart give within each reach the result of each alone, bit for bit; four stars of one
> shape with amplitudes 0.5 to 0.04 on clouds of 3 noise widths err within 60 pixels by 0.53 to 0.68
> rms with the shape shared against 0.75 to 0.99 with each star's own, alike far out (the faintest
> keeps its own shape where too few of its rings stand above the background); a star of another
> shape (alpha 1.6, r0 20 among 2.7 and 8) keeps its own with a misfit above 10, and two stars of
> other shapes share none, with the result of Each star bit for bit; a star near the corner;
> a position given twice; threads; and the proposal on a field with and without halo stars.

**Halo removal: passes over several stars.** From [Halo Removal](../processes/halo_removal.md), `docs/architecture.md` lines 7059-7327:

> […] the passes [each measures every star with the halos of the others taken out]
> settled within 2 to 4 on the test frames and on real ones.

**Real cutouts of a survey.** From [Gradient Removal by Reference](../processes/reference_gradient_removal.md), `docs/architecture.md` lines 6913-7025:

> […] the variance of each sample
> less the mean of its eight neighbours over the variance about a fitted plane. A map smoothed to
> 6' keeps 10^-3 to 10^-1 of its variance there at pixels of 3', one smoothed to 1 degree less
> than 10^-4 (the real cutouts: -2.3, -2.7 and -1.1 in log10 for VTSS and SHASSA fields, -4.2 to
> -4.6 for WHAM-only fields), and 10^-3.5 divides them.

**Dark structure enhancement.** From [Dark Structure Enhancement](../processes/dark_structure_enhancement.md), `docs/architecture.md` lines 1124-1220:

> The defaults come from a study on made-up scenes of 1024 x 1024 with white noise of 0.01
> (three realisations each; the hidden test case `[dark_structure_study]` of
> `tests/dark_structure_enhancement_test.cpp` prints it): a galaxy disc with a narrow (FWHM 5)
> and a broad (FWHM 14) dust lane on its flanks, an emission nebula with a straight edge and
> three dark bays, a field of 100 stars (FWHM 2 to 7, peaks up to 1, the brightest flat) and a
> flat field of noise. Lanes and bays: the depth added as a share of the depth they had; sky
> by the edge and around stars: the darkening in noise widths (mean; ring max with noise and
> without); star: the share taken from the stars' cores; flat: root mean square, mean and
> largest darkening in noise widths. The baseline is the plain starlet form (the negative part
> of starlet layers 2 to 64 pixels added, no threshold, clipped at 0) and the same with the
> garrote and the shadow protection.
>
> | method | narrow lane | broad lane | bays | edge sky | ring max | ring max, no noise | star | flat rms | flat mean | flat max |
> |---|---|---|---|---|---|---|---|---|---|---|
> | starlet, plain | 0.45 | 0.52 | 0.47 | 9.1 | 6.7 | 6.1 | 0.017 | 0.21 | 0.14 | 1.4 |
> | starlet, garrote, b 0.1 | 0.25 | 0.29 | 0.20 | 3.5 | 2.9 | 2.8 | 0.006 | 0.004 | 0.0002 | 0.44 |
> | median, amount 1 | 0.20 | 0.03 | 0.23 | 0.003 | 0.40 | 0.0003 | 0 | 0.014 | 0.002 | 0.52 |
> | median-wavelet, amount 1 | 0.23 | 0.14 | 0.21 | 2.7 | 0.54 | 0.019 | 0 | 0.008 | 0.0007 | 0.54 |
> | **median-wavelet, amount 1.5** | **0.33** | **0.20** | **0.27** | **3.6** | **0.79** | **0.029** | **0** | **0.012** | **0.0010** | **0.80** |
> | median-wavelet, amount 2 | 0.43 | 0.26 | 0.32 | 4.2 | 1.0 | 0.038 | 0 | 0.016 | 0.0013 | 1.0 |
> | 1.5, noise threshold 2 | 0.36 | 0.23 | 0.27 | 3.6 | 0.91 | 0.029 | 0 | 0.032 | 0.006 | 0.91 |
> | 1.5, noise threshold 4 | 0.31 | 0.18 | 0.27 | 3.5 | 0.62 | 0.029 | 0 | 0.003 | 0.0001 | 0.64 |
> | 1.5, shadow protection 0 | 0.45 | 0.28 | 0.34 | 5.1 | 1.4 | 0.056 | 0 | 0.021 | 0.0017 | 1.4 |
> | 1.5, shadow protection 0.2 | 0.27 | 0.16 | 0.22 | 2.7 | 0.56 | 0.019 | 0 | 0.009 | 0.0007 | 0.56 |
> | 1.5, scales 2 to 64 | 0.34 | 0.20 | 0.27 | 3.6 | 1.6 | 0.36 | 0.0001 | 0.043 | 0.003 | 2.2 |
> | 1.5, scales 8 to 64 | 0.16 | 0.20 | 0.25 | 3.6 | 0.51 | 0.007 | 0 | 0.006 | 0.0005 | 0.37 |
> | 1.5, scales 4 to 32 | 0.33 | 0.20 | 0.25 | 2.6 | 0.79 | 0.029 | 0 | 0.012 | 0.0010 | 0.80 |
> | 1.5, scales 4 to 128 | 0.33 | 0.20 | 0.27 | 3.9 | 0.79 | 0.029 | 0 | 0.012 | 0.0010 | 0.80 |
>
> The median-wavelet layers deepen the lanes as far as the starlet with the same garrote and
> protection does (0.33 and 0.20 at amount 1.5 against 0.25 and 0.29 at amount 1) and dig a
> hundredth of its rings around stars (0.029 against 2.8 noise widths without noise); the
> medians alone dig none (0.0003) but miss the broad lane on the galaxy's flank (0.03), which
> is no local minimum. The sky beside the nebula's straight edge is darkened by the
> median-wavelet layers as by the starlet (3.6 noise widths), which gives the rim of the
> nebula contrast; the medians leave it (0.003). Neither touches the cores of stars or of the
> galaxy, and the bright side of the edge loses 0.001 noise widths on average. Measured
> with median-wavelet, amount 1.5 (the default is 1), scales 4 to 64, noise threshold 3, shadow protection 0.1. Scale
> 2 lets the noise in (largest darkening of a flat field 2.2 noise widths against 0.8); scales
> above 32 left the lanes and the noise of these scenes as they were and widened only the
> rim of the nebula, and are kept in the default for dark nebulae larger than these lanes.

### Colour

**Dual-band separation.** From [Dual-Band Separation](../processes/dual_band_separation.md), `docs/architecture.md` lines 8079-8096:

> […] the plain assignment's leaks (11.5 % of O III in H-alpha and 8.3 % of H-alpha in O III for
> that camera [the made-up camera of the test]) and its noise (H-alpha 1 % lower, O III 14 % higher than the separation's) […]

**Broadband star colour.** From [Broadband Star Colour](../processes/broadband_star_colour.md), `docs/architecture.md` lines 6370-6434:

> **Tests** (`tests/broadband_star_colour_test.cpp`) build a synthetic field: 300 stars from G 9 to
> 17.5 in 480 x 360 pixels, black bodies, analytic A types (Balmer lines and jump) and M types
> (molecular bands), a fifth reddened by up to E(B-V) 2 with an analytic extinction law, blended
> pairs, BP and RP that disagree, an H-alpha emission star, a nebula and noise, seen through
> H-alpha and O III channels. The truth is each spectrum through the ideal bands. Measured against
> it: spectra within 0.003, black bodies of BP - RP within 0.00001 for black-body stars and 0.07 for
> A and M types, measured colours within 0.02 for bright stars, an rms of 0.04 at SNR 15 to 30,
> 0.015 and 0.10 (red and blue over green) for reddened stars within the black bodies' reach. The
> field's relation reaches 0.07 in a field whose A types start abruptly at 7500 K (the tolerance
> asked was 0.03), and A types measured in their own light keep a bias of about 0.13 and 0.27
> whichever anchor, since a single gain per channel cannot take out what only A stars show.

**Synthetic photometry: straight lines between the samples.** From [Synthetic photometry](../methods/synthetic-photometry.md), `docs/architecture.md` lines 5927-5932:

> What remains is the error of taking a spectrum
> sampled every h = 2 nm as straight lines between its samples: over a band from a to b it is
> h^2 / 12 (F'(b) - F'(a)) [F is the function integrated] to leading order (the error of the trapezoidal
> rule), a relative error
> of about h^2 / (12 L^2) for a spectrum that changes on a scale of L nm: 3.7e-6 for L = 300 nm,
> and 4.5e-6 for a black body of 5772 K through 400 to 700 nm (tested against Simpson's rule every
> 0.01 nm).

**Star colours without spectra.** From [Star colour temperature](../methods/star-colour-temperature.md), `docs/architecture.md` lines 6132-6137:

> On synthetic fields of black-body stars whose catalogue BP - RP follows the table, the colour
> indices alone give factors within 0.05 % (red) and 0.21 % (blue) of those of the spectra. With
> 40 % of the stars having a spectrum, the stars without it make the field's 26 usable stars 67,
> and the factors come within 0.08 % instead of 0.36 % of the truth. With every star reddened by
> 1.5 magnitudes, the relation [between BP - RP and temperature, fitted to the field's stars with a
> spectrum] keeps the error at 0.10 % where plain black bodies give 0.26 %
> (and 7 to 11 % without any star with a spectrum, which cannot see the reddening).

**Flux calibration: zero points.** From [Flux Calibration](../processes/flux_calibration.md), `docs/architecture.md` lines 6612-6615:

> [In the tests, with invented stars, an invented sky and invented instruments:]
> Each instrument's zero points come
> back within 0.01 mag (the stated errors are 0.0003 to 0.003), the sky's brightness within 0.02
> mag, and the samples scaled to Jy/arcsec^2 show every instrument the same sky within three
> stated errors and the noise of the median.

**Linear Fit.** From [Linear Fit](../processes/linear_fit.md), `docs/architecture.md` lines 6721-6725:

> […] synthetic fields with known lines and noise in the reference only
>   (noise in the image would flatten any fit of y on x), from which the lines come back within
>   2e-4 of the slope and 1e-5 of the offset; a reference with stars of another filter on 3 % of
>   the pixels and a satellite trail, which moves the L1 slope by about 1e-4 of itself and the
>   least-squares slope by about 2 % […]

**Rounding at the edge of the gamut.** From [Colour spaces](../methods/colour-spaces.md), `docs/architecture.md` lines 7477-7481:

> A sample outside the range by no more than 2^-18 is rounding
> of the components to float and is put on the limit instead: moving the colour would spread the
> error of a bright colour on the edge of the gamut, such as the yellow (1, 1, 0), to its dark
> channel, multiplied by Y / (1 - Y) and by the slope 12.92 of the sRGB encoding near 0 (up to 2e-5
> measured before this was added).

**Dual-band separation: the continuum.** From [Dual-Band Separation](../processes/dual_band_separation.md), `docs/architecture.md` lines 8038-8041:

> A flat continuum as a third
> unknown is solvable in principle with three channels, but its column is nearly a combination of
> the other two: the report states the factor by which its noise would grow (about 50 for the
> made-up camera of the tests), so the continuum is not solved for.

### Stretching and detail

**Detail-Preserving Stretch: limits.** From [Detail-Preserving Stretch](../processes/detail_preserving_stretch.md), `docs/architecture.md` lines 699-704:

> Limits, measured there [in `tests/detail_preserving_stretch_test.cpp`] on synthetic fields: unsaturated
>     stars come out about a tenth wider than with the plain stretch, as their peaks are
>     compressed; a star on a bright area keeps only the contrast of the smooth-area curve; with
>     a high target or no Contrast recovery a faint ring up to 0.01 darker than the sky can form
>     4 to 7 pixels from a star, as the first layers let the star's wing through as noise; the
>     faint end keeps 0.75 to 0.9 of the plain stretch's contrast.

**Multiscale Detail: thresholds of a boost.** From [Multiscale Detail](../processes/multiscale_detail.md), `docs/architecture.md` lines 1251-1255:

> A boost keeps the threshold t_s = threshold_s sigma_s of the sky, so that a nebula's
>     detail is boosted as much as one on the sky and the gain needs no larger amount, which would
>     deepen the rings and raise the sky noise (on the made-up scenes of the study with f [the noise at
>     the level of the pixel over that of the sky] in the
>     boost too, the boost of 1 and 2 pixels needed up to twice the ring depth and 4 to 8 % more
>     sky noise for the same gain) […]

### Geometry and mosaics

**Turning and scaling an image.** From [Geometric transforms](../methods/geometric-transforms.md), `docs/architecture.md` lines 8369-8374:

> The tests (`tests/geometry_test.cpp`) measure on synthetic images: a turn by 17.3
> degrees and back keeps a smooth field within 0.3 % of its features' amplitude (Lanczos, bicubic;
> 2 % bilinear, which smooths); reduction keeps the mean within 0.2 % and enlargement the flux of a
> star within 1 %; reducing a zone plate to a quarter leaves at most 1.2 % RMS of its amplitude
> beyond the new limit (bilinear; 0.1 to 1 % for the others), against 40 % or more for nearest
> neighbour, which picks samples and aliases […]

**Reproject to Sky Grid.** From [Reproject to Sky Grid](../processes/sky_grid_reprojection.md), `docs/architecture.md` lines 8441-8444:

> The accuracy on the made-up skies of `tests/sky_mosaic_test.cpp`: largest
> error below 4e-4 of the peak and star positions within 0.002 pixel for fields of the grid's
> scale, 0.007 for a scale 1.3 times coarser, and 0.014 (0.022 pixel) with a third-order
> distortion.

**Match Fields: one solution over every overlap.** From [Match Fields](../processes/field_match.md), `docs/architecture.md` lines 8567-8571:

> The corrections come from one solution over every
> overlap at once, never field by field along a chain: an error of one overlap then spreads over
> all fields instead of piling up along a row (on a row of 8 made-up fields the error of the last
> is about five times smaller than when each is matched to its neighbour,
> `tests/field_match_test.cpp`).

### Document and program

**Times of document operations.** From [Document model](../developer/document-model.md), `docs/architecture.md` lines 10243-10440:

> […] A 6000 × 4000 image takes about 20 to 40 ms for a shape and
>   about 80 ms with a feather (`tests/selection_shape_test.cpp`).
>
> […] a stroke across a 6000 × 4000 image takes about
>   20 ms, one of 500 pixels with a low flow about 0.14 s (`tests/document_paint_test.cpp`).
>
> […] A stroke across a 6000 × 4000 image takes about
>   20 ms, one that needs the composite rendered about 0.13 s (`tests/document_clone_test.cpp`).
>
> […] A
>   6000 × 4000 colour image takes about 25 ms for either (`tests/document_gradient_test.cpp`).
>
> […] A 6000 × 4000 colour layer
>   takes about 0.02 s for a whole-pixel move or a flip, 0.1 s for a bilinear sub-pixel move and
>   0.2 to 0.5 s for a rotation with scaling (`tests/document_transform_test.cpp`).
>
> […] A 6000 × 4000 image takes about 0.1 to 0.16 s as shown and 0.01 to 0.06 s on sample
>   values without smoothing, about 0.25 s with the default smoothing
>   (`tests/document_similarity_test.cpp`).
>
> […]
>
> Measured on a 6224 × 4168 RGB image (311 MB) with 64 threads: a document made from the image and
> its first render take no measurable time and copy nothing; an `auto_stretch` adjustment layer
> renders in 0.13 s and holds one more image in the cache; applying `midtone_stretch` takes 0.06 s
> and leaves the original in the history; undo and redo of states in memory take no measurable
> time.

**Preview of Free Transform.** From [GUI](../developer/gui.md), `docs/architecture.md` lines 12398-12426:

> […] On the
>   6224 × 4168 test image a change of the fields is shown after 5 to 10 ms (16 to 18 ms for the
>   first request, which reduces the layers).

**Width of the workspace.** From [GUI](../developer/gui.md), `docs/architecture.md` lines 12666-12726:

> […] With both panels unfolded, the workspace at
>   1366 × 768 is 916 pixels wide with the panel's default width of 208 pixels; folding the tool
>   panel gives it 182 more.

**Fine sharpening on a coarse copy.** From [GUI](../developer/gui.md), `docs/architecture.md` lines 13504-13558:

> […] below 2 no quick
>   pass at all, since a Gaussian narrower than that hardly reaches the neighbouring block and the
>   copy would show almost none of the effect (at radius 1.5 and a view of 1:4 a copy of blocks of
>   4 showed 0.29 of it).

### Times, memory and the GPU

**Resident memory.** From [Compute layer](../developer/compute-layer.md), `docs/architecture.md` lines 10509-10547:

> With the pool and
> that working memory [the pool of worker threads, and the loops' working planes, made once per run], leaving the thresholds to the library [the C library] still lets the resident memory of a
> program grow by several hundred MiB to more than a GiB over a few integrations, and a trim
> threshold of 4 MiB keeps more after each run without saving time, so both thresholds stay as they
> are. Kept workers add to what a program keeps after a run the free memory that the trim threshold
> leaves at the end of each worker's arena, less than a MiB per worker that took part.

**Chunks of an integration on the GPU.** From [GPU](../developer/gpu.md), `docs/architecture.md` lines 2852-2886:

> […] the host writes the next
> chunk's samples into one set while the kernel combines the chunk in the other, then the device's
> thread reads that chunk's results and starts the kernel on the next, so a chunk's upload overlaps
> the kernel before it and only the download (a twentieth or less of a chunk's time) does not.

**Largest buffer.** From [GPU](../developer/gpu.md), `docs/architecture.md` lines 10551-10664:

> The
> largest buffer depends on the device: 4 GiB on [a desktop graphics card with 20 GB], 128 MiB on
> lavapipe.

**Transfers to the device.** From [GPU](../developer/gpu.md), `docs/architecture.md` lines 10879-10947:

> For processes that compute little per sample, such as the stretches, the
> transfers take almost all of the time, and the CPU on all threads is faster than the transfer
> of the image to the device and back: for a 460 MB image on [that graphics card], the copies take
> 30 ms each way and touching the pages of the result 20 ms, while the CPU stretches it in
> 25 ms on 64 threads. `tests/engine_benchmark.cpp` measures these steps for any process.

**Large files.** From [Images](../developer/images.md), `docs/architecture.md` lines 1631-1649:

> A file of some hundred megabytes then [read by several threads] opens
> in the time its memory takes to be filled, and a compressed one about ten times faster than on one
> thread.

**Memory of a combination of frames.** From [Preprocessing](../developer/preprocessing.md), `docs/architecture.md` lines 2198-2219:

> For 100 frames of
> 9576 x 6388 pixels with one channel a row of all frames takes 3.8 MB, so 2 GiB hold 560 rows per
> strip (12 strips, read as 26 strips of up to 280 rows); with the 245 MB result the process needs
> about 2.4 GB besides a master to subtract. The fewer rows per strip, the more often each file is
> visited; the result does not change.

**Memory of an integration.** From [Preprocessing](../developer/preprocessing.md), `docs/architecture.md` lines 2752-2769:

> For 100 frames of 6000 x 4000 pixels with one channel a row
> of all frames takes 2.4 MB, so 2 GiB hold 894 rows per strip (5 strips); with the result and the
> maps (288 MB) the integration needs about 2.4 GB. For 1000 such frames a strip holds 89 rows (45
> strips); for 1000 frames of 9576 x 6388 pixels 56 rows (115 strips) and 734 MB for the result and
> the maps. More frames than the budget allows for one row each still work, one row at a time.

**Memory of local normalisation.** From [Preprocessing](../developer/preprocessing.md), `docs/architecture.md` lines 3292-3309:

> A 24-megapixel frame of one channel takes about 1.06 GB, so the default
> budget works on one such frame at a time, with all threads within it.

**Cost of calibration.** From [Preprocessing](../developer/preprocessing.md), `docs/architecture.md` lines 3568-3629:

> The scaled flat is not kept as a plane of its own: only in double precision would it give the same
> bits, and reading twice the bytes of the flat costs more than the division saves when several
> frames share the memory bandwidth. There is no GPU path: the arithmetic is a few operations per
> sample and bound by memory, and copying a frame to a device and back costs more than computing it,
> while the noise, the PSF signal and the file need the samples on the CPU.

**Memory and time of the alignment.** From [Preprocessing](../developer/preprocessing.md), `docs/architecture.md` lines 4797-4827:

> […] a frame of 26 megapixels with one
> channel takes about 1.5 GB, so a budget of 2 GiB runs one at a time on all threads. 33 frames of
> 3840 x 2160 pixels (465 MB each, four at once) take 8.3 s on 64 threads, 0.25 s per frame; on 10
> threads 0.7 s per frame.

**Time of drizzle integration.** From [Preprocessing](../developer/preprocessing.md), `docs/architecture.md` lines 5233-5279:

> The
> engine benchmark measures it (`engine_benchmark integration <folder> drizzle=yes`, scales 1 and 2,
> with and without the rejection): the drizzle of a frame takes a few times as long as its share of an
> integration, about twice as long at scale 2 as at scale 1, and the rejection's first result and
> blotting more than double it. Of what the rejection adds, on 20 frames of 12 megapixels on 8
> threads, about half is the first result's resampling with Lanczos-3 (most of it the kernel's
> weights, two sines and a division per tap, which a frame turned against the reference needs at
> every pixel), a fifth its integration and a quarter the blotting and judging. The first result's
> integration takes the frames' statistics the drizzle measured with their normalisations instead
> of measuring them again on the resampled frames, and a sample within half of the limits that its
> noise and the change of F across the pixel make alone is judged without the curvature and the
> spread, which only widen the limits; neither changes a bit of the result (the engine benchmark's
> hashes, tests/integration_gpu_test.cpp; tests/drizzle_test.cpp keeps the plain form of the
> judgement, every tap tested and the full limits always made, and finds the same rejection masks
> and counts on mono and mosaic frames with holes, borders and samples just about half and all of
> their limits). The frames the registration wrote are not taken for the
> first result: they were resampled with the light of the clamp given back, which the first result
> leaves out, so the result would differ, and the record does not say how they were resampled.
> Together the two make a drizzle with rejection 4 to 9 % faster on the benchmark's series of 20
> frames of 12 and 60 megapixels. Three more changes keep every bit as well (the hashes of every case
> of the engine benchmark, with frames shifted, turned by 3 degrees and by 180 degrees, its option
> `turn`): the ordinary Lanczos-3 kernel of the first result, six taps along both axes all inside
> the frame and none at a whole distance or next to the source point, has a way of its own without
> the tests of each tap, which takes a sixth off the resampling (tests/drizzle_test.cpp keeps the
> plain form and compares bit for bit over borders, holes, whole and half shifts, points within
> 1/16 of a tap, slightly widened kernels and a perspective); the samples whose 16 taps lie inside
> the first result and are finite are judged two side by side in the vector instructions
> (frames/drizzle_lanes.h, the same operations in the same order in each lane; four with AVX2 were
> slower, the taps costing more to gather than the arithmetic saved), which halves the blotting;
> and the first result's integration gains what winsorised sigma clipping gains (above) [the passage "Time of winsorised rejection"]. With them
> a drizzle with rejection takes 14 to 20 % less time on the same series, on 8 and 64 threads,
> shifted and turned alike; a drizzle without rejection is unchanged. The square overlap of the drops, the first result's resampling
> and the blotting are what a GPU would speed up most; all of it runs on the processor.

**Time of the series of a cosmetic correction.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 4057-4214:

> On a synthetic run of 35 frames of 61
> megapixels the pass [over the frames of the series] made the whole correction about 1.6 times as long.

**Memory of the series of a cosmetic correction.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 4057-4214:

> Measured on 35 synthetic monochrome frames of 61 megapixels: the series held
> 10.6 bytes a sample (8.3 before the count of finite samples), measuring a frame held 5.7 more
> (5.0), raw colour 2.8 (4.9), and the
> peak of `finish` was 19.3 bytes a sample in all, raw colour 19.5 (26 and 26.5 before, when the
> average was judged with its replacements).

**Memory and time of Multiscale Detail.** From [Multiscale Detail](../processes/multiscale_detail.md), `docs/architecture.md` lines 1221-1326:

> The peak memory above the image and the result, per
> pixel of one plane, measured on 6000 x 4000 x 3, is 8 bytes with Wavelet and only boosts and
> 33 with a reduction, 25 to 31 bytes with median-wavelet layers up to 16 to 128 pixels and only
> boosts, and 37 to 44 with a reduction (45 up to 16 pixels with Colour, whose two models of
> a colour plane are held together for a while). Median-wavelet layers up to 128 pixels take
> about four times as long as up to 16, and fifteen (up to 16 pixels) to fifty times (up to
> 128) as long as the starlet; a reduction, or Protect stars, adds the noise-level fit and the
> model of compact sources, about ten times a starlet boost.

**Detail Preserving Stretch on the GPU.** From [Detail Preserving Stretch](../processes/detail_preserving_stretch.md), `docs/architecture.md` lines 654-711:

> […] the GPU kernel
>     (`detail_preserving_stretch.comp`) runs the same tiles in 32-bit floats with the CPU's
>     measurements, within the tolerance 2e-5 (derived in the file; 3.3e-6 measured on the
>     synthetic fields of `tests/detail_preserving_stretch_test.cpp`) […]

**Memory of halo removal.** From [Halo Removal](../processes/halo_removal.md), `docs/architecture.md` lines 7059-7327:

> As measured
> once, on a frame of 10000 x 10000 pixels in three channels (1.2 GB of samples) and a smooth sky, the
> step adds about the size of the corrected image with the reach found from the profile, and about 1.5
> GB more with a reach of 4000 pixels and a free halo centre, whose box covers the frame.

**Time of the preview of Dark Structure Enhancement.** From [Dark Structure Enhancement](../processes/dark_structure_enhancement.md), `docs/architecture.md` lines 1124-1220:

> On 6000 x 4000 x 3 the quick pass [of the preview] at
> a quarter of the size takes about a twentieth of the exact preview's time.

**Time and memory of Dark Structure Enhancement.** From [Dark Structure Enhancement](../processes/dark_structure_enhancement.md), `docs/architecture.md` lines 1124-1220:

> On 6000 x 4000 x 3 with 64 threads: scales 4 to 16 in
> 1.7 s, 4 to 64 in 3.4 s, 4 to 256 in 12 s, at a peak of 1.1, 1.2 and 1.7 GB with the
> image read and the result (median alone: 1.6, 3.2, 10.9 s).

**Count of implausible samples.** From [Images](images.md), `docs/architecture.md` lines 1613-1616:

> […] the
> count [of the samples far outside the bounds of the file] is made by the reading threads on each block
> while it is in the cache, and adds a few per
> cent at most to the time an uncompressed master takes to load, nothing measurable to a compressed
> one.

**Count of the samples at the extremes.** From [Statistics](../procedures/statistics.md), `docs/architecture.md` lines 1752-1755:

> The samples at the extremes are counted in that pass: a count that starts anew at
> each new extreme, behind one comparison per extreme that almost every sample fails, so that it
> costs a few per cent of that pass on one thread and nothing measurable when the pass is limited by
> memory […]

**Time to measure the star width of a cosmetic correction.** From [Cosmetic Correction](../procedures/cosmetic_correction.md), `docs/architecture.md` lines 3835-3836:

> The measurement costs some 40 ms per frame on many threads, and does not depend on
> them [the threads].

**Time of the star matching.** From [Star matching](../methods/star-matching.md), `docs/architecture.md` lines 4526-4555:

> 40 stars give 9880 triangles, and
> the vote takes milliseconds.
>
> […] a frame of another part of the sky costs the second search [for frames that overlap only partly]
> too (tens of
> milliseconds) before it fails.

**Copy of an image.** From [Document model](document-model.md), `docs/architecture.md` lines 11999-12003:

> A copy […]
> has all layers with their masks, groups and adjustment
>   layers, the selection, the display stretch and the zoom of its source; its pixels are shared,
>   so that it costs no memory until one of the two changes: copying the 6224 × 4168 RGB image with
>   three layers takes 4 ms and no measurable resident memory.

**Display of a selection.** From [GUI](gui.md), `docs/architecture.md` lines 12078-12082:

> The
>   selection's samples are converted for the screen by the engine at the view's zoom and position
>   and composed with the frame, so the cost depends on the size of the view only: 3 to 7 ms for a
>   614 × 545 view of the 6224 × 4168 RGB image at 10 %, 100 % and 400 % (the frame with overlay
>   6 to 19 ms).

**Picture of a convolution kernel.** From [GUI](gui.md), `docs/architecture.md` lines 13366-13368:

> […] a shape larger
>   than the picture is drawn from weights some taps apart, computed without the others, so that
>   a kernel of 2001 x 2001 taps costs fewer than 9,000 weights per change.
