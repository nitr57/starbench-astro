// SPDX-License-Identifier: GPL-3.0-or-later

// The list of all processes.
//
// Every process is one line in STARBENCH_PROCESS_LIST below, in alphabetical order. The line
// X(name) stands for the function
//
//     std::unique_ptr<Process> starbench::processes::make_name();
//
// defined in processes/name.cpp, or for a bridge to an external tool in external/<tool>.cpp
// (such as external/graxpert.cpp for graxpert_denoising). The list is written out here on
// purpose: processes do not register themselves through static initialisers, which the linker
// drops from static libraries.

#include "scripts/script_internal.h"

#include <starbench/process.h>

#include <algorithm>
#include <memory>
#include <vector>

#define STARBENCH_PROCESS_LIST(X)                                                                  \
    X(adaptive_histogram_equalisation)                                                             \
    X(add_narrowband)                                                                              \
    X(annotate)                                                                                    \
    X(arcsinh_stretch)                                                                             \
    X(auto_stretch)                                                                                \
    X(balanced_stretch)                                                                            \
    X(brightness_selection)                                                                        \
    X(broadband_star_colour)                                                                       \
    X(colour_balance)                                                                              \
    X(colour_ranges)                                                                               \
    X(continuum_subtraction)                                                                       \
    X(convert_to_srgb)                                                                             \
    X(convolution)                                                                                 \
    X(crop)                                                                                        \
    X(curves)                                                                                      \
    X(dark_structure_enhancement)                                                                  \
    X(deepsnr_noise_reduction)                                                                     \
    X(detail_preserving_stretch)                                                                   \
    X(dual_band_separation)                                                                        \
    X(duo_narrowband_calibration)                                                                  \
    X(dynamic_range_compression)                                                                   \
    X(faint_stars)                                                                                 \
    X(field_join)                                                                                  \
    X(field_match)                                                                                 \
    X(flux_calibration)                                                                            \
    X(gaussian_blur)                                                                               \
    X(generalised_hyperbolic_stretch)                                                              \
    X(gradient_removal)                                                                            \
    X(graxpert_background_extraction)                                                              \
    X(graxpert_denoising)                                                                          \
    X(green_cast_removal)                                                                          \
    X(halo_removal)                                                                                \
    X(image_header)                                                                                \
    X(invert)                                                                                      \
    X(line_pattern_removal)                                                                        \
    X(linear_fit)                                                                                  \
    X(lrgb_combination)                                                                            \
    X(masked_stretch)                                                                              \
    X(midtone_stretch)                                                                             \
    X(morphological_filter)                                                                        \
    X(multiscale_detail)                                                                           \
    X(neutral_background)                                                                          \
    X(pixel_math)                                                                                  \
    X(rc_astro_deconvolution)                                                                      \
    X(rc_astro_noise_reduction)                                                                    \
    X(rc_astro_star_removal)                                                                       \
    X(reference_gradient_removal)                                                                  \
    X(resample)                                                                                    \
    X(rotate)                                                                                      \
    X(saturation)                                                                                  \
    X(siril_denoise)                                                                               \
    X(siril_green_noise_removal)                                                                   \
    X(siril_unclip_stars)                                                                          \
    X(sky_grid_reprojection)                                                                       \
    X(spectrophotometric_colour_calibration)                                                       \
    X(star_selection)                                                                              \
    X(star_stretch)                                                                                \
    X(starnet_star_removal)                                                                        \
    X(statistical_stretch)                                                                         \
    X(unsharp_mask)                                                                                \
    X(wavelet_noise_reduction)                                                                     \
    X(wavelet_sharpening)                                                                          \
    /* end of the list */

namespace starbench {

namespace processes {

#define STARBENCH_DECLARE_PROCESS(name) std::unique_ptr<Process> make_##name();
STARBENCH_PROCESS_LIST(STARBENCH_DECLARE_PROCESS)
#undef STARBENCH_DECLARE_PROCESS

} // namespace processes

namespace {

struct ProcessList {
    std::vector<std::unique_ptr<const Process>> owned;
    std::vector<const Process*> pointers;
};

const ProcessList& process_list() {
    // Built on first use; initialisation of a local static is thread-safe.
    static const ProcessList list = [] {
        ProcessList result;
#define STARBENCH_ADD_PROCESS(name) result.owned.push_back(processes::make_##name());
        STARBENCH_PROCESS_LIST(STARBENCH_ADD_PROCESS)
#undef STARBENCH_ADD_PROCESS
        for (const auto& process : result.owned) {
            result.pointers.push_back(process.get());
        }
        return result;
    }();
    return list;
}

} // namespace

std::span<const Process* const> all_processes() { return process_list().pointers; }

const Process* find_process(std::string_view identifier) {
    const auto& pointers = process_list().pointers;
    const auto found = std::find_if(pointers.begin(), pointers.end(), [&](const Process* process) {
        return process->declaration().identifier == identifier;
    });
    // The processes of the user's scripts come after Starbench's own (starbench/scripts.h).
    return found == pointers.end() ? detail::find_script_process(identifier) : *found;
}

} // namespace starbench
