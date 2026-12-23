// SPDX-License-Identifier: GPL-3.0-or-later

// The curves of generalised_hyperbolic_stretch and their inverses, in double precision, shared by
// the process and by the curve that a user interface draws (starbench/stretch_curve.h).

#pragma once

#include <cmath>
#include <limits>

namespace starbench::detail {

/// The base function of a curve (see HyperbolicCurve).
enum class CurveBase { generalised_hyperbolic, midtone_transfer, arcsinh, power_law };

/// The generalised hyperbolic stretch of D. Payne and M. Cranfield, "Generalized Hyperbolic
/// Stretch" (2021 to 2023), as the documentation of its equations describes it: a base function
/// G with G(0) = 0, increasing and concave, mirrored at the symmetry point SP, continued by
/// straight lines below the shadow protection LP and above the highlight protection HP, and
/// normalised so that 0 and 1 stay in place. The documentation of version 3.0.4 (2023), section 5
/// "Transformation equations", gives the base functions of every type of curve (5.2.2), the way
/// the whole curve is built from them (5.2.3) and their inverses (5.2.4); the formulas below are
/// those, written in other but equal forms.
///
/// The generalised hyperbolic base function G(t), t >= 0, and its derivative g(t), with the
/// stretch factor D > 0 and the local intensity b:
///
///     b > 0:             G(t) = 1 - (1 + b D t)^(-1/b),
///                        g(t) = D (1 + b D t)^(-(1+b)/b)
///     b = 0:             G(t) = 1 - exp(-D t),
///                        g(t) = D exp(-D t)
///     b < 0, beta = -b:  G(t) = ((1 + beta D t)^((beta-1)/beta) - 1) / (beta - 1),
///                        g(t) = D (1 + beta D t)^(-1/beta)
///     beta = 1:          G(t) = ln(1 + D t)  (the limit of the line above)
///
/// The documentation writes the branch b < 0 divided by D; a constant factor cuts out in the
/// normalisation below. With L the logarithm of the base raised to the outer exponent,
///
///     b >= 0:  L = ln(1 + b D t) / b  (D t for b = 0),
///              G = -expm1(-L),                     g = D exp(-(1+b) L)
///     b < 0:   L = ln(1 + beta D t) / beta,
///              G = expm1((beta-1) L) / (beta-1),   g = D exp(-L)
///
/// which is how they are computed: ln(1 + a u) / a and expm1(a u) / a lose no digits as a goes to
/// 0 (log1p and expm1 are accurate for small arguments, and for a u below 1e-150 the limit u is
/// taken, which is exact to 1e-150 relative), so the cases join continuously at b = 0 (both give
/// 1 - exp(-D t)) and at b = -1 (both give ln(1 + D t)) without a special case.
///
/// The other base functions of the documentation, which have no local intensity:
///
///     midtone transfer:  G(t) = (m - 1) t / ((2m - 1) t - m)  with m = 1 / (2 (D + 1)),
///                        which is (2D + 1) t / (1 + 2D t),  g(t) = (2D + 1) / (1 + 2D t)^2;
///                        with SP = LP = 0 and HP = 1 the curve is the midtone transfer function
///                        that takes m to 1/2;
///     arcsinh:           G(t) = asinh(D t),                g(t) = D / sqrt(1 + (D t)^2);
///     power law:         G(t) = 1 - (1 - t)^(1 + D),       g(t) = (1 + D) (1 - t)^D,
///                        for 0 <= t <= 1 (t never leaves that range: LP, SP and HP lie within
///                        0..1), computed as -expm1((1 + D) log1p(-t)).
///
/// The slope at 0 is D for the generalised hyperbolic and the arcsinh functions, 2D + 1 for the
/// midtone transfer and 1 + D for the power law, as published.
///
/// The curve before normalising:
///
///     T(x) = G(x - SP)                                for SP <= x <= HP,
///     T(x) = -G(SP - x)                               for LP <= x <  SP,
///     T(x) = T(HP) + g(HP - SP) (x - HP)              for x > HP,
///     T(x) = T(LP) + g(SP - LP) (x - LP)              for x < LP,
///
/// so that its slope is greatest at SP and falls off to both sides; the stretch is
///
///     f(x) = (T(x) - T(0)) / (T(1) - T(0)),           f(0) = 0, f(1) = 1.
///
/// D = 0 is the identity, and so is D below 1e-12: f then differs from x on 0..1 by about (1 + |b|)
/// D at most, far below the precision of a float, while T(1) - T(0) would come close to the
/// denormal numbers. The inverse follows the same pieces backwards: with T' = T(0) + y (T(1) -
/// T(0)), the piece is found by comparing T' with T(LP), T(SP) = 0 and T(HP), and G is inverted in
/// closed form,
///
///     generalised hyperbolic, b >= 0:  L = -log1p(-G),  D t = expm1(b L) / b  (L for b = 0),
///                             b < 0:   L = log1p((beta-1) G)/(beta-1), D t = expm1(beta L) / beta,
///     midtone transfer:  t = G / ((2D + 1) - 2D G)  (beyond the bound (2D + 1) / (2D) of G: none),
///     arcsinh:           t = sinh(G) / D,
///     power law:         t = -expm1(log1p(-G) / (1 + D)).
class HyperbolicCurve {
  public:
    /// The stretch factor is given as s = ln(D + 1) >= 0. Requires 0 <= LP <= SP <= HP <= 1. The
    /// local intensity is used by the generalised hyperbolic base function only.
    HyperbolicCurve(double stretch, double local_intensity, double symmetry_point,
                    double shadow_protection, double highlight_protection,
                    CurveBase base_function = CurveBase::generalised_hyperbolic)
        : d_(std::expm1(stretch)), b_(local_intensity), sp_(symmetry_point), lp_(shadow_protection),
          hp_(highlight_protection), base_(base_function), identity_(!(d_ >= smallest_stretch)) {
        if (identity_) {
            return;
        }
        g_low_ = slope(sp_ - lp_);
        g_high_ = slope(hp_ - sp_);
        t_low_ = -base(sp_ - lp_);
        t_high_ = base(hp_ - sp_);
        t_zero_ = raw(0.0);
        t_range_ = raw(1.0) - t_zero_;
    }

