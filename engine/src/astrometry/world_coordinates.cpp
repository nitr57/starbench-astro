// SPDX-License-Identifier: GPL-3.0-or-later

// The astrometric model of starbench/world_coordinates.h: the gnomonic projection of Calabretta &
// Greisen (2002, A&A 395, 1077), section 5.1.3, with the native longitude of the celestial pole
// at its default of 180 degrees, so that the spherical rotation of their section 2.3 reduces to
// the standard coordinates of the tangent plane: for intermediate world coordinates (xi, eta) in
// radians around the reference (alpha0, delta0),
//
//     alpha = alpha0 + atan2(xi, cos delta0 - eta sin delta0),
//     delta = atan2(sin delta0 + eta cos delta0, hypot(xi, cos delta0 - eta sin delta0)),
//
// and the other way, with cos c = sin delta sin delta0 + cos delta cos delta0 cos(alpha - alpha0)
// the cosine of the distance from the reference,
//
//     xi  = cos delta sin(alpha - alpha0) / cos c,
//     eta = (sin delta cos delta0 - cos delta sin delta0 cos(alpha - alpha0)) / cos c.
//
// The SIP polynomials (Shupe et al. 2005) act on the pixel offsets before the linear
// transformation. Their inverse is computed by Newton's method on the forward polynomials, from
// AP and BP when the solution has them, so that sky_to_pixel inverts pixel_to_sky to rounding
// instead of to the accuracy of a fitted inverse.

#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace starbench {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

/// The largest SIP order the convention allows.
constexpr int largest_sip_order = 9;

/// Newton steps for the inverse of the distortion; it converges in a few near the image.
constexpr int newton_steps = 50;

double normalised_ra(double ra) {
    double result = std::fmod(ra, 360.0);
    if (result < 0.0) {
        result += 360.0;
    }
    // fmod of a tiny negative value plus 360 can round to 360.
    return result >= 360.0 ? 0.0 : result;
}

double normalised_angle(double angle) { return normalised_ra(angle); }

struct Vector {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

Vector unit_vector(const SkyPosition& position) {
    const double ra = position.ra * degree;
    const double dec = position.dec * degree;
    return {std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec)};
}

double determinant(const std::array<double, 4>& m) { return m[0] * m[3] - m[1] * m[2]; }

} // namespace

double angular_distance(const SkyPosition& a, const SkyPosition& b) noexcept {
    const Vector u = unit_vector(a);
    const Vector v = unit_vector(b);
    const double cx = u.y * v.z - u.z * v.y;
    const double cy = u.z * v.x - u.x * v.z;
    const double cz = u.x * v.y - u.y * v.x;
    const double dot = u.x * v.x + u.y * v.y + u.z * v.z;
    return std::atan2(std::sqrt(cx * cx + cy * cy + cz * cz), dot) / degree;
}

SkyPosition offset_position(const SkyPosition& from, double position_angle,
                            double distance) noexcept {
    const double dec = from.dec * degree;
    const double angle = position_angle * degree;
    const double d = distance * degree;
    const double sin_dec =
        std::sin(dec) * std::cos(d) + std::cos(dec) * std::sin(d) * std::cos(angle);
    const double new_dec = std::asin(std::clamp(sin_dec, -1.0, 1.0));
    const double delta_ra = std::atan2(std::sin(angle) * std::sin(d) * std::cos(dec),
                                       std::cos(d) - std::sin(dec) * sin_dec);
    return {normalised_ra(from.ra + delta_ra / degree), new_dec / degree};
}

double position_angle(const SkyPosition& from, const SkyPosition& to) noexcept {
    const double d1 = from.dec * degree;
    const double d2 = to.dec * degree;
    const double delta_ra = (to.ra - from.ra) * degree;
    const double angle =
        std::atan2(std::sin(delta_ra) * std::cos(d2),
                   std::cos(d1) * std::sin(d2) - std::sin(d1) * std::cos(d2) * std::cos(delta_ra));
    return normalised_angle(angle / degree);
}

