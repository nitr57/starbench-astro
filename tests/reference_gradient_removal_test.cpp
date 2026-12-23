// SPDX-License-Identifier: GPL-3.0-or-later

// reference_gradient_removal on two instruments' views of one invented sky: a large faint nebula
// (a Gaussian of 0.25 degrees), clumps of 2 to 5 arcminutes, and stars, in angular units. The
// image is a field of 1 x 0.67 degrees at 4 arcseconds per pixel with a sharp star image, a
// gradient, noise and saturated star cores; the reference a field of 4 x 2.67 degrees at 12
// arcseconds per pixel, turned against it, with a softer star image, another gain, level, noise
// and saturation, and optionally its own gradient. The process must find the image's gradient
// and keep the nebula, which Gradient Removal's models of the image alone cannot tell apart.
// Everything follows from the seeds; no standard distribution is used (they differ between
// libraries).
//
// The H-alpha all-sky map as the reference: a wider field of 4.5 x 3 degrees at 18 arcseconds
// per pixel, whose nebula spans 0.67 degrees (sigma), and the map of the same sky without stars
// at a resolution of 6 arcminutes in rayleighs, served by the fake hips2fits of
// survey_test_support.h through the star catalogue.

#include "mosaic_test_support.h"
#include "survey_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/sky_survey.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include "text/number_text.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::SkyPosition;
using starbench::WorldCoordinates;

namespace {

const Process& removal() {
    const Process* process = starbench::find_process("reference_gradient_removal");
    REQUIRE(process != nullptr);
    return *process;
}

const Process& image_only() {
    const Process* process = starbench::find_process("gradient_removal");
    REQUIRE(process != nullptr);
    return *process;
}

/// A uniform deviate in [0, 1) from a seed and an index (SplitMix64).
double uniform(unsigned seed, std::size_t index) {
    std::uint64_t z = (std::uint64_t{seed} << 32U) + index + 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
    z ^= z >> 31U;
    return static_cast<double>(z >> 11U) * 0x1.0p-53;
}

constexpr SkyPosition sky_centre{83.8, 22.0};
/// The nebula's peak in the sky's units; the image has gain 1.
constexpr double nebula_peak = 0.02;

/// A round Gaussian on the sky: its centre, its peak and its width (sigma, arcseconds). For a
/// star, peak is the peak it has with a width of 10 arcseconds (its flux over 200 pi).
struct Source {
    SkyPosition at;
    double peak = 0.0;
    double sigma = 0.0;
};

struct Sky {
    std::vector<Source> nebulae;
    std::vector<Source> clumps;
    std::vector<Source> stars;
};

/// A position offset from the centre by degrees east and north.
SkyPosition offset(const SkyPosition& centre, double east, double north) {
    return SkyPosition{centre.ra + east / std::cos((centre.dec + north) * std::numbers::pi / 180.0),
                       centre.dec + north};
}

/// The sky of a seed over 7 x 5 degrees around the centre; with a nebula or without, and with
/// the number of clumps.
Sky make_sky(unsigned seed, bool nebula = true, int clumps = 1200) {
    Sky sky;
    if (nebula) {
        sky.nebulae.push_back(
            Source{.at = offset(sky_centre, 0.08, -0.05), .peak = nebula_peak, .sigma = 900.0});
    }
    std::size_t index = 0;
    for (int k = 0; k < clumps; ++k) {
        const double east = (uniform(seed, index++) - 0.5) * 7.0;
        const double north = (uniform(seed, index++) - 0.5) * 5.0;
        sky.clumps.push_back(Source{.at = offset(sky_centre, east, north),
                                    .peak = 0.002 + 0.006 * uniform(seed, index++),
                                    .sigma = 120.0 + 180.0 * uniform(seed, index++)});
    }
    for (int k = 0; k < 6000; ++k) {
        const double east = (uniform(seed, index++) - 0.5) * 7.0;
        const double north = (uniform(seed, index++) - 0.5) * 5.0;
        // Peaks from 0.02 to 2 at a width of 10 arcseconds, many faint ones.
        sky.stars.push_back(
            Source{.at = offset(sky_centre, east, north),
                   .peak = 0.02 * std::pow(100.0, std::pow(uniform(seed, index++), 2.0)),
                   .sigma = 0.0});
    }
    return sky;
}

/// How one instrument sees the sky.
struct View {
    WorldCoordinates solution;
    /// The solution written into the header, where it is not the one the view renders with.
    std::optional<WorldCoordinates> header;
    std::size_t width = 0;
    std::size_t height = 0;
    /// The star image's width (sigma), arcseconds.
    double psf = 4.0;
    double gain = 1.0;
    double level = 0.1;
    /// The gradient in u and v from -1 to 1 over the image: g0 + g1 u + g2 v + g3 u^2 + g4 u v +
    /// g5 v^2.
    std::array<double, 6> gradient{};
    /// The sky's light times 1 - vignetting r^2, r the distance from the centre in half
    /// diagonals.
    double vignetting = 0.0;
    /// Every channel's gain against the first.
    std::vector<double> tint{1.0};
    double saturation = 1.0;
    double noise = 0.0;
    unsigned seed = 1;
};

/// The image's field: 900 x 600 pixels at 4 arcseconds, its centre near the nebula.
View image_view() {
    View view;
    view.width = 900;
    view.height = 600;
    view.solution =
        WorldCoordinates::from_pointing(offset(sky_centre, 0.0, 0.0), 900, 600, 4.0, 0.0, false);
    view.psf = 4.0;
    view.gain = 1.0;
    view.level = 0.1;
    view.gradient = {0.0, 0.02, -0.01, 0.015, 0.005, -0.008};
    view.saturation = 1.0;
    view.noise = 0.002;
    view.seed = 11;
    return view;
}

/// The reference's field: 1200 x 800 pixels at 12 arcseconds, turned by 23 degrees.
View reference_view() {
    View view;
    view.width = 1200;
    view.height = 800;
    view.solution = WorldCoordinates::from_pointing(offset(sky_centre, 0.1, 0.05), 1200, 800, 12.0,
                                                    23.0, false);
    view.psf = 13.0;
    view.gain = 0.6;
    view.level = 0.03;
    view.saturation = 0.8;
    view.noise = 0.0015;
    view.seed = 12;
    return view;
}

double scaled_coordinate(std::size_t position, std::size_t extent) {
    return 2.0 * (static_cast<double>(position) + 0.5) / static_cast<double>(extent) - 1.0;
}

/// The view's gradient at a pixel.
double gradient_at(const View& view, std::size_t x, std::size_t y) {
    const double u = scaled_coordinate(x, view.width);
    const double v = scaled_coordinate(y, view.height);
    const auto& g = view.gradient;
    return g[0] + g[1] * u + g[2] * v + g[3] * u * u + g[4] * u * v + g[5] * v * v;
}

/// Adds a round Gaussian of the peak and width in pixels at a pixel position.
void splat(std::vector<double>& plane, std::size_t width, std::size_t height,
           const starbench::PixelPosition& at, double peak, double sigma) {
    const double reach = 4.0 * sigma + 1.0;
    const double left = std::max(0.0, std::floor(at.x - reach));
    const double right = std::min(static_cast<double>(width), std::ceil(at.x + reach));
    const double top = std::max(0.0, std::floor(at.y - reach));
    const double bottom = std::min(static_cast<double>(height), std::ceil(at.y + reach));
    if (left >= right || top >= bottom) {
        return;
    }
    const double factor = -0.5 / (sigma * sigma);
    for (auto y = static_cast<std::size_t>(top); y < static_cast<std::size_t>(bottom); ++y) {
        const double dy = static_cast<double>(y) + 0.5 - at.y;
        for (auto x = static_cast<std::size_t>(left); x < static_cast<std::size_t>(right); ++x) {
            const double dx = static_cast<double>(x) + 0.5 - at.x;
            plane[y * width + x] += peak * std::exp(factor * (dx * dx + dy * dy));
        }
    }
}

/// The sky's light in the view (before gain, gradient and noise), in pixels.
std::vector<double> light(const Sky& sky, const View& view) {
    std::vector<double> plane(view.width * view.height, 0.0);
    const double scale = view.solution.pixel_scale();
    const auto add = [&](const Source& source, double peak, double sigma) {
        const auto at = view.solution.sky_to_pixel(source.at);
        if (at) {
            splat(plane, view.width, view.height, *at, peak, sigma / scale);
        }
    };
    for (const auto* list : {&sky.nebulae, &sky.clumps}) {
        for (const Source& source : *list) {
            const double sigma2 = source.sigma * source.sigma + view.psf * view.psf;
            add(source, source.peak * source.sigma * source.sigma / sigma2, std::sqrt(sigma2));
        }
    }
    for (const Source& star : sky.stars) {
        add(star, star.peak * 100.0 / (view.psf * view.psf), view.psf);
    }
    return plane;
}

/// The square of the distance of a pixel from the centre, in half diagonals.
double radius_squared(const View& view, std::size_t x, std::size_t y) {
    const double half_diagonal =
        0.5 * std::hypot(static_cast<double>(view.width), static_cast<double>(view.height));
    const double dx = (static_cast<double>(x) + 0.5 - 0.5 * static_cast<double>(view.width));
    const double dy = (static_cast<double>(y) + 0.5 - 0.5 * static_cast<double>(view.height));
    return (dx * dx + dy * dy) / (half_diagonal * half_diagonal);
}

/// The view's image of the sky: per channel gain * tint * light * vignetting + level + gradient
/// + noise, clipped at the saturation; its header holds the solution.
Image render(const Sky& sky, const View& view) {
    const std::vector<double> plane = light(sky, view);
    Image image(view.width, view.height, view.tint.size());
    for (std::size_t c = 0; c < view.tint.size(); ++c) {
        for (std::size_t y = 0; y < view.height; ++y) {
            for (std::size_t x = 0; x < view.width; ++x) {
                const std::size_t i = y * view.width + x;
                const double vignetted = 1.0 - view.vignetting * radius_squared(view, x, y);
                const double value =
                    view.gain * view.tint[c] * plane[i] * vignetted + view.level +
                    gradient_at(view, x, y) +
                    view.noise * starbench::test::gaussian_deviate(
                                     view.seed + 7919U * static_cast<unsigned>(c), i);
                image.plane(c)[i] = static_cast<float>(std::min(value, view.saturation));
            }
        }
    }
    starbench::write_world_coordinates(image.metadata(),
                                       view.header ? *view.header : view.solution);
    return image;
}

/// The default sky, the image and the reference, rendered once.
const Sky& default_sky() {
    static const Sky sky = make_sky(5);
    return sky;
}

const Image& default_image() {
    static const Image image = render(default_sky(), image_view());
    return image;
}

const Image& default_reference() {
    static const Image image = render(default_sky(), reference_view());
    return image;
}

/// A context whose images are those of the map, with the messages and cautions collected.
struct Run {
    std::map<std::string, Image> images;
    std::vector<std::string> messages;
    std::vector<std::string> cautions;
    /// The star catalogue, through which a survey's map is fetched; none by default.
    const starbench::StarCatalogue* catalogue = nullptr;