    [[nodiscard]] bool identity() const noexcept { return identity_; }

    /// f(x) for any finite x (beyond 0..1 the straight pieces continue).
    [[nodiscard]] double operator()(double x) const {
        if (identity_) {
            return x;
        }
        return (raw(x) - t_zero_) / t_range_;
    }

    /// The inverse of f: the x with f(x) = y, for any finite y. Where f is level in double
    /// precision (G has reached its bound, so that its slope is 0), the end of the level part
    /// nearest SP is taken. NaN stays NaN there too.
    [[nodiscard]] double inverse(double y) const {
        if (identity_ || std::isnan(y)) {
            return y;
        }
        const double t = t_zero_ + y * t_range_;
        if (t >= t_high_) {
            return g_high_ > 0.0 ? hp_ + (t - t_high_) / g_high_ : hp_;
        }
        if (t >= 0.0) {
            return sp_ + clamp_nan(inverse_base(t), 0.0, hp_ - sp_);
        }
        if (t >= t_low_) {
            return sp_ - clamp_nan(inverse_base(-t), 0.0, sp_ - lp_);
        }
        return g_low_ > 0.0 ? lp_ + (t - t_low_) / g_low_ : lp_;
    }

    /// G(t) for t >= 0 (for the power law, 0 <= t <= 1).
    [[nodiscard]] double base(double t) const {
        switch (base_) {
        case CurveBase::generalised_hyperbolic:
            break;
        case CurveBase::midtone_transfer:
            return (2.0 * d_ + 1.0) * t / (1.0 + 2.0 * d_ * t);
        case CurveBase::arcsinh:
            return std::asinh(d_ * t);
        case CurveBase::power_law:
            return -std::expm1((1.0 + d_) * std::log1p(-t));
        }
        if (b_ >= 0.0) {
            return -std::expm1(-log1p_ratio(b_, d_ * t));
        }
        const double beta = -b_;
        return expm1_ratio(beta - 1.0, log1p_ratio(beta, d_ * t));
    }

