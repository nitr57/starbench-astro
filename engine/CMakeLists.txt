# SPDX-License-Identifier: GPL-3.0-or-later

configure_file(src/version_config.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version_config.h"
    @ONLY)
# Where the collections of camera and filter curves lie (cmake/StarbenchInstallDirs.cmake).
configure_file(src/spectra_folders_config.h.in
    "${CMAKE_CURRENT_BINARY_DIR}/generated/spectra_folders_config.h" @ONLY)

add_library(starbench_engine STATIC
    include/starbench/stack_analysis.h
    src/stack_analysis.cpp
    include/starbench/channel_matching.h
    src/channel_matching.cpp
    include/starbench/astro_detective.h
    src/astro_detective.cpp
    include/starbench/blind_solver.h
    include/starbench/narrowband_colour.h
    include/starbench/background_model_check.h
    include/starbench/faint_stars.h
    include/starbench/sample_range.h
    include/starbench/halo_findings.h
    include/starbench/halo_stars.h
    include/starbench/balanced_stretch.h
    include/starbench/brush.h
    include/starbench/calibration.h
    include/starbench/channels.h
    include/starbench/colour_profile.h
    include/starbench/colour_ranges.h
    include/starbench/continuum.h
    include/starbench/convolution_kernel.h
    include/starbench/cosmetic_correction.h
    include/starbench/credit.h
    include/starbench/data_numbers.h
    include/starbench/debayer.h
    include/starbench/defects.h
    include/starbench/display.h
    include/starbench/common_area.h
    include/starbench/drizzle.h
    include/starbench/document.h
    include/starbench/dual_band.h
    include/starbench/external_tool_licences.h
    include/starbench/external_tools.h
    include/starbench/field_matching.h
    include/starbench/field_placement.h
    include/starbench/frame_combination.h
    include/starbench/geometry.h
    include/starbench/gradient.h
    include/starbench/history.h
    include/starbench/illumination.h
    include/starbench/gpu.h
    include/starbench/header_keywords.h
    include/starbench/image.h
    include/starbench/pixel_metadata.h
    include/starbench/image_export.h
    include/starbench/frame_io.h
    include/starbench/image_io.h
    include/starbench/project_file.h
    include/starbench/image_preview.h
    include/starbench/integration.h
    include/starbench/layer.h
    include/starbench/local_normalisation.h
    include/starbench/layer_transform.h
    include/starbench/line_pattern.h
    include/starbench/line_profile.h
    include/starbench/lrgb_combine.h
    include/starbench/pixel_math_images.h
    include/starbench/mask_brush.h
    include/starbench/mask_image.h
    include/starbench/memory_allocator.h
    include/starbench/multiscale_detail.h
    include/starbench/notices.h
    include/starbench/process.h
    include/starbench/process_declaration.h
    include/starbench/plate_solver.h
    include/starbench/point_curve.h
    include/starbench/process_sequence.h
    include/starbench/psf_signal.h
    include/starbench/registration.h
    include/starbench/reference_fit.h
    include/starbench/reference_gradient.h
    include/starbench/registration_record.h
    include/starbench/removed_part.h
    include/starbench/result_metadata.h
    include/starbench/selection_curve.h
    include/starbench/selection_shape.h
    include/starbench/similarity.h
    include/starbench/sky_mosaic.h
    include/starbench/sky_survey.h
    include/starbench/star_catalogue.h
    include/starbench/star_field.h
    include/starbench/star_measurement.h
    include/starbench/statistics.h
    include/starbench/stretch_curve.h
    include/starbench/superbias.h
    include/starbench/tone_range.h
    include/starbench/version.h
    include/starbench/world_coordinates.h
    src/channels/channels.cpp
    src/channels/dual_band.cpp
    src/channels/colour_spaces.h
    src/channels/lightness.h
    src/channels/lrgb.h
    src/data_numbers.cpp
    src/display/display.cpp
    src/document/blending.cpp
    src/document/blending.h
    src/document/brush.cpp
    src/document/clipping.cpp
    src/document/document.cpp
    src/document/document_implementation.h
    src/document/gradient.cpp
    src/document/groups.cpp
    src/document/history.cpp
    src/document/history_files.cpp
    src/document/history_files.h
    src/document/history_store.cpp
    src/document/history_store.h
    src/document/layer.cpp
    src/document/layer_transform.cpp
    src/document/mask_image.cpp
    src/document/merging.cpp
    src/document/mixing.cpp
    src/document/mixing.h
    src/document/process_sequence.cpp
    src/document/render.cpp
    src/document/pixel_metadata.cpp
    src/document/pixel_metadata.h
    src/document/selection_making.h
    src/document/selection_shape.cpp
    src/document/several_layers.cpp
    src/document/similarity.cpp
    src/gpu/float64_way.cpp
    src/gpu/float64_way.h
    src/gpu/gpu_common.cpp
    src/gpu/gpu_common.h
    src/gpu/median.cpp
    src/gpu/median.h
    src/gpu/tiled_kernel.cpp
    src/gpu/tiled_kernel.h
    src/frames/acquisition.cpp
    src/frames/acquisition.h
    src/frames/calibration.cpp
    src/frames/calibration_hook.h
    src/frames/calibration_lanes.h
    src/frames/calibration_vector.h
    src/frames/channel_alignment.cpp
    src/frames/colour_filter_array.cpp
    src/frames/common_area.cpp
    src/frames/cosmetic_correction.cpp
    src/frames/debayer.cpp
    src/frames/defects.cpp
    src/frames/distortion.cpp
    src/frames/distortion.h
    src/frames/drizzle.cpp
    src/frames/drizzle_geometry.cpp
    src/frames/drizzle_geometry.h
    src/frames/drizzle_rejection.h
    src/frames/frame_combination.cpp
    include/starbench/frame_weight.h
    src/frames/frame_weight.cpp
    include/starbench/frame_commands.h
    src/frames/frame_commands.cpp
    src/frames/frame_commands_calibration.cpp
    src/frames/frame_commands_parts.h
    src/frames/frame_commands_registration.cpp
    src/frames/frame_commands_stacking.cpp
    src/frames/frame_io.cpp
    src/frames/frame_set.cpp
    src/frames/frame_set.h
    src/frames/master_overscan.h
    src/frames/master_row_order.cpp
    src/frames/master_row_order.h
    src/frames/integration.cpp
    src/frames/integration_device.cpp
    src/frames/integration_device.h
    src/frames/integration_frames.h
    src/frames/integration_pixel.cpp
    src/frames/integration_pixel.h
    src/frames/large_scale_area.cpp
    src/frames/large_scale_area.h
    src/frames/line_pattern.cpp
    src/frames/local_normalisation.cpp
    src/frames/normalisation_model.cpp
    src/frames/normalisation_model.h
    src/frames/pixel_rejection.cpp
    src/frames/pixel_rejection.h
    src/frames/psf_signal.cpp
    src/frames/registration.cpp
    src/frames/registration_record.cpp
    src/frames/resampling_device.cpp
    src/frames/resampling_device.h
    src/frames/resampling_kernel.h
    src/frames/star_matching.cpp
    src/frames/superbias.cpp
    src/frames/thread_shares.h
    # Frames, groups and masters, settings, plan, run and report of preprocessing.
    include/starbench/frame_review_rules.h
    include/starbench/preprocessing_arrangement.h
    include/starbench/preprocessing_frames.h
    include/starbench/preprocessing_journal.h
    include/starbench/preprocessing_masters.h
    include/starbench/preprocessing_plan.h
    include/starbench/preprocessing_report.h
    include/starbench/preprocessing_run.h
    include/starbench/preprocessing_settings.h
    src/preprocessing/frame_review_rules.cpp
    src/preprocessing/preprocessing_arrangement.cpp
    src/preprocessing/preprocessing_frames.cpp
    src/preprocessing/preprocessing_journal.cpp
    src/preprocessing/preprocessing_journal_detail.h
    src/preprocessing/preprocessing_json.h
    src/preprocessing/preprocessing_masters.cpp
    src/preprocessing/preprocessing_plan.cpp
    src/preprocessing/preprocessing_report.cpp
    src/preprocessing/preprocessing_run.cpp
    src/preprocessing/preprocessing_settings.cpp
    src/header/header_keywords.cpp
    src/image.cpp
    src/image_with_metadata.h
    src/line_profile.cpp
    src/io/binary_file.cpp
    src/io/binary_file.h
    src/io/dng_mosaic.cpp
    src/io/dng_mosaic.h
    src/io/fits_format.cpp
    src/io/fits_format.h
    src/io/format.h
    src/io/colour_matrix.h
    src/io/colour_profile.cpp
    src/io/format_notes.cpp
    src/io/header_text.cpp
    src/io/header_text.h
    src/io/icc_profile.cpp
    src/io/icc_profile.h
    src/io/image_export.cpp
    src/io/image_io.cpp
    src/io/image_preview.cpp
    src/io/lossless_jpeg.cpp
    src/io/lossless_jpeg.h
    src/io/matrix_profile.h
    src/io/opened_image.cpp
    src/io/private_directory.h
    src/io/project_file.cpp
    src/io/raw_format.h
    src/io/sample_conversion.h
    src/io/sha_digest.cpp
    src/io/sha_digest.h
    src/io/tiff_format.h
    src/io/xisf_format.h
    src/io/xxh64.cpp
    src/io/xxh64.h
    src/illumination/illumination.cpp
    src/illumination/illumination_files.cpp
    src/illumination/illumination_fit.cpp
    src/illumination/illumination_fit.h
    src/illumination/illumination_text.cpp
    src/illumination/illumination_text.h
    src/mosaic/join.cpp
    src/mosaic/least_squares.h
    src/mosaic/match.cpp
    src/mosaic/overlap_step.cpp
    src/mosaic/overlap_step.h
    src/mosaic/anchor.cpp
    src/mosaic/placement.cpp
    src/mosaic/reprojection.cpp
    src/mosaic/seam.cpp
    src/mosaic/seam.h
    src/mosaic/sky_grid.cpp
    src/mosaic/solve_cache.h
    src/multiscale/compact_sources.cpp
    src/multiscale/compact_sources.h
    src/multiscale/convolution_2d.cpp
    src/multiscale/convolution_2d.h
    src/multiscale/fourier.cpp
    src/multiscale/fourier.h
    src/multiscale/median_device.cpp
    src/multiscale/median_device.h
    src/multiscale/median_transform.cpp
    src/multiscale/median_transform.h
    src/multiscale/median_wavelet.cpp
    src/multiscale/median_wavelet.h
    src/multiscale/morphology.cpp
    src/multiscale/morphology.h
    src/multiscale/neighbour_noise.cpp
    src/multiscale/neighbour_noise.h
    src/multiscale/noise_estimate.cpp
    src/multiscale/noise_estimate.h
    src/multiscale/noise_level.cpp
    src/multiscale/noise_level.h
    src/multiscale/opponent_colour.h
    src/multiscale/plane_filters.cpp
    src/multiscale/plane_filters.h
    src/multiscale/starlet.cpp
    src/multiscale/starlet.h
    src/multiscale/support_estimate.cpp
    src/multiscale/support_estimate.h
    src/process/credit.cpp
    src/process/credits.h
    src/process/mask_brush.cpp
    src/process/memory_allocator.cpp
    src/process/parallel.cpp
    src/process/float_result.h
    src/process/parallel.h
    src/process/worker_pool.cpp
    src/process/worker_pool.h
    src/notices.cpp
    src/notices_data.h
    src/process/parameter_set.cpp
    src/process/tone_range.cpp
    src/process/tone_range.h
    src/process/process.cpp
    src/process/removed_part.cpp
    src/process/sample_range.cpp
    src/process/sample_range_text.h
    src/process/process_declaration.cpp
    src/sampling/clamped_light.cpp
    src/sampling/clamped_light.h
    src/sampling/interpolation.h
    src/stars/source_rows.cpp
    src/stars/source_rows.h
    src/stars/star_detection.cpp
    src/stars/star_field.cpp
    src/stars/star_detection.h
    src/stars/linear_solve.h
    src/stars/star_measurement.cpp
    src/radix_selection.h
    src/statistics.cpp
    src/statistics_range.h
    src/test_environment.h
    src/text/number_text.cpp
    src/text/number_text.h
    src/tiling/tile_plan.cpp
    src/tiling/tile_plan.h
    src/version.cpp
)
add_library(starbench::engine ALIAS starbench_engine)

