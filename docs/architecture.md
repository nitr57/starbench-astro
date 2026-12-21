# Architecture

This page gives an overview of the parts of Starbench. How they work is described on the pages of the
[developer documentation](developer/README.md), and each process and each method has a page of its own
under [Processes](processes/README.md) and [Methods](methods/README.md). The table of
[former sections](#former-sections-and-their-new-pages) is for the comments in the source code that
name sections this document no longer has.

## Parts

| Part | What it is |
|---|---|
| Engine | C++ library without any Qt dependency. Holds images, the document model, the processes and the compute layer. |
| Command line | A thin program on the same engine. |
| User interface | Qt 6 Widgets (not QML). Talks to the engine only through its public interface. |
| Python interface | The package `starbench`: bindings to the engine (pybind11) and the functions generated from the process declarations. Built together with the engine, because the tests use it. |
| MCP server | Lets an AI assistant drive the running application, so it comes with the application (`app/`) and not with the engine alone. Off unless the user switches it on; see "MCP server" below. |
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

An inference helper, a separate process in which vendor AI runtimes run, is planned; see the
[Roadmap](roadmap.md).

## Former sections and their new pages

Comments in the source code name sections of this document by their former headings; this table says,
in the order of the document, which pages the text of each goes to, and "a part: Not carried over"
where a list of tests or a comparison in it has no new place.

| Former section | New page |
|---|---|
| Architecture | this page |
| Parts | this page |
| Processes are declared as data | [Process declarations](developer/process-declarations.md); [Compute layer](developer/compute-layer.md); [Processes](processes/README.md) (The processes); [Histogram Stretch](processes/midtone_stretch.md); [Arcsinh Stretch](processes/arcsinh_stretch.md); [Masked Stretch](processes/masked_stretch.md); [Balanced Stretch](processes/balanced_stretch.md); [Statistical Stretch](processes/statistical_stretch.md); [Star Stretch](processes/star_stretch.md); [Faint Stars](processes/faint_stars.md); [Detail-Preserving Stretch](processes/detail_preserving_stretch.md); [Generalised Hyperbolic Stretch](processes/generalised_hyperbolic_stretch.md); [Crop](processes/crop.md); [Rotate](processes/rotate.md); [Resample](processes/resample.md); [Neutral Background](processes/neutral_background.md); [Colour Balance](processes/colour_balance.md); [SCNR](processes/green_cast_removal.md); [Saturation](processes/saturation.md); [Colour Ranges](processes/colour_ranges.md); [Gradient Removal](processes/gradient_removal.md); [Gradient Removal by Reference](processes/reference_gradient_removal.md); [Halo Removal](processes/halo_removal.md); [Line Pattern Removal](processes/line_pattern_removal.md); [Curves](processes/curves.md); [Dynamic Range Compression](processes/dynamic_range_compression.md); [Invert](processes/invert.md); [Linear Fit](processes/linear_fit.md); [Pixel Math](processes/pixel_math.md); [Wavelet Noise Reduction](processes/wavelet_noise_reduction.md); [Wavelet Sharpening](processes/wavelet_sharpening.md); [Dark Structure Enhancement](processes/dark_structure_enhancement.md); [Multiscale Detail](processes/multiscale_detail.md); [Unsharp Mask](processes/unsharp_mask.md); [Gaussian Blur](processes/gaussian_blur.md); [Convolution](processes/convolution.md); [Starlet transform](methods/starlet-transform.md); [Testing](developer/testing.md) (Generic process tests); a part: Not carried over (comparison) |
| Settled curves (in "Processes are declared as data") | [Process declarations](developer/process-declarations.md) |
| `convolution` (in "Processes are declared as data") | [Convolution](processes/convolution.md) |
| Images | [Images](developer/images.md); [Image files](formats/image-files.md); a part: Not carried over (comparison) |
| Image statistics | [Statistics](procedures/statistics.md); [Noise estimation](methods/noise-estimation.md) |
| Header | [Header keywords](formats/header-keywords.md); [Image Header](processes/image_header.md) |
| Frame lists and calibration | [Procedures](procedures/README.md) |
| Reading rows | [Preprocessing](developer/preprocessing.md) (for developers) |
| Reading previews | [Preprocessing](developer/preprocessing.md) (for developers) |
| Frames, groups and masters of preprocessing | [Preprocessing](procedures/preprocess.md) (procedure) |
| The plan of preprocessing | [Preprocessing](procedures/preprocess.md) (procedure); [Preprocessing](developer/preprocessing.md) (for developers) |
| Combining frames | [Masters](procedures/masters.md); [Preprocessing](developer/preprocessing.md) (for developers); [GPU](developer/gpu.md); [Pixel rejection](methods/pixel-rejection.md) |
| Integrating frames | [Integration](procedures/integration.md); [Frame weights](methods/frame-weights.md) |
| Integration (in comments, for "Integrating frames") | [Integration](procedures/integration.md); [Frame weights](methods/frame-weights.md) |
| Rejection (in "Integrating frames") | [Pixel rejection](methods/pixel-rejection.md) |
| Weighting frames by their PSF signal | [Frame weights](methods/frame-weights.md); [Pixel rejection](methods/pixel-rejection.md); [Integration](procedures/integration.md); [Preprocessing](developer/preprocessing.md) (for developers); [GPU](developer/gpu.md) (Integration on a device) |
| Normalising frames locally | [Local Normalisation](procedures/local_normalisation.md); [Frame weights](methods/frame-weights.md); [Preprocessing](developer/preprocessing.md) (for developers) |
| Calibrating frames | [Calibration](procedures/calibration.md); [Preprocessing](developer/preprocessing.md) (for developers); [Preprocessing](procedures/preprocess.md) (procedure); a part: Not carried over (comparison); a part: Not carried over (list of tests) |
| CFA pattern (in "Calibrating frames") | [Calibration](procedures/calibration.md) (CFA pattern) |
| Colour filter array (in comments, for "CFA pattern") | [Calibration](procedures/calibration.md) (CFA pattern) |
| Defective pixels | [Cosmetic Correction](procedures/cosmetic_correction.md); [Preprocessing](developer/preprocessing.md) (for developers); a part: Not carried over (list of tests) |
| Detection in a frame (in "Defective pixels") | [Cosmetic Correction](procedures/cosmetic_correction.md) |
| Superbias | [Masters](procedures/masters.md); a part: Not carried over (list of tests) |
| Cosmetic correction | [Cosmetic Correction](procedures/cosmetic_correction.md); [Line Pattern Removal](processes/line_pattern_removal.md); a part: Not carried over (list of tests) |
| Defects that recur in the series (in "Cosmetic correction") | [Cosmetic Correction](procedures/cosmetic_correction.md) |
| Line pattern removal | [Line Pattern Removal](processes/line_pattern_removal.md); a part: Not carried over (comparison) |
| Debayering frames | [Debayer](procedures/debayer.md); a part: Not carried over (list of tests) |
| Registering frames | [Star Alignment](procedures/star_alignment.md); [Star profiles](methods/star-profiles.md); [Star matching](methods/star-matching.md); [Distortion spline](methods/distortion-spline.md); [Interpolation](methods/interpolation.md); [Compensated clamp](methods/compensated-clamp.md); [Preprocessing](developer/preprocessing.md) (for developers); [Channel alignment](methods/channel-alignment.md) (method); a part: Not carried over (list of tests) |
| Distortion (in "Registering frames") | [Distortion spline](methods/distortion-spline.md) |
| Resampling (in "Registering frames") | [Interpolation](methods/interpolation.md); [Compensated clamp](methods/compensated-clamp.md); [Star Alignment](procedures/star_alignment.md) |
| Colour channels each by itself (in "Registering frames") | [Channel alignment](methods/channel-alignment.md) (method) |
| Colour channels (in comments, for "Colour channels each by itself") | [Channel alignment](methods/channel-alignment.md) (method) |
| Drizzle integration (in "Frame lists and calibration") | [Drizzle Integration](procedures/drizzle_integration.md); [Preprocessing](developer/preprocessing.md) (for developers); a part: Not carried over (comparison); a part: Not carried over (list of tests) |
| The area all frames cover | [The area all frames cover](procedures/common_area.md); a part: Not carried over (comparison); a part: Not carried over (list of tests) |
| Star measurement and aberrations | [Star Measurement and Aberration Inspector](procedures/star_measurement.md); [Star profiles](methods/star-profiles.md); [Frame weights](methods/frame-weights.md) (Frame weight from stars); a part: Not carried over (comparison) |
| Profiles (in "Star measurement and aberrations") | [Star profiles](methods/star-profiles.md) |
| Field Illumination (in "Frame lists and calibration") | [Field Illumination](procedures/field_illumination.md); a part: Not carried over (comparison); a part: Not carried over (list of tests) |
| Spectral colour calibration | [Spectrophotometric Colour Calibration](processes/spectrophotometric_colour_calibration.md); [Spectral curves](procedures/spectral_curves.md); [Spectral curve files](formats/spectral-curves.md); [Synthetic photometry](methods/synthetic-photometry.md); [Aperture photometry](methods/aperture-photometry.md); [Robust line fit](methods/robust-line-fit.md); a part: Not carried over (list of tests) |
| Stars without a spectrum | [Star colour temperature](methods/star-colour-temperature.md) |
| The process with the catalogue | [Spectrophotometric Colour Calibration](processes/spectrophotometric_colour_calibration.md); a part: Not carried over (list of tests) |
| Spectrophotometric colour calibration (in comments, for "The process with the catalogue") | [Spectrophotometric Colour Calibration](processes/spectrophotometric_colour_calibration.md); a part: Not carried over (list of tests) |
| Suggestions from the header | [Spectral curves](procedures/spectral_curves.md); a part: Not carried over (list of tests) |
| Broadband star colours | [Broadband Star Colour](processes/broadband_star_colour.md) |
| Broadband star colour (in comments, for "Broadband star colours") | [Broadband Star Colour](processes/broadband_star_colour.md) |
| Flux calibration | [Flux Calibration](processes/flux_calibration.md); [Flux scale](methods/flux-scale.md); a part: Not carried over (comparison) |
| Linear fit | [Linear Fit](processes/linear_fit.md) |
| Gradient removal by reference | [Gradient Removal by Reference](processes/reference_gradient_removal.md) |
| Limits (in "Gradient removal by reference") | [Gradient Removal by Reference](processes/reference_gradient_removal.md) |
| A survey as the reference | [Gradient Removal by Reference](processes/reference_gradient_removal.md); a part: Not carried over (comparison) |
| Halo removal | [Halo Removal](processes/halo_removal.md) |
| Channels | [Combine Channels, Split Channels, Extract Luminance](procedures/channels.md); [Colour spaces](methods/colour-spaces.md); a part: Not carried over (comparison); a part: Not carried over (list of tests) |
| LRGB Combination | [LRGB Combination](processes/lrgb_combination.md); a part: Not carried over (comparison) |
| LRGB (in comments, for "LRGB Combination") | [LRGB Combination](processes/lrgb_combination.md); a part: Not carried over (comparison) |
| Add Narrowband | [Add Narrowband](processes/add_narrowband.md); a part: Not carried over (comparison) |
| Pixel Math with other images | [Pixel Math](processes/pixel_math.md) |
| Pixel Math (in comments, for "Pixel Math with other images") | [Pixel Math](processes/pixel_math.md) |
| Dual-band separation | [Dual-Band Separation](processes/dual_band_separation.md); a part: Not carried over (comparison) |
| Continuum subtraction | [Continuum Subtraction](processes/continuum_subtraction.md); a part: Not carried over (comparison) |
| World coordinates | [World coordinates](methods/world-coordinates.md) |
| Geometry | [Geometric transforms](methods/geometric-transforms.md); [Crop](processes/crop.md) (Crop modes and other images) |
| Mosaics | [Reproject to Sky Grid](processes/sky_grid_reprojection.md); [Mosaic placement](methods/mosaic-placement.md); [Join Fields](processes/field_join.md); [Seams](methods/seams.md); [Match Fields](processes/field_match.md); a part: Not carried over (comparison) |
| Plate solver | [Plate Solve](procedures/plate_solve.md) |
| Annotation | [Annotation](processes/annotate.md); [Annotation data](developer/annotation-data.md); [Annotation layout](methods/annotation-layout.md); [Poster labelling](methods/poster-labelling.md) (Styles) |
| Star catalogue | [Star catalogue](procedures/star_catalogue.md) (procedure); [Star catalogue services](developer/star-catalogue-services.md); [Star catalogue](user/star-catalogue.md) (for users); [Star catalogue files](formats/star-catalogue.md); a part: Not carried over (list of tests) |
| Python interface | [Python](python.md) |
| Document model | [Document model](developer/document-model.md); [Blend modes](methods/blend-modes.md); [Range Selection](processes/brightness_selection.md); a part: Not carried over (comparison) |
| What a process acts on | [Concepts](user/concepts.md) |
| Compute layer | [Compute layer](developer/compute-layer.md) |
| Memory over a long session | [Compute layer](developer/compute-layer.md) |
| GPU interface | [GPU](developer/gpu.md) |
| Processes on a GPU device | [GPU](developer/gpu.md); [GPU exactness](methods/gpu-exactness.md) |
| AI inference | [Roadmap](roadmap.md) (Planned: AI inference) |
| Bridges | [Bridges](developer/bridges.md) |
| External tools | [Bridges](developer/bridges.md); [Deconvolution (BlurXTerminator)](processes/rc_astro_deconvolution.md) (In the program, RC-Astro); [Noise Reduction (NoiseXTerminator)](processes/rc_astro_noise_reduction.md) (In the program); [External tools](user/external-tools.md); [Value ranges](methods/value-ranges.md); [Removed part](methods/removed-part.md); [Background Extraction (GraXpert)](processes/graxpert_background_extraction.md) |
| Scripts | [Script host](developer/script-host.md); [Your own processes as Python scripts](scripts.md) |
| File formats | [Image files](formats/image-files.md) |
| Export to PNG and JPEG | [Export](formats/export.md) |
| Windows | [GUI](developer/gui.md) |
| The graphical program | [GUI](developer/gui.md); [Workspace](user/workspace.md) (Panels and their arrangement); [Settings](user/settings.md); [Translations](developer/translations.md); [Opening and saving](user/opening-and-saving.md); [Image windows](user/image-windows.md); [Selections and tools](user/selections-and-tools.md); [Layers and masks](user/layers-and-masks.md); [Display Stretch](procedures/display_stretch.md); [History and variants](user/history-and-variants.md); [Preview and histogram](user/preview-and-histogram.md); [Process windows](user/process-windows.md); [Writing the documentation](developer/documentation.md); a part: Not carried over (list of tests); a part: Not carried over (comparison) |
| Language (in "The graphical program") | [Translations](developer/translations.md) |
| Preprocessing | [Preprocessing](user/preprocessing.md) (for users) |
| File Browser | [File browser](user/file-browser.md); a part: Not carried over (list of tests) |
| Frame Review | [Frame Review](procedures/frame_review.md); a part: Not carried over (list of tests) |
| Calibration | [Calibration](procedures/calibration.md) |
| Open images as inputs of the frame windows | [Preprocessing](user/preprocessing.md) (for users) |
| Cosmetic Correction and Debayer | [Cosmetic Correction](procedures/cosmetic_correction.md) |
| Star Alignment | [Star Alignment](procedures/star_alignment.md) |
| Integration (in "The graphical program") | [Integration](procedures/integration.md); a part: Not carried over (list of tests) |
| Local Normalisation | [Local Normalisation](procedures/local_normalisation.md) |
| Drizzle Integration (in "The graphical program") | [Drizzle Integration](procedures/drizzle_integration.md) |
| Channels (in "The graphical program") | [Combine Channels, Split Channels, Extract Luminance](procedures/channels.md); [LRGB Combination](processes/lrgb_combination.md) (In the program); [Add Narrowband](processes/add_narrowband.md) (In the program); a part: Not carried over (list of tests) |
| Statistics | [Statistics](procedures/statistics.md) |
| Star Measurement and Aberration Inspector | [Star Measurement and Aberration Inspector](procedures/star_measurement.md) |
| Field Illumination (in "The graphical program") | [Field Illumination](procedures/field_illumination.md) |
| MCP server | [Assistants](user/assistants.md) (Switching the server on, The user stays in charge); [MCP server](developer/mcp-server.md); [Roadmap](roadmap.md); a part: Not carried over (list of tests) |
| Platforms | [Packaging](developer/packaging.md) |
| Packages | [Packaging](developer/packaging.md) |