    /// g(t) = G'(t) for t >= 0 (for the power law, 0 <= t <= 1).
    [[nodiscard]] double slope(double t) const {
        switch (base_) {
        case CurveBase::generalised_hyperbolic:
            break;
        case CurveBase::midtone_transfer: {
            const double denominator = 1.0 + 2.0 * d_ * t;
            return (2.0 * d_ + 1.0) / (denominator * denominator);
        }
        case CurveBase::arcsinh:
            return d_ / std::hypot(1.0, d_ * t);
        case CurveBase::power_law:
            // 0 at t = 1, where log1p gives -infinity.
            return (1.0 + d_) * std::exp(d_ * std::log1p(-t));
        }
        if (b_ >= 0.0) {
            return d_ * std::exp(-(1.0 + b_) * log1p_ratio(b_, d_ * t));
        }
        return d_ * std::exp(-log1p_ratio(-b_, d_ * t));
    }

    /// The t >= 0 with G(t) = value; infinite or NaN where value is at or beyond the bound of G.
    [[nodiscard]] double inverse_base(double value) const {
        switch (base_) {
        case CurveBase::generalised_hyperbolic:
            break;
        case CurveBase::midtone_transfer: {
            const double denominator = (2.0 * d_ + 1.0) - 2.0 * d_ * value;
            return denominator > 0.0 ? value / denominator
                                     : std::numeric_limits<double>::infinity();
        }
        case CurveBase::arcsinh:
            return std::sinh(value) / d_;
        case CurveBase::power_law:
            return -std::expm1(std::log1p(-value) / (1.0 + d_));
        }
        if (b_ >= 0.0) {
            return expm1_ratio(b_, -std::log1p(-value)) / d_;
        }
        const double beta = -b_;
        return expm1_ratio(beta, log1p_ratio(beta - 1.0, value)) / d_;
    }

  private:
    /// The least D that is not taken as the identity.
    static constexpr double smallest_stretch = 1e-12;

    /// Below this, a u is taken as 0 in the ratios: the limit u is then exact to about 1e-150
    /// relative, and a u cannot be a denormal number that has lost digits.
    static constexpr double negligible = 1e-150;

    /// ln(1 + a u) / a, which tends to u as a goes to 0.
    [[nodiscard]] static double log1p_ratio(double a, double u) {
        const double product = a * u;
        if (std::abs(product) < negligible) {
            return u;
        }
        return std::log1p(product) / a;
    }

    /// (exp(a u) - 1) / a, which tends to u as a goes to 0.
    [[nodiscard]] static double expm1_ratio(double a, double u) {
        const double product = a * u;
        if (std::abs(product) < negligible) {
            return u;
        }
        return std::expm1(product) / a;
    }

    /// value within low..high; NaN (an inverse beyond the bound of G) gives high.
    [[nodiscard]] static double clamp_nan(double value, double low, double high) {
        if (!(value <= high)) {
            return high;
        }
        return value < low ? low : value;
    }

    /// T(x).
    [[nodiscard]] double raw(double x) const {
        if (x > hp_) {
            // A slope of 0 (G at its bound) stays level also for an infinite x.
            return g_high_ > 0.0 ? t_high_ + g_high_ * (x - hp_) : t_high_;
        }
        if (x >= sp_) {
            return base(x - sp_);
        }
        if (x >= lp_) {
            return -base(sp_ - x);
        }
        if (!(x < lp_)) {
            return x; // NaN
        }
        return g_low_ > 0.0 ? t_low_ + g_low_ * (x - lp_) : t_low_;
    }

    double d_;
    double b_;
    double sp_;
    double lp_;
    double hp_;
    CurveBase base_;
    bool identity_;
    double g_low_ = 0.0;
    double g_high_ = 0.0;
    double t_low_ = 0.0;
    double t_high_ = 0.0;
    double t_zero_ = 0.0;
    double t_range_ = 1.0;
};

} // namespace starbench::detail