# The processes: one source file each, and one line in the list in src/processes/registry.cpp.
target_sources(starbench_engine PRIVATE
    src/processes/adaptive_histogram_equalisation.cpp
    src/processes/adaptive_histogram_equalisation.h
    src/processes/adaptive_histogram_equalisation_device.cpp
    src/processes/adaptive_histogram_equalisation_device.h
    src/processes/add_narrowband.cpp
    src/processes/annotate.cpp
    src/processes/arcsinh_stretch.cpp
    src/processes/auto_stretch.cpp
    src/processes/balanced_stretch.cpp
    src/processes/background_cells.cpp
    src/processes/background_cells.h
    src/processes/brightness.h
    src/processes/brightness_selection.cpp
    src/processes/broadband_star_colour.cpp
    src/processes/calibration_stars.cpp
    src/processes/calibration_stars.h
    src/processes/camera_description.cpp
    src/processes/camera_description.h
    src/processes/camera_suggestions.cpp
    src/processes/channel_scale.cpp
    src/processes/channel_scale.h
    src/processes/colour_balance.cpp
    src/processes/colour_ranges.cpp
    src/processes/continuum_subtraction.cpp
    src/processes/convert_to_srgb.cpp
    src/processes/convolution.cpp
    src/processes/convolution_gpu.cpp
    src/processes/convolution_gpu.h
    src/processes/convolution_kernel.cpp
    src/processes/convolution_kernel.h
    src/processes/crop.cpp
    src/processes/curve_choices.cpp
    src/processes/curve_choices.h
    src/processes/curves.cpp
    src/processes/dark_structure_enhancement.cpp
    src/processes/detail_preserving_stretch.cpp
    src/processes/detail_preserving_stretch.h
    src/processes/dual_band_separation.cpp
    src/processes/duo_narrowband_calibration.cpp
    src/processes/dynamic_range_compression.cpp
    src/processes/dynamic_range_compression_device.h
    src/processes/faint_stars.cpp
    src/processes/field_join.cpp
    src/processes/field_match.cpp
    src/processes/flexible_surface.cpp
    src/processes/flexible_surface.h
    src/processes/flux_calibration.cpp
    src/processes/gaussian_blur.cpp
    src/processes/gaussian_smoothing.cpp
    src/processes/gaussian_smoothing.h
    src/processes/geometry.cpp
    src/processes/geometry_core.h
    src/processes/generalised_hyperbolic_stretch.cpp
    src/processes/gradient_removal.cpp
    src/processes/image_header.cpp
    src/processes/green_cast_removal.cpp
    src/processes/halo_removal.cpp
    src/processes/hyperbolic_curve.h
    src/processes/invert.cpp
    src/processes/kept_curves.cpp
    src/processes/kept_curves.h
    src/processes/line_pattern_removal.cpp
    src/processes/linear_fit.cpp
    src/processes/lrgb_combination.cpp
    src/processes/masked_steps_lanes.h
    src/processes/masked_steps_table.cpp
    src/processes/masked_steps_table.h
    src/processes/masked_steps_vector.h
    src/processes/masked_stretch.cpp
    src/processes/masked_stretch.h
    src/processes/midtone_stretch.cpp
    src/processes/midtone_transfer.cpp
    src/processes/midtone_transfer.h
    src/processes/morphological_filter.cpp
    src/processes/multiscale_detail.cpp
    src/processes/neutral_background.cpp
    src/processes/pixel_math.cpp
    src/processes/pixel_math_language.cpp
    src/processes/pixel_math_language.h
    src/processes/reference_gradient_removal.cpp
    src/processes/registry.cpp
    src/processes/resample.cpp
    src/processes/rotate.cpp
    src/processes/saturation.cpp
    src/processes/sky_grid_reprojection.cpp
    src/processes/sky_measure.cpp
    src/processes/sky_measure.h
    src/processes/spectrophotometric_colour_calibration.cpp
    src/processes/star_selection.cpp
    src/processes/star_stretch.cpp
    src/processes/statistical_stretch.cpp
    src/processes/stretch_curve.cpp
    src/processes/unsharp_mask.cpp
    src/processes/unsharp_mask_gpu.cpp
    src/processes/unsharp_mask_gpu.h
    src/processes/wavelet_fast.cpp
    src/processes/wavelet_noise_reduction.cpp
    src/processes/wavelet_sharpening.cpp
)

