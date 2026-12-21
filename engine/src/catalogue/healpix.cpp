// SPDX-License-Identifier: GPL-3.0-or-later

// HEALPix in the nested numbering, from Gorski et al. (2005, ApJ 622, 759), section 4. The 12 base
// pixels (faces) are three rings of four: faces 0 to 3 around the north pole, 4 to 7 on the
// equator, 8 to 11 around the south pole. Within a face, a pixel has the coordinates (ix, iy),
// each 0 to N_side - 1, and its nested index is face * N_side^2 plus the bits of ix and iy
// interleaved (ix in the even bits). A point of a face with fractional coordinates x, y (0 to 1)
// lies on the ring coordinate r = R_f - x - y (R_f = 2, 3, 4 for the three rings), which gives
// z = cos(colatitude) by equations (4) to (9) of the paper:
//
//     r < 1 (north cap):  z = 1 - r^2 / 3,              phi = (L_f + (x - y) / r) pi / 4,
//     1 <= r <= 3:        z = (2 - r) 2 / 3,            phi = (L_f + x - y) pi / 4,
//     r > 3 (south cap):  z = -1 + (4 - r)^2 / 3,       phi = (L_f + (x - y) / (4 - r)) pi / 4,
//
// with L_f = 1, 3, 5, 7, 0, 2, 4, 6, 1, 3, 5, 7 the longitude of face f in units of pi / 4. The
// way back inverts these equations in the equatorial zone and in the caps.

#include "catalogue/healpix.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace starbench::detail {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

constexpr std::array<int, 12> face_ring{2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4};
constexpr std::array<int, 12> face_longitude{1, 3, 5, 7, 0, 2, 4, 6, 1, 3, 5, 7};

/// The largest order these functions take: the indices of order 29 still fit 64 bits.
constexpr int largest_order = 29;

void check_order(int order) {
    if (order < 0 || order > largest_order) {
        throw std::invalid_argument("a HEALPix order is 0 to 29");
    }
}

std::int64_t interleave(std::int64_t ix, std::int64_t iy) {
    std::int64_t result = 0;
    for (int bit = 0; bit < 31; ++bit) {
        result |= ((ix >> bit) & 1) << (2 * bit);
        result |= ((iy >> bit) & 1) << (2 * bit + 1);
    }
    return result;
}

void deinterleave(std::int64_t value, std::int64_t& ix, std::int64_t& iy) {
    ix = 0;
    iy = 0;
    for (int bit = 0; bit < 31; ++bit) {
        ix |= ((value >> (2 * bit)) & 1) << bit;
        iy |= ((value >> (2 * bit + 1)) & 1) << bit;
    }
}

SkyPosition face_point(int face, double x, double y) {
    const double ring = face_ring[static_cast<std::size_t>(face)] - x - y;
    const double longitude = face_longitude[static_cast<std::size_t>(face)];
    double z = 0.0;
    double one_minus_abs_z = 0.0;
    double phi = 0.0;
    if (ring < 1.0) {
        one_minus_abs_z = ring * ring / 3.0;
        z = 1.0 - one_minus_abs_z;
        phi = ring > 0.0 ? (longitude + (x - y) / ring) : longitude;
    } else if (ring > 3.0) {
        const double south = 4.0 - ring;
        one_minus_abs_z = south * south / 3.0;
        z = -1.0 + one_minus_abs_z;
        phi = south > 0.0 ? (longitude + (x - y) / south) : longitude;
    } else {
        z = (2.0 - ring) * 2.0 / 3.0;
        one_minus_abs_z = 1.0 - std::abs(z);
        phi = longitude + x - y;
    }
    // sin(colatitude) from 1 - |z| keeps the precision near the poles.
    const double sine = std::sqrt(one_minus_abs_z * (2.0 - one_minus_abs_z));
    double ra = phi * 45.0;
    ra = std::fmod(ra, 360.0);
    if (ra < 0.0) {
        ra += 360.0;
    }
    return {ra >= 360.0 ? 0.0 : ra, std::atan2(z, sine) / degree};
}

} // namespace

std::int64_t healpix_pixels(int order) noexcept { return std::int64_t{12} << (2 * order); }

