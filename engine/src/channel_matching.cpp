// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/channel_matching.h>

#include "frames/integration_frames.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "text/number_text.h"

#include <starbench/colour_filter_array.h>
#include <starbench/flux_scale.h>
#include <starbench/frame_weight.h>
#include <starbench/psf_signal.h>
#include <starbench/result_metadata.h>
#include <starbench/star_field.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace starbench {

namespace {

const ImageMetadata& metadata(const MatchingSource& source) {
    return source.header ? *source.header : source.image.metadata();
}

void clear_measurements(ImageMetadata& header) {
    header.display_function.reset();
    std::erase_if(header.keywords, [](const HeaderKeyword& k) {
        return is_weight_keyword(k.name) || is_psf_signal_keyword(k.name) ||
               detail::is_integration_noise_keyword(k.name) ||
               (k.name.starts_with('M') && detail::is_integration_noise_keyword(k.name.substr(1)));
    });
}

void history(Image& image, std::string text) {
    image.metadata().keywords.push_back({"HISTORY", std::monostate{}, std::move(text)});
}

Image plane_copy(const Image& image, std::size_t channel) {
    Image mono = Image::uninitialized(image.width(), image.height(), 1);
    std::ranges::copy(image.plane(channel), mono.plane(0).begin());
    return mono;
}

} // namespace

HdrComposition compose_hdr(MatchingSource longer, MatchingSource shorter, double start, double end,
                           const ExecutionContext& context) {
    const Image& a = longer.image;
    const Image& b = shorter.image;
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels() ||
        (a.channels() != 1 && a.channels() != 3))
        throw ProcessError("HDR Composition needs two registered images of the same size, "
                           "both monochrome or both RGB.");
    for (const auto* input : {&longer, &shorter}) {
        const auto cfa = read_cfa_pattern(metadata(*input), a.channels(), a.height());
        if (cfa.pattern || cfa.unrecognised)
            throw ProcessError("Debayer colour images before HDR Composition.");
    }
    if (!(start > 0.0 && start < end && end <= 1.0))
        throw ProcessError("The transition must start above zero and end at a higher level "
                           "up to one.");

    const std::array sources{
        MetadataSource{&metadata(longer), longer.name, a.width(), a.height()},
        MetadataSource{&metadata(shorter), shorter.name, b.width(), b.height()}};
    auto common = result_metadata(sources, a.width(), a.height());
    if (!common.solution_source && !common.notes.empty())
        throw ProcessError(common.notes.front());

    // Put the higher signal-to-noise exposure on the independent axis. Using the short
    // exposure as the output scale also keeps recovered highlights in its display range.
    HdrComposition result;
    result.fit = fit_linear(a, b, 0.0, start, context.part(0.0, 0.85));
    for (const auto& fit : result.fit.channels) {
        if (!(fit.scale > 0.0) || !std::isfinite(fit.scale) || !std::isfinite(fit.offset))
            throw ProcessError("The exposures do not have a positive linear relationship.");
    }
    result.image = Image::uninitialized(a.width(), a.height(), a.channels());
    const auto& lines = result.fit.channels;
    std::array<std::span<const float>, 3> left, right;
    std::array<std::span<float>, 3> out;
    for (std::size_t c = 0; c < a.channels(); ++c) {
        left[c] = a.plane(c);
        right[c] = b.plane(c);
        out[c] = result.image.plane(c);
    }
    detail::parallel_for(
        a.plane_size(), 65536, context.part(0.85, 1.0), [&](std::size_t begin, std::size_t last) {
            for (std::size_t i = begin; i < last; ++i) {
                // Use one smoothstep for all channels so even a single saturated plane
                // hands over the whole colour, without a slope change at either threshold.
                double peak = 0.0;
                for (std::size_t c = 0; c < a.channels(); ++c)
                    peak = std::max(peak, static_cast<double>(left[c][i]));
                const double t = std::clamp((peak - start) / (end - start), 0.0, 1.0);
                const double weight = t * t * (3.0 - 2.0 * t);
                for (std::size_t c = 0; c < a.channels(); ++c) {
                    const double x = left[c][i];
                    const float y = right[c][i];
                    float& sample = out[c][i];
                    if (!std::isfinite(x) || (weight == 1.0 && std::isfinite(y))) {
                        sample = y;
                    } else {
                        const double fitted = lines[c].scale * x + lines[c].offset;
                        sample = detail::float_result(
                            std::isfinite(y) ? std::lerp(fitted, static_cast<double>(y), weight)
                                             : fitted);
                    }
                }
            }
        });
    for (const auto& note : common.notes)
        context.report_message(note);
    result.image.metadata() = std::move(common.metadata);
    clear_measurements(result.image.metadata());
    remove_flux_scale(result.image.metadata());
    report_flux_scale_removed(holds_flux_scale(metadata(longer)) ||
                                  holds_flux_scale(metadata(shorter)),
                              result.image.metadata(), "HDR Composition", context);
    history(result.image, "Starbench HDR Composition: " + longer.name + " to " + shorter.name +
                              ", transition " + detail::shortest_real_text(start) + " to " +
                              detail::shortest_real_text(end));
    history(result.image, "Long to short (offset, gain): " + linear_functions_text(lines));
    return result;
}

PsfMatch match_channel_psfs(MatchingSource source, const ExecutionContext& context) {
    const auto& rgb = source.image;
    if (rgb.channels() != 3)
        throw ProcessError("PSF Matching needs an RGB image.");
    PsfMatch result;
    StarDetectionOptions options;
    options.sample_stars = 2048;
    for (std::size_t c = 0; c < 3; ++c) {
        const double begin = static_cast<double>(c) * 0.25;
        const auto field = summarise_star_field(
            measure_stars(plane_copy(rgb, c), options, context.part(begin, begin + 0.25)));
        if (field.fwhm.count < 3 || !(field.fwhm.median > 0.0) || !std::isfinite(field.fwhm.median))
            throw ProcessError("PSF Matching needs at least three clean, unsaturated stars "
                               "in every channel.");
        result.fwhm[c] = field.fwhm.median;
    }
    const double widest = std::ranges::max(result.fwhm);
    result.image = rgb;
    result.image.metadata() = metadata(source);
    clear_measurements(result.image.metadata());
    history(result.image, "Starbench PSF Matching: " + source.name);
    const auto* blur = find_process("gaussian_blur");
    for (std::size_t c = 0; c < 3; ++c) {
        if (context.cancel_requested())
            throw ProcessCancelled();
        // Gaussian variances add under convolution, as in Continuum Subtraction.
        constexpr double fwhm_per_sigma = 2.3548200450309493;
        const double width = result.fwhm[c];
        const double sigma = std::sqrt((widest - width) * (widest + width)) / fwhm_per_sigma;
        const double begin = 0.75 + static_cast<double>(c) / 12.0;
        const double end = 0.75 + static_cast<double>(c + 1) / 12.0;
        if (sigma >= 0.3) {
            Image mono = plane_copy(rgb, c);
            auto settings = blur->default_parameters();
            settings.set("radius", sigma);
            blur->apply(mono, settings, context.part(begin, end));
            result.sigma[c] = sigma;
            std::ranges::copy(mono.plane(0), result.image.plane(c).begin());
        } else {
            context.report_progress(end);
        }
        history(result.image, "Channel " + std::to_string(c + 1) + " FWHM " +
                                  detail::shortest_real_text(width) + " px, Gaussian sigma " +
                                  detail::shortest_real_text(result.sigma[c]) + " px");
    }
    return result;
}

} // namespace starbench
