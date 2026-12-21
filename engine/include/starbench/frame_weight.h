// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <limits>
#include <memory>
#include <span>
#include <starbench/image.h>
#include <string_view>
#include <vector>

namespace starbench {

/// Channel weights for a copy of a light. SSWEIGHT alone applies to every channel.
void set_image_weights(ImageMetadata& metadata, std::span<const double> weights);
[[nodiscard]] std::vector<double> image_weights(const ImageMetadata& metadata, std::size_t channels,
                                                bool scalar = true);
[[nodiscard]] bool is_weight_keyword(std::string_view name);

struct FrameMeasures {
    static constexpr double missing = std::numeric_limits<double>::quiet_NaN();
    double stars = missing;
    double fwhm = missing;
    double eccentricity = missing;
    double background = missing;
    double noise = missing;
    double psf_signal = missing;
    double snr = missing;
    double exposure = missing;
};

/// The scalar subset of Pixel Math, with frame measures instead of image samples.
/// Construction checks syntax. A missing measure evaluates to NaN, allowing finite() guards.
class WeightFormula {
  public:
    explicit WeightFormula(std::string_view text);
    [[nodiscard]] double evaluate(const FrameMeasures& frame) const;
    [[nodiscard]] bool needs_stars() const;
    [[nodiscard]] bool needs_psf() const;

  private:
    struct Parsed;
    std::shared_ptr<const Parsed> parsed_;
};

} // namespace starbench