    ExecutionContext context() {
        ExecutionContext context;
        context.catalogue = catalogue;
        context.images = [this](std::string_view name) -> std::shared_ptr<const Image> {
            const auto found = images.find(std::string(name));
            if (found == images.end()) {
                throw ProcessError("no image " + std::string(name));
            }
            return std::make_shared<const Image>(found->second);
        };
        context.messages = [this](std::string_view text) { messages.emplace_back(text); };
        context.cautions = [this](std::string_view text) { cautions.emplace_back(text); };
        return context;
    }

    [[nodiscard]] bool said(std::string_view part) const {
        return std::any_of(messages.begin(), messages.end(), [&](const std::string& message) {
            return message.find(part) != std::string::npos;
        });
    }

    [[nodiscard]] bool cautioned(std::string_view part) const {
        return std::any_of(cautions.begin(), cautions.end(), [&](const std::string& caution) {
            return caution.find(part) != std::string::npos;
        });
    }
};

ParameterSet against(const std::string& reference) {
    ParameterSet set = removal().default_parameters();
    set.set("reference", reference);
    return set;
}

/// How far a background model is from the view's gradient: the largest and the root mean
/// square difference after their median offset, over the pixels where inside is set (all where
/// it is empty), as shares of the nebula's peak.
struct Departure {
    double largest = 0.0;
    double rms = 0.0;
};

Departure departure(const Image& model, const View& view, std::size_t channel = 0,
                    const std::vector<char>& inside = {}) {
    std::vector<double> differences;
    for (std::size_t y = 0; y < view.height; ++y) {
        for (std::size_t x = 0; x < view.width; ++x) {
            const std::size_t i = y * view.width + x;
            if (inside.empty() || inside[i] != 0) {
                differences.push_back(static_cast<double>(model.plane(channel)[i]) -
                                      gradient_at(view, x, y));
            }
        }
    }
    std::vector<double> sorted = differences;
    std::nth_element(sorted.begin(),
                     sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
    const double median = sorted[sorted.size() / 2];
    Departure result;
    double sum = 0.0;
    for (const double difference : differences) {
        result.largest = std::max(result.largest, std::abs(difference - median));
        sum += (difference - median) * (difference - median);
    }
    result.rms = std::sqrt(sum / static_cast<double>(differences.size()));
    const double peak = nebula_peak * view.gain * view.tint[channel];
    result.largest /= peak;
    result.rms /= peak;
    return result;
}

/// The background model the process fits against the reference.
Image fitted_background(const Image& image, ParameterSet set, Run& run) {
    set.set("result", std::string("background"));
    Image model = image;
    removal().apply(model, set, run.context());
    return model;
}

/// Gradient Removal's background model of the image alone.
Image image_only_background(const Image& image, const std::string& model) {
    ParameterSet set = image_only().default_parameters();
    set.set("model", model);
    set.set("result", std::string("background"));
    Image background = image;
    image_only().apply(background, set);
    return background;
}

/// The scales the report gives, channel after channel.
std::vector<double> reported_scales(const Run& run) {
    std::vector<double> scales;
    for (const std::string& message : run.messages) {
        const std::size_t at = message.find(": scale ");
        if (at == std::string::npos) {
            continue;
        }
        const std::size_t start = at + 8;
        const std::size_t end = message.find(' ', start);
        scales.push_back(starbench::detail::parse_real(message.substr(start, end - start))
                             .value_or(std::numeric_limits<double>::quiet_NaN()));
    }
    return scales;
}

/// The least and the largest scale over the image that the report of the vignetting part gives.
std::pair<double, double> reported_vignetting(const Run& run) {
    for (const std::string& message : run.messages) {
        const std::size_t at = message.find("Vignetting: the scale runs from ");
        if (at == std::string::npos) {
            continue;
        }
        const std::size_t start = at + 32;
        const std::size_t middle = message.find(" to ", start);
        const std::size_t end = message.find(' ', middle + 4);
        return {starbench::detail::parse_real(message.substr(start, middle - start)).value_or(0.0),
                starbench::detail::parse_real(message.substr(middle + 4, end - middle - 4))
                    .value_or(0.0)};
    }
    return {0.0, 0.0};
}

/// The pixels of the image that the reference covers.
std::vector<char> covered(const View& image, const View& reference) {
    std::vector<char> inside(image.width * image.height, 0);
    for (std::size_t y = 0; y < image.height; ++y) {
        for (std::size_t x = 0; x < image.width; ++x) {
            const auto there = reference.solution.sky_to_pixel(image.solution.pixel_to_sky(
                {static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5}));
            inside[y * image.width + x] =
                static_cast<char>(there && there->x >= 0.0 && there->y >= 0.0 &&
                                  there->x < static_cast<double>(reference.width) &&
                                  there->y < static_cast<double>(reference.height));
        }
    }
    return inside;
}

/// How far a corrected image is from gain * light * level_of_light + a constant, in blocks of
/// 30 x 30 pixels without saturated samples: the largest difference of the block means after
/// their median, as a share of the nebula's peak.
double flat_departure(const Image& corrected, const Image& original, const View& view,
                      const std::vector<double>& sky_light, double level_of_light) {
    constexpr std::size_t block = 30;
    std::vector<double> differences;
    for (std::size_t by = 0; by + block <= view.height; by += block) {
        for (std::size_t bx = 0; bx + block <= view.width; bx += block) {
            double sum = 0.0;
            bool saturated = false;
            for (std::size_t y = by; y < by + block; ++y) {
                for (std::size_t x = bx; x < bx + block; ++x) {
                    const std::size_t i = y * view.width + x;
                    saturated =
                        saturated || static_cast<double>(original.plane(0)[i]) >= view.saturation;
                    sum += static_cast<double>(corrected.plane(0)[i]) -
                           view.gain * level_of_light * sky_light[i];
                }
            }
            if (!saturated) {
                differences.push_back(sum / static_cast<double>(block * block));
            }
        }
    }
    std::vector<double> sorted = differences;
    std::nth_element(sorted.begin(),
                     sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
    const double median = sorted[sorted.size() / 2];
    double largest = 0.0;
    for (const double difference : differences) {
        largest = std::max(largest, std::abs(difference - median));
    }
    return largest / (nebula_peak * view.gain);
}

/// Whether two images have the same size and bit-identical samples, whatever their headers.
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return starbench::test::identical(x, y);
}

// --- The H-alpha all-sky map as the reference ---

/// The sky of the survey scene: the default sky with its nebula widened to 0.67 degrees (sigma).
const Sky& survey_scene_sky() {
    static const Sky sky = [] {
        Sky made = make_sky(5);
        made.nebulae.front().sigma = 2400.0;
        return made;
    }();
    return sky;
}

/// The map of a sky: its nebulae and clumps without stars at a resolution of 6 arcminutes, in
/// rayleighs, 1000 for each unit of the sky's light, on a glow of 3.
double survey_map(const Sky& sky, const SkyPosition& at) {
    const double beam = 360.0 / 2.3548;
    const double cosine = std::cos(at.dec * std::numbers::pi / 180.0);
    double value = 3.0;
    for (const auto* list : {&sky.nebulae, &sky.clumps}) {
        for (const Source& source : *list) {
            const double spread2 = source.sigma * source.sigma + beam * beam;
            const double reach = 5.0 * std::sqrt(spread2) / 3600.0;
            if (std::abs(source.at.dec - at.dec) > reach ||
                std::abs(source.at.ra - at.ra) * cosine > reach) {
                continue;
            }
            const double distance = starbench::angular_distance(at, source.at) * 3600.0;
            value += 1000.0 * source.peak * source.sigma * source.sigma / spread2 *
                     std::exp(-0.5 * distance * distance / spread2);
        }
    }
    return value;
}

double scene_map(const SkyPosition& at) { return survey_map(survey_scene_sky(), at); }

/// The image of the survey scene: 900 x 600 pixels at 18 arcseconds, turned by 10 degrees.
View survey_view() {
    View view;
    view.width = 900;
    view.height = 600;
    view.solution = WorldCoordinates::from_pointing(sky_centre, 900, 600, 18.0, 10.0, false);
    view.psf = 20.0;
    view.gain = 1.0;
    view.level = 0.1;
    view.gradient = {0.0, 0.02, -0.01, 0.015, 0.005, -0.008};
    view.saturation = 1.0;
    view.noise = 0.002;
    view.seed = 21;
    return view;
}

/// The image of the survey scene through an H-alpha filter.
const Image& survey_image() {
    static const Image image = [] {
        Image made = render(survey_scene_sky(), survey_view());
        made.metadata().keywords.push_back({"FILTER", std::string("Ha"), ""});
        return made;
    }();
    return image;
}

ParameterSet against_survey() {
    ParameterSet set = removal().default_parameters();
    set.set("reference_source", std::string("halpha_survey"));
    return set;
}

/// The star catalogue with the fake hips2fits of a sky and a cache folder of its own.
struct SurveyAccess {
    explicit SurveyAccess(
        const char* name, starbench::test::SurveySky sky = scene_map,
        starbench::test::FakeSurvey::Mode mode = starbench::test::FakeSurvey::Mode::answer)
        : cache(starbench::test::fresh_directory(name)),
          fake(std::make_shared<starbench::test::FakeSurvey>(std::move(sky), mode)) {
        starbench::CatalogueSettings settings;
        settings.cache_folder = cache;
        settings.transport = fake;
        catalogue = starbench::open_star_catalogue(std::move(settings));
    }

    std::filesystem::path cache;
    std::shared_ptr<starbench::test::FakeSurvey> fake;
    std::unique_ptr<starbench::StarCatalogue> catalogue;
};

} // namespace

TEST_CASE("reference_gradient_removal keeps a large nebula that the image-only models remove",
          "[reference_gradient_removal]") {
    Run run;
    run.images.emplace("Wide", default_reference());
    const Image model = fitted_background(default_image(), against("Wide"), run);
    const Departure own = departure(model, image_view());
    const Departure flexible =
        departure(image_only_background(default_image(), "flexible"), image_view());
    const Departure polynomial =
        departure(image_only_background(default_image(), "polynomial"), image_view());
    CAPTURE(own.largest, own.rms, flexible.largest, flexible.rms, polynomial.largest,
            polynomial.rms, run.messages, run.cautions);
    // Against the gradient that was added, as shares of the nebula's peak: the image-only
    // models take half the nebula or more for gradient.
    CHECK(own.largest < 0.08);
    CHECK(own.rms < 0.02);
    CHECK(flexible.largest > 0.5);
    CHECK(polynomial.largest > 0.5);
    CHECK(flexible.rms > 10.0 * own.rms);
    CHECK(polynomial.rms > 10.0 * own.rms);
    // The image's gain over the reference's is 1 / 0.6.
    const std::vector<double> scales = reported_scales(run);
    REQUIRE(scales.size() == 1);
    CHECK_THAT(scales[0], WithinAbs(1.0 / 0.6, 0.05));
    CHECK(run.said("covers 100 % of the image, its field is 4 times as wide"));
    CHECK(run.said("a plane was removed from it first"));
    CHECK(run.said("lie on the reference's stars"));
    CHECK(run.said("largest correction"));
    CHECK(run.cautions.empty());

    // The corrected image is the image less the model and plus the level kept: the same
    // difference everywhere, within the rounding of floats.
    Run again;
    again.images.emplace("Wide", default_reference());
    Image corrected = default_image();
    removal().apply(corrected, against("Wide"), again.context());
    double least = std::numeric_limits<double>::infinity();
    double most = -least;
    for (std::size_t i = 0; i < corrected.plane_size(); ++i) {
        const double level = static_cast<double>(corrected.plane(0)[i]) -
                             static_cast<double>(default_image().plane(0)[i]) +
                             static_cast<double>(model.plane(0)[i]);
        least = std::min(least, level);
        most = std::max(most, level);
    }
    CHECK(most - least < 1e-6);
    CHECK(least > 0.0);
    CHECK(run.messages == again.messages);
}

TEST_CASE("reference_gradient_removal does not take stars or saturated cores for gradient",
          "[reference_gradient_removal]") {
    // Bright stars burnt out in the reference, the image without any saturation; and the
    // other way round, the image's cores cut at a quarter.
    for (const int variant : {0, 1}) {
        CAPTURE(variant);
        View image = image_view();
        View reference = reference_view();
        if (variant == 0) {
            image.saturation = 1e6;
            reference.saturation = 0.15;
        } else {
            image.saturation = 0.25;
        }
        Run run;
        run.images.emplace("Wide", render(default_sky(), reference));
        const Image rendered = render(default_sky(), image);
        const Departure own = departure(fitted_background(rendered, against("Wide"), run), image);
        CAPTURE(own.largest, own.rms, run.messages, run.cautions);
        CHECK(own.largest < 0.1);
        CHECK(own.rms < 0.03);
        CHECK_THAT(reported_scales(run).at(0), WithinAbs(1.0 / 0.6, 0.06));
    }
}

TEST_CASE("reference_gradient_removal fits where the reference covers part of the image",
          "[reference_gradient_removal]") {
    // Moved west by 1.9 degrees, the reference covers the eastern 60 % of the image.
    View reference = reference_view();
    reference.solution =
        WorldCoordinates::from_pointing(offset(sky_centre, 1.9, 0.0), 1200, 800, 12.0, 0.0, false);
    Run run;
    run.images.emplace("Wide", render(default_sky(), reference));
    const Image model = fitted_background(default_image(), against("Wide"), run);
    const std::vector<char> inside = covered(image_view(), reference);
    const Departure own = departure(model, image_view(), 0, inside);
    CAPTURE(own.largest, own.rms, run.messages, run.cautions);
    CHECK(run.said("covers 6"));
    CHECK(run.cautioned("beyond it the model is continued smoothly"));
    CHECK(own.largest < 0.08);
    CHECK(own.rms < 0.025);

    // At 15 % it stops.
    reference.solution =
        WorldCoordinates::from_pointing(offset(sky_centre, 2.35, 0.0), 1200, 800, 12.0, 0.0, false);
    Run little;
    little.images.emplace("Wide", render(default_sky(), reference));
    Image image = default_image();
    CHECK_THROWS_WITH(removal().apply(image, against("Wide"), little.context()),
                      ContainsSubstring("covers only 1") &&
                          ContainsSubstring("at least a quarter is needed"));
    CHECK(same_samples(image, default_image()));
}

TEST_CASE("reference_gradient_removal excludes the right and bottom edges from coverage",
          "[reference_gradient_removal]") {
    Image image(660, 660, 1);
    Image reference(330, 330, 1);
    const auto solution = WorldCoordinates::from_pointing({0.0, 0.0}, 660, 660, 4.0, 0.0, false);
    // The top left quarter ends on the middle row and column of the 33 by 33 grid.
    // Only 16 by 16 points can be sampled, just under a quarter.
    starbench::write_world_coordinates(image.metadata(), solution);
    starbench::write_world_coordinates(reference.metadata(), solution);
    Run run;
    run.images.emplace("Quarter", reference);
    CHECK_THROWS_WITH(removal().apply(image, against("Quarter"), run.context()),
                      ContainsSubstring("covers only 24 %"));
}

TEST_CASE("reference_gradient_removal takes a mirrored reference whose solution says so",
          "[reference_gradient_removal]") {
    View reference = reference_view();
    reference.solution =
        WorldCoordinates::from_pointing(offset(sky_centre, 0.1, 0.05), 1200, 800, 12.0, 23.0, true);
    Run run;
    run.images.emplace("Wide", render(default_sky(), reference));
    const Departure own =
        departure(fitted_background(default_image(), against("Wide"), run), image_view());
    CAPTURE(own.largest, own.rms, run.messages);
    CHECK(own.largest < 0.08);

    // Mirrored after it was solved: the solution says it is not.
    reference.header = WorldCoordinates::from_pointing(offset(sky_centre, 0.1, 0.05), 1200, 800,
                                                       12.0, 23.0, false);
    Run flipped;
    flipped.images.emplace("Wide", render(default_sky(), reference));
    Image image = default_image();
    CHECK_THROWS_WITH(removal().apply(image, against("Wide"), flipped.context()),
                      ContainsSubstring("do not lie on the image's stars") &&
                          ContainsSubstring("mirrored"));
    CHECK(same_samples(image, default_image()));
}

TEST_CASE("reference_gradient_removal refuses references that do not show the image's sky",
          "[reference_gradient_removal]") {
    Image image = default_image();
    const auto refused = [&](const Image& reference, const std::string& part) {
        Run run;
        run.images.emplace("Wide", reference);
        CHECK_THROWS_WITH(removal().apply(image, against("Wide"), run.context()),
                          ContainsSubstring(part));
        CHECK(same_samples(image, default_image()));
    };
    // Ten degrees away.
    View far = reference_view();
    far.solution =
        WorldCoordinates::from_pointing(offset(sky_centre, 10.0, 0.0), 1200, 800, 12.0, 0.0, false);
    refused(render(default_sky(), far), "does not overlap the image");
    // Another sky where the solution says this one is.
    refused(render(make_sky(77), reference_view()), "do not lie on the image's stars");
    // No solution.
    Image unsolved = default_reference();
    starbench::remove_world_coordinates(unsolved.metadata());
    refused(unsolved, "the reference Wide has no astrometric solution");
    // A reference of fewer than 64 working pixels across the image.
    View coarse = reference_view();
    coarse.width = 100;
    coarse.height = 70;
    coarse.solution =
        WorldCoordinates::from_pointing(offset(sky_centre, 0.0, 0.0), 100, 70, 150.0, 0.0, false);
    refused(render(default_sky(), coarse), "and at least 64 are needed");
    // The image unsolved.
    Run run;
    run.images.emplace("Wide", default_reference());
    Image bare = default_image();
    starbench::remove_world_coordinates(bare.metadata());
    CHECK_THROWS_WITH(removal().apply(bare, against("Wide"), run.context()),
                      ContainsSubstring("the image has no astrometric solution"));
    // No reference chosen, and no images given.
    CHECK_THROWS_WITH(removal().apply(bare, removal().default_parameters(), run.context()),
                      ContainsSubstring("choose the reference image"));
    CHECK_THROWS_WITH(removal().apply(image, against("Wide")),
                      ContainsSubstring("no images were given"));
}

TEST_CASE("reference_gradient_removal keeps the reference's own gradient small",
          "[reference_gradient_removal]") {
    // The reference has its own gradient: a slope of 0.02 and a dome of 0.02 across its field
    // (in its own units). Its field is 4 times as wide as the image's, so the slope reaches the
    // image with a quarter of its size and the dome with a sixteenth, both times 1 / 0.6.
    View reference = reference_view();
    reference.gradient = {0.0, 0.01, 0.004, -0.02, 0.0, -0.02};
    Run run;
    run.images.emplace("Wide", render(default_sky(), reference));
    ParameterSet set = against("Wide");
    set.set("reference_gradient", std::string("none"));
    const Departure kept = departure(fitted_background(default_image(), set, run), image_view());
    set.set("reference_gradient", std::string("automatic"));
    const Departure plane = departure(fitted_background(default_image(), set, run), image_view());
    set.set("reference_gradient", std::string("curved"));
    const Departure curved = departure(fitted_background(default_image(), set, run), image_view());
    // What of the reference's gradient lies over the image, in the image's units (times the
    // scale 1 / 0.6), as the share of the nebula's peak that departure gives: all of it, and
    // the part of second degree, which removing a plane leaves.
    const auto over_image = [&](bool second_degree_only) {
        const View image = image_view();
        std::vector<double> values;
        for (std::size_t y = 0; y < image.height; y += 4) {
            for (std::size_t x = 0; x < image.width; x += 4) {
                const auto there = reference.solution.sky_to_pixel(image.solution.pixel_to_sky(
                    {static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5}));
                const double u = 2.0 * there->x / static_cast<double>(reference.width) - 1.0;
                const double v = 2.0 * there->y / static_cast<double>(reference.height) - 1.0;
                const auto& g = reference.gradient;
                double value = g[3] * u * u + g[4] * u * v + g[5] * v * v;
                if (!second_degree_only) {
                    value += g[1] * u + g[2] * v;
                }
                values.push_back(value / 0.6);
            }
        }
        std::vector<double> sorted = values;
        std::nth_element(sorted.begin(),
                         sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2),
                         sorted.end());
        const double median = sorted[sorted.size() / 2];
        double largest = 0.0;
        for (const double value : values) {
            largest = std::max(largest, std::abs(value - median));
        }
        return largest / nebula_peak;
    };
    const double all = over_image(false);
    const double dome = over_image(true);
    CAPTURE(kept.largest, kept.rms, plane.largest, plane.rms, curved.largest, curved.rms, all, dome,
            run.messages);
    // Left as it is, the reference's gradient over the image comes in whole: its slope with a
    // quarter of its size across the reference, its dome with about a sixteenth.
    CHECK(all > 0.3);
    CHECK_THAT(kept.largest, WithinAbs(all, 0.1));
    // A plane removed over the whole reference leaves the dome's part over the image, and no
    // more; a curved surface removes most of that too.
    CHECK(plane.largest < dome + 0.08);
    CHECK(curved.largest < 0.08);
}

