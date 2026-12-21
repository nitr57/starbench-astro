// SPDX-License-Identifier: GPL-3.0-or-later

// The mapping of a sample that a parameter set of generalised_hyperbolic_stretch chooses: one of
// the curves of hyperbolic_curve.h, or the linear curve, forwards or inverse. Shared by the
// process and by the curve that a user interface draws (starbench/stretch_curve.h).

#pragma once

#include "processes/hyperbolic_curve.h"

#include <starbench/process.h>

#include <optional>
#include <string>
#include <string_view>

namespace starbench::detail {

/// The identifiers of the options of the parameter "curve".
namespace hyperbolic_curve_options {
inline constexpr std::string_view generalised_hyperbolic = "generalised_hyperbolic";
inline constexpr std::string_view midtone_transfer = "midtone_transfer";
inline constexpr std::string_view arcsinh = "arcsinh";
inline constexpr std::string_view power_law = "power_law";
inline constexpr std::string_view linear = "linear";
} // namespace hyperbolic_curve_options

/// The linear curve, a black point stretch BP:
///
///     f(x) = max(0, (x - BP) / (1 - BP)),      0 <= BP < 1,
///
/// as section 5.1 of the documentation named in hyperbolic_curve.h describes it with the white
/// point at 1; samples at or below the black point become 0, 1 stays 1, and above 1 the line
/// continues. Its inverse is BP + y (1 - BP) for every y: it gives the samples back above the
/// black point, not those that were clipped. NaN stays NaN; infinity stays infinity and minus
/// infinity becomes 0 (forwards) or stays (inverse).
class BlackPointLine {
  public:
    explicit BlackPointLine(double black_point) : black_(black_point), width_(1.0 - black_point) {}

    [[nodiscard]] double operator()(double x) const {
        const double y = (x - black_) / width_;
        // NaN fails the comparison and stays.
        return y < 0.0 ? 0.0 : y;
    }

    [[nodiscard]] double inverse(double y) const { return black_ + y * width_; }

  private:
    double black_;
    double width_;
};

/// The curve of the parameters, or its inverse.
class HyperbolicMapping {
  public:
    /// The curve of all channels. Requires a valid set of generalised_hyperbolic_stretch
    /// (Process::check).
    explicit HyperbolicMapping(const ParameterSet& parameters)
        : HyperbolicMapping(parameters, "") {}

    /// The curve of a target: the parameters whose identifiers end in the suffix ("" for all
    /// channels, "_red", "_green" or "_blue" for a single channel's own stretch), forwards or
    /// inverse as the step's parameter inverse says.
    HyperbolicMapping(const ParameterSet& parameters, std::string_view suffix)
        : inverse_(parameters.boolean("inverse")) {
        namespace options = hyperbolic_curve_options;
        const std::string end(suffix);
        const std::string& type = parameters.choice("curve" + end);
        if (type == options::linear) {
            line_.emplace(parameters.real("black_point" + end));
            return;
        }
        CurveBase base = CurveBase::generalised_hyperbolic;
        if (type == options::midtone_transfer) {
            base = CurveBase::midtone_transfer;
        } else if (type == options::arcsinh) {
            base = CurveBase::arcsinh;
        } else if (type == options::power_law) {
            base = CurveBase::power_law;
        }
        curve_.emplace(
            parameters.real("stretch_factor" + end), parameters.real("local_intensity" + end),
            parameters.real("symmetry_point" + end), parameters.real("shadow_protection" + end),
            parameters.real("highlight_protection" + end), base);
    }

    /// Whether every sample stays as it is: a curve with a stretch factor of 0 (the linear curve
    /// clips negative samples, so it is never the identity).
    [[nodiscard]] bool identity() const noexcept { return curve_ && curve_->identity(); }

    [[nodiscard]] double operator()(double x) const {
        if (line_) {
            return inverse_ ? line_->inverse(x) : (*line_)(x);
        }
        return inverse_ ? curve_->inverse(x) : (*curve_)(x);
    }

  private:
    std::optional<HyperbolicCurve> curve_;
    std::optional<BlackPointLine> line_;
    bool inverse_;
};

} // namespace starbench::detail