# Spectrophotometric colour calibration (src/spectra): curves over wavelength, synthetic
# photometry, the colours of stars as black bodies, photometry of stars at given positions and
# the fit of the colour factors. The
# tables of measured_spectra_data.cpp are written by src/spectra/make_measured_spectra.py from
# the original files (docs/provenance.md); the build only compiles them.
target_sources(starbench_engine PRIVATE
    include/starbench/broadband_star_colour.h
    include/starbench/camera_suggestions.h
    include/starbench/catalogue_colour_calibration.h
    include/starbench/flux_scale.h
    include/starbench/spectral_calibration.h
    include/starbench/spectral_curves.h
    include/starbench/spcc_database.h
    include/starbench/star_colour.h
    include/starbench/star_photometry.h
    include/starbench/synthetic_photometry.h
    src/spectra/broadband_colours.cpp
    src/spectra/broadband_colours.h
    src/spectra/colour_fit.cpp
    src/spectra/colour_fit_detail.h
    src/spectra/continuum_fit.cpp
    src/spectra/curve.cpp
    src/spectra/curve_collection.cpp
    src/spectra/spcc_database.cpp
    src/spectra/spcc_database.h
    src/spectra/curve_files.cpp
    src/spectra/curve_pieces.h
    src/spectra/flux_scale.cpp
    src/spectra/measured_spectra.h
    src/spectra/measured_spectra_data.cpp
    src/spectra/spectral_calibration.cpp
    src/spectra/star_colour.cpp
    src/spectra/temperature_table.cpp
    src/spectra/star_photometry.cpp
    src/spectra/star_photometry_detail.h
    src/spectra/synthetic_photometry.cpp
    src/stars/star_fit.h
)