TEST_CASE("reference_gradient_removal divides out vignetting with the vignetting part",
          "[reference_gradient_removal]") {
    // The image's light falls to 70 % in the corners; the gradient is added on top. The
    // vignetting part is fixed by how the structures both show grow fainter towards the corners,
    // so this sky has three times as many clumps.
    static const Sky sky = make_sky(5, true, 3600);
    View image = image_view();
    image.vignetting = 0.3;
    const Image rendered = render(sky, image);
    const Image reference = render(sky, reference_view());
    const std::vector<double> sky_light = light(sky, image);
    double mean_vignetting = 0.0;
    for (std::size_t y = 0; y < image.height; ++y) {
        for (std::size_t x = 0; x < image.width; ++x) {
            mean_vignetting += 1.0 - image.vignetting * radius_squared(image, x, y);
        }
    }
    mean_vignetting /= static_cast<double>(image.width * image.height);

    Run run;
    run.images.emplace("Wide", reference);
    Image additive = rendered;
    removal().apply(additive, against("Wide"), run.context());
    ParameterSet set = against("Wide");
    set.set("vignetting", true);
    Run divide;
    divide.images.emplace("Wide", reference);
    Image divided = rendered;
    removal().apply(divided, set, divide.context());
    // Against the sky's light at the mean vignetting, as the division leaves it.
    const double without = flat_departure(additive, rendered, image, sky_light, mean_vignetting);
    const double with = flat_departure(divided, rendered, image, sky_light, mean_vignetting);
    const auto [least, most] = reported_vignetting(divide);
    CAPTURE(without, with, least, most, mean_vignetting, divide.messages);
    CHECK(with < 0.08);
    CHECK(without > 1.5 * with);
    // From 0.7 / 0.9 in the corners to 1 / 0.9 in the centre, within a few per cent: the fall
    // comes from the structures alone, and the nebula in the middle of this field weighs on it.
    CHECK_THAT(least, WithinAbs(0.7 / mean_vignetting, 0.05));
    CHECK_THAT(most, WithinAbs(1.0 / mean_vignetting, 0.05));

    // Without vignetting in the image, the part finds less than a tenth of a fall.
    Run flat;
    flat.images.emplace("Wide", reference);
    Image plain = render(sky, image_view());
    removal().apply(plain, set, flat.context());
    const auto [flat_least, flat_most] = reported_vignetting(flat);
    CAPTURE(flat_least, flat_most, flat.messages);
    CHECK(flat_least > 0.93);
    CHECK(flat_most < 1.05);
    CHECK(flat_most - flat_least < 0.1);

    // With the image set to zero, the fit still succeeds but every scale coefficient is zero.
    Image dark = rendered;
    std::fill(dark.samples().begin(), dark.samples().end(), 0.0F);
    CHECK_THROWS_WITH(removal().settle(dark, set, flat.context()), ContainsSubstring("mean scale"));
}

