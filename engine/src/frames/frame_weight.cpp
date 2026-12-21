// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/frame_weight.h>

#include "frames/acquisition.h"
#include "processes/pixel_math_language.h"
#include <starbench/process.h>

#include <algorithm>
#include <cmath>

namespace starbench {
namespace {
std::string weight_keyword(std::size_t index) {
    return std::string("SBWGT") + (index < 10 ? "0" : "") + std::to_string(index);
}
} // namespace

bool is_weight_keyword(std::string_view name) {
    return name == "SSWEIGHT" ||
           (name.size() == 7 && name.starts_with("SBWGT") &&
            name.substr(5).find_first_not_of("0123456789") == std::string_view::npos);
}

void set_image_weights(ImageMetadata& metadata, std::span<const double> weights) {
    if (weights.empty() || weights.size() > 100 ||
        !std::ranges::all_of(weights, [](double w) { return std::isfinite(w) && w >= 0; })) {
        throw ParameterError("weights", "expected one finite, non-negative weight per channel");
    }
    std::erase_if(metadata.keywords, [](const auto& k) { return is_weight_keyword(k.name); });
    double mean = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        metadata.keywords.push_back({weight_keyword(i), weights[i], "relative channel weight"});
        mean += (weights[i] - mean) / static_cast<double>(i + 1);
    }
    metadata.keywords.push_back({"SSWEIGHT", mean, "mean relative weight"});
}

std::vector<double> image_weights(const ImageMetadata& metadata, std::size_t channels,
                                  bool scalar) {
    if (channels == 0 || channels > 100) {
        return {};
    }
    if (scalar && std::ranges::none_of(metadata.keywords, [](const auto& k) {
            return k.name != "SSWEIGHT" && is_weight_keyword(k.name);
        })) {
        if (auto w = detail::numeric_keyword(metadata, "SSWEIGHT");
            w && std::isfinite(*w) && *w >= 0) {
            return std::vector<double>(channels, *w);
        }
    }
    std::vector<double> result;
    for (std::size_t c = 0; c < channels; ++c) {
        const auto w = detail::numeric_keyword(metadata, weight_keyword(c));
        if (!w || !std::isfinite(*w) || *w < 0) {
            return {};
        }
        result.push_back(*w);
    }
    return result;
}

namespace math = detail::pixel_math;

struct WeightFormula::Parsed {
    math::Expression expression;
    bool stars = false;
    bool psf = false;
};

WeightFormula::WeightFormula(std::string_view text) {
    constexpr std::string_view names[]{"stars",  "fwhm",       "eccentricity", "background",
                                       "noise",  "psf_signal", "snr",          "exposure",
                                       "median", "psf_snr"};
    auto result = math::Expression::parse(text, names);
    if (const auto* error = std::get_if<math::ExpressionError>(&result)) {
        throw ParameterError("weight_formula",
                             math::position_text(text, error->offset) + ": " + error->message);
    }
    auto parsed = std::make_shared<Parsed>();
    parsed->expression = std::get<math::Expression>(std::move(result));
    for (const auto& node : parsed->expression.nodes()) {
        if (node.scalar) {
            const auto name = names[*node.scalar];
            const bool psf = name == "psf_signal" || name == "snr" || name == "psf_snr";
            parsed->stars |= !psf && name != "exposure";
            parsed->psf |= psf;
        }
    }
    parsed_ = std::move(parsed);
}

bool WeightFormula::needs_stars() const { return parsed_->stars; }
bool WeightFormula::needs_psf() const { return parsed_->psf; }

double WeightFormula::evaluate(const FrameMeasures& frame) const {
    const double values[]{frame.stars,      frame.fwhm,       frame.eccentricity, frame.background,
                          frame.noise,      frame.psf_signal, frame.snr,          frame.exposure,
                          frame.background, frame.snr};
    return parsed_->expression.evaluate({}, 0, {}, {}, values);
}

} // namespace starbench
