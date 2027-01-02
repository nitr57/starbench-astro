# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Catch2 3 QUIET)
if(NOT Catch2_FOUND)
    include(FetchContent)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.16.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(Catch2)
    # The commit the tag v3.16.1 pointed to when it was chosen.
    starbench_verify_fetched_commit(Catch2 "${catch2_SOURCE_DIR}"
        "08092139210881f01a34e60c5f2fd6afa0ea4024")
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")

    # Treat Catch2's headers as system headers, so that our warning flags (and warnings as errors)
    # apply to our code only.
    get_target_property(_catch2_include_dirs Catch2 INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(Catch2 PROPERTIES
        INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_catch2_include_dirs}")
endif()
include(Catch)

# Files written by tests go here, never into the source tree.
set(STARBENCH_TEST_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/output")

# Unit tests of the engine.
add_executable(starbench_tests
    add_narrowband_test.cpp
    annotation_figures_test.cpp
    annotation_sets_test.cpp
    annotation_styles_test.cpp
    annotation_test.cpp
    blind_solver_test.cpp
    calibration_arithmetic_test.cpp
    calibration_budget_test.cpp
    calibration_cosmetic_test.cpp
    calibration_options_test.cpp
    calibration_test.cpp
    camera_suggestions_test.cpp
    catalogue_download_test.cpp
    catalogue_services_test.cpp
    catalogue_test_support.cpp
    catalogue_test_support.h
    cfa_pattern_results_test.cpp
    channel_alignment_test.cpp
    channel_colours_test.cpp
    channel_spaces_test.cpp
    channels_test.cpp
    clamped_light_test.cpp
    colour_ranges_test.cpp
    constant_area_noise_test.cpp
    continuum_subtraction_test.cpp
    convolution_test.cpp
    cosmetic_correction_test.cpp
    cosmetic_star_width_test.cpp
    credits_test.cpp
    dark_bit_depth_test.cpp
    dark_optimisation_test.cpp
    data_numbers_test.cpp
    debayer_test.cpp
    defect_statistics_test.cpp
    defect_test.cpp
    display_test.cpp
    document_adjustment_input_test.cpp
    document_all_layers_test.cpp
    document_blend_test.cpp
    document_clip_test.cpp
    document_clone_test.cpp
    document_gradient_test.cpp
    document_group_test.cpp
    document_history_test.cpp
    document_image_layer_test.cpp
    document_mask_switch_test.cpp
    document_merge_test.cpp
    document_paint_test.cpp
    document_storage_test.cpp
    document_render_test.cpp
    document_render_visibility_test.cpp
    document_render_metadata_test.cpp
    document_selection_test.cpp
    document_several_layers_test.cpp
    document_similarity_test.cpp
    document_test.cpp
    document_test_support.cpp
    document_test_support.h
    document_transform_test.cpp
    document_visibility_test.cpp
    document_whole_image_test.cpp
    docs/declaration_blocks.cpp
    docs/declaration_blocks.h
    documentation_blocks_test.cpp
    drizzle_support.cpp
    drizzle_support.h
    drizzle_test.cpp
    dual_band_kept_curves_test.cpp
    dual_band_test.cpp
    duo_narrowband_calibration_test.cpp
    external_bridge_test.cpp
    external_licence_test.cpp
    external_subprocess_test.cpp
    external_test_support.cpp
    external_test_support.h
    field_match_test.cpp
    field_anchor_test.cpp
    field_placement_test.cpp
    fits_table_test.cpp
    fits_test.cpp
    flux_calibration_test.cpp
    frame_combination_test.cpp
    frame_commands_test.cpp
    frame_strips_test.cpp
    frame_test_support.cpp
    frame_test_support.h
    gaia_bulk_test.cpp
    export_reading.cpp
    export_reading.h
    image_export_test.cpp
    illumination_stack_test.cpp
    illumination_test.cpp
    image_header_test.cpp
    image_io_test.cpp
    saved_sample_range_test.cpp
    image_preview_test.cpp
    image_test.cpp
    integration_large_scale_test.cpp
    integration_test.cpp
    join_seam_test.cpp
    line_profile_test.cpp
    local_normalisation_test.cpp
    mask_image_test.cpp
    master_row_order_test.cpp
    median_transform_test.cpp
    median_wavelet_test.cpp
    memory_allocator_test.cpp
    morphology_test.cpp
    mosaic_test_support.cpp
    mosaic_test_support.h
    multiscale_building_blocks_test.cpp
    multiscale_reference.cpp
    multiscale_reference.h
    noise_estimate_test.cpp
    notices_test.cpp
    parallel_test.cpp
    parameter_of_image_test.cpp
    parameter_set_test.cpp
    plate_solver_test.cpp
    plate_test_support.cpp
    plate_test_support.h
    pointwise_test.cpp
    preprocessing_frames_test.cpp
    preprocessing_masters_test.cpp
    preprocessing_settings_test.cpp
    preprocessing_test_frames.h
    process_test.cpp
    psf_signal_test.cpp
    reduced_preview_test.cpp
    reference_gradient_removal_test.cpp
    removed_part_test.cpp
    registration_test.cpp
    result_metadata_test.cpp
    row_reader_test.cpp
    script_test.cpp
    selection_shape_test.cpp
    series_defects_test.cpp
    sha256_test.cpp
    sky_mosaic_test.cpp
    sky_survey_test.cpp
    source_rows_test.cpp
    spectral_calibration_test.cpp
    spectral_curve_collection_test.cpp
    spectral_curves_test.cpp
    star_colour_test.cpp
    star_field_support.cpp
    star_field_test.cpp
    star_field_support.h
    star_alignment_test.cpp
    star_catalogue_test.cpp
    star_measurement_test.cpp
    star_psf_support.cpp
    star_psf_support.h
    starlet_test.cpp
    statistics_options_test.cpp
    statistics_test.cpp
    superbias_test.cpp
    survey_test_support.cpp
    survey_test_support.h
    test_random.h
    test_support.cpp
    test_support.h
    tile_plan_test.cpp
    version_test.cpp
    worker_pool_test.cpp
    world_coordinates_test.cpp
)
# Tests of single processes: one file each, named after the process.
target_sources(starbench_tests PRIVATE
    adaptive_histogram_equalisation_test.cpp
    arcsinh_stretch_test.cpp
    auto_stretch_test.cpp
    balanced_stretch_test.cpp
    brightness_selection_test.cpp
    broadband_star_colour_test.cpp
    camera_description_test.cpp
    colour_balance_test.cpp
    colour_profile_support.cpp
    colour_profile_support.h
    colour_profile_test.cpp
    common_area_test.cpp
    convert_to_srgb_test.cpp
    crop_test.cpp
    geometry_test.cpp
    curves_test.cpp
    dark_structure_enhancement_test.cpp
    detail_preserving_stretch_test.cpp
    dynamic_range_compression_test.cpp
    faint_stars_test.cpp
    fourier_test.cpp
    gaussian_blur_test.cpp
    generalised_hyperbolic_stretch_test.cpp
    gradient_removal_flexible_test.cpp
    gradient_removal_test.cpp
    green_cast_removal_test.cpp
    halo_removal_test.cpp
    invert_test.cpp
    line_pattern_removal_test.cpp
    linear_fit_test.cpp
    lrgb_combination_test.cpp
    masked_stretch_test.cpp
    midtone_stretch_test.cpp
    multiscale_detail_test.cpp
    neutral_background_test.cpp
    pixel_math_images_test.cpp
    pixel_math_test.cpp
    saturation_test.cpp
    spectrophotometric_colour_calibration_test.cpp
    star_selection_test.cpp
    star_stretch_test.cpp
    statistical_stretch_test.cpp
    unsharp_mask_test.cpp
    wavelet_noise_reduction_test.cpp
    wavelet_sharpening_test.cpp
)
target_link_libraries(starbench_tests PRIVATE starbench::engine Catch2::Catch2WithMain)
# zlib makes the gzip of the made-up files of Gaia DR3 (catalogue_test_support.h).
target_link_libraries(starbench_tests PRIVATE ZLIB::ZLIB)
# libpng and libjpeg read the exported files back (image_export_test.cpp).
target_link_libraries(starbench_tests PRIVATE starbench_png_dependencies
    starbench_jpeg_dependencies)
# The engine's internal headers, for tests of internal interfaces.
target_include_directories(starbench_tests PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
# The processor's SHA-256 instructions the engine was built for (engine/CMakeLists.txt): the test
# requires that path wherever the processor has them.
get_property(_starbench_sha256_hardware GLOBAL PROPERTY STARBENCH_SHA256_HARDWARE)
if(_starbench_sha256_hardware)
    set_property(SOURCE sha256_test.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        STARBENCH_SHA256_BUILT_${_starbench_sha256_hardware}=1)
endif()

# Paths built into the tests start with STARBENCH_TEST_PATH_PREFIX, the drive under which an
# emulator sees the Linux files (Z: for Wine, see cmake/toolchains/mingw-w64.cmake); it is empty
# in a native build.
set(_starbench_notices_file "${PROJECT_BINARY_DIR}/notices/THIRD-PARTY-NOTICES.txt")
target_compile_definitions(starbench_tests PRIVATE
    STARBENCH_EXPECTED_VERSION="${PROJECT_VERSION}"
    # The notices the build writes as a package writes them (cmake/StarbenchNotices.cmake,
    # included after this directory), and the repository's licence and authors.
    STARBENCH_NOTICES_FILE="${STARBENCH_TEST_PATH_PREFIX}${_starbench_notices_file}"
    STARBENCH_SOURCE_LICENSE="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}/LICENSE"
    STARBENCH_SOURCE_AUTHORS="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}/AUTHORS"
    # The sources, which image_header_test.cpp reads for the keywords they read by name.
    STARBENCH_SOURCE_ROOT="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}"
    # Answers in the online services' formats with made-up values (catalogue_services_test.cpp).
    STARBENCH_TEST_DATA_DIR="${STARBENCH_TEST_PATH_PREFIX}${CMAKE_CURRENT_SOURCE_DIR}/data"
    STARBENCH_TEST_OUTPUT_DIR="${STARBENCH_TEST_PATH_PREFIX}${STARBENCH_TEST_OUTPUT_DIR}")
starbench_target_warnings(starbench_tests)
starbench_target_exact_arithmetic(starbench_tests)

# Tests of optional file formats: tests/<format>_test.cpp, compiled into starbench_tests when
# STARBENCH_WITH_<FORMAT> is ON. They may use the format's dependencies directly.
foreach(_format IN ITEMS xisf tiff raw)
    string(TOUPPER "${_format}" _upper)
    if(STARBENCH_WITH_${_upper})
        target_sources(starbench_tests PRIVATE ${_format}_test.cpp)
        if(_format STREQUAL "xisf")
            # Project files are XISF files.
            target_sources(starbench_tests PRIVATE project_file_test.cpp)
            target_compile_definitions(starbench_tests PRIVATE STARBENCH_TEST_XISF=1)
        endif()
        target_link_libraries(starbench_tests PRIVATE starbench_${_format}_dependencies)
    endif()
endforeach()

# Tests of the GPU interface, of tiled kernels and of the GPU implementations of processes. They are
# built with and without GPU support; without a usable device the ones that need a device are
# skipped (see test_support.h for the environment variables that turn this into a failure).
target_sources(starbench_tests PRIVATE
    adaptive_histogram_equalisation_gpu_test.cpp
    arcsinh_stretch_gpu_test.cpp
    document_gpu_test.cpp
    dynamic_range_compression_gpu_test.cpp
    exact_gpu_processes_test.cpp
    fast_gpu_processes_test.cpp
    float64_gpu_test.cpp
    frame_combination_gpu_test.cpp
    gpu_test.cpp
    integration_gpu_test.cpp
    masked_stretch_fast_test.cpp
    median_gpu_test.cpp
    midtone_transfer_gpu_test.cpp
    preprocessing_journal_test.cpp
    preprocessing_run_test.cpp
    resampling_gpu_test.cpp
    tiled_kernel_test.cpp
)
# The generated headers of the embedded kernels (kernels/kernel_list.h).
target_include_directories(starbench_tests PRIVATE "${PROJECT_BINARY_DIR}/engine/generated")
if(STARBENCH_WITH_VULKAN)
    target_compile_definitions(starbench_tests PRIVATE STARBENCH_TEST_GPU_SUPPORT=1)
    # The float controls of the exact kernels on SPIR-V (engine/src/gpu/vulkan), checked with
    # spirv-val of the SPIR-V tools where it is installed.
    find_program(STARBENCH_SPIRV_VAL spirv-val)
    if(NOT STARBENCH_SPIRV_VAL)
        set(STARBENCH_SPIRV_VAL "")
    endif()
    target_sources(starbench_tests PRIVATE spirv_float_controls_test.cpp)
    target_compile_definitions(starbench_tests PRIVATE
        STARBENCH_SPIRV_VAL="${STARBENCH_SPIRV_VAL}")
else()
    target_compile_definitions(starbench_tests PRIVATE STARBENCH_TEST_GPU_SUPPORT=0)
endif()

# The fake external tool (fake_external_tool.cpp), which the tests of the bridges run instead of
# the real programs.
add_executable(fake_external_tool fake_external_tool.cpp)
set(_fake_prefix "${CMAKE_CURRENT_BINARY_DIR}/tools/$<CONFIG>")
set_target_properties(fake_external_tool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${_fake_prefix}/bin")
foreach(_name IN ITEMS starnet2 deepsnr)
    file(GENERATE OUTPUT "${_fake_prefix}/share/licenses/${_name}/LICENSE.txt"
        CONTENT "INVENTED TEST AGREEMENT for ${_name}.\n")
endforeach()
target_link_libraries(fake_external_tool PRIVATE starbench::engine)
starbench_target_warnings(fake_external_tool)
starbench_target_exact_arithmetic(fake_external_tool)
# Its entry point is wmain, which MinGW uses only with -municode (MSVC finds it by itself).
if(MINGW)
    target_link_options(fake_external_tool PRIVATE -municode)
endif()
add_dependencies(starbench_tests fake_external_tool)
target_compile_definitions(starbench_tests PRIVATE
    STARBENCH_FAKE_TOOL_PATH="${STARBENCH_TEST_PATH_PREFIX}$<TARGET_FILE:fake_external_tool>")

# The fake curl program (fake_curl.cpp), which the tests of the command-line transport of the
# star catalogue run instead of curl.
add_executable(fake_curl fake_curl.cpp catalogue_test_support.cpp catalogue_test_support.h
    survey_test_support.cpp survey_test_support.h)
target_link_libraries(fake_curl PRIVATE starbench::engine ZLIB::ZLIB)
target_include_directories(fake_curl PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
starbench_target_warnings(fake_curl)
starbench_target_exact_arithmetic(fake_curl)
add_dependencies(starbench_tests fake_curl)
target_compile_definitions(starbench_tests PRIVATE
    STARBENCH_FAKE_CURL_PATH="${STARBENCH_TEST_PATH_PREFIX}$<TARGET_FILE:fake_curl>")

# The Python in which script_test.cpp runs scripts: the one of the Python interface, which its
# tests need numpy in as well.
if(STARBENCH_WITH_PYTHON)
    target_compile_definitions(starbench_tests PRIVATE
        STARBENCH_TEST_PYTHON="${STARBENCH_TEST_PATH_PREFIX}${STARBENCH_TEST_PYTHON}")
endif()

# The memory of calibration, counted by a global operator new of its own, in a program of its own;
# on Linux, whose C library tells the size of each block (malloc_usable_size).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(frame_memory_tests frame_memory_test.cpp frame_test_support.cpp
        multiscale_reference.cpp star_field_support.cpp)
    target_link_libraries(frame_memory_tests PRIVATE starbench::engine Catch2::Catch2WithMain)
    target_include_directories(frame_memory_tests PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
    target_compile_definitions(frame_memory_tests PRIVATE
        STARBENCH_TEST_OUTPUT_DIR="${STARBENCH_TEST_PATH_PREFIX}${STARBENCH_TEST_OUTPUT_DIR}")
    starbench_target_warnings(frame_memory_tests)
    starbench_target_exact_arithmetic(frame_memory_tests)
    catch_discover_tests(frame_memory_tests)
endif()

# No test finds a real external tool by itself (see external_test_support.h).
include(spcc_fixture.cmake)
catch_discover_tests(starbench_tests
    PROPERTIES ENVIRONMENT "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0"
        ENVIRONMENT_MODIFICATION "STARBENCH_SYNTHETIC_CURVES=set:1")

# Tests of the command-line program.
string(REPLACE "." "\\." _version_regex "${PROJECT_VERSION}")
add_test(NAME cli.version COMMAND starbench-cli --version)
set_tests_properties(cli.version PROPERTIES
    PASS_REGULAR_EXPRESSION "^starbench-cli ${_version_regex}[\r\n]*$")

add_test(NAME cli.unknown_argument
    COMMAND "${CMAKE_COMMAND}"
        "-DCLI=$<TARGET_FILE:starbench-cli>"
        "-DEMULATOR=${STARBENCH_TEST_EMULATOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/expect_usage_error.cmake")

add_executable(make_cli_test_image make_cli_test_image.cpp colour_profile_support.cpp
    colour_profile_support.h survey_test_support.cpp
    survey_test_support.h)
target_link_libraries(make_cli_test_image PRIVATE starbench::engine)
target_include_directories(make_cli_test_image PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
starbench_target_warnings(make_cli_test_image)
starbench_target_exact_arithmetic(make_cli_test_image)

# Measurements of the history and the processes on large images (engine_benchmark.cpp); not a
# test, since it needs image files that are not part of the repository.
add_executable(engine_benchmark engine_benchmark.cpp)
target_link_libraries(engine_benchmark PRIVATE starbench::engine)
target_include_directories(engine_benchmark PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
starbench_target_warnings(engine_benchmark)
starbench_target_exact_arithmetic(engine_benchmark)
# Its integration cases (engine_benchmark_integration.cpp) write compressed XISF frames with
# libXISF where the build has it.
target_sources(engine_benchmark PRIVATE engine_benchmark_integration.cpp engine_benchmark_save.cpp)
if(STARBENCH_WITH_XISF)
    target_link_libraries(engine_benchmark PRIVATE starbench_xisf_dependencies)
    target_compile_definitions(engine_benchmark PRIVATE STARBENCH_BENCHMARK_XISF=1)
else()
    target_compile_definitions(engine_benchmark PRIVATE STARBENCH_BENCHMARK_XISF=0)
endif()

set(_cli_dir "${STARBENCH_TEST_OUTPUT_DIR}/cli")
file(MAKE_DIRECTORY "${_cli_dir}")

add_test(NAME cli.prepare_input COMMAND make_cli_test_image "${_cli_dir}/input.fits")
set_tests_properties(cli.prepare_input PROPERTIES FIXTURES_SETUP cli_input)

# starbench_cli_test(<name> EXIT_CODE <code> ARGS <argument>... [OPTIONS <-Dname=value>...])
function(starbench_cli_test name)
    cmake_parse_arguments(PARSE_ARGV 1 _test "" "EXIT_CODE" "ARGS;OPTIONS")
    list(JOIN _test_ARGS "|" _args)
    add_test(NAME cli.${name}
        COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:starbench-cli>"
            "-DEMULATOR=${STARBENCH_TEST_EMULATOR}"
            "-DARGS=${_args}"
            "-DEXIT_CODE=${_test_EXIT_CODE}"
            ${_test_OPTIONS}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/run_cli.cmake")
    # No test finds a real external tool by itself.
    set_tests_properties(cli.${name} PROPERTIES
        ENVIRONMENT "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0"
        ENVIRONMENT_MODIFICATION "STARBENCH_SYNTHETIC_CURVES=set:1")
endfunction()

# Real basic installation, with neither the synthetic responses nor a user download.
set(_spcc_home "${STARBENCH_TEST_PATH_PREFIX}${CMAKE_CURRENT_BINARY_DIR}/spcc-basic")
add_test(NAME cli.spcc_basic COMMAND starbench-cli curves)
set_tests_properties(cli.spcc_basic PROPERTIES
    ENVIRONMENT "XDG_DATA_HOME=${_spcc_home};HOME=${_spcc_home};APPDATA=${_spcc_home}"
    ENVIRONMENT_MODIFICATION "STARBENCH_SYNTHETIC_CURVES=unset:"
    PASS_REGULAR_EXPRESSION "spcc.sony_imx477.green.*starbench.sony_imx571_mono"
    FAIL_REGULAR_EXPRESSION "spcc.canon|spcc.nikon|spcc.sony_imx571|spcc.star_")
unset(_spcc_home)

starbench_cli_test(spcc_without_permission EXIT_CODE 2
    ARGS curves --download-spcc
    OPTIONS "-DSTDERR_MATCHES=--allow-download" -DSTDOUT_EMPTY=ON)

# After the keywords: when the file says it was written, the DATE the FITS writer set, in UTC.
string(CONCAT _info_output
    "^format: +FITS.*width: +7.*height: +5.*channels: +3.*samples: +u16.*keywords: +4[\r\n]+"
    "written: +2[0-9][0-9][0-9]-[01][0-9]-[0-3][0-9]T[0-2][0-9]:[0-5][0-9]:[0-6][0-9][\r\n]")
starbench_cli_test(info EXIT_CODE 0
    ARGS info "${_cli_dir}/input.fits"
    OPTIONS "-DSTDOUT_MATCHES=${_info_output}")
set_tests_properties(cli.info PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(convert EXIT_CODE 0
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/converted.fit" --samples u8
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.convert PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_converted)

starbench_cli_test(info_converted EXIT_CODE 0
    ARGS info "${_cli_dir}/converted.fit"
    OPTIONS "-DSTDOUT_MATCHES=channels: +3.*samples: +u8.*keywords: +4")
set_tests_properties(cli.info_converted PROPERTIES FIXTURES_REQUIRED cli_converted)

starbench_cli_test(convert_default_float EXIT_CODE 0
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/converted_float.fits")
set_tests_properties(cli.convert_default_float PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_converted_float)

starbench_cli_test(info_converted_float EXIT_CODE 0
    ARGS info "${_cli_dir}/converted_float.fits"
    OPTIONS "-DSTDOUT_MATCHES=samples: +f32")
set_tests_properties(cli.info_converted_float PROPERTIES FIXTURES_REQUIRED cli_converted_float)

# XISF units of several images take --image (an index from 0 or an id); a Starbench project
# reads as its composite.
if(STARBENCH_WITH_XISF)
    add_test(NAME cli.prepare_images
        COMMAND make_cli_test_image "${_cli_dir}/two_images.xisf" --images)
    set_tests_properties(cli.prepare_images PROPERTIES FIXTURES_SETUP cli_images)
    string(CONCAT _images_output
        "^images: +2[\r\n]+ +0: 'pattern', 7 x 5 x 3, f32[\r\n]+ +1: 'dark', 4 x 3 x 1, u16"
        "[\r\n]+image: +0 'pattern'.*width: +7")
    starbench_cli_test(info_images EXIT_CODE 0
        ARGS info "${_cli_dir}/two_images.xisf"
        OPTIONS "-DSTDOUT_MATCHES=${_images_output}")
    starbench_cli_test(info_second_image EXIT_CODE 0
        ARGS info "${_cli_dir}/two_images.xisf" --image dark
        OPTIONS "-DSTDOUT_MATCHES=image: +1 'dark'.*width: +4.*height: +3.*samples: +u16")
    string(CONCAT _no_such_image
        "--image names no image of .*: '2'; it holds 2 images: 0 \\(pattern\\), "
        "1 \\(dark\\)")
    starbench_cli_test(info_no_such_image EXIT_CODE 2
        ARGS info "${_cli_dir}/two_images.xisf" --image 2
        OPTIONS "-DSTDERR_MATCHES=${_no_such_image}")
    starbench_cli_test(stats_second_image EXIT_CODE 0
        ARGS stats "${_cli_dir}/two_images.xisf" --image 1
        OPTIONS "-DSTDOUT_MATCHES=0\\.015259")
    starbench_cli_test(convert_second_image EXIT_CODE 0
        ARGS convert "${_cli_dir}/two_images.xisf" "${_cli_dir}/dark.fits" --image dark
        OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/dark.fits")
    set_tests_properties(cli.convert_second_image PROPERTIES FIXTURES_SETUP cli_dark)
    starbench_cli_test(info_dark EXIT_CODE 0
        ARGS info "${_cli_dir}/dark.fits"
        OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +4.*height: +3.*channels: +1")
    set_tests_properties(cli.info_dark PROPERTIES FIXTURES_REQUIRED cli_dark)
    set_tests_properties(cli.info_images cli.info_second_image cli.info_no_such_image
        cli.stats_second_image cli.convert_second_image PROPERTIES FIXTURES_REQUIRED cli_images)

    add_test(NAME cli.prepare_project
        COMMAND make_cli_test_image "${_cli_dir}/project.xisf" --project)
    set_tests_properties(cli.prepare_project PROPERTIES FIXTURES_SETUP cli_project)
    # 'written' is the XISF:CreationTime of the project file.
    string(CONCAT _info_project_output
        "^project: +Starbench project \\(XISF with layers\\).*"
        "written: +2[0-9][0-9][0-9]-[01][0-9]-[0-3][0-9]T[0-2][0-9]:[0-5][0-9]:[0-6][0-9]")
    starbench_cli_test(info_project EXIT_CODE 0
        ARGS info "${_cli_dir}/project.xisf"
        OPTIONS "-DSTDOUT_MATCHES=${_info_project_output}")
    set_tests_properties(cli.info_project PROPERTIES FIXTURES_REQUIRED cli_project)

    # The display function stays with a result that is still linear and goes with one that
    # counts as stretched with its settings (keeps_linearity_with): Convolution as computed and
    # Absolute.
    add_test(NAME cli.prepare_display
        COMMAND make_cli_test_image "${_cli_dir}/display.xisf" --display)
    set_tests_properties(cli.prepare_display PROPERTIES FIXTURES_SETUP cli_display)
    foreach(_result IN ITEMS as_computed absolute)
        set(_output "${_cli_dir}/convolution_${_result}.xisf")
        starbench_cli_test(apply_convolution_${_result} EXIT_CODE 0
            ARGS apply convolution "${_cli_dir}/display.xisf" "${_output}" --kernel matrix
                --matrix "1 0 -1" --result ${_result}
            OPTIONS "-DREMOVE_FIRST=${_output}")
        set_tests_properties(cli.apply_convolution_${_result} PROPERTIES
            FIXTURES_REQUIRED cli_display FIXTURES_SETUP cli_convolution_${_result})
    endforeach()
    starbench_cli_test(info_convolution_as_computed EXIT_CODE 0
        ARGS info "${_cli_dir}/convolution_as_computed.xisf"
        OPTIONS "-DSTDOUT_MATCHES=display: ")
    starbench_cli_test(info_convolution_absolute EXIT_CODE 0
        ARGS info "${_cli_dir}/convolution_absolute.xisf"
        OPTIONS "-DSTDOUT_LACKS=display:")
    set_tests_properties(cli.info_convolution_as_computed PROPERTIES
        FIXTURES_REQUIRED cli_convolution_as_computed)
    set_tests_properties(cli.info_convolution_absolute PROPERTIES
        FIXTURES_REQUIRED cli_convolution_absolute)
    unset(_output)
endif()

starbench_cli_test(info_help EXIT_CODE 0
    ARGS info --help
    OPTIONS "-DSTDOUT_MATCHES=Usage: starbench-cli info <file>")

starbench_cli_test(info_missing_file EXIT_CODE 1
    ARGS info "${_cli_dir}/missing.fits"
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: .*missing\\.fits: the file does not exist"
            -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)

starbench_cli_test(info_not_an_image EXIT_CODE 1
    ARGS info "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
    OPTIONS "-DSTDERR_MATCHES=CMakeLists\\.txt: unknown file format" -DSTDERR_ONE_LINE=ON)

starbench_cli_test(info_without_file EXIT_CODE 2
    ARGS info
    OPTIONS "-DSTDERR_MATCHES=info expects 1 argument, got 0" -DSTDOUT_EMPTY=ON)

# The fixture has the values (x + y + c) / 14 stored as 16-bit integers: in the red channel the
# median is the 18th of 35 values, 5/14 rounded to 23405/65535.
string(CONCAT _stats_output
    "^channel +finite +non-finite +minimum +maximum +mean +std\\. dev\\. +median +MAD[\r\n]+"
    "red +35 +0 +0 +0\\.71429 +0\\.357142 +0\\.174966 +0\\.357137 +0\\.142855[\r\n]+"
    "green +35 +0 +0\\.0714275 [^\r\n]+[\r\n]+"
    "blue +35 +0 +0\\.142855 [^\r\n]+[\r\n]+$")
starbench_cli_test(stats EXIT_CODE 0
    ARGS stats "${_cli_dir}/input.fits"
    OPTIONS "-DSTDOUT_MATCHES=${_stats_output}")
set_tests_properties(cli.stats PROPERTIES FIXTURES_REQUIRED cli_input)

# In the rectangle from (1, 1) of 5 x 3 pixels the red channel holds (x + y) / 14 for x 1..5 and
# y 1..3: from 2/14 to 8/14, the first minimum at (1, 1), the first maximum at (5, 3), each once.
# Blue, two fourteenths higher, has 10/14 = 0.714 at (5, 3), which the range up to 0.7 leaves
# out; its maximum 9/14 is at (5, 2) and (4, 3).
string(CONCAT _stats_options_output
    "^channel +finite +non-finite +out of range +minimum +maximum +mean +std\\. dev\\. +median "
    "+MAD +variance +avg\\. dev\\. +biweight midvar\\. +noise +minimum at +maximum at "
    "+count at min\\. +count at max\\.[\r\n]+"
    "red +15 +0 +0 +0\\.142855 +0\\.571435 +0\\.35714 +[^\r\n]* +1,1 +5,3 +1 +1[\r\n]+"
    "green +15 +0 +0 [^\r\n]+[\r\n]+"
    "blue +15 +0 +1 +0\\.28571 +0\\.642863 [^\r\n]* +1,1 +5,2 +1 +2[\r\n]+"
    "luminance +15 +0 +0 [^\r\n]+[\r\n]+$")
starbench_cli_test(stats_with_options EXIT_CODE 0
    ARGS stats "${_cli_dir}/input.fits" --with all --range 0,0.7 --region 1,1,5,3 --luminance
    OPTIONS "-DSTDOUT_MATCHES=${_stats_options_output}")
set_tests_properties(cli.stats_with_options PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(stats_with_unknown EXIT_CODE 2
    ARGS stats "${_cli_dir}/input.fits" --with median,snr
    OPTIONS "-DSTDERR_MATCHES=--with takes a list of variance.*got 'median'" -DSTDOUT_EMPTY=ON)

starbench_cli_test(stats_range_reversed EXIT_CODE 2
    ARGS stats "${_cli_dir}/input.fits" --range 1,0
    OPTIONS "-DSTDERR_MATCHES=--range takes two numbers low,high" -DSTDOUT_EMPTY=ON)

starbench_cli_test(stats_region_outside EXIT_CODE 2
    ARGS stats "${_cli_dir}/input.fits" --region 3,0,5,5
    OPTIONS "-DSTDERR_MATCHES=--region must lie within the image of 7 x 5 pixels"
            -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.stats_region_outside PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(stats_help EXIT_CODE 0
    ARGS stats --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli stats <file>.*median absolute deviation")

starbench_cli_test(stats_without_file EXIT_CODE 2
    ARGS stats
    OPTIONS "-DSTDERR_MATCHES=stats expects 1 argument, got 0" -DSTDOUT_EMPTY=ON)

starbench_cli_test(stats_two_files EXIT_CODE 2
    ARGS stats "${_cli_dir}/input.fits" "${_cli_dir}/input.fits"
    OPTIONS "-DSTDERR_MATCHES=stats expects 1 argument, got 2" -DSTDOUT_EMPTY=ON)

starbench_cli_test(stats_unknown_option EXIT_CODE 2
    ARGS stats "${_cli_dir}/input.fits" --fast
    OPTIONS "-DSTDERR_MATCHES=unknown argument '--fast'" -DSTDOUT_EMPTY=ON)

starbench_cli_test(stats_missing_file EXIT_CODE 1
    ARGS stats "${_cli_dir}/missing.fits"
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: .*missing\\.fits: the file does not exist"
            -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)

# A path with a bend exactly where the cross profile is taken. Both spacings widen.
add_executable(check_cli_line_profile check_cli_line_profile.cpp)
target_link_libraries(check_cli_line_profile PRIVATE starbench::engine)
starbench_target_warnings(check_cli_line_profile)
starbench_target_exact_arithmetic(check_cli_line_profile)

string(CONCAT _profile_help
    "Usage: starbench-cli line-profile.*--points.*--width.*--spacing.*--most-samples"
    ".*--cross-at.*--cross-length.*--csv.*--cross-csv.*--overwrite.*--image")
starbench_cli_test(line_profile_help EXIT_CODE 0
    ARGS line-profile --help OPTIONS "-DSTDOUT_MATCHES=${_profile_help}")
starbench_cli_test(line_profile_in_help EXIT_CODE 0
    ARGS --help OPTIONS "-DSTDOUT_MATCHES=Commands:.*line-profile <file>")
string(CONCAT _profile_table
    "length: 4 px, spacing: 2 px, points across: 2[\r\n]+"
    "distance_px +x +y +count +red +green +blue[\r\n]+0 +-0\\.5 +0\\.5 +0 +- +- +-"
    ".*Cross profile at 4 px[\r\n]+length: 40 px, spacing: 20 px, points across: 2")
starbench_cli_test(line_profile_table EXIT_CODE 0
    ARGS line-profile "${_cli_dir}/input.fits" --points "-0.5,0.5\; 3.5,0.5"
        --most-samples 3 --width 1.5 --cross-at 4
    OPTIONS "-DSTDOUT_MATCHES=${_profile_table}")
set_tests_properties(cli.line_profile_table PROPERTIES FIXTURES_REQUIRED cli_input)

foreach(_image IN ITEMS input solved)
    set(_profile "${_cli_dir}/${_image}_profile")
    starbench_cli_test(line_profile_csv_${_image} EXIT_CODE 0
        ARGS line-profile "${_cli_dir}/${_image}.fits" --points "-1.25,1.5\; 4.5,1.5\;2.25,4.2"
            --width 2.4 --spacing 0.37 --most-samples 11 --cross-at 5.75 --cross-length 4.6
            --csv "${_profile}.csv" --cross-csv "${_profile}_cross.csv" --overwrite
        OPTIONS -DSTDOUT_EMPTY=ON)
    set_tests_properties(cli.line_profile_csv_${_image} PROPERTIES
        FIXTURES_SETUP cli_profile_${_image})
    add_test(NAME cli.line_profile_engine_${_image} COMMAND check_cli_line_profile
        "${_cli_dir}/${_image}.fits" "${_profile}.csv" "${_profile}_cross.csv")
    set_tests_properties(cli.line_profile_engine_${_image} PROPERTIES
        FIXTURES_REQUIRED cli_profile_${_image})
endforeach()
set_tests_properties(cli.line_profile_csv_input PROPERTIES FIXTURES_REQUIRED cli_input)
set_tests_properties(cli.line_profile_csv_solved PROPERTIES FIXTURES_REQUIRED cli_solved_input)

if(STARBENCH_WITH_XISF)
    set(_short_profile "length: 0\\.01 px.*grey[\r\n]+0 +0\\.5 +0\\.5 +1 +0\\.015259[\r\n]+$")
    foreach(_selector IN ITEMS dark 1)
        starbench_cli_test(line_profile_image_${_selector} EXIT_CODE 0
            ARGS line-profile "${_cli_dir}/two_images.xisf" --image ${_selector}
                --points "0.5,0.5\;0.51,0.5"
            OPTIONS "-DSTDOUT_MATCHES=${_short_profile}")
        set_tests_properties(cli.line_profile_image_${_selector} PROPERTIES
            FIXTURES_REQUIRED cli_images)
    endforeach()
endif()

starbench_cli_test(line_profile_no_input EXIT_CODE 2
    ARGS line-profile --points "0,0\;1,1"
    OPTIONS "-DSTDERR_MATCHES=expects 1 argument")
starbench_cli_test(line_profile_no_points EXIT_CODE 2
    ARGS line-profile "${_cli_dir}/input.fits"
    OPTIONS "-DSTDERR_MATCHES=needs --points")
starbench_cli_test(line_profile_missing_file EXIT_CODE 1
    ARGS line-profile "${_cli_dir}/missing.fits" --points "0,0\;1,1"
    OPTIONS "-DSTDERR_MATCHES=missing.fits" -DSTDERR_ONE_LINE=ON)

starbench_cli_test(convert_unknown_sample_format EXIT_CODE 2
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --samples u12
    OPTIONS "-DSTDERR_MATCHES=unknown sample format 'u12'" -DSTDOUT_EMPTY=ON)

starbench_cli_test(convert_missing_value EXIT_CODE 2
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --samples
    OPTIONS "-DSTDERR_MATCHES=option '--samples' needs a value")

starbench_cli_test(convert_unknown_option EXIT_CODE 2
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --fast
    OPTIONS "-DSTDERR_MATCHES=unknown argument '--fast'")

# --checksums is for XISF outputs only, checked before anything is read. That it writes them is in
# python/tests/test_io.py.
starbench_cli_test(convert_checksums_not_xisf EXIT_CODE 2
    ARGS convert "${_cli_dir}/missing.fits" "${_cli_dir}/never.fits" --checksums
    OPTIONS "-DSTDERR_MATCHES=--checksums is for XISF files only" -DSTDOUT_EMPTY=ON)
starbench_cli_test(apply_checksums_not_xisf EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/missing.fits" "${_cli_dir}/never.tif" --checksums
    OPTIONS "-DSTDERR_MATCHES=--checksums is for XISF files only" -DSTDOUT_EMPTY=ON)

starbench_cli_test(convert_unknown_extension EXIT_CODE 1
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.bmp"
    OPTIONS "-DSTDERR_MATCHES=never\\.bmp: cannot tell the file format" -DSTDERR_ONE_LINE=ON)
set_tests_properties(cli.convert_unknown_extension PROPERTIES FIXTURES_REQUIRED cli_input)

# Export to PNG and JPEG with convert (starbench/image_export.h), the files checked with libpng
# and libjpeg (check_cli_export.cpp).
add_executable(check_cli_export check_cli_export.cpp export_reading.cpp export_reading.h)
target_link_libraries(check_cli_export PRIVATE starbench::engine starbench_png_dependencies
    starbench_jpeg_dependencies)
starbench_target_warnings(check_cli_export)
starbench_target_exact_arithmetic(check_cli_export)

starbench_cli_test(convert_png EXIT_CODE 0
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/exported.png" --samples u16
    OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/exported.png")
set_tests_properties(cli.convert_png PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_exported_png)
add_test(NAME cli.convert_png_result
    COMMAND check_cli_export "${_cli_dir}/input.fits" "${_cli_dir}/exported.png" png16 7 5)
set_tests_properties(cli.convert_png_result PROPERTIES FIXTURES_REQUIRED cli_exported_png)

starbench_cli_test(convert_jpeg EXIT_CODE 0
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/exported.jpg" --quality 95
        --longest-side 14
    OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/exported.jpg")
set_tests_properties(cli.convert_jpeg PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_exported_jpeg)
add_test(NAME cli.convert_jpeg_result
    COMMAND check_cli_export "${_cli_dir}/input.fits" "${_cli_dir}/exported.jpg" jpeg 14 10)
set_tests_properties(cli.convert_jpeg_result PROPERTIES FIXTURES_REQUIRED cli_exported_jpeg)

# A colour profile other than sRGB: an export warns of it, and the process convert_to_srgb gives
# an image that needs no warning and no second conversion.
foreach(_format IN ITEMS xisf tiff)
    string(TOUPPER "${_format}" _upper)
    if(NOT STARBENCH_WITH_${_upper})
        continue()
    endif()
    set(_adobe "${_cli_dir}/adobe_rgb.${_format}")
    set(_srgb "${_cli_dir}/adobe_rgb_as_srgb.${_format}")
    add_test(NAME cli.prepare_profile_${_format} COMMAND make_cli_test_image "${_adobe}" --profile)
    set_tests_properties(cli.prepare_profile_${_format} PROPERTIES
        FIXTURES_SETUP cli_profile_${_format})
    string(CONCAT _warning "warning: The image has the colour profile .Adobe RGB \\(1998\\)., but "
        "the exported file says sRGB.*Once the image is stretched, apply Convert to sRGB")
    starbench_cli_test(export_foreign_profile_${_format} EXIT_CODE 0
        ARGS convert "${_adobe}" "${_cli_dir}/adobe_rgb_${_format}.png"
        OPTIONS -DSTDOUT_EMPTY=ON "-DSTDERR_MATCHES=${_warning}"
            "-DREMOVE_FIRST=${_cli_dir}/adobe_rgb_${_format}.png")
    starbench_cli_test(convert_to_srgb_${_format} EXIT_CODE 0
        ARGS apply convert_to_srgb "${_adobe}" "${_srgb}"
        OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_srgb}"
            "-DSTDERR_MATCHES=converted from the colour profile .Adobe RGB")
    set_tests_properties(cli.export_foreign_profile_${_format} cli.convert_to_srgb_${_format}
        PROPERTIES FIXTURES_REQUIRED cli_profile_${_format})
    set_tests_properties(cli.convert_to_srgb_${_format} PROPERTIES
        FIXTURES_SETUP cli_as_srgb_${_format})
    starbench_cli_test(header_converted_profile_${_format} EXIT_CODE 0
        ARGS header "${_srgb}" --properties
        OPTIONS "-DSTDOUT_MATCHES=ICCProfile.*bytes, .sRGB \\(IEC 61966-2-1\\)")
    starbench_cli_test(export_converted_profile_${_format} EXIT_CODE 0
        ARGS convert "${_srgb}" "${_cli_dir}/as_srgb_${_format}.png"
        OPTIONS -DSTDOUT_EMPTY=ON -DSTDERR_LACKS=warning)
    starbench_cli_test(convert_to_srgb_again_${_format} EXIT_CODE 1
        ARGS apply convert_to_srgb "${_srgb}" "${_cli_dir}/never.${_format}"
        OPTIONS "-DSTDERR_MATCHES=which is sRGB already")
    set_tests_properties(cli.header_converted_profile_${_format}
        cli.export_converted_profile_${_format} cli.convert_to_srgb_again_${_format}
        PROPERTIES FIXTURES_REQUIRED cli_as_srgb_${_format})
endforeach()

starbench_cli_test(convert_png_float EXIT_CODE 2
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.png" --samples f32
    OPTIONS "-DSTDERR_MATCHES=a PNG file holds u8 or u16 samples" -DSTDOUT_EMPTY=ON)

starbench_cli_test(convert_png_quality EXIT_CODE 2
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.png" --quality 90
    OPTIONS "-DSTDERR_MATCHES=--quality is for JPEG files only")

starbench_cli_test(convert_jpeg_quality_range EXIT_CODE 2
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.jpg" --quality 0
    OPTIONS "-DSTDERR_MATCHES=--quality takes a whole number from 1 to 100")

starbench_cli_test(convert_fits_longest_side EXIT_CODE 2
    ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --longest-side 5
    OPTIONS "-DSTDERR_MATCHES=are for PNG and JPEG files only")

# GPU devices: a table when there are usable devices, otherwise an explanation. Both end with
# exit code 0, so the test accepts either unless the build has no GPU support at all.
if(STARBENCH_WITH_VULKAN)
    set(_devices_output "^ +index +name +kind +driver +memory +Vulkan|^No GPU device can be used\\. ")
else()
    set(_devices_output "^No GPU device can be used\\. This build of Starbench has no GPU support")
endif()
starbench_cli_test(devices EXIT_CODE 0
    ARGS devices
    OPTIONS "-DSTDOUT_MATCHES=${_devices_output}")

starbench_cli_test(devices_help EXIT_CODE 0
    ARGS devices --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli devices")

starbench_cli_test(devices_extra_argument EXIT_CODE 2
    ARGS devices 0
    OPTIONS "-DSTDERR_MATCHES=devices expects 0 arguments, got 1" -DSTDOUT_EMPTY=ON)

starbench_cli_test(unknown_command EXIT_CODE 2
    ARGS frobnicate
    OPTIONS "-DSTDERR_MATCHES=unknown command 'frobnicate'" -DSTDOUT_EMPTY=ON)

# Commands generated from the process declarations.
starbench_cli_test(processes EXIT_CODE 0
    ARGS processes
    OPTIONS "-DSTDOUT_MATCHES=midtone_stretch +Sets the black and white points")

string(CONCAT _describe_output
    "^Histogram Stretch \\(midtone_stretch\\)[^a-z]+Sets the black.*"
    "--black-point <real>[^a-z]+Black point \\(black_point\\)\\. "
    "Real number from 0 to 1, default 0\\..*"
    "--midtone <real>[^a-z]+Midtone \\(midtone\\)\\. Real number from 0\\.0001 to 0\\.9999, "
    "default 0\\.5\\..*"
    "--white-point <real> +\\(advanced\\)")
starbench_cli_test(describe EXIT_CODE 0
    ARGS describe midtone_stretch
    OPTIONS "-DSTDOUT_MATCHES=${_describe_output}")

# A process that follows another free program gives the credit after its description, with the
# licence and the address (tests/credits_test.cpp checks that the others have none).
string(CONCAT _describe_credit_output
    "^Star Stretch \\(star_stretch\\).*\n\nMethod: Star Stretch of Seti Astro Suite Pro, "
    "Franklin Marek \\(GPL-3\\.0,\n  https://github\\.com/setiastro/setiastrosuitepro\\)\\.\n"
    "Method of the colour settings: VeraLux StarComposer, Riccardo Paterniti.*\n\n"
    "The image keeps its size\\.")
starbench_cli_test(describe_credit EXIT_CODE 0
    ARGS describe star_stretch
    OPTIONS "-DSTDOUT_MATCHES=${_describe_credit_output}")

# A process without parameters: described, and applied with the input and output alone.
starbench_cli_test(describe_without_parameters EXIT_CODE 0
    ARGS describe invert
    OPTIONS "-DSTDOUT_MATCHES=^Invert \\(invert\\).*This process has no parameters\\.")

# A process that keeps linearity except with some settings does not say so without the
# exception.
starbench_cli_test(describe_linearity_with_settings EXIT_CODE 0
    ARGS describe convolution
    OPTIONS "-DSTDOUT_MATCHES=\nA linear image stays linear, except with the")

# When a parameter is used, by the values of the others: a choice, and a boolean with another that
# is enough in its place.
starbench_cli_test(describe_used_when_choice EXIT_CODE 0
    ARGS describe convolution
    OPTIONS "-DSTDOUT_MATCHES=  --matrix <text>[^$]*Used when kernel is matrix\\.")
starbench_cli_test(describe_used_when_boolean EXIT_CODE 0
    ARGS describe annotate
    OPTIONS "-DSTDOUT_MATCHES=Used when constellation_borders is true, or[ \n]+constellation_names is[ \n]+true\\.")

# A script of the user's script folder (docs/scripts/local_contrast.py, the example of
# docs/scripts.md) is found by its identifier and described; nothing of it runs. The folder is that
# of the data folder given by XDG_DATA_HOME, so the test is for Linux and the other systems that
# follow it.
if(UNIX AND NOT APPLE)
    set(_script_data "${CMAKE_CURRENT_BINARY_DIR}/script-data")
    configure_file("${PROJECT_SOURCE_DIR}/docs/scripts/local_contrast.py"
        "${_script_data}/Starbench/Starbench/scripts/local_contrast.py" COPYONLY)
    starbench_cli_test(describe_script EXIT_CODE 0
        ARGS describe script_local_contrast
        OPTIONS "-DSTDOUT_MATCHES=^Local Contrast Boost \\(script_local_contrast\\).*This process is the script local_contrast\\.py \\(version [0-9a-f]+\\)")
    set_tests_properties(cli.describe_script PROPERTIES ENVIRONMENT
        "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0;XDG_DATA_HOME=${_script_data}")
    unset(_script_data)
endif()

# The commands for frame files: their settings by the names of the declarations, and the command
# that takes them.
foreach(_command
    "calibration|calibrate|Calibration|dark_optimisation"
    "cosmetic_correction|cosmetic-correction|Cosmetic Correction|hot_sigma"
    "debayer|debayer|Debayer|method"
    "star_alignment|register|Star Alignment|interpolation"
    "local_normalisation|normalise|Local Normalisation|scale"
    "integration|integrate|Integration|rejection"
    "drizzle_integration|drizzle|Drizzle Integration|kernel"
    "plate_solve|solve|Plate Solve|distortion_order"
    "masters|combine|Masters|percentile_high")
    string(REPLACE "|" ";" _command "${_command}")
    list(GET _command 0 _identifier)
    list(GET _command 1 _name)
    list(GET _command 2 _label)
    list(GET _command 3 _parameter)
    starbench_cli_test(describe_${_identifier} EXIT_CODE 0
        ARGS describe ${_identifier}
        OPTIONS "-DSTDOUT_MATCHES=^${_label} \\(${_identifier}\\).*starbench-cli[ \n]+${_name}[ \n]+--help.*\nParameters:.*\n  ${_parameter} <")
endforeach()

starbench_cli_test(describe_unknown_process EXIT_CODE 2
    ARGS describe no_such_process
    OPTIONS "-DSTDERR_MATCHES=unknown process 'no_such_process'" -DSTDOUT_EMPTY=ON)

starbench_cli_test(describe_without_process EXIT_CODE 2
    ARGS describe
    OPTIONS "-DSTDERR_MATCHES=describe expects 1 argument, got 0" -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_help EXIT_CODE 0
    ARGS apply midtone_stretch --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli apply midtone_stretch <input> <output> \\[--black-point <real>\\] \\[--midtone <real>\\] \\[--white-point <real>\\]")

# Every option apply takes is named; --common-area belongs to crop alone.
starbench_cli_test(apply_help_crop EXIT_CODE 0
    ARGS apply crop --help
    OPTIONS "-DSTDOUT_MATCHES=\\[--as-stored\\] \\[--common-area\\] \\[--image <index or id>\\]")
starbench_cli_test(apply_help_image EXIT_CODE 0
    ARGS apply invert --help
    OPTIONS "-DSTDOUT_MATCHES=\\[--as-stored\\] \\[--image <index or id>\\]")

starbench_cli_test(apply EXIT_CODE 0
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/stretched.fits"
        --black-point 0.1 --midtone 0.25 --white-point 0.8
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_stretched)

add_executable(check_cli_stretch check_cli_stretch.cpp)
target_link_libraries(check_cli_stretch PRIVATE starbench::engine)
starbench_target_warnings(check_cli_stretch)
starbench_target_exact_arithmetic(check_cli_stretch)
add_test(NAME cli.apply_result
    COMMAND check_cli_stretch "${_cli_dir}/input.fits" "${_cli_dir}/stretched.fits" 0.1 0.25 0.8)
set_tests_properties(cli.apply_result PROPERTIES FIXTURES_REQUIRED cli_stretched)

# A result of pixel_math outside 0 to 1 is written as it is, with a warning. On the fixture's
# (x + y + c) / 14, round(v * 14) - 3 gives x + y + c - 3: from -3 to 9, 74 of the 105 samples
# above 1 and 10 below 0; the saved floats keep them, as stats shows per channel.
string(CONCAT _pixel_math_outside_warning
    "^starbench-cli: warning: Pixel Math: the expression gave samples outside 0 to 1, counted "
    "over the whole image before any selection or mask: 74 samples above 1 \\(the highest 9\\) "
    "and 10 below 0 \\(the lowest -3\\)\\. Where the image takes them it keeps them")
starbench_cli_test(apply_pixel_math_outside_range EXIT_CODE 0
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/pixel_math_outside.fits"
        --expression "round(v * 14) - 3" --samples f32
    OPTIONS "-DSTDERR_MATCHES=${_pixel_math_outside_warning}" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_pixel_math_outside_range PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_pixel_math_outside)
string(CONCAT _pixel_math_outside_stats
    "^channel +finite +non-finite +minimum +maximum [^\r\n]+[\r\n]+"
    "red +35 +0 +-3 +7 [^\r\n]+[\r\n]+"
    "green +35 +0 +-2 +8 [^\r\n]+[\r\n]+"
    "blue +35 +0 +-1 +9 [^\r\n]+[\r\n]+$")
starbench_cli_test(apply_pixel_math_outside_range_kept EXIT_CODE 0
    ARGS stats "${_cli_dir}/pixel_math_outside.fits"
    OPTIONS "-DSTDOUT_MATCHES=${_pixel_math_outside_stats}")
set_tests_properties(cli.apply_pixel_math_outside_range_kept PROPERTIES
    FIXTURES_REQUIRED cli_pixel_math_outside)

# Saved with integer samples, the same samples (as stored: most lie above 1, which opening would
# take for data numbers) are limited, with one warning line that counts them, and one for the header
# keywords, which TIFF does not hold; floating point keeps the samples and FITS and XISF the
# keywords, so that nothing is said.
string(CONCAT _saved_outside_warning
    "^starbench-cli: warning: pixel_math_outside_u16\\.tif: written with integer samples \\(u16\\), "
    "which hold 0 to 1 only, so saving limited 74 samples above 1 \\(the highest 9\\) to 1 and 10 "
    "below 0 \\(the lowest -3\\) to 0\\. Written all the same; a floating-point format \\(f32\\) "
    "keeps such samples\\.\n"
    "starbench-cli: warning: pixel_math_outside_u16\\.tif: TIFF does not hold 4 header keywords; "
    "save as FITS( or XISF)? to keep them\\.\n$")
starbench_cli_test(convert_outside_range_u16 EXIT_CODE 0
    ARGS convert "${_cli_dir}/pixel_math_outside.fits" "${_cli_dir}/pixel_math_outside_u16.tif"
        --samples u16 --as-stored
    OPTIONS "-DSTDERR_MATCHES=${_saved_outside_warning}" -DSTDOUT_EMPTY=ON
        "-DREMOVE_FIRST=${_cli_dir}/pixel_math_outside_u16.tif")
set_tests_properties(cli.convert_outside_range_u16 PROPERTIES
    FIXTURES_REQUIRED cli_pixel_math_outside)
# Exercise the floating-point round trips with FITS when XISF is not built.
set(_f32 fits)
if(STARBENCH_WITH_XISF)
    set(_f32 xisf)
endif()
starbench_cli_test(convert_outside_range_f32 EXIT_CODE 0
    ARGS convert "${_cli_dir}/pixel_math_outside.fits" "${_cli_dir}/pixel_math_outside_f32.${_f32}"
        --as-stored
    OPTIONS "-DSTDERR_MATCHES=^$" -DSTDOUT_EMPTY=ON
        "-DREMOVE_FIRST=${_cli_dir}/pixel_math_outside_f32.${_f32}")
set_tests_properties(cli.convert_outside_range_f32 PROPERTIES
    FIXTURES_REQUIRED cli_pixel_math_outside)
# An export divides data numbers itself (with a note): what stays outside 0 to 1 are the samples
# below 0, now as -3 / 65535 at the lowest.
string(CONCAT _exported_outside_warning
    "^starbench-cli: warning: pixel_math_outside\\.png: written with integer samples \\(u8\\), "
    "which hold 0 to 1 only, so saving limited 10 samples below 0 \\(the lowest -4\\.578e-05\\) "
    "to 0\\.")
starbench_cli_test(convert_outside_range_png EXIT_CODE 0
    ARGS convert "${_cli_dir}/pixel_math_outside.fits" "${_cli_dir}/pixel_math_outside.png"
        --as-stored
    OPTIONS "-DSTDERR_MATCHES=${_exported_outside_warning}"
        -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/pixel_math_outside.png")
set_tests_properties(cli.convert_outside_range_png PROPERTIES
    FIXTURES_REQUIRED cli_pixel_math_outside)
# apply: the warning of Pixel Math, then that of the save.
string(CONCAT _applied_outside_warnings
    "^starbench-cli: warning: Pixel Math: [^\n]+\n"
    "starbench-cli: warning: pixel_math_outside_u8\\.fits: written with integer samples \\(u8\\)")
starbench_cli_test(apply_outside_range_u8 EXIT_CODE 0
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/pixel_math_outside_u8.fits"
        --expression "round(v * 14) - 3" --samples u8
    OPTIONS "-DSTDERR_MATCHES=${_applied_outside_warnings}" -DSTDOUT_EMPTY=ON
        "-DREMOVE_FIRST=${_cli_dir}/pixel_math_outside_u8.fits")
set_tests_properties(cli.apply_outside_range_u8 PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(apply_defaults_u16 EXIT_CODE 0
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/stretched_u16.fits"
        --samples u16
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_defaults_u16 PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_stretched_u16)

starbench_cli_test(info_stretched_u16 EXIT_CODE 0
    ARGS info "${_cli_dir}/stretched_u16.fits"
    OPTIONS "-DSTDOUT_MATCHES=width: +7.*height: +5.*channels: +3.*samples: +u16.*keywords: +4")
set_tests_properties(cli.info_stretched_u16 PROPERTIES FIXTURES_REQUIRED cli_stretched_u16)

starbench_cli_test(apply_value_out_of_range EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --midtone 1.5
    OPTIONS
        "-DSTDERR_MATCHES=^starbench-cli: --midtone: 1\\.5 is outside the allowed range 0\\.0001 to 0\\.9999[^0-9]"
        -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_value_not_a_number EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --black-point 0,1
    OPTIONS "-DSTDERR_MATCHES=--black-point: '0,1' is not a number" -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_unknown_parameter EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --gamma 2
    OPTIONS
        "-DSTDERR_MATCHES=unknown option '--gamma' for midtone_stretch \\(allowed: --black-point, --midtone, --white-point, --channels-apart, --green-black-point, .*, --blue-white-point, --black-point-red, .*, --white-point-blue, --samples, --checksums, --device, --as-stored, --image\\)"
        -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_identifier_with_underscore EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --black_point 0.1
    OPTIONS "-DSTDERR_MATCHES=unknown option '--black_point'")

starbench_cli_test(apply_failed_check EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --black-point 0.5 --white-point 0.4
    OPTIONS
        "-DSTDERR_MATCHES=The black point \\(0\\.5\\) must be below the white point \\(0\\.4\\)\\."
        -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_missing_value EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --midtone
    OPTIONS "-DSTDERR_MATCHES=option '--midtone' needs a value")

starbench_cli_test(apply_option_twice EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --midtone 0.2 --midtone 0.3
    OPTIONS "-DSTDERR_MATCHES=option '--midtone' is given more than once")

starbench_cli_test(apply_unknown_process EXIT_CODE 2
    ARGS apply no_such_process "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=unknown process 'no_such_process'" -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_without_output EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits"
    OPTIONS "-DSTDERR_MATCHES=apply expects 3 arguments, got 2")

starbench_cli_test(apply_missing_file EXIT_CODE 1
    ARGS apply midtone_stretch "${_cli_dir}/missing.fits" "${_cli_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: .*missing\\.fits: the file does not exist"
            -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)

# A process that reads another image: the reference is the file that --reference names, here the
# same samples as the input, so that the fitted line is y = 0 + 1 x.
starbench_cli_test(apply_linear_fit EXIT_CODE 0
    ARGS apply linear_fit "${_cli_dir}/input.fits" "${_cli_dir}/fitted.fits"
        --reference "${_cli_dir}/converted_float.fits"
    OPTIONS "-DSTDERR_MATCHES=fitted to .*converted_float\\.fits.*red channel: y = 0 \\+ 1 x"
            -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_linear_fit PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float")

starbench_cli_test(apply_linear_fit_without_reference EXIT_CODE 1
    ARGS apply linear_fit "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=choose the reference image" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_linear_fit_without_reference PROPERTIES
    FIXTURES_REQUIRED cli_input)

starbench_cli_test(apply_linear_fit_missing_reference EXIT_CODE 1
    ARGS apply linear_fit "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --reference "${_cli_dir}/missing.fits"
    OPTIONS "-DSTDERR_MATCHES=missing\\.fits: the file does not exist" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_linear_fit_missing_reference PROPERTIES
    FIXTURES_REQUIRED cli_input)

# Gradient removal by reference: two solved views of one invented sky, the reference a file; the
# image's gain is twice the reference's. A reference of another part of the sky is refused.
foreach(_view image reference)
    add_test(NAME cli.prepare_sky_${_view}
        COMMAND make_cli_test_image "${_cli_dir}/sky_${_view}.fits" --sky ${_view})
    set_tests_properties(cli.prepare_sky_${_view} PROPERTIES FIXTURES_SETUP cli_sky_views)
endforeach()
starbench_cli_test(apply_reference_gradient_removal EXIT_CODE 0
    ARGS apply reference_gradient_removal "${_cli_dir}/sky_image.fits"
        "${_cli_dir}/sky_corrected.fits" --reference "${_cli_dir}/sky_reference.fits"
    OPTIONS "-DSTDERR_MATCHES=covers 100 % of the image.*The image: scale [12]\\.[0-9]"
        "-DREMOVE_FIRST=${_cli_dir}/sky_corrected.fits" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_reference_gradient_removal PROPERTIES
    FIXTURES_REQUIRED cli_sky_views)
starbench_cli_test(apply_reference_gradient_removal_elsewhere EXIT_CODE 1
    ARGS apply reference_gradient_removal "${_cli_dir}/sky_image.fits" "${_cli_dir}/never.fits"
        --reference "${_cli_dir}/field_1.fits"
    OPTIONS "-DSTDERR_MATCHES=field_1\\.fits does not overlap the image" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_reference_gradient_removal_elsewhere PROPERTIES
    FIXTURES_REQUIRED "cli_sky_views;cli_fields")

# Gradient removal on a nebula that fills the frame: the polynomial holds the nebula, and the
# warning goes to the error stream while the output is written all the same.
add_test(NAME cli.prepare_sky_filled
    COMMAND make_cli_test_image "${_cli_dir}/sky_filled.fits" --sky filled)
set_tests_properties(cli.prepare_sky_filled PROPERTIES FIXTURES_SETUP cli_sky_filled)
starbench_cli_test(apply_gradient_removal_warns EXIT_CODE 0
    ARGS apply gradient_removal "${_cli_dir}/sky_filled.fits" "${_cli_dir}/sky_filled_out.fits"
    OPTIONS
        "-DSTDERR_MATCHES=^starbench-cli: warning: Gradient Removal: .* may hold light.*widths"
        "-DREMOVE_FIRST=${_cli_dir}/sky_filled_out.fits" -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_gradient_removal_warns PROPERTIES
    FIXTURES_REQUIRED cli_sky_filled FIXTURES_SETUP cli_sky_filled_out)
starbench_cli_test(apply_gradient_removal_warns_output EXIT_CODE 0
    ARGS info "${_cli_dir}/sky_filled_out.fits"
    OPTIONS "-DSTDOUT_MATCHES=width: +300")
set_tests_properties(cli.apply_gradient_removal_warns_output PROPERTIES
    FIXTURES_REQUIRED cli_sky_filled_out)

# External tools: the fake tool plays GraXpert; without it the bridge fails before reading the
# input, and the tools command says where the tools come from.
starbench_cli_test(apply_external_missing EXIT_CODE 1
    ARGS apply graxpert_denoising "${_cli_dir}/missing.fits" "${_cli_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: GraXpert was not found .*--external-tool graxpert="
            -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_external_fake EXIT_CODE 0
    ARGS apply graxpert_denoising "${_cli_dir}/input.fits" "${_cli_dir}/denoised.fits"
        --strength 0.3 --external-tool "graxpert=$<TARGET_FILE:fake_external_tool>"
        --external-time-limit 60
    OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/denoised.fits")
set_tests_properties(cli.apply_external_fake PROPERTIES FIXTURES_REQUIRED cli_input)

# DeepSNR takes its options on the command line and refuses an image smaller than its window
# before the program runs; its licence is accepted in a file of the tests first.
starbench_cli_test(accept_fake_deepsnr EXIT_CODE 0
    ARGS tools accept deepsnr --i-accept-the-licence
        --external-tool "deepsnr=$<TARGET_FILE:fake_external_tool>"
        --licence-file "${_cli_dir}/fake-acceptances.json")
set_tests_properties(cli.accept_fake_deepsnr PROPERTIES FIXTURES_SETUP cli_fake_deepsnr)
starbench_cli_test(apply_external_deepsnr_too_small EXIT_CODE 1
    ARGS apply deepsnr_noise_reduction "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --model v1 --linear true --stride 256
        --external-tool "deepsnr=$<TARGET_FILE:fake_external_tool>"
        --licence-file "${_cli_dir}/fake-acceptances.json"
    OPTIONS "-DSTDERR_MATCHES=DeepSNR needs an image of at least 512 x 512 pixels; this one is 7 x"
            -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_external_deepsnr_too_small PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_fake_deepsnr")

starbench_cli_test(apply_external_unknown_tool EXIT_CODE 2
    ARGS apply graxpert_denoising "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --external-tool "photoshop=/bin/true"
    OPTIONS "-DSTDERR_MATCHES=--external-tool takes <tool>=<program>, with the tool one of")

starbench_cli_test(apply_external_bad_time_limit EXIT_CODE 2
    ARGS apply graxpert_denoising "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --external-time-limit -5
    OPTIONS "-DSTDERR_MATCHES=--external-time-limit takes a number of seconds")

# Plate solving without a centre asks Skyshot when blind solving is on; the choice is checked
# before anything is read, and off without a centre is a usage error. The input has no
# pointing in its header.
starbench_cli_test(solve_bad_blind EXIT_CODE 2
    ARGS solve "${_cli_dir}/input.fits" --blind sometimes
    OPTIONS "-DSTDERR_MATCHES=--blind takes when_needed, always or off")
starbench_cli_test(solve_blind_off_without_centre EXIT_CODE 2
    ARGS solve "${_cli_dir}/input.fits" --blind off --offline
    OPTIONS "-DSTDERR_MATCHES=give one with --centre, or do not give --blind off")
set_tests_properties(cli.solve_bad_blind cli.solve_blind_off_without_centre
    PROPERTIES FIXTURES_REQUIRED cli_input)

string(CONCAT _tools_listed
    "GraXpert \\(graxpert\\)[\r\n]+  not found: GraXpert was not found.*"
    "Siril \\(siril\\)[\r\n]+  program: .*fake_external_tool.* "
    "\\(set with --external-tool\\)[\r\n]+  version: 9\\.9\\.9")
starbench_cli_test(tools EXIT_CODE 0
    ARGS tools --external-tool "siril=$<TARGET_FILE:fake_external_tool>"
    OPTIONS "-DSTDOUT_MATCHES=${_tools_listed}")

# The acceptance of licence agreements: the fake tool plays StarNet2 from a folder of its own with
# an invented agreement, and every acceptance goes to files of the tests (--licence-file), never
# to the user's file. In order: not accepted (list, apply, a word that is not typed in a
# terminal), accepted with the flag for scripts, accepted (list, apply), other terms (refused
# unseen, accepted when shown), withdrawn.
set(_licence_dir "${_cli_dir}/licence")
set(_licence_tool "${_licence_dir}/StarNet2/starnet2${CMAKE_EXECUTABLE_SUFFIX}")
set(_licence_file "${_licence_dir}/acceptances.json")
file(MAKE_DIRECTORY "${_licence_dir}/StarNet2")
file(WRITE "${_licence_dir}/first_terms.txt"
    "INVENTED TEST AGREEMENT\nThese words stand in for the terms of a tool.\n")
file(WRITE "${_licence_dir}/revised_terms.txt"
    "INVENTED TEST AGREEMENT, revised\nThese words stand in for other terms.\n")
file(WRITE "${_licence_dir}/typed.txt" "accept\n")
add_test(NAME cli.licence_prepare
    COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:fake_external_tool>" "${_licence_tool}")
add_test(NAME cli.licence_terms
    COMMAND "${CMAKE_COMMAND}" -E copy "${_licence_dir}/first_terms.txt"
        "${_licence_dir}/StarNet2/LICENSE.txt")
add_test(NAME cli.licence_clear COMMAND "${CMAKE_COMMAND}" -E rm -f "${_licence_file}")
set_tests_properties(cli.licence_prepare cli.licence_terms cli.licence_clear PROPERTIES
    FIXTURES_SETUP cli_licence_tool)

set(_licence_options --external-tool "starnet=${_licence_tool}" --licence-file "${_licence_file}")
string(CONCAT _not_accepted_listed
    "StarNet2 \\(starnet\\)[\r\n]+  program: .*[\r\n]+  version: not asked[^\r\n]*[\r\n]+"
    "  licence: StarNet2 runs only after you have read and accepted.*tools accept starnet")
starbench_cli_test(tools_licence_not_accepted EXIT_CODE 0
    ARGS tools ${_licence_options}
    OPTIONS "-DSTDOUT_MATCHES=${_not_accepted_listed}")
string(CONCAT _not_accepted_refused
    "^starbench-cli: StarNet2 runs only after .*it has not been accepted\\. "
    "Read and accept it with 'starbench-cli tools accept starnet --licence-file ")
starbench_cli_test(apply_licence_not_accepted EXIT_CODE 1
    ARGS apply starnet_star_removal "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        ${_licence_options}
    OPTIONS "-DSTDERR_MATCHES=${_not_accepted_refused}" -DSTDOUT_EMPTY=ON)
string(CONCAT _agreement_shown
    "^The licence agreement of StarNet2, .*LICENSE\\.txt "
    "\\(official site: https://starnetastro\\.com.*INVENTED TEST AGREEMENT")
starbench_cli_test(tools_accept_not_typed EXIT_CODE 1
    ARGS tools accept starnet ${_licence_options}
    OPTIONS "-DINPUT_FILE=${_licence_dir}/typed.txt" "-DSTDOUT_MATCHES=${_agreement_shown}"
            "-DSTDERR_MATCHES=must be typed in a terminal, or a script states the acceptance")
string(CONCAT _accepted_stated
    "^[^\r\n]*LICENSE\\.txt[\r\n]+"
    "Accepted the licence agreement of StarNet2 on [0-9]+-[0-9][0-9]-[0-9][0-9], recorded in ")
starbench_cli_test(tools_accept_stated EXIT_CODE 0
    ARGS tools accept starnet --path-only --i-accept-the-licence ${_licence_options}
    OPTIONS "-DSTDOUT_MATCHES=${_accepted_stated}")
starbench_cli_test(tools_accept_again EXIT_CODE 0
    ARGS tools accept starnet ${_licence_options}
    OPTIONS "-DSTDOUT_MATCHES=^The licence agreement of StarNet2 was accepted on .*not changed")
string(CONCAT _accepted_listed
    "StarNet2 \\(starnet\\)[\r\n]+  program: .*[\r\n]+  version: 9\\.9\\.9[\r\n]+"
    "  licence: accepted on [0-9-]+, terms as of .*LICENSE\\.txt")
starbench_cli_test(tools_licence_accepted EXIT_CODE 0
    ARGS tools ${_licence_options}
    OPTIONS "-DSTDOUT_MATCHES=${_accepted_listed}")
# Past the acceptance, the bridge refuses the small image of the tests for its size.
starbench_cli_test(apply_licence_accepted EXIT_CODE 1
    ARGS apply starnet_star_removal "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        ${_licence_options}
    OPTIONS "-DSTDERR_MATCHES=StarNet2 needs an image of at least 512 x 512 pixels")
# Other terms: a script that repeats its command without showing them does not accept them.
add_test(NAME cli.licence_revise
    COMMAND "${CMAKE_COMMAND}" -E copy "${_licence_dir}/revised_terms.txt"
        "${_licence_dir}/StarNet2/LICENSE.txt")
starbench_cli_test(tools_accept_revised_unseen EXIT_CODE 1
    ARGS tools accept starnet --path-only --i-accept-the-licence ${_licence_options}
    OPTIONS "-DSTDERR_MATCHES=StarNet2 is not the one accepted on .* without --path-only"
            -DSTDOUT_EMPTY=ON)
starbench_cli_test(tools_accept_revised_shown EXIT_CODE 0
    ARGS tools accept starnet --i-accept-the-licence ${_licence_options}
    OPTIONS "-DSTDOUT_MATCHES=INVENTED TEST AGREEMENT, revised.*these terms differ.*Accepted")
starbench_cli_test(tools_withdraw EXIT_CODE 0
    ARGS tools withdraw starnet ${_licence_options}
    OPTIONS "-DSTDOUT_MATCHES=^The acceptance of the licence agreement of StarNet2 is withdrawn")
starbench_cli_test(tools_licence_withdrawn EXIT_CODE 0
    ARGS tools ${_licence_options}
    OPTIONS "-DSTDOUT_MATCHES=  licence: StarNet2 runs only after you have read and accepted")
# A filtered run needs the same acceptance state as the whole sequence. DEPENDS only
# orders tests that were already selected, so make each state a fixture for the next.
set(_licence_before cli_licence_tool)
foreach(_name IN ITEMS tools_licence_not_accepted apply_licence_not_accepted
        tools_accept_not_typed tools_accept_stated tools_accept_again tools_licence_accepted
        apply_licence_accepted licence_revise tools_accept_revised_unseen
        tools_accept_revised_shown tools_withdraw tools_licence_withdrawn)
    set_tests_properties(cli.${_name} PROPERTIES
        FIXTURES_REQUIRED "cli_input;${_licence_before}" FIXTURES_SETUP "cli_after_${_name}")
    set(_licence_before "cli_after_${_name}")
endforeach()

starbench_cli_test(tools_accept_not_needed EXIT_CODE 2
    ARGS tools accept graxpert --i-accept-the-licence
    OPTIONS "-DSTDERR_MATCHES=GraXpert needs no acceptance of a licence agreement")
starbench_cli_test(tools_accept_unknown_tool EXIT_CODE 2
    ARGS tools accept no_such_tool
    OPTIONS "-DSTDERR_MATCHES=there is no external tool 'no_such_tool'")
starbench_cli_test(tools_unknown_action EXIT_CODE 2
    ARGS tools forget starnet
    OPTIONS "-DSTDERR_MATCHES=unknown action 'forget' \\(use accept or withdraw\\)")

# `licences`: the list of the build with Starbench first, one entry with its text, Starbench's
# own licence, and a name that is not in the list.
string(CONCAT _licences_listed
    "GPL-3\\.0-or-later, WITHOUT ANY WARRANTY\\..*Copyright .*"
    "starbench +Starbench ${_version_regex} \\(GPL-3\\.0-or-later\\).*"
    "gaia +Gaia data DR3 \\(CC-BY-NC-3\\.0-IGO\\)")
starbench_cli_test(licences EXIT_CODE 0
    ARGS licences
    OPTIONS "-DSTDOUT_MATCHES=${_licences_listed}")
if(STARBENCH_WITH_RAW)
    starbench_cli_test(licences_libraw EXIT_CODE 0
        ARGS licences
        OPTIONS "-DSTDOUT_MATCHES=LibRaw: Copyright .*LibRaw LLC.*licences libraw.*GNU LGPL v2\\.1")
else()
    set_tests_properties(cli.licences PROPERTIES FAIL_REGULAR_EXPRESSION "LibRaw: Copyright")
endif()
string(CONCAT _licences_spectra
    "^Reference spectra .*doi:10\\.17909/t9-khb7-4049.*"
    "=== Reference spectra: CC-BY-4\\.0\\.txt.*Attribution 4\\.0 International")
starbench_cli_test(licences_component EXIT_CODE 0
    ARGS licences REFERENCE-SPECTRA
    OPTIONS "-DSTDOUT_MATCHES=${_licences_spectra}")
starbench_cli_test(licences_starbench EXIT_CODE 0
    ARGS licences starbench
    OPTIONS "-DSTDOUT_MATCHES=^ +GNU GENERAL PUBLIC LICENSE.*Version 3, 29 June 2007")
starbench_cli_test(licences_unknown EXIT_CODE 2
    ARGS licences no-such-component
    OPTIONS "-DSTDERR_MATCHES=no component is named 'no-such-component'")
# The copies of LZ4 and pugixml in libXISF's sources, with their own versions and libXISF's, when
# libXISF is built from them.
if(TARGET starbench_libxisf)
    starbench_cli_test(licences_bundled_lz4 EXIT_CODE 0
        ARGS licences lz4
        OPTIONS "-DSTDOUT_MATCHES=^LZ4 [0-9]+\\.[0-9]+\\.[0-9]+, as bundled with libXISF v?[0-9]")
    string(CONCAT _licences_pugixml
        "^pugixml [0-9]+\\.[0-9]+(\\.[0-9]+)?, as bundled with libXISF v?[0-9]")
    starbench_cli_test(licences_bundled_pugixml EXIT_CODE 0
        ARGS licences pugixml
        OPTIONS "-DSTDOUT_MATCHES=${_licences_pugixml}")
endif()

starbench_cli_test(describe_external EXIT_CODE 0
    ARGS describe siril_denoise
    OPTIONS "-DSTDOUT_MATCHES=It runs Siril, a separate program .*Starbench \\(not found\\)")

starbench_cli_test(processes_external_marks EXIT_CODE 0
    ARGS processes
    OPTIONS "-DSTDOUT_MATCHES=\\+ graxpert_denoising .*\\+ runs an external program")

# GPU devices. The processes with a GPU implementation run with --device gpu and their output is
# compared with the CPU output within the process's tolerance. Where there is no usable device the
# GPU runs and their comparisons are skipped, unless STARBENCH_REQUIRE_GPU=1 is set.
string(CONCAT _describe_gpu_output
    "It can run on a GPU device \\(apply --device gpu\\)\\. There every sample of the[\r\n ]+"
    "result differs from the CPU result by at most 5e-07")
starbench_cli_test(describe_gpu EXIT_CODE 0
    ARGS describe midtone_stretch
    OPTIONS "-DSTDOUT_MATCHES=${_describe_gpu_output}")

string(CONCAT _describe_gpu_exact_output
    "equals[\r\n ]+the[\r\n ]+CPU[\r\n ]+result[\r\n ]+bit[\r\n ]+for[\r\n ]+bit\\.")
starbench_cli_test(describe_gpu_exact EXIT_CODE 0
    ARGS describe curves
    OPTIONS "-DSTDOUT_MATCHES=${_describe_gpu_exact_output}")

starbench_cli_test(describe_cpu_only EXIT_CODE 0
    ARGS describe generalised_hyperbolic_stretch
    OPTIONS "-DSTDOUT_MATCHES=It runs on the CPU only\\.")

string(CONCAT _processes_gpu_marks_output
    "\\* arcsinh_stretch .*  generalised_hyperbolic_stretch .*\\* midtone_stretch .*"
    "\\* can also run on a GPU device")
starbench_cli_test(processes_gpu_marks EXIT_CODE 0
    ARGS processes
    OPTIONS "-DSTDOUT_MATCHES=${_processes_gpu_marks_output}")

add_executable(compare_cli_results compare_cli_results.cpp)
target_link_libraries(compare_cli_results PRIVATE starbench::engine)
starbench_target_warnings(compare_cli_results)
starbench_target_exact_arithmetic(compare_cli_results)

# starbench_cli_gpu_test(<name> <process> <CPU output fixture> <CPU output> <argument>...): applies
# the process with --device gpu and the given arguments to the fixture input, then compares the
# result with the CPU output.
function(starbench_cli_gpu_test name process cpu_fixture cpu_output)
    set(_output "${_cli_dir}/${name}.fits")
    starbench_cli_test(${name} EXIT_CODE 0
        ARGS apply ${process} "${_cli_dir}/input.fits" "${_output}" ${ARGN} --device gpu
        OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_output}" -DNEEDS_GPU=ON)
    set_tests_properties(cli.${name} PROPERTIES
        FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_${name}
        SKIP_REGULAR_EXPRESSION "GPU test skipped")
    add_test(NAME cli.${name}_result
        COMMAND compare_cli_results ${process} "${cpu_output}" "${_output}")
    set_tests_properties(cli.${name}_result PROPERTIES
        FIXTURES_REQUIRED "${cpu_fixture};cli_${name}"
        SKIP_REGULAR_EXPRESSION "GPU test skipped")
endfunction()

starbench_cli_gpu_test(apply_gpu midtone_stretch cli_stretched "${_cli_dir}/stretched.fits"
    --black-point 0.1 --midtone 0.25 --white-point 0.8)

starbench_cli_test(apply_auto EXIT_CODE 0
    ARGS apply auto_stretch "${_cli_dir}/input.fits" "${_cli_dir}/auto.fits"
        --background-target 0.5 --link-channels false
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_auto PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_auto)
starbench_cli_gpu_test(apply_auto_gpu auto_stretch cli_auto "${_cli_dir}/auto.fits"
    --background-target 0.5 --link-channels false)

starbench_cli_test(apply_invert EXIT_CODE 0
    ARGS apply invert "${_cli_dir}/input.fits" "${_cli_dir}/inverted.fits"
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_invert PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_inverted)
starbench_cli_gpu_test(apply_invert_gpu invert cli_inverted "${_cli_dir}/inverted.fits")

# The fast variant of Masked Stretch, asked for with --gpu-accuracy fast: within its own
# tolerance of the CPU result. Without the option the GPU gives the CPU's result (above).
starbench_cli_test(apply_masked EXIT_CODE 0
    ARGS apply masked_stretch "${_cli_dir}/input.fits" "${_cli_dir}/masked.fits" --steps 300
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_masked PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_masked)
starbench_cli_gpu_test(apply_masked_gpu masked_stretch cli_masked "${_cli_dir}/masked.fits"
    --steps 300)
starbench_cli_test(apply_masked_fast EXIT_CODE 0
    ARGS apply masked_stretch "${_cli_dir}/input.fits" "${_cli_dir}/masked_fast.fits"
        --steps 300 --device gpu --gpu-accuracy fast
    OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/masked_fast.fits" -DNEEDS_GPU=ON)
set_tests_properties(cli.apply_masked_fast PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_masked_fast
    SKIP_REGULAR_EXPRESSION "GPU test skipped")
add_test(NAME cli.apply_masked_fast_result
    COMMAND compare_cli_results masked_stretch:fast "${_cli_dir}/masked.fits"
        "${_cli_dir}/masked_fast.fits")
set_tests_properties(cli.apply_masked_fast_result PROPERTIES
    FIXTURES_REQUIRED "cli_masked;cli_masked_fast"
    SKIP_REGULAR_EXPRESSION "GPU test skipped")
starbench_cli_test(apply_fast_needs_device EXIT_CODE 2
    ARGS apply masked_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --gpu-accuracy fast
    OPTIONS "-DSTDERR_MATCHES=--gpu-accuracy fast needs a GPU device \\(--device gpu\\)"
        -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/never.fits")
set_tests_properties(cli.apply_fast_needs_device PROPERTIES FIXTURES_REQUIRED cli_input)
string(CONCAT _describe_fast_output
    "It[\r\n ]+has[\r\n ]+a[\r\n ]+fast[\r\n ]+variant[\r\n ]+for[\r\n ]+a[\r\n ]+GPU[\r\n ]+"
    "device[\r\n ]+\\(apply[\r\n ]+--device[\r\n ]+gpu[\r\n ]+--gpu-accuracy[\r\n ]+fast\\),"
    "[\r\n ]+in[\r\n ]+32-bit[\r\n ]+floating[\r\n ]+point:.*[\r\n ]+by[\r\n ]+at[\r\n ]+"
    "most[\r\n ]+0\\.0001\\.")
starbench_cli_test(describe_fast EXIT_CODE 0
    ARGS describe masked_stretch
    OPTIONS "-DSTDOUT_MATCHES=${_describe_fast_output}")

# A process that changes the size: the output has the size of the rectangle; a rectangle beyond
# the image is refused with the image size, and no output is written.
starbench_cli_test(apply_crop EXIT_CODE 0
    ARGS apply crop "${_cli_dir}/input.fits" "${_cli_dir}/cropped.fits"
        --left 2 --top 1 --width 4 --height 3
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_crop PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_cropped)

starbench_cli_test(info_cropped EXIT_CODE 0
    ARGS info "${_cli_dir}/cropped.fits"
    OPTIONS "-DSTDOUT_MATCHES=width: +4.*height: +3.*channels: +3")
set_tests_properties(cli.info_cropped PROPERTIES FIXTURES_REQUIRED cli_cropped)

string(CONCAT _crop_outside_output
    "Crop: the image is 7 x 5 pixels, but Left 5 plus Width 3 is 8, beyond its right edge\\. "
    "From Left 5 the width can be at most 2\\.")
starbench_cli_test(apply_crop_outside EXIT_CODE 1
    ARGS apply crop "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --left 5 --width 3
    OPTIONS "-DSTDERR_MATCHES=${_crop_outside_output}"
        -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/never.fits")
set_tests_properties(cli.apply_crop_outside PROPERTIES FIXTURES_REQUIRED cli_input)

# Point lists and texts: described with their form and examples, read from one argument each,
# and refused with the engine's message. (A ';' cannot be written in these test arguments, so
# applying lists of several points is tested through the Python tests, which run the program.)
string(CONCAT _describe_curves_output
    "The result is not linear.*--points <point_list>[^a-z]+RGB, every channel alike "
    "\\(points\\)\\. List of 2 to 16 points, each written[^a-z]+x,y.*example: 0,0. 0\\.25,0\\.18")
starbench_cli_test(describe_curves EXIT_CODE 0
    ARGS describe curves
    OPTIONS "-DSTDOUT_MATCHES=${_describe_curves_output}")

# Curves: a list per target, and Akima the default curve shape, said where the default is named.
string(CONCAT _describe_curves_targets_output
    "--points-relative-chroma <point_list>[^a-z]+Relative chroma.*--interpolation <choice>"
    "[^a-z]+Curve shape \\(interpolation\\)\\. One of the options below, default akima\\."
    "[^a-z]+How the curves run between their points, one shape for all: Akima "
    "\\(the[^a-z]+default\\)")
starbench_cli_test(describe_curves_targets EXIT_CODE 0
    ARGS describe curves
    OPTIONS "-DSTDOUT_MATCHES=${_describe_curves_targets_output}")
starbench_cli_test(apply_curves_target_one_point EXIT_CODE 2
    ARGS apply curves "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --points-relative-chroma 0.5,0.5
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: --points-relative-chroma: the list has 1 point"
        -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_curves_target_one_point PROPERTIES FIXTURES_REQUIRED cli_input)

string(CONCAT _describe_pixel_math_output
    "The result is not linear.*--expression <text>[^a-z]+Expression \\(expression\\)\\. Text of "
    "at most 4000 bytes, default 'v'\\..*example: max\\(0, v - 0\\.01\\) \\* 1\\.2")
starbench_cli_test(describe_pixel_math EXIT_CODE 0
    ARGS describe pixel_math
    OPTIONS "-DSTDOUT_MATCHES=${_describe_pixel_math_output}")

starbench_cli_test(describe_selection EXIT_CODE 0
    ARGS describe star_selection
    OPTIONS "-DSTDOUT_MATCHES=The result is not linear.*It makes a selection: the result is a")

starbench_cli_test(apply_pixel_math EXIT_CODE 0
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/pixel_math.fits"
        --expression "if(x < 3, max(0, v - 0.01) * 1.2, by_channel(r, g, b))"
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_pixel_math PROPERTIES FIXTURES_REQUIRED cli_input)

string(CONCAT _pixel_math_mistake_output
    "^starbench-cli: The expression has a mistake at character 3: a single '=' is not an "
    "operator. write == to compare\\.")
starbench_cli_test(apply_pixel_math_mistake EXIT_CODE 2
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --expression "v = 1"
    OPTIONS "-DSTDERR_MATCHES=${_pixel_math_mistake_output}" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_pixel_math_mistake PROPERTIES FIXTURES_REQUIRED cli_input)

# Pixel Math reads the files that image("...") names, as the linear fit reads its reference: the
# same samples, the missing file and a file of another size.
starbench_cli_test(apply_pixel_math_images EXIT_CODE 0
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/pixel_math_images.fits"
        --expression "(v + image(\"${_cli_dir}/converted_float.fits\")) / 2"
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_pixel_math_images PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float")

starbench_cli_test(apply_pixel_math_missing_image EXIT_CODE 1
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --expression "v - image(\"${_cli_dir}/missing.fits\")"
    OPTIONS "-DSTDERR_MATCHES=missing\\.fits: the file does not exist" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_pixel_math_missing_image PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(apply_pixel_math_other_size EXIT_CODE 1
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
        --expression "v - image(\"${_cli_dir}/mosaic.fits\")"
    OPTIONS "-DSTDERR_MATCHES=Pixel Math: the image .*mosaic\\.fits is 16 x 12 pixels, and the"
            -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_pixel_math_other_size PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_mosaic")

# A floating-point file in data numbers is opened scaled to 0 to 1, with a note; kept as stored,
# the stretches refuse it.
starbench_cli_test(data_numbers_prepare EXIT_CODE 0
    ARGS apply pixel_math "${_cli_dir}/input.fits" "${_cli_dir}/counts.fits"
        --expression "v * 65535 + 2"
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.data_numbers_prepare PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_counts)
string(CONCAT _data_numbers_note
    "^starbench-cli: note: .*counts\\.fits stored its samples as data numbers \\(median [0-9]+\\); "
    "they were divided by 65535 to the range 0 to 1\\. Give --as-stored")
starbench_cli_test(data_numbers_scaled EXIT_CODE 0
    ARGS apply arcsinh_stretch "${_cli_dir}/counts.fits" "${_cli_dir}/counts_stretched.fits"
    OPTIONS "-DSTDERR_MATCHES=${_data_numbers_note}" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.data_numbers_scaled PROPERTIES FIXTURES_REQUIRED cli_counts)
string(CONCAT _data_numbers_refusal
    "Arcsinh Stretch: the red channel \\(median [0-9.e+]+\\) is at or above 1, the brightness "
    "of white")
starbench_cli_test(data_numbers_as_stored EXIT_CODE 1
    ARGS apply arcsinh_stretch "${_cli_dir}/counts.fits" "${_cli_dir}/never.fits" --as-stored
    OPTIONS "-DSTDERR_MATCHES=${_data_numbers_refusal}"
        -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/never.fits")
set_tests_properties(cli.data_numbers_as_stored PROPERTIES FIXTURES_REQUIRED cli_counts)

starbench_cli_test(apply_curves_one_point EXIT_CODE 2
    ARGS apply curves "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --points 0.5,0.5
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: --points: the list has 1 point. it needs at least 2"
        -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_curves_one_point PROPERTIES FIXTURES_REQUIRED cli_input)

string(CONCAT _apply_gpu_cpu_only_output
    "^starbench-cli: note: generalised_hyperbolic_stretch has no GPU implementation; "
    "it runs on the CPU\\.")
starbench_cli_test(apply_gpu_cpu_only EXIT_CODE 0
    ARGS apply generalised_hyperbolic_stretch "${_cli_dir}/input.fits" "${_cli_dir}/hyperbolic.fits"
        --device gpu
    OPTIONS
        "-DSTDERR_MATCHES=${_apply_gpu_cpu_only_output}"
        -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_gpu_cpu_only PROPERTIES FIXTURES_REQUIRED cli_input)

# Fails with or without devices: there is no device 99, or none at all.
string(CONCAT _no_such_device_output
    "^starbench-cli: (There is no GPU device with index 99;|no GPU device can be used\\.).*"
    "Run 'starbench-cli devices' to see the GPU devices, or use --device cpu\\.")
starbench_cli_test(apply_gpu_no_such_device EXIT_CODE 1
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --device gpu:99
    OPTIONS "-DSTDERR_MATCHES=${_no_such_device_output}"
        -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/never.fits")
set_tests_properties(cli.apply_gpu_no_such_device PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(apply_unknown_device EXIT_CODE 2
    ARGS apply midtone_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits" --device tpu
    OPTIONS "-DSTDERR_MATCHES=unknown device 'tpu' \\(use cpu, gpu or gpu:<index>\\)"
        -DSTDOUT_EMPTY=ON)

# Optional formats: a round trip through the format when it is built in (FITS fixture to the
# format, info on the result, back to FITS, info on that), a clear error when it is not.
foreach(_format IN ITEMS XISF TIFF)
    if(_format STREQUAL "XISF")
        set(_extension xisf)
    else()
        set(_extension tif)
    endif()
    string(TOLOWER "${_format}" _name)
    if(STARBENCH_WITH_${_format})
        starbench_cli_test(convert_to_${_name} EXIT_CODE 0
            ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/converted.${_extension}"
                --samples u16
            OPTIONS -DSTDOUT_EMPTY=ON)
        set_tests_properties(cli.convert_to_${_name} PROPERTIES
            FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_${_name})

        string(CONCAT _format_output "^format: +${_format}.*width: +7.*height: +5.*channels: +3"
            ".*samples: +u16")
        starbench_cli_test(info_${_name} EXIT_CODE 0
            ARGS info "${_cli_dir}/converted.${_extension}"
            OPTIONS "-DSTDOUT_MATCHES=${_format_output}")
        set_tests_properties(cli.info_${_name} PROPERTIES FIXTURES_REQUIRED cli_${_name})

        starbench_cli_test(convert_${_name}_to_fits EXIT_CODE 0
            ARGS convert "${_cli_dir}/converted.${_extension}"
                "${_cli_dir}/from_${_name}.fits" --samples u16
            OPTIONS -DSTDOUT_EMPTY=ON)
        set_tests_properties(cli.convert_${_name}_to_fits PROPERTIES
            FIXTURES_REQUIRED cli_${_name} FIXTURES_SETUP cli_from_${_name})

        starbench_cli_test(info_from_${_name} EXIT_CODE 0
            ARGS info "${_cli_dir}/from_${_name}.fits"
            OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*channels: +3.*samples: +u16")
        set_tests_properties(cli.info_from_${_name} PROPERTIES
            FIXTURES_REQUIRED cli_from_${_name})
    else()
        starbench_cli_test(convert_to_${_name}_not_built_in EXIT_CODE 1
            ARGS convert "${_cli_dir}/input.fits" "${_cli_dir}/never.${_name}"
            OPTIONS "-DSTDERR_MATCHES=built without ${_format} support" -DSTDERR_ONE_LINE=ON)
        set_tests_properties(cli.convert_to_${_name}_not_built_in PROPERTIES
            FIXTURES_REQUIRED cli_input)
    endif()
endforeach()

# Combining frames into a master and calibrating with it. The frames are the fixture and its
# conversions (the same pixels as 16-bit, 8-bit and floating-point samples), one of them read from
# a list file with a comment, an empty line and spaces around the name.
file(WRITE "${_cli_dir}/frames.txt" "# frames\n\n  ${_cli_dir}/converted.fit  \n")
set(_cli_frames "${_cli_dir}/input.fits" "${_cli_dir}/converted_float.fits")

starbench_cli_test(combine_help EXIT_CODE 0
    ARGS combine --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli combine <output> <frame>\\.\\.\\.")

string(CONCAT _combine_output
    "^frames: +3\nrejection: +min_max \\(low 1, high 1\\)\nnormalisation: +none\n"
    "strips: +1 of up to 5 rows\nrejected: +red: low 35 \\(33\\.3%\\), high 35 \\(33\\.3%\\)\n"
    ".*frame +median +noise +scale +rejected low +rejected high +file\n1 +")
starbench_cli_test(combine EXIT_CODE 0
    ARGS combine "${_cli_dir}/master.fits" ${_cli_frames} --list "${_cli_dir}/frames.txt"
        --memory 1 --threads 2 --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_combine_output}" "-DREMOVE_FIRST=${_cli_dir}/master.fits")
set_tests_properties(cli.combine PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted;cli_converted_float" FIXTURES_SETUP cli_master)

# The same on the GPU device: the same master, bit for bit (compare_cli_results is defined with
# the GPU tests of apply below).
starbench_cli_test(combine_gpu EXIT_CODE 0
    ARGS combine "${_cli_dir}/master_gpu.fits" ${_cli_frames} --list "${_cli_dir}/frames.txt"
        --memory 1 --threads 2 --device gpu --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=\ndevice: +[^\n]+, [1-5] of 5 rows \\(the others on the CPU\\)"
        "-DREMOVE_FIRST=${_cli_dir}/master_gpu.fits" -DNEEDS_GPU=ON)
set_tests_properties(cli.combine_gpu PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted;cli_converted_float" FIXTURES_SETUP cli_master_gpu
    SKIP_REGULAR_EXPRESSION "GPU test skipped")
add_test(NAME cli.combine_gpu_result
    COMMAND compare_cli_results combine "${_cli_dir}/master.fits" "${_cli_dir}/master_gpu.fits")
set_tests_properties(cli.combine_gpu_result PROPERTIES
    FIXTURES_REQUIRED "cli_master;cli_master_gpu" SKIP_REGULAR_EXPRESSION "GPU test skipped")

starbench_cli_test(info_master EXIT_CODE 0
    ARGS info "${_cli_dir}/master.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +7.*height: +5.*channels: +3.*samples: +f32")
set_tests_properties(cli.info_master PROPERTIES FIXTURES_REQUIRED cli_master)

starbench_cli_test(combine_existing_output EXIT_CODE 1
    ARGS combine "${_cli_dir}/master.fits" ${_cli_frames} --quiet
    OPTIONS "-DSTDERR_MATCHES=master\\.fits: the file exists already; use --overwrite"
        -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.combine_existing_output PROPERTIES FIXTURES_REQUIRED cli_master)

starbench_cli_test(combine_output_is_a_frame EXIT_CODE 2
    ARGS combine "${_cli_dir}/input.fits" ${_cli_frames} --overwrite
    OPTIONS "-DSTDERR_MATCHES=input\\.fits is one of the frames" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.combine_output_is_a_frame PROPERTIES FIXTURES_REQUIRED cli_input)

# Nor is it the master that is subtracted.
starbench_cli_test(combine_output_is_subtracted EXIT_CODE 2
    ARGS combine "${_cli_dir}/master.fits" ${_cli_frames} --subtract "${_cli_dir}/master.fits"
        --overwrite --quiet
    OPTIONS "-DSTDERR_MATCHES=master\\.fits would be written over the input .*master\\.fits"
        -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.combine_output_is_subtracted PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float;cli_master")

starbench_cli_test(combine_different_sizes EXIT_CODE 1
    ARGS combine "${_cli_dir}/never.fits" "${_cli_dir}/input.fits" "${_cli_dir}/cropped.fits"
        --quiet
    OPTIONS "-DSTDERR_MATCHES=the frames differ in size: .*cropped\\.fits is 4 x 3 pixels"
        -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/never.fits")
set_tests_properties(cli.combine_different_sizes PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_cropped")

foreach(_case IN ITEMS
        "unknown_rejection|--rejection|median|unknown value 'median' of --rejection"
        "unknown_normalisation|--normalisation|scale|unknown value 'scale' of --normalisation"
        "zero_sigma|--sigma-high|0|--sigma-low and --sigma-high take numbers above 0"
        "negative_percentile|--percentile-low|-0.5|--percentile-high take numbers of 0 or more"
        "sigma_not_a_number|--sigma-low|3,5|--sigma-low takes a number"
        "zero_memory|--memory|0|--memory takes a number of MiB, 1 or more"
        "bad_threads|--threads|two|--threads takes a whole number")
    string(REPLACE "|" ";" _case "${_case}")
    list(GET _case 0 _name)
    list(GET _case 1 _option)
    list(GET _case 2 _value)
    list(GET _case 3 _message)
    starbench_cli_test(combine_${_name} EXIT_CODE 2
        ARGS combine "${_cli_dir}/never.fits" ${_cli_frames} ${_option} ${_value}
        OPTIONS "-DSTDERR_MATCHES=${_message}" -DSTDOUT_EMPTY=ON)
endforeach()

# Percentile clipping with limits of its own: the report names them.
starbench_cli_test(combine_percentile EXIT_CODE 0
    ARGS combine "${_cli_dir}/master_percentile.fits" ${_cli_frames} --rejection
        percentile_clipping --percentile-low 0.05 --percentile-high 0.02 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nrejection: +percentile_clipping \\(low 0\\.05, high 0\\.02\\)\n"
        "-DREMOVE_FIRST=${_cli_dir}/master_percentile.fits")
set_tests_properties(cli.combine_percentile PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float")

starbench_cli_test(combine_option_twice EXIT_CODE 2
    ARGS combine "${_cli_dir}/never.fits" ${_cli_frames} --memory 5 --memory 6
    OPTIONS "-DSTDERR_MATCHES=option '--memory' is given more than once" -DSTDOUT_EMPTY=ON)

starbench_cli_test(combine_without_frames EXIT_CODE 2
    ARGS combine "${_cli_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=no frames are given" -DSTDOUT_EMPTY=ON)

starbench_cli_test(combine_unknown_output_format EXIT_CODE 2
    ARGS combine "${_cli_dir}/never.png" ${_cli_frames}
    OPTIONS "-DSTDERR_MATCHES=cannot tell the format of the output" -DSTDOUT_EMPTY=ON)

starbench_cli_test(combine_missing_list EXIT_CODE 1
    ARGS combine "${_cli_dir}/never.fits" --list "${_cli_dir}/missing.txt"
    OPTIONS "-DSTDERR_MATCHES=missing\\.txt: cannot read the list of frames"
        -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)

# Integrating frames: the same fixtures, with min/max rejection (three frames), the rejection maps
# and the per-frame table; then mistakes in the options.
starbench_cli_test(integrate_help EXIT_CODE 0
    ARGS integrate --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli integrate <output> <frame>\\.\\.\\.")

string(CONCAT _integrate_output
    "^frames: +3 of 3 combined\nreference: +1 \\(input\\.fits\\)\ncombination: +median\n"
    "normalisation: +none, rejection none, scale biweight_midvariance\nweights: +none\n"
    "rejection: +min_max \\(low 1, high 1\\)\nstrips: +1 of up to 5 rows\n"
    "rejected: +red: low 35 \\(33\\.3%\\), high 35 \\(33\\.3%\\), range 0, all rejected 0 pixels\n"
    ".*frame +location +scale +noise +weight +rejected low +rejected high +file\n1\\* +")
starbench_cli_test(integrate EXIT_CODE 0
    ARGS integrate "${_cli_dir}/stack.fits" ${_cli_frames} --list "${_cli_dir}/frames.txt"
        --combination median --normalisation none --rejection-normalisation none
        --scale biweight_midvariance --weights none --rejection min_max --range-low off --maps
        --memory 1 --threads 2 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_integrate_output}")
set_tests_properties(cli.integrate PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted;cli_converted_float" FIXTURES_SETUP cli_stack)

# The same on the GPU device: the same result and maps, bit for bit (compare_cli_results is
# defined with the GPU tests of apply below).
starbench_cli_test(integrate_gpu EXIT_CODE 0
    ARGS integrate "${_cli_dir}/stack_gpu.fits" ${_cli_frames} --list "${_cli_dir}/frames.txt"
        --combination median --normalisation none --rejection-normalisation none
        --scale biweight_midvariance --weights none --rejection min_max --range-low off --maps
        --memory 1 --threads 2 --device gpu --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=\ndevice: +[^\n]+, [1-5] of 5 rows \\(the others on the CPU\\)"
        "-DREMOVE_FIRST=${_cli_dir}/stack_gpu.fits" -DNEEDS_GPU=ON)
set_tests_properties(cli.integrate_gpu PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted;cli_converted_float" FIXTURES_SETUP cli_stack_gpu
    SKIP_REGULAR_EXPRESSION "GPU test skipped")
foreach(_suffix IN ITEMS "" _rejection_low _rejection_high)
    add_test(NAME cli.integrate_gpu_result${_suffix}
        COMMAND compare_cli_results integrate "${_cli_dir}/stack${_suffix}.fits"
            "${_cli_dir}/stack_gpu${_suffix}.fits")
    set_tests_properties(cli.integrate_gpu_result${_suffix} PROPERTIES
        FIXTURES_REQUIRED "cli_stack;cli_stack_gpu" SKIP_REGULAR_EXPRESSION "GPU test skipped")
endforeach()

starbench_cli_test(info_stack_rejection_map EXIT_CODE 0
    ARGS info "${_cli_dir}/stack_rejection_high.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +7.*height: +5.*channels: +3.*samples: +f32")
set_tests_properties(cli.info_stack_rejection_map PROPERTIES FIXTURES_REQUIRED cli_stack)

starbench_cli_test(integrate_region EXIT_CODE 0
    ARGS integrate "${_cli_dir}/stack_region.fits" ${_cli_frames} --weights none
        --region 1,2,4,3 --reference best --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=^frames: +2 of 2 combined\nreference: +1 ")
set_tests_properties(cli.integrate_region PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float" FIXTURES_SETUP cli_stack_region)

starbench_cli_test(info_stack_region EXIT_CODE 0
    ARGS info "${_cli_dir}/stack_region.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +4.*height: +3.*channels: +3")
set_tests_properties(cli.info_stack_region PROPERTIES FIXTURES_REQUIRED cli_stack_region)

# The area all frames cover: frames with data everywhere (with the range rejection off, which
# would leave out a sample of 0 at the edge) cover the whole stack, which the header records;
# crop --common-area takes the record, and refuses another process.
string(CONCAT _integrate_area_output
    "\ncommon area: +7 x 5 pixels from 0, 0 \\(100 % of the stack\\), 2 of 2 frames at every "
    "pixel; cropped to it\n")
starbench_cli_test(integrate_common_area EXIT_CODE 0
    ARGS integrate "${_cli_dir}/stack_area.fits" ${_cli_frames} --weights none
        --range-low off --common-area-share 1 --crop-to-common-area --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_integrate_area_output}")
set_tests_properties(cli.integrate_common_area PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float" FIXTURES_SETUP cli_stack_area)

string(CONCAT _crop_area_output
    "^crop: the area all frames cover, as the header records it \\(2 of 2 frames at every "
    "pixel\\): 7 x 5 pixels from 0, 0\n$")
starbench_cli_test(apply_crop_common_area EXIT_CODE 0
    ARGS apply crop "${_cli_dir}/stack_area.fits" "${_cli_dir}/stack_area_cropped.fits"
        --common-area
    OPTIONS "-DSTDERR_MATCHES=${_crop_area_output}" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_crop_common_area PROPERTIES FIXTURES_REQUIRED cli_stack_area)

starbench_cli_test(apply_common_area_not_crop EXIT_CODE 2
    ARGS apply rotate "${_cli_dir}/stack_area.fits" "${_cli_dir}/never.fits" --common-area
    OPTIONS "-DSTDERR_MATCHES=--common-area is an option of crop only" -DSTDOUT_EMPTY=ON)

foreach(_case IN ITEMS
        "unknown_rejection|--rejection|automatic|unknown value 'automatic' of --rejection"
        "unknown_combination|--combination|mean|unknown value 'mean' of --combination"
        "unknown_scale|--scale|qn|unknown value 'qn' of --scale"
        "zero_reference|--reference|0|--reference takes the number of a frame"
        "bad_region|--region|1,2,3|--region takes x,y,width,height"
        "region_outside|--region|5,0,4,4|region: the rectangle at 5, 0 of 4 x 4 pixels"
        "zero_sigma|--sigma-low|0|sigma_low: 0 is not a positive number"
        "minimum_weight|--minimum-weight|1|minimum_weight: 1 is not from 0 to below 1"
        "unknown_overshoot|--weight-overshoot|cap|unknown value 'cap' of --weight-overshoot"
        "overshoot_limit|--overshoot-limit|1|weight_overshoot_limit"
        "unknown_device|--device|gpu:x|unknown device 'gpu:x'"
        "large_scale_side|--large-scale|sideways|--large-scale expects low, high or both"
        "large_scale_layers|--large-scale-layers|1,x|--large-scale-layers expects whole numbers"
        "large_scale_range|--large-scale-layers|7|large_scale_low_layers")
    string(REPLACE "|" ";" _case "${_case}")
    list(GET _case 0 _name)
    list(GET _case 1 _option)
    list(GET _case 2 _value)
    list(GET _case 3 _message)
    starbench_cli_test(integrate_${_name} EXIT_CODE 2
        ARGS integrate "${_cli_dir}/never.fits" ${_cli_frames} --weights none ${_option} ${_value}
            --quiet
        OPTIONS "-DSTDERR_MATCHES=${_message}" -DSTDOUT_EMPTY=ON)
    set_tests_properties(cli.integrate_${_name} PROPERTIES
        FIXTURES_REQUIRED "cli_input;cli_converted_float")
endforeach()

# The protection against weights that overshoot: two frames are too few for it, so both count.
string(CONCAT _integrate_overshoot_output
    "^frames: +2 of 2 combined\n.*\nweights: +noise, overshoot above 5 x the upper quartile: "
    "leave_out\n")
starbench_cli_test(integrate_weight_overshoot EXIT_CODE 0
    ARGS integrate "${_cli_dir}/stack_overshoot.fits" ${_cli_frames} --weight-overshoot leave_out
        --overshoot-limit 5 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_integrate_overshoot_output}")
set_tests_properties(cli.integrate_weight_overshoot PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float")

starbench_cli_test(integrate_existing_map EXIT_CODE 1
    ARGS integrate "${_cli_dir}/stack.fits" ${_cli_frames} --maps --quiet
    OPTIONS "-DSTDERR_MATCHES=stack\\.fits: the file exists already; use --overwrite"
        -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.integrate_existing_map PROPERTIES FIXTURES_REQUIRED cli_stack)

# Integration, which the program lists among its processes, works on frames, not on an image:
# no process to apply.
starbench_cli_test(apply_integration EXIT_CODE 2
    ARGS apply integration "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=unknown process 'integration'" -DSTDOUT_EMPTY=ON)

# Display Stretch, which the program lists among its processes, changes how a window shows an
# image, not the image: no process to apply.
starbench_cli_test(apply_display_stretch EXIT_CODE 2
    ARGS apply display_stretch "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=unknown process 'display_stretch'" -DSTDOUT_EMPTY=ON)

starbench_cli_test(calibrate_help EXIT_CODE 0
    ARGS calibrate --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli calibrate <output-folder> <frame>\\.\\.\\.")

string(CONCAT _calibrate_output
    "^calibrated +[^\n]*input\\.fits -> [^\n]*input_calibrated\\.fits "
    "\\(pedestal 6554 DN\\) \\(noise [^\n]*\\)\n"
    "1 of 1 frames calibrated\n$")
starbench_cli_test(calibrate EXIT_CODE 0
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/master.fits" --pedestal 6554 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_calibrate_output}")
set_tests_properties(cli.calibrate PROPERTIES
    FIXTURES_REQUIRED cli_master FIXTURES_SETUP cli_calibrated)

starbench_cli_test(info_calibrated EXIT_CODE 0
    ARGS info "${_cli_dir}/calibrated/input_calibrated.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*channels: +3.*samples: +f32")
set_tests_properties(cli.info_calibrated PROPERTIES FIXTURES_REQUIRED cli_calibrated)

# A frame that fails does not stop the others; the exit code says that not all were calibrated.
string(CONCAT _calibrate_failed_output
    "^failed +[^\n]*cropped\\.fits: [^\n]*cropped\\.fits is 4 x 3 pixels[^\n]*\n"
    "calibrated +[^\n]*input\\.fits -> [^\n]*\n1 of 2 frames calibrated\n$")
starbench_cli_test(calibrate_failed_frame EXIT_CODE 3
    ARGS calibrate "${_cli_dir}/calibrated_mixed" "${_cli_dir}/cropped.fits"
        "${_cli_dir}/input.fits" --bias "${_cli_dir}/master.fits" --overwrite --quiet
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: 1 of 2 frames were not calibrated\n$"
        "-DSTDOUT_MATCHES=${_calibrate_failed_output}")
set_tests_properties(cli.calibrate_failed_frame PROPERTIES
    FIXTURES_REQUIRED "cli_master;cli_cropped")

# The defects of the series count for each frame too; one frame alone has none.
string(CONCAT _calibrate_series_output
    "^calibrated +[^\n]*input_series\\.fits [^\n]*\\(defects: 0 hot, 0 cold, 0 from the series, "
    "0 found, 0 replaced, 0 without neighbours, 0 of the series kept in stars\\)")
starbench_cli_test(calibrate_series_defects EXIT_CODE 0
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/master.fits" --series-defects --suffix _series --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_calibrate_series_output}")
set_tests_properties(cli.calibrate_series_defects PROPERTIES FIXTURES_REQUIRED cli_master)

# Overscan alone, as for the frames of a master bias: 7 x 5 pixels cut to 6 x 5, and the
# corrected frame combines into a master.
starbench_cli_test(calibrate_overscan_alone EXIT_CODE 0
    ARGS calibrate "${_cli_dir}/overscan_only" "${_cli_dir}/input.fits"
        --overscan "1,0,6,5\; 0,0,1,5 > 1,0,6,5" --no-clip --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=1 of 1 frames calibrated\n$")
set_tests_properties(cli.calibrate_overscan_alone PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_overscan_only)
starbench_cli_test(calibrate_overscan_alone_size EXIT_CODE 0
    ARGS info "${_cli_dir}/overscan_only/input_calibrated.fits"
    OPTIONS "-DSTDOUT_MATCHES=width: +6.*height: +5.*channels: +3")
set_tests_properties(cli.calibrate_overscan_alone_size PROPERTIES
    FIXTURES_REQUIRED cli_overscan_only)
starbench_cli_test(combine_overscan_corrected EXIT_CODE 0
    ARGS combine "${_cli_dir}/overscan_master.fits"
        "${_cli_dir}/overscan_only/input_calibrated.fits"
        "${_cli_dir}/overscan_only/input_calibrated.fits"
        "${_cli_dir}/overscan_only/input_calibrated.fits" --overwrite --quiet)
set_tests_properties(cli.combine_overscan_corrected PROPERTIES
    FIXTURES_REQUIRED cli_overscan_only)

starbench_cli_test(calibrate_refuses_existing EXIT_CODE 3
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/master.fits" --quiet
    OPTIONS "-DSTDOUT_MATCHES=failed +[^\n]*input\\.fits: [^\n]*exists already")
set_tests_properties(cli.calibrate_refuses_existing PROPERTIES FIXTURES_REQUIRED cli_calibrated)

starbench_cli_test(calibrate_keeps_existing EXIT_CODE 0
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/master.fits" --existing skip --quiet
    OPTIONS "-DSTDOUT_MATCHES=1 existing results kept")
set_tests_properties(cli.calibrate_keeps_existing PROPERTIES FIXTURES_REQUIRED cli_calibrated)

starbench_cli_test(calibrate_existing_and_overwrite EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/master.fits" --existing skip --overwrite
    OPTIONS "-DSTDERR_MATCHES=give --existing or --overwrite, not both" -DSTDOUT_EMPTY=ON)

starbench_cli_test(calibrate_unknown_existing EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/master.fits" --existing keep
    OPTIONS "-DSTDERR_MATCHES=unknown value 'keep' of --existing \\(use fail, replace or skip\\)"
        -DSTDOUT_EMPTY=ON)

starbench_cli_test(calibrate_without_masters EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
    OPTIONS "-DSTDERR_MATCHES=give at least one of --bias, --dark, --flat and --overscan" -DSTDOUT_EMPTY=ON)

starbench_cli_test(calibrate_scale_without_dark EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/input.fits" --scale-dark
    OPTIONS "-DSTDERR_MATCHES=scaling the dark by the exposure time needs a master dark"
        -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.calibrate_scale_without_dark PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(calibrate_missing_master EXIT_CODE 1
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --dark "${_cli_dir}/missing.fits"
    OPTIONS "-DSTDERR_MATCHES=missing\\.fits" -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.calibrate_missing_master PROPERTIES FIXTURES_REQUIRED cli_input)

# An automatic pedestal and 16-bit integer results.
starbench_cli_test(calibrate_integer EXIT_CODE 0
    ARGS calibrate "${_cli_dir}/calibrated_integer" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/master.fits" --pedestal automatic --sample-format uint16
        --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=input_calibrated\\.fits[^\n]*\n1 of 1 frames calibrated\n$")
set_tests_properties(cli.calibrate_integer PROPERTIES
    FIXTURES_REQUIRED cli_master FIXTURES_SETUP cli_calibrated_integer)

starbench_cli_test(info_calibrated_integer EXIT_CODE 0
    ARGS info "${_cli_dir}/calibrated_integer/input_calibrated.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*samples: +u16")
set_tests_properties(cli.info_calibrated_integer PROPERTIES
    FIXTURES_REQUIRED cli_calibrated_integer)

starbench_cli_test(calibrate_limit_without_automatic EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/input.fits" --pedestal 5 --pedestal-limit 0.01
    OPTIONS "-DSTDERR_MATCHES=--pedestal-limit needs --pedestal automatic" -DSTDOUT_EMPTY=ON)

starbench_cli_test(calibrate_unknown_sample_format EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/input.fits" --sample-format float64
    OPTIONS "-DSTDERR_MATCHES=float64" -DSTDOUT_EMPTY=ON)

starbench_cli_test(calibrate_unknown_format EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated" "${_cli_dir}/input.fits"
        --bias "${_cli_dir}/input.fits" --format tiff
    OPTIONS "-DSTDERR_MATCHES=unknown value 'tiff' of --format \\(use fits or xisf\\)"
        -DSTDOUT_EMPTY=ON)

# Cosmetic correction and debayering of a raw colour frame (make_cli_test_image --mosaic): the
# hot pixel is found and replaced, the corrected frame is debayered, and frames that are not
# mosaics fail with a message.
add_test(NAME cli.prepare_mosaic COMMAND make_cli_test_image "${_cli_dir}/mosaic.fits" --mosaic)
set_tests_properties(cli.prepare_mosaic PROPERTIES FIXTURES_SETUP cli_mosaic)

starbench_cli_test(cosmetic_correction_help EXIT_CODE 0
    ARGS cosmetic-correction --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli cosmetic-correction <output-folder> <frame>")

string(CONCAT _cosmetic_output
    "^corrected +[^\n]*mosaic\\.fits -> [^\n]*mosaic_cc\\.fits \\(1 replaced: 0 from the "
    "sources, 1 found; 0 kept in stars, 0 without neighbours\\)\n"
    "sharpest stars kept: 2 px for raw colour data, not measured\n"
    "1 of 1 frames corrected\n$")
starbench_cli_test(cosmetic_correction EXIT_CODE 0
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits" --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_cosmetic_output}")
set_tests_properties(cli.cosmetic_correction PROPERTIES
    FIXTURES_REQUIRED cli_mosaic FIXTURES_SETUP cli_cosmetic)

# The sharpest stars kept: "automatic" as the default is, and a number as given.
starbench_cli_test(cosmetic_correction_star_fwhm EXIT_CODE 0
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits" --star-fwhm 1.5
        --suffix _given --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nsharpest stars kept: 1\\.5 px, set by hand\n")
set_tests_properties(cli.cosmetic_correction_star_fwhm PROPERTIES FIXTURES_REQUIRED cli_mosaic)
starbench_cli_test(cosmetic_correction_star_fwhm_automatic EXIT_CODE 0
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits"
        --star-fwhm automatic --suffix _automatic --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nsharpest stars kept: 2 px for raw colour data, not measured\n")
set_tests_properties(cli.cosmetic_correction_star_fwhm_automatic PROPERTIES
    FIXTURES_REQUIRED cli_mosaic)

file(WRITE "${_cli_dir}/defects.txt" "# a hot pixel and a column\npixel 5 6\ncolumn 2 0 3\n")
string(CONCAT _cosmetic_list_output
    "^defect list: 5 pixels\n"
    "corrected +[^\n]*mosaic\\.fits -> [^\n]*mosaic_listed\\.${_f32} \\(5 replaced: 5 from the "
    "sources, 0 found; [^\n]*\nsharpest stars kept: 1 px for raw colour data, not measured\n"
    "1 of 1 frames corrected\n$")
starbench_cli_test(cosmetic_correction_list EXIT_CODE 0
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits"
        --defect-list "${_cli_dir}/defects.txt" --no-detect --suffix _listed --format ${_f32}
        --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_cosmetic_list_output}")
set_tests_properties(cli.cosmetic_correction_list PROPERTIES FIXTURES_REQUIRED cli_mosaic)

string(CONCAT _cosmetic_lines_output
    "^corrected +[^\n]*mosaic\\.fits -> [^\n]*mosaic_lines\\.fits \\(0 replaced: [^\n]*\n"
    "line pattern rows [^\n]*, columns not found, [0-9]+ partial lines?\n"
    "1 of 1 frames corrected\n$")
starbench_cli_test(cosmetic_correction_line_pattern EXIT_CODE 0
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits" --no-detect
        --line-pattern-lines rows --suffix _lines --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_cosmetic_lines_output}")
set_tests_properties(cli.cosmetic_correction_line_pattern PROPERTIES
    FIXTURES_REQUIRED cli_mosaic)

starbench_cli_test(cosmetic_correction_nothing EXIT_CODE 1
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits" --no-detect
    OPTIONS "-DSTDERR_MATCHES=nothing to correct" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.cosmetic_correction_nothing PROPERTIES FIXTURES_REQUIRED cli_mosaic)

starbench_cli_test(cosmetic_correction_limits_without_detection EXIT_CODE 2
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits" --no-detect
        --no-series --hot-sigma 4
    OPTIONS "-DSTDERR_MATCHES=--hot-sigma and --cold-sigma need detection or the series"
        -DSTDOUT_EMPTY=ON)

starbench_cli_test(cosmetic_correction_dark_option EXIT_CODE 2
    ARGS cosmetic-correction "${_cli_dir}/cosmetic" "${_cli_dir}/mosaic.fits"
        --dark-hot-sigma 10
    OPTIONS "-DSTDERR_MATCHES=--dark-hot-sigma needs --dark" -DSTDOUT_EMPTY=ON)

# A superbias of the raw frame, and a calibration with it that repairs the listed defects within
# the run; the help of calibrate gives the credit of the test across the colours.
starbench_cli_test(superbias_help EXIT_CODE 0
    ARGS superbias --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli superbias <master-bias> <output>")
string(CONCAT _superbias_output
    "^noise left out: +[0-9][^\n]*\ncolumn pattern: +[0-9][^\n]*\n"
    "row pattern: +[0-9]")
starbench_cli_test(superbias EXIT_CODE 0
    ARGS superbias "${_cli_dir}/mosaic.fits" "${_cli_dir}/mosaic_superbias.fits" --rows
        --layers 1 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_superbias_output}")
set_tests_properties(cli.superbias PROPERTIES
    FIXTURES_REQUIRED cli_mosaic FIXTURES_SETUP cli_superbias)
starbench_cli_test(superbias_layers EXIT_CODE 2
    ARGS superbias "${_cli_dir}/mosaic.fits" "${_cli_dir}/never.fits" --layers 11
    OPTIONS "-DSTDERR_MATCHES=layers" -DSTDOUT_EMPTY=ON)
starbench_cli_test(superbias_over_master EXIT_CODE 2
    ARGS superbias "${_cli_dir}/mosaic.fits" "${_cli_dir}/mosaic.fits"
    OPTIONS "-DSTDERR_MATCHES=is the master bias" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.superbias_over_master PROPERTIES FIXTURES_REQUIRED cli_mosaic)

string(CONCAT _calibrate_cosmetic_output
    "^calibrated +[^\n]*mosaic\\.fits -> [^\n]*mosaic_calibrated\\.fits [^\n]*\\(defects: "
    "[0-9]+ hot, [0-9]+ cold, 5 from the map, 0 found, 5 replaced[^\n]*\n"
    "1 of 1 frames calibrated\n"
    "cosmetic sources: 0 hot and 0 cold pixels and 0 columns of the dark, 0 of the defect map, "
    "5 listed\n$")
starbench_cli_test(calibrate_cosmetic EXIT_CODE 0
    ARGS calibrate "${_cli_dir}/calibrated_cosmetic" "${_cli_dir}/mosaic.fits"
        --bias "${_cli_dir}/mosaic_superbias.fits" --pedestal 1000
        --cosmetic-defect-list "${_cli_dir}/defects.txt" --cosmetic-no-detect --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_calibrate_cosmetic_output}")
set_tests_properties(cli.calibrate_cosmetic PROPERTIES FIXTURES_REQUIRED cli_superbias)
starbench_cli_test(calibrate_cosmetic_with_map EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated_cosmetic" "${_cli_dir}/mosaic.fits"
        --bias "${_cli_dir}/mosaic.fits" --cosmetic --detect-defects
    OPTIONS "-DSTDERR_MATCHES=--cosmetic takes the place of --defect-map" -DSTDOUT_EMPTY=ON)
starbench_cli_test(calibrate_cosmetic_with_series EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated_cosmetic" "${_cli_dir}/mosaic.fits"
        --bias "${_cli_dir}/mosaic.fits" --cosmetic --series-defects
    OPTIONS "-DSTDERR_MATCHES=--detect-defects and --series-defects" -DSTDOUT_EMPTY=ON)
starbench_cli_test(calibrate_cosmetic_dark_without_dark EXIT_CODE 2
    ARGS calibrate "${_cli_dir}/calibrated_cosmetic" "${_cli_dir}/mosaic.fits"
        --bias "${_cli_dir}/mosaic.fits" --cosmetic-dark
    OPTIONS "-DSTDERR_MATCHES=--cosmetic-dark takes the defects of the master dark: give --dark"
        -DSTDOUT_EMPTY=ON)
string(CONCAT _calibrate_help_credits
    "standard error unless --quiet\\.\n\nIdea of the test across the colours of raw frames: "
    "Cosmetic Correction of Seti")
starbench_cli_test(calibrate_help_credits EXIT_CODE 0
    ARGS calibrate --help
    OPTIONS "-DSTDOUT_MATCHES=${_calibrate_help_credits}")

starbench_cli_test(debayer_help EXIT_CODE 0
    ARGS debayer --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli debayer <output-folder> <frame>")
# The ported code is credited at the end of the help, after the description.
string(CONCAT _debayer_help_credits
    "the results written by then are complete\\.\n\nCode: RCD of librtprocess, Luis Sanz "
    "Rodr[^\n]*\n[^\n]*https://github\\.com/CarVac/librtprocess\\)\\.\nCode: VNG of librtprocess")
starbench_cli_test(debayer_help_credits EXIT_CODE 0
    ARGS debayer --help
    OPTIONS "-DSTDOUT_MATCHES=${_debayer_help_credits}")

string(CONCAT _debayer_output
    "^debayered +[^\n]*mosaic_cc\\.fits -> [^\n]*mosaic_cc_debayered\\.fits \\(rcd, RGGB from "
    "the file\\) \\(noise [^\n]*\\)\n1 of 1 frames debayered\n$")
starbench_cli_test(debayer EXIT_CODE 0
    ARGS debayer "${_cli_dir}/debayered" "${_cli_dir}/cosmetic/mosaic_cc.fits" --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_debayer_output}")
set_tests_properties(cli.debayer PROPERTIES
    FIXTURES_REQUIRED cli_cosmetic FIXTURES_SETUP cli_debayered)

starbench_cli_test(info_debayered EXIT_CODE 0
    ARGS info "${_cli_dir}/debayered/mosaic_cc_debayered.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +16.*height: +12.*channels: +3.*samples: +f32")
set_tests_properties(cli.info_debayered PROPERTIES FIXTURES_REQUIRED cli_debayered)

string(CONCAT _debayer_channels_output
    "^debayered +[^\n]*mosaic\\.fits -> [^\n]*mosaic_half_R\\.fits, [^\n]*mosaic_half_G\\.fits, "
    "[^\n]*mosaic_half_B\\.fits \\(superpixel, BGGR as given\\)\n1 of 1 frames debayered\n$")
starbench_cli_test(debayer_channels EXIT_CODE 0
    ARGS debayer "${_cli_dir}/debayered" "${_cli_dir}/mosaic.fits" --method superpixel
        --pattern BGGR --output channels --suffix _half --no-noise --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_debayer_channels_output}")
set_tests_properties(cli.debayer_channels PROPERTIES
    FIXTURES_REQUIRED cli_mosaic FIXTURES_SETUP cli_debayered_channels)

starbench_cli_test(info_debayered_channel EXIT_CODE 0
    ARGS info "${_cli_dir}/debayered/mosaic_half_G.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +8.*height: +6.*channels: +1")
set_tests_properties(cli.info_debayered_channel PROPERTIES
    FIXTURES_REQUIRED cli_debayered_channels)

string(CONCAT _debayer_failed_output
    "^failed +[^\n]*input\\.fits: [^\n]*input\\.fits has 3 channels[^\n]*\n"
    "0 of 1 frames debayered\n$")
starbench_cli_test(debayer_colour_frame EXIT_CODE 3
    ARGS debayer "${_cli_dir}/debayered" "${_cli_dir}/input.fits" --overwrite --quiet
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: 1 of 1 frames were not debayered\n$"
        "-DSTDOUT_MATCHES=${_debayer_failed_output}")
set_tests_properties(cli.debayer_colour_frame PROPERTIES FIXTURES_REQUIRED cli_input)

# A later file that cannot be written (a folder stands where the green channel goes): the frame
# fails and names the files written before it, which stay.
add_test(NAME cli.prepare_debayer_blocked
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${_cli_dir}/debayer_blocked/mosaic_half_G.fits/in the way")
set_tests_properties(cli.prepare_debayer_blocked PROPERTIES FIXTURES_SETUP cli_debayer_blocked)
string(CONCAT _debayer_partial_output
    "^failed +[^\n]*mosaic\\.fits: [^\n]* \\(written: [^\n]*mosaic_half\\.fits, "
    "[^\n]*mosaic_half_R\\.fits\\)\n0 of 1 frames debayered\n$")
starbench_cli_test(debayer_partial EXIT_CODE 3
    ARGS debayer "${_cli_dir}/debayer_blocked" "${_cli_dir}/mosaic.fits" --method superpixel
        --pattern BGGR --output both --suffix _half --no-noise --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_debayer_partial_output}")
set_tests_properties(cli.debayer_partial PROPERTIES
    FIXTURES_REQUIRED "cli_mosaic;cli_debayer_blocked")

starbench_cli_test(debayer_unknown_method EXIT_CODE 2
    ARGS debayer "${_cli_dir}/debayered" "${_cli_dir}/mosaic.fits" --method ahd
    OPTIONS "-DSTDERR_MATCHES=unknown value 'ahd' of --method \\(use superpixel, bilinear, vng or "
        "rcd\\)" -DSTDOUT_EMPTY=ON)

starbench_cli_test(debayer_unknown_pattern EXIT_CODE 2
    ARGS debayer "${_cli_dir}/debayered" "${_cli_dir}/mosaic.fits" --pattern RGBG
    OPTIONS "-DSTDERR_MATCHES=unknown value 'RGBG' of --pattern" -DSTDOUT_EMPTY=ON)

# Preprocessing from raw frames to stacks (cli/preprocess.cpp), on the synthetic frames of the
# engine's tests of preprocessing (make_preprocessing_frames.cpp; Python's tests use it too).
add_executable(make_preprocessing_frames make_preprocessing_frames.cpp
    preprocessing_test_frames.h preprocessing_test_sky.h catalogue_test_support.cpp
    catalogue_test_support.h)
target_link_libraries(make_preprocessing_frames PRIVATE starbench::engine ZLIB::ZLIB)
target_include_directories(make_preprocessing_frames PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
starbench_target_warnings(make_preprocessing_frames)
starbench_target_exact_arithmetic(make_preprocessing_frames)

# Measuring stars and registering frames, on synthetic star fields (make_cli_star_fields.cpp).
add_executable(make_cli_star_fields make_cli_star_fields.cpp star_field_support.cpp
    star_field_support.h star_psf_support.cpp star_psf_support.h)
target_link_libraries(make_cli_star_fields PRIVATE starbench::engine)
starbench_target_warnings(make_cli_star_fields)
starbench_target_exact_arithmetic(make_cli_star_fields)

set(_star_dir "${_cli_dir}/stars")
add_test(NAME cli.prepare_star_fields COMMAND make_cli_star_fields "${_star_dir}")
set_tests_properties(cli.prepare_star_fields PROPERTIES FIXTURES_SETUP cli_star_fields)

starbench_cli_test(stars_help EXIT_CODE 0
    ARGS stars --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli stars <frame>\\.\\.\\.")

string(CONCAT _stars_output
    "^frame +stars +rejected +saturated +FWHM +arcsec +elongation +eccentricity +background "
    "+noise +weight +file\n"
    "1 +[0-9]+ +[0-9]+ +0 +2\\.[67][0-9] +- +1\\.0[0-9]+ +0\\.[0-9]+ [^\n]* 1\\.000 [^\n]*"
    "light_1\\.fits\n"
    "2 +[0-9]+ +[0-9]+ +0 +[23]\\.[90][0-9] [^\n]* 0\\.[0-9]+ [^\n]*light_2\\.fits\n\n"
    "[^\n]*light_1\\.fits:\n"
    "x +y +flux +FWHM +elongation +eccentricity +angle +S/N +saturated\n"
    "[^\n]+ no\n[^\n]+ no\n[^\n]+ no\n\n"
    "[^\n]*light_2\\.fits:\n[^\n]+\n[^\n]+ no\n[^\n]+ no\n[^\n]+ no\n$")
starbench_cli_test(stars EXIT_CODE 0
    ARGS stars "${_star_dir}/light_1.fits" "${_star_dir}/light_2.fits" --brightest 3 --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_stars_output}")
set_tests_properties(cli.stars PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(stars_csv EXIT_CODE 0
    ARGS stars "${_star_dir}/light_1.fits" "${_star_dir}/light_2.fits" --profile moffat
        --csv "${_star_dir}/frames.csv" --quiet
    OPTIONS "-DSTDOUT_MATCHES=weight +file\n1 [^\n]* 1\\.000 ")
set_tests_properties(cli.stars_csv PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(stars_beta_without_moffat EXIT_CODE 2
    ARGS stars "${_star_dir}/light_1.fits" --beta 4
    OPTIONS "-DSTDERR_MATCHES=--beta needs --profile moffat" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.stars_beta_without_moffat PROPERTIES FIXTURES_REQUIRED cli_star_fields)

# Continuum Subtraction reads the continuum image from the file --continuum names; a frame as its
# own continuum has the weight 1, and the measurement goes to the error stream. Without a
# continuum image it refuses (python/tests/test_continuum_subtraction.py checks the result).
starbench_cli_test(apply_continuum_subtraction EXIT_CODE 0
    ARGS apply continuum_subtraction "${_star_dir}/light_1.fits" "${_star_dir}/line.fits"
        --continuum "${_star_dir}/light_1.fits"
    OPTIONS "-DSTDERR_MATCHES=light_1\\.fits: weight 1 "
            -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_continuum_subtraction PROPERTIES
    FIXTURES_REQUIRED cli_star_fields)
starbench_cli_test(apply_continuum_subtraction_without_continuum EXIT_CODE 1
    ARGS apply continuum_subtraction "${_star_dir}/light_1.fits" "${_star_dir}/never.fits"
    OPTIONS "-DSTDERR_MATCHES=choose the continuum image" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_continuum_subtraction_without_continuum PROPERTIES
    FIXTURES_REQUIRED cli_star_fields)

string(CONCAT _aberration_uniform
    "scale: +1\\.939 arcsec/px \\(FOCALLEN/XPIXSZ\\)\n"
    "[^$]*\nFWHM +3\\.[56][0-9] [^\n]* 6\\.[89][0-9]\n"
    "[^$]*\nverdict: +Nothing notable")
starbench_cli_test(aberration_uniform EXIT_CODE 0
    ARGS aberration "${_star_dir}/uniform.fits" --profile moffat --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_aberration_uniform}")
set_tests_properties(cli.aberration_uniform PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(aberration_help EXIT_CODE 0
    ARGS aberration --help
    OPTIONS "-DSTDOUT_MATCHES=\\[--separation <pixels>\\]")

starbench_cli_test(aberration_tilted EXIT_CODE 0
    ARGS aberration "${_star_dir}/tilted.fits" --profile moffat --mosaic
        "${_star_dir}/mosaic.fits" --crop-size 96 --magnify 2 --quiet
    OPTIONS "-DSTDOUT_MATCHES=verdict: +A tilt: the stars grow towards the right[^\n]*\nmosaic: ")
set_tests_properties(cli.aberration_tilted PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(aberration_bad_grid EXIT_CODE 2
    ARGS aberration "${_star_dir}/uniform.fits" --grid 12
    OPTIONS "-DSTDERR_MATCHES=grid" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.aberration_bad_grid PROPERTIES FIXTURES_REQUIRED cli_star_fields)

# Field Illumination, on a synthetic flat and lights divided by it (make_cli_illumination.cpp).
add_executable(make_cli_illumination make_cli_illumination.cpp)
target_link_libraries(make_cli_illumination PRIVATE starbench::engine)
starbench_target_warnings(make_cli_illumination)
starbench_target_exact_arithmetic(make_cli_illumination)
set(_illumination_dir "${_cli_dir}/illumination")
add_test(NAME cli.prepare_illumination
    COMMAND make_cli_illumination "${_illumination_dir}")
set_tests_properties(cli.prepare_illumination PROPERTIES FIXTURES_SETUP cli_illumination)

string(CONCAT _illumination_flat
    "situation: +flat, from the header: IMAGETYP 'Master Flat'\n"
    "[^$]*\nthe image +0\\.4[0-9]+ +11\\.[0-9]+ [^$]*\nfalloff +0\\.11"
    "[^$]*\nverdict: +The flat's level is")
starbench_cli_test(illumination_flat EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/flat.fits" --background
        "${_illumination_dir}/background.fits" --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_illumination_flat}")
set_tests_properties(cli.illumination_flat PROPERTIES FIXTURES_REQUIRED cli_illumination)

string(CONCAT _illumination_right
    "flat: +[^\n]*flat\\.fits \\(named by the image's HISTORY, found beside the image\\)"
    "[^$]*\ncorrect ")
starbench_cli_test(illumination_right EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/right.fits" --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_illumination_right}")
set_tests_properties(cli.illumination_right PROPERTIES FIXTURES_REQUIRED cli_illumination)

starbench_cli_test(illumination_over EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/over.fits" --flat "${_illumination_dir}/flat.fits"
        --quiet
    OPTIONS "-DSTDOUT_MATCHES=over_corrected [^$]*verdict: [^\n]*Over-corrected")
set_tests_properties(cli.illumination_over PROPERTIES FIXTURES_REQUIRED cli_illumination)

starbench_cli_test(illumination_bad_situation EXIT_CODE 2
    ARGS illumination "${_illumination_dir}/flat.fits" --situation dark
    OPTIONS "-DSTDERR_MATCHES=light, flat, corrected or stack" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.illumination_bad_situation PROPERTIES
    FIXTURES_REQUIRED cli_illumination)

# A stack, from its header and as chosen; a stack takes no bias or dark.
string(CONCAT _illumination_stack
    "situation: +stack, from the header: a stack: NCOMBINE = 40\n"
    "offset: +the zero point of a stack is not known\n"
    "[^$]*\nstack +40\\.0000[^$]*\nverdict: +This is a stack of 40 frames; its header does "
    "not say whether")
starbench_cli_test(illumination_stack EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/stack.fits" --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_illumination_stack}")
set_tests_properties(cli.illumination_stack PROPERTIES FIXTURES_REQUIRED cli_illumination)
starbench_cli_test(illumination_stack_chosen EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/flat.fits" --situation stack --quiet
    OPTIONS "-DSTDOUT_MATCHES=situation: +stack, given\n[^$]*verdict: +This is a stack; ")
set_tests_properties(cli.illumination_stack_chosen PROPERTIES FIXTURES_REQUIRED cli_illumination)
starbench_cli_test(illumination_stack_bias EXIT_CODE 2
    ARGS illumination "${_illumination_dir}/stack.fits" --bias "${_illumination_dir}/flat.fits"
        --quiet
    OPTIONS "-DSTDERR_MATCHES=not from a stack" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.illumination_stack_bias PROPERTIES FIXTURES_REQUIRED cli_illumination)

# The falloff of a mosaic is not judged: the table has its level and no figures.
starbench_cli_test(illumination_mosaic EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/mosaic.fits" --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nthe image +0\.0[0-9]+( +-)+\n[^$]*mosaic of several fields")
set_tests_properties(cli.illumination_mosaic PROPERTIES FIXTURES_REQUIRED cli_illumination)

# The master flat looked for: named by the HISTORY in the folder masters above; two that fit.
string(CONCAT _illumination_above
    "flat: +[^\n]*flat_above\\.fits \\(named by the image's HISTORY, found in the subfolder "
    "masters of the folder above the image's\\)\nsearch: +3 folders, 1 headers read\n")
starbench_cli_test(illumination_flat_above EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/search/night/lights/light.fits" --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_illumination_above}")
set_tests_properties(cli.illumination_flat_above PROPERTIES FIXTURES_REQUIRED cli_illumination)
string(CONCAT _illumination_two
    "flat: +none\nsearch: [^\n]*\n"
    "  fits \\(give it with --flat\\): [^\n]*master_flat_a\\.fits\n"
    "  fits \\(give it with --flat\\): [^\n]*master_flat_b\\.fits\n"
    "[^$]*verdict: [^\n]*master flats there fit the image")
starbench_cli_test(illumination_two_flats EXIT_CODE 0
    ARGS illumination "${_illumination_dir}/two/light.fits" --situation corrected --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_illumination_two}")
set_tests_properties(cli.illumination_two_flats PROPERTIES FIXTURES_REQUIRED cli_illumination)

starbench_cli_test(stars_missing_frame EXIT_CODE 3
    ARGS stars "${_star_dir}/missing.fits" "${_star_dir}/light_1.fits" --quiet
    OPTIONS
        "-DSTDERR_MATCHES=missing\\.fits[^\n]*\nstarbench-cli: 1 of 2 frames were not measured\n$")
set_tests_properties(cli.stars_missing_frame PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(stars_bad_option EXIT_CODE 2
    ARGS stars "${_star_dir}/light_1.fits" --faintest 1
    OPTIONS "-DSTDERR_MATCHES=faintest" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.stars_bad_option PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(register_help EXIT_CODE 0
    ARGS register --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli register <output-folder> <frame>\\.\\.\\.")

# The sharpest frame is the reference; the third is turned by 180 degrees.
string(CONCAT _register_output
    "^reference: +[^\n]*light_1\\.fits \\(chosen: the smallest median FWHM[^\n]*\\)\n"
    " +[0-9]+ stars, FWHM 2\\.[67][0-9] px, elongation 1\\.0[0-9]+, noise [^\n]+\n"
    "model: +projective, resampled with lanczos3, ringing limit 0\\.30\n\n"
    "frame +stars +FWHM +elongation +pairs +model +RMS +max +shift x +shift y +rotation +scale "
    "+file\n"
    "1 \\* +[0-9]+ [^\n]* - +- +- +0\\.00 +0\\.00 +0\\.000 +1\\.00000 "
    "[^\n]*light_1_registered\\.fits\n"
    "2 +[0-9]+ [^\n]* affine +0\\.[01][0-9]+ +0\\.[0-9]+ +8\\.[45][0-9] +-4\\.2[0-9] +3\\.00[0-9] +"
    "(1\\.0000[0-9]|0\\.9999[0-9]) [^\n]*light_2_registered\\.fits\n"
    "3 +[0-9]+ [^\n]* -2\\.0[0-9] +3\\.0[0-9] +(180\\.000|-180\\.000|179\\.99[0-9]|-179\\.99[0-9]) "
    "[^\n]*light_3_registered\\.fits\n"
    "3 of 3 frames registered\n$")
starbench_cli_test(register EXIT_CODE 0
    ARGS register "${_star_dir}/registered" "${_star_dir}/light_1.fits"
        "${_star_dir}/light_2.fits" "${_star_dir}/light_3.fits" --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_register_output}")
set_tests_properties(cli.register PROPERTIES
    FIXTURES_REQUIRED cli_star_fields FIXTURES_SETUP cli_registered)

# The same on the GPU device: the same frames, bit for bit.
starbench_cli_test(register_gpu EXIT_CODE 0
    ARGS register "${_star_dir}/registered_gpu" "${_star_dir}/light_1.fits"
        "${_star_dir}/light_2.fits" "${_star_dir}/light_3.fits" --device gpu --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=\n3 of 3 frames registered\n(device: +[^\n]+, 2 frames resampled\n)?$"
        "-DREMOVE_FIRST=${_star_dir}/registered_gpu/light_2_registered.fits" -DNEEDS_GPU=ON)
set_tests_properties(cli.register_gpu PROPERTIES
    FIXTURES_REQUIRED cli_star_fields FIXTURES_SETUP cli_registered_gpu
    SKIP_REGULAR_EXPRESSION "GPU test skipped")
foreach(_frame IN ITEMS 1 2 3)
    add_test(NAME cli.register_gpu_result_${_frame}
        COMMAND compare_cli_results register
            "${_star_dir}/registered/light_${_frame}_registered.fits"
            "${_star_dir}/registered_gpu/light_${_frame}_registered.fits")
    set_tests_properties(cli.register_gpu_result_${_frame} PROPERTIES
        FIXTURES_REQUIRED "cli_registered;cli_registered_gpu"
        SKIP_REGULAR_EXPRESSION "GPU test skipped")
endforeach()

starbench_cli_test(info_registered EXIT_CODE 0
    ARGS info "${_star_dir}/registered/light_3_registered.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +320.*height: +240.*samples: +f32")
set_tests_properties(cli.info_registered PROPERTIES FIXTURES_REQUIRED cli_registered)

# A frame that fails does not stop the others; the exit code says that not all were registered.
# The line names the frame once.
string(CONCAT _register_failed_output
    "\nfailed +([A-Za-z]:)?[^\n:]*blank\\.fits: too few stars: [^\n]*\n"
    "2 of 3 frames registered\n$")
starbench_cli_test(register_failed_frame EXIT_CODE 3
    ARGS register "${_star_dir}/registered_mixed" "${_star_dir}/light_2.fits"
        "${_star_dir}/blank.fits" "${_star_dir}/light_3.fits"
        --reference "${_star_dir}/light_1.fits" --model similarity --overwrite --quiet
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: 1 of 3 frames were not registered\n$"
        "-DSTDOUT_MATCHES=${_register_failed_output}")
set_tests_properties(cli.register_failed_frame PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(register_refuses_existing EXIT_CODE 3
    ARGS register "${_star_dir}/registered" "${_star_dir}/light_1.fits"
        "${_star_dir}/light_2.fits" --quiet
    OPTIONS "-DSTDOUT_MATCHES=failed +[^\n]*light_1\\.fits: [^\n]*exists already")
set_tests_properties(cli.register_refuses_existing PROPERTIES FIXTURES_REQUIRED cli_registered)

starbench_cli_test(register_unknown_model EXIT_CODE 2
    ARGS register "${_star_dir}/never" "${_star_dir}/light_1.fits" --model perspective
    OPTIONS "-DSTDERR_MATCHES=unknown value 'perspective' of --model" -DSTDOUT_EMPTY=ON)

# Normalising the registered frames locally, and integrating them with the data.
starbench_cli_test(normalise_help EXIT_CODE 0
    ARGS normalise --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli normalise <output-folder> <frame>\\.\\.\\.")

string(CONCAT _normalise_output
    "^reference: +an integration of the 3 frames of the highest star signal "
    "\\([^\n]*reference\\.fits\\)\n"
    "scale: +96 pixels, 27 x 20 nodes\nstars: +[0-9]+ of the reference\n\n"
    "frame +weight +scale +across +aperture +stars +offsets +outliers +file\n"
    "1 \\* +1\\.000 +(0\\.9[89]|1\\.0[01])[0-9]* +[0-9]+\\.[0-9][0-9]% "
    "+(-|x [0-9.]+|\\([0-9.]+\\)) +[0-9]+ "
    "[^\n]*light_1_registered\\.sbnorm\n"
    "2 \\* [^\n]*light_2_registered\\.sbnorm\n3 \\* [^\n]*light_3_registered\\.sbnorm\n"
    "3 of 3 frames normalised\n$")
starbench_cli_test(normalise EXIT_CODE 0
    ARGS normalise "${_star_dir}/normalisation" "${_star_dir}/registered/light_1_registered.fits"
        "${_star_dir}/registered/light_2_registered.fits"
        "${_star_dir}/registered/light_3_registered.fits" --scale 100
        --write-reference "${_star_dir}/normalisation/reference.fits" --normalised-frames
        --memory 64 --threads 2 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_normalise_output}")
set_tests_properties(cli.normalise PROPERTIES
    FIXTURES_REQUIRED cli_registered FIXTURES_SETUP cli_normalised)

starbench_cli_test(info_normalised_frame EXIT_CODE 0
    ARGS info "${_star_dir}/normalisation/light_2_registered_n.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +320.*height: +240.*samples: +f32")
set_tests_properties(cli.info_normalised_frame PROPERTIES FIXTURES_REQUIRED cli_normalised)

starbench_cli_test(integrate_local EXIT_CODE 0
    ARGS integrate "${_star_dir}/stack_local.fits" "${_star_dir}/registered/light_1_registered.fits"
        "${_star_dir}/registered/light_2_registered.fits"
        "${_star_dir}/registered/light_3_registered.fits"
        --local-normalisation "${_star_dir}/normalisation" --no-local-rejection --overwrite
        --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nlocal: +result, reference an integration of the 3 frames")
set_tests_properties(cli.integrate_local PROPERTIES FIXTURES_REQUIRED cli_normalised)

starbench_cli_test(integrate_local_choice EXIT_CODE 0
    ARGS integrate "${_star_dir}/stack_local_choice.fits"
        "${_star_dir}/registered/light_1_registered.fits"
        "${_star_dir}/registered/light_2_registered.fits"
        "${_star_dir}/registered/light_3_registered.fits"
        --local-normalisation "${_star_dir}/normalisation" --normalisation local --overwrite
        --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nlocal: +result, reference an integration of the 3 frames")
set_tests_properties(cli.integrate_local_choice PROPERTIES FIXTURES_REQUIRED cli_normalised)

starbench_cli_test(integrate_large_scale EXIT_CODE 0
    ARGS integrate "${_cli_dir}/stack_large_scale.fits" ${_cli_frames} --weights none
        --large-scale both --large-scale-layers 2,3 --large-scale-growth 1 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=^frames: +2 of 2 combined")
set_tests_properties(cli.integrate_large_scale PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_converted_float")

starbench_cli_test(integrate_local_missing EXIT_CODE 1
    ARGS integrate "${_star_dir}/never.fits" "${_star_dir}/registered/light_1_registered.fits"
        "${_star_dir}/light_2.fits" --local-normalisation "${_star_dir}/normalisation" --quiet
    OPTIONS "-DSTDERR_MATCHES=no local normalisation data for [^\n]*light_2\\.fits"
        -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.integrate_local_missing PROPERTIES FIXTURES_REQUIRED cli_normalised)

starbench_cli_test(normalise_best_by_stars EXIT_CODE 0
    ARGS normalise "${_star_dir}/normalisation_stars"
        "${_star_dir}/registered/light_1_registered.fits"
        "${_star_dir}/registered/light_2_registered.fits"
        "${_star_dir}/registered/light_3_registered.fits" --scale 100 --reference best_frame
        --best-by stars --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=^reference: +the frame [^\n]*registered\\.fits \\(the most stars\\)\n")
set_tests_properties(cli.normalise_best_by_stars PROPERTIES FIXTURES_REQUIRED cli_registered)

starbench_cli_test(normalise_best_by_unknown EXIT_CODE 2
    ARGS normalise "${_star_dir}/never" "${_star_dir}/light_1.fits" --best-by fwhm --quiet
    OPTIONS "-DSTDERR_MATCHES=unknown value 'fwhm' of --best-by" -DSTDOUT_EMPTY=ON)

starbench_cli_test(normalise_scale_too_large EXIT_CODE 1
    ARGS normalise "${_star_dir}/never" "${_star_dir}/light_1.fits" "${_star_dir}/light_2.fits"
        --quiet
    OPTIONS "-DSTDERR_MATCHES=too small for the normalisation scale 1024[^\n]*at most 96"
        -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.normalise_scale_too_large PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(normalise_failed_frame EXIT_CODE 3
    ARGS normalise "${_star_dir}/normalisation_mixed" "${_star_dir}/light_1.fits"
        "${_star_dir}/blank.fits" --reference "${_star_dir}/light_1.fits" --scale 96 --overwrite
        --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nfailed +[^\n]*blank\\.fits: its brightness scale cannot be measured"
        "-DSTDERR_MATCHES=1 of 2 frames were not normalised")
set_tests_properties(cli.normalise_failed_frame PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(normalise_unknown_device EXIT_CODE 2
    ARGS normalise "${_star_dir}/never" "${_star_dir}/light_1.fits" --device graphics --quiet
    OPTIONS "-DSTDERR_MATCHES=unknown device 'graphics' \\(use cpu, gpu or gpu:<index>\\)"
        -DSTDOUT_EMPTY=ON)

starbench_cli_test(normalise_unknown_choice EXIT_CODE 2
    ARGS normalise "${_star_dir}/never" "${_star_dir}/light_1.fits" --unmeasured drop
    OPTIONS "-DSTDERR_MATCHES=unknown value 'drop' of --unmeasured" -DSTDOUT_EMPTY=ON)

starbench_cli_test(register_missing_reference EXIT_CODE 1
    ARGS register "${_star_dir}/never" "${_star_dir}/light_1.fits"
        --reference "${_star_dir}/missing.fits"
    OPTIONS "-DSTDERR_MATCHES=missing\\.fits" -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.register_missing_reference PROPERTIES FIXTURES_REQUIRED cli_star_fields)

# Transformations only: no image, a registration record in the output folder.
string(CONCAT _register_record_output
    "model: +projective, resampled with lanczos3, ringing limit 0\\.30 \\(transformations only\\)\n"
    ".*\n2 +[0-9]+ [^\n]* -\n3 +[0-9]+ [^\n]* -\n"
    "3 of 3 frames registered\nrecord: +[^\n]*transforms[/\\\\]registration\\.json\n$")
starbench_cli_test(register_transforms_only EXIT_CODE 0
    ARGS register "${_star_dir}/transforms" "${_star_dir}/light_1.fits"
        "${_star_dir}/light_2.fits" "${_star_dir}/light_3.fits" --distortion
        --ringing-limit 0.3 --record registration.json --transforms-only --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_register_record_output}")
set_tests_properties(cli.register_transforms_only PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(register_transforms_without_record EXIT_CODE 2
    ARGS register "${_star_dir}/never" "${_star_dir}/light_1.fits" --transforms-only
    OPTIONS "-DSTDERR_MATCHES=registration record" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.register_transforms_without_record PROPERTIES
    FIXTURES_REQUIRED cli_star_fields)

# Frames whose stars are wider than the limit allows are rejected with the reason.
string(CONCAT _register_rejected_output
    "\nrejected +[^\n]*light_2\\.fits: [^\n]*times as wide as the reference's[^\n]*\n"
    "rejected +[^\n]*light_3\\.fits: [^\n]*times as wide as the reference's[^\n]*\n"
    "1 of 3 frames registered, 2 rejected\n$")
starbench_cli_test(register_rejected EXIT_CODE 3
    ARGS register "${_star_dir}/registered_rejected" "${_star_dir}/light_1.fits"
        "${_star_dir}/light_2.fits" "${_star_dir}/light_3.fits" --maximum-fwhm-ratio 1.05
        --overwrite --quiet
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: 2 of 3 frames were not registered\n$"
        "-DSTDOUT_MATCHES=${_register_rejected_output}")
set_tests_properties(cli.register_rejected PROPERTIES FIXTURES_REQUIRED cli_star_fields)

# The channels of colour frames aligned each by itself: red 0.3, -0.2 and blue -0.5, 0.6 pixels
# from green in the reference, the second frame's red 0.5, -0.4 and blue -0.9, 1.1 from its green.
string(CONCAT _register_channels_output
    "\nframe +channel +fit +stars +pairs +shift x +shift y +error +scale\n"
    "1 \\* +red +shift_and_scale +[0-9]+ +[0-9]+ "
    "+0\\.(29|30|31)[0-9] +-0\\.(19|20|21)[0-9] [^\n]*\n"
    "1 \\* +green +shift_and_scale +[0-9]+ +[0-9]+ +0\\.000 +0\\.000 +0\\.000 +1\\.000000\n"
    "1 \\* +blue +shift_and_scale +[0-9]+ +[0-9]+ "
    "+-0\\.(49|50|51)[0-9] +0\\.(59|60|61)[0-9] [^\n]*\n"
    "2 +red +shift_and_scale [^\n]*\n2 +green +shift_and_scale [^\n]*\n"
    "2 +blue +shift_and_scale [^\n]*\n"
    "2 of 2 frames registered\nrecord: +[^\n]*channels[/\\\\]registration\\.json\n$")
starbench_cli_test(register_channels EXIT_CODE 0
    ARGS register "${_star_dir}/channels" "${_star_dir}/colour_1.fits"
        "${_star_dir}/colour_2.fits" --align-channels --record registration.json --overwrite
        --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_register_channels_output}")
set_tests_properties(cli.register_channels PROPERTIES FIXTURES_REQUIRED cli_star_fields)


# Drizzle integration of the star fields from a record of their transformations.
starbench_cli_test(drizzle_help EXIT_CODE 0
    ARGS drizzle --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli drizzle <output> <record>")

starbench_cli_test(drizzle_record EXIT_CODE 0
    ARGS register "${_star_dir}/drizzle_record" "${_star_dir}/light_1.fits"
        "${_star_dir}/light_2.fits" "${_star_dir}/light_3.fits" --record registration.json
        --transforms-only --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=3 of 3 frames registered")
set_tests_properties(cli.drizzle_record PROPERTIES
    FIXTURES_REQUIRED cli_star_fields FIXTURES_SETUP cli_drizzle_record)

string(CONCAT _drizzle_output
    "^frames: +3 of 3 drizzled\n"
    "reference: +[^\n]*light_1\\.fits\n"
    "output: +640 x 480 pixels, scale 2(\\.0+)?, drop shrink 0\\.80*, kernel square\n"
    ".*rejection: +winsorised_sigma_clipping, tolerance 0\\.80*, stars of FWHM [0-9.]+ px\n"
    ".*frame +location +scale +noise +weight +rejected low +rejected high +file\n"
    "1\\* .*light_1\\.fits\n2 .*light_2\\.fits\n3 .*light_3\\.fits\n$")
starbench_cli_test(drizzle EXIT_CODE 0
    ARGS drizzle "${_star_dir}/drizzled.fits" "${_star_dir}/drizzle_record/registration.json"
        --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_drizzle_output}")
set_tests_properties(cli.drizzle PROPERTIES
    FIXTURES_REQUIRED cli_drizzle_record FIXTURES_SETUP cli_drizzled)

starbench_cli_test(info_drizzled_weights EXIT_CODE 0
    ARGS info "${_star_dir}/drizzled_weights.fits"
    OPTIONS "-DSTDOUT_MATCHES=^format: +FITS.*width: +640.*height: +480.*samples: +f32")
set_tests_properties(cli.info_drizzled_weights PROPERTIES FIXTURES_REQUIRED cli_drizzled)

starbench_cli_test(drizzle_refuses_existing EXIT_CODE 1
    ARGS drizzle "${_star_dir}/drizzled.fits" "${_star_dir}/drizzle_record/registration.json"
        --quiet
    OPTIONS "-DSTDERR_MATCHES=exists already" -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.drizzle_refuses_existing PROPERTIES FIXTURES_REQUIRED cli_drizzled)

starbench_cli_test(drizzle_bad_scale EXIT_CODE 2
    ARGS drizzle "${_star_dir}/never.fits" "${_star_dir}/drizzle_record/registration.json"
        --scale 4.5 --quiet
    OPTIONS "-DSTDERR_MATCHES=scale" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.drizzle_bad_scale PROPERTIES FIXTURES_REQUIRED cli_drizzle_record)

# The frame of the highest weight as the reference, and the limits of the methods that have their
# own: the linear fit's, and beyond their range the cutoff's and the ESD test's.
starbench_cli_test(drizzle_best_reference EXIT_CODE 0
    ARGS drizzle "${_star_dir}/drizzled_best.fits" "${_star_dir}/drizzle_record/registration.json"
        --reference best --rejection linear_fit_clipping --fit-low 6 --fit-high 5
        --no-weight-map --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=^frames: +3 of 3 drizzled\nreference: +[^\n]*light_[123]\\.fits\n.*rejection: +linear_fit_clipping, ")
set_tests_properties(cli.drizzle_best_reference PROPERTIES FIXTURES_REQUIRED cli_drizzle_record)

# The gain and read noise that the noise model of the sensor used: from EGAIN of the frames, or
# those given.
starbench_cli_test(drizzle_sensor_model EXIT_CODE 0
    ARGS drizzle "${_star_dir}/drizzled_sensor.fits" "${_star_dir}/drizzle_record/registration.json"
        --rejection sensor_noise_clipping --gain header --no-weight-map --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=rejection: +sensor_noise_clipping, [^\n]*\nsensor model: +gain 0\\.5 e-/DN \\(EGAIN\\), read noise [0-9.]+ e-\n")
set_tests_properties(cli.drizzle_sensor_model PROPERTIES FIXTURES_REQUIRED cli_drizzle_record)

starbench_cli_test(integrate_sensor_model EXIT_CODE 0
    ARGS integrate "${_star_dir}/integrated_sensor.fits" "${_star_dir}/light_1.fits"
        "${_star_dir}/light_1.fits" "${_star_dir}/light_1.fits" --rejection sensor_noise_clipping
        --gain 0.5 --read-noise 3 --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=\nsensor model: +gain 0\\.5 e-/DN, read noise 3 e-\n")
set_tests_properties(cli.integrate_sensor_model PROPERTIES FIXTURES_REQUIRED cli_star_fields)

starbench_cli_test(drizzle_unknown_reference EXIT_CODE 2
    ARGS drizzle "${_star_dir}/never.fits" "${_star_dir}/drizzle_record/registration.json"
        --reference first --quiet
    OPTIONS "-DSTDERR_MATCHES=unknown value 'first' of --reference" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.drizzle_unknown_reference PROPERTIES
    FIXTURES_REQUIRED cli_drizzle_record)

starbench_cli_test(drizzle_cutoff EXIT_CODE 2
    ARGS drizzle "${_star_dir}/never.fits" "${_star_dir}/drizzle_record/registration.json"
        --cutoff 0.5 --quiet
    OPTIONS "-DSTDERR_MATCHES=winsorisation_cutoff" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.drizzle_cutoff PROPERTIES FIXTURES_REQUIRED cli_drizzle_record)

starbench_cli_test(drizzle_esd EXIT_CODE 2
    ARGS drizzle "${_star_dir}/never.fits" "${_star_dir}/drizzle_record/registration.json"
        --rejection generalised_esd --esd-outliers 0.2 --esd-low-relaxation 1.5
        --esd-significance 2 --quiet
    OPTIONS "-DSTDERR_MATCHES=esd_significance" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.drizzle_esd PROPERTIES FIXTURES_REQUIRED cli_drizzle_record)

starbench_cli_test(drizzle_unknown_device EXIT_CODE 2
    ARGS drizzle "${_star_dir}/never.fits" "${_star_dir}/drizzle_record/registration.json"
        --device graphics --quiet
    OPTIONS "-DSTDERR_MATCHES=unknown device 'graphics' \\(use cpu, gpu or gpu:<index>\\)"
        -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.drizzle_unknown_device PROPERTIES FIXTURES_REQUIRED cli_drizzle_record)

# Circular drops at the largest scale, with the median for weights that overshoot.
string(CONCAT _drizzle_circular_output
    "\noutput: +1280 x 960 pixels, scale 4, drop shrink 0\\.80*, kernel circular\n.*\n"
    "weights: +noise, overshoot above 10 x the upper quartile: median\n")
starbench_cli_test(drizzle_circular EXIT_CODE 0
    ARGS drizzle "${_star_dir}/drizzled_circular.fits"
        "${_star_dir}/drizzle_record/registration.json" --scale 4 --kernel circular
        --rejection none --weight-overshoot median --no-weight-map --overwrite --quiet
    OPTIONS "-DSTDOUT_MATCHES=${_drizzle_circular_output}")
set_tests_properties(cli.drizzle_circular PROPERTIES FIXTURES_REQUIRED cli_drizzle_record)

# Channels in a colour space: the components of the fixture by their suffixes and back; Python's
# test_channels.py compares them with the API bit for bit and checks the refusals.
set(_space_dir "${_cli_dir}/space")
string(CONCAT _split_space_output
    "^hue: +[^\r\n]*input_H\\.fits[\r\n]+saturation: +[^\r\n]*input_S\\.fits[\r\n]+"
    "value: +[^\r\n]*input_V\\.fits[\r\n]+$")
starbench_cli_test(split_channels_space EXIT_CODE 0
    ARGS split-channels "${_cli_dir}/input.fits" "${_space_dir}" --space hsv --overwrite
    OPTIONS "-DSTDOUT_MATCHES=${_split_space_output}")
set_tests_properties(cli.split_channels_space PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_components)

starbench_cli_test(combine_channels_space EXIT_CODE 0
    ARGS combine-channels "${_space_dir}/hsv.fits" "${_space_dir}/input_H.fits"
        "${_space_dir}/input_S.fits" "${_space_dir}/input_V.fits" --space hsv --overwrite
    OPTIONS "-DSTDOUT_MATCHES=^hue: +1 x input_H\\.fits[\r\n]+saturation: +1 x input_S\\.fits"
            "-DREMOVE_FIRST=${_space_dir}/hsv.fits")
set_tests_properties(cli.combine_channels_space PROPERTIES FIXTURES_REQUIRED cli_components)

# Colours per source: hue 30 gives 1, 0.5, 0 and hue 210 at strength 2 gives 0, 1, 2; a colour
# per image is needed, and a negative strength is refused naming the image. Python's
# test_channels.py compares colours with weights bit for bit.
string(CONCAT _colours_output
    "^red: +1 x input_H\\.fits[\r\n]+"
    "green: +0\\.5 x input_H\\.fits \\+ 1 x input_S\\.fits[\r\n]+"
    "blue: +2 x input_S\\.fits")
starbench_cli_test(combine_channels_colours EXIT_CODE 0
    ARGS combine-channels "${_space_dir}/colours.fits" "${_space_dir}/input_H.fits"
        "${_space_dir}/input_S.fits" --colours "30, 210:2" --overwrite
    OPTIONS "-DSTDOUT_MATCHES=${_colours_output}"
            "-DREMOVE_FIRST=${_space_dir}/colours.fits")
set_tests_properties(cli.combine_channels_colours PROPERTIES FIXTURES_REQUIRED cli_components)
starbench_cli_test(combine_channels_colours_count EXIT_CODE 2
    ARGS combine-channels "${_space_dir}/never.fits" "${_space_dir}/input_H.fits"
        "${_space_dir}/input_S.fits" --colours "30"
    OPTIONS "-DSTDERR_MATCHES=--colours gives 1 colour for 2 images: give one per image"
            -DSTDOUT_EMPTY=ON)
starbench_cli_test(combine_channels_colours_strength EXIT_CODE 2
    ARGS combine-channels "${_space_dir}/never.fits" "${_space_dir}/input_H.fits"
        "${_space_dir}/input_S.fits" --colours "30, 210:-1"
    OPTIONS "-DSTDERR_MATCHES=The strength of 'input_S\\.fits' is -1; it must be a finite number"
            -DSTDOUT_EMPTY=ON)

# Add Narrowband reads its source from the file --source names; a colour image as the source is
# refused.
starbench_cli_test(apply_add_narrowband EXIT_CODE 0
    ARGS apply add_narrowband "${_cli_dir}/input.fits" "${_space_dir}/added.fits"
        --source "${_space_dir}/input_H.fits" --hue 0 --strength 2
    OPTIONS "-DSTDERR_MATCHES=Add Narrowband measured the background of '[^']*input_H\\.fits' at "
            "-DREMOVE_FIRST=${_space_dir}/added.fits")
set_tests_properties(cli.apply_add_narrowband PROPERTIES FIXTURES_REQUIRED cli_components)
starbench_cli_test(apply_add_narrowband_colour_source EXIT_CODE 1
    ARGS apply add_narrowband "${_cli_dir}/input.fits" "${_space_dir}/never.fits"
        --source "${_cli_dir}/input.fits"
    OPTIONS "-DSTDERR_MATCHES=the source [^ ]*input\\.fits has 3 channels; it needs one"
            -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_add_narrowband_colour_source PROPERTIES FIXTURES_REQUIRED cli_input)

starbench_cli_test(split_channels_unknown_space EXIT_CODE 2
    ARGS split-channels "${_cli_dir}/input.fits" "${_space_dir}/never" --space cmyk
    OPTIONS "-DSTDERR_MATCHES=unknown value 'cmyk' of --space \\(use rgb, hsv, hsi, xyz, lab or lch"
            -DSTDOUT_EMPTY=ON)

# Dual-band separation: the two lines of the colour fixture as two images, the report on the error
# stream, and the refusals of a mono image and of overlapping bands; Python's test_dual_band.py
# compares the results with the API.
set(_dual_band_dir "${_cli_dir}/dual_band")
string(CONCAT _dual_band_output
    "^ha: +[^\r\n]*input_Ha\\.fits[\r\n]+oiii: +[^\r\n]*input_OIII\\.fits[\r\n]+$")
starbench_cli_test(separate_dual_band EXIT_CODE 0
    ARGS separate-dual-band "${_cli_dir}/input.fits" "${_dual_band_dir}" --matrix coefficients
        --red-oiii 0.1 --green-ha 0.1 --overwrite
    OPTIONS "-DSTDOUT_MATCHES=${_dual_band_output}"
        "-DSTDERR_MATCHES=^Mixing matrix \\(response to H-alpha, to O III\\): red 1, 0\\.1;")
set_tests_properties(cli.separate_dual_band PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_dual_band)

starbench_cli_test(separate_dual_band_mono EXIT_CODE 1
    ARGS separate-dual-band "${_dual_band_dir}/input_Ha.fits" "${_dual_band_dir}/never"
    OPTIONS "-DSTDERR_MATCHES=needs a colour image of three channels" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.separate_dual_band_mono PROPERTIES FIXTURES_REQUIRED cli_dual_band)

starbench_cli_test(separate_dual_band_overlapping_bands EXIT_CODE 2
    ARGS separate-dual-band "${_cli_dir}/input.fits" "${_dual_band_dir}/never"
        --matrix filter_bands --oiii-centre 650
    OPTIONS "-DSTDERR_MATCHES=The O III band must lie below the H-alpha band" -DSTDOUT_EMPTY=ON)

starbench_cli_test(apply_dual_band_separation EXIT_CODE 0
    ARGS apply dual_band_separation "${_cli_dir}/input.fits" "${_dual_band_dir}/hoo.fits"
    OPTIONS "-DSTDERR_MATCHES=Noise of the results: H-alpha")
# It writes into the folder that separate_dual_band makes.
set_tests_properties(cli.apply_dual_band_separation PROPERTIES
    FIXTURES_REQUIRED "cli_input;cli_dual_band")

# An imported filter curve: the command reads the folder of imported curves at the call (that of
# the data folder given by XDG_DATA_HOME, here a folder of the test's own, so the tests are for
# Linux and the other systems that follow it), and refuses a curve the folder does not hold.
if(UNIX AND NOT APPLE)
    set(_dual_band_data "${_cli_dir}/dual_band_data")
    set(_dual_band_curves "${_dual_band_data}/Starbench/Starbench/curves")
    file(MAKE_DIRECTORY "${_dual_band_curves}")
    file(WRITE "${_cli_dir}/cli_dual_band.csv"
        "wavelength_nm,value\n480,0\n494,0.9\n508,0.9\n520,0\n640,0\n650,0.9\n664,0.9\n680,0\n")
    starbench_cli_test(dual_band_import_curve EXIT_CODE 0
        ARGS curves --import "${_cli_dir}/cli_dual_band.csv" --kind filter --replace
            --folder "${_dual_band_curves}"
        OPTIONS "-DSTDOUT_MATCHES=^imported cli_dual_band \\(filter")
    set_tests_properties(cli.dual_band_import_curve PROPERTIES FIXTURES_SETUP cli_dual_band_curve)
    starbench_cli_test(apply_dual_band_imported_curve EXIT_CODE 0
        ARGS apply dual_band_separation "${_cli_dir}/input.fits"
            "${_cli_dir}/dual_band_imported_curve.fits" --matrix filter_curve --camera colour
            --filter-curve cli_dual_band
        OPTIONS "-DSTDERR_MATCHES=Noise of the results: H-alpha")
    starbench_cli_test(apply_dual_band_curve_not_imported EXIT_CODE 2
        ARGS apply dual_band_separation "${_cli_dir}/input.fits" "${_cli_dir}/never.fits"
            --matrix filter_curve --camera colour --filter-curve cli_not_imported
        OPTIONS "-DSTDERR_MATCHES=The curve 'cli_not_imported' of [^\r\n]* is not available"
            -DSTDOUT_EMPTY=ON)
    foreach(_test apply_dual_band_imported_curve apply_dual_band_curve_not_imported)
        set_tests_properties(cli.${_test} PROPERTIES
            FIXTURES_REQUIRED "cli_input;cli_dual_band_curve"
            ENVIRONMENT "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0;XDG_DATA_HOME=${_dual_band_data}")
    endforeach()
    unset(_dual_band_data)
    unset(_dual_band_curves)
endif()

# The camera: a colour camera by its sensor, and the settings of earlier versions, which name
# each channel's curve, as before.
starbench_cli_test(separate_dual_band_colour_camera EXIT_CODE 0
    ARGS separate-dual-band "${_cli_dir}/input.fits" "${_dual_band_dir}/colour"
        --matrix filter_bands --camera colour --colour-sensor spcc.sony_imx571
        --glass ideal_luminance --overwrite
    OPTIONS "-DSTDERR_MATCHES=Mixing matrix \\(response to H-alpha, to O III\\): red 1, ")
set_tests_properties(cli.separate_dual_band_colour_camera PROPERTIES FIXTURES_REQUIRED cli_input)
starbench_cli_test(separate_dual_band_curves_of_each_channel EXIT_CODE 0
    ARGS separate-dual-band "${_cli_dir}/input.fits" "${_dual_band_dir}/curves"
        --matrix filter_bands --sensor flat_qe --red-filter spcc.sony_imx571.red
        --green-filter spcc.sony_imx571.green --blue-filter spcc.sony_imx571.blue --overwrite
    OPTIONS "-DSTDERR_MATCHES=Mixing matrix \\(response to H-alpha, to O III\\): red 1, ")
set_tests_properties(cli.separate_dual_band_curves_of_each_channel PROPERTIES
    FIXTURES_REQUIRED cli_input)

# The colour calibration's camera as describe lists it: the kinds, the colour sensors by maker
# and model, one each.
string(CONCAT _camera_describe_output
    "--camera <choice>.*not_known: Not known\\..*colour: Colour camera\\..*mono: Mono "
    "camera with filters\\..*--colour-sensor <choice>.*spcc\\.sony_imx571: Sony: IMX571\\..*"
    "--glass <choice>.*none: Clear \\(anti-reflection only\\)\\.")
starbench_cli_test(describe_colour_calibration_camera EXIT_CODE 0
    ARGS describe spectrophotometric_colour_calibration
    OPTIONS "-DSTDOUT_MATCHES=${_camera_describe_output}")

starbench_cli_test(combine_channels_space_two_images EXIT_CODE 2
    ARGS combine-channels "${_space_dir}/never.fits" "${_space_dir}/input_H.fits"
        "${_space_dir}/input_S.fits" --space lab
    OPTIONS "-DSTDERR_MATCHES=--space lab takes three images, one per component" -DSTDOUT_EMPTY=ON)

# Curves over wavelength: the built-in ones, a curve file imported into a folder of the test's
# own (never the user's data folder), the list with it, and a file with an error.
set(_curve_dir "${_cli_dir}/curves")
file(MAKE_DIRECTORY "${_curve_dir}")
file(WRITE "${_curve_dir}/Night Red.txt"
    "Wavelength (nm);T (%)\n580;0\n600;95,5\n700;96\n720;0\n")
file(WRITE "${_curve_dir}/broken.csv" "400,0.1\n500,0.5\n600,x\n")

string(CONCAT _curves_output
    "^identifier +kind +range +origin +name[\r\n]+"
    "ideal_red +filter +600-700 nm +built-in +Ideal red")
starbench_cli_test(curves EXIT_CODE 0
    ARGS curves --folder "${_curve_dir}/none"
    OPTIONS "-DSTDOUT_MATCHES=${_curves_output}")

# The measured white references are listed with the others, and a curve shown carries its source
# with the attribution of its licence.
string(CONCAT _curves_measured_output
    "sun_measured +white_reference +300-1100 nm +built-in +Sun \\(G2V\\), measured[\r\n]+"
    "galaxy_elliptical +white_reference +300-992 nm +built-in +Elliptical galaxy \\(E\\)[\r\n]+"
    "galaxy_s0 +white_reference +300-992 nm +built-in +Lenticular galaxy \\(S0\\)[\r\n]+"
    "galaxy_sa +white_reference +300-992 nm +built-in +Early-type spiral galaxy \\(Sa\\)[\r\n]+"
    "galaxy_sb +white_reference +300-992 nm +built-in +Average spiral galaxy \\(Sb\\)")
starbench_cli_test(curves_measured EXIT_CODE 0
    ARGS curves --folder "${_curve_dir}/none"
    OPTIONS "-DSTDOUT_MATCHES=${_curves_measured_output}")
string(CONCAT _curves_show_measured_output
    "# source: Measured: the Kinney-Calzetti template of Sb galaxies "
    ".*doi:10\\.17909/t9-khb7-4049.*CC BY 4\\.0.*[\r\n]+"
    "wavelength_nm,value[\r\n]+300,0\\.307172[\r\n]")
starbench_cli_test(curves_show_measured EXIT_CODE 0
    ARGS curves --show galaxy_sb --folder "${_curve_dir}/none"
    OPTIONS "-DSTDOUT_MATCHES=${_curves_show_measured_output}")

# The curves of the collections (data/curves), each with its maker, model, type, channel,
# quality, data source and collection; --search narrows the listing.
string(CONCAT _curves_collection_output
    "spcc\\.sony_imx571\\.red  filter  401-699 nm  Sony IMX571 red[\r\n]+"
    "    maker Sony, model Sony IMX571, colour sensor, channel red[\r\n]+"
    "    quality 2: scanned from a plot published by the maker or another reputable source[\r\n]+"
    "    data source: https://[^\r\n]+[\r\n]+"
    "    from the Siril SPCC database \\(osc_sensors/Sony_IMX571\\.json\\)[\r\n]+"
    ".*starbench\\.sony_imx571_mono  sensor  350-1100 nm  Sony IMX571 \\(mono\\) "
    "\\[approximation from Sony IMX455 \\(mono\\)\\][\r\n]+"
    "    maker Sony, model Sony IMX571 \\(mono\\), mono sensor[\r\n]+"
    "    quality 2: [^\r\n]+[\r\n]+"
    "    data source: https://arxiv\\.org/abs/2302\\.03700v2[\r\n]+"
    "    from the Starbench curve collection \\(Sony_IMX455_mono\\.json\\)")
starbench_cli_test(curves_collections EXIT_CODE 0
    ARGS curves --folder "${_curve_dir}/none" --search IMX571
    OPTIONS "-DSTDOUT_MATCHES=${_curves_collection_output}")
string(CONCAT _curves_collection_all_output
    "ideal_red.*spcc\\.astronomik_deepsky_rgb\\.[^\r\n]+[\r\n]+    maker Astronomik"
    ".*spcc\\.average_spiral_galaxy  white_reference")
starbench_cli_test(curves_collection_all EXIT_CODE 0
    ARGS curves --folder "${_curve_dir}/none"
    OPTIONS "-DSTDOUT_MATCHES=${_curves_collection_all_output}")
string(CONCAT _curves_show_collection_output
    "# source: From the Siril SPCC database \\(osc_sensors/Sony_IMX571\\.json\\): "
    "Sony IMX571, colour sensor, blue channel\\.")
starbench_cli_test(curves_show_collection EXIT_CODE 0
    ARGS curves --show spcc.sony_imx571.blue --folder "${_curve_dir}/none"
    OPTIONS "-DSTDOUT_MATCHES=${_curves_show_collection_output}")
string(CONCAT _curves_search_nothing_output
    "^imported curves: .*no curve's identifier, name, maker or model contains .nosuchcamera.")
starbench_cli_test(curves_search_nothing EXIT_CODE 0
    ARGS curves --folder "${_curve_dir}/none" --search NoSuchCamera
    OPTIONS "-DSTDOUT_MATCHES=${_curves_search_nothing_output}")
starbench_cli_test(curves_search_with_show EXIT_CODE 2
    ARGS curves --show ideal_red --search red
    OPTIONS "-DSTDERR_MATCHES=--search goes with the listing" -DSTDOUT_EMPTY=ON)

starbench_cli_test(curves_import EXIT_CODE 0
    ARGS curves --import "${_curve_dir}/Night Red.txt" --kind filter --replace
        --folder "${_curve_dir}/store"
    OPTIONS "-DSTDOUT_MATCHES=^imported night_red \\(filter, 4 points, 580-720 nm\\): Night Red")
set_tests_properties(cli.curves_import PROPERTIES FIXTURES_SETUP cli_curves)

starbench_cli_test(curves_imported EXIT_CODE 0
    ARGS curves --folder "${_curve_dir}/store"
    OPTIONS "-DSTDOUT_MATCHES=night_red +filter +580-720 nm +imported +Night Red")
set_tests_properties(cli.curves_imported PROPERTIES FIXTURES_REQUIRED cli_curves)

starbench_cli_test(curves_import_channel EXIT_CODE 0
    ARGS curves --import "${_curve_dir}/Night Red.txt" --kind filter --response colour_sensor
        --replace --folder "${_curve_dir}/channel_store"
    OPTIONS "-DSTDOUT_MATCHES=^imported night_red \\(filter, 4 points, 580-720 nm\\): Night Red")
set_tests_properties(cli.curves_import_channel PROPERTIES FIXTURES_SETUP cli_curves_channel)

starbench_cli_test(curves_imported_channel EXIT_CODE 0
    ARGS curves --folder "${_curve_dir}/channel_store"
    OPTIONS "-DSTDOUT_MATCHES=night_red +filter +580-720 nm +imported, colour sensor +Night Red")
set_tests_properties(cli.curves_imported_channel PROPERTIES FIXTURES_REQUIRED cli_curves_channel)

starbench_cli_test(curves_import_response_of_sensor EXIT_CODE 2
    ARGS curves --import "${_curve_dir}/Night Red.txt" --kind sensor --response filter
        --folder "${_curve_dir}/channel_store"
    OPTIONS "-DSTDERR_MATCHES=--response goes with --kind filter" -DSTDOUT_EMPTY=ON)

starbench_cli_test(curves_import_error EXIT_CODE 1
    ARGS curves --import "${_curve_dir}/broken.csv" --kind sensor --folder "${_curve_dir}/store"
    OPTIONS "-DSTDERR_MATCHES=broken\\.csv: line 3: 'x' in column 2 is not a number"
            -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)

starbench_cli_test(curves_import_without_kind EXIT_CODE 2
    ARGS curves --import "${_curve_dir}/broken.csv"
    OPTIONS "-DSTDERR_MATCHES=--import needs --kind" -DSTDOUT_EMPTY=ON)

# What a header suggests for the camera: the raw colour frame (BAYERPAT RGGB) with the camera
# named as a capture program names it, and the user's own camera table in the folder of imported
# curves, whose lines come first.
starbench_cli_test(curves_suggest_prepare EXIT_CODE 0
    ARGS apply image_header "${_cli_dir}/mosaic.fits" "${_curve_dir}/named.fits"
        --edits "set INSTRUME = 'ZWO CCD ASI2600MC Pro'")
set_tests_properties(cli.curves_suggest_prepare PROPERTIES
    FIXTURES_REQUIRED cli_mosaic FIXTURES_SETUP cli_suggest)
string(CONCAT _curves_suggest_output
    "^camera: suggested \\(certain\\): The mosaic pattern BAYERPAT RGGB says: a colour "
    "camera\\.[\r\n]+"
    "  take with: --camera colour[\r\n]+"
    "sensor: suggested: INSTRUME 'ZWO CCD ASI2600MC Pro' is the ZWO ASI2600MC Pro, a colour "
    "camera with the sensor Sony IMX571\\.[\r\n]+"
    "  take with: --camera colour --colour-sensor spcc\\.sony_imx571[\r\n]*$")
starbench_cli_test(curves_suggest EXIT_CODE 0
    ARGS curves --suggest "${_curve_dir}/named.fits" --folder "${_curve_dir}/none"
    OPTIONS "-DSTDOUT_MATCHES=${_curves_suggest_output}")
set_tests_properties(cli.curves_suggest PROPERTIES FIXTURES_REQUIRED cli_suggest)
file(MAKE_DIRECTORY "${_curve_dir}/own")
file(WRITE "${_curve_dir}/own/cameras.tsv"
    "maker\tcamera\tsensor\tkind\tsource\n"
    "ZWO\tASI2600MC Pro\tSony IMX585\tcolour\tmy own\n")
starbench_cli_test(curves_suggest_own_table EXIT_CODE 0
    ARGS curves --suggest "${_curve_dir}/named.fits" --folder "${_curve_dir}/own"
    OPTIONS "-DSTDOUT_MATCHES=ZWO ASI2600MC Pro, a colour camera with the sensor Sony IMX585")
set_tests_properties(cli.curves_suggest_own_table PROPERTIES FIXTURES_REQUIRED cli_suggest)
starbench_cli_test(curves_suggest_with_search EXIT_CODE 2
    ARGS curves --suggest "${_curve_dir}/named.fits" --search red
    OPTIONS "-DSTDERR_MATCHES=--search goes with the listing" -DSTDOUT_EMPTY=ON)
# The star catalogue: queries, a local catalogue and the cache, with the fake curl program
# (fake_curl.cpp) in place of curl, so that nothing goes to the network. Each folder starts empty
# (clear-cache empties any catalogue folder). Every test names its local folder, so that a
# catalogue downloaded into the standard folder plays no part.
set(_catalogue_dir "${_cli_dir}/catalogue")
set(_catalogue_environment
    "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0"
    "STARBENCH_CURL=${STARBENCH_TEST_PATH_PREFIX}$<TARGET_FILE:fake_curl>")
function(starbench_catalogue_test name)
    starbench_cli_test(${name} ${ARGN})
    set_tests_properties(cli.${name} PROPERTIES ENVIRONMENT "${_catalogue_environment}")
endfunction()

# Gradient removal against the H-alpha all-sky map, with the fake curl as hips2fits: offline
# with an empty cache it refuses and names the switch; online it says what it sends, asks once
# and keeps the cutout in the cache, which serves the next run offline.
set(_survey_dir "${_cli_dir}/survey")
add_test(NAME cli.prepare_survey_cache
    COMMAND "${CMAKE_COMMAND}" -E remove_directory "${_survey_dir}/cache")
set_tests_properties(cli.prepare_survey_cache PROPERTIES FIXTURES_SETUP cli_survey_empty)
add_test(NAME cli.prepare_survey_image
    COMMAND make_cli_test_image "${_cli_dir}/survey_halpha.fits" --sky halpha)
set_tests_properties(cli.prepare_survey_image PROPERTIES FIXTURES_SETUP cli_survey_image)
set(_survey_options --reference-source halpha_survey --local "${_survey_dir}/no_local"
    --cache "${_survey_dir}/cache")
string(CONCAT _survey_offline_output
    "Finkbeiner \\(2003\\) for the field around RA 83\\.8°, Dec 22° is not in the cache, and "
    "online queries are off\\. Allow them \\(.*on the command line without --offline")
starbench_catalogue_test(apply_survey_reference_offline EXIT_CODE 1
    ARGS apply reference_gradient_removal "${_cli_dir}/survey_halpha.fits"
        "${_cli_dir}/never.fits" ${_survey_options} --offline
    OPTIONS "-DSTDERR_MATCHES=${_survey_offline_output}" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_survey_reference_offline PROPERTIES
    FIXTURES_REQUIRED "cli_survey_empty;cli_survey_image" FIXTURES_SETUP cli_survey_refused)
string(CONCAT _survey_online_output
    "^Asking hips2fits at the CDS \\(alasky\\.cds\\.unistra\\.fr\\) for the H-alpha all-sky map "
    "of Finkbeiner \\(2003\\) of the field around RA 83\\.8, Dec 22 \\([0-9.]+ x [0-9.]+ "
    "degrees\\): only the field's centre, size and orientation are sent.*kept in the cache"
    ".*The image: scale 0\\.00")
starbench_catalogue_test(apply_survey_reference EXIT_CODE 0
    ARGS apply reference_gradient_removal "${_cli_dir}/survey_halpha.fits"
        "${_cli_dir}/survey_corrected.fits" ${_survey_options}
    OPTIONS "-DSTDERR_MATCHES=${_survey_online_output}"
        "-DREMOVE_FIRST=${_cli_dir}/survey_corrected.fits" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_survey_reference PROPERTIES
    FIXTURES_REQUIRED "cli_survey_refused;cli_survey_image" FIXTURES_SETUP cli_survey_cached)
# The cache's message holds a semicolon, which a CMake list would split: "." stands for it.
string(CONCAT _survey_cached_output
    "Took the H-alpha all-sky map of Finkbeiner \\(2003\\) for this field from the cache. "
    "nothing was sent")
starbench_catalogue_test(apply_survey_reference_cached EXIT_CODE 0
    ARGS apply reference_gradient_removal "${_cli_dir}/survey_halpha.fits"
        "${_cli_dir}/survey_again.fits" ${_survey_options} --offline
    OPTIONS "-DSTDERR_MATCHES=${_survey_cached_output}"
        "-DREMOVE_FIRST=${_cli_dir}/survey_again.fits" -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.apply_survey_reference_cached PROPERTIES
    FIXTURES_REQUIRED "cli_survey_cached;cli_survey_image")

starbench_catalogue_test(catalogue_clear_cache EXIT_CODE 0
    ARGS catalogue clear-cache --cache "${_catalogue_dir}/cache"
    OPTIONS "-DSTDOUT_MATCHES=^cleared: +[^\r\n]*cache \\([0-9.]+ MiB\\)")
set_tests_properties(cli.catalogue_clear_cache PROPERTIES FIXTURES_SETUP cli_catalogue_empty)

string(CONCAT _catalogue_query_output
    "^source_id +ra +dec +G +BP +RP +pmra +pmdec +distance' +spectrum[\r\n]+"
    "[0-9]+ +8[34]\\.[0-9]+ +-[56]\\.[0-9]+ +[0-9.]+ .*"
    "stars: +[0-9]+ \\(complete through G 11\\)[\r\n]+"
    "tiles: +0 local, 0 cached, 4 fetched in 1 request")
starbench_catalogue_test(catalogue_query EXIT_CODE 0
    ARGS catalogue query --centre 05:35:12,-05:24 --radius 0.5 --limit 11
        --cache "${_catalogue_dir}/cache" --local "${_catalogue_dir}/no_local"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_query_output}"
            "-DSTDERR_MATCHES=^Asking the Gaia archive \\(gea\\.esac\\.esa\\.int, or the files of Gaia DR3 at cdn\\.gea\\.esac\\.esa\\.int, or VizieR where it does not answer\\) for the stars")
set_tests_properties(cli.catalogue_query PROPERTIES
    FIXTURES_REQUIRED cli_catalogue_empty FIXTURES_SETUP cli_catalogue_cached)

string(CONCAT _catalogue_cached_output
    "^source_id[^\r\n]*[\r\n]+[0-9][^\r\n]+[\r\n]+[0-9][^\r\n]+[\r\n]+[0-9][^\r\n]+[\r\n]+"
    "stars: +3 \\(complete through G 10\\)[\r\n]+"
    "tiles: +0 local, [1-4] cached, 0 fetched in 0 requests")
starbench_catalogue_test(catalogue_query_cached EXIT_CODE 0
    ARGS catalogue query --centre 83.8,-5.4 --radius 0.4 --limit 10 --count 3 --offline
        --cache "${_catalogue_dir}/cache" --local "${_catalogue_dir}/no_local"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_cached_output}")
set_tests_properties(cli.catalogue_query_cached PROPERTIES FIXTURES_REQUIRED cli_catalogue_cached)

string(CONCAT _catalogue_csv_output
    "^source_id,ra,dec,g,bp,rp,pmra,pmdec,distance,has_xp_sampled,flux_336,flux_338,"
    "[^\r\n]*,flux_1020[\r\n]+[0-9]+,8[34]\\.[0-9]+,-[56]\\.[0-9]+,")
# The progress line says where the stars came from; the summary follows.
string(CONCAT _catalogue_csv_summary
    "^The stars down to G = 10 come from the local catalogue \\([1-9] sky tiles?\\)[\r\n]+"
    "stars: +[0-9]+ \\(complete through G 10\\)[\r\n]+tiles: +[1-9] local")
starbench_catalogue_test(catalogue_query_csv EXIT_CODE 0
    ARGS catalogue query --centre 83.8,-5.4 --radius 0.3 --limit 10 --spectra --csv --offline
        --cache "${_catalogue_dir}/cache" --local "${_catalogue_dir}/local"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_csv_output}"
            "-DSTDERR_MATCHES=${_catalogue_csv_summary}")
set_tests_properties(cli.catalogue_query_csv PROPERTIES FIXTURES_REQUIRED cli_catalogue_local)

starbench_catalogue_test(catalogue_query_offline EXIT_CODE 1
    ARGS catalogue query --centre 10,10 --radius 0.5 --offline --cache "${_catalogue_dir}/cache"
        --local "${_catalogue_dir}/no_local"
    OPTIONS "-DSTDERR_MATCHES=online queries are off\\. Download this part of the sky"
            -DSTDERR_ONE_LINE=ON -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.catalogue_query_offline PROPERTIES FIXTURES_REQUIRED cli_catalogue_empty)

starbench_catalogue_test(catalogue_query_bad_centre EXIT_CODE 2
    ARGS catalogue query --centre 25:00:00,10 --radius 1
    OPTIONS "-DSTDERR_MATCHES=--centre takes the right ascension and declination"
            -DSTDOUT_EMPTY=ON)

starbench_catalogue_test(catalogue_coverage_wrong_option EXIT_CODE 2
    ARGS catalogue coverage --limit 12
    OPTIONS "-DSTDERR_MATCHES=catalogue coverage does not take --limit" -DSTDOUT_EMPTY=ON)

starbench_catalogue_test(catalogue_unknown_action EXIT_CODE 2
    ARGS catalogue fetch
    OPTIONS "-DSTDERR_MATCHES=unknown action 'fetch' of catalogue" -DSTDOUT_EMPTY=ON)

# Downloading: the plan of the whole sky sends nothing; a region is downloaded (one request for
# the stars and one for the spectra, with a pause of a second between them), and downloaded
# again without a request.
string(CONCAT _catalogue_plan_output
    "region: +the whole sky, 49152 sky tiles, down to G = 12 \\(about 2500000 stars\\)[\r\n]+"
    "stored: +0 sky tiles[\r\n]+"
    "to fetch: +49152 sky tiles in at least 63 requests, about 2500000 stars, about 127\\.6 MiB")
starbench_catalogue_test(catalogue_download_plan EXIT_CODE 0
    ARGS catalogue download --whole-sky --limit 12 --plan --local "${_catalogue_dir}/download"
        --cache "${_catalogue_dir}/no_cache"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_plan_output}")
set_tests_properties(cli.catalogue_download_plan PROPERTIES
    FIXTURES_REQUIRED cli_catalogue_no_download)

starbench_catalogue_test(catalogue_clear_download EXIT_CODE 0
    ARGS catalogue clear-cache --cache "${_catalogue_dir}/download")
set_tests_properties(cli.catalogue_clear_download PROPERTIES
    FIXTURES_SETUP cli_catalogue_no_download)

string(CONCAT _catalogue_download_output
    "^folder: +[^\r\n]*download[\r\n]+"
    "tiles: +12 \\(0 stored, 0 copied from the cache, 12 fetched\\)[\r\n]+"
    "complete: +G <= 12[\r\n]+spectra: +50 fetched")
starbench_catalogue_test(catalogue_download EXIT_CODE 0
    ARGS catalogue download --centre 83.8,-5.4 --radius 1 --limit 12 --spectra --most-spectra 50
        --local "${_catalogue_dir}/download" --cache "${_catalogue_dir}/no_cache"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_download_output}"
            "-DSTDERR_MATCHES=^folder: [^\r\n]*[\r\n]+region: +RA 83\\.8, Dec -5\\.4, radius 1")
set_tests_properties(cli.catalogue_download PROPERTIES
    FIXTURES_REQUIRED cli_catalogue_no_download FIXTURES_SETUP cli_catalogue_downloaded)
# The plan reads the folder that the download fills.
set_tests_properties(cli.catalogue_download PROPERTIES DEPENDS cli.catalogue_download_plan)

string(CONCAT _catalogue_download_again_output
    "tiles: +12 \\(12 stored, 0 copied from the cache, 0 fetched\\)[\r\n]+"
    "complete: +G <= 12[\r\n]+spectra: +0 fetched, 0 copied from the cache[\r\n]+"
    "requests: +0 ")
starbench_catalogue_test(catalogue_download_again EXIT_CODE 0
    ARGS catalogue download --centre 83.8,-5.4 --radius 1 --limit 12 --spectra --most-spectra 50
        --local "${_catalogue_dir}/download" --cache "${_catalogue_dir}/no_cache"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_download_again_output}")
set_tests_properties(cli.catalogue_download_again PROPERTIES
    FIXTURES_REQUIRED cli_catalogue_downloaded)

# Offline, a query in the downloaded region needs nothing else.
starbench_catalogue_test(catalogue_query_downloaded EXIT_CODE 0
    ARGS catalogue query --centre 83.8,-5.4 --radius 0.5 --limit 12 --offline
        --local "${_catalogue_dir}/download" --cache "${_catalogue_dir}/no_cache"
    OPTIONS "-DSTDOUT_MATCHES=tiles: +[1-9][0-9]* local, 0 cached, 0 fetched in 0 requests")
set_tests_properties(cli.catalogue_query_downloaded PROPERTIES
    FIXTURES_REQUIRED cli_catalogue_downloaded)

starbench_catalogue_test(catalogue_download_whole_sky_spectra EXIT_CODE 2
    ARGS catalogue download --whole-sky --limit 12 --spectra --local "${_catalogue_dir}/download"
        --cache "${_catalogue_dir}/no_cache"
    OPTIONS "-DSTDERR_MATCHES=spectra are downloaded for a region only" -DSTDOUT_EMPTY=ON)

starbench_catalogue_test(catalogue_download_without_region EXIT_CODE 2
    ARGS catalogue download --limit 12
    OPTIONS "-DSTDERR_MATCHES=catalogue download needs --whole-sky, or --centre and --radius"
            -DSTDOUT_EMPTY=ON)

starbench_catalogue_test(catalogue_clear_local EXIT_CODE 0
    ARGS catalogue clear-cache --cache "${_catalogue_dir}/local")
set_tests_properties(cli.catalogue_clear_local PROPERTIES FIXTURES_SETUP cli_catalogue_no_local)

string(CONCAT _catalogue_build_output
    "^folder: +[^\r\n]*local[\r\n]+tiles: +12 \\(0 kept, 0 copied from the cache, 12 fetched\\)"
    "[\r\n]+complete: +G <= 12[\r\n]+spectra: +[1-9][0-9]*[\r\n]+requests: +[0-9]+")
starbench_catalogue_test(catalogue_build EXIT_CODE 0
    ARGS catalogue build "${_catalogue_dir}/local" --centre 83.8,-5.4 --radius 1 --limit 12
        --spectra --cache "${_catalogue_dir}/no_cache"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_build_output}")
set_tests_properties(cli.catalogue_build PROPERTIES
    FIXTURES_REQUIRED cli_catalogue_no_local FIXTURES_SETUP cli_catalogue_local)

string(CONCAT _catalogue_coverage_output
    "tiles: +12 \\(HEALPix order 6, [0-9.]+ square degrees\\)[\r\n]+"
    "complete: +G <= 12 in every tile")
starbench_catalogue_test(catalogue_coverage EXIT_CODE 0
    ARGS catalogue coverage "${_catalogue_dir}/local"
    OPTIONS "-DSTDOUT_MATCHES=${_catalogue_coverage_output}")
set_tests_properties(cli.catalogue_coverage PROPERTIES FIXTURES_REQUIRED cli_catalogue_local)

# The astrometric solution in the header keywords.
add_test(NAME cli.prepare_solved_input
    COMMAND make_cli_test_image "${_cli_dir}/solved.fits" --solved)
set_tests_properties(cli.prepare_solved_input PROPERTIES FIXTURES_SETUP cli_solved_input)
string(CONCAT _info_solved_output
    "solution: +TAN[\r\n]+"
    "centre: +83\\.822080 -5\\.391110 \\(05:35:17\\.30 -05:23:28\\.0\\)[\r\n]+"
    "scale: +1\\.5000 arcsec/pixel[\r\n]+"
    "rotation: +30\\.00 degrees east of north, mirrored[\r\n]+"
    "radius: +0\\.0018 degrees[\r\n]+epoch: +2024\\.0")
starbench_cli_test(info_solved EXIT_CODE 0
    ARGS info "${_cli_dir}/solved.fits"
    OPTIONS "-DSTDOUT_MATCHES=${_info_solved_output}")
set_tests_properties(cli.info_solved PROPERTIES FIXTURES_REQUIRED cli_solved_input)

# A mosaic of two solved fields: each put onto the grid of both by apply, naming both with one
# --fields each, then joined with its maps; fields off the grid are refused with what to do.
foreach(_field 1 2)
    add_test(NAME cli.prepare_field_${_field}
        COMMAND make_cli_test_image "${_cli_dir}/field_${_field}.fits" --field ${_field})
    set_tests_properties(cli.prepare_field_${_field} PROPERTIES FIXTURES_SETUP cli_fields)
endforeach()
foreach(_field 1 2)
    starbench_cli_test(sky_grid_reprojection_${_field} EXIT_CODE 0
        ARGS apply sky_grid_reprojection "${_cli_dir}/field_${_field}.fits"
            "${_cli_dir}/field_${_field}_grid.fits"
            --fields "${_cli_dir}/field_1.fits" --fields "${_cli_dir}/field_2.fits")
    set_tests_properties(cli.sky_grid_reprojection_${_field} PROPERTIES
        FIXTURES_REQUIRED cli_fields FIXTURES_SETUP cli_fields_on_grid)
endforeach()
starbench_cli_test(join_fields EXIT_CODE 0
    ARGS join-fields "${_cli_dir}/joined_fields.fits" "${_cli_dir}/field_1_grid.fits"
        "${_cli_dir}/field_2_grid.fits" --feather 5 --maps --overwrite
    OPTIONS "-DSTDOUT_MATCHES=fields: +2[\r\n]+size: +[0-9]+ x [0-9]+"
        "-DSTDERR_MATCHES=overlap")
set_tests_properties(cli.join_fields PROPERTIES
    FIXTURES_REQUIRED cli_fields_on_grid FIXTURES_SETUP cli_joined_fields)
starbench_cli_test(join_fields_maps EXIT_CODE 0
    ARGS info "${_cli_dir}/joined_fields_coverage.fits"
    OPTIONS "-DSTDOUT_MATCHES=channels: +1")
set_tests_properties(cli.join_fields_maps PROPERTIES FIXTURES_REQUIRED cli_joined_fields)
# The placement refined from the stars of the overlaps (these small fields share too few: each
# keeps its solution, and the report says so), seam lines, and a seam that is neither.
starbench_cli_test(sky_grid_reprojection_refined EXIT_CODE 0
    ARGS apply sky_grid_reprojection "${_cli_dir}/field_1.fits"
        "${_cli_dir}/field_1_refined.fits" --placement refined
        --fields "${_cli_dir}/field_1.fits" --fields "${_cli_dir}/field_2.fits"
    OPTIONS "-DSTDERR_MATCHES=placement refined from the stars of 0 overlaps.*too few to measure"
        "-DREMOVE_FIRST=${_cli_dir}/field_1_refined.fits")
set_tests_properties(cli.sky_grid_reprojection_refined PROPERTIES FIXTURES_REQUIRED cli_fields)
starbench_cli_test(join_fields_seam EXIT_CODE 0
    ARGS join-fields "${_cli_dir}/joined_seam.fits" "${_cli_dir}/field_1_grid.fits"
        "${_cli_dir}/field_2_grid.fits" --seam line --overwrite
    OPTIONS "-DSTDOUT_MATCHES=fields: +2"
        "-DSTDERR_MATCHES=seam lines with a band of 8 px.*from one field alone")
set_tests_properties(cli.join_fields_seam PROPERTIES FIXTURES_REQUIRED cli_fields_on_grid)
starbench_cli_test(join_fields_bad_seam EXIT_CODE 2
    ARGS join-fields "${_cli_dir}/never_joined.fits" "${_cli_dir}/field_1_grid.fits"
        "${_cli_dir}/field_2_grid.fits" --seam wide
    OPTIONS "-DSTDERR_MATCHES=--seam: mean or line")
starbench_cli_test(join_fields_off_grid EXIT_CODE 1
    ARGS join-fields "${_cli_dir}/never_joined.fits" "${_cli_dir}/field_1.fits"
        "${_cli_dir}/field_2.fits"
    OPTIONS "-DSTDERR_MATCHES=is not on a sky grid: apply Reproject to Sky Grid")
set_tests_properties(cli.join_fields_off_grid PROPERTIES FIXTURES_REQUIRED cli_fields)
# Both fields matched to each other, each saved under its own name in a folder of its own.
starbench_cli_test(match_fields EXIT_CODE 0
    ARGS match-fields "${_cli_dir}/matched" "${_cli_dir}/field_1_grid.fits"
        "${_cli_dir}/field_2_grid.fits" --background constant --reference mean --overwrite
    OPTIONS "-DSTDOUT_MATCHES=matched.field_1_grid\\.fits[\r\n]+.*matched.field_2_grid\\.fits"
        "-DSTDERR_MATCHES=Match Fields: 2 fields, 1 overlap")
set_tests_properties(cli.match_fields PROPERTIES
    FIXTURES_REQUIRED cli_fields_on_grid FIXTURES_SETUP cli_matched_fields)
starbench_cli_test(match_fields_saved EXIT_CODE 0
    ARGS info "${_cli_dir}/matched/field_2_grid.fits"
    OPTIONS "-DSTDOUT_MATCHES=channels: +1")
set_tests_properties(cli.match_fields_saved PROPERTIES FIXTURES_REQUIRED cli_matched_fields)
# The catalogue as the reference: offline, with neither a local catalogue nor a cache, it is
# refused with what to do, never matched otherwise; its options without it are refused.
starbench_cli_test(match_fields_catalogue_offline EXIT_CODE 1
    ARGS match-fields "${_cli_dir}/never_matched" "${_cli_dir}/field_1_grid.fits"
        "${_cli_dir}/field_2_grid.fits" --reference catalogue --offline
        --local "${_cli_dir}/no_catalogue" --cache "${_cli_dir}/no_catalogue_cache"
    OPTIONS "-DSTDERR_MATCHES=cannot give the stars of the field.*Choose another Reference")
set_tests_properties(cli.match_fields_catalogue_offline PROPERTIES
    FIXTURES_REQUIRED cli_fields_on_grid)
# Without gains there is nothing to ask the catalogue for.
starbench_cli_test(match_fields_catalogue_without_gains EXIT_CODE 0
    ARGS match-fields "${_cli_dir}/matched_without_gains" "${_cli_dir}/field_1_grid.fits"
        "${_cli_dir}/field_2_grid.fits" --gains off --reference catalogue --offline --overwrite
        --local "${_cli_dir}/no_catalogue" --cache "${_cli_dir}/no_catalogue_cache"
    OPTIONS "-DSTDERR_MATCHES=gains held at 1")
set_tests_properties(cli.match_fields_catalogue_without_gains PROPERTIES
    FIXTURES_REQUIRED cli_fields_on_grid)
starbench_cli_test(match_fields_local_without_catalogue EXIT_CODE 2
    ARGS match-fields "${_cli_dir}/never_matched" "${_cli_dir}/field_1_grid.fits"
        "${_cli_dir}/field_2_grid.fits" --local "${_cli_dir}/no_catalogue"
    OPTIONS "-DSTDERR_MATCHES=--local is for --reference catalogue")
starbench_cli_test(match_fields_off_grid EXIT_CODE 1
    ARGS match-fields "${_cli_dir}/never_matched" "${_cli_dir}/field_1.fits"
        "${_cli_dir}/field_2.fits"
    OPTIONS "-DSTDERR_MATCHES=is not on a sky grid: apply Reproject to Sky Grid")
set_tests_properties(cli.match_fields_off_grid PROPERTIES FIXTURES_REQUIRED cli_fields)
starbench_cli_test(match_fields_one_field EXIT_CODE 2
    ARGS match-fields "${_cli_dir}/never_matched" "${_cli_dir}/field_1.fits"
    OPTIONS "-DSTDERR_MATCHES=at least two fields")

# The header: shown as text and JSON, and edited into a new file.
string(CONCAT _header_output
    "^OBJECT  = 'test pattern'[\r\n]+EXPTIME = 120\\.0 / \\[s\\][\r\n]+GAIN    = 100[\r\n]+"
    "HISTORY written for the command-line tests[\r\n]+$")
starbench_cli_test(header EXIT_CODE 0
    ARGS header "${_cli_dir}/input.fits"
    OPTIONS "-DSTDOUT_MATCHES=${_header_output}")
set_tests_properties(cli.header PROPERTIES FIXTURES_REQUIRED cli_input)
string(CONCAT _header_json_output
    "\"name\": \"EXPTIME\", \"type\": \"real\", \"value\": 120, \"comment\": \"\\[s\\]\", "
    "\"read_by\": .*\"identifier\": \"Image:Width\", \"type\": \"UInt32\", \"size\": \"\", "
    "\"value\": \"7\"")
starbench_cli_test(header_json EXIT_CODE 0
    ARGS header "${_cli_dir}/input.fits" --json --properties
    OPTIONS "-DSTDOUT_MATCHES=${_header_json_output}")
set_tests_properties(cli.header_json PROPERTIES FIXTURES_REQUIRED cli_input)
starbench_cli_test(header_edit EXIT_CODE 0
    ARGS header "${_cli_dir}/input.fits" "${_cli_dir}/header_edited.${_f32}"
        --edit "set FILTER = 'Ha' / filter used" --edit "remove HISTORY"
        --edit "move FILTER at start"
    OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/header_edited.${_f32}")
set_tests_properties(cli.header_edit PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_header_edited)
string(CONCAT _header_edited_output
    "^FILTER  = 'Ha' / filter used[\r\n]+OBJECT  = 'test pattern'[\r\n]+"
    "EXPTIME = 120\\.0 / \\[s\\][\r\n]+GAIN    = 100[\r\n]+$")
# A part of a flux calibration changed: both commands that edit a header make the edit and warn.
string(CONCAT _flux_edited_warning
    "^starbench-cli: warning: Image Header changed a part of the flux calibration in the header "
    "\\(PHOTZP\\)")
starbench_cli_test(header_flux_prepare EXIT_CODE 0
    ARGS header "${_cli_dir}/input.fits" "${_cli_dir}/header_flux.${_f32}"
        --edit "set PHOTZP = 21.5" --edit "set FLUXCAL = 'ABSOLUTE'"
    OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_cli_dir}/header_flux.${_f32}")
set_tests_properties(cli.header_flux_prepare PROPERTIES
    FIXTURES_REQUIRED cli_input FIXTURES_SETUP cli_header_flux)
starbench_cli_test(header_flux_edited EXIT_CODE 0
    ARGS header "${_cli_dir}/header_flux.${_f32}" "${_cli_dir}/header_flux_edited.${_f32}"
        --edit "set PHOTZP = 20.0"
    OPTIONS "-DSTDERR_MATCHES=${_flux_edited_warning}" -DSTDERR_ONE_LINE=ON
            "-DREMOVE_FIRST=${_cli_dir}/header_flux_edited.${_f32}")
set_tests_properties(cli.header_flux_edited PROPERTIES FIXTURES_REQUIRED cli_header_flux)
starbench_cli_test(apply_header_flux_edited EXIT_CODE 0
    ARGS apply image_header "${_cli_dir}/header_flux.${_f32}"
        "${_cli_dir}/header_flux_applied.${_f32}" --edits "remove PHOTZP"
    OPTIONS "-DSTDERR_MATCHES=${_flux_edited_warning}" -DSTDERR_ONE_LINE=ON
            "-DREMOVE_FIRST=${_cli_dir}/header_flux_applied.${_f32}")
set_tests_properties(cli.apply_header_flux_edited PROPERTIES FIXTURES_REQUIRED cli_header_flux)
starbench_cli_test(header_edited EXIT_CODE 0
    ARGS header "${_cli_dir}/header_edited.${_f32}"
    OPTIONS "-DSTDOUT_MATCHES=${_header_edited_output}")
set_tests_properties(cli.header_edited PROPERTIES FIXTURES_REQUIRED cli_header_edited)
starbench_cli_test(header_edited_samples EXIT_CODE 0
    ARGS info "${_cli_dir}/header_edited.${_f32}"
    OPTIONS "-DSTDOUT_MATCHES=samples: +u16")
set_tests_properties(cli.header_edited_samples PROPERTIES FIXTURES_REQUIRED cli_header_edited)
starbench_cli_test(header_output_exists EXIT_CODE 1
    ARGS header "${_cli_dir}/input.fits" "${_cli_dir}/header_edited.${_f32}" --edit "remove GAIN"
    OPTIONS "-DSTDERR_MATCHES=the file exists already; use --overwrite" -DSTDERR_ONE_LINE=ON)
set_tests_properties(cli.header_output_exists PROPERTIES FIXTURES_REQUIRED cli_header_edited)
starbench_cli_test(header_bad_edit EXIT_CODE 2
    ARGS header "${_cli_dir}/input.fits" "${_cli_dir}/header_bad.fits" --edit "set GAIN = high"
    OPTIONS "-DSTDERR_MATCHES=The edits have a mistake: 'high' is no value")
set_tests_properties(cli.header_bad_edit PROPERTIES FIXTURES_REQUIRED cli_input)
starbench_cli_test(header_solution EXIT_CODE 1
    ARGS header "${_cli_dir}/solved.fits" "${_cli_dir}/header_solved.fits"
        --edit "set CRVAL1 = 10.0"
    OPTIONS "-DSTDERR_MATCHES=CRVAL1 is part of the astrometric solution"
            "-DREMOVE_FIRST=${_cli_dir}/header_solved.fits")
set_tests_properties(cli.header_solution PROPERTIES FIXTURES_REQUIRED cli_solved_input)

# Annotation and its object catalogue, which no test downloads: the folder stays empty, a
# download through the fake curl is refused, a file that is not the catalogue's is refused, and
# annotate draws the objects it is given, or says why it draws none.
set(_objects_dir "${_cli_dir}/objects")
string(CONCAT _objects_status_output
    "missing: +NGC\\.csv \\(3876288 bytes, OpenNGC.*"
    "missing: +ybsc5\\.gz .*complete: +no")
starbench_cli_test(objects_status EXIT_CODE 0
    ARGS objects status --folder "${_objects_dir}"
    OPTIONS "-DSTDOUT_MATCHES=${_objects_status_output}")
starbench_catalogue_test(objects_download_refused EXIT_CODE 1
    ARGS objects download --folder "${_objects_dir}"
    OPTIONS "-DSTDERR_MATCHES=HTTP 404; nothing of it was kept")
starbench_cli_test(objects_install_wrong EXIT_CODE 1
    ARGS objects install "${_cli_dir}/solved.fits" --folder "${_objects_dir}"
    OPTIONS "-DSTDERR_MATCHES=is none of the files of the object catalogue")
set_tests_properties(cli.objects_install_wrong PROPERTIES FIXTURES_REQUIRED cli_solved_input)
# The further catalogues: listed, each fetched only when named, and refused when named wrongly.
starbench_cli_test(objects_sets EXIT_CODE 0
    ARGS objects sets --folder "${_objects_dir}"
    OPTIONS "-DSTDOUT_MATCHES=missing: +sharpless \\(.*missing: +constellations")
starbench_cli_test(objects_set_status EXIT_CODE 0
    ARGS objects status --set sharpless --folder "${_objects_dir}"
    OPTIONS "-DSTDOUT_MATCHES=missing: +VII_20\\.ReadMe .*vizier\\.cfa\\.harvard.*complete: +no")
starbench_catalogue_test(objects_set_download_refused EXIT_CODE 1
    ARGS objects download --set sharpless --folder "${_objects_dir}"
    OPTIONS "-DSTDERR_MATCHES=VII_20\\.ReadMe.*HTTP 404")
# The figure lines of the constellations: a set of the same download, from d3-celestial.
string(CONCAT _objects_lines_output
    "missing: +d3-celestial\\.ReadMe .*raw\\.githubusercontent\\.com.*"
    "d3-celestial\\.constellations\\.lines\\.json.*complete: +no")
starbench_cli_test(objects_lines_status EXIT_CODE 0
    ARGS objects status --set constellation_lines --folder "${_objects_dir}"
    OPTIONS "-DSTDOUT_MATCHES=${_objects_lines_output}")
starbench_cli_test(objects_set_unknown EXIT_CODE 2
    ARGS objects status --set pgc --folder "${_objects_dir}"
    OPTIONS "-DSTDERR_MATCHES=there is no set 'pgc'")
# The objects' fields are separated by '|', which starbench_cli_test uses itself: run directly.
add_test(NAME cli.annotate_given_objects
    COMMAND starbench-cli apply annotate "${_cli_dir}/solved.fits" "${_cli_dir}/annotated.fits"
        --objects "galaxy | NGC 1 | | Invented | 83.82208 | -5.39111 | 0.1 | | | |")
set_tests_properties(cli.annotate_given_objects PROPERTIES
    FIXTURES_REQUIRED cli_solved_input
    PASS_REGULAR_EXPRESSION "Annotation: 0 of 1 objects in the field labelled"
    ENVIRONMENT "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0")
starbench_cli_test(annotate_without_catalogue EXIT_CODE 0
    ARGS apply annotate "${_cli_dir}/solved.fits" "${_cli_dir}/annotated_empty.fits"
    OPTIONS "-DSTDERR_MATCHES=Annotation drew no objects: The object catalogue is not installed"
            "-DREMOVE_FIRST=${_cli_dir}/annotated_empty.fits")
set_tests_properties(cli.annotate_without_catalogue PROPERTIES
    FIXTURES_REQUIRED cli_solved_input
    ENVIRONMENT "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0;STARBENCH_OBJECT_CATALOGUE=${_objects_dir}")
# Chart draws the figure lines; without them it draws the picture and says what to fetch.
starbench_cli_test(annotate_without_figure_lines EXIT_CODE 0
    ARGS apply annotate "${_cli_dir}/solved.fits" "${_cli_dir}/annotated_chart.fits" --style chart
    OPTIONS "-DSTDERR_MATCHES=drew no constellation lines.*--set constellation_lines"
            "-DREMOVE_FIRST=${_cli_dir}/annotated_chart.fits")
set_tests_properties(cli.annotate_without_figure_lines PROPERTIES
    FIXTURES_REQUIRED cli_solved_input
    ENVIRONMENT "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0;STARBENCH_OBJECT_CATALOGUE=${_objects_dir}")
starbench_cli_test(annotate_without_solution EXIT_CODE 0
    ARGS apply annotate "${_cli_dir}/input.fits" "${_cli_dir}/annotated_unsolved.fits"
    OPTIONS "-DSTDERR_MATCHES=the picture has no astrometric solution"
            "-DREMOVE_FIRST=${_cli_dir}/annotated_unsolved.fits")
set_tests_properties(cli.annotate_without_solution PROPERTIES FIXTURES_REQUIRED cli_input)

# The plate solver on a synthetic field (make_plate_field.cpp) with a local catalogue of its sky
# built through the fake archive; --offline keeps every test away from the network.
add_executable(make_plate_field make_plate_field.cpp plate_test_support.cpp plate_test_support.h
    catalogue_test_support.cpp catalogue_test_support.h)
target_link_libraries(make_plate_field PRIVATE starbench::engine ZLIB::ZLIB)
target_include_directories(make_plate_field PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
starbench_target_warnings(make_plate_field)
starbench_target_exact_arithmetic(make_plate_field)

set(_plate_dir "${_cli_dir}/plate")
add_test(NAME cli.prepare_plate_field
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_plate_dir}")
add_test(NAME cli.make_plate_field
    COMMAND make_plate_field "${_plate_dir}/field.fits" "${_plate_dir}/catalogue")
set_tests_properties(cli.prepare_plate_field PROPERTIES FIXTURES_SETUP cli_plate_clean)
set_tests_properties(cli.make_plate_field PROPERTIES
    FIXTURES_REQUIRED cli_plate_clean FIXTURES_SETUP cli_plate_field)

# The hint from the header: OBJCTRA and OBJCTDEC, FOCALLEN and XPIXSZ.
string(CONCAT _solve_output
    "^solution: +TAN-SIP[\r\n]+"
    "centre: +(150\\.0000|149\\.9999)[0-9]* (30\\.0000|29\\.9999)[0-9]* "
    "\\(10:00:00\\.0[0-9] \\+30:00:00\\.[0-9]\\)[\r\n]+"
    "scale: +2\\.0000 arcsec/pixel[\r\n]+"
    "rotation: +30\\.00 degrees east of north[\r\n]+"
    "radius: +0\\.2222 degrees[\r\n]+sip order: +2[\r\n]+epoch: +2024\\.1[0-9]+[\r\n]+"
    "matched: +[1-9][0-9][0-9] stars of [0-9]+ found[\r\n]+"
    "catalogue: down to G 1[0-9]\\.[0-9] from the local catalogue[\r\n]+"
    "residual: +0\\.[0-9]+ arcsec RMS \\(0\\.[0-9]+ pixels\\)[\r\n]+"
    "hint off: +0\\.1[0-9]+ degrees, scale x 0\\.9[67][0-9]+[\r\n]*$")
starbench_cli_test(solve EXIT_CODE 0
    ARGS solve "${_plate_dir}/field.fits" "${_plate_dir}/solved.${_f32}"
        --local "${_plate_dir}/catalogue" --offline
    OPTIONS "-DSTDOUT_MATCHES=${_solve_output}")
set_tests_properties(cli.solve PROPERTIES
    FIXTURES_REQUIRED cli_plate_field FIXTURES_SETUP cli_plate_solved)

starbench_cli_test(solve_info EXIT_CODE 0
    ARGS info "${_plate_dir}/solved.${_f32}"
    OPTIONS "-DSTDOUT_MATCHES=solution: +TAN-SIP[\r\n]+centre: +(150\\.0000|149\\.9999)")
set_tests_properties(cli.solve_info PROPERTIES FIXTURES_REQUIRED cli_plate_solved)

# The hint from the options, without writing a file; sexagesimal text with RA in hours.
starbench_cli_test(solve_options EXIT_CODE 0
    ARGS solve "${_plate_dir}/field.fits" --centre 10:00:10,+29:58 --focal-length 1000
        --pixel-size 9.7 --order 0 --radius 1 --timeout 60 --local "${_plate_dir}/catalogue"
        --offline
    OPTIONS "-DSTDOUT_MATCHES=^solution: +TAN[\r\n]+centre: +(150\\.0000|149\\.9999)"
        "-DSTDERR_MATCHES=Trying the field")
set_tests_properties(cli.solve_options PROPERTIES FIXTURES_REQUIRED cli_plate_field)

# An image solved before, whose other keywords give a centre 5 degrees off and twice the scale: the
# search starts from its solution, and a centre or a scale given goes before that.
starbench_cli_test(solve_misled_header EXIT_CODE 0
    ARGS header "${_plate_dir}/solved.${_f32}" "${_plate_dir}/misled.${_f32}"
        --edit "set OBJCTRA = '10 20 00'" --edit "set FOCALLEN = 200.0"
    OPTIONS -DSTDOUT_EMPTY=ON "-DREMOVE_FIRST=${_plate_dir}/misled.${_f32}")
set_tests_properties(cli.solve_misled_header PROPERTIES
    FIXTURES_REQUIRED "cli_plate_field;cli_plate_solved" FIXTURES_SETUP cli_plate_misled)
starbench_cli_test(solve_again EXIT_CODE 0
    ARGS solve "${_plate_dir}/misled.${_f32}" --radius 0 --local "${_plate_dir}/catalogue" --offline
    OPTIONS "-DSTDOUT_MATCHES=hint off: +0\\.0000 degrees, scale x (1\\.0000|0\\.9999)")
starbench_cli_test(solve_again_centre EXIT_CODE 1
    ARGS solve "${_plate_dir}/misled.${_f32}" --centre 150.5,30 --radius 0
        --local "${_plate_dir}/catalogue" --offline
    OPTIONS "-DSTDERR_MATCHES=no solution: no match within 0\\.00 degrees of the hint at")
starbench_cli_test(solve_again_scale EXIT_CODE 0
    ARGS solve "${_plate_dir}/misled.${_f32}" --scale 2.1 --radius 0
        --local "${_plate_dir}/catalogue" --offline
    OPTIONS "-DSTDOUT_MATCHES=hint off: +0\\.0000 degrees, scale x 0\\.952")
set_tests_properties(cli.solve_again cli.solve_again_centre cli.solve_again_scale PROPERTIES
    FIXTURES_REQUIRED "cli_plate_field;cli_plate_misled")

starbench_cli_test(solve_no_match EXIT_CODE 1
    ARGS solve "${_plate_dir}/field.fits" --centre 150.5,30 --radius 0 --local
        "${_plate_dir}/catalogue" --offline
    OPTIONS "-DSTDERR_MATCHES=no solution: no match within 0\\.00 degrees of the hint at")
set_tests_properties(cli.solve_no_match PROPERTIES FIXTURES_REQUIRED cli_plate_field)

starbench_cli_test(solve_no_catalogue EXIT_CODE 1
    ARGS solve "${_plate_dir}/field.fits" --offline --cache "${_plate_dir}/empty_cache"
    OPTIONS "-DSTDERR_MATCHES=no solution: the catalogue has no stars for the field: ")
set_tests_properties(cli.solve_no_catalogue PROPERTIES FIXTURES_REQUIRED cli_plate_field)

# The order 1 is the linear solution, which 0 asks for.
starbench_cli_test(solve_order_one EXIT_CODE 2
    ARGS solve "${_plate_dir}/field.fits" --order 1 --local "${_plate_dir}/catalogue" --offline
    OPTIONS "-DSTDERR_MATCHES=--order takes the order of the distortion, 2 to 5, or 0 for none")
set_tests_properties(cli.solve_order_one PROPERTIES FIXTURES_REQUIRED cli_plate_field)

starbench_cli_test(solve_scale_twice EXIT_CODE 2
    ARGS solve "${_plate_dir}/field.fits" --scale 2 --focal-length 400 --pixel-size 4
    OPTIONS "-DSTDERR_MATCHES=give either --scale or --focal-length with --pixel-size")
set_tests_properties(cli.solve_scale_twice PROPERTIES FIXTURES_REQUIRED cli_plate_field)

# The spectrophotometric colour calibration on a synthetic field of black-body stars
# (make_colour_field.cpp) with a local catalogue of their spectra built through the fake archive;
# --offline keeps every test away from the network.
add_executable(make_colour_field make_colour_field.cpp plate_test_support.cpp
    plate_test_support.h catalogue_test_support.cpp catalogue_test_support.h)
target_link_libraries(make_colour_field PRIVATE starbench::engine ZLIB::ZLIB)
target_include_directories(make_colour_field PRIVATE "${PROJECT_SOURCE_DIR}/engine/src")
starbench_target_warnings(make_colour_field)
starbench_target_exact_arithmetic(make_colour_field)

set(_colour_dir "${_cli_dir}/colour")
add_test(NAME cli.prepare_colour_field
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_colour_dir}")
add_test(NAME cli.make_colour_field COMMAND make_colour_field "${_colour_dir}")
set_tests_properties(cli.prepare_colour_field PROPERTIES FIXTURES_SETUP cli_colour_clean)
set_tests_properties(cli.make_colour_field PROPERTIES
    FIXTURES_REQUIRED cli_colour_clean FIXTURES_SETUP cli_colour_field)

# The factors of the ideal bands with the gains 0.7, 1 and 0.55 for the average spiral galaxy
# are about 1.16, 1 and 2.62 (spectrophotometric_colour_calibration_test.cpp checks them within
# 1 %); the summary goes to the error stream, after the lines that say what the catalogue was
# asked and where its stars came from (once for the stars, once for their spectra).
set(_colour_options --local "${_colour_dir}/catalogue" --cache "${_colour_dir}/cache" --offline)
string(CONCAT _colour_output
    "^Asking the catalogue for the stars in the image down to G = 15\\.0[\r\n]+"
    "The stars down to G = 15 come from the local catalogue \\([1-9] sky tiles?\\)[\r\n]+"
    "The stars down to G = 15 come from the local catalogue \\([1-9] sky tiles?\\)[\r\n]+"
    "Factors red 1\\.1[5-7][0-9]+, green 1\\.0000, blue 2\\.6[0-4][0-9]+ "
    "from [3-9][0-9] stars \\([0-9]+ rejected, [0-9]+ left out\\) "
    "with a scatter of [0-9.]+ %\\. All of them had a spectrum\\.")
starbench_cli_test(colour_calibration EXIT_CODE 0
    ARGS apply spectrophotometric_colour_calibration "${_colour_dir}/colour.fits"
        "${_colour_dir}/calibrated.${_f32}" ${_colour_options}
    OPTIONS "-DSTDERR_MATCHES=${_colour_output}")
set_tests_properties(cli.colour_calibration PROPERTIES FIXTURES_REQUIRED cli_colour_field)

string(CONCAT _unsolved_output
    "The image has no astrometric solution\\. "
    "Solve it first: Process > Astrometry > Plate Solve, or turn on Solve first\\.")
starbench_cli_test(colour_calibration_unsolved EXIT_CODE 1
    ARGS apply spectrophotometric_colour_calibration "${_colour_dir}/unsolved.fits"
        "${_colour_dir}/never.${_f32}" ${_colour_options}
    OPTIONS "-DSTDERR_MATCHES=${_unsolved_output}")
set_tests_properties(cli.colour_calibration_unsolved PROPERTIES
    FIXTURES_REQUIRED cli_colour_field)

starbench_cli_test(colour_calibration_solve_first EXIT_CODE 0
    ARGS apply spectrophotometric_colour_calibration "${_colour_dir}/unsolved.fits"
        "${_colour_dir}/solved.${_f32}" --solve-first true ${_colour_options}
    OPTIONS "-DSTDERR_MATCHES=Solving the image first\\..*Factors red 1\\.1")
set_tests_properties(cli.colour_calibration_solve_first PROPERTIES
    FIXTURES_REQUIRED cli_colour_field FIXTURES_SETUP cli_colour_solved)

starbench_cli_test(colour_calibration_solution EXIT_CODE 0
    ARGS info "${_colour_dir}/solved.${_f32}"
    OPTIONS "-DSTDOUT_MATCHES=solution: +TAN")
set_tests_properties(cli.colour_calibration_solution PROPERTIES
    FIXTURES_REQUIRED cli_colour_solved)

# Without the stars of the field in the cache, and offline: no catalogue.
starbench_cli_test(colour_calibration_offline EXIT_CODE 1
    ARGS apply spectrophotometric_colour_calibration "${_colour_dir}/colour.fits"
        "${_colour_dir}/never.${_f32}" --cache "${_colour_dir}/empty_cache" --offline
    OPTIONS "-DSTDERR_MATCHES=The star catalogue cannot give the stars of the field: ")
set_tests_properties(cli.colour_calibration_offline PROPERTIES
    FIXTURES_REQUIRED cli_colour_field)

# Given factors need no catalogue.
starbench_cli_test(colour_calibration_given EXIT_CODE 0
    ARGS apply spectrophotometric_colour_calibration "${_colour_dir}/colour.fits"
        "${_colour_dir}/given.${_f32}" --factors given --red-factor 1.16 --blue-factor 2.62
    OPTIONS -DSTDOUT_EMPTY=ON)
set_tests_properties(cli.colour_calibration_given PROPERTIES FIXTURES_REQUIRED cli_colour_field)

starbench_cli_test(colour_calibration_missing_curve EXIT_CODE 2
    ARGS apply spectrophotometric_colour_calibration "${_colour_dir}/colour.fits"
        "${_colour_dir}/never.${_f32}" --red-filter no_such_curve ${_colour_options}
    OPTIONS
        "-DSTDERR_MATCHES=The curve 'no_such_curve' of red_filter is not available")
set_tests_properties(cli.colour_calibration_missing_curve PROPERTIES
    FIXTURES_REQUIRED cli_colour_field)

# Flux Calibration on the same field: the zero points go to the error stream after the lines
# about the catalogue, and into the header of the result (flux_calibration_test.cpp checks them
# against invented instruments of known throughput). Without a solution it says what to do.
string(CONCAT _flux_output
    "Zero points \\(AB\\) red [0-9]+\\.[0-9]+ \\+- 0\\.00[0-9], "
    "green [0-9]+\\.[0-9]+ \\+- 0\\.00[0-9], blue [0-9]+\\.[0-9]+ \\+- 0\\.0[0-9][0-9] "
    "from [3-9][0-9] stars \\([0-9]+ rejected, [0-9]+ left out\\) "
    "with a scatter of [0-9.]+ %\\. Sky red [0-9.]+, green [0-9.]+, blue [0-9.]+ mag/arcsec\\^2\\.")
starbench_cli_test(flux_calibration EXIT_CODE 0
    ARGS apply flux_calibration "${_colour_dir}/colour.fits" "${_colour_dir}/flux.${_f32}"
        ${_colour_options}
    OPTIONS "-DSTDERR_MATCHES=${_flux_output}")
set_tests_properties(cli.flux_calibration PROPERTIES
    FIXTURES_REQUIRED cli_colour_field FIXTURES_SETUP cli_flux_calibrated)
starbench_cli_test(flux_calibration_header EXIT_CODE 0
    ARGS header "${_colour_dir}/flux.${_f32}"
    OPTIONS "-DSTDOUT_MATCHES=PHOTZP_G= +[0-9.]+ +/ \\[mag\\] AB zero point green.*PHOTSYS = 'AB")
set_tests_properties(cli.flux_calibration_header PROPERTIES
    FIXTURES_REQUIRED cli_flux_calibrated)
starbench_cli_test(flux_calibration_unsolved EXIT_CODE 1
    ARGS apply flux_calibration "${_colour_dir}/unsolved.fits" "${_colour_dir}/never.${_f32}"
        ${_colour_options}
    OPTIONS "-DSTDERR_MATCHES=Flux Calibration: The image has no astrometric solution\\.")
set_tests_properties(cli.flux_calibration_unsolved PROPERTIES FIXTURES_REQUIRED cli_colour_field)

# The same field with a catalogue without spectra: every star is a black body of the
# temperature of its colour index, which gives the same factors within 1 %; the warning says so.
set(_colour_bare_dir "${_cli_dir}/colour_without_spectra")
add_test(NAME cli.prepare_colour_field_without_spectra
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_colour_bare_dir}")
add_test(NAME cli.make_colour_field_without_spectra
    COMMAND make_colour_field "${_colour_bare_dir}" without-spectra)
set_tests_properties(cli.prepare_colour_field_without_spectra PROPERTIES
    FIXTURES_SETUP cli_colour_bare_clean)
set_tests_properties(cli.make_colour_field_without_spectra PROPERTIES
    FIXTURES_REQUIRED cli_colour_bare_clean FIXTURES_SETUP cli_colour_bare_field)
string(CONCAT _colour_bare_output
    "No star in the image has a spectrum in the catalogue, so every star was calibrated as a "
    "black body.*"
    "Factors red 1\\.1[5-7][0-9]+, green 1\\.0000, blue 2\\.6[0-4][0-9]+ "
    "from [3-9][0-9] stars \\([0-9]+ rejected, [0-9]+ left out\\) "
    "with a scatter of [0-9.]+ %\\. None of them had a spectrum: all were calibrated as black "
    "bodies of the temperature of their colour index BP - RP, which is less exact\\.")
starbench_cli_test(colour_calibration_without_spectra EXIT_CODE 0
    ARGS apply spectrophotometric_colour_calibration "${_colour_bare_dir}/colour.fits"
        "${_colour_bare_dir}/calibrated.${_f32}" --local "${_colour_bare_dir}/catalogue"
        --cache "${_colour_bare_dir}/cache" --offline
    OPTIONS "-DSTDERR_MATCHES=${_colour_bare_output}")
set_tests_properties(cli.colour_calibration_without_spectra PROPERTIES
    FIXTURES_REQUIRED cli_colour_bare_field)
string(CONCAT _colour_bare_refusal
    "Only 0 of the [0-9]+ catalogue stars in the image down to G = 15\\.0 have a spectrum, "
    "and the fit needs at least 10")
starbench_cli_test(colour_calibration_without_spectra_refused EXIT_CODE 1
    ARGS apply spectrophotometric_colour_calibration "${_colour_bare_dir}/colour.fits"
        "${_colour_bare_dir}/never.${_f32}" --colour-index-stars false
        --local "${_colour_bare_dir}/catalogue" --cache "${_colour_bare_dir}/cache" --offline
    OPTIONS "-DSTDERR_MATCHES=${_colour_bare_refusal}")
set_tests_properties(cli.colour_calibration_without_spectra_refused PROPERTIES
    FIXTURES_REQUIRED cli_colour_bare_field)

starbench_cli_test(apply_offline_without_catalogue EXIT_CODE 2
    ARGS apply midtone_stretch "${_colour_dir}/colour.fits" "${_colour_dir}/never.${_f32}"
        --offline
    OPTIONS "-DSTDERR_MATCHES=unknown option '--offline' for midtone_stretch")
set_tests_properties(cli.apply_offline_without_catalogue PROPERTIES
    FIXTURES_REQUIRED cli_colour_field)

# Preprocessing from the command line (cli/preprocess.cpp): the whole way on the synthetic frames
# of one night in tests/cli_preprocess.cmake, the help, the parameters of a process and the
# refusals with their exit codes: 2 for wrong arguments, 1 for a file that cannot be read.
set(_preprocess_dir "${_cli_dir}/preprocess")
file(MAKE_DIRECTORY "${_preprocess_dir}")
file(WRITE "${_preprocess_dir}/version_1.json"
    "{\"format\": \"starbench-preprocessing\", \"version\": 1, \"frames\": []}\n")
add_test(NAME cli.preprocess_run
    COMMAND "${CMAKE_COMMAND}"
        "-DCLI=$<TARGET_FILE:starbench-cli>"
        "-DMAKE_FRAMES=$<TARGET_FILE:make_preprocessing_frames>"
        "-DEMULATOR=${STARBENCH_TEST_EMULATOR}"
        "-DFOLDER=${_preprocess_dir}/night"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli_preprocess.cmake")
set_tests_properties(cli.preprocess_run PROPERTIES
    ENVIRONMENT "STARBENCH_EXTERNAL_TOOL_DISCOVERY=0")

starbench_cli_test(preprocess_help EXIT_CODE 0
    ARGS preprocess --help
    OPTIONS "-DSTDOUT_MATCHES=^Usage: starbench-cli preprocess .*--set <process>\\.<parameter>")
starbench_cli_test(preprocess_parameters EXIT_CODE 0
    ARGS preprocess --parameters integration
    OPTIONS "-DSTDOUT_MATCHES=\n  sigma_high +.*0 or a real number from 1 σ to 50 σ")
starbench_cli_test(preprocess_nothing EXIT_CODE 2
    ARGS preprocess
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: give an arrangement file, the frames")
starbench_cli_test(preprocess_unknown_process EXIT_CODE 2
    ARGS preprocess --frames "${_preprocess_dir}" --set "stretch.amount=1"
    OPTIONS "-DSTDERR_MATCHES=unknown process 'stretch'")
starbench_cli_test(preprocess_wrong_scope EXIT_CODE 2
    ARGS preprocess --frames "${_preprocess_dir}" --set "masters.sigma_low=3@stack:m31"
    OPTIONS "-DSTDERR_MATCHES=stack:m31")
starbench_cli_test(preprocess_wrong_value EXIT_CODE 2
    ARGS preprocess --frames "${_preprocess_dir}" --set "integration.sigma_high=fast"
    OPTIONS "-DSTDERR_MATCHES=sigma_high")
starbench_cli_test(preprocess_memory_too_small EXIT_CODE 2
    ARGS preprocess --frames "${_preprocess_dir}" --memory 32 --check
    OPTIONS "-DSTDERR_MATCHES=--memory takes a number of MiB from 64 to 1048576")
starbench_cli_test(preprocess_check_and_plan EXIT_CODE 2
    ARGS preprocess --frames "${_preprocess_dir}" --check --plan
    OPTIONS "-DSTDERR_MATCHES=^starbench-cli: --check and --plan go one at a time")
# These read the folder that cli.preprocess_run makes its frames in and removes them from: one
# at a time with it, so that none lists a folder that is being removed.
set_tests_properties(cli.preprocess_run cli.preprocess_unknown_process cli.preprocess_wrong_scope
    cli.preprocess_wrong_value cli.preprocess_memory_too_small cli.preprocess_check_and_plan
    PROPERTIES RESOURCE_LOCK cli_preprocess_folder)
starbench_cli_test(preprocess_missing_frames EXIT_CODE 1
    ARGS preprocess --frames "${_preprocess_dir}/nowhere" --check
    OPTIONS "-DSTDERR_MATCHES=nowhere")
starbench_cli_test(preprocess_missing_arrangement EXIT_CODE 1
    ARGS preprocess "${_preprocess_dir}/nowhere.json" --check
    OPTIONS "-DSTDERR_MATCHES=nowhere\\.json")
starbench_cli_test(preprocess_version_1 EXIT_CODE 1
    ARGS preprocess "${_preprocess_dir}/version_1.json" --check
    OPTIONS "-DSTDERR_MATCHES=version 1")

# The files that packages and releases are made from (tests/packaging_test.cmake,
# cmake/StarbenchReleaseCheck.cmake): the notices of the code of third parties in Qt and the Qt
# release they are written for, what a package says about where its sources are, the sentence on
# the names of other programs, the check of the Qt modules in a package, the archive of the
# third-party sources, and the check of a release's tag.
add_test(NAME packaging.qt_licences
    COMMAND "${CMAKE_COMMAND}" -DMODE=qt_licences "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/packaging_test.cmake")
add_test(NAME packaging.package_source
    COMMAND "${CMAKE_COMMAND}" -DMODE=package_source "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/packaging_test.cmake")
add_test(NAME packaging.names_notice
    COMMAND "${CMAKE_COMMAND}" -DMODE=names_notice "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/packaging_test.cmake")
add_test(NAME packaging.qt_modules
    COMMAND "${CMAKE_COMMAND}" -DMODE=qt_modules "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/packaging_qt_modules"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/packaging_test.cmake")
add_test(NAME packaging.third_party_sources
    COMMAND "${CMAKE_COMMAND}" -DMODE=third_party_sources "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/packaging_third_party_sources"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/packaging_test.cmake")
set_tests_properties(packaging.third_party_sources PROPERTIES SKIP_REGULAR_EXPRESSION "skipped")
add_test(NAME packaging.release_check
    COMMAND "${CMAKE_COMMAND}" "-DTAG=v${PROJECT_VERSION}"
        "-DNOTES=${CMAKE_CURRENT_BINARY_DIR}/release_notes.md"
        -P "${PROJECT_SOURCE_DIR}/cmake/StarbenchReleaseCheck.cmake")
set_tests_properties(packaging.release_check PROPERTIES
    PASS_REGULAR_EXPRESSION "v${_version_regex}: version ${_version_regex} of CMakeLists\\.txt")
add_test(NAME packaging.release_check_other_version
    COMMAND "${CMAKE_COMMAND}" -DTAG=v0.0.0
        -P "${PROJECT_SOURCE_DIR}/cmake/StarbenchReleaseCheck.cmake")
set_tests_properties(packaging.release_check_other_version PROPERTIES
    PASS_REGULAR_EXPRESSION "The tag v0\\.0\\.0 is not the version of CMakeLists\\.txt")
add_test(NAME packaging.release_check_not_a_version
    COMMAND "${CMAKE_COMMAND}" -DTAG=release-1
        -P "${PROJECT_SOURCE_DIR}/cmake/StarbenchReleaseCheck.cmake")
set_tests_properties(packaging.release_check_not_a_version PROPERTIES
    PASS_REGULAR_EXPRESSION "is not a version tag")

# The generated blocks of the documentation, from the declarations of the engine
# (tests/docs/generate_blocks.cpp): the pages hold what the declarations say, and every process and
# frame command has its page. The target update_documentation writes the blocks. The folders of the
# user are not looked at, and no outside tool is searched for.
add_executable(generate_blocks docs/generate_blocks.cpp docs/declaration_blocks.cpp
    docs/declaration_blocks.h)
target_link_libraries(generate_blocks PRIVATE starbench::engine)
starbench_target_warnings(generate_blocks)
set(_docs_home "${STARBENCH_TEST_OUTPUT_DIR}/docs_home")
set(_docs_environment STARBENCH_EXTERNAL_TOOL_DISCOVERY=0 "HOME=${_docs_home}"
    "APPDATA=${_docs_home}" "LOCALAPPDATA=${_docs_home}" "XDG_CONFIG_HOME=${_docs_home}"
    "XDG_DATA_HOME=${_docs_home}" "XDG_CACHE_HOME=${_docs_home}" "XDG_STATE_HOME=${_docs_home}")
add_test(NAME docs.parameters
    COMMAND generate_blocks --check "${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}")
add_test(NAME docs.process_coverage
    COMMAND generate_blocks --coverage "${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}")
set_tests_properties(docs.parameters docs.process_coverage PROPERTIES
    ENVIRONMENT "${_docs_environment}")
add_custom_target(update_documentation
    COMMAND "${CMAKE_COMMAND}" -E env ${_docs_environment}
        ${CMAKE_CROSSCOMPILING_EMULATOR} "$<TARGET_FILE:generate_blocks>" --write
        "${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}"
    COMMENT "Writing the generated blocks of the documentation"
    VERBATIM)

# The documentation (tests/docs/check_docs.py): links and their anchors, documents named in the
# sources, code and sources named on the pages, the names of other programs, the statements that stay
# word for word, the structure of the pages, and the program itself on small examples. It runs in the
# Python of the Python interface and needs nothing else.
if(STARBENCH_WITH_PYTHON)
    foreach(_check IN ITEMS links anchors source_references code_references checker
            protected_blocks structure checker_selftest)
        add_test(NAME docs.${_check}
            COMMAND "${Python_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/docs/check_docs.py"
                ${_check})
    endforeach()
else()
    message(STATUS "The tests of the documentation (docs.*) need STARBENCH_WITH_PYTHON=ON and are "
        "left out.")
endif()