TEST_CASE("reference_gradient_removal fits colour images and grey references for them",
          "[reference_gradient_removal]") {
    View image = image_view();
    image.tint = {1.0, 0.75, 0.5};
    const Image colour = render(default_sky(), image);
    View reference = reference_view();
    reference.tint = {1.0, 0.8, 0.6};
    // A third of the default reference's noise: with all of it, the fainter channels' scales
    // come out up to a tenth too high (docs/processes/reference_gradient_removal.md), more than
    // the 0.06 that tells the channels' own scales apart here.
    reference.noise = 0.0005;
    const Image colour_reference = render(default_sky(), reference);

    // A colour reference: channel to channel, the scale of each its own.
    Run matching;
    matching.images.emplace("Wide", colour_reference);
    const Image model = fitted_background(colour, against("Wide"), matching);
    const std::vector<double> scales = reported_scales(matching);
    REQUIRE(scales.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c, matching.messages);
        CHECK(departure(model, image, c).largest < 0.1);
        CHECK_THAT(scales[c], WithinAbs(image.tint[c] / (0.6 * reference.tint[c]), 0.06));
    }
    CHECK_FALSE(matching.cautioned("grey reference"));

    // A grey reference for every channel: the nebulae here have one colour, so the scale of
    // each channel takes it; the console says what that assumes.
    Run grey;
    grey.images.emplace("Wide", default_reference());
    const Image grey_model = fitted_background(colour, against("Wide"), grey);
    const std::vector<double> grey_scales = reported_scales(grey);
    REQUIRE(grey_scales.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c, grey.messages);
        // The default reference's noise: the fainter channels' scales a few per cent high.
        CHECK(departure(grey_model, image, c).largest < 0.15);
        CHECK_THAT(grey_scales[c], WithinAbs(image.tint[c] / 0.6, 0.06));
    }
    CHECK(grey.cautioned("one grey reference serves all three channels"));

    // One channel of the colour reference, and its luminance, for a grey image.
    for (const char* channel : {"green", "luminance", "matching"}) {
        CAPTURE(channel);
        Run one;
        one.images.emplace("Wide", colour_reference);
        ParameterSet set = against("Wide");
        set.set("reference_channel", std::string(channel));
        const Departure own = departure(fitted_background(default_image(), set, one), image_view());
        CAPTURE(own.largest, one.messages);
        CHECK(own.largest < 0.1);
    }

    // A channel a grey reference does not have.
    ParameterSet red = against("Wide");
    red.set("reference_channel", std::string("red"));
    Run missing;
    missing.images.emplace("Wide", default_reference());
    Image refused = default_image();
    CHECK_THROWS_WITH(removal().apply(refused, red, missing.context()),
                      ContainsSubstring("so it has no red channel"));
}