# Bridges to external tools (src/external): processes whose work a separate program does, and the
# layer that runs such programs, with one implementation for Windows and one for the others.
target_sources(starbench_engine PRIVATE
    src/external/bridge.cpp
    src/external/bridge.h
    src/external/deepsnr.cpp
    src/external/exchange.cpp
    src/external/exchange.h
    src/external/graphics_turn.cpp
    src/external/graphics_turn.h
    src/external/graxpert.cpp
    src/external/json.cpp
    src/external/json.h
    src/external/licences.cpp
    src/external/rc_astro.cpp
    src/external/sha256.cpp
    src/external/sha256.h
    src/external/sha256_blocks.h
    src/external/siril.cpp
    src/external/skyshot.cpp
    src/external/starnet.cpp
    src/external/subprocess.cpp
    src/external/subprocess.h
    src/external/tool_registry.cpp
    src/external/tool_registry.h
)
if(WIN32)
    target_sources(starbench_engine PRIVATE src/external/subprocess_windows.cpp)
else()
    target_sources(starbench_engine PRIVATE src/external/subprocess_posix.cpp)
endif()

# Scripts of the user that declare processes (src/scripts, starbench/scripts.h): their blocks,
# their processes, which run them in the user's Python through the layer of the bridges, the
# user's allowances, and the sample scripts that the program offers to copy into the folder.
target_sources(starbench_engine PRIVATE
    src/scripts/npy.cpp
    src/scripts/sample_scripts.cpp
    src/scripts/script_header.cpp
    src/scripts/script_internal.h
    src/scripts/script_library.cpp
    src/scripts/script_modules.cpp
    src/scripts/script_process.cpp
    src/scripts/toml_subset.cpp
    src/scripts/toml_subset.h
)