std::int64_t healpix_pixel(int order, const SkyPosition& position) {
    check_order(order);
    const std::int64_t nside = std::int64_t{1} << order;
    const double dec = position.dec * degree;
    const double z = std::sin(dec);
    const double abs_z = std::abs(z);
    double tt = std::fmod(position.ra / 90.0, 4.0);
    if (tt < 0.0) {
        tt += 4.0;
    }
    if (tt >= 4.0) {
        tt = 0.0;
    }
    std::int64_t face = 0;
    std::int64_t ix = 0;
    std::int64_t iy = 0;
    if (abs_z <= 2.0 / 3.0) {
        const double t1 = static_cast<double>(nside) * (0.5 + tt);
        const double t2 = static_cast<double>(nside) * z * 0.75;
        const auto ascending = static_cast<std::int64_t>(std::floor(t1 - t2));
        const auto descending = static_cast<std::int64_t>(std::floor(t1 + t2));
        const std::int64_t face_ascending = ascending >> order;
        const std::int64_t face_descending = descending >> order;
        if (face_ascending == face_descending) {
            face = (face_ascending & 3) | 4;
        } else if (face_ascending < face_descending) {
            face = face_ascending & 3;
        } else {
            face = (face_descending & 3) + 8;
        }
        ix = descending & (nside - 1);
        iy = nside - (ascending & (nside - 1)) - 1;
    } else {
        const std::int64_t column = std::min<std::int64_t>(3, static_cast<std::int64_t>(tt));
        const double fraction = tt - static_cast<double>(column);
        // 1 - |z| from the cosine of the declination keeps the precision near the poles.
        const double cos_dec = std::cos(dec);
        const double one_minus_abs_z = cos_dec * cos_dec / (1.0 + abs_z);
        const double scaled = static_cast<double>(nside) * std::sqrt(3.0 * one_minus_abs_z);
        std::int64_t along = static_cast<std::int64_t>(std::floor(fraction * scaled));
        std::int64_t across = static_cast<std::int64_t>(std::floor((1.0 - fraction) * scaled));
        along = std::clamp<std::int64_t>(along, 0, nside - 1);
        across = std::clamp<std::int64_t>(across, 0, nside - 1);
        if (z > 0.0) {
            face = column;
            ix = nside - across - 1;
            iy = nside - along - 1;
        } else {
            face = column + 8;
            ix = along;
            iy = across;
        }
    }
    return face * nside * nside + interleave(ix, iy);
}

SkyPosition healpix_point(int order, std::int64_t pixel, double fx, double fy) {
    check_order(order);
    if (pixel < 0 || pixel >= healpix_pixels(order)) {
        throw std::invalid_argument("the HEALPix pixel is outside its order");
    }
    const std::int64_t nside = std::int64_t{1} << order;
    const std::int64_t face = pixel / (nside * nside);
    std::int64_t ix = 0;
    std::int64_t iy = 0;
    deinterleave(pixel % (nside * nside), ix, iy);
    const double scale = static_cast<double>(nside);
    return face_point(static_cast<int>(face), (static_cast<double>(ix) + fx) / scale,
                      (static_cast<double>(iy) + fy) / scale);
}

SkyPosition healpix_centre(int order, std::int64_t pixel) {
    return healpix_point(order, pixel, 0.5, 0.5);
}

double healpix_radius(int order, std::int64_t pixel) {
    const SkyPosition centre = healpix_centre(order, pixel);
    double radius = 0.0;
    // Points along the four edges; the edges bend a little between them, which the margin
    // covers.
    constexpr int steps = 8;
    for (int i = 0; i <= steps; ++i) {
        const double f = static_cast<double>(i) / steps;
        for (const auto& [fx, fy] :
             {std::array{f, 0.0}, std::array{f, 1.0}, std::array{0.0, f}, std::array{1.0, f}}) {
            radius =
                std::max(radius, angular_distance(centre, healpix_point(order, pixel, fx, fy)));
        }
    }
    return radius * 1.05 + 1e-9;
}

std::vector<std::int64_t> healpix_cone(int order, const SkyPosition& centre, double radius) {
    check_order(order);
    std::vector<std::int64_t> result;
    // Down the hierarchy from the 12 faces: the children of nested pixel p are 4p to 4p + 3,
    // and a pixel's bounding circle holds its children's.
    std::vector<std::int64_t> current{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    for (int level = 0; level <= order; ++level) {
        std::vector<std::int64_t> next;
        for (const std::int64_t pixel : current) {
            const double distance = angular_distance(centre, healpix_centre(level, pixel));
            if (distance > radius + healpix_radius(level, pixel)) {
                continue;
            }
            if (level == order) {
                result.push_back(pixel);
            } else {
                for (std::int64_t child = 0; child < 4; ++child) {
                    next.push_back(pixel * 4 + child);
                }
            }
        }
        current = std::move(next);
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::int64_t first_source_id(int order, std::int64_t pixel) noexcept {
    return pixel << (35 + 2 * (12 - order));
}

std::int64_t last_source_id(int order, std::int64_t pixel) noexcept {
    return ((pixel + 1) << (35 + 2 * (12 - order))) - 1;
}

std::int64_t pixel_of_source_id(int order, std::int64_t source_id) noexcept {
    return source_id >> (35 + 2 * (12 - order));
}

} // namespace starbench::detail
