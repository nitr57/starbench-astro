// SPDX-License-Identifier: GPL-3.0-or-later

// Which parameters hold a value that belongs to one image (ParameterDeclaration::of_image), which
// the program leaves out of the settings that Annotation keeps for its next window.
//
// Every parameter of every process is listed below, in the order of its declaration, those of
// one image with a "*" before them and those whose values decide it each (of_image_when, an
// expression that may name other open images) with a "?", so that a new parameter or a new
// process fails this test until someone decided whether its value belongs to one image: a place
// or a rectangle in its pixels, the name of another open image, a centre on its sky, or what a
// measurement or a step of one image found together with the choice that takes it as given.

#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using starbench::ParameterDeclaration;
using starbench::Process;
using starbench::TextParameter;

namespace {

/// The parameters of every process in the order of their declarations; "*" marks one of one
/// image, "?" one whose values decide it each.
const std::map<std::string, std::string, std::less<>> decided = {
    {"adaptive_histogram_equalisation", "region region_size contrast_limit amount colour"},
    {"add_narrowband", "*source hue strength blend background saturation"},
    {"annotate",
     "style labels text_size *poster_zoom *poster_x *poster_y deep_sky stars name_rule "
     "messier_first star_limit *hide catalogues "
     "other_designations *objects marker_size colour_by_type halo legend grid grid_spacing "
     "constellation_borders constellation_names constellation_lines *constellations *figures "
     "compass scale_bar caption *caption_title caption_centre caption_field caption_orientation "
     "caption_date caption_optics caption_exposure photographer credit_line"},
    {"arcsinh_stretch",
     "strength_from background_target strength black_point_from shadow_clipping black_point "
     "keep_colour brightness highlights whitening_power colour_keeping shadow_falloff"},
    {"auto_stretch", "background_target link_channels shadow_clipping"},
    {"balanced_stretch", "target_median strength shadow_reserve auto_white"},
    {"brightness_selection",
     "source lower upper softness screening blur invert brightness *mask_strokes"},
    {"broadband_star_colour",
     "strength saturation reach white_reference target_camera target_colour_sensor target_sensor "
     "target_glass red_band green_band blue_band colour_sources other_stars catalogue_depth "
     "magnitude_limit solve_first typical_temperature channels channel_colour_sensor "
     "channel_sensor channel_glass channel_front_filter red_channel green_channel blue_channel "
     "red_centre red_width green_centre green_width blue_centre blue_width most_spectra "
     "search_radius disagreement lowest_signal_to_noise saturation_level faintest largest "
     "kept_curves"},
    {"colour_balance", "red green blue keep_brightness"},
    {"colour_ranges",
     "result shown_range red_hue_shift red_saturation red_lightness red_width red_softness "
     "orange_hue_shift orange_saturation orange_lightness orange_width orange_softness "
     "yellow_hue_shift yellow_saturation yellow_lightness yellow_width yellow_softness "
     "green_hue_shift green_saturation green_lightness green_width green_softness cyan_hue_shift "
     "cyan_saturation cyan_lightness cyan_width cyan_softness blue_hue_shift blue_saturation "
     "blue_lightness blue_width blue_softness purple_hue_shift purple_saturation "
     "purple_lightness purple_width purple_softness magenta_hue_shift magenta_saturation "
     "magenta_lightness magenta_width magenta_softness free_hue_shift free_saturation "
     "free_lightness free_start free_end free_softness colour_limit colour_fade shadow_limit "
     "shadow_fade protect_highlights highlight_limit highlight_fade keep_in_range"},
    {"continuum_subtraction",
     "*continuum *second_continuum *third_continuum star_removal *starless_narrowband "
     "*starless_continuum *starless_second_continuum *starless_third_continuum stars "
     "match_star_sizes red_channel green_channel blue_channel *weights *given_weights "
     "*given_blur faintest_snr most_stars rejection fewest_stars line_correction emission_line "
     "narrowband_width continuum_filter second_continuum_filter third_continuum_filter "
     "colour_sensor line_share"},
    {"convert_to_srgb", "outside_colours"},
    {"convolution", "kernel radius shape aspect_ratio rotation matrix *kernel_image kernel_centre "
                    "remove_background keep_brightness result"},
    {"crop",
     "mode *left *top *width *height relative_left relative_top relative_width relative_height "
     "margin_left margin_top margin_right margin_bottom canvas_width canvas_height anchor "
     "*centre_x *centre_y *turned_width *turned_height *angle scale flip_horizontal "
     "flip_vertical interpolation fill fill_red fill_green fill_blue"},
    {"curves",
     "points points_red points_green points_blue points_luminance points_lightness points_lab_a "
     "points_lab_b points_chroma points_relative_chroma points_hue points_saturation "
     "interpolation acts_on range_lower range_upper range_softness range_inward range_blur "
     "range_source range_invert *mask_strokes"},
    {"dark_structure_enhancement",
     "amount smallest_scale largest_scale noise_threshold shadow_protection layers result"},
    {"deepsnr_noise_reduction", "model linear stride shadows_clipping target_background"},
    {"detail_preserving_stretch",
     "background_target shadow_clipping highlight_protection contrast_recovery scale_separation "
     "colour_saturation neutral_background"},
    {"dual_band_separation",
     "matrix camera colour_sensor glass sensor red_filter green_filter blue_filter ha_centre "
     "ha_width oiii_centre oiii_width filter_curve red_ha green_ha blue_ha red_oiii green_oiii "
     "blue_oiii *red_factor *green_factor *blue_factor balmer_decrement pedestal ceiling "
     "kept_curves"},
    {"duo_narrowband_calibration",
     "?factors mode strength colour_sensor glass front_filter ha_width oiii_width solve_first "
     "star_limit magnitude_limit saturation_level search_radius aperture *red_factor *green_factor "
     "*blue_factor kept_curves kept_response"},
    {"dynamic_range_compression",
     "layers smoothing iterations inverted_iterations overdrive lightness_mask midtones "
     "midtones_balance fine_ringing broad_ringing amount colour preserve_hue"},
    {"faint_stars", "amount limit threshold result *star_edits"},
    {"field_join", "*fields seam feather noise_weights maps"},
    {"field_match",
     "*solution *fields gains background reference *reference_field *given_solution"},
    {"flux_calibration",
     "sample_scale camera colour_sensor sensor glass front_filter filters red_filter "
     "green_filter blue_filter red_centre red_width green_centre green_width blue_centre "
     "blue_width filter line_centre line_width star_limit magnitude_limit colour_index_stars "
     "solve_first *measurement *measured_scale most_stars rejection fewest_stars "
     "largest_factor_error largest_slope lowest_signal_to_noise aperture_correction "
     "saturation_level search_radius aperture"},
    {"gaussian_blur", "radius"},
    {"generalised_hyperbolic_stretch",
     "curve curve_red curve_green curve_blue stretch_factor stretch_factor_red "
     "stretch_factor_green stretch_factor_blue local_intensity local_intensity_red "
     "local_intensity_green local_intensity_blue symmetry_point symmetry_point_red "
     "symmetry_point_green symmetry_point_blue shadow_protection shadow_protection_red "
     "shadow_protection_green shadow_protection_blue highlight_protection "
     "highlight_protection_red highlight_protection_green highlight_protection_blue black_point "
     "black_point_red black_point_green black_point_blue keep_colour inverse"},
    {"gradient_removal",
     "model *sampling *excluded_cells degree stiffness correction result samples_across "
     "tolerance keep_level"},
    {"graxpert_background_extraction", "correction smoothing ai_version use_gpu"},
    {"graxpert_denoising", "strength batch_size ai_version use_gpu"},
    {"green_cast_removal", "colour amount reference preserve_lightness keep_luminance"},
    {"halo_removal",
     "*x *y *more_stars star_shape reach channels strength result free_centre centre_bound "
     "ring_cap pixel_clamp disc *disc_x *disc_y disc_bound"},
    {"image_header", "*edits"},
    {"invert", ""},
    {"line_pattern_removal",
     "lines partial result pieces partial_limit protection background_scale per_colour"},
    {"linear_fit", "fit_to *reference low_limit high_limit clip *functions *given_functions"},
    {"lrgb_combination",
     "*luminance *red *green *blue method lightness saturation luminance_weight match_luminance "
     "red_weight green_weight blue_weight uniform_rgb chrominance_noise_reduction "
     "smoothed_layers protected_layers keep_in_range"},
    {"masked_stretch",
     "background_target steps clipped_to_black protect_by background_area *area_left *area_top "
     "*area_width *area_height background_floor background_ceiling"},
    {"midtone_stretch",
     "black_point midtone white_point channels_apart green_black_point green_midtone "
     "green_white_point blue_black_point blue_midtone blue_white_point black_point_red "
     "midtone_red white_point_red black_point_green midtone_green white_point_green "
     "black_point_blue midtone_blue white_point_blue"},
    {"morphological_filter", "operation radius"},
    {"multiscale_detail",
     "result layers colour protect_stars blend scale_1_amount scale_2_amount scale_4_amount "
     "scale_8_amount scale_16_amount scale_32_amount scale_64_amount scale_128_amount "
     "scale_1_threshold scale_2_threshold scale_4_threshold scale_8_threshold scale_16_threshold "
     "scale_32_threshold scale_64_threshold scale_128_threshold scale_1_reduction "
     "scale_2_reduction scale_4_reduction scale_8_reduction scale_16_reduction scale_32_reduction "
     "scale_64_reduction scale_128_reduction"},
    {"neutral_background",
     "correction target tolerance ceiling background_area *area_left *area_top *area_width "
     "*area_height"},
    {"pixel_math", "?expression"},
    {"rc_astro_deconvolution",
     "correct_only lunar_planetary sharpen_stars adjust_halos sharpen_nonstellar automatic_psf "
     "psf_diameter ml_version overlap tool_device"},
    {"rc_astro_noise_reduction",
     "intensity_colour_separation frequency_separation denoise denoise_intensity denoise_colour "
     "denoise_high denoise_low denoise_intensity_high denoise_intensity_low denoise_colour_high "
     "denoise_colour_low frequency_scale iterations ml_version overlap tool_device"},
    {"rc_astro_star_removal", "result ml_version overlap tool_device"},
    {"reference_gradient_removal",
     "reference_source *reference reference_channel gradient_scale reference_gradient vignetting "
     "result *reference_scale *given_scales tolerance *model *given_model"},
    {"resample", "size_by scale width height factor statistic interpolation"},
    {"rotate", "operation angle canvas interpolation fill fill_red fill_green fill_blue"},
    {"saturation",
     "amount hue_centre hue_width hue_falloff shadow_limit shadow_fade protect_highlights "
     "highlight_limit highlight_fade keep_in_range"},
    {"siril_denoise", "modulation cosmetic_correction stabilise_variance independent_channels"},
    {"siril_green_noise_removal", "method amount preserve_lightness"},
    {"siril_unclip_stars", ""},
    {"sky_grid_reprojection",
     "*fields *grid orientation placement placement_model placement_gauge placement_scatter "
     "*centre_ra *centre_dec *scale *rotation *placement_corrections interpolation ringing_limit "
     "no_data"},
    {"spectrophotometric_colour_calibration",
     "white_point white_reference neutralise_background background_area *area_left *area_top "
     "*area_width *area_height camera colour_sensor sensor glass "
     "front_filter filters red_filter green_filter blue_filter red_centre red_width green_centre "
     "green_width blue_centre blue_width star_limit magnitude_limit colour_index_stars "
     "solve_first *factors *red_factor *green_factor *blue_factor normalisation most_stars "
     "free_slope rejection fewest_stars largest_factor_error largest_slope "
     "lowest_signal_to_noise saturation_level search_radius aperture"},
    {"star_selection", "faintest largest growth softness invert compactness"},
    {"star_stretch", "amount profile_hardness colour_keeping shadow_falloff"},
    {"starnet_star_removal", "result linear upsample stride"},
    {"statistical_stretch", "background_target shadow_clipping channels colour_keeping"},
    {"unsharp_mask", "radius amount threshold colour deringing star_protection"},
    {"wavelet_noise_reduction",
     "strength scales amount colour falloff colour_strength shrinkage protection"},
    {"wavelet_sharpening", "amount scales noise_threshold colour falloff deringing"},
};

/// The parameters of the process as the table writes them.
std::string written(const Process& process) {
    std::ostringstream text;
    bool first = true;
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        text << (first ? "" : " ")
             << (parameter.of_image ? "*" : (parameter.of_image_when ? "?" : ""))
             << parameter.identifier;
        first = false;
    }
    return text.str();
}

} // namespace