// --- SIP polynomials ------------------------------------------------------------------------

SipPolynomial::SipPolynomial(int order) : order_(order) {
    if (order < 0 || order > largest_sip_order) {
        throw std::invalid_argument("a SIP polynomial has an order from 0 to 9");
    }
    coefficients_.assign(static_cast<std::size_t>((order + 1) * (order + 1)), 0.0);
}

bool SipPolynomial::empty() const noexcept {
    return std::all_of(coefficients_.begin(), coefficients_.end(),
                       [](double c) { return c == 0.0; });
}

double SipPolynomial::coefficient(int p, int q) const noexcept {
    if (p < 0 || q < 0 || p + q > order_ || coefficients_.empty()) {
        return 0.0;
    }
    return coefficients_[static_cast<std::size_t>(p * (order_ + 1) + q)];
}

void SipPolynomial::set_coefficient(int p, int q, double value) {
    if (p < 0 || q < 0 || p + q > order_ || coefficients_.empty()) {
        throw std::invalid_argument("the SIP term is beyond the order of the polynomial");
    }
    coefficients_[static_cast<std::size_t>(p * (order_ + 1) + q)] = value;
}

double SipPolynomial::operator()(double u, double v) const noexcept {
    if (coefficients_.empty()) {
        return 0.0;
    }
    // Horner's scheme in u, with each coefficient of u^p a polynomial in v.
    double result = 0.0;
    for (int p = order_; p >= 0; --p) {
        double in_v = 0.0;
        for (int q = order_ - p; q >= 0; --q) {
            in_v = in_v * v + coefficient(p, q);
        }
        result = result * u + in_v;
    }
    return result;
}

std::array<double, 2> SipPolynomial::gradient(double u, double v) const noexcept {
    double du = 0.0;
    double dv = 0.0;
    for (int p = 0; p <= order_; ++p) {
        for (int q = 0; p + q <= order_; ++q) {
            const double c = coefficient(p, q);
            if (c == 0.0) {
                continue;
            }
            if (p > 0) {
                du += c * p * std::pow(u, p - 1) * std::pow(v, q);
            }
            if (q > 0) {
                dv += c * q * std::pow(u, p) * std::pow(v, q - 1);
            }
        }
    }
    return {du, dv};
}

bool operator==(const SipPolynomial& a, const SipPolynomial& b) noexcept {
    const int order = std::max(a.order(), b.order());
    for (int p = 0; p <= order; ++p) {
        for (int q = 0; p + q <= order; ++q) {
            if (a.coefficient(p, q) != b.coefficient(p, q)) {
                return false;
            }
        }
    }
    return true;
}

// --- The model ------------------------------------------------------------------------------

bool WorldCoordinates::valid() const noexcept {
    const auto finite = [](double value) { return std::isfinite(value); };
    if (!finite(reference.ra) || !finite(reference.dec) || std::abs(reference.dec) > 90.0 ||
        !finite(reference_pixel.x) || !finite(reference_pixel.y) ||
        !std::all_of(matrix.begin(), matrix.end(), finite)) {
        return false;
    }
    const double det = determinant(matrix);
    return std::isfinite(det) && det != 0.0;
}

SkyPosition WorldCoordinates::pixel_to_sky(const PixelPosition& pixel) const {
    double u = pixel.x - reference_pixel.x;
    double v = pixel.y - reference_pixel.y;
    if (!distortion.empty()) {
        const double du = distortion.a(u, v);
        const double dv = distortion.b(u, v);
        u += du;
        v += dv;
    }
    const double xi = (matrix[0] * u + matrix[1] * v) * degree;
    const double eta = (matrix[2] * u + matrix[3] * v) * degree;
    const double dec0 = reference.dec * degree;
    const double denominator = std::cos(dec0) - eta * std::sin(dec0);
    const double ra = reference.ra + std::atan2(xi, denominator) / degree;
    const double dec =
        std::atan2(std::sin(dec0) + eta * std::cos(dec0), std::hypot(xi, denominator)) / degree;
    return {normalised_ra(ra), dec};
}

