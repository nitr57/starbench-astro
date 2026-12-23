// SPDX-License-Identifier: GPL-3.0-or-later

// The catalogue anchors of Match Fields (starbench/field_matching.h, catalogue_anchors): how
// bright each field's stars are against what their catalogue spectra give.
// docs/processes/field_match.md ("Catalogue stars") describes the method.
//
// The stars, their spectra and their photometry are those of the spectrophotometric colour
// calibration (fit_colour_to_catalogue), asked with the camera not known (ideal red, green and
// blue bands), stars with a spectrum only (a black body from a colour index has no scale of its
// own) and the fewest stars its fit allows: its report holds per star the light measured in
// each channel and the light the spectrum gives through each band. The anchor of a channel is
// the median over the usable stars of the logarithm of their ratio, its error 1.2533 times the
// robust standard deviation over the root of their number (the efficiency of the median). A
// field of one channel is measured as three equal channels; its expected light is the sum of
// the three bands. Its own camera's curve differs from that sum, but alike in every field of
// one mosaic, so the differences between fields, the only part that counts, stay. Only the
// colours of the stars weigh in, as a colour term; their mix differs little between
// neighbouring fields.
//
// Sources: the tie of every tile of a mosaic to one flux scale through Gaia's spectra is the use
// of SpectrophotometricFluxCalibration for mosaics that J. Conejero describes for PixInsight
// (Pleiades Astrophoto), forum thread "The New MultiscaleGradientCorrection Tool", post of
// 2024-12-03, https://pixinsight.com/forum/index.php?threads/
// the-new-multiscalegradientcorrection-tool.24528/ (prose only; no code read).

#include "mosaic/least_squares.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/channels.h>
#include <starbench/field_matching.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>
#include <starbench/spectral_calibration.h>
#include <starbench/star_catalogue.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench {

namespace {

using detail::solve::median_of;

/// The narrowband filter a field was taken through, if its header names one.
std::optional<std::string> narrowband_of(const ImageMetadata& header) {
    const auto narrowband = [](ChannelFilter filter) {
        return filter == ChannelFilter::h_alpha || filter == ChannelFilter::o_iii ||
               filter == ChannelFilter::s_ii;
    };
    if (const auto filter = header_channel_filter(header); filter && narrowband(*filter)) {
        return std::string(channel_filter_info(*filter).label);
    }
    for (const std::string_view name : channel_filter_keywords) {
        for (const HeaderKeyword& keyword : header.keywords) {
            const auto* text = std::get_if<std::string>(&keyword.value);
            if (keyword.name != name || text == nullptr) {
                continue;
            }
            if (const auto filter = recognise_channel_filter(*text);
                filter && narrowband(*filter)) {
                return std::string(channel_filter_info(*filter).label);
            }
        }
    }
    return std::nullopt;
}

/// The settings of the calibration for the anchors.
ParameterSet calibration_settings() {
    const Process& process = *find_process(colour_calibration_identifier);
    ParameterSet settings = process.default_parameters();
    settings.set("camera", ParameterValue{std::string("not_known")});
    settings.set("colour_index_stars", ParameterValue{false});
    settings.set("solve_first", ParameterValue{false});
    settings.set("free_slope", ParameterValue{false});
    settings.set("fewest_stars", ParameterValue{std::int64_t{3}});
    return settings;
}

/// Three equal channels of a field of one.
Image three_channels(const Image& field) {
    Image result = Image::uninitialized(field.width(), field.height(), 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(field.plane(0).begin(), field.plane(0).end(), result.plane(c).begin());
    }
    result.metadata() = field.metadata();
    return result;
}

} // namespace

