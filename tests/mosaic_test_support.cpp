// SPDX-License-Identifier: GPL-3.0-or-later

#include "mosaic_test_support.h"

#include <starbench/field_matching.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace starbench::test {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

/// A uniform number in (0, 1) from a seed and an index (splitmix64).
double uniform(unsigned seed, std::uint64_t index) {
    std::uint64_t z = (static_cast<std::uint64_t>(seed) << 32U) ^ (index * 0x9E3779B97F4A7C15ULL);
    z += 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= z >> 31U;
    return (static_cast<double>(z >> 11U) + 0.5) / 9007199254740992.0;
}

std::array<double, 3> unit(const SkyPosition& position) {
    const double ra = position.ra * degree;
    const double dec = position.dec * degree;
    return {std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec)};
}

/// The square of the angle between two unit vectors, in square arcseconds (small angles).
double squared_angle(const std::array<double, 3>& a, const std::array<double, 3>& b) {
    const double dx = a[0] - b[0];
    const double dy = a[1] - b[1];
    const double dz = a[2] - b[2];
    // The chord is the angle within a part in 10^9 at these distances.
    const double chord = std::sqrt(dx * dx + dy * dy + dz * dz) / degree * 3600.0;
    return chord * chord;
}

/// The sky with its stars as unit vectors, for rendering.
struct Prepared {
    const TruthSky* sky;
    std::vector<std::array<double, 3>> stars;
    std::vector<std::array<double, 3>> blobs;
    double reach2 = 0.0;
    double sigma2 = 0.0;

    explicit Prepared(const TruthSky& truth) : sky(&truth) {
        for (const MosaicStar& star : truth.stars) {
            stars.push_back(unit(star.position));
        }
        for (const TruthSky::Blob& blob : truth.blobs) {
            blobs.push_back(unit(blob.centre));
        }
        const double sigma = truth.fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0)));
        sigma2 = sigma * sigma;
        reach2 = 64.0 * sigma2;
    }

    [[nodiscard]] double value(const SkyPosition& position) const {
        const auto at = unit(position);
        double sum = sky->level;
        for (std::size_t b = 0; b < blobs.size(); ++b) {
            const double s = sky->blobs[b].sigma;
            sum += sky->blobs[b].peak * std::exp(-squared_angle(at, blobs[b]) / (2.0 * s * s));
        }
        for (std::size_t s = 0; s < stars.size(); ++s) {
            // A quick test on one coordinate before the distance.
            const double d = (at[0] - stars[s][0]) / degree * 3600.0;
            if (d * d > reach2) {
                continue;
            }
            const double r2 = squared_angle(at, stars[s]);
            if (r2 < reach2) {
                sum += sky->stars[s].peak * std::exp(-r2 / (2.0 * sigma2));
            }
        }
        return sum;
    }
};

void add_distortion(WorldCoordinates& solution, const FieldCut& cut) {
    if (cut.distortion == 0.0) {
        return;
    }
    // Terms of order 2 and 3 that move a corner (u, v about half the sides) by about the amount.
    const double u = static_cast<double>(cut.width) / 2.0;
    const double v = static_cast<double>(cut.height) / 2.0;
    const double r = std::hypot(u, v);
    SipPolynomial a(3);
    SipPolynomial b(3);
    a.set_coefficient(2, 0, 0.4 * cut.distortion / (r * r));
    a.set_coefficient(0, 2, -0.2 * cut.distortion / (r * r));
    a.set_coefficient(3, 0, 0.5 * cut.distortion / (r * r * r));
    a.set_coefficient(1, 2, 0.3 * cut.distortion / (r * r * r));
    b.set_coefficient(1, 1, 0.3 * cut.distortion / (r * r));
    b.set_coefficient(0, 3, 0.5 * cut.distortion / (r * r * r));
    b.set_coefficient(2, 1, 0.3 * cut.distortion / (r * r * r));
    solution.distortion.a = a;
    solution.distortion.b = b;
}

} // namespace

double TruthSky::value(const SkyPosition& position) const {
    return Prepared(*this).value(position);
}

TruthSky truth_sky(const SkyPosition& centre, double radius, std::size_t star_count, double fwhm,
                   unsigned seed) {
    TruthSky sky;
    sky.centre = centre;
    sky.fwhm = fwhm;
    // Uniform on the cap of the radius: the cosine of the distance is uniform.
    const double lowest = std::cos(radius * degree);
    const double apart = 4.0 * fwhm / 3600.0;
    std::uint64_t index = 0;
    for (std::size_t attempt = 0; attempt < 20 * star_count && sky.stars.size() < star_count;
         ++attempt) {
        const double cosine = 1.0 - uniform(seed, index++) * (1.0 - lowest);
        const double angle = 360.0 * uniform(seed, index++);
        const double peak = 0.1 + 0.7 * uniform(seed, index++);
        const SkyPosition position =
            offset_position(centre, angle, std::acos(std::clamp(cosine, -1.0, 1.0)) / degree);
        const bool crowded =
            std::any_of(sky.stars.begin(), sky.stars.end(), [&](const MosaicStar& star) {
                return angular_distance(star.position, position) < apart;
            });
        if (!crowded) {
            sky.stars.push_back(MosaicStar{position, peak});
        }
    }
    for (int blob = 0; blob < 4; ++blob) {
        const double distance = radius * uniform(seed + 1000U, index++);
        const double angle = 360.0 * uniform(seed + 1000U, index++);
        sky.blobs.push_back(TruthSky::Blob{offset_position(centre, angle, distance),
                                           0.05 + 0.1 * uniform(seed + 1000U, index++),
                                           radius * 3600.0 * (0.2 + 0.3 * uniform(seed, index++))});
    }
    return sky;
}