# World coordinates of images and the plate solver (src/astrometry) and the star catalogue
# (src/catalogue): sky tiles from a local catalogue, a cache or the online services (the Gaia
# archive, then VizieR and its mirrors), which a transport given by the program reaches; the
# command line's transport runs the system's curl program through the layer of the bridges.
target_sources(starbench_engine PRIVATE
    src/astrometry/plate_fit.cpp
    src/astrometry/plate_fit.h
    src/astrometry/plate_solver.cpp
    src/astrometry/pointing.cpp
    src/astrometry/result_metadata.cpp
    src/astrometry/triangle_match.cpp
    src/astrometry/triangle_match.h
    src/astrometry/world_coordinate_keywords.cpp
    src/astrometry/world_coordinates.cpp
    src/catalogue/csv.cpp
    src/catalogue/csv.h
    src/catalogue/curl_transport.cpp
    src/catalogue/fits_table.cpp
    src/catalogue/fits_table.h
    src/catalogue/gaia_archive.cpp
    src/catalogue/gaia_archive.h
    src/catalogue/gaia_release.h
    src/catalogue/gaia_bulk.cpp
    src/catalogue/gaia_bulk.h
    src/catalogue/healpix.cpp
    src/catalogue/healpix.h
    src/catalogue/service_chain.cpp
    src/catalogue/service_chain.h
    src/catalogue/sky_density.h
    src/catalogue/sky_survey.cpp
    src/catalogue/star_catalogue.cpp
    src/catalogue/tile_store.cpp
    src/catalogue/tile_store.h
    src/catalogue/vizier.cpp
    src/catalogue/vizier.h
)