std::optional<PixelPosition> WorldCoordinates::sky_to_pixel(const SkyPosition& position) const {
    const double dec0 = reference.dec * degree;
    const double dec = position.dec * degree;
    const double delta_ra = (position.ra - reference.ra) * degree;
    const double cos_c =
        std::sin(dec) * std::sin(dec0) + std::cos(dec) * std::cos(dec0) * std::cos(delta_ra);
    if (!(cos_c > 0.0)) {
        return std::nullopt;
    }
    const double xi = std::cos(dec) * std::sin(delta_ra) / cos_c / degree;
    const double eta =
        (std::sin(dec) * std::cos(dec0) - std::cos(dec) * std::sin(dec0) * std::cos(delta_ra)) /
        cos_c / degree;
    const double det = determinant(matrix);
    const double target_u = (matrix[3] * xi - matrix[1] * eta) / det;
    const double target_v = (matrix[0] * eta - matrix[2] * xi) / det;
    if (!std::isfinite(target_u) || !std::isfinite(target_v)) {
        return std::nullopt;
    }
    if (distortion.empty()) {
        return PixelPosition{reference_pixel.x + target_u, reference_pixel.y + target_v};
    }

    // Solve u + A(u, v) = target_u, v + B(u, v) = target_v.
    double u = target_u + distortion.ap(target_u, target_v);
    double v = target_v + distortion.bp(target_u, target_v);
    const double scale = 1.0 + std::abs(target_u) + std::abs(target_v);
    for (int step = 0; step < newton_steps; ++step) {
        const double fu = u + distortion.a(u, v) - target_u;
        const double fv = v + distortion.b(u, v) - target_v;
        const auto [au, av] = distortion.a.gradient(u, v);
        const auto [bu, bv] = distortion.b.gradient(u, v);
        const double j11 = 1.0 + au;
        const double j12 = av;
        const double j21 = bu;
        const double j22 = 1.0 + bv;
        const double jacobian = j11 * j22 - j12 * j21;
        if (!std::isfinite(jacobian) || jacobian == 0.0) {
            return std::nullopt;
        }
        const double step_u = (j22 * fu - j12 * fv) / jacobian;
        const double step_v = (j11 * fv - j21 * fu) / jacobian;
        u -= step_u;
        v -= step_v;
        if (!std::isfinite(u) || !std::isfinite(v)) {
            return std::nullopt;
        }
        if (std::abs(step_u) + std::abs(step_v) <= 1e-14 * scale) {
            break;
        }
    }
    // Accept only a solution: the remaining error must be at the level of rounding.
    const double error_u = u + distortion.a(u, v) - target_u;
    const double error_v = v + distortion.b(u, v) - target_v;
    if (!(std::abs(error_u) + std::abs(error_v) <= 1e-9 * scale)) {
        return std::nullopt;
    }
    return PixelPosition{reference_pixel.x + u, reference_pixel.y + v};
}

double WorldCoordinates::pixel_scale() const noexcept {
    return std::sqrt(std::abs(determinant(matrix))) * 3600.0;
}

double WorldCoordinates::rotation() const noexcept {
    // The upward pixel direction (0, -1) in intermediate world coordinates: east, north.
    const double east = -matrix[1];
    const double north = -matrix[3];
    return normalised_angle(std::atan2(east, north) / degree);
}

bool WorldCoordinates::mirrored() const noexcept {
    // Shown with y downwards, an unmirrored image with north up has east to the left: both
    // intermediate coordinates fall as x and y grow, so the determinant is positive.
    return determinant(matrix) < 0.0;
}

SkyPosition WorldCoordinates::field_centre(std::size_t width, std::size_t height) const {
    return pixel_to_sky({static_cast<double>(width) / 2.0, static_cast<double>(height) / 2.0});
}