TEST_CASE("every parameter of every process is decided whether it belongs to one image",
          "[process]") {
    std::size_t listed = 0;
    for (const Process* process : starbench::all_processes()) {
        const std::string& identifier = process->declaration().identifier;
        CAPTURE(identifier);
        const auto found = decided.find(identifier);
        // A process or a parameter that is not listed yet: decide for each parameter whether its
        // value belongs to one image (of_image), and list them here.
        INFO("The line of the process as declared now: {\"" << identifier << "\", \""
                                                            << written(*process) << "\"},");
        CHECK(found != decided.end());
        if (found != decided.end()) {
            CHECK(found->second == written(*process));
            ++listed;
        }
    }
    // No process listed that is gone.
    CHECK(listed == decided.size());
}

TEST_CASE("the names of other open images belong to one image", "[process]") {
    for (const Process* process : starbench::all_processes()) {
        for (const ParameterDeclaration& parameter : process->declaration().parameters) {
            CAPTURE(process->declaration().identifier, parameter.identifier);
            if (const auto* text = std::get_if<TextParameter>(&parameter.kind)) {
                if (text->names_image || text->names_images) {
                    CHECK(parameter.of_image);
                }
            }
        }
    }
}

TEST_CASE("of_one_image marks a declaration and changes nothing else", "[process]") {
    const ParameterDeclaration plain{
        .identifier = "x", .label = "X", .help = "A place.", .kind = starbench::RealParameter{}};
    const ParameterDeclaration marked = starbench::of_one_image(plain);
    CHECK_FALSE(plain.of_image);
    CHECK(marked.of_image);
    CHECK(marked.identifier == plain.identifier);
    CHECK(marked.default_value() == plain.default_value());
}

