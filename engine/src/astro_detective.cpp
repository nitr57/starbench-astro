// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/astro_detective.h>

#include "process/float_result.h"
#include "process/parallel.h"

#include <starbench/channels.h>
#include <starbench/colour_filter_array.h>
#include <starbench/registration.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace starbench {

namespace {

double median(std::vector<double>& values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return values.size() % 2 == 0 ? (*middle + *std::max_element(values.begin(), middle)) / 2
                                  : *middle;
}

double scatter(std::vector<double>& values, double centre) {
    for (double& value : values) {
        value = std::abs(value - centre);
    }
    return mad_to_standard_deviation * median(values);
}

// The registration engine uses the brightest 2000 stars. Keep the others for the search.
StarMeasurement brightest(const StarMeasurement& field) {
    StarMeasurement sample;
    sample.width = field.width;
    sample.height = field.height;
    const auto count = std::min<std::size_t>(field.stars.size(), 2000);
    sample.stars.assign(field.stars.begin(),
                        field.stars.begin() + static_cast<std::ptrdiff_t>(count));
    return sample;
}

bool usable(const MeasuredStar& star) {
    return !star.saturated && !star.edge && !star.crowded && star.flux > 0 &&
           std::isfinite(star.flux) && star.fwhm > 0 && star.fwhm <= 32;
}

double broaden(Image& image, double narrow, double wide, const ExecutionContext& context) {
    // Gaussian variances add in convolution. Use the same lower limit as Gaussian Blur.
    const double sigma = std::sqrt((wide * wide - narrow * narrow) / (8 * std::log(2.0)));
    if (sigma >= 0.3) {
        const auto* blur = find_process("gaussian_blur");
        auto parameters = blur->default_parameters();
        parameters.set("radius", sigma);
        blur->apply(image, parameters, context);
        // A Gaussian of fixed flux has a peak inversely proportional to its variance.
        return (narrow * narrow) / (wide * wide);
    }
    return 1.0;
}

// Measure a small aperture on the difference at the fitted position in the brighter epoch.
// Accept only changes of that sign. This tests each common star once per direction and
// includes stars seen in just one image. Reject holes, clipped apertures and isolated spikes.
void examine(DetectiveResult& result, double x, double y, double amplitude, int sign,
             double fractional_error, double threshold) {
    const Image& image = result.difference;
    const double radius = std::max(1.25, result.fwhm / 2);
    const double outer = radius * 5;
    if (!(x >= outer && y >= outer && x + outer < static_cast<double>(image.width()) &&
          y + outer < static_cast<double>(image.height()))) {
        return;
    }
    std::vector<double> sky;
    std::vector<double> core;
    for (auto j = static_cast<std::size_t>(y - outer); static_cast<double>(j) < y + outer; ++j) {
        const double dy = static_cast<double>(j) + 0.5 - y;
        for (auto i = static_cast<std::size_t>(x - outer); static_cast<double>(i) < x + outer;
             ++i) {
            const double dx = static_cast<double>(i) + 0.5 - x;
            const double r2 = dx * dx + dy * dy;
            if (r2 > outer * outer) {
                continue;
            }
            const double value = image.at(i, j);
            if (!std::isfinite(value)) {
                return;
            }
            if (r2 <= radius * radius) {
                core.push_back(value);
            } else if (r2 >= 9 * radius * radius) {
                sky.push_back(value);
            }
        }
    }
    if (sky.empty() || core.size() < 3) {
        return;
    }
    const double background = median(sky);
    double sum = 0;
    for (double value : core) {
        sum += value - background;
    }
    const double change = sum / static_cast<double>(core.size());
    // Registration and smoothing correlate adjacent pixels. Do not divide their scatter by
    // sqrt(n). The paired stars also measure the fractional uncertainty of the flux scale.
    const double noise =
        std::hypot(std::max(result.noise, scatter(sky, background)), fractional_error * amplitude);
    if (sign * change > 0 && noise > 0 && std::abs(change) >= threshold * noise &&
        sign * (median(core) - background) >= std::abs(change) / 2) {
        result.candidates.push_back({x, y, change, std::abs(change) / noise});
    }
}

} // namespace