WorldCoordinates cut_solution(const FieldCut& cut) {
    WorldCoordinates solution = WorldCoordinates::from_pointing(
        cut.centre, cut.width, cut.height, cut.scale, cut.rotation, cut.mirrored);
    add_distortion(solution, cut);
    return solution;
}

Image render_field(const TruthSky& sky, const FieldCut& cut) {
    const Prepared prepared(sky);
    const WorldCoordinates solution = cut_solution(cut);
    Image image(cut.width, cut.height, cut.channels);
    for (std::size_t y = 0; y < cut.height; ++y) {
        for (std::size_t x = 0; x < cut.width; ++x) {
            const double value = prepared.value(solution.pixel_to_sky(
                {static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5}));
            const std::size_t i = y * cut.width + x;
            for (std::size_t c = 0; c < cut.channels; ++c) {
                const double noise =
                    cut.noise == 0.0
                        ? 0.0
                        : cut.noise *
                              gaussian_deviate(cut.seed + 7919U * static_cast<unsigned>(c), i);
                image.plane(c)[i] = static_cast<float>(
                    (cut.gain * value * (1.0 + 0.25 * static_cast<double>(c)) + cut.offset) +
                    noise);
            }
        }
    }
    write_world_coordinates(image.metadata(), solution);
    return image;
}

Image render_on_grid(const TruthSky& sky, const SkyGrid& grid, const GridBox& box,
                     std::size_t channels) {
    const Prepared prepared(sky);
    const WorldCoordinates solution = grid.solution();
    Image image(box.width, box.height, channels);
    for (std::size_t y = 0; y < box.height; ++y) {
        for (std::size_t x = 0; x < box.width; ++x) {
            const double value = prepared.value(solution.pixel_to_sky(
                {static_cast<double>(box.left) + static_cast<double>(x) + 0.5,
                 static_cast<double>(box.top) + static_cast<double>(y) + 0.5}));
            for (std::size_t c = 0; c < channels; ++c) {
                image.plane(c)[y * box.width + x] =
                    static_cast<float>(value * (1.0 + 0.25 * static_cast<double>(c)));
            }
        }
    }
    write_sky_grid(image.metadata(), grid, box);
    return image;
}

std::vector<FieldCut> layout(const SkyPosition& centre, std::size_t columns, std::size_t rows,
                             double overlap, double scale, double rotation, bool staggered,
                             std::size_t width, std::size_t height) {
    // Steps between field centres in a plane that is turned with the fields, in pixels.
    const WorldCoordinates plane =
        WorldCoordinates::from_pointing(centre, 0, 0, scale, rotation, false);
    const double step_x = static_cast<double>(width) * (1.0 - overlap);
    const double step_y = static_cast<double>(height) * (1.0 - overlap);
    std::vector<FieldCut> cuts;
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            double x = (static_cast<double>(c) - static_cast<double>(columns - 1) / 2.0) * step_x;
            const double y =
                (static_cast<double>(r) - static_cast<double>(rows - 1) / 2.0) * step_y;
            if (staggered && r % 2 == 1) {
                x += step_x / 2.0;
            }
            FieldCut cut;
            cut.name = "Field " + std::to_string(cuts.size() + 1);
            cut.centre = plane.pixel_to_sky({x, y});
            cut.width = width;
            cut.height = height;
            cut.scale = scale;
            cut.rotation = rotation;
            cut.seed = static_cast<unsigned>(cuts.size() + 1);
            cuts.push_back(cut);
        }
    }
    return cuts;
}

Image render_grid_field(const TruthSky& sky, const SkyGrid& grid, const GridField& field,
                        std::size_t channels) {
    Image image = render_on_grid(sky, grid, field.box, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        ChannelCorrection terms;
        terms.gain = c < field.gain.size() ? field.gain[c] : 1.0;
        if (c < field.background.size()) {
            terms.background = field.background[c];
        }
        const auto plane = image.plane(c);
        for (std::size_t y = 0; y < field.box.height; ++y) {
            for (std::size_t x = 0; x < field.box.width; ++x) {
                const std::size_t i = y * field.box.width + x;
                const double noise =
                    field.noise == 0.0
                        ? 0.0
                        : field.noise *
                              gaussian_deviate(field.seed + 7919U * static_cast<unsigned>(c), i);
                plane[i] = static_cast<float>(
                    terms.gain * static_cast<double>(plane[i]) +
                    field_background(terms, field.box,
                                     field.box.left + static_cast<std::int64_t>(x),
                                     field.box.top + static_cast<std::int64_t>(y)) +
                    noise);
            }
        }
    }
    return image;
}

std::vector<GridField> grid_layout(std::size_t columns, std::size_t rows, std::size_t width,
                                   std::size_t height, std::size_t overlap) {
    // Centred on the grid's tangent point, where the sky lies.
    const auto across = static_cast<std::int64_t>(columns * (width - overlap) + overlap);
    const auto down = static_cast<std::int64_t>(rows * (height - overlap) + overlap);
    std::vector<GridField> fields;
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            GridField field;
            field.name = "Field " + std::to_string(fields.size() + 1);
            field.box = GridBox{static_cast<std::int64_t>(c * (width - overlap)) - across / 2,
                                static_cast<std::int64_t>(r * (height - overlap)) - down / 2, width,
                                height};
            field.seed = static_cast<unsigned>(fields.size() + 1);
            fields.push_back(std::move(field));
        }
    }
    return fields;
}

double gaussian_deviate(unsigned seed, std::size_t index) {
    const double u1 = uniform(seed, 2 * static_cast<std::uint64_t>(index));
    const double u2 = uniform(seed, 2 * static_cast<std::uint64_t>(index) + 1);
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
}

} // namespace starbench::test