TEST_CASE("an expression of Pixel Math belongs to one image where it reads other images",
          "[process]") {
    const Process* pixel_math = starbench::find_process("pixel_math");
    REQUIRE(pixel_math != nullptr);
    const ParameterDeclaration* expression = pixel_math->declaration().find_parameter("expression");
    REQUIRE(expression != nullptr);
    CHECK_FALSE(expression->of_image);
    using starbench::value_of_one_image;
    // Other open images by their names, also inside a function.
    CHECK(value_of_one_image(*expression, std::string("v - image(\"Stars\")")));
    CHECK(value_of_one_image(*expression, std::string("max(v, image(\"Ha\", r))")));
    // The image itself, its statistics and the default: a way of working.
    CHECK_FALSE(value_of_one_image(*expression, std::string("v")));
    CHECK_FALSE(value_of_one_image(*expression, std::string("max(0, v - 0.01) * 1.2")));
    CHECK_FALSE(value_of_one_image(*expression, std::string("v / highest(v)")));
    // An expression with a mistake names no image it could read.
    CHECK_FALSE(value_of_one_image(*expression, std::string("v +")));
    // Every example that reads other images belongs to one image, and only those.
    const auto& examples = std::get<TextParameter>(expression->kind).examples;
    std::size_t reading = 0;
    for (const std::string& example : examples) {
        CAPTURE(example);
        starbench::ParameterSet parameters = pixel_math->default_parameters();
        parameters.set("expression", example);
        const bool reads = !pixel_math->images_read(parameters).empty();
        reading += reads ? 1 : 0;
        CHECK(value_of_one_image(*expression, example) == reads);
    }
    CHECK(reading > 0);
    // A parameter marked of_image belongs to one image with every value.
    const ParameterDeclaration marked = starbench::of_one_image(*expression);
    CHECK(value_of_one_image(marked, std::string("v")));
}