# Annotation (src/annotation, starbench/annotation.h): the object catalogue that is downloaded on
# request, and the drawing of markers, labels, the coordinate grid, the compass, the scale bar and
# the caption, with the letters of the glyph table that make_glyph_table.py generates.
target_sources(starbench_engine PRIVATE
    include/starbench/annotation.h
    include/starbench/poster.h
    src/annotation/catalogue_sets.cpp
    src/annotation/catalogue_sets.h
    src/annotation/constellations.cpp
    src/annotation/constellations.h
    src/annotation/glyph_table.cpp
    src/annotation/glyph_table.h
    src/annotation/object_catalogue.cpp
    src/annotation/object_list.cpp
    src/annotation/raster.cpp
    src/annotation/raster.h
    src/annotation/scene.cpp
    src/annotation/scene.h
    src/annotation/sky_frames.cpp
    src/annotation/sky_frames.h
    src/annotation/text.cpp
    src/annotation/text.h
    src/annotation/text_numbers.h
)

# GLSL sources, embedded as text (see cmake/StarbenchEmbedKernels.cmake): the prelude of tile
# kernels (the tile header, the 64-bit arithmetic and the limit by tone) and the kernels of the
# processes, each next to its process. They are compiled for a device when a process first uses
# it; a build without GPU support embeds them too, but has no device to compile them for. The two
# Python files that a script process writes beside a script are embedded the same way, and so
# are the sample scripts (scripts/samples), which the program copies into the script folder.
include(StarbenchEmbedKernels)
starbench_embed_kernels(starbench_engine
    src/frames/integration.comp
    src/frames/resampling.comp
    src/gpu/float64.glsl
    src/gpu/float64_bits.glsl
    src/gpu/float64_check.comp
    src/gpu/float64_native.glsl
    src/gpu/median.comp
    src/gpu/tile_header.glsl
    src/multiscale/disc_median.comp
    src/multiscale/small_disc_median.comp
    src/process/tone_range.glsl
    src/processes/adaptive_histogram_equalisation.comp
    src/processes/equalisation_blocks.comp
    src/processes/equalisation_nodes.comp
    src/processes/equalisation_places.comp
    src/processes/equalisation_sums.comp
    src/processes/equalisation_tables.comp
    src/processes/arcsinh_stretch.comp
    src/processes/channel_scale.comp
    src/processes/channel_scale_fast.comp
    src/processes/colour_ranges.comp
    src/processes/convolution.comp
    src/processes/convolution_fast.comp
    src/processes/curves.comp
    src/processes/curves_fast.comp
    src/processes/detail_preserving_stretch.comp
    src/processes/dynamic_range_compression.comp
    src/processes/dynamic_range_compression_image.comp
    src/processes/gaussian_smoothing.comp
    src/processes/gaussian_smoothing_fast.comp
    src/processes/green_cast_removal.comp
    src/processes/masked_stretch.comp
    src/processes/masked_stretch_fast.comp
    src/processes/midtone_transfer.comp
    src/processes/saturation.comp
    src/processes/star_stretch.comp
    src/processes/unsharp_mask.comp
    src/processes/unsharp_mask_fast.comp
    src/processes/wavelet_fast.comp
    src/scripts/script_runner.py
    src/scripts/sirilpy_stand_in.py
    ../scripts/samples/finishing.py
)