double WorldCoordinates::field_radius(std::size_t width, std::size_t height) const {
    const SkyPosition centre = field_centre(width, height);
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    double radius = 0.0;
    for (const PixelPosition corner : {PixelPosition{0.0, 0.0}, PixelPosition{w, 0.0},
                                       PixelPosition{0.0, h}, PixelPosition{w, h}}) {
        radius = std::max(radius, angular_distance(centre, pixel_to_sky(corner)));
    }
    return radius;
}

namespace {

/// The polynomial with v replaced by -v, times the sign.
SipPolynomial with_v_negated(const SipPolynomial& polynomial, double sign) {
    if (polynomial.empty()) {
        return polynomial;
    }
    SipPolynomial result(polynomial.order());
    for (int p = 0; p <= polynomial.order(); ++p) {
        for (int q = 0; p + q <= polynomial.order(); ++q) {
            const double odd = q % 2 == 1 ? -1.0 : 1.0;
            result.set_coefficient(p, q, 0.0 + sign * odd * polynomial.coefficient(p, q));
        }
    }
    return result;
}

/// x to the power k by repeated multiplication, so that 0 to the power 0 is 1 and the powers of
/// 0, 1 and -1 are exact.
double power(double x, int k) {
    double result = 1.0;
    for (int i = 0; i < k; ++i) {
        result *= x;
    }
    return result;
}

/// The binomial coefficient p over i, exact for the orders of SIP.
double binomial(int p, int i) {
    double result = 1.0;
    for (int k = 1; k <= i; ++k) {
        result = result * static_cast<double>(p - i + k) / static_cast<double>(k);
    }
    return result;
}

/// P(n0 u + n1 v, n2 u + n3 v) as a polynomial in u and v of the given order (at least that of
/// P): each term c u^p v^q expands by the binomial theorem into terms of the same degree.
SipPolynomial substituted(const SipPolynomial& polynomial, const std::array<double, 4>& n,
                          int order) {
    SipPolynomial result(order);
    for (int p = 0; p <= polynomial.order(); ++p) {
        for (int q = 0; p + q <= polynomial.order(); ++q) {
            const double c = polynomial.coefficient(p, q);
            if (c == 0.0) {
                continue;
            }
            for (int i = 0; i <= p; ++i) {
                const double first = binomial(p, i) * power(n[0], i) * power(n[1], p - i);
                for (int j = 0; j <= q && first != 0.0; ++j) {
                    const double second = binomial(q, j) * power(n[2], j) * power(n[3], q - j);
                    const int x = i + j;
                    const int y = p + q - i - j;
                    result.set_coefficient(x, y, result.coefficient(x, y) + c * first * second);
                }
            }
        }
    }
    return result;
}

/// The pair (P, Q) of polynomials of the offsets after the map with matrix l, whose inverse is
/// n: l (P, Q)(n u). Empty polynomials stay empty.
std::array<SipPolynomial, 2> moved_pair(const SipPolynomial& p, const SipPolynomial& q,
                                        const std::array<double, 4>& l,
                                        const std::array<double, 4>& n) {
    if (p.empty() && q.empty()) {
        return {p, q};
    }
    const int order = std::max(p.order(), q.order());
    const SipPolynomial sp = substituted(p, n, order);
    const SipPolynomial sq = substituted(q, n, order);
    std::array<SipPolynomial, 2> result{SipPolynomial(order), SipPolynomial(order)};
    for (int i = 0; i <= order; ++i) {
        for (int j = 0; i + j <= order; ++j) {
            const double a = sp.coefficient(i, j);
            const double b = sq.coefficient(i, j);
            // 0.0 + x, so that a zero is +0.
            result[0].set_coefficient(i, j, 0.0 + (l[0] * a + l[1] * b));
            result[1].set_coefficient(i, j, 0.0 + (l[2] * a + l[3] * b));
        }
    }
    return result;
}

} // namespace

