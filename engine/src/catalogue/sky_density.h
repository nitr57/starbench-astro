// SPDX-License-Identifier: GPL-3.0-or-later

// A rough count of Gaia DR3 sources by magnitude, for choosing how many sky tiles one request to
// the archive may cover and down to which magnitude the plate solver and the colour calibration
// ask for a field. The values are the cumulative counts of the release's magnitude distribution
// (Gaia Collaboration, Vallenari et al., A&A 674, A1, 2023), read to about a tenth in the
// logarithm; the density varies around them by a factor of about ten between the galactic poles
// and the Milky Way's plane, which relative_sky_density describes roughly.

#pragma once

#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace starbench::detail {

/// The area of the whole sky in square degrees.
inline constexpr double sky_area_square_degrees = 4.0 * 180.0 * 180.0 / std::numbers::pi;

/// A rough number of Gaia DR3 sources over the whole sky with G up to the limit.
[[nodiscard]] inline double estimated_sky_sources(double limit) {
    // log10 of the count at G = 6, 8, ..., 20, 21, from the release's magnitude distribution.
    constexpr std::array<std::array<double, 2>, 9> table{{{6.0, 3.7},
                                                          {8.0, 4.65},
                                                          {10.0, 5.55},
                                                          {12.0, 6.4},
                                                          {14.0, 7.15},
                                                          {16.0, 7.8},
                                                          {18.0, 8.4},
                                                          {20.0, 8.95},
                                                          {21.0, 9.25}}};
    if (limit <= table.front()[0]) {
        return std::pow(10.0, table.front()[1]);
    }
    for (std::size_t i = 1; i < table.size(); ++i) {
        if (limit <= table[i][0]) {
            const double t = (limit - table[i - 1][0]) / (table[i][0] - table[i - 1][0]);
            return std::pow(10.0, table[i - 1][1] + t * (table[i][1] - table[i - 1][1]));
        }
    }
    return std::pow(10.0, table.back()[1]);
}

/// The density of the Gaia DR3 sources with G up to the limit in a direction, relative to the
/// mean of the whole sky (its mean over the sphere is 1), for planning how many sky tiles one
/// request to the archive may cover.
///
/// A rough model in galactic coordinates (latitude b, longitude l) of two parts, each with a mean
/// of 1 over the sphere: a broad one that falls off as exp(-|sin b| / s), and a thin one in the
/// plane of the Milky Way, exp(-|sin b| / 0.12), denser towards the galactic centre by
/// 1 + 0.6 cos l. The thin part's share p and the scale s depend on the limit: p = 0 and s = 1
/// at G = 8, 0 and 0.72 at 10, 0.08 and 0.58 at 12, 0.32 and 0.58 at 14, 0.43 and 0.58 from 16
/// on, linear in between. At galactic latitudes from 20 to 65 degrees the model agrees with
/// counts of Gaia DR3 sources in sky tiles to about a tenth; in the plane it is an estimate (up
/// to seven times the mean at G = 16), and the Magellanic Clouds and star clusters are not in it.
/// A request that the model makes too large is split by what its answer holds (see
/// star_catalogue.cpp).
[[nodiscard]] inline double relative_sky_density(const SkyPosition& position, double limit) {
    // The rows of the rotation from ICRS to galactic coordinates that give the galactic x (towards
    // the centre) and z (towards the north galactic pole), from the Hipparcos catalogue (ESA
    // 1997, vol. 1, section 1.5.3).
    constexpr std::array<double, 3> towards_centre{-0.0548755604162154, -0.8734370902348850,
                                                   -0.4838350155487132};
    constexpr std::array<double, 3> towards_pole{-0.8676661490190047, -0.1980763734312015,
                                                 0.4559837761750669};
    constexpr double degree = std::numbers::pi / 180.0;
    const double ra = position.ra * degree;
    const double dec = position.dec * degree;
    const std::array<double, 3> unit{std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra),
                                     std::sin(dec)};
    const double x =
        towards_centre[0] * unit[0] + towards_centre[1] * unit[1] + towards_centre[2] * unit[2];
    const double z =
        towards_pole[0] * unit[0] + towards_pole[1] * unit[1] + towards_pole[2] * unit[2];
    const double sin_b = std::abs(std::clamp(z, -1.0, 1.0));
    const double cos_b = std::sqrt(1.0 - sin_b * sin_b);
    const double cos_l = cos_b > 1e-9 ? std::clamp(x / cos_b, -1.0, 1.0) : 0.0;

    // G, the thin part's share and the broad part's scale.
    constexpr std::array<std::array<double, 3>, 5> anchors{{{8.0, 0.0, 1.0},
                                                            {10.0, 0.0, 0.72},
                                                            {12.0, 0.08, 0.58},
                                                            {14.0, 0.32, 0.58},
                                                            {16.0, 0.43, 0.58}}};
    double share = anchors.back()[1];
    double scale = anchors.back()[2];
    if (limit <= anchors.front()[0]) {
        share = anchors.front()[1];
        scale = anchors.front()[2];
    } else {
        for (std::size_t i = 1; i < anchors.size(); ++i) {
            if (limit <= anchors[i][0]) {
                const double t = (limit - anchors[i - 1][0]) / (anchors[i][0] - anchors[i - 1][0]);
                share = anchors[i - 1][1] + t * (anchors[i][1] - anchors[i - 1][1]);
                scale = anchors[i - 1][2] + t * (anchors[i][2] - anchors[i - 1][2]);
                break;
            }
        }
    }
    // exp(-|sin b| / h) divided by its mean over the sphere, on which |sin b| is uniform.
    const auto part = [&](double h) {
        return std::exp(-sin_b / h) / (h * (1.0 - std::exp(-1.0 / h)));
    };
    constexpr double thin = 0.12;
    constexpr double towards_centre_gain = 0.6;
    return (1.0 - share) * part(scale) + share * part(thin) * (1.0 + towards_centre_gain * cos_l);
}

/// The brightest magnitude, from brightest in steps of a tenth up to faintest, down to which an
/// area of the sky (square degrees) is expected to hold count sources where the density is share
/// times the mean; faintest when none is.
[[nodiscard]] inline double limit_for_count(double area, double count, double share,
                                            double brightest, double faintest) {
    for (int tenth = 0;; ++tenth) {
        const double limit = brightest + 0.1 * tenth;
        if (limit >= faintest) {
            return faintest;
        }
        if (estimated_sky_sources(limit) / sky_area_square_degrees * share * area >= count) {
            return limit;
        }
    }
}

} // namespace starbench::detail
