// SPDX-License-Identifier: GPL-3.0-or-later

#include "plate_test_support.h"

#include "catalogue/sky_density.h"
#include "catalogue_test_support.h"

#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_colour.h>
#include <starbench/synthetic_photometry.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <span>
#include <string>
#include <tuple>

namespace starbench::test {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

/// A double from 0 to 1 from the raw bits of the generator.
double uniform(std::mt19937_64& random) { return static_cast<double>(random() >> 11) * 0x1.0p-53; }

/// A normal deviate by the method of Box and Muller.
double normal(std::mt19937_64& random) {
    const double u = std::max(uniform(random), 1e-300);
    const double v = uniform(random);
    return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * v);
}

/// Sources per square degree with G up to the limit at the mean density.
double mean_density(double limit) {
    return detail::estimated_sky_sources(limit) / detail::sky_area_square_degrees;
}

/// The G at which the cumulative density reaches a value (by bisection; the count rises with G).
double magnitude_of_density(double density) {
    double low = 0.0;
    double high = 21.0;
    for (int i = 0; i < 60; ++i) {
        const double middle = 0.5 * (low + high);
        (mean_density(middle) < density ? low : high) = middle;
    }
    return 0.5 * (low + high);
}

/// Adds SIP terms of order 2 to the order whose displacement at the corners is about the given
/// number of pixels.
void add_distortion(WorldCoordinates& solution, const FieldSpec& spec, std::mt19937_64& random) {
    if (spec.distortion_order < 2 || spec.distortion == 0.0) {
        return;
    }
    const double reach =
        0.5 * std::hypot(static_cast<double>(spec.width), static_cast<double>(spec.height));
    SipPolynomial a(spec.distortion_order);
    SipPolynomial b(spec.distortion_order);
    for (int d = 2; d <= spec.distortion_order; ++d) {
        const double size = spec.distortion / std::pow(reach, d) / (d + 1);
        for (int p = d; p >= 0; --p) {
            a.set_coefficient(p, d - p, size * (2.0 * uniform(random) - 1.0));
            b.set_coefficient(p, d - p, size * (2.0 * uniform(random) - 1.0));
        }
    }
    solution.distortion.a = std::move(a);
    solution.distortion.b = std::move(b);
}

struct RenderedStar {
    double x = 0.0;
    double y = 0.0;
    double amplitude = 0.0;
};

void render(Image& image, const std::vector<RenderedStar>& stars, double sigma) {
    const auto width = static_cast<long long>(image.width());
    const auto height = static_cast<long long>(image.height());
    const std::size_t channels = image.channels();
    for (const RenderedStar& star : stars) {
        const double reach = std::min(
            40.0, sigma * std::sqrt(2.0 * std::log(std::max(star.amplitude / 1e-5, 1.0))) + 1.0);
        const auto x0 = std::max(0LL, static_cast<long long>(std::floor(star.x - reach)));
        const auto x1 = std::min(width - 1, static_cast<long long>(std::ceil(star.x + reach)));
        const auto y0 = std::max(0LL, static_cast<long long>(std::floor(star.y - reach)));
        const auto y1 = std::min(height - 1, static_cast<long long>(std::ceil(star.y + reach)));
        for (long long y = y0; y <= y1; ++y) {
            for (long long x = x0; x <= x1; ++x) {
                const double dx = static_cast<double>(x) + 0.5 - star.x;
                const double dy = static_cast<double>(y) + 0.5 - star.y;
                const double value =
                    star.amplitude * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
                for (std::size_t c = 0; c < channels; ++c) {
                    // A colour image's channels see the star a little differently.
                    const double weight =
                        channels == 1 ? 1.0 : (c == 0 ? 0.8 : (c == 1 ? 1.0 : 0.7));
                    image.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), c) +=
                        static_cast<float>(value * weight);
                }
            }
        }
    }
}

} // namespace