find_package(Threads REQUIRED)
target_link_libraries(starbench_engine PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

# zlib (cmake/StarbenchZlib.cmake, the one the file formats use too) undoes the gzip of the files
# of Gaia DR3 for bulk download as they arrive (src/catalogue/gaia_bulk.h).
include(StarbenchZlib)
target_link_libraries(starbench_engine PRIVATE ZLIB::ZLIB)

if(STARBENCH_BUILD_TESTS)
    set_property(SOURCE src/spectra/curve_collection.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        STARBENCH_TEST_CURVES="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_BINARY_DIR}/tests/spcc-fixture")
endif()

# libpng and libjpeg-turbo (cmake/StarbenchPng.cmake, cmake/StarbenchJpeg.cmake) write the PNG and
# JPEG files of the export (src/io/image_export.cpp).
include(StarbenchPng)
include(StarbenchJpeg)
target_link_libraries(starbench_engine PRIVATE starbench_png_dependencies
    starbench_jpeg_dependencies)

target_include_directories(starbench_engine
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

starbench_target_warnings(starbench_engine)
starbench_target_exact_arithmetic(starbench_engine)

# The steps of Masked Stretch, the arithmetic of a calibration and the judging of a drizzle's
# samples for several pixels side by side (src/processes/masked_steps_vector.h,
# src/frames/calibration_vector.h, src/frames/drizzle_vector.h; the judging with two lanes
# only, which outran four in measurements), in the vector extensions
# of GCC and Clang, on x86-64 and AArch64, whose vector instructions round doubles as their scalar
# ones do: two doubles per register in the instructions that every such processor has (SSE2,
# NEON), and on x86-64 also AVX2 and (the steps) AVX-512F, each in a file of its own compiled for
# that instruction set and chosen at run time; the build's own instruction set stays as it is.
# Elsewhere the steps are scalar only. MinGW's GCC keeps the stack aligned to 16 bytes only, but
# may spill the wider registers there with aligned moves; the assembler turns them into unaligned
# ones.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang"
   AND NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"
   AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|aarch64|arm64|ARM64)$")
    target_sources(starbench_engine PRIVATE
        src/frames/calibration_lanes2.cpp
        src/frames/drizzle_lanes2.cpp
        src/processes/masked_steps_lanes2.cpp
    )
    target_compile_definitions(starbench_engine PRIVATE STARBENCH_MASKED_STEPS_LANES2=1
        STARBENCH_CALIBRATION_LANES2=1 STARBENCH_BLOT_LANES2=1)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
        target_sources(starbench_engine PRIVATE
            src/frames/calibration_avx2.cpp
            src/processes/masked_steps_avx2.cpp
            src/processes/masked_steps_avx512.cpp
        )
        set(_starbench_avx2 -mavx2)
        set(_starbench_avx512 -mavx512f)
        if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            list(APPEND _starbench_avx2 -Wa,-muse-unaligned-vector-move)
            list(APPEND _starbench_avx512 -Wa,-muse-unaligned-vector-move)
        endif()
        set_source_files_properties(src/frames/calibration_avx2.cpp
            src/processes/masked_steps_avx2.cpp PROPERTIES COMPILE_OPTIONS "${_starbench_avx2}")
        set_source_files_properties(src/processes/masked_steps_avx512.cpp PROPERTIES
            COMPILE_OPTIONS "${_starbench_avx512}")
        target_compile_definitions(starbench_engine PRIVATE STARBENCH_MASKED_STEPS_AVX2=1
            STARBENCH_MASKED_STEPS_AVX512=1 STARBENCH_CALIBRATION_AVX2=1)
    endif()
endif()

# Only the SHA-256 compression file may use the optional instructions. The run-time check
# stays in sha256.cpp. MSVC exposes the intrinsics without an /arch change. A compiler that does
# not take the options and the intrinsics gets the portable code alone, and so does a universal
# build for Apple (CMAKE_OSX_ARCHITECTURES with two entries), whose single compilation of each
# file cannot carry one processor's options.
set(_starbench_sha_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
    set(_starbench_sha_arch "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
elseif(APPLE AND CMAKE_OSX_ARCHITECTURES)
    set(_starbench_sha_arch "${CMAKE_OSX_ARCHITECTURES}")
endif()
string(TOLOWER "${_starbench_sha_arch}" _starbench_sha_arch)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|MSVC" AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    if(_starbench_sha_arch MATCHES "^(x86_64|amd64|x64)$")
        set(_starbench_sha_kind X86)
        set(_starbench_sha_file src/external/sha256_x86.cpp)
        set(_starbench_sha_options -msha -mssse3 -msse4.1)
        set(_starbench_sha_probe [=[
#include <immintrin.h>
int main() {
    __m128i a = _mm_setzero_si128();
    a = _mm_sha256rnds2_epu32(a, _mm_sha256msg1_epu32(a, a), _mm_sha256msg2_epu32(a, a));
    a = _mm_alignr_epi8(_mm_shuffle_epi8(a, a), a, 4);
    return _mm_cvtsi128_si32(a);
}
]=])
    elseif(_starbench_sha_arch MATCHES "^(aarch64|arm64)$" AND
           (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE OR WIN32))
        set(_starbench_sha_kind ARM)
        set(_starbench_sha_file src/external/sha256_arm.cpp)
        set(_starbench_sha_options -march=armv8-a+crypto)
        set(_starbench_sha_probe [=[
#if defined(_MSC_VER) && !defined(__clang__)
#include <arm64_neon.h>
#else
#include <arm_neon.h>
#endif
int main() {
    uint32x4_t a = vdupq_n_u32(0);
    a = vsha256hq_u32(a, a, a);
    a = vsha256h2q_u32(a, a, a);
    a = vsha256su1q_u32(vsha256su0q_u32(a, a), a, a);
    return static_cast<int>(vgetq_lane_u32(a, 0));
}
]=])
    endif()
    if(_starbench_sha_file)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
            set(_starbench_sha_options "")
        elseif(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            list(TRANSFORM _starbench_sha_options PREPEND "/clang:")
        endif()
        include(CheckCXXSourceCompiles)
        list(JOIN _starbench_sha_options " " CMAKE_REQUIRED_FLAGS)
        set(_starbench_sha_target_type "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        check_cxx_source_compiles("${_starbench_sha_probe}"
            STARBENCH_SHA256_${_starbench_sha_kind}_COMPILES)
        set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_starbench_sha_target_type}")
        unset(CMAKE_REQUIRED_FLAGS)
        if(STARBENCH_SHA256_${_starbench_sha_kind}_COMPILES)
            target_sources(starbench_engine PRIVATE "${_starbench_sha_file}")
            set_property(SOURCE src/external/sha256.cpp APPEND PROPERTY COMPILE_DEFINITIONS
                STARBENCH_SHA256_${_starbench_sha_kind}=1)
            # For tests/sha256_test.cpp, which requires the hardware path where the build has it.
            set_property(GLOBAL PROPERTY STARBENCH_SHA256_HARDWARE ${_starbench_sha_kind})
            if(_starbench_sha_options)
                set_source_files_properties("${_starbench_sha_file}" PROPERTIES
                    COMPILE_OPTIONS "${_starbench_sha_options}")
            endif()
        else()
            message(STATUS "The compiler does not take the SHA-256 instructions; SHA-256 uses "
                "the portable code alone")
        endif()
    endif()
endif()

# Optional file formats. For each format <Format> (Xisf, Tiff, Raw) whose option
# STARBENCH_WITH_<FORMAT> is ON:
# - cmake/Starbench<Format>.cmake is included here. It must provide a target named
#   starbench_<format>_dependencies (normally an INTERFACE library) that carries the include
#   directories and libraries the format needs.
# - src/io/<format>_format.cpp is compiled into the engine. It defines the functions declared in
#   src/io/<format>_format.h.
# When the option is OFF, nothing of the format is compiled and the engine reports that it was built
# without support for it.
foreach(_format IN ITEMS Xisf Tiff Raw)
    string(TOUPPER "${_format}" _upper)
    string(TOLOWER "${_format}" _lower)
    if(STARBENCH_WITH_${_upper})
        set(_module "${PROJECT_SOURCE_DIR}/cmake/Starbench${_format}.cmake")
        if(NOT EXISTS "${_module}")
            message(FATAL_ERROR "STARBENCH_WITH_${_upper} is ON, but ${_module} does not exist.")
        endif()
        include("${_module}")
        if(NOT TARGET starbench_${_lower}_dependencies)
            message(FATAL_ERROR
                "${_module} must define the target starbench_${_lower}_dependencies.")
        endif()
        target_sources(starbench_engine PRIVATE src/io/${_lower}_format.cpp)
        if(_format STREQUAL "Xisf")
            # The header and data blocks of XISF units, which the reader and the project file
            # share.
            target_sources(starbench_engine PRIVATE src/io/xisf_header.cpp src/io/xisf_header.h)
        endif()
        target_link_libraries(starbench_engine PRIVATE starbench_${_lower}_dependencies)
        target_compile_definitions(starbench_engine PRIVATE STARBENCH_WITH_${_upper}=1)
    else()
        target_compile_definitions(starbench_engine PRIVATE STARBENCH_WITH_${_upper}=0)
    endif()
endforeach()

# GPU support. With STARBENCH_WITH_VULKAN ON, the Vulkan backend (src/gpu/vulkan) is compiled with
# its dependencies from cmake/StarbenchVulkan.cmake; otherwise src/gpu/gpu_unavailable.cpp provides
# the same interface without devices. No Vulkan header is visible outside src/gpu/vulkan.
if(STARBENCH_WITH_VULKAN)
    include(StarbenchVulkan)
    target_sources(starbench_engine PRIVATE
        src/gpu/vulkan/glsl_compiler.cpp
        src/gpu/vulkan/glsl_compiler.h
        src/gpu/vulkan/spirv_float_controls.cpp
        src/gpu/vulkan/spirv_float_controls.h
        src/gpu/vulkan/spirv_interface.cpp
        src/gpu/vulkan/spirv_interface.h
        src/gpu/vulkan/vulkan_context.cpp
        src/gpu/vulkan/vulkan_context.h
        src/gpu/vulkan/vulkan_device.cpp
    )
    target_link_libraries(starbench_engine PRIVATE starbench_vulkan_dependencies)
else()
    target_sources(starbench_engine PRIVATE src/gpu/gpu_unavailable.cpp)
endif()