TEST_CASE("reference_gradient_removal takes a given scale and the flux factors of the headers",
          "[reference_gradient_removal]") {
    ParameterSet set = against("Wide");
    set.set("reference_scale", std::string("given"));
    set.set("given_scales", std::string("1.6667"));
    Run given;
    given.images.emplace("Wide", default_reference());
    const Departure own = departure(fitted_background(default_image(), set, given), image_view());
    CAPTURE(own.largest, given.messages);
    CHECK(own.largest < 0.08);
    CHECK(given.said("scale 1.667 from Given scales"));

    // Flux factors in both headers are said beside the fitted scale.
    Image image = default_image();
    Image reference = default_reference();
    // The reference's unit stands for 15 times the light of the image's summed over a star, and
    // its pixels have 9 times the area: 15 / 9 of the image's unit per unit of surface brightness.
    const auto calibrated = [](Image& target, double zero_point) {
        starbench::FluxScale scale;
        scale.channels.resize(target.channels());
        for (starbench::FluxChannelScale& channel : scale.channels) {
            channel.zero_point = zero_point;
        }
        scale.pixel_scale = read_world_coordinates(target.metadata()).solution->pixel_scale();
        write_flux_scale(target.metadata(), scale);
    };
    const double area =
        std::pow(read_world_coordinates(reference.metadata()).solution->pixel_scale() /
                     read_world_coordinates(image.metadata()).solution->pixel_scale(),
                 2.0);
    calibrated(image, 20.0);
    calibrated(reference, 20.0 - 2.5 * std::log10(1.6667 * area));
    Run headers;
    headers.images.emplace("Wide", reference);
    removal().apply(image, against("Wide"), headers.context());
    CAPTURE(headers.messages);
    CHECK(headers.said("the headers' flux factors give a scale of 1.667"));

    // A wrong number of scales, and a given scale with the vignetting part.
    set.set("given_scales", std::string("1; 2"));
    CHECK_THROWS_WITH(removal().apply(image, set, headers.context()),
                      ContainsSubstring("Given scales holds 2 scales"));
    set.set("given_scales", std::string("one"));
    CHECK(removal().check(set).has_value());
    set.set("given_scales", std::string("1.6"));
    set.set("vignetting", true);
    CHECK(removal().check(set).has_value());
}