SyntheticField make_field(const FieldSpec& spec) {
    std::mt19937_64 random(spec.seed);
    SyntheticField field;
    field.truth = WorldCoordinates::from_pointing(spec.centre, spec.width, spec.height, spec.scale,
                                                  spec.rotation, spec.mirrored);
    add_distortion(field.truth, spec, random);

    // The sky: the faintest magnitude is where the image holds about image_stars stars.
    const double field_area =
        static_cast<double>(spec.width * spec.height) * spec.scale * spec.scale / (3600.0 * 3600.0);
    const double faintest =
        std::min(19.0, magnitude_of_density(static_cast<double>(spec.image_stars) / field_area /
                                            spec.density));
    const double field_radius = field.truth.field_radius(spec.width, spec.height);
    const double sky_radius = spec.sky_radius > 0.0 ? spec.sky_radius : 1.5 * field_radius;
    const double cap =
        2.0 * std::numbers::pi * (1.0 - std::cos(sky_radius * degree)) / (degree * degree);
    const double total = mean_density(faintest) * spec.density * cap;
    const auto count = static_cast<std::size_t>(std::llround(total));
    const double brightest_count = mean_density(4.0) * spec.density * cap;
    for (std::size_t i = 0; i < count; ++i) {
        // Uniform in area within the cap, the magnitude from the cumulative count.
        const double cos_distance = 1.0 - uniform(random) * (1.0 - std::cos(sky_radius * degree));
        const double distance = std::acos(cos_distance) / degree;
        const double angle = 360.0 * uniform(random);
        const SkyPosition position = offset_position(spec.centre, angle, distance);
        const double share = uniform(random);
        const double density =
            (brightest_count + share * (total - brightest_count)) / (spec.density * cap);
        const auto g = static_cast<float>(magnitude_of_density(density));
        float pm_ra = static_cast<float>(10.0 * uniform(random) - 5.0);
        float pm_dec = static_cast<float>(10.0 * uniform(random) - 5.0);
        if (uniform(random) < spec.fast_share) {
            const double direction = 2.0 * std::numbers::pi * uniform(random);
            pm_ra = static_cast<float>(spec.proper_motion * std::cos(direction));
            pm_dec = static_cast<float>(spec.proper_motion * std::sin(direction));
        }
        field.sky.push_back(
            make_source(position, g, static_cast<std::int64_t>(i), false, pm_ra, pm_dec));
    }

    // The image: stars 6 magnitudes brighter than the faintest reach the white point.
    const double saturating = faintest - 6.0;
    std::vector<RenderedStar> stars;
    const double w = static_cast<double>(spec.width);
    const double h = static_cast<double>(spec.height);
    for (const CatalogueSource& source : field.sky) {
        const double colour = 0.3 * (uniform(random) - 0.5);
        const bool missing = uniform(random) < spec.missing_stars;
        const auto pixel = field.truth.sky_to_pixel(position_at_epoch(source, spec.epoch));
        if (missing || !pixel || pixel->x < -20.0 || pixel->x > w + 20.0 || pixel->y < -20.0 ||
            pixel->y > h + 20.0) {
            continue;
        }
        PixelPosition at = *pixel;
        if (spec.jitter > 0.0) {
            at.x += spec.jitter * normal(random);
            at.y += spec.jitter * normal(random);
        }
        stars.push_back(
            {at.x, at.y,
             std::pow(10.0, -0.4 * (static_cast<double>(source.g) + colour - saturating))});
    }
    const auto extra = static_cast<std::size_t>(
        std::llround(spec.extra_stars * static_cast<double>(stars.size())));
    for (std::size_t i = 0; i < extra; ++i) {
        // Bright and faint as the catalogue's stars are.
        const double share = uniform(random);
        const double g = magnitude_of_density(
            (brightest_count + share * (total - brightest_count)) / (spec.density * cap));
        stars.push_back(
            {w * uniform(random), h * uniform(random), std::pow(10.0, -0.4 * (g - saturating))});
    }
    field.image = Image(spec.width, spec.height, spec.channels);
    for (std::size_t y = 0; y < spec.height; ++y) {
        for (std::size_t x = 0; x < spec.width; ++x) {
            for (std::size_t c = 0; c < spec.channels; ++c) {
                field.image.at(x, y, c) = static_cast<float>(
                    spec.background + spec.gradient * (static_cast<double>(x) + 0.5) / w);
            }
        }
    }
    render(field.image, stars, 1.3);
    for (std::size_t y = 0; y < spec.height; ++y) {
        for (std::size_t x = 0; x < spec.width; ++x) {
            for (std::size_t c = 0; c < spec.channels; ++c) {
                float& sample = field.image.at(x, y, c);
                sample = std::min(1.0F, sample + static_cast<float>(spec.noise * normal(random)));
            }
        }
    }
    for (std::size_t i = 0; i < spec.hot_pixels; ++i) {
        const auto x = static_cast<std::size_t>(uniform(random) * w);
        const auto y = static_cast<std::size_t>(uniform(random) * h);
        for (std::size_t c = 0; c < spec.channels; ++c) {
            field.image.at(std::min(x, spec.width - 1), std::min(y, spec.height - 1), c) = 1.0F;
        }
    }
    return field;
}

