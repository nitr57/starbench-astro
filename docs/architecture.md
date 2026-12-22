# Architecture

This page gives an overview of the parts of Starbench. How they work is described on the pages of the
[developer documentation](developer/README.md), and each process and each method has a page of its own
under [Processes](processes/README.md) and [Methods](methods/README.md). The table of
[former sections](#former-sections-and-their-new-pages) is for the comments in the source code that
name sections this document no longer has.

## Parts

| Part | What it is |
|---|---|
| Engine | C++ library without any Qt dependency. Holds images, the document model, the processes, the work on frame files, the star catalogue and the compute layer. |
| Command line | The program `starbench-cli`, a thin program on the same engine. |
| User interface | The graphical program `starbench`: Qt 6 Widgets (not QML). Talks to the engine only through its public interface. |
| Python interface | The package `starbench`: bindings to the engine (pybind11) and the functions generated from the process declarations. Built together with the engine, because the tests use it. |
| MCP server | Lets an AI assistant drive the running application, so it comes with the application (`app/`) and not with the engine alone. Off unless the user switches it on; see [MCP server](developer/mcp-server.md). |
| Script host | A separate process in which user scripts run. |

Where they are described:

- **Engine:** [Process declarations](developer/process-declarations.md), [Images](developer/images.md),
  [Document model](developer/document-model.md), [Compute layer](developer/compute-layer.md),
  [GPU](developer/gpu.md), [Preprocessing](developer/preprocessing.md),
  [Star catalogue services](developer/star-catalogue-services.md),
  [Annotation data](developer/annotation-data.md) and [Bridges](developer/bridges.md) to external
  programs
- **Command line:** [Command line](cli.md)
- **User interface:** [GUI](developer/gui.md), [User interface principles](developer/ui-principles.md)
  and [Translations](developer/translations.md)
- **Python interface:** [Python](python.md)
- **MCP server:** [MCP server](developer/mcp-server.md)
- **Script host:** [Script host](developer/script-host.md)

## Folders of the repository

| Folder | What it holds | Described on |
|---|---|---|
| `engine/` | The engine: public headers in `engine/include/starbench/`, sources in `engine/src/` | the pages listed for the engine above |
| `cli/` | The command line | [Command line](cli.md) |
| `app/` | The graphical program with its tests, translations and fonts | [GUI](developer/gui.md) |
| `python/` | The Python package and its tests | [Python](python.md) |
| `tests/` | The tests of the engine and the command line, and the checks of the documentation | [Testing](developer/testing.md) |
| `scripts/` | The sample script | [Your own processes as Python scripts](scripts.md) |
| `data/` | Spectral curves and the table of cameras | [Spectral curve files](formats/spectral-curves.md) |
| `cmake/` | Modules of the build | [Building](developer/building.md) |
| `packaging/` | What the packages need | [Packaging](developer/packaging.md) |
| `.github/` | The workflows of the continuous integration, and the forms for issues and pull requests | [Packaging](developer/packaging.md#continuous-integration) for the workflows, [CONTRIBUTING.md](../CONTRIBUTING.md) for the forms |
| `docs/` | This documentation | [Writing the documentation](developer/documentation.md) |

## Former sections and their new pages

Comments in the source code name sections of this document by their former headings. This table says, in
the order of the former document, which pages now hold the subject of each.

- A name in brackets after a link is the section of that page, or says which page of this title is meant.
- Lists of tests were not taken over one by one. [Testing](developer/testing.md) names the tests of each
  area, and [Recorded figures](developer/recorded-figures.md) keeps figures of the former
  documentation.
- "a part: Not carried over" marks a section of which a part was left out. It has no new place.

| Former section | New page |
|---|---|
| Architecture | this page |
| Parts | this page |
| Processes are declared as data | [Process declarations](developer/process-declarations.md); [Compute layer](developer/compute-layer.md); [GUI](developer/gui.md#process-windows-and-editors-of-parameters) (Process windows and editors of parameters); the page of each process under [Processes](processes/README.md); [Starlet transform](methods/starlet-transform.md); [Testing](developer/testing.md#generic-process-tests) (Generic process tests); [Recorded figures](developer/recorded-figures.md); a part: Not carried over |
| Settled curves (in "Processes are declared as data") | [Process declarations](developer/process-declarations.md#curves-kept-with-a-step) (Curves kept with a step) |
| `convolution` (in "Processes are declared as data") | [Convolution](processes/convolution.md) |
| Images | [Images](developer/images.md); [Image files](formats/image-files.md); [Header keywords](formats/header-keywords.md); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU); a part: Not carried over |
| Image statistics | [Statistics](procedures/statistics.md); [Noise estimation](methods/noise-estimation.md); [Compute layer](developer/compute-layer.md#statistics-of-an-image) (Statistics of an image) |
| Header | [Header keywords](formats/header-keywords.md); [Image Header](processes/image_header.md); [Images](developer/images.md#the-header) (The header) |
| Frame lists and calibration | [Preprocessing](developer/preprocessing.md#the-commands-on-frame-files) (for developers; The commands on frame files); [Command line](cli.md); [Python](python.md); [Preprocessing](developer/preprocessing.md#memory-budgets) (for developers; Memory budgets); [Preprocessing](developer/preprocessing.md#reading-frames-in-strips) (for developers; Reading frames in strips); [Masters](procedures/masters.md); [Calibration](procedures/calibration.md); [Pixel rejection](methods/pixel-rejection.md) |
| Reading rows | [Preprocessing](developer/preprocessing.md#reading-frames-in-strips) (for developers; Reading frames in strips); [Images](developer/images.md#rows) (Rows) |
| Reading previews | [Images](developer/images.md#previews) (Previews) |
| Frames, groups and masters of preprocessing | [Preprocessing](procedures/preprocess.md) (procedure); [Preprocessing](developer/preprocessing.md#recognition-and-groups) (for developers; Recognition and groups) |
| The plan of preprocessing | [Preprocessing](procedures/preprocess.md) (procedure); [Preprocessing](developer/preprocessing.md#the-plan) (for developers; The plan) |
| Combining frames | [Masters](procedures/masters.md); [Preprocessing](developer/preprocessing.md#reading-frames-in-strips) (for developers; Reading frames in strips); [Compute layer](developer/compute-layer.md#exact-medians) (Exact medians); [GPU](developer/gpu.md#combining-frames) (Combining frames); [Pixel rejection](methods/pixel-rejection.md); [Preprocessing](developer/preprocessing.md#memory-budgets) (for developers; Memory budgets); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Integrating frames | [Integration](procedures/integration.md); [Normalisation model](methods/normalisation-model.md); [Frame weights](methods/frame-weights.md); [Pixel rejection](methods/pixel-rejection.md); [Preprocessing](developer/preprocessing.md#rejecting-samples) (for developers; Rejecting samples); [Preprocessing](developer/preprocessing.md#memory-budgets) (for developers; Memory budgets); [Preprocessing](developer/preprocessing.md#reading-frames-in-strips) (for developers; Reading frames in strips); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Integration (in comments, for "Integrating frames") | [Integration](procedures/integration.md); [Normalisation model](methods/normalisation-model.md); [Frame weights](methods/frame-weights.md); [Pixel rejection](methods/pixel-rejection.md); [Preprocessing](developer/preprocessing.md#rejecting-samples) (for developers; Rejecting samples); [Preprocessing](developer/preprocessing.md#memory-budgets) (for developers; Memory budgets); [Preprocessing](developer/preprocessing.md#reading-frames-in-strips) (for developers; Reading frames in strips); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Rejection (in "Integrating frames") | [Pixel rejection](methods/pixel-rejection.md); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration) |
| Weighting frames by their PSF signal | [Frame weights](methods/frame-weights.md#psf-signal) (PSF signal); [Pixel rejection](methods/pixel-rejection.md); [Integration](procedures/integration.md); [Preprocessing](developer/preprocessing.md) (for developers); [GPU](developer/gpu.md#combining-frames) (Combining frames); [Testing](developer/testing.md#star-measurement-and-weights) (Star measurement and weights); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration) |
| Normalising frames locally | [Local Normalisation](procedures/local_normalisation.md); [Normalisation model](methods/normalisation-model.md#the-local-map) (The local map); [Frame weights](methods/frame-weights.md#star-signal) (Star signal); [Preprocessing](developer/preprocessing.md#local-normalisation) (for developers; Local normalisation); [Testing](developer/testing.md#local-normalisation) (Local normalisation); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Calibrating frames | [Calibration](procedures/calibration.md); [Preprocessing](developer/preprocessing.md#calibration) (for developers; Calibration); [Preprocessing](procedures/preprocess.md) (procedure); [Testing](developer/testing.md#calibration) (Calibration); [Recorded figures](developer/recorded-figures.md#calibration-and-cosmetic-correction) (Calibration and cosmetic correction); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU); a part: Not carried over |
| CFA pattern (in "Calibrating frames") | [Debayer](procedures/debayer.md#the-bayer-pattern) (The Bayer pattern); [Header keywords](formats/header-keywords.md#colour-filters) (Colour filters); [Images](developer/images.md#colour-mosaics) (Colour mosaics) |
| Colour filter array (in comments, for "CFA pattern") | [Debayer](procedures/debayer.md#the-bayer-pattern) (The Bayer pattern); [Header keywords](formats/header-keywords.md#colour-filters) (Colour filters); [Images](developer/images.md#colour-mosaics) (Colour mosaics) |
| Defective pixels | [Cosmetic Correction](procedures/cosmetic_correction.md); [Preprocessing](developer/preprocessing.md#defective-pixels) (for developers; Defective pixels); [Testing](developer/testing.md#calibration) (Calibration); [Recorded figures](developer/recorded-figures.md#calibration-and-cosmetic-correction) (Calibration and cosmetic correction) |
| Detection in a frame (in "Defective pixels") | [Cosmetic Correction](procedures/cosmetic_correction.md#hot-and-cold-pixels-in-a-frame) (Hot and cold pixels in a frame); [Recorded figures](developer/recorded-figures.md#calibration-and-cosmetic-correction) (Calibration and cosmetic correction) |
| Superbias | [Masters](procedures/masters.md#the-superbias) (The superbias); [Multiscale median](methods/multiscale-median.md); [Testing](developer/testing.md#tests-of-the-engine-by-area) (Tests of the engine by area) |
| Cosmetic correction | [Cosmetic Correction](procedures/cosmetic_correction.md); [Line Pattern Removal](processes/line_pattern_removal.md); [Preprocessing](developer/preprocessing.md#defective-pixels) (for developers; Defective pixels); [Testing](developer/testing.md#calibration) (Calibration); [Recorded figures](developer/recorded-figures.md#calibration-and-cosmetic-correction) (Calibration and cosmetic correction); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Defects that recur in the series (in "Cosmetic correction") | [Cosmetic Correction](procedures/cosmetic_correction.md#defects-that-recur) (Defects that recur); [Recorded figures](developer/recorded-figures.md#calibration-and-cosmetic-correction) (Calibration and cosmetic correction); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Line pattern removal | [Line Pattern Removal](processes/line_pattern_removal.md); [Testing](developer/testing.md#calibration) (Calibration); [Recorded figures](developer/recorded-figures.md#calibration-and-cosmetic-correction) (Calibration and cosmetic correction); a part: Not carried over |
| Debayering frames | [Debayer](procedures/debayer.md); [Testing](developer/testing.md#tests-of-the-engine-by-area) (Tests of the engine by area) |
| Registering frames | [Star Alignment](procedures/star_alignment.md); [Star profiles](methods/star-profiles.md); [Star matching](methods/star-matching.md); [Distortion spline](methods/distortion-spline.md); [Interpolation](methods/interpolation.md); [Compensated clamp](methods/compensated-clamp.md); [Channel alignment](methods/channel-alignment.md) (method); [Preprocessing](developer/preprocessing.md#star-alignment) (for developers; Star Alignment); [Testing](developer/testing.md#alignment-drizzle-and-coordinates) (Alignment, drizzle and coordinates); [Recorded figures](developer/recorded-figures.md#stars-and-matching) (Stars and matching); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Distortion (in "Registering frames") | [Distortion spline](methods/distortion-spline.md) |
| Resampling (in "Registering frames") | [Interpolation](methods/interpolation.md); [Compensated clamp](methods/compensated-clamp.md); [Star Alignment](procedures/star_alignment.md) |
| Colour channels each by itself (in "Registering frames") | [Channel alignment](methods/channel-alignment.md) (method); [Recorded figures](developer/recorded-figures.md#stars-and-matching) (Stars and matching) |
| Colour channels (in comments, for "Colour channels each by itself") | [Channel alignment](methods/channel-alignment.md) (method); [Recorded figures](developer/recorded-figures.md#stars-and-matching) (Stars and matching) |
| Drizzle integration (in "Frame lists and calibration") | [Drizzle Integration](procedures/drizzle_integration.md); [Preprocessing](developer/preprocessing.md#drizzle-integration) (for developers; Drizzle Integration); [Testing](developer/testing.md#alignment-drizzle-and-coordinates) (Alignment, drizzle and coordinates); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU); a part: Not carried over |
| The area all frames cover | [The area all frames cover](procedures/common_area.md); [Preprocessing](developer/preprocessing.md#the-common-area) (for developers; The common area); [Testing](developer/testing.md#tests-of-the-engine-by-area) (Tests of the engine by area); [Recorded figures](developer/recorded-figures.md#normalisation-weights-and-integration) (Normalisation, weights and integration); a part: Not carried over |
| Star measurement and aberrations | [Star Measurement and Aberration Inspector](procedures/star_measurement.md); [Star profiles](methods/star-profiles.md); [Frame weights](methods/frame-weights.md#star-weight) (Star weight); [Testing](developer/testing.md#star-measurement-and-weights) (Star measurement and weights); [Recorded figures](developer/recorded-figures.md#stars-and-matching) (Stars and matching); a part: Not carried over |
| Profiles (in "Star measurement and aberrations") | [Star profiles](methods/star-profiles.md); [Recorded figures](developer/recorded-figures.md#stars-and-matching) (Stars and matching) |
| Field Illumination (in "Frame lists and calibration") | [Field Illumination](procedures/field_illumination.md); [Testing](developer/testing.md#tests-of-the-engine-by-area) (Tests of the engine by area); [Recorded figures](developer/recorded-figures.md#illumination-halos-and-dark-structures) (Illumination, halos and dark structures); a part: Not carried over |
| Spectral colour calibration | [Spectrophotometric Colour Calibration](processes/spectrophotometric_colour_calibration.md); [Spectral curves](procedures/spectral_curves.md); [Spectral curve files](formats/spectral-curves.md); [Synthetic photometry](methods/synthetic-photometry.md); [Aperture photometry](methods/aperture-photometry.md); [Robust line fit](methods/robust-line-fit.md); [Compute layer](developer/compute-layer.md#spectra) (Spectra); [Testing](developer/testing.md#tests-of-the-engine-by-area) (Tests of the engine by area) |
| Stars without a spectrum | [Star colour temperature](methods/star-colour-temperature.md) |
| The process with the catalogue | [Spectrophotometric Colour Calibration](processes/spectrophotometric_colour_calibration.md); [Star catalogue services](developer/star-catalogue-services.md#the-fit-of-the-colour-calibration) (The fit of the colour calibration); [Testing](developer/testing.md#tests-of-the-engine-by-area) (Tests of the engine by area) |
| Spectrophotometric colour calibration (in comments, for "The process with the catalogue") | [Spectrophotometric Colour Calibration](processes/spectrophotometric_colour_calibration.md); [Testing](developer/testing.md#tests-of-the-engine-by-area) (Tests of the engine by area) |
| Suggestions from the header | [Spectral curves](procedures/spectral_curves.md#suggestions-from-the-header) (Suggestions from the header); [GUI](developer/gui.md#panels-of-single-processes) (Panels of single processes); [Testing](developer/testing.md#tests-of-the-graphical-program) (Tests of the graphical program) |
| Broadband star colours | [Broadband Star Colour](processes/broadband_star_colour.md); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); [Recorded figures](developer/recorded-figures.md#colour) (Colour) |
| Broadband star colour (in comments, for "Broadband star colours") | [Broadband Star Colour](processes/broadband_star_colour.md); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); [Recorded figures](developer/recorded-figures.md#colour) (Colour) |
| Flux calibration | [Flux Calibration](processes/flux_calibration.md); [Flux scale](methods/flux-scale.md); [Process declarations](developer/process-declarations.md#the-flux-scale) (The flux scale); [Roadmap](roadmap.md#further-uses-of-the-flux-calibration) (Further uses of the flux calibration); a part: Not carried over |
| Linear fit | [Linear Fit](processes/linear_fit.md) |
| Gradient removal by reference | [Gradient Removal by Reference](processes/reference_gradient_removal.md) |
| Limits (in "Gradient removal by reference") | [Gradient Removal by Reference](processes/reference_gradient_removal.md#limits) (Limits) |
| A survey as the reference | [Gradient Removal by Reference](processes/reference_gradient_removal.md#a-survey-as-the-reference) (A survey as the reference); [Star catalogue services](developer/star-catalogue-services.md#cutouts-of-sky-surveys) (Cutouts of sky surveys); [Recorded figures](developer/recorded-figures.md#illumination-halos-and-dark-structures) (Illumination, halos and dark structures); a part: Not carried over |
| Halo removal | [Halo Removal](processes/halo_removal.md); [Compute layer](developer/compute-layer.md#halo-removal) (Halo Removal); [Testing](developer/testing.md#halos-and-dark-structures) (Halos and dark structures); [Roadmap](roadmap.md#halo-shapes-kept-per-optical-setup) (Halo shapes kept per optical setup); [Recorded figures](developer/recorded-figures.md#illumination-halos-and-dark-structures) (Illumination, halos and dark structures); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Channels | [Combine Channels, Split Channels, Extract Luminance](procedures/channels.md); [Colour spaces](methods/colour-spaces.md); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); a part: Not carried over |
| LRGB Combination | [LRGB Combination](processes/lrgb_combination.md); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); a part: Not carried over |
| LRGB (in comments, for "LRGB Combination") | [LRGB Combination](processes/lrgb_combination.md); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); a part: Not carried over |
| Add Narrowband | [Add Narrowband](processes/add_narrowband.md); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); a part: Not carried over |
| Pixel Math with other images | [Pixel Math](processes/pixel_math.md); [Compute layer](developer/compute-layer.md#pixel-math) (Pixel Math); [Process declarations](developer/process-declarations.md#other-images) (Other images) |
| Pixel Math (in comments, for "Pixel Math with other images") | [Pixel Math](processes/pixel_math.md); [Compute layer](developer/compute-layer.md#pixel-math) (Pixel Math); [Process declarations](developer/process-declarations.md#other-images) (Other images) |
| Dual-band separation | [Dual-Band Separation](processes/dual_band_separation.md); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); [Recorded figures](developer/recorded-figures.md#colour) (Colour); a part: Not carried over |
| Continuum subtraction | [Continuum Subtraction](processes/continuum_subtraction.md); [Compute layer](developer/compute-layer.md#processes-with-other-images) (Processes with other images); [Testing](developer/testing.md#colour-and-channels) (Colour and channels); a part: Not carried over |
| World coordinates | [World coordinates](methods/world-coordinates.md); [Header keywords](formats/header-keywords.md#astrometric-solution) (Astrometric solution); [Testing](developer/testing.md#alignment-drizzle-and-coordinates) (Alignment, drizzle and coordinates) |
| Geometry | [Geometric transforms](methods/geometric-transforms.md); [Crop](processes/crop.md#which-mode-to-take) (Which mode to take); [Roadmap](roadmap.md#geometric-transforms-on-the-gpu) (Geometric transforms on the GPU) |
| Mosaics | [Reproject to Sky Grid](processes/sky_grid_reprojection.md); [Mosaic placement](methods/mosaic-placement.md); [Match Fields](processes/field_match.md); [Join Fields](processes/field_join.md); [Seams](methods/seams.md); [Compute layer](developer/compute-layer.md#mosaics) (Mosaics); [Roadmap](roadmap.md#a-sky-background-for-match-fields) (A sky background for Match Fields); a part: Not carried over |
| Plate solver | [Plate Solve](procedures/plate_solve.md); [Star matching](methods/star-matching.md#the-form-used-by-the-plate-solver) (The form used by the plate solver); [Testing](developer/testing.md#alignment-drizzle-and-coordinates) (Alignment, drizzle and coordinates); [Recorded figures](developer/recorded-figures.md#stars-and-matching) (Stars and matching) |
| Annotation | [Annotation](processes/annotate.md); [Annotation data](developer/annotation-data.md); [Annotation layout](methods/annotation-layout.md); [Poster labelling](methods/poster-labelling.md) |
| Star catalogue | [Star catalogue](procedures/star_catalogue.md) (procedure); [Catalogue geometry](methods/catalogue-geometry.md); [Star catalogue services](developer/star-catalogue-services.md); [Star catalogue](user/star-catalogue.md) (for users); [Star catalogue files](formats/star-catalogue.md) |
| Python interface | [Python](python.md); [Building](developer/building.md#python) (Python) |
| Document model | [Document model](developer/document-model.md); [Blend modes](methods/blend-modes.md); [Mixing and tone range](methods/mixing-and-tone-range.md); [Range Selection](processes/brightness_selection.md); [Retouching](procedures/retouching.md); [Recorded figures](developer/recorded-figures.md#document-and-program) (Document and program); a part: Not carried over |
| What a process acts on | [Concepts](user/concepts.md); [Document model](developer/document-model.md#targets-and-applying-a-process) (Targets and applying a process) |
| Compute layer | [Compute layer](developer/compute-layer.md) |
| Memory over a long session | [Compute layer](developer/compute-layer.md#memory-over-a-long-session) (Memory over a long session); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| GPU interface | [GPU](developer/gpu.md#the-interface) (The interface); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| Processes on a GPU device | [GPU](developer/gpu.md#a-process-on-a-device) (A process on a device); [GPU exactness](methods/gpu-exactness.md); [Recorded figures](developer/recorded-figures.md#times-memory-and-the-gpu) (Times, memory and the GPU) |
| AI inference | [Roadmap](roadmap.md#ai-inference) (AI inference) |
| Bridges | [Bridges](developer/bridges.md) |
| External tools | [Bridges](developer/bridges.md); [External tools](user/external-tools.md); [Deconvolution (BlurXTerminator)](processes/rc_astro_deconvolution.md); [Noise Reduction (NoiseXTerminator)](processes/rc_astro_noise_reduction.md); [Background Extraction (GraXpert)](processes/graxpert_background_extraction.md); [Value ranges](methods/value-ranges.md); [Removed part](methods/removed-part.md) |
| Scripts | [Script host](developer/script-host.md); [Your own processes as Python scripts](scripts.md) |
| File formats | [Image files](formats/image-files.md) |
| Export to PNG and JPEG | [Export](formats/export.md) |
| Windows | [GUI](developer/gui.md#main-window-and-workspace) (Main window and workspace) |
| The graphical program | [GUI](developer/gui.md); [Workspace](user/workspace.md); [Settings](user/settings.md); [Translations](developer/translations.md); [Opening and saving](user/opening-and-saving.md); [Image windows](user/image-windows.md); [Selections and tools](user/selections-and-tools.md); [Layers and masks](user/layers-and-masks.md); [Display Stretch](procedures/display_stretch.md); [History and variants](user/history-and-variants.md); [Preview and histogram](user/preview-and-histogram.md); [Process windows](user/process-windows.md); [Retouching](procedures/retouching.md); [Writing the documentation](developer/documentation.md); [Testing](developer/testing.md#tests-of-the-graphical-program) (Tests of the graphical program); [Recorded figures](developer/recorded-figures.md#document-and-program) (Document and program); a part: Not carried over |
| Language (in "The graphical program") | [Translations](developer/translations.md) |
| Preprocessing | [Preprocessing](user/preprocessing.md) (for users); [GUI](developer/gui.md#the-preprocessing-window) (The Preprocessing window) |
| File Browser | [File browser](user/file-browser.md); [GUI](developer/gui.md#files-and-the-file-browser) (Files and the File Browser); [Testing](developer/testing.md#tests-of-the-graphical-program) (Tests of the graphical program) |
| Frame Review | [Frame Review](procedures/frame_review.md); [GUI](developer/gui.md#frame-review) (Frame Review); [Testing](developer/testing.md#tests-of-the-graphical-program) (Tests of the graphical program) |
| Calibration | [Calibration](procedures/calibration.md); [Masters](procedures/masters.md#in-the-program) (In the program); [GUI](developer/gui.md#windows-for-one-operation) (Windows for one operation) |
| Open images as inputs of the frame windows | [Preprocessing](user/preprocessing.md#open-images-instead-of-files) (for users; Open images instead of files); [Preprocessing](developer/preprocessing.md#files-and-images-in-memory) (for developers; Files and images in memory); [Testing](developer/testing.md#windows-of-the-frame-commands) (Windows of the frame commands) |
| Cosmetic Correction and Debayer | [Cosmetic Correction](procedures/cosmetic_correction.md); [Debayer](procedures/debayer.md); [GUI](developer/gui.md#windows-for-one-operation) (Windows for one operation) |
| Star Alignment | [Star Alignment](procedures/star_alignment.md); [GUI](developer/gui.md#windows-for-one-operation) (Windows for one operation); [Testing](developer/testing.md#windows-of-the-frame-commands) (Windows of the frame commands) |
| Integration (in "The graphical program") | [Integration](procedures/integration.md); [GUI](developer/gui.md#windows-for-one-operation) (Windows for one operation); [Testing](developer/testing.md#windows-of-the-frame-commands) (Windows of the frame commands) |
| Local Normalisation | [Local Normalisation](procedures/local_normalisation.md); [GUI](developer/gui.md#windows-for-one-operation) (Windows for one operation); [Testing](developer/testing.md#windows-of-the-frame-commands) (Windows of the frame commands) |
| Drizzle Integration (in "The graphical program") | [Drizzle Integration](procedures/drizzle_integration.md); [GUI](developer/gui.md#windows-for-one-operation) (Windows for one operation); [Testing](developer/testing.md#windows-of-the-frame-commands) (Windows of the frame commands) |
| Channels (in "The graphical program") | [Combine Channels, Split Channels, Extract Luminance](procedures/channels.md); [LRGB Combination](processes/lrgb_combination.md#in-the-program) (In the program); [Add Narrowband](processes/add_narrowband.md#in-the-program) (In the program); [GUI](developer/gui.md#channel-and-information-windows) (Channel and information windows); [Testing](developer/testing.md#tests-of-the-graphical-program) (Tests of the graphical program) |
| Statistics | [Statistics](procedures/statistics.md); [GUI](developer/gui.md#channel-and-information-windows) (Channel and information windows) |
| Star Measurement and Aberration Inspector | [Star Measurement and Aberration Inspector](procedures/star_measurement.md); [GUI](developer/gui.md#channel-and-information-windows) (Channel and information windows) |
| Field Illumination (in "The graphical program") | [Field Illumination](procedures/field_illumination.md); [GUI](developer/gui.md#channel-and-information-windows) (Channel and information windows) |
| MCP server | [Assistants](user/assistants.md); [MCP server](developer/mcp-server.md); [Roadmap](roadmap.md#tasks-in-the-mcp-server) (Tasks in the MCP server) |
| Platforms | [Packaging](developer/packaging.md); [Building](developer/building.md) |
| Packages | [Packaging](developer/packaging.md) |