WorldCoordinates with_pixels_moved(const WorldCoordinates& solution,
                                   const std::array<double, 4>& matrix,
                                   const PixelPosition& offset) {
    const std::array<double, 4>& l = matrix;
    const double determinant = l[0] * l[3] - l[1] * l[2];
    if (!std::isfinite(determinant) || determinant == 0.0 || !std::isfinite(offset.x) ||
        !std::isfinite(offset.y)) {
        throw std::invalid_argument("the map of the pixels cannot be inverted");
    }
    const std::array<double, 4> n{l[3] / determinant, -l[1] / determinant, -l[2] / determinant,
                                  l[0] / determinant};
    // What lies at the offset u' from the new reference pixel lay at the offset u = n u' from the
    // old one, so the sky there is CD (n u' + A(n u')) = (CD n) (u' + l A(n u')).
    WorldCoordinates result = solution;
    const PixelPosition r = solution.reference_pixel;
    result.reference_pixel = {l[0] * r.x + l[1] * r.y + offset.x,
                              l[2] * r.x + l[3] * r.y + offset.y};
    const std::array<double, 4>& cd = solution.matrix;
    result.matrix = {0.0 + (cd[0] * n[0] + cd[1] * n[2]), 0.0 + (cd[0] * n[1] + cd[1] * n[3]),
                     0.0 + (cd[2] * n[0] + cd[3] * n[2]), 0.0 + (cd[2] * n[1] + cd[3] * n[3])};
    auto [a, b] = moved_pair(solution.distortion.a, solution.distortion.b, l, n);
    result.distortion.a = std::move(a);
    result.distortion.b = std::move(b);
    // The way back, U -> U + AP(U), turns alike: u' = U' + l AP(n U').
    auto [ap, bp] = moved_pair(solution.distortion.ap, solution.distortion.bp, l, n);
    result.distortion.ap = std::move(ap);
    result.distortion.bp = std::move(bp);
    return result;
}

WorldCoordinates with_rows_reversed(const WorldCoordinates& solution, std::size_t height) {
    // With y' = height - y the offset v' is -v. The first intermediate coordinate keeps
    // u + A(u, -v'); the second, v + B(u, v) = -(v' - B(u, -v')), goes through the negated
    // second column of the matrix, so B'(u, v') = -B(u, -v'). AP and BP follow alike.
    WorldCoordinates result = solution;
    result.reference_pixel.y = static_cast<double>(height) - solution.reference_pixel.y;
    // 0 - x rather than -x, so that a zero stays +0 (and is written as 0).
    result.matrix[1] = 0.0 - solution.matrix[1];
    result.matrix[3] = 0.0 - solution.matrix[3];
    result.distortion.a = with_v_negated(solution.distortion.a, 1.0);
    result.distortion.b = with_v_negated(solution.distortion.b, -1.0);
    result.distortion.ap = with_v_negated(solution.distortion.ap, 1.0);
    result.distortion.bp = with_v_negated(solution.distortion.bp, -1.0);
    return result;
}

WorldCoordinates WorldCoordinates::from_pointing(const SkyPosition& centre, std::size_t width,
                                                 std::size_t height, double arcsec_per_pixel,
                                                 double rotation, bool mirrored) {
    const double s = arcsec_per_pixel / 3600.0;
    const double c = std::cos(rotation * degree);
    const double n = std::sin(rotation * degree);
    // The unrotated matrix diag(-s, -s) (north up, east left) or, mirrored, diag(s, -s), turned
    // by the rotation [[cos, sin], [-sin, cos]] in the intermediate coordinates.
    const double first = mirrored ? s : -s;
    WorldCoordinates solution;
    solution.reference = {normalised_ra(centre.ra), centre.dec};
    solution.reference_pixel = {static_cast<double>(width) / 2.0,
                                static_cast<double>(height) / 2.0};
    solution.matrix = {c * first, -n * s, -n * first, -c * s};
    return solution;
}

} // namespace starbench
