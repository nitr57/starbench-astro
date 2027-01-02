# SPDX-License-Identifier: GPL-3.0-or-later

# Tests of the graphical program: Catch2 tests with a QApplication on the offscreen platform, so
# that they never open a window on a display. Their names start with "app.".

# Catch2 comes from tests/CMakeLists.txt (installed or fetched); its CMake module is found here.
include(FetchContent)
FetchContent_GetProperties(Catch2)
if(catch2_POPULATED)
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
elseif(Catch2_DIR)
    list(APPEND CMAKE_MODULE_PATH "${Catch2_DIR}")
endif()
include(Catch)

set(STARBENCH_APP_TEST_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/output")

add_executable(starbench_app_tests
    about_dialog_test.cpp
    update_checker_test.cpp
    accent_scheme_test.cpp
    add_narrowband_window_test.cpp
    observation_tools_test.cpp
    live_comparison_test.cpp
    narrowband_studio_test.cpp
    stack_analysis_test.cpp
    channel_matching_test.cpp
    astro_detective_test.cpp
    app_test_support.cpp
    app_test_support.h
    calibration_window_test.cpp
    camera_raw_test.cpp
    catalogue_download_test.cpp
    catalogue_settings_test.cpp
    channels_test.cpp
    clone_stamp_test.cpp
    closing_test.cpp
    colour_calibration_test.cpp
    colour_profile_window_test.cpp
    colour_ranges_window_test.cpp
    command_icons_test.cpp
    command_line_test.cpp
    compute_devices_test.cpp
    continuum_window_test.cpp
    copy_history_test.cpp
    curve_editor_test.cpp
    direct_processes_test.cpp
    display_function_test.cpp
    display_stretch_channels_test.cpp
    display_stretch_test.cpp
    display_stretch_window_test.cpp
    drizzle_window_test.cpp
    dual_band_window_test.cpp
    export_test.cpp
    expression_editor_test.cpp
    external_tools_test.cpp
    fast_preview_test.cpp
    field_contours_test.cpp
    field_illumination_window_test.cpp
    file_browser_test.cpp
    file_browser_uses_test.cpp
    file_choosing_test.cpp
    file_requests_test.cpp
    findings_room_test.cpp
    fine_adjustment_test.cpp
    floating_windows_test.cpp
    frame_batch_window_test.cpp
    frame_review_rules_test.cpp
    frame_review_test.cpp
    free_transform_test.cpp
    geometry_window_test.cpp
    halo_window_test.cpp
    faint_star_panel_test.cpp
    gradient_background_test.cpp
    gradient_window_test.cpp
    gradient_tools_test.cpp
    histogram_panel_test.cpp
    history_move_test.cpp
    history_panel_test.cpp
    variants_test.cpp
    history_text_test.cpp
    icons_test.cpp
    image_comparison_test.cpp
    image_drops_test.cpp
    image_header_window_test.cpp
    image_session_test.cpp
    saved_samples_test.cpp
    image_view_test.cpp
    image_scroll_bars_test.cpp
    image_window_test.cpp
    integration_window_test.cpp
    language_test.cpp
    learning_panel_test.cpp
    layer_from_image_test.cpp
    layer_cache_test.cpp
    layer_device_test.cpp
    layer_selection_test.cpp
    new_image_from_layer_test.cpp
    open_image_inputs_test.cpp
    layers_test.cpp
    licence_test.cpp
    line_profile_window_test.cpp
    linear_fit_window_test.cpp
    list_rows_test.cpp
    local_normalisation_window_test.cpp
    lrgb_window_test.cpp
    main_tool_bar_test.cpp
    main_window_test.cpp
    mask_images_test.cpp
    mask_switch_test.cpp
    matrix_editor_test.cpp
    minimised_windows_test.cpp
    panel_dock_test.cpp
    pipeline_window_test.cpp
    pixel_math_window_test.cpp
    numbers_test.cpp
    mcp_end_to_end_test.cpp
    mcp_http_test.cpp
    mcp_protocol_test.cpp
    mcp_tools_test.cpp
    move_tool_test.cpp
    object_catalogue_panel_test.cpp
    paint_tools_test.cpp
    parameter_form_test.cpp
    plate_solve_icon_test.cpp
    plate_solve_test.cpp
    preprocessing_test.cpp
    preview_keep_test.cpp
    preview_on_opening_test.cpp
    preview_resolution_test.cpp
    process_icon_file_test.cpp
    process_icon_panel_test.cpp
    process_icon_settings_test.cpp
    process_icon_workspace_test.cpp
    project_open_test.cpp
    process_icons_test.cpp
    process_symbols_test.cpp
    process_window_defaults_test.cpp
    process_window_test.cpp
    profile_line_test.cpp
    program_font_test.cpp
    program_icon_test.cpp
    program_log_test.cpp
    quick_preview_layers_test.cpp
    quick_preview_test.cpp
    recent_images_test.cpp
    render_cache_budget_test.cpp
    saving_losses_test.cpp
    script_processes_test.cpp
    section_title_test.cpp
    selection_test.cpp
    selection_tools_test.cpp
    settings_test.cpp
    size_change_test.cpp
    sky_mosaic_window_test.cpp
    spacing_test.cpp
    star_alignment_window_test.cpp
    star_field_windows_test.cpp
    star_image_support.h
    start_picture_test.cpp
    statistical_stretch_window_test.cpp
    statistics_window_test.cpp
    status_line_test.cpp
    steady_text_test.cpp
    step_feedback_test.cpp
    stretch_editor_test.cpp
    style_test.cpp
    test_main.cpp
    theme_test.cpp
    tool_panel_test.cpp
    whats_new_test.cpp
    window_arrangement_test.cpp
    window_edge_grip_test.cpp
    window_snap_test.cpp
    workspace_background_test.cpp
    workspace_file_test.cpp
    # The engine tests' helpers: test images, and GPU devices with validation; the readers of
    # exported PNG and JPEG files; synthetic star fields and a stand-in for the Gaia archive for
    # Plate Solve, and the sky of the engine's synthetic nights of preprocessing; the fields of a
    # mosaic, cut from a made-up sky; a stand-in for hips2fits.
    "${PROJECT_SOURCE_DIR}/tests/test_support.cpp"
    "${PROJECT_SOURCE_DIR}/tests/test_support.h"
    "${PROJECT_SOURCE_DIR}/tests/colour_profile_support.cpp"
    "${PROJECT_SOURCE_DIR}/tests/colour_profile_support.h"
    "${PROJECT_SOURCE_DIR}/tests/export_reading.cpp"
    "${PROJECT_SOURCE_DIR}/tests/export_reading.h"
    "${PROJECT_SOURCE_DIR}/tests/catalogue_test_support.cpp"
    "${PROJECT_SOURCE_DIR}/tests/catalogue_test_support.h"
    "${PROJECT_SOURCE_DIR}/tests/plate_test_support.cpp"
    "${PROJECT_SOURCE_DIR}/tests/plate_test_support.h"
    "${PROJECT_SOURCE_DIR}/tests/preprocessing_test_frames.h"
    "${PROJECT_SOURCE_DIR}/tests/preprocessing_test_sky.h"
    "${PROJECT_SOURCE_DIR}/tests/mosaic_test_support.cpp"
    "${PROJECT_SOURCE_DIR}/tests/mosaic_test_support.h"
    "${PROJECT_SOURCE_DIR}/tests/raw_test_support.h"
    "${PROJECT_SOURCE_DIR}/tests/star_field_support.cpp"
    "${PROJECT_SOURCE_DIR}/tests/star_field_support.h"
    "${PROJECT_SOURCE_DIR}/tests/survey_test_support.cpp"
    "${PROJECT_SOURCE_DIR}/tests/survey_test_support.h"
)
set_target_properties(starbench_app_tests PROPERTIES AUTOMOC ON)
# The helpers of the star catalogue's tests use the engine's own headers.
target_include_directories(starbench_app_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests"
    "${PROJECT_SOURCE_DIR}/engine/src")
target_link_libraries(starbench_app_tests PRIVATE starbench_app_core Qt6::Test Catch2::Catch2)
# zlib for the made-up files of Gaia DR3 of tests/catalogue_test_support.cpp.
target_link_libraries(starbench_app_tests PRIVATE ZLIB::ZLIB)
# libpng and libjpeg to read the exported files (tests/export_reading.cpp).
target_link_libraries(starbench_app_tests PRIVATE starbench_png_dependencies
    starbench_jpeg_dependencies)
# Where cmake/StarbenchNotices.cmake writes the notices; it is included after this directory.
set(_starbench_notices_file "${PROJECT_BINARY_DIR}/notices/THIRD-PARTY-NOTICES.txt")
# Whether the program carries its translations, and the folder of their .ts files, which
# language_test.cpp checks.
if(STARBENCH_WITH_TRANSLATIONS)
    target_compile_definitions(starbench_app_tests PRIVATE STARBENCH_WITH_TRANSLATIONS
        STARBENCH_TRANSLATIONS_DIR="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}/app/translations")
endif()
# STARBENCH_TEST_PATH_PREFIX: see tests/CMakeLists.txt.
target_compile_definitions(starbench_app_tests PRIVATE
    STARBENCH_TEST_OUTPUT_DIR="${STARBENCH_TEST_PATH_PREFIX}${STARBENCH_APP_TEST_OUTPUT_DIR}"
    # The program's icon files, which program_icon_test.cpp compares with what the program shows.
    STARBENCH_ICON_DIR="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}/packaging/icons"
    # The notices the build wrote as the packages write them, and the program's licence, which
    # about_dialog_test.cpp compares with the Licences of the program.
    STARBENCH_NOTICES_FILE="${STARBENCH_TEST_PATH_PREFIX}${_starbench_notices_file}"
    STARBENCH_SOURCE_LICENSE="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}/LICENSE"
    # The sources, whose requests for files file_choosing_test.cpp and whose layouts
    # spacing_test.cpp check, as the engine's tests check theirs (tests/CMakeLists.txt).
    STARBENCH_SOURCE_ROOT="${STARBENCH_TEST_PATH_PREFIX}${PROJECT_SOURCE_DIR}"
    # A small program of the engine tests that plays the external tools.
    STARBENCH_FAKE_TOOL_PATH="${STARBENCH_TEST_PATH_PREFIX}$<TARGET_FILE:fake_external_tool>")
add_dependencies(starbench_app_tests fake_external_tool)
# The Python in which script_processes_test.cpp runs scripts, as in tests/CMakeLists.txt.
if(STARBENCH_WITH_PYTHON)
    target_compile_definitions(starbench_app_tests PRIVATE
        STARBENCH_TEST_PYTHON="${STARBENCH_TEST_PATH_PREFIX}${STARBENCH_TEST_PYTHON}")
endif()
unset(_starbench_notices_file)
starbench_target_warnings(starbench_app_tests)
starbench_target_exact_arithmetic(starbench_app_tests)

# The offscreen platform is set by the test definition; test_main.cpp also sets it when the
# variable is missing, so that running the program by hand never opens a window either.
catch_discover_tests(starbench_app_tests
    TEST_PREFIX "app."
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "STARBENCH_SYNTHETIC_CURVES=set:1"
    DISCOVERY_MODE PRE_TEST)

# Exercise the spring transition even when the runner uses UTC. Keep TZ local to this test.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME app.written_time_berlin COMMAND starbench_app_tests "[written_time_gap]")
    set_tests_properties(app.written_time_berlin PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;TZ=Europe/Berlin;STARBENCH_SYNTHETIC_CURVES=1")
endif()

# The command line of the program.
string(REPLACE "." "\\." _version_regex "${PROJECT_VERSION}")
add_test(NAME app.version COMMAND starbench --version)
set_tests_properties(app.version PROPERTIES
    PASS_REGULAR_EXPRESSION "^starbench ${_version_regex}[\r\n]*$"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

function(starbench_app_command_test name)
    cmake_parse_arguments(PARSE_ARGV 1 _test "" "EXIT_CODE" "ARGS;OPTIONS")
    list(JOIN _test_ARGS "|" _args)
    add_test(NAME app.${name}
        COMMAND "${CMAKE_COMMAND}"
            "-DCLI=$<TARGET_FILE:starbench>"
            "-DEMULATOR=${STARBENCH_TEST_EMULATOR}"
            "-DARGS=${_args}"
            "-DEXIT_CODE=${_test_EXIT_CODE}"
            ${_test_OPTIONS}
            -P "${PROJECT_SOURCE_DIR}/tests/run_cli.cmake")
    set_tests_properties(app.${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

string(CONCAT _help_output
    "^Usage: starbench \\[--help\\] \\[--version\\] \\[--self-test\\][\r\n]+ +"
    "\\[--history-directory <folder> \\| --no-history-directory\\][\r\n]+ +"
    "\\[--mcp\\] \\[--mcp-port <port>\\] \\[file\\.\\.\\.\\]")
starbench_app_command_test(help EXIT_CODE 0
    ARGS --help
    OPTIONS "-DSTDOUT_MATCHES=${_help_output}")
starbench_app_command_test(history_directory_without_folder EXIT_CODE 2
    ARGS --history-directory
    OPTIONS "-DSTDERR_MATCHES=^starbench: --history-directory needs a folder" -DSTDOUT_EMPTY=ON)
starbench_app_command_test(mcp_port_without_number EXIT_CODE 2
    ARGS --mcp-port
    OPTIONS "-DSTDERR_MATCHES=^starbench: --mcp-port needs a port" -DSTDOUT_EMPTY=ON)
starbench_app_command_test(unknown_option EXIT_CODE 2
    ARGS --frobnicate
    OPTIONS "-DSTDERR_MATCHES=^starbench: unknown option '--frobnicate'" -DSTDOUT_EMPTY=ON)
# The check that the packaging job runs on the unpacked package, here on the build tree.
starbench_app_command_test(self_test EXIT_CODE 0
    ARGS --self-test
    OPTIONS "-DSTDOUT_MATCHES=^starbench: self-test passed: Qt [0-9.]+, platform 'offscreen'")

# The desktop file of Linux against the specification, where desktop-file-utils is installed.
if(UNIX AND NOT APPLE)
    find_program(STARBENCH_DESKTOP_FILE_VALIDATE desktop-file-validate)
    if(STARBENCH_DESKTOP_FILE_VALIDATE)
        add_test(NAME app.desktop_file
            COMMAND "${STARBENCH_DESKTOP_FILE_VALIDATE}"
                "${PROJECT_SOURCE_DIR}/app/linux/org.starbench_astro.starbench.desktop")
        # Hints are advice; warnings and errors fail.
        set_tests_properties(app.desktop_file PROPERTIES
            FAIL_REGULAR_EXPRESSION "(error|warning):")
    endif()
endif()

# Screenshots and measurements of the real main window on the offscreen platform, for review:
#     QT_QPA_PLATFORM=offscreen starbench_app_tour <output directory> <26 MP RGB image>
#         <second image>
#     QT_QPA_PLATFORM=offscreen starbench_app_tour --mcp <output directory> <RGB image>
#     QT_QPA_PLATFORM=offscreen starbench_app_tour --preprocessing <output directory>
# Not a test: it needs large image files that are not part of the repository.
add_executable(starbench_app_tour app_tour.cpp)
target_link_libraries(starbench_app_tour PRIVATE starbench_app_core)
starbench_target_warnings(starbench_app_tour)
starbench_target_exact_arithmetic(starbench_app_tour)