std::shared_ptr<const CameraResponse> ideal_test_camera() {
    auto camera = std::make_shared<CameraResponse>();
    camera->channels = {ChannelResponse{"red", {*find_curve("ideal_red")}},
                        ChannelResponse{"green", {*find_curve("ideal_green")}},
                        ChannelResponse{"blue", {*find_curve("ideal_blue")}}};
    camera->sensor = flat_quantum_efficiency();
    return camera;
}

namespace {

SyntheticPhotometry photometry_of(const CameraResponse& camera) {
    return {gaia_xp_wavelengths(),
            {camera.channels.begin(), camera.channels.end()},
            camera.sensor,
            camera.detector};
}

/// The extinction law of ColourFieldSpec at a sample of Gaia's grid, relative to 550 nm.
double reddening_law(std::size_t sample) {
    return std::pow(SampledSpectrum::wavelength(sample) / 550.0, -1.3);
}

} // namespace

std::array<double, 3> true_colour_factors(const CameraResponse& camera, const Curve& white,
                                          const std::array<double, 3>& gains) {
    const std::vector<double> w = photometry_of(camera).curve_signals(white);
    return {gains[1] * w[1] / (gains[0] * w[0]), 1.0, gains[1] * w[1] / (gains[2] * w[2])};
}

ColourField make_colour_field(const ColourFieldSpec& spec) {
    std::mt19937_64 random(spec.seed);
    // Its own generator, so that the stars and the noise of the image stay as they were.
    std::mt19937_64 colour_random(spec.seed + 0x9e3779b97f4a7c15ULL);
    ColourField field;
    field.camera = spec.camera ? spec.camera : ideal_test_camera();
    field.truth = WorldCoordinates::from_pointing(spec.centre, spec.width, spec.height, spec.scale,
                                                  spec.rotation, false);
    const SyntheticPhotometry photometry = photometry_of(*field.camera);
    const double sky_radius = 1.2 * field.truth.field_radius(spec.width, spec.height);

    // A star of the brightest magnitude has a green flux of 4, which keeps its peak below 1.
    struct Star {
        double x = 0.0;
        double y = 0.0;
        std::array<double, 3> flux{};
    };
    std::vector<Star> stars;
    for (std::size_t i = 0; i < spec.stars; ++i) {
        const double cos_distance = 1.0 - uniform(random) * (1.0 - std::cos(sky_radius * degree));
        const double distance = std::acos(cos_distance) / degree;
        const SkyPosition position =
            offset_position(spec.centre, 360.0 * uniform(random), distance);
        const double g =
            spec.brightest + (spec.faintest - spec.brightest) * static_cast<double>(i) /
                                 static_cast<double>(std::max<std::size_t>(spec.stars - 1, 1));
        const bool has_spectrum = uniform(random) < spec.spectrum_share;
        CatalogueSource source = make_source(position, static_cast<float>(g),
                                             static_cast<std::int64_t>(i), has_spectrum);
        const double temperature = test_star_temperature(source.source_id);
        SampledSpectrum spectrum = black_body_spectrum(temperature, g);
        if (spec.extinction != 0.0) {
            for (std::size_t k = 0; k < SampledSpectrum::samples; ++k) {
                spectrum.flux[k] = static_cast<float>(
                    spectrum.flux[k] * std::pow(10.0, -0.4 * spec.extinction * reddening_law(k)));
            }
        }
        double bp_rp =
            bp_rp_from_temperature(temperature) +
            spec.extinction * (std::pow(511.0 / 550.0, -1.3) - std::pow(777.0 / 550.0, -1.3));
        if (spec.colour_noise > 0.0) {
            bp_rp += spec.colour_noise * normal(colour_random);
        }
        const std::array<double, 2> bp_and_rp = consistent_bp_rp(g, bp_rp);
        source.bp = static_cast<float>(bp_and_rp[0]);
        source.rp = static_cast<float>(bp_and_rp[1]);
        if (has_spectrum) {
            field.spectra.emplace(source.source_id, spectrum);
        }
        field.sky.push_back(source);
        const auto pixel = field.truth.sky_to_pixel(position);
        if (!pixel) {
            continue;
        }
        const std::vector<double> fluxes(spectrum.flux.begin(), spectrum.flux.end());
        const std::vector<double> signals = photometry.signals(fluxes);
        const double green = 4.0 * std::pow(10.0, -0.4 * (g - spec.brightest));
        Star star{pixel->x, pixel->y, {}};
        for (std::size_t c = 0; c < 3; ++c) {
            star.flux[c] = green * spec.gains[c] * signals[c] / (spec.gains[1] * signals[1]);
        }
        stars.push_back(star);
    }

    // Gaussians integrated over each pixel; pixel x covers x to x + 1.
    field.image = Image(spec.width, spec.height, 3);
    const double sigma = spec.fwhm / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
    const double scale = 1.0 / (sigma * std::sqrt(2.0));
    const auto share = [&](long long pixel, double centre) {
        return 0.5 * (std::erf((static_cast<double>(pixel) + 1.0 - centre) * scale) -
                      std::erf((static_cast<double>(pixel) - centre) * scale));
    };
    const auto width = static_cast<long long>(spec.width);
    const auto height = static_cast<long long>(spec.height);
    for (std::size_t c = 0; c < 3; ++c) {
        std::vector<double> values(spec.width * spec.height, spec.background[c]);
        for (const Star& star : stars) {
            const auto cx = static_cast<long long>(std::floor(star.x));
            const auto cy = static_cast<long long>(std::floor(star.y));
            for (long long y = std::max(0LL, cy - 12); y <= std::min(height - 1, cy + 12); ++y) {
                const double gy = share(y, star.y);
                for (long long x = std::max(0LL, cx - 12); x <= std::min(width - 1, cx + 12); ++x) {
                    values[static_cast<std::size_t>(y * width + x)] +=
                        star.flux[c] * share(x, star.x) * gy;
                }
            }
        }
        const std::span<float> plane = field.image.plane(c);
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double value = std::clamp(values[i] + spec.noise * normal(random), 0.0, 1.0);
            plane[i] = static_cast<float>(spec.power == 1.0 ? value : std::pow(value, spec.power));
        }
    }

    // What a capture program writes: the position, a little off, and the scale.
    ImageMetadata& metadata = field.image.metadata();
    metadata.keywords = {{"RA", spec.centre.ra + 0.02, "degrees"},
                         {"DEC", spec.centre.dec - 0.01, "degrees"},
                         {"FOCALLEN", 206.264806247 * 4.0 / spec.scale, "mm"},
                         {"XPIXSZ", 4.0, "um"},
                         {"DATE-OBS", std::string("2024-03-01T22:00:00"), ""}};
    if (spec.solved) {
        write_world_coordinates(metadata, field.truth);
    }
    return field;
}