TEST_CASE("reference_gradient_removal names what helps where the structures do not fix the scale",
          "[reference_gradient_removal]") {
    // A nebula much larger than the gradient scale and no clumps: nothing of the size the
    // vignetting part is fitted on.
    Sky sky = make_sky(5, true, 0);
    sky.nebulae[0].peak = 1.0;
    sky.nebulae[0].sigma = 4000.0;
    View view = image_view();
    view.noise = 0.0015;
    Image image = render(sky, view);
    Image reference = render(sky, reference_view());
    ParameterSet set = against("Wide");
    set.set("vignetting", true);
    const auto refusal = [&] {
        Run run;
        run.images.emplace("Wide", reference);
        Image target = image;
        try {
            removal().apply(target, set, run.context());
        } catch (const ProcessError& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    const auto calibrated = [](Image& target) {
        starbench::FluxScale scale;
        scale.channels.resize(1);
        scale.channels[0].zero_point = 20.0;
        scale.pixel_scale = read_world_coordinates(target.metadata()).solution->pixel_scale();
        write_flux_scale(target.metadata(), scale);
    };
    for (const bool factors : {false, true}) {
        CAPTURE(factors);
        if (factors) {
            calibrated(image);
            calibrated(reference);
        }
        const std::string message = refusal();
        CAPTURE(message);
        CHECK_THAT(message, ContainsSubstring("do not fix the scale of the image"));
        // A given scale is refused with the vignetting part, and flux factors do not replace it.
        CHECK_THAT(message, !ContainsSubstring("Reference scale: Given") &&
                                !ContainsSubstring("hold no flux factors"));
        CHECK_THAT(message, ContainsSubstring("raise Gradient scale, or switch Vignetting part "
                                              "off"));
    }
}

TEST_CASE("reference_gradient_removal takes no scale for certain that noise alone gives",
          "[reference_gradient_removal]") {
    // With the noise of the reference taken off, the matrix of the fit is not positive definite
    // where the structures lie below this noise, and the scale has no error.
    const auto calibrated = [](Image target) {
        starbench::FluxScale scale;
        scale.channels.resize(1);
        scale.channels[0].zero_point = 20.0;
        scale.pixel_scale = read_world_coordinates(target.metadata()).solution->pixel_scale();
        write_flux_scale(target.metadata(), scale);
        return target;
    };
    View view = reference_view();
    view.noise = 0.005;
    ParameterSet set = against("Wide");
    set.set("result", std::string("background"));
    const auto apply = [&](Image& target, const Image& reference, Run& run) {
        run.images.emplace("Wide", reference);
        try {
            removal().apply(target, set, run.context());
        } catch (const ProcessError& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    SECTION("an even sky needs no scale") {
        const Sky empty;
        const Image image = render(empty, image_view());
        for (view.seed = 1; view.seed < 5; ++view.seed) {
            CAPTURE(view.seed);
            const Image reference = render(empty, view);
            set.set("vignetting", false);
            Image model = image;
            Run run;
            CHECK(apply(model, reference, run).empty());
            CAPTURE(run.messages);
            CHECK(run.said("without a measurable error"));
            CHECK(run.said("too faintly here for the scale to matter"));
            CHECK(departure(model, image_view()).largest < 0.06);
            // The image is divided by the vignetting part, so there it does.
            set.set("vignetting", true);
            Image target = image;
            Run vignetting;
            CHECK_FALSE(apply(target, reference, vignetting).empty());
        }
    }
    SECTION("a smooth nebula does") {
        const Sky sky = make_sky(5, true, 0);
        const Image image = render(sky, image_view());
        for (view.seed = 1; view.seed < 5; ++view.seed) {
            CAPTURE(view.seed);
            const Image reference = render(sky, view);
            Image target = image;
            Run run;
            const std::string refusal = apply(target, reference, run);
            CHECK_THAT(refusal, ContainsSubstring("do not fix the scale of the image"));
            CHECK_THAT(refusal, ContainsSubstring("without a measurable error"));
            // Flux factors in the headers take its place.
            target = calibrated(image);
            Run factors;
            CHECK(apply(target, calibrated(reference), factors).empty());
            CHECK(factors.said("from the flux factors of the headers"));
        }
    }
}

TEST_CASE("reference_gradient_removal settles its model, which corrects without the reference",
          "[reference_gradient_removal][document]") {
    Run run;
    run.images.emplace("Wide", default_reference());
    const Image& image = default_image();
    Image fitted = image;
    removal().apply(fitted, against("Wide"), run.context());

    // Settled: the model in the parameters, which read no image and give the same pixels.
    const starbench::Settlement settled = removal().settle(image, against("Wide"), run.context());
    const ParameterSet& recorded = settled.parameters;
    CHECK(recorded.choice("model") == "given");
    CHECK(recorded.text("reference") == "Wide");
    CHECK_FALSE(removal().needs_images(recorded));
    CHECK(recorded.text("given_model").starts_with("model 900 600 16 11 1 additive\nchannel "));
    CHECK(recorded.text("given_model").size() < 32000);
    Image replayed = image;
    removal().apply(replayed, recorded);
    CHECK(same_samples(replayed, fitted));
    // On an image of another size it is refused.
    Image other(450, 300, 1);
    CHECK_THROWS_WITH(removal().apply(other, recorded),
                      ContainsSubstring("was fitted to an image of 900 x 600 pixels"));
    // A text that is not a model is refused.
    ParameterSet broken = recorded;
    broken.set("given_model", std::string("model 900 600 16 11 1 additive\nchannel 0.1\n1 2 3"));
    CHECK_THAT(removal().check(broken).value_or(""), ContainsSubstring("needs 176 values"));

    // In a document: the step holds the settled model and is computed again without the
    // reference on undo and redo, and replayed on another document.
    const std::size_t bytes = image.samples().size() * sizeof(float);
    starbench::HistorySettings history;
    history.memory_budget = bytes;
    history.recompute_limit = 1000.0;
    starbench::HistoryStorage storage(history);
    starbench::Document document(image, storage);
    Run in_document;
    in_document.images.emplace("Wide", default_reference());
    document.apply(removal(), against("Wide"), in_document.context());
    const Image after = *document.layer_at(0).pixels();
    CHECK(same_samples(after, fitted));
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    CHECK(sequence.steps[0].parameter_set(removal()).text("given_model") ==
          recorded.text("given_model"));
    const ParameterSet invert = starbench::find_process("invert")->default_parameters();
    document.apply(*starbench::find_process("invert"), invert);
    storage.wait_until_idle();
    CHECK(document.state_info(1).location == starbench::StateLocation::recomputed);
    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), after));
    document.redo();
    starbench::Document another(image);
    another.replay(sequence);
    CHECK(same_samples(*another.layer_at(0).pixels(), after));
}

TEST_CASE("reference_gradient_removal keeps its model as an image and as a correction layer",
          "[reference_gradient_removal][document]") {
    Run run;
    run.images.emplace("Wide", default_reference());
    const Image& image = default_image();
    Image corrected = image;
    removal().apply(corrected, against("Wide"), run.context());
    const Image background = fitted_background(image, against("Wide"), run);

    starbench::Document kept(image);
    const auto model = kept.apply_keeping_model(
        removal(), against("Wide"), starbench::ModelKept::separate_image, run.context());
    REQUIRE(model.has_value());
    CHECK(same_samples(*model, background));
    CHECK(same_samples(*kept.render(), corrected));

    // As a layer: the correction with the blend mode Subtract gives the corrected image, and
    // the step holds the settled model.
    starbench::Document layered(image);
    (void)layered.apply_keeping_model(removal(), against("Wide"), starbench::ModelKept::layer,
                                      run.context());
    REQUIRE(layered.layer_count() == 2);
    CHECK(layered.layer_at(1).name() == "Background");
    CHECK(layered.layer_at(1).blend_mode() == starbench::BlendMode::subtract);
    CHECK(same_samples(*layered.render(), corrected));
    const starbench::ProcessSequence sequence = layered.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    CHECK(sequence.steps[0].parameter_set(removal()).choice("model") == "given");
    starbench::Document replayed(image);
    replayed.replay(sequence);
    CHECK(same_samples(*replayed.render(), corrected));

    // The vignetting part keeps no layer.
    ParameterSet set = against("Wide");
    set.set("vignetting", true);
    CHECK_FALSE(removal().fitted_model(set).has_value());
    set.set("result", std::string("correction"));
    CHECK(removal().check(set).has_value());
}

TEST_CASE("reference_gradient_removal does not depend on the number of threads and stops when "
          "cancelled",
          "[reference_gradient_removal]") {
    Run run;
    run.images.emplace("Wide", default_reference());
    Image first = default_image();
    ExecutionContext one = run.context();
    one.thread_limit = 1;
    removal().apply(first, against("Wide"), one);
    for (const unsigned threads : {3U, 0U}) {
        CAPTURE(threads);
        Image again = default_image();
        ExecutionContext context = run.context();
        context.thread_limit = threads;
        removal().apply(again, against("Wide"), context);
        CHECK(same_samples(again, first));
    }
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled = run.context();
    cancelled.cancel = &cancel;
    Image image = default_image();
    CHECK_THROWS_AS(removal().apply(image, against("Wide"), cancelled),
                    starbench::ProcessCancelled);
    CHECK(same_samples(image, default_image()));
}

TEST_CASE("reference_gradient_removal against the H-alpha all-sky map keeps large emission that "
          "the image-only models remove",
          "[reference_gradient_removal][survey]") {
    SurveyAccess access("survey_reference_comparison");
    Run run;
    run.catalogue = access.catalogue.get();
    const Image model = fitted_background(survey_image(), against_survey(), run);
    const Departure own = departure(model, survey_view());
    const Departure flexible =
        departure(image_only_background(survey_image(), "flexible"), survey_view());
    const Departure polynomial =
        departure(image_only_background(survey_image(), "polynomial"), survey_view());
    CAPTURE(own.largest, own.rms, flexible.largest, flexible.rms, polynomial.largest,
            polynomial.rms, run.messages, run.cautions);
    CHECK(own.largest < 0.08);
    CHECK(own.rms < 0.025);
    CHECK(flexible.rms > 10.0 * own.rms);
    CHECK(polynomial.rms > 8.0 * own.rms);
    CHECK(flexible.largest > 0.5);
    CHECK(polynomial.largest > 0.4);
    // The image's light over the map's rayleighs is 1/1000.
    const std::vector<double> scales = reported_scales(run);
    REQUIRE(scales.size() == 1);
    CHECK_THAT(scales[0], WithinAbs(0.001, 0.0001));
    // What was sent and what the map resolves; its stars confirm nothing.
    REQUIRE(access.fake->urls().size() == 1);
    CHECK(run.said("Gradient Removal by Reference: Asking hips2fits at the CDS "
                   "(alasky.cds.unistra.fr) for the H-alpha all-sky map of Finkbeiner (2003) "
                   "(CDS/P/Finkbeiner): sent are the centre of the field"));
    CHECK(run.said("kB, kept in the cache."));
    CHECK(run.said("in samples 10 times as large as its pixels; it was taken as it is"));
    CHECK(run.said("states a resolution of 6' (BMAJ)"));
    CHECK(run.said("has its stars removed"));
    CHECK(run.cautions.empty());

    // The second time the map comes from the cache.
    Run again;
    again.catalogue = access.catalogue.get();
    const Image second = fitted_background(survey_image(), against_survey(), again);
    CHECK(same_samples(second, model));
    CHECK(access.fake->urls().size() == 1);
    CHECK(again.said("from the cache; nothing was sent."));
}

TEST_CASE("reference_gradient_removal fits the H-alpha all-sky map as it fits the same data "
          "given as an image",
          "[reference_gradient_removal][survey]") {
    SurveyAccess access("survey_reference_as_image");
    Run run;
    run.catalogue = access.catalogue.get();
    const starbench::Settlement settled =
        removal().settle(survey_image(), against_survey(), run.context());
    // The cutout as it came, with the resolution the process states for it, as an open image.
    const auto solution = starbench::read_world_coordinates(survey_image().metadata()).solution;
    REQUIRE(solution);
    const auto request =
        starbench::survey_cutout_request(*starbench::find_sky_survey("halpha_survey"), *solution,
                                         survey_image().width(), survey_image().height());
    Image cutout = access.catalogue->survey_cutout(request).image;
    starbench::write_beam(cutout.metadata(), 360.0);
    Run as_image;
    as_image.images.emplace("Cutout", cutout);
    ParameterSet set = against("Cutout");
    set.set("reference_gradient", std::string("none"));
    const starbench::Settlement given = removal().settle(survey_image(), set, as_image.context());
    CAPTURE(as_image.messages, as_image.cautions);
    CHECK(settled.parameters.text("given_model") == given.parameters.text("given_model"));
    CHECK(reported_scales(run) == reported_scales(as_image));
}

TEST_CASE("reference_gradient_removal settles the map's model, which replays without the "
          "network and the cache",
          "[reference_gradient_removal][survey][document]") {
    SurveyAccess access("survey_reference_settle");
    Run run;
    run.catalogue = access.catalogue.get();
    const Image& image = survey_image();
    CHECK(removal().needs_catalogue(against_survey()));
    CHECK_FALSE(removal().needs_images(against_survey()));
    const starbench::Settlement settled = removal().settle(image, against_survey(), run.context());
    const ParameterSet& recorded = settled.parameters;
    CHECK(recorded.choice("model") == "given");
    CHECK(recorded.choice("reference_source") == "halpha_survey");
    CHECK_FALSE(removal().needs_catalogue(recorded));
    CHECK(removal().change_summary(recorded).find("H-alpha all-sky map") != std::string::npos);
    Image fitted = image;
    removal().apply(fitted, recorded);

    // In a document: settled once, then undone, redone and replayed with no catalogue at all.
    starbench::Document document(image);
    Run in_document;
    in_document.catalogue = access.catalogue.get();
    document.apply(removal(), against_survey(), in_document.context());
    CHECK(same_samples(*document.layer_at(0).pixels(), fitted));
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    CHECK(sequence.steps[0].parameter_set(removal()).text("given_model") ==
          recorded.text("given_model"));
    std::filesystem::remove_all(access.cache);
    const std::size_t asked = access.fake->urls().size();
    document.undo();
    document.redo();
    CHECK(same_samples(*document.layer_at(0).pixels(), fitted));
    starbench::Document another(image);
    another.replay(sequence);
    CHECK(same_samples(*another.layer_at(0).pixels(), fitted));
    CHECK(access.fake->urls().size() == asked);
}

TEST_CASE("reference_gradient_removal settles the map's model for a correction layer too",
          "[reference_gradient_removal][survey][document]") {
    SurveyAccess access("survey_reference_layer");
    Run run;
    run.catalogue = access.catalogue.get();
    const Image& image = survey_image();
    const starbench::Settlement settled = removal().settle(image, against_survey(), run.context());
    Image corrected = image;
    removal().apply(corrected, settled.parameters);

    // The history drops what it can compute again.
    starbench::HistorySettings history;
    history.memory_budget = 0;
    history.recompute_limit = 1000.0;
    starbench::HistoryStorage storage(history);
    starbench::Document document(image, storage);
    Run in_document;
    in_document.catalogue = access.catalogue.get();
    (void)document.apply_keeping_model(removal(), against_survey(), starbench::ModelKept::layer,
                                       in_document.context());
    REQUIRE(document.layer_count() == 2);
    CHECK(document.layer_at(1).blend_mode() == starbench::BlendMode::subtract);
    CHECK(same_samples(*document.render(), corrected));
    const Image correction = *document.layer_at(1).pixels();

    // The step holds the settled model and asks for the map no more.
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    const ParameterSet recorded = sequence.steps[0].parameter_set(removal());
    CHECK(recorded.choice("model") == "given");
    CHECK(recorded.text("given_model") == settled.parameters.text("given_model"));
    CHECK_FALSE(removal().needs_catalogue(recorded));

    // Undone, computed again and replayed with neither the network nor the cache.
    std::filesystem::remove_all(access.cache);
    const std::size_t asked = access.fake->urls().size();
    const starbench::Process& invert = *starbench::find_process("invert");
    document.apply(invert, invert.default_parameters(),
                   starbench::Target{.layer = document.layer_at(1).id()});
    storage.wait_until_idle();
    CHECK(document.state_info(1).location == starbench::StateLocation::recomputed);
    document.undo();
    CHECK(same_samples(*document.layer_at(1).pixels(), correction));
    CHECK(same_samples(*document.render(), corrected));
    starbench::Document another(image);
    another.replay(sequence);
    REQUIRE(another.layer_count() == 2);
    CHECK(same_samples(*another.layer_at(1).pixels(), correction));
    CHECK(same_samples(*another.render(), corrected));
    CHECK(access.fake->urls().size() == asked);
}

TEST_CASE("reference_gradient_removal refuses images and fields the H-alpha all-sky map is no "
          "reference for",
          "[reference_gradient_removal][survey]") {
    const View view = survey_view();
    const auto refused = [](const Image& image, starbench::test::SurveySky sky = scene_map) {
        SurveyAccess access("survey_reference_refusals", std::move(sky));
        Run run;
        run.catalogue = access.catalogue.get();
        Image copy = image;
        try {
            removal().apply(copy, against_survey(), run.context());
        } catch (const ProcessError& error) {
            return std::string(error.what());
        }
        FAIL("not refused");
        return std::string();
    };
    SECTION("a colour image") {
        View colour = view;
        colour.tint = {1.0, 0.8, 0.6};
        const Image image = render(survey_scene_sky(), colour);
        CHECK_THAT(refused(image), ContainsSubstring("is a reference for an H-alpha image of one "
                                                     "channel, and this image has 3 channels"));
        ParameterSet set = against_survey();
        CHECK(removal().check_for(set, {900, 600, 3}).has_value());
    }
    SECTION("another filter") {
        Image image = survey_image();
        for (auto& keyword : image.metadata().keywords) {
            if (keyword.name == "FILTER") {
                keyword.value = std::string("OIII");
            }
        }
        CHECK_THAT(refused(image), ContainsSubstring("the image was taken through an O III filter "
                                                     "(FILTER), and the H-alpha all-sky map shows "
                                                     "H-alpha only"));
    }
    SECTION("a field narrower than the map resolves") {
        const Image image = render(survey_scene_sky(), image_view());
        CHECK_THAT(refused(image), ContainsSubstring("the image's field spans 1 degrees along its "
                                                     "longer side"));
        CHECK_THAT(refused(image), ContainsSubstring("It is a reference for fields of at least "
                                                     "3.2 degrees"));
    }
    SECTION("a field where the map has WHAM's resolution only") {
        const auto smooth = [](const SkyPosition& at) {
            const double distance = starbench::angular_distance(at, sky_centre);
            return 3.0 + 20.0 * std::exp(-0.5 * distance * distance / 4.0);
        };
        CHECK_THAT(refused(survey_image(), smooth),
                   ContainsSubstring("resolves only about 1 degree over this field"));
        CHECK_THAT(refused(survey_image(), smooth), ContainsSubstring("32 degrees"));
    }
    SECTION("a field outside the map") {
        const auto outside = [](const SkyPosition& at) {
            return at.dec > sky_centre.dec - 1.0 ? std::numeric_limits<double>::quiet_NaN()
                                                 : scene_map(at);
        };
        CHECK_THAT(refused(survey_image(), outside), ContainsSubstring("has values for only"));
    }
    SECTION("no star catalogue") {
        Run run;
        Image copy = survey_image();
        CHECK_THROWS_WITH(removal().apply(copy, against_survey(), run.context()),
                          ContainsSubstring("or its access for a survey's map, "
                                            "and none was given"));
    }
}

TEST_CASE("reference_gradient_removal cautions where the H-alpha all-sky map may mislead",
          "[reference_gradient_removal][survey]") {
    SECTION("no filter named") {
        SurveyAccess access("survey_reference_cautions");
        Run run;
        run.catalogue = access.catalogue.get();
        Image image = survey_image();
        std::erase_if(image.metadata().keywords, [](const starbench::HeaderKeyword& keyword) {
            return keyword.name == "FILTER";
        });
        removal().apply(image, against_survey(), run.context());
        CHECK(run.cautioned("the header names no H-alpha filter (FILTER)"));
    }
    SECTION("part of the field without values") {
        SurveyAccess access("survey_reference_cautions", [](const SkyPosition& at) {
            return at.dec > sky_centre.dec + 1.3 ? std::numeric_limits<double>::quiet_NaN()
                                                 : scene_map(at);
        });
        Run run;
        run.catalogue = access.catalogue.get();
        Image image = survey_image();
        removal().apply(image, against_survey(), run.context());
        CHECK(run.cautioned("has no values for"));
    }
}

TEST_CASE("reference_gradient_removal against the H-alpha all-sky map refuses offline and stops "
          "when cancelled",
          "[reference_gradient_removal][survey]") {
    const auto cache = starbench::test::fresh_directory("survey_reference_offline");
    starbench::CatalogueSettings offline;
    offline.cache_folder = cache;
    const auto catalogue = starbench::open_star_catalogue(offline);
    Run run;
    run.catalogue = catalogue.get();
    Image image = survey_image();
    CHECK_THROWS_WITH(removal().apply(image, against_survey(), run.context()),
                      ContainsSubstring("is not in the cache, and online queries are off. Allow "
                                        "them (in the program in Edit > Settings > Star "
                                        "Catalogue, on the command line without --offline"));

    SurveyAccess access("survey_reference_cancel", scene_map,
                        starbench::test::FakeSurvey::Mode::cancel);
    std::atomic<bool> cancel{false};
    access.fake->cancel(&cancel);
    Run cancelled;
    cancelled.catalogue = access.catalogue.get();
    ExecutionContext context = cancelled.context();
    context.cancel = &cancel;
    CHECK_THROWS_AS(removal().apply(image, against_survey(), context), starbench::ProcessCancelled);
    CHECK(same_samples(image, survey_image()));
}
