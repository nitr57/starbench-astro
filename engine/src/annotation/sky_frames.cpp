// SPDX-License-Identifier: GPL-3.0-or-later

// Precession and galactic coordinates of Annotation (annotation/sky_frames.h, which names the
// sources).

#include "annotation/sky_frames.h"

#include <array>
#include <cmath>
#include <numbers>

namespace starbench::detail::annotation {

namespace {

constexpr double degree = std::numbers::pi / 180.0;
constexpr double arcsecond = degree / 3600.0;
constexpr double j2000 = 2451545.0;

double normalised_ra(double degrees) {
    double ra = std::fmod(degrees, 360.0);
    return ra < 0.0 ? ra + 360.0 : ra;
}

} // namespace

double besselian_epoch_date(double epoch) noexcept {
    return 2415020.31352 + (epoch - 1900.0) * 365.242198781;
}

SkyPosition precessed(const SkyPosition& position, double from_date, double to_date) noexcept {
    // Lieske et al. (1977), table 5: T from J2000 to the starting epoch, t from there to the
    // final one, both in Julian centuries; the angles in arcseconds.
    const double big_t = (from_date - j2000) / 36525.0;
    const double t = (to_date - from_date) / 36525.0;
    const double base = 2306.2181 + 1.39656 * big_t - 0.000139 * big_t * big_t;
    const double zeta =
        (base * t + (0.30188 - 0.000344 * big_t) * t * t + 0.017998 * t * t * t) * arcsecond;
    const double z =
        (base * t + (1.09468 + 0.000066 * big_t) * t * t + 0.018203 * t * t * t) * arcsecond;
    const double theta = ((2004.3109 - 0.85330 * big_t - 0.000217 * big_t * big_t) * t -
                          (0.42665 + 0.000217 * big_t) * t * t - 0.041833 * t * t * t) *
                         arcsecond;
    // Meeus (1998), equation 21.4.
    const double ra = position.ra * degree;
    const double dec = position.dec * degree;
    const double a = std::cos(dec) * std::sin(ra + zeta);
    const double b =
        std::cos(theta) * std::cos(dec) * std::cos(ra + zeta) - std::sin(theta) * std::sin(dec);
    const double c =
        std::sin(theta) * std::cos(dec) * std::cos(ra + zeta) + std::cos(theta) * std::sin(dec);
    const double new_dec = std::atan2(c, std::hypot(a, b));
    const double new_ra = std::atan2(a, b) + z;
    return {normalised_ra(new_ra / degree), new_dec / degree};
}

SkyPosition from_besselian(const SkyPosition& position, double epoch) noexcept {
    return precessed(position, besselian_epoch_date(epoch), j2000);
}

SkyPosition to_besselian(const SkyPosition& position, double epoch) noexcept {
    return precessed(position, j2000, besselian_epoch_date(epoch));
}

SkyPosition from_galactic(double longitude, double latitude) noexcept {
    // The rows of A_G (ICRS to galactic), Hipparcos volume 1, equation 1.5.11; galactic to ICRS
    // is its transpose.
    static constexpr std::array<std::array<double, 3>, 3> rows{{
        {-0.0548755604, -0.8734370902, -0.4838350155},
        {+0.4941094279, -0.4448296300, +0.7469822445},
        {-0.8676661490, -0.1980763734, +0.4559837762},
    }};
    const double l = longitude * degree;
    const double b = latitude * degree;
    const std::array<double, 3> g{std::cos(b) * std::cos(l), std::cos(b) * std::sin(l),
                                  std::sin(b)};
    std::array<double, 3> r{};
    for (std::size_t i = 0; i < 3; ++i) {
        r[i] = rows[0][i] * g[0] + rows[1][i] * g[1] + rows[2][i] * g[2];
    }
    const double dec = std::atan2(r[2], std::hypot(r[0], r[1]));
    return {normalised_ra(std::atan2(r[1], r[0]) / degree), dec / degree};
}

} // namespace starbench::detail::annotation