CatalogueAnchors catalogue_anchors(std::span<const FieldImage> fields,
                                   const StarCatalogue& catalogue,
                                   const ExecutionContext& context) {
    CatalogueAnchors result;
    const ParameterSet settings = calibration_settings();
    for (std::size_t k = 0; k < fields.size(); ++k) {
        const FieldImage& field = fields[k];
        const Image& image = *field.image;
        const ImageMetadata& header = field.header ? *field.header : image.metadata();
        if (const auto filter = narrowband_of(header)) {
            result.refusal = field.name + " was taken through a narrowband filter (" + *filter +
                             "), whose light the broadband spectra of the catalogue do not "
                             "give. Match narrowband fields with another Reference: a field or "
                             "the mean of all.";
            return result;
        }
        if (image.channels() != 1 && image.channels() != 3) {
            result.refusal = field.name + " has " + std::to_string(image.channels()) +
                             " channels; the catalogue ties fields of one channel or of three.";
            return result;
        }
        const double share = 1.0 / static_cast<double>(fields.size());
        ExecutionContext part =
            context.part(share * static_cast<double>(k), share * static_cast<double>(k + 1));
        // What the calibration says to its own log stays there.
        part.messages = nullptr;
        part.cautions = nullptr;
        part.findings = nullptr;
        CatalogueColourCalibration fit;
        if (image.channels() == 3) {
            Image own = image;
            own.metadata() = header;
            fit = fit_colour_to_catalogue(own, settings, catalogue, part);
        } else {
            Image own = three_channels(image);
            own.metadata() = header;
            fit = fit_colour_to_catalogue(own, settings, catalogue, part);
        }
        const SpectralColourReport& report = fit.report;
        if (report.expected.empty()) {
            result.refusal = field.name + ": " +
                             fit.refusal.value_or("the catalogue gave no stars with a spectrum.") +
                             " Choose another Reference, or give the catalogue (online, or "
                             "the stars of the field stored locally) and apply again.";
            return result;
        }
        FieldAnchor anchor;
        anchor.name = field.name;
        anchor.catalogue_stars = fit.spectrum_stars;
        std::vector<std::vector<double>> logs(image.channels());
        for (std::size_t i = 0; i < report.expected.size(); ++i) {
            const StarPhotometry& star = report.photometry.stars[i];
            if (report.expected_from[i] != ExpectedColour::spectrum || !star.usable() ||
                !report.left_out[i].empty()) {
                continue;
            }
            const std::array<double, 3>& expected = report.expected[i];
            if (image.channels() == 1) {
                const double sum = expected[0] + expected[1] + expected[2];
                if (star.flux[0] > 0.0 && sum > 0.0) {
                    logs[0].push_back(std::log(star.flux[0] / sum));
                }
                continue;
            }
            if (std::all_of(expected.begin(), expected.end(), [](double e) { return e > 0.0; }) &&
                star.flux[0] > 0.0 && star.flux[1] > 0.0 && star.flux[2] > 0.0) {
                for (std::size_t c = 0; c < 3; ++c) {
                    logs[c].push_back(std::log(star.flux[c] / expected[c]));
                }
            }
        }
        anchor.stars = logs[0].size();
        if (anchor.stars < anchor_star_minimum) {
            result.refusal =
                field.name + ": only " + std::to_string(anchor.stars) + " of the " +
                std::to_string(fit.spectrum_stars) +
                " catalogue stars with a spectrum in it could be measured, and the catalogue "
                "ties a field with " +
                std::to_string(anchor_star_minimum) +
                " or more. Choose another Reference: a field or the mean of all.";
            return result;
        }
        for (std::vector<double>& values : logs) {
            const double centre = median_of(values);
            std::vector<double> deviations;
            for (const double value : values) {
                deviations.push_back(std::abs(value - centre));
            }
            const double spread = 1.4826 * median_of(std::move(deviations));
            anchor.log_ratio.push_back(centre);
            anchor.error.push_back(1.2533 * spread / std::sqrt(static_cast<double>(values.size())));
        }
        result.fields.push_back(std::move(anchor));
    }
    context.report_progress(1.0);
    return result;
}

} // namespace starbench
