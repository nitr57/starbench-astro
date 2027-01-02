# SPDX-License-Identifier: GPL-3.0-or-later

# The graphical program "starbench", on Qt 6 Widgets. It uses the engine only through its public
# headers. Everything except main() is in the library starbench_app_core, which the tests link.

if(NOT STARBENCH_WITH_APP)
    return()
endif()

include(StarbenchQt)

add_library(starbench_app_core STATIC
    src/aberration_inspector_window.cpp
    src/aberration_inspector_window.h
    src/about_dialog.cpp
    src/about_dialog.h
    src/appearance_panel.cpp
    src/appearance_panel.h
    src/background.cpp
    src/background.h
    src/black_point_line.cpp
    src/black_point_line.h
    src/branding.cpp
    src/branding.h
    src/branding_drawing.cpp
    src/branding_drawing.h
    src/brush_adjustment.h
    src/calibration_options.cpp
    src/calibration_check.cpp
    src/calibration_texts.cpp
    src/calibration_options.h
    src/calibration_window.cpp
    src/calibration_window.h
    src/camera_suggestion_box.cpp
    src/camera_suggestion_box.h
    src/catalogue_download.cpp
    src/catalogue_download.h
    src/catalogue_settings.cpp
    src/catalogue_settings.h
    src/catalogue_settings_panel.cpp
    src/catalogue_settings_panel.h
    src/catalogue_transport.cpp
    src/catalogue_transport.h
    src/astronomy_menu.cpp
    src/observation_tools.cpp
    src/observation_tools.h
    src/live_comparison.cpp
    src/live_comparison.h
    src/narrowband_studio.cpp
    src/narrowband_studio.h
    src/sky_simulator.cpp
    src/sky_simulator.h
    src/stack_analysis.cpp
    src/stack_analysis.h
    src/channel_matching.cpp
    src/channel_matching.h
    src/astro_detective.cpp
    src/astro_detective.h
    src/channel_commands.cpp
    src/channel_commands.h
    src/channel_dialog.cpp
    src/channel_dialog.h
    src/channel_split_window.cpp
    src/channel_split_window.h
    src/clone_stamp.cpp
    src/clone_stamp.h
    src/colour_calibration_panel.cpp
    src/colour_calibration_panel.h
    src/colour_profiles.cpp
    src/colour_profiles.h
    src/colour_ranges_panel.cpp
    src/colour_ranges_panel.h
    src/continuum_panel.cpp
    src/continuum_panel.h
    src/command_icons.cpp
    src/command_icons.h
    src/command_line.cpp
    src/command_line.h
    src/compute_devices.cpp
    src/compute_devices.h
    src/cosmetic_correction_window.cpp
    src/cosmetic_correction_window.h
    src/crop_frame.cpp
    src/crop_frame.h
    src/curve_editor.cpp
    src/curve_editor.h
    src/debayer_window.cpp
    src/debayer_window.h
    src/direct_processes.cpp
    src/direct_processes.h
    src/display_stretch.cpp
    src/display_stretch.h
    src/display_stretch_window.cpp
    src/display_stretch_window.h
    src/drizzle_run.cpp
    src/drizzle_run.h
    src/drizzle_window.cpp
    src/drizzle_window.h
    src/dual_band_panel.cpp
    src/dual_band_panel.h
    src/engine_texts.cpp
    src/export_dialog.cpp
    src/export_dialog.h
    src/expression_editor.cpp
    src/expression_editor.h
    src/external_tool_settings.cpp
    src/external_tool_settings.h
    src/external_tools_panel.cpp
    src/external_tools_panel.h
    src/field_contours.cpp
    src/field_contours.h
    src/field_illumination_window.cpp
    src/field_illumination_window.h
    src/file_browser_files.cpp
    src/file_browser_files.h
    src/file_browser_model.cpp
    src/file_browser_model.h
    src/file_browser_preview.cpp
    src/file_browser_preview.h
    src/file_browser_window.cpp
    src/file_browser_window.h
    src/file_dialogs.cpp
    src/file_dialogs.h
    src/file_io.cpp
    src/file_io.h
    src/file_targets.cpp
    src/file_targets.h
    src/file_writes.cpp
    src/file_writes.h
    src/fine_adjustment.cpp
    src/fine_adjustment.h
    src/faint_star_panel.cpp
    src/faint_star_panel.h
    src/floating_process_window.cpp
    src/floating_process_window.h
    src/form_layout.h
    src/frame_batch_window.cpp
    src/frame_batch_window.h
    src/frame_review_cache.cpp
    src/frame_review_cache.h
    src/frame_review_frames.cpp
    src/frame_review_frames.h
    src/frame_review_link.cpp
    src/frame_review_link.h
    src/frame_review_plot.cpp
    src/frame_review_plot.h
    src/frame_review_rules.cpp
    src/frame_review_rules.h
    src/frame_review_rules_panel.cpp
    src/frame_review_rules_panel.h
    src/frame_review_view.cpp
    src/frame_review_view.h
    src/frame_review_window.cpp
    src/frame_review_window.h
    src/geometry_panel.cpp
    src/geometry_panel.h
    src/gradient_grid.cpp
    src/gradient_grid.h
    src/halo_panel.cpp
    src/halo_panel.h
    src/gradient_tool.cpp
    src/gradient_tool.h
    src/header_editor.cpp
    src/header_editor.h
    src/help_tip.cpp
    src/help_tip.h
    src/histogram_plot.cpp
    src/histogram_plot.h
    src/clipping.h
    src/live_histogram.cpp
    src/live_histogram.h
    src/histogram_panel.cpp
    src/histogram_panel.h
    src/history_panel.cpp
    src/history_panel.h
    src/history_text.cpp
    src/history_text.h
    src/icons.cpp
    src/icons.h
    src/image_comparison.cpp
    src/image_comparison.h
    src/image_drops.cpp
    src/image_drops.h
    src/image_picking.cpp
    src/image_picking.h
    src/image_session.cpp
    src/image_session.h
    src/image_session_gradient.cpp
    src/image_session_transform.cpp
    src/image_session_variants.cpp
    src/variants_dialog.cpp
    src/variants_dialog.h
    src/image_thumbnail.cpp
    src/image_thumbnail.h
    src/image_view.cpp
    src/image_view.h
    src/image_view_layout.cpp
    src/image_view_layout.h
    src/image_window.cpp
    src/image_window.h
    src/image_window_strip.cpp
    src/image_window_strip.h
    src/integration_run.cpp
    src/integration_run.h
    src/integration_window.cpp
    src/integration_window.h
    src/kernel_view.cpp
    src/kernel_view.h
    src/local_normalisation_run.cpp
    src/local_normalisation_run.h
    src/local_normalisation_window.cpp
    src/local_normalisation_window.h
    src/language.cpp
    src/language.h
    src/layer_actions.cpp
    src/layer_actions.h
    src/layer_id_stream.h
    src/layer_input.cpp
    src/layer_input.h
    src/licence_dialog.cpp
    src/licence_dialog.h
    src/layers_panel.cpp
    src/layers_panel.h
    src/guided_panel.cpp
    src/guided_panel.h
    src/workflow_panel.h
    src/workflow_panel.cpp
    src/basic_lessons.cpp
    src/stacking_lesson.cpp
    src/learning_panel.cpp
    src/learning_panel.h
    src/line_profile_plot.cpp
    src/line_profile_plot.h
    src/line_profile_window.cpp
    src/line_profile_window.h
    src/list_rows.cpp
    src/list_rows.h
    src/log.cpp
    src/log.h
    src/magic_wand.cpp
    src/magic_wand.h
    src/main_tool_bar.cpp
    src/main_tool_bar.h
    src/main_window.cpp
    src/workspace_menu.cpp
    src/main_window.h
    src/mask_brush_tool.cpp
    src/mask_brush_tool.h
    src/mask_images.cpp
    src/mask_images.h
    src/master_assignment.cpp
    src/master_assignment.h
    src/match_panel.cpp
    src/match_panel.h
    src/matrix_editor.cpp
    src/matrix_editor.h
    src/master_dialog.cpp
    src/master_dialog.h
    src/numbers.cpp
    src/numbers.h
    src/frame_workspace.cpp
    src/frame_workspace.h
    src/open_image_input.cpp
    src/open_image_input.h
    src/mcp_http.cpp
    src/mcp_http.h
    src/mcp_protocol.cpp
    src/mcp_protocol.h
    src/mcp_schema.cpp
    src/mcp_schema.h
    src/mcp_server.cpp
    src/mcp_server.h
    src/mcp_settings.cpp
    src/mcp_settings.h
    src/mcp_settings_panel.cpp
    src/mcp_settings_panel.h
    src/mcp_tools.cpp
    src/mcp_tools.h
    src/mcp_workspace.cpp
    src/mcp_workspace.h
    src/minimised_windows.cpp
    src/minimised_windows.h
    src/move_tool.cpp
    src/move_tool.h
    src/object_catalogue_panel.cpp
    src/object_catalogue_panel.h
    src/poster_panel.cpp
    src/poster_panel.h
    src/option_texts.cpp
    src/option_texts.h
    src/paint_tools.cpp
    src/paint_tools.h
    src/panel_dock.cpp
    src/panel_dock.h
    src/multiscale_editor.cpp
    src/multiscale_editor.h
    src/parameter_form.cpp
    src/parameter_form.h
    src/parameter_memory.cpp
    src/parameter_memory.h
    src/pipeline_pages.cpp
    src/pipeline_texts.cpp
    src/pipeline_texts.h
    src/pipeline_window.cpp
    src/pipeline_window.h
    src/plate_solve.cpp
    src/plate_solve.h
    src/plate_solve_window.cpp
    src/plate_solve_window.h
    src/preprocessing_frames.cpp
    src/preprocessing_frames.h
    src/preview_resolution.cpp
    src/preview_resolution.h
    src/process_catalogue.cpp
    src/process_catalogue.h
    src/process_help.cpp
    src/process_help.h
    src/process_icon_file.cpp
    src/process_icon_file.h
    src/process_icon_handle.cpp
    src/process_icon_handle.h
    src/process_icon_layer.cpp
    src/process_icon_layer.h
    src/process_icon_panel.cpp
    src/process_icon_panel.h
    src/process_icon_workspace.cpp
    src/process_icon_workspace.h
    src/process_icons.cpp
    src/process_icons.h
    src/process_symbols.cpp
    src/process_symbols.h
    src/process_window.cpp
    src/process_window.h
    src/process_window_places.cpp
    src/process_window_places.h
    src/profile_line.cpp
    src/profile_line.h
    src/program_font.cpp
    src/program_font.h
    src/program_log.cpp
    src/program_log.h
    src/program_log_window.cpp
    src/program_log_window.h
    src/quick_preview.cpp
    src/quick_preview.h
    src/recent_images.cpp
    src/recent_images.h
    src/render_cache_budget.cpp
    src/render_cache_budget.h
    src/running_work.cpp
    src/running_work.h
    src/save_losses.cpp
    src/save_losses.h
    src/saved_samples_text.cpp
    src/saved_samples_text.h
    src/scoped_parameter_form.cpp
    src/scoped_parameter_form.h
    src/script_processes.cpp
    src/script_processes.h
    src/section_memory.cpp
    src/section_memory.h
    src/section_title.cpp
    src/section_title.h
    src/selection_menu.cpp
    src/selection_menu.h
    src/selection_overlay.cpp
    src/selection_overlay.h
    src/selection_tools.cpp
    src/selection_tools.h
    src/settings.cpp
    src/settings.h
    src/settings_dialog.cpp
    src/settings_dialog.h
    src/small_widgets.cpp
    src/small_widgets.h
    src/source_texts.cpp
    src/source_texts.h
    src/spacing.h
    src/star_alignment_run.cpp
    src/star_alignment_run.h
    src/star_alignment_window.cpp
    src/star_alignment_window.h
    src/star_field_window.cpp
    src/star_field_window.h
    src/star_measurement_window.cpp
    src/star_measurement_window.h
    src/star_width_text.cpp
    src/star_width_text.h
    src/start_picture.cpp
    src/start_picture.h
    src/statistics_window.cpp
    src/statistics_window.h
    src/status_line.cpp
    src/status_line.h
    src/steady_text.cpp
    src/steady_text.h
    src/step_activity.cpp
    src/step_activity.h
    src/step_feedback.cpp
    src/step_feedback.h
    src/stretch_editor.cpp
    src/stretch_editor.h
    src/style.cpp
    src/style.h
    src/style_controls.cpp
    src/style_controls.h
    src/style_windows.cpp
    src/target_line.cpp
    src/target_line.h
    src/text_popup.cpp
    src/text_popup.h
    src/title_bar_contents.cpp
    src/title_bar_contents.h
    src/tool_panel.cpp
    src/tool_panel.h
    src/tool_panel_settings.cpp
    src/tool_panel_settings.h
    src/tutorial_image.cpp
    src/tutorial_image.h
    src/tutorial_mark.h
    src/transform_handles.cpp
    src/transform_handles.h
    src/transform_preview.cpp
    src/transform_preview.h
    src/transform_window.cpp
    src/transform_window.h
    src/update_checker.cpp
    src/update_checker.h
    src/whats_new.cpp
    src/whats_new.h
    src/window_arrangement.cpp
    src/window_arrangement.h
    src/window_edge_grip.cpp
    src/window_edge_grip.h
    src/window_snap.cpp
    src/window_snap.h
    src/workspace_background.cpp
    src/workspace_file.cpp
    src/workspace_background.h
)
set_target_properties(starbench_app_core PROPERTIES AUTOMOC ON)
target_include_directories(starbench_app_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(starbench_app_core PUBLIC starbench::engine Qt6::Core Qt6::Gui Qt6::Widgets
    Qt6::Network)
# Every text for the user goes through tr(); plain C strings do not turn into QString unnoticed.
target_compile_definitions(starbench_app_core PUBLIC
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_TO_ASCII
    QT_NO_CAST_FROM_BYTEARRAY
    QT_NO_URL_CAST_FROM_STRING
)
starbench_target_warnings(starbench_app_core)
if(MSVC)
    # The MCP tool definitions can exceed the standard COFF section limit in Release builds.
    set_property(SOURCE src/mcp_tools.cpp APPEND PROPERTY COMPILE_OPTIONS /bigobj)
endif()
# The interface font comes with the program, as a resource (fonts/LICENSE.txt is its licence).
qt_add_resources(starbench_app_core "program_font"
    PREFIX "/fonts"
    BASE "fonts"
    FILES
        fonts/Inter-Regular.ttf
        fonts/Inter-Medium.ttf
        fonts/Inter-SemiBold.ttf
        fonts/Inter-Bold.ttf
)
# The program's icon at every size it has an image for, from packaging/icons (generate.py there
# makes the images from the drawings); style.cpp lists the same sizes.
set(_starbench_icons "${PROJECT_SOURCE_DIR}/packaging/icons")
set(_starbench_icon_files "")
foreach(_size IN ITEMS 16 20 24 32 40 48 64 128 256 512)
    list(APPEND _starbench_icon_files "${_starbench_icons}/png/starbench-${_size}.png")
endforeach()
qt_add_resources(starbench_app_core "program_icon"
    PREFIX "/icons"
    BASE "${_starbench_icons}/png"
    FILES ${_starbench_icon_files}
)
# The logos for dark and light backgrounds, which the About window draws from their paths in the
# theme in use (about_dialog.cpp), so that the program does not need Qt SVG.
qt_add_resources(starbench_app_core "program_logo"
    PREFIX "/logo"
    BASE "${_starbench_icons}"
    FILES "${_starbench_icons}/logo-on-dark.svg" "${_starbench_icons}/logo-on-light.svg"
)
# The translations of the program's texts (language.h), compiled from app/translations/*.ts
# by lrelease and carried as resources under :/translations. The target update_translations
# brings the .ts files up to date with the texts of the source (lupdate); the build itself only
# reads them. Without STARBENCH_WITH_TRANSLATIONS the program shows English only.
if(STARBENCH_WITH_TRANSLATIONS)
    # lupdate copies translations between texts by heuristics, which are switched off (see
    # docs/developer/translations.md). Earlier versions of the tool have a third one, number,
    # which later ones no longer know and refuse as a name: it is named where the tool lists it.
    set(_starbench_lupdate_options -no-obsolete -locations none
        -disable-heuristic sametext -disable-heuristic similartext)
    get_target_property(_starbench_lupdate Qt6::lupdate IMPORTED_LOCATION)
    if(_starbench_lupdate)
        execute_process(COMMAND "${_starbench_lupdate}" -help
            OUTPUT_VARIABLE _starbench_lupdate_help ERROR_VARIABLE _starbench_lupdate_help
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(_starbench_lupdate_help MATCHES "similartext\\|number")
            list(APPEND _starbench_lupdate_options -disable-heuristic number)
        endif()
    endif()
    qt_add_translations(starbench_app_core
        TS_FILES translations/starbench_de.ts
        RESOURCE_PREFIX "/translations"
        LUPDATE_OPTIONS ${_starbench_lupdate_options}
    )
    # The resource waits for the finished message file. Qt writes the file from two targets of the
    # same directory, the one for lrelease and the one for the resource. With Makefiles each has a
    # copy of the rule, so in a parallel build one of them could empty the file while rcc read it,
    # and the program had no German texts, without a message. The target of the resource is there
    # only once Qt's own deferred call has run (Qt 6.7 and newer), so this call is deferred to
    # the same place, after it. Older versions compile the resource as a part of starbench_app_core.
    function(_starbench_translations_before_resource)
        foreach(_target IN ITEMS starbench_app_core
                starbench_app_core_starbench_app_core_translations)
            if(TARGET ${_target} AND TARGET release_translations)
                add_dependencies(${_target} release_translations)
            endif()
        endforeach()
    endfunction()
    cmake_language(EVAL CODE "cmake_language(DEFER DIRECTORY [[${PROJECT_SOURCE_DIR}]]
        CALL _starbench_translations_before_resource)")
endif()
# The changelog of the repository, which Help › What's New shows (whats_new.h).
qt_add_resources(starbench_app_core "changelog"
    PREFIX "/changelog"
    BASE "${PROJECT_SOURCE_DIR}"
    FILES "${PROJECT_SOURCE_DIR}/CHANGELOG.md"
)
# The build type and whether the build is a package, for the system information of the About
# window; only its source file is compiled again when they change.
if(STARBENCH_PACKAGE)
    set(_starbench_package_build 1)
else()
    set(_starbench_package_build 0)
endif()
set_property(SOURCE src/about_dialog.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    "STARBENCH_BUILD_TYPE=\"$<CONFIG>\"" "STARBENCH_PACKAGE_BUILD=${_starbench_package_build}")
unset(_starbench_package_build)

# CI packages from develop share a version until the next bump. Only their workflow
# run numbers are comparable. For other builds compare the run date with the build date.
set(_starbench_nightly 0)
if(STARBENCH_PACKAGE AND "$ENV{GITHUB_EVENT_NAME}" STREQUAL "push"
   AND "$ENV{GITHUB_REF}" STREQUAL "refs/heads/develop"
   AND "$ENV{GITHUB_RUN_NUMBER}" MATCHES "^[1-9][0-9]*$")
    set(_starbench_nightly "$ENV{GITHUB_RUN_NUMBER}")
endif()
string(TIMESTAMP _starbench_built "%s" UTC)
set_property(SOURCE src/update_checker.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    "STARBENCH_NIGHTLY=${_starbench_nightly}" "STARBENCH_BUILT=${_starbench_built}")
unset(_starbench_nightly)
unset(_starbench_built)
starbench_target_exact_arithmetic(starbench_app_core)

add_executable(starbench src/main.cpp)
# A graphical program on Windows, without a console window.
set_target_properties(starbench PROPERTIES WIN32_EXECUTABLE ON)
target_link_libraries(starbench PRIVATE starbench_app_core)
starbench_target_warnings(starbench)
starbench_target_exact_arithmetic(starbench)

if(WIN32)
    # The icon of starbench.exe, as a resource of the executable.
    enable_language(RC)
    set(STARBENCH_WINDOWS_ICON "${_starbench_icons}/starbench.ico")
    configure_file(windows/starbench.rc.in "${CMAKE_CURRENT_BINARY_DIR}/starbench.rc" @ONLY)
    target_sources(starbench PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/starbench.rc")
    set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/starbench.rc" APPEND PROPERTY
        OBJECT_DEPENDS "${STARBENCH_WINDOWS_ICON}")
endif()

if(APPLE)
    # An application bundle, Starbench.app, with its Info.plist. STARBENCH_MACOS_MINIMUM_VERSION
    # is what the binaries are built for (CMAKE_OSX_DEPLOYMENT_TARGET), or, when that is not
    # set, the oldest macOS the packages are built for: Qt 6.10 needs macOS 13, and the XISF
    # library a C++ library that converts floating-point numbers to text, which 13.3 has.
    set(STARBENCH_MACOS_BUNDLE_IDENTIFIER "org.starbench-astro.starbench" CACHE STRING
        "The bundle identifier of Starbench.app (CFBundleIdentifier)")
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(STARBENCH_MACOS_MINIMUM_VERSION "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    else()
        set(STARBENCH_MACOS_MINIMUM_VERSION 13.3)
    endif()
    set(STARBENCH_MACOS_EXECUTABLE_NAME "${STARBENCH_MACOS_BUNDLE_NAME}")
    configure_file(macos/Info.plist.in "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
    set_target_properties(starbench PROPERTIES
        MACOSX_BUNDLE ON
        OUTPUT_NAME "${STARBENCH_MACOS_BUNDLE_NAME}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")
    # The icon of the bundle (CFBundleIconFile), copied into Contents/Resources.
    target_sources(starbench PRIVATE "${_starbench_icons}/Starbench.icns")
    set_source_files_properties("${_starbench_icons}/Starbench.icns" PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)
endif()
install(TARGETS starbench
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    BUNDLE DESTINATION .)
if(UNIX AND NOT APPLE)
    # The entry of the application menus and its icon in the hicolor theme, in the layout of the
    # freedesktop.org specifications under share/ (see cmake/StarbenchInstallDirs.cmake).
    set(_starbench_desktop_id org.starbench_astro.starbench)
    install(FILES "linux/${_starbench_desktop_id}.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    foreach(_size IN ITEMS 16 24 32 48 64 128 256 512)
        install(FILES "${_starbench_icons}/png/starbench-${_size}.png"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${_size}x${_size}/apps"
            RENAME "${_starbench_desktop_id}.png")
    endforeach()
    install(FILES "${_starbench_icons}/icon.svg"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME "${_starbench_desktop_id}.svg")
endif()
if(STARBENCH_PACKAGE)
    # Qt's libraries and plugins into the package.
    include(StarbenchDeployQt)
endif()

if(STARBENCH_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# Include the actual preview and apply workers in the interactive benchmark on Qt builds.
if(TARGET engine_benchmark)
    target_sources(engine_benchmark PRIVATE tests/interactive_benchmark.cpp)
    target_link_libraries(engine_benchmark PRIVATE starbench_app_core)
    target_compile_definitions(engine_benchmark PRIVATE STARBENCH_INTERACTIVE_BENCHMARK=1)
endif()