ConeResult MemoryCatalogue::query(const ConeQuery& query, const QueryControl& control) const {
    ++queries_;
    if (before_query) {
        before_query(query);
    }
    if (control.cancel != nullptr && control.cancel->load()) {
        throw CatalogueCancelled();
    }
    const double epoch = query.epoch.value_or(gaia_dr3_epoch);
    double limit = query.magnitude_limit;
    if (query.stored_only) {
        ++stored_queries_;
        limit = std::min(limit, stored_through);
    } else if (limit > stored_through) {
        ++archive_queries_;
    }
    ConeResult result;
    for (const CatalogueSource& source : sky_) {
        if (!(static_cast<double>(source.g) <= limit)) {
            continue;
        }
        const SkyPosition position = position_at_epoch(source, epoch);
        const double distance = angular_distance(query.centre, position);
        if (distance <= query.radius) {
            CatalogueStar star;
            star.source = source;
            star.position = position;
            star.distance = distance;
            if (query.accept && !query.accept(star)) {
                continue;
            }
            if (query.spectra && source.has_spectrum) {
                if (const auto found = spectra_.find(source.source_id); found != spectra_.end()) {
                    star.spectrum = std::make_shared<const SampledSpectrum>(found->second);
                }
            }
            result.stars.push_back(std::move(star));
        }
    }
    std::sort(result.stars.begin(), result.stars.end(),
              [](const CatalogueStar& a, const CatalogueStar& b) {
                  return std::tie(a.source.g, a.source.source_id) <
                         std::tie(b.source.g, b.source.source_id);
              });
    if (query.max_sources > 0 && result.stars.size() > query.max_sources) {
        result.stars.resize(query.max_sources);
    }
    result.complete_through = limit;
    return result;
}

double pixel_error(const WorldCoordinates& solved, const WorldCoordinates& truth, std::size_t width,
                   std::size_t height) {
    double largest = 0.0;
    for (int j = 0; j <= 8; ++j) {
        for (int i = 0; i <= 8; ++i) {
            const PixelPosition pixel{static_cast<double>(width) * i / 8.0,
                                      static_cast<double>(height) * j / 8.0};
            const auto back = solved.sky_to_pixel(truth.pixel_to_sky(pixel));
            if (!back) {
                return std::numeric_limits<double>::infinity();
            }
            largest = std::max(largest, std::hypot(back->x - pixel.x, back->y - pixel.y));
        }
    }
    return largest;
}

} // namespace starbench::test