DetectiveResult detect_changes(const Image& reference, const Image& comparison, double threshold,
                               const ExecutionContext& context) {
    if (!(threshold > 0 && std::isfinite(threshold))) {
        throw ParameterError("threshold", "the threshold must be positive and finite");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    for (const Image* input : {&reference, &comparison}) {
        const auto cfa = read_cfa_pattern(input->metadata(), input->channels(), input->height());
        if (cfa.pattern || cfa.unrecognised)
            throw ProcessError("Debayer colour images before searching for changes.");
        if (input->channels() != 1 && input->channels() != 3) {
            throw ProcessError("Astro Detective needs monochrome or RGB images.");
        }
    }
    const StarMeasurement a = measure_stars(reference, {}, context.part(0.0, 0.2));
    const StarMeasurement b = measure_stars(comparison, {}, context.part(0.2, 0.4));
    StarMatchingOptions matching;
    matching.model = TransformModel::affine;
    const auto match = match_stars(brightest(a), brightest(b), matching);
    const double scale = summarise_transform(match.transform, a.width, a.height).scale;
    if (!(scale > 0.0 && std::isfinite(scale)) || match.rms_residual > 0.75) {
        throw ProcessError("The matched stars do not give a reliable alignment.");
    }

    std::vector<double> ratios;
    std::vector<double> widths_a;
    std::vector<double> widths_b;
    for (const auto& pair : match.pairs) {
        const auto& first = a.stars[pair.reference];
        const auto& second = b.stars[pair.frame];
        if (usable(first) && usable(second) && first.signal_to_noise >= 10 &&
            second.signal_to_noise >= 10) {
            // The transformation maps reference coordinates to comparison coordinates.
            // One reference pixel spans scale squared comparison pixels.
            ratios.push_back(first.flux / second.flux * scale * scale);
            widths_a.push_back(first.fwhm);
            widths_b.push_back(second.fwhm / scale);
        }
    }
    if (ratios.size() < 5) {
        throw ProcessError("At least five isolated, unsaturated star pairs are needed.");
    }

    DetectiveResult result;
    result.pairs = ratios.size();
    result.rms_residual = match.rms_residual;
    result.gain = median(ratios);
    if (!(result.gain > 0 && std::isfinite(result.gain))) {
        throw ProcessError("The matched stars do not give a reliable brightness scale.");
    }
    const double fractional_error = std::max(0.01, scatter(ratios, result.gain) / result.gain);
    const double width_a = median(widths_a);
    const double width_b = median(widths_b);
    result.fwhm = std::max(width_a, width_b);

    Image first = reference.channels() == 1
                      ? reference
                      : extract_luminance(reference, "reference", LuminanceKind::luminance,
                                          context.part(0.4, 0.45));
    Image& diff = result.difference;
    {
        Image grey;
        if (comparison.channels() != 1) {
            grey = extract_luminance(comparison, "comparison", LuminanceKind::luminance,
                                     context.part(0.45, 0.5));
        }
        diff = resample_frame(comparison.channels() == 1 ? comparison : grey, match.transform,
                              a.width, a.height, default_interpolation, context.part(0.5, 0.67));
        diff.metadata() = {};
    }

    double peak_a = 1.0, peak_b = 1.0;
    if (width_a < width_b) {
        peak_a = broaden(first, width_a, width_b, context.part(0.67, 0.76));
    } else {
        peak_b = broaden(diff, width_b, width_a, context.part(0.67, 0.76));
    }
    const auto pixels = diff.samples();
    const auto base = first.samples();
    detail::parallel_for(
        pixels.size(), 65536, context.part(0.76, 0.8), [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                pixels[i] = std::isfinite(pixels[i]) && std::isfinite(base[i])
                                ? detail::float_result(result.gain * pixels[i] - base[i])
                                : std::numeric_limits<float>::quiet_NaN();
            }
        });
    first = {};
    const auto stats = image_statistics(diff, context.part(0.8, 0.88)).front();
    if (!std::isfinite(stats.median)) {
        throw ProcessError("The images have no usable overlap.");
    }
    result.offset = -stats.median;
    result.noise = mad_to_standard_deviation * stats.mad;
    detail::parallel_for(pixels.size(), 65536, context.part(0.88, 0.92),
                         [&](std::size_t begin, std::size_t end) {
                             for (auto i = begin; i < end; ++i) {
                                 pixels[i] = detail::float_result(pixels[i] + result.offset);
                             }
                         });
    for (const auto& star : a.stars) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        if (usable(star)) {
            examine(result, star.x, star.y, peak_a * star.amplitude, -1, fractional_error,
                    threshold);
        }
    }
    context.report_progress(0.96);
    for (const auto& star : b.stars) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        if (usable(star)) {
            if (const auto p = match.transform.invert(star.x, star.y)) {
                examine(result, (*p)[0], (*p)[1], result.gain * peak_b * star.amplitude, 1,
                        fractional_error, threshold);
            }
        }
    }
    std::stable_sort(result.candidates.begin(), result.candidates.end(),
                     [](const auto& x, const auto& y) { return x.significance > y.significance; });
    context.report_progress(1.0);
    return result;
}

} // namespace starbench
