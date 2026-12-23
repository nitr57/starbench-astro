// SPDX-License-Identifier: GPL-3.0-or-later

// halo_removal. The test images are synthetic frames built in the test: a sky (a level, a ramp,
// Gaussian noise), the halo of one bright star (the power law A (1 + (r / r0)^2)^(-alpha / 2)
// about its centre), the star's core (a Gaussian, clipped where it is saturated), and, as each
// test asks, structure beneath (a sinusoid, a filament), neighbour stars, spikes and regions
// without a value. The halo subtracted, input minus output, is compared with the known halo in
// zones of the distance from the star, in noise widths; the bounds are the errors measured on
// these frames with the margin stated beside each. Frames of several stars add further halos of
// the same form, each with its own core, and score by the distance from the nearest star.

#include "test_support.h"

#include <starbench/halo_findings.h>
#include <starbench/halo_stars.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::HaloCaution;
using starbench::HaloRemovalFindings;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& removal() {
    const Process* process = starbench::find_process("halo_removal");
    REQUIRE(process != nullptr);
    return *process;
}

/// What a synthetic frame holds.
struct SceneOptions {
    std::size_t width = 512;
    std::size_t height = 512;
    std::size_t channels = 1;
    /// The star's centre (the centre of the top left pixel at 0.5, 0.5).
    double x = 256.3;
    double y = 255.8;
    /// The halo's centre less the star's.
    double halo_dx = 0.0;
    double halo_dy = 0.0;
    double sky = 0.05;
    /// The ramp of the sky per pixel across and down.
    double ramp_x = 0.0;
    double ramp_y = 0.0;
    double noise = 0.001;
    /// The halo: amplitude, core radius and exponent, and the factor of each channel.
    double amplitude = 0.4;
    double r0 = 8.0;
    double alpha = 2.6;
    std::vector<double> colour{1.0, 0.7, 0.45};
    /// The exponent of each channel, where it differs (empty: alpha for all).
    std::vector<double> alphas;
    /// The halo is 0 beyond this radius (0: everywhere).
    double halo_end = 0.0;
    /// The star's core: a Gaussian of this peak and width (sigma), clipped at clip.
    double core_peak = 0.4;
    double core_sigma = 1.5;
    double clip = std::numeric_limits<double>::infinity();
    /// Structure beneath: a sinusoid of this amplitude and a vertical filament (Gaussian across,
    /// width 3 pixels) at this offset from the star.
    double sinusoid = 0.0;
    double filament = 0.0;
    double filament_dx = 60.0;
    /// A nebula of this brightness over three quarters of the circle within nebula_radius of
    /// the star; the quarter to the lower right is dark.
    double nebula = 0.0;
    double nebula_radius = 150.0;
    std::size_t neighbours = 0;
    double spikes = 0.0;
    bool holes = false;
    /// A bleeding column: the clip level in the star's column within this many pixels below and
    /// above its centre.
    double bleed = 0.0;
    /// The noise of the light itself: its variance grows by photon times the halo and the core.
    double photon = 0.0;
    /// A reflection disc: its amplitude in each channel (none where empty), its centre less the
    /// star's, its outer radius, the radius of its hole (0 for none) and the softness of its
    /// edges, as the process models it (halo_findings.h, HaloDisc).
    std::vector<double> disc;
    double disc_dx = 0.0;
    double disc_dy = 0.0;
    double disc_outer = 60.0;
    double disc_inner = 0.0;
    double disc_edge = 1.5;
    /// Clouds: structure of this brightness from 12 sinusoids of wavelengths from 24 to 200
    /// pixels in directions and phases of their own, the sum scaled to a spread of about the
    /// brightness, and lifted to be at least 0.
    double clouds = 0.0;
    /// Neighbour stars placed by the test (x, y, peak), besides those of neighbours.
    std::vector<std::array<double, 3>> placed;
    /// Further stars with a halo (x, y, amplitude, r0, alpha), each with a core of core_peak and
    /// core_sigma, in the colour of the first.
    std::vector<std::array<double, 5>> more;
    unsigned seed = 1;
};

/// A neighbour star of a scene: its centre and peak.
struct Neighbour {
    double x;
    double y;
    double peak;
};

struct Scene {
    SceneOptions options;
    Image image;
    /// Per channel and pixel: the halo, and whether the pixel is left out of the scores
    /// (neighbours, spikes, holes).
    std::vector<double> halo;
    std::vector<std::uint8_t> unjudged;
    std::vector<Neighbour> neighbours;

    /// The distance from the nearest star.
    [[nodiscard]] double distance(std::size_t x, std::size_t y) const {
        double r = std::hypot(static_cast<double>(x) + 0.5 - options.x,
                              static_cast<double>(y) + 0.5 - options.y);
        for (const auto& star : options.more) {
            r = std::min(r, std::hypot(static_cast<double>(x) + 0.5 - star[0],
                                       static_cast<double>(y) + 0.5 - star[1]));
        }
        return r;
    }
};

/// Gaussian noise from the 32-bit Mersenne twister (the same on every standard library).
class Noise {
  public:
    explicit Noise(unsigned seed) : generator_(seed) {}
    double uniform() { return (static_cast<double>(generator_()) + 0.5) / 4294967296.0; }
    double gaussian() {
        const double u = uniform();
        const double v = uniform();
        return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * v);
    }

  private:
    std::mt19937 generator_;
};

Scene build(const SceneOptions& o) {
    Scene scene{.options = o,
                .image = Image(o.width, o.height, o.channels),
                .halo = {},
                .unjudged = {},
                .neighbours = {}};
    const std::size_t pixels = o.width * o.height;
    scene.halo.assign(pixels * o.channels, 0.0);
    scene.unjudged.assign(pixels, 0);
    Noise noise(o.seed);
    std::vector<Neighbour>& neighbours = scene.neighbours;
    for (const auto& [nx, ny, peak] : o.placed) {
        neighbours.push_back({nx, ny, peak});
    }
    while (neighbours.size() < o.neighbours + o.placed.size()) {
        const double nx = noise.uniform() * static_cast<double>(o.width);
        const double ny = noise.uniform() * static_cast<double>(o.height);
        if (std::hypot(nx - o.x, ny - o.y) > 30.0) {
            neighbours.push_back({nx, ny, 0.02 + 0.2 * noise.uniform()});
        }
    }
    // The waves of the clouds, from a generator of their own so that the noise stays as it is.
    struct Wave {
        double kx;
        double ky;
        double phase;
    };
    std::vector<Wave> waves;
    if (o.clouds > 0.0) {
        Noise shape(o.seed + 7919U);
        for (int k = 0; k < 12; ++k) {
            const double length = 24.0 * std::pow(200.0 / 24.0, k / 11.0);
            const double angle = 2.0 * std::numbers::pi * shape.uniform();
            waves.push_back({2.0 * std::numbers::pi * std::cos(angle) / length,
                             2.0 * std::numbers::pi * std::sin(angle) / length,
                             2.0 * std::numbers::pi * shape.uniform()});
        }
    }
    const auto clouds_at = [&](double px, double py) {
        double sum = 0.0;
        for (const Wave& wave : waves) {
            sum += std::sin(wave.kx * px + wave.ky * py + wave.phase);
        }
        // 12 unit waves spread by sqrt(6); lifted by 2.5 spreads and kept at 0 or more.
        return o.clouds * std::max(0.0, sum / std::sqrt(6.0) + 2.5);
    };
    for (std::size_t c = 0; c < o.channels; ++c) {
        const double factor = o.colour[c % o.colour.size()];
        const double alpha = o.alphas.empty() ? o.alpha : o.alphas[c];
        const double disc_amplitude = o.disc.empty() ? 0.0 : o.disc[c % o.disc.size()];
        auto plane = scene.image.plane(c);
        for (std::size_t y = 0; y < o.height; ++y) {
            for (std::size_t x = 0; x < o.width; ++x) {
                const std::size_t i = y * o.width + x;
                const double px = static_cast<double>(x) + 0.5;
                const double py = static_cast<double>(y) + 0.5;
                const double r = std::hypot(px - o.x, py - o.y);
                const double rh = std::hypot(px - o.x - o.halo_dx, py - o.y - o.halo_dy);
                double halo =
                    factor * o.amplitude * std::pow(1.0 + (rh / o.r0) * (rh / o.r0), -alpha / 2.0);
                if (o.halo_end > 0.0 && rh > o.halo_end) {
                    halo = 0.0;
                }
                if (disc_amplitude != 0.0) {
                    const double q = std::hypot(px - o.x - o.disc_dx, py - o.y - o.disc_dy);
                    double shape = 0.5 * (1.0 - std::tanh((q - o.disc_outer) / o.disc_edge));
                    if (o.disc_inner > 0.0) {
                        shape -= 0.5 * (1.0 - std::tanh((q - o.disc_inner) / o.disc_edge));
                    }
                    halo += disc_amplitude * shape;
                }
                double light = o.sky + o.ramp_x * px + o.ramp_y * py;
                light += o.sinusoid * std::sin(2.0 * std::numbers::pi * px / 97.0) *
                         std::cos(2.0 * std::numbers::pi * py / 131.0);
                const double across = px - o.x - o.filament_dx;
                light += o.filament * std::exp(-0.5 * across * across / (1.5 * 1.5));
                if (r < o.nebula_radius && !(px > o.x && py > o.y)) {
                    light += o.nebula;
                }
                if (o.clouds > 0.0) {
                    light += factor * clouds_at(px, py);
                }
                double core =
                    factor * o.core_peak * std::exp(-0.5 * r * r / (o.core_sigma * o.core_sigma));
                for (const auto& [sx, sy, amplitude, r0, star_alpha] : o.more) {
                    const double q = std::hypot(px - sx, py - sy);
                    halo +=
                        factor * amplitude * std::pow(1.0 + (q / r0) * (q / r0), -star_alpha / 2.0);
                    core += factor * o.core_peak *
                            std::exp(-0.5 * q * q / (o.core_sigma * o.core_sigma));
                }
                light += core;
                for (const Neighbour& n : neighbours) {
                    const double d2 = (px - n.x) * (px - n.x) + (py - n.y) * (py - n.y);
                    if (d2 < 100.0) {
                        light += n.peak * std::exp(-0.5 * d2 / (1.2 * 1.2));
                    }
                    if (d2 < 64.0) {
                        scene.unjudged[i] = 1;
                    }
                }
                if (o.spikes > 0.0 && r > 2.0) {
                    const double dx = std::abs(px - o.x);
                    const double dy = std::abs(py - o.y);
                    if (std::min(dx, dy) < 1.5) {
                        light += factor * o.spikes * std::exp(-r / 80.0);
                    }
                    if (std::min(dx, dy) < 4.0) {
                        scene.unjudged[i] = 1;
                    }
                }
                const double width = o.photon > 0.0
                                         ? std::sqrt(o.noise * o.noise + o.photon * (halo + core))
                                         : o.noise;
                light += halo + width * noise.gaussian();
                if (o.bleed > 0.0 && x == static_cast<std::size_t>(o.x) &&
                    std::abs(py - o.y) < o.bleed) {
                    light = o.clip;
                }
                plane[i] = static_cast<float>(std::min(light, o.clip));
                scene.halo[c * pixels + i] = halo;
            }
        }
    }
    if (o.holes) {
        // Two blocks without a value, one crossing the halo, one in the background ring.
        for (std::size_t y = 0; y < o.height; ++y) {
            for (std::size_t x = 0; x < o.width; ++x) {
                const bool first = x >= 290 && x < 320 && y >= 200 && y < 240;
                const bool second = x >= 40 && x < 90 && y >= 400 && y < 470;
                if (first || second) {
                    scene.unjudged[y * o.width + x] = 1;
                    for (std::size_t c = 0; c < o.channels; ++c) {
                        scene.image.plane(c)[y * o.width + x] =
                            std::numeric_limits<float>::quiet_NaN();
                    }
                }
            }
        }
    }
    return scene;
}

ParameterSet settings(const Scene& scene, double reach = 200.0) {
    ParameterSet set = removal().default_parameters();
    set.set("x", scene.options.x);
    set.set("y", scene.options.y);
    set.set("reach", reach);
    return set;
}

/// What a run gives: the image, the cautions and the findings.
struct Run {
    Image image;
    std::vector<std::string> cautions;
    std::shared_ptr<const HaloRemovalFindings> findings;
};

Run run(const Image& original, const ParameterSet& set, unsigned threads = 0) {
    Run result{.image = original, .cautions = {}, .findings = nullptr};
    ExecutionContext context;
    context.thread_limit = threads;
    context.cautions = [&](std::string_view caution) { result.cautions.emplace_back(caution); };
    context.findings = [&](const std::any& found) {
        result.findings = std::any_cast<std::shared_ptr<const HaloRemovalFindings>>(found);
    };
    removal().apply(result.image, set, context);
    return result;
}

/// The error of the subtracted halo (input minus output) against the true halo, in noise widths,
/// over the judged pixels of a zone of distances from the star: its mean, and the largest
/// deviation of the mean of a 4 pixel wide ring from it, and the root mean square over the pixels.
struct Error {
    double bias = 0.0;
    double rings = 0.0;
    double rms = 0.0;
};

/// Where to score: true for the pixels to score, by their centre.
using Where = std::function<bool(double x, double y)>;

Error error(const Scene& scene, const Image& output, std::size_t channel, double from, double to,
            const Where& where = {}) {
    const SceneOptions& o = scene.options;
    const std::size_t pixels = o.width * o.height;
    const auto input = scene.image.plane(channel);
    const auto result = output.plane(channel);
    const auto bins = static_cast<std::size_t>(std::ceil((to - from) / 4.0));
    std::vector<double> sums(bins, 0.0);
    std::vector<double> counts(bins, 0.0);
    double sum = 0.0;
    double squares = 0.0;
    double count = 0.0;
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 0; x < o.width; ++x) {
            const std::size_t i = y * o.width + x;
            const double r = scene.distance(x, y);
            if (r < from || r >= to || scene.unjudged[i] != 0 ||
                (where && !where(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5))) {
                continue;
            }
            const double e = (static_cast<double>(input[i]) - static_cast<double>(result[i]) -
                              scene.halo[channel * pixels + i]) /
                             o.noise;
            const auto bin = static_cast<std::size_t>((r - from) / 4.0);
            sums[bin] += e;
            counts[bin] += 1.0;
            sum += e;
            squares += e * e;
            count += 1.0;
        }
    }
    Error found;
    found.bias = sum / count;
    found.rms = std::sqrt(squares / count);
    for (std::size_t b = 0; b < bins; ++b) {
        if (counts[b] > 0.0) {
            found.rings = std::max(found.rings, std::abs(sums[b] / counts[b] - found.bias));
        }
    }
    return found;
}

/// The radius out to which the light of a scene without noise (sky, core and halo, in the first
/// channel) reaches its clip level: the radius of the star's flat top.
double clip_radius(const SceneOptions& o) {
    const auto light = [&](double r) {
        return o.sky + o.core_peak * std::exp(-0.5 * r * r / (o.core_sigma * o.core_sigma)) +
               o.amplitude * std::pow(1.0 + (r / o.r0) * (r / o.r0), -o.alpha / 2.0);
    };
    double low = 0.0;
    double high = 100.0;
    for (int k = 0; k < 60; ++k) {
        const double middle = 0.5 * (low + high);
        (light(middle) >= o.clip ? low : high) = middle;
    }
    return low;
}

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// The ring of the findings that holds radius r, or nothing.
const starbench::HaloRing* ring_at(const HaloRemovalFindings& findings, double r) {
    for (const starbench::HaloRing& ring : findings.rings) {
        if (r >= ring.inner && r < ring.outer) {
            return &ring;
        }
    }
    return nullptr;
}

/// Sets every channel of the pixels whose centre lies from one radius to another about a point.
void set_annulus(Image& image, double cx, double cy, double from, double to, float value) {
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double r =
                std::hypot(static_cast<double>(x) + 0.5 - cx, static_cast<double>(y) + 0.5 - cy);
            if (r >= from && r < to) {
                for (std::size_t c = 0; c < image.channels(); ++c) {
                    image.plane(c)[y * image.width() + x] = value;
                }
            }
        }
    }
}

} // namespace

TEST_CASE("halo_removal declares its parameters and asks for a position inside the image",
          "[halo_removal]") {
    const Process& process = removal();
    const starbench::ProcessDeclaration& declaration = process.declaration();
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    CHECK(declaration.keeps_flux_scale);
    // The papers of the method are named in its source and in docs/processes/halo_removal.md.
    CHECK(declaration.credits.empty());
    const ParameterSet defaults = process.default_parameters();
    CHECK(defaults.real("strength") == 1.0);
    CHECK(defaults.real("reach") == 0.0);
    CHECK(defaults.choice("channels") == "shared");
    CHECK(defaults.choice("result") == "corrected");
    CHECK(defaults.boolean("ring_cap"));
    CHECK_FALSE(defaults.boolean("pixel_clamp"));
    CHECK_FALSE(defaults.boolean("free_centre"));

    // The position is not set by default (-1): the process asks for it, and runs on no image.
    CHECK(defaults.real("x") == -1.0);
    CHECK(defaults.real("y") == -1.0);
    const std::string unset = "Halo Removal needs the star's position: set Star x and Star y, in "
                              "pixels from the top left corner of the image.";
    CHECK(process.check(defaults) == unset);
    ParameterSet half = defaults;
    half.set("x", 10.0);
    CHECK(process.check(half) == unset);
    SceneOptions small;
    small.width = 128;
    small.height = 96;
    const Image image = build(small).image;
    Image copy = image;
    CHECK_THROWS_AS(process.apply(copy, defaults), starbench::ParameterError);
    CHECK(starbench::test::identical(copy, image));

    // A position outside the image is refused before the process runs.
    for (const auto& [x, y] : {std::pair{128.0, 40.0}, std::pair{20.0, 96.0}}) {
        ParameterSet outside = defaults;
        outside.set("x", x);
        outside.set("y", y);
        CHECK_FALSE(process.check(outside).has_value());
        const auto problem = process.check_for(outside, starbench::ImageSize{128, 96, 1});
        REQUIRE(problem.has_value());
        CHECK_THAT(*problem, ContainsSubstring("lies outside the image of 128 x 96 pixels"));
        CHECK_THROWS_AS(process.apply(copy, outside), starbench::ProcessError);
        CHECK(starbench::test::identical(copy, image));
    }
    ParameterSet inside = defaults;
    inside.set("x", 127.9);
    inside.set("y", 95.9);
    CHECK_FALSE(process.check_for(inside, starbench::ImageSize{128, 96, 1}).has_value());
}

TEST_CASE("halo_removal removes a power-law halo on a smooth sky", "[halo_removal]") {
    for (const bool saturated : {false, true}) {
        CAPTURE(saturated);
        SceneOptions o;
        o.ramp_x = 2.0e-5;
        o.ramp_y = -1.0e-5;
        if (saturated) {
            o.core_peak = 3.0;
            o.clip = 0.8;
        }
        const Scene scene = build(o);
        const Run result = run(scene.image, settings(scene));
        REQUIRE(result.findings != nullptr);
        CHECK(result.findings->measured);
        CHECK(result.findings->star_found);
        CHECK(result.findings->saturated == saturated);
        CHECK(std::abs(result.findings->star_x - o.x) < 0.1);
        CHECK(std::abs(result.findings->star_y - o.y) < 0.1);
        CHECK(result.cautions.empty());
        const double inner = 1.5 * result.findings->core_radius;
        const Error near = error(scene, result.image, 0, inner, 60.0);
        const Error middle = error(scene, result.image, 0, 60.0, 120.0);
        const Error far = error(scene, result.image, 0, 120.0, 200.0);
        // Measured: |bias| 0.13, 0.12, 0.10 and rings 0.70, 0.08, 0.03 (the near rings of the
        // clipped star, whose ramp starts at 7.5 pixels, the largest); bounds about twice that.
        // The far bias is the halo beyond the reach (0.09 noise widths at 200 pixels), which the
        // background plane takes.
        CHECK(std::abs(near.bias) < 0.3);
        CHECK(near.rings < 1.5);
        CHECK(std::abs(middle.bias) < 0.25);
        CHECK(middle.rings < 0.2);
        CHECK(std::abs(far.bias) < 0.2);
        CHECK(far.rings < 0.08);
    }
}

TEST_CASE("halo_removal keeps the core of the star and every clipped pixel as they are",
          "[halo_removal]") {
    // A small and a large flat top, each with a column that bleeds 40 pixels up and down; and
    // the same with a hot pixel brighter than the clip level elsewhere in the measured box, and
    // within the circle in which the star is looked for, where it is the brightest pixel.
    enum class Hot { none, far, near };
    const std::vector<std::tuple<double, double, Hot>> cases{
        {3.0, 1.5, Hot::none}, {30.0, 3.0, Hot::none}, {3.0, 1.5, Hot::far},
        {30.0, 3.0, Hot::far}, {3.0, 1.5, Hot::near},  {30.0, 3.0, Hot::near}};
    for (const auto& [peak, sigma, hot] : cases) {
        CAPTURE(peak, sigma, hot);
        SceneOptions o;
        o.core_peak = peak;
        o.core_sigma = sigma;
        o.clip = 0.8;
        o.bleed = 40.0;
        Scene scene = build(o);
        if (hot == Hot::far) {
            scene.image.plane(0)[100 * o.width + 400] = 1.0F;
        } else if (hot == Hot::near) {
            // 14.6 pixels from the star, off its bleeding column.
            REQUIRE(std::hypot(267.5 - o.x, 246.5 - o.y) < 16.0);
            scene.image.plane(0)[246 * o.width + 267] = 1.0F;
        }
        const Run result = run(scene.image, settings(scene));
        REQUIRE(result.findings != nullptr);
        REQUIRE(result.findings->saturated);
        // The flat top ends where fewer than half of a ring of 1 pixel lie on it, within a
        // pixel of the radius at which the light falls below the clip level; the core is 5/3
        // of that.
        const double plateau = clip_radius(o);
        const double core = result.findings->core_radius;
        CHECK(core > 5.0 / 3.0 * (plateau - 1.0));
        CHECK(core < 5.0 / 3.0 * (plateau + 1.0));
        std::size_t inside = 0;
        std::size_t clipped_beyond = 0;
        std::size_t changed = 0;
        const auto clip = static_cast<float>(o.clip);
        for (std::size_t y = 0; y < o.height; ++y) {
            for (std::size_t x = 0; x < o.width; ++x) {
                const std::size_t i = y * o.width + x;
                const bool in_core = scene.distance(x, y) < core - 0.75;
                const bool clipped = scene.image.plane(0)[i] == clip;
                inside += in_core ? 1U : 0U;
                clipped_beyond += clipped && scene.distance(x, y) > 1.5 * core ? 1U : 0U;
                if ((in_core || clipped) &&
                    !same_bits(result.image.plane(0)[i], scene.image.plane(0)[i])) {
                    ++changed;
                }
            }
        }
        CHECK(inside > 20);
        CHECK(clipped_beyond > 30);
        CHECK(changed == 0);
        // The clipped pixels are in the findings, as runs along the rows.
        std::vector<std::uint8_t> listed(o.width * o.height, 0);
        for (const starbench::HaloRun& clipped_run : result.findings->clipped) {
            for (std::size_t x = clipped_run.x_begin; x < clipped_run.x_end; ++x) {
                listed[clipped_run.y * o.width + x] = 1;
            }
        }
        std::size_t missing = 0;
        for (std::size_t i = 0; i < listed.size(); ++i) {
            missing += scene.image.plane(0)[i] == clip && listed[i] == 0 ? 1U : 0U;
        }
        CHECK(missing == 0);
    }
}

TEST_CASE("halo_removal finds the flat top of a star whose centre has no value", "[halo_removal]") {
    SceneOptions o;
    o.core_peak = 30.0;
    o.core_sigma = 3.0;
    o.clip = 0.8;
    o.x = 256.5;
    o.y = 255.5;
    const Scene scene = build(o);
    Image holed = scene.image;
    holed.plane(0)[255 * o.width + 256] = std::numeric_limits<float>::quiet_NaN();
    const Run whole = run(scene.image, settings(scene));
    const Run missing = run(holed, settings(scene));
    REQUIRE(whole.findings != nullptr);
    REQUIRE(missing.findings != nullptr);
    CHECK(missing.findings->saturated);
    // A missing sample says nothing about where the top ends: the core is that of the whole
    // star, about 5/3 of a flat top of 9 pixels.
    CHECK(whole.findings->core_radius > 12.0);
    CHECK(missing.findings->core_radius == whole.findings->core_radius);
    const auto clip = static_cast<float>(o.clip);
    std::size_t changed = 0;
    for (std::size_t i = 0; i < holed.plane(0).size(); ++i) {
        if (holed.plane(0)[i] == clip && !same_bits(missing.image.plane(0)[i], holed.plane(0)[i])) {
            ++changed;
        }
    }
    CHECK(changed == 0);
    CHECK(std::isnan(missing.image.plane(0)[255 * o.width + 256]));
}

TEST_CASE("halo_removal measures the channels that have a range beside one that has none",
          "[halo_removal]") {
    SceneOptions o;
    o.channels = 3;
    o.core_peak = 3.0;
    o.clip = 0.8;
    Scene scene = build(o);
    std::fill(scene.image.plane(2).begin(), scene.image.plane(2).end(), 0.0F);
    const Run result = run(scene.image, settings(scene));
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->measured);
    CHECK(result.findings->saturated);
    CHECK(result.cautions.empty());
    for (std::size_t c = 0; c < 2; ++c) {
        CAPTURE(c);
        const double inner = 1.5 * result.findings->core_radius;
        // Bounds as for one channel.
        CHECK(std::abs(error(scene, result.image, c, inner, 60.0).bias) < 0.3);
        CHECK(std::abs(error(scene, result.image, c, 60.0, 120.0).bias) < 0.25);
    }
    CHECK(std::all_of(result.image.plane(2).begin(), result.image.plane(2).end(),
                      [](float v) { return v == 0.0F; }));
}

TEST_CASE("halo_removal finds a faint star on a bright sky", "[halo_removal]") {
    // A peak of 100 noise widths on a sky of 0.1: the flat-top share is one of the height above
    // the sky, not of the peak.
    SceneOptions o;
    o.width = 128;
    o.height = 128;
    o.x = 64.3;
    o.y = 63.8;
    o.sky = 0.1;
    o.noise = 1.0e-5;
    o.amplitude = 0.0;
    o.core_peak = 0.001;
    const Scene scene = build(o);
    const Run result = run(scene.image, settings(scene, 40.0));
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->star_found);
    CHECK_FALSE(result.findings->saturated);
    CHECK(std::abs(result.findings->star_x - o.x) < 0.1);
    CHECK(std::abs(result.findings->star_y - o.y) < 0.1);
    CHECK(std::find(result.findings->caution_kinds.begin(), result.findings->caution_kinds.end(),
                    HaloCaution::no_star) == result.findings->caution_kinds.end());
}

TEST_CASE("halo_removal takes a faint star with a flat top for unclipped, as star measurement does",
          "[halo_removal]") {
    // 12 noise widths high, its top cut flat over more pixels than the rule asks: the rule also
    // asks 50 noise widths, which only a star clipped at the white point reaches.
    SceneOptions o;
    o.amplitude = 0.0;
    o.core_peak = 0.012;
    o.core_sigma = 3.0;
    o.clip = 0.06;
    const Scene scene = build(o);
    const auto flat = std::count(scene.image.plane(0).begin(), scene.image.plane(0).end(),
                                 static_cast<float>(o.clip));
    REQUIRE(flat >= 5);
    const Run result = run(scene.image, settings(scene, 60.0));
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->star_found);
    CHECK_FALSE(result.findings->saturated);
}

TEST_CASE("halo_removal keeps the structure beneath the halo", "[halo_removal]") {
    SceneOptions o;
    o.ramp_x = 3.0e-5;
    o.sinusoid = 0.003;
    o.filament = 0.004;
    const Scene scene = build(o);
    const Run result = run(scene.image, settings(scene));
    REQUIRE(result.findings != nullptr);
    const double inner = 1.5 * result.findings->core_radius;
    const Error near = error(scene, result.image, 0, inner, 60.0);
    const Error middle = error(scene, result.image, 0, 60.0, 120.0);
    const Error far = error(scene, result.image, 0, 120.0, 200.0);
    // Measured: |bias| 0.27, 0.16, 0.09; bounds about twice that. Errors of either sign that
    // cancel in the mean show in the root mean square: measured 0.59, 0.31, 0.12.
    CHECK(std::abs(near.bias) < 0.6);
    CHECK(std::abs(middle.bias) < 0.35);
    CHECK(std::abs(far.bias) < 0.2);
    CHECK(near.rms < 1.2);
    CHECK(middle.rms < 0.65);
    CHECK(far.rms < 0.25);
    // The filament keeps its light: the mean over its crest within the reach, less the sky and
    // the halo, against its amplitude.
    double kept = 0.0;
    double count = 0.0;
    for (std::size_t y = 0; y < o.height; ++y) {
        const auto x = static_cast<std::size_t>(o.x + o.filament_dx);
        const std::size_t i = y * o.width + x;
        if (scene.distance(x, y) < 150.0) {
            const double px = static_cast<double>(x) + 0.5;
            const double py = static_cast<double>(y) + 0.5;
            const double beneath = o.sky + o.ramp_x * px +
                                   o.sinusoid * std::sin(2.0 * std::numbers::pi * px / 97.0) *
                                       std::cos(2.0 * std::numbers::pi * py / 131.0);
            kept += static_cast<double>(result.image.plane(0)[i]) - beneath;
            count += 1.0;
        }
    }
    // Measured: 1.04 (the halo left beyond the reach adds a little).
    const double share = kept / count / (o.filament * std::exp(-0.5 * 0.3 * 0.3 / 2.25));
    CHECK(share > 0.92);
    CHECK(share < 1.08);
}

TEST_CASE("halo_removal is not drawn by neighbour stars and spikes", "[halo_removal]") {
    SceneOptions o;
    o.neighbours = 60;
    o.spikes = 0.05;
    const Scene scene = build(o);
    const Run result = run(scene.image, settings(scene));
    REQUIRE(result.findings != nullptr);
    const double inner = 1.5 * result.findings->core_radius;
    const Error near = error(scene, result.image, 0, inner, 60.0);
    const Error middle = error(scene, result.image, 0, 60.0, 120.0);
    const Error far = error(scene, result.image, 0, 120.0, 200.0);
    // Measured: |bias| 0.09, 0.09, 0.10, as without them; bounds about twice that.
    CHECK(std::abs(near.bias) < 0.25);
    CHECK(std::abs(middle.bias) < 0.2);
    CHECK(std::abs(far.bias) < 0.2);
    CHECK(near.rings < 0.4);

    // What was left out, for an overlay: each neighbour within the measured box as a disc
    // about it; the spikes, which the star detection finds as sources of their own, among the
    // pixels left out.
    const HaloRemovalFindings& found = *result.findings;
    const double extent = 1.25 * found.reach;
    std::size_t planted = 0;
    std::size_t matched = 0;
    for (const Neighbour& n : scene.neighbours) {
        if (std::abs(n.x - o.x) > extent - 4.0 || std::abs(n.y - o.y) > extent - 4.0 || n.x < 4.0 ||
            n.y < 4.0 || n.x > 508.0 || n.y > 508.0) {
            continue;
        }
        ++planted;
        matched += std::any_of(found.neighbours.begin(), found.neighbours.end(),
                               [&](const starbench::HaloNeighbour& m) {
                                   return std::hypot(m.x - n.x, m.y - n.y) < 1.5 &&
                                          m.radius >= 2.5 && m.radius <= 32.0;
                               })
                       ? 1U
                       : 0U;
    }
    // Measured: 51 of 55 (a neighbour on a spike or beside another joins it).
    CHECK(planted > 30);
    CHECK(matched >= planted - planted / 10);
    CHECK(found.spoke_inner == 0.5 * found.core_radius);
    for (const starbench::HaloSpoke& spoke : found.spokes) {
        CHECK(spoke.from >= 0.0);
        CHECK(spoke.from < 360.0);
        CHECK(spoke.to > spoke.from);
    }
    std::vector<std::uint8_t> left_out(o.width * o.height, 0);
    for (const starbench::HaloRun& masked : found.masked) {
        CHECK(masked.x_begin < masked.x_end);
        for (std::size_t x = masked.x_begin; x < masked.x_end; ++x) {
            left_out[masked.y * o.width + x] = 1;
        }
    }
    // The crests of the spikes, from 30 to 150 pixels out, and the centres of the neighbours.
    std::size_t crest = 0;
    std::size_t crest_out = 0;
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 0; x < o.width; ++x) {
            const double dx = std::abs(static_cast<double>(x) + 0.5 - o.x);
            const double dy = std::abs(static_cast<double>(y) + 0.5 - o.y);
            const double r = scene.distance(x, y);
            if (std::min(dx, dy) < 0.5 && r > 30.0 && r < 150.0) {
                ++crest;
                crest_out += left_out[y * o.width + x];
            }
        }
    }
    CHECK(crest > 400);
    // Measured: all of it.
    CHECK(crest_out >= crest - crest / 20);
    for (const starbench::HaloNeighbour& n : found.neighbours) {
        const auto x = static_cast<std::size_t>(n.x);
        const auto y = static_cast<std::size_t>(n.y);
        CHECK(left_out[y * o.width + x] == 1);
    }
}

TEST_CASE("halo_removal finds a halo off the star's centre with a free centre", "[halo_removal]") {
    SceneOptions o;
    o.halo_dx = 5.0;
    o.halo_dy = -3.0;
    const Scene scene = build(o);
    ParameterSet fixed = settings(scene);
    ParameterSet free = settings(scene);
    free.set("free_centre", true);
    const Run held = run(scene.image, fixed);
    const Run found = run(scene.image, free);
    REQUIRE(found.findings != nullptr);
    // Measured: within 0.24 pixels of the halo's centre; the error at the pixels falls from
    // 0.24 to 0.11 noise widths.
    CHECK(std::abs(found.findings->halo_x - (o.x + o.halo_dx)) < 0.5);
    CHECK(std::abs(found.findings->halo_y - (o.y + o.halo_dy)) < 0.5);
    const Error with = error(scene, found.image, 0, 40.0, 120.0);
    const Error without = error(scene, held.image, 0, 40.0, 120.0);
    CHECK(std::abs(with.bias) < 0.25);
    CHECK(with.rms < 0.7 * without.rms);
}

TEST_CASE("halo_removal: its cap keeps the model from digging below the sky", "[halo_removal]") {
    // A nebula 4 noise widths bright over three quarters of every ring lifts the rings' medians:
    // without the cap the model takes the nebula with the halo and digs the dark quarter below
    // the sky; with it the model stays at the dark quarter's level.
    SceneOptions o;
    o.nebula = 0.004;
    const Scene scene = build(o);
    ParameterSet capped = settings(scene);
    ParameterSet uncapped = settings(scene);
    uncapped.set("ring_cap", false);
    const Run with = run(scene.image, capped);
    const Run without = run(scene.image, uncapped);
    REQUIRE(with.findings != nullptr);
    REQUIRE(without.findings != nullptr);
    const Where dark = [&](double x, double y) { return x > o.x && y > o.y; };
    const double inner = 1.5 * with.findings->core_radius;
    const Error dug_with = error(scene, with.image, 0, inner, 60.0, dark);
    const Error dug_without = error(scene, without.image, 0, inner, 60.0, dark);
    // Measured: the dark quarter near the star dug by 3.2 noise widths without the cap, by 1.0
    // with it (the 10 % quantile of a ring falls within the dark quarter, a quarter of the ring,
    // where the noise term adds back a little more than it took).
    CHECK(dug_without.bias > 2.5);
    CHECK(dug_with.bias < 1.5);
    // The cap lowers the model, not to nothing: the halo is still taken (a model of 0 would
    // leave the whole halo, an error of -12.8 noise widths).
    CHECK(dug_with.bias > -0.5);
    CHECK(with.findings->rings_capped[0] > 0.3);
    CHECK(with.cautions.empty());

    // At every pixel the model stays at or below the cap of the pixel's ring, between the
    // radii of two rings as well: the cap moves across the ring by the trend that the ring's
    // quantile was measured without (the ring medians before that trend was taken out,
    // interpolated), and not below 0. The model is never below 0 either: it adds no light.
    ParameterSet model_set = capped;
    model_set.set("result", std::string("model"));
    const Run model = run(scene.image, model_set);
    REQUIRE(model.findings != nullptr);
    std::vector<double> radii;
    std::vector<double> trends;
    for (const starbench::HaloRing& ring : model.findings->rings) {
        if (std::isfinite(ring.median[0])) {
            radii.push_back(ring.radius);
            trends.push_back(ring.trend[0]);
        }
    }
    const auto trend = [&](double r) {
        if (r <= radii.front()) {
            return trends.front();
        }
        if (r >= radii.back()) {
            return trends.back();
        }
        const auto k = static_cast<std::size_t>(std::upper_bound(radii.begin(), radii.end(), r) -
                                                radii.begin());
        const double t = (r - radii[k - 1]) / (radii[k] - radii[k - 1]);
        return trends[k - 1] + t * (trends[k] - trends[k - 1]);
    };
    std::size_t above = 0;
    std::size_t negative = 0;
    std::size_t judged = 0;
    std::size_t floored = 0;
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 0; x < o.width; ++x) {
            const float value = model.image.plane(0)[y * o.width + x];
            negative += value < 0.0F ? 1U : 0U;
            const double r = std::hypot(static_cast<double>(x) + 0.5 - model.findings->halo_x,
                                        static_cast<double>(y) + 0.5 - model.findings->halo_y);
            const starbench::HaloRing* ring = ring_at(*model.findings, r);
            if (ring == nullptr || !std::isfinite(ring->cap[0])) {
                continue;
            }
            ++judged;
            const double moved = ring->cap[0] + trend(r) - ring->trend[0];
            floored += moved < 0.0 ? 1U : 0U;
            above += value > std::max(0.0, moved) + 1.0e-7 ? 1U : 0U;
        }
    }
    CHECK(judged > 100000);
    CHECK(above == 0);
    CHECK(negative == 0);
    // The scene moves some caps below 0 (measured: 1439 pixels), where the floor acts.
    CHECK(floored > 0);

    // The same within a reach of 60 pixels, where the rings are followed freely: without the
    // cap the dark quarter ends well below the sky, and the process warns.
    SceneOptions small = o;
    small.nebula_radius = 60.0;
    const Scene inside = build(small);
    ParameterSet near_capped = settings(inside, 60.0);
    ParameterSet near_uncapped = near_capped;
    near_uncapped.set("ring_cap", false);
    const Run near_with = run(inside.image, near_capped);
    const Run near_without = run(inside.image, near_uncapped);
    REQUIRE(near_with.findings != nullptr);
    REQUIRE(near_without.findings != nullptr);
    // Measured: 14.5 % of the pixels more than 2 widths below the background without the cap,
    // 3.0 % with it, against 2.4 % beyond the reach.
    CHECK(near_without.findings->below_background[0] > 0.11);
    CHECK(near_with.findings->below_background[0] < 0.06);
    CHECK(near_with.findings->below_background_beyond[0] < 0.04);
    CHECK(near_with.cautions.empty());
    REQUIRE(near_without.cautions.size() == 1);
    CHECK_THAT(near_without.cautions[0], ContainsSubstring("is larger) in the image, against"));
    CHECK(near_without.findings->caution_kinds == std::vector{HaloCaution::below_background});
    CHECK(near_without.findings->warnings == near_without.cautions);
}

TEST_CASE("halo_removal tapers the model to nothing at the reach", "[halo_removal]") {
    const Scene scene = build(SceneOptions{});
    ParameterSet set = settings(scene, 120.0);
    set.set("result", std::string("model"));
    const Run result = run(scene.image, set);
    REQUIRE(result.findings != nullptr);
    const SceneOptions& o = scene.options;
    const auto model = result.image.plane(0);
    double largest_step = 0.0;
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 0; x + 1 < o.width; ++x) {
            const double r = scene.distance(x, y);
            const std::size_t i = y * o.width + x;
            if (r >= 120.0) {
                CHECK(model[i] == 0.0F);
            }
            if (r > 90.0 && r < 125.0) {
                largest_step = std::max(
                    largest_step, std::abs(static_cast<double>(model[i + 1]) - model[i]) / o.noise);
            }
        }
    }
    // Measured: at most 0.06 noise widths from one pixel to the next.
    CHECK(largest_step < 0.15);
    // The model the taper takes to nothing is not nothing: in 2-pixel rings from 80 pixels out
    // it stands above 0.1 noise widths, and falls to 0 at the reach.
    std::vector<double> sums(20, 0.0);
    std::vector<double> counts(20, 0.0);
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 0; x < o.width; ++x) {
            const double r = scene.distance(x, y);
            if (r >= 80.0 && r < 120.0) {
                const auto bin = static_cast<std::size_t>((r - 80.0) / 2.0);
                sums[bin] += model[y * o.width + x];
                counts[bin] += 1.0;
            }
        }
    }
    CHECK(sums[0] / counts[0] / o.noise > 0.1);
    // Within the taper, from 0.85 times the reach on, it falls from ring to ring.
    for (std::size_t b = 12; b < sums.size(); ++b) {
        CAPTURE(b);
        CHECK(sums[b] / counts[b] <= sums[b - 1] / counts[b - 1]);
    }
}

TEST_CASE("halo_removal shares one shape among the channels or measures each on its own",
          "[halo_removal]") {
    SceneOptions o;
    o.channels = 3;
    const Scene same = build(o);
    const Run shared = run(same.image, settings(same));
    REQUIRE(shared.findings != nullptr);
    REQUIRE(shared.findings->shared);
    REQUIRE(shared.findings->amplitudes.size() == 3);
    const std::vector<double>& a = shared.findings->amplitudes;
    // Measured: 0.702 and 0.452 for 0.7 and 0.45; at the pixels at most 0.11 noise widths.
    CHECK(std::abs(a[1] / a[0] - 0.7) < 0.015);
    CHECK(std::abs(a[2] / a[0] - 0.45) < 0.015);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(error(same, shared.image, c, 20.0, 200.0).rms < 0.25);
    }
    // Every channel's fit is the shared shape's; the rings carry the profile of the sum the shape
    // was measured from, with the shape's fit.
    REQUIRE(shared.findings->fits.size() == 3);
    for (const starbench::HaloFit& fit : shared.findings->fits) {
        CHECK(fit.fitted == shared.findings->fitted);
        CHECK(fit.alpha == shared.findings->alpha);
        CHECK(fit.r0 == shared.findings->r0);
        CHECK(fit.blend_radius == shared.findings->blend_radius);
    }
    std::size_t summed = 0;
    for (const starbench::HaloRing& ring : shared.findings->rings) {
        if (!std::isfinite(ring.shared_median)) {
            continue;
        }
        ++summed;
        // The halo is the same shape in every channel: the median of the sum lies close to the
        // sum of the medians.
        const double sum = ring.median[0] + ring.median[1] + ring.median[2];
        CHECK(std::abs(ring.shared_median - sum) <= 0.05 * std::abs(sum) + 3.0 * o.noise);
        CHECK(std::isfinite(ring.shared_fit) == shared.findings->fitted);
    }
    CHECK(summed + 2 >= shared.findings->rings.size());

    o.alphas = {2.3, 2.6, 3.0};
    const Scene coloured = build(o);
    ParameterSet independent_set = settings(coloured);
    independent_set.set("channels", std::string("independent"));
    const Run one = run(coloured.image, settings(coloured));
    const Run each = run(coloured.image, independent_set);
    REQUIRE(each.findings != nullptr);
    CHECK_FALSE(each.findings->shared);
    // Each channel's own fit: the exponents follow those of the scene; the summary above them is
    // the first channel's, and the rings carry no shared profile.
    REQUIRE(each.findings->fits.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        REQUIRE(each.findings->fits[c].fitted);
        CHECK(each.findings->fits[c].blend_radius > 0.0);
    }
    CHECK(each.findings->fits[0].alpha < each.findings->fits[1].alpha);
    CHECK(each.findings->fits[1].alpha < each.findings->fits[2].alpha);
    CHECK(each.findings->alpha == each.findings->fits[0].alpha);
    CHECK(each.findings->r0 == each.findings->fits[0].r0);
    for (const starbench::HaloRing& ring : each.findings->rings) {
        CHECK(std::isnan(ring.shared_median));
        CHECK(std::isnan(ring.shared_fit));
    }
    // A halo whose exponent changes with the colour: measured on its own, the red channel's
    // error at the pixels falls from 0.41 to 0.23 noise widths; the others stay below 0.09.
    CHECK(error(coloured, each.image, 0, 20.0, 200.0).rms <
          0.75 * error(coloured, one.image, 0, 20.0, 200.0).rms);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(error(coloured, each.image, c, 20.0, 200.0).rms < 0.35);
    }
}

TEST_CASE("halo_removal: the halo model and the corrected image add up to the input",
          "[halo_removal]") {
    SceneOptions o;
    o.channels = 3;
    o.neighbours = 20;
    const Scene scene = build(o);
    for (const double strength : {1.0, 0.5}) {
        CAPTURE(strength);
        ParameterSet corrected_set = settings(scene);
        corrected_set.set("strength", strength);
        ParameterSet model_set = corrected_set;
        model_set.set("result", std::string("model"));
        const Run corrected = run(scene.image, corrected_set);
        const Run model = run(scene.image, model_set);
        std::size_t wrong = 0;
        std::size_t apart = 0;
        for (std::size_t c = 0; c < 3; ++c) {
            const auto in = scene.image.plane(c);
            const auto out = corrected.image.plane(c);
            const auto layer = model.image.plane(c);
            for (std::size_t i = 0; i < in.size(); ++i) {
                if (static_cast<float>(static_cast<double>(in[i]) - layer[i]) != out[i]) {
                    ++wrong;
                }
                // The corrected image plus the model gives the input back, to the rounding of
                // the subtraction.
                const double sum = static_cast<double>(out[i]) + static_cast<double>(layer[i]);
                if (std::abs(sum - static_cast<double>(in[i])) >
                    std::abs(static_cast<double>(in[i])) * 1.2e-7) {
                    ++apart;
                }
            }
        }
        CHECK(wrong == 0);
        CHECK(apart == 0);
        CHECK(model.cautions.empty());
        // The model itself is the halo, at the strength asked: the model image against the true
        // halo, in noise widths.
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            double sum = 0.0;
            double count = 0.0;
            const std::size_t pixels = o.width * o.height;
            for (std::size_t y = 0; y < o.height; ++y) {
                for (std::size_t x = 0; x < o.width; ++x) {
                    const std::size_t i = y * o.width + x;
                    const double r = scene.distance(x, y);
                    if (r >= 20.0 && r < 120.0 && scene.unjudged[i] == 0) {
                        sum += static_cast<double>(model.image.plane(c)[i]) -
                               strength * scene.halo[c * pixels + i];
                        count += 1.0;
                    }
                }
            }
            CHECK(std::abs(sum / count / o.noise) < 0.25);
        }

        Image image = scene.image;
        const Image kept = removal().apply_keeping_model(image, corrected_set);
        CHECK(starbench::test::identical(image, corrected.image));
        CHECK(kept.samples().size() == model.image.samples().size());
        CHECK(std::equal(kept.samples().begin(), kept.samples().end(),
                         model.image.samples().begin()));
    }
    // Half the strength subtracts half the model.
    ParameterSet full = settings(scene);
    full.set("result", std::string("model"));
    ParameterSet half = full;
    half.set("strength", 0.5);
    const Run full_model = run(scene.image, full);
    const Run half_model = run(scene.image, half);
    double largest = 0.0;
    for (std::size_t i = 0; i < full_model.image.samples().size(); ++i) {
        largest = std::max(
            largest, std::abs(0.5 * full_model.image.samples()[i] - half_model.image.samples()[i]));
    }
    CHECK(largest < 1.0e-7);
}

TEST_CASE("halo_removal leaves pixels without a value as they are", "[halo_removal]") {
    SceneOptions o;
    o.holes = true;
    const Scene scene = build(o);
    const Run result = run(scene.image, settings(scene));
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->measured);
    const auto in = scene.image.plane(0);
    const auto out = result.image.plane(0);
    for (std::size_t i = 0; i < in.size(); ++i) {
        CHECK(std::isnan(in[i]) == std::isnan(out[i]));
    }
    const double inner = 1.5 * result.findings->core_radius;
    const Error near = error(scene, result.image, 0, inner, 60.0);
    const Error middle = error(scene, result.image, 0, 60.0, 120.0);
    const Error far = error(scene, result.image, 0, 120.0, 200.0);
    // Measured: |bias| 0.11, 0.09, 0.09, as without the holes; bounds as there.
    CHECK(std::abs(near.bias) < 0.3);
    CHECK(std::abs(middle.bias) < 0.25);
    CHECK(std::abs(far.bias) < 0.2);
}

TEST_CASE("halo_removal measures a star near the edge of the frame", "[halo_removal]") {
    SceneOptions o;
    o.x = 30.4;
    o.y = 250.6;
    const Scene scene = build(o);
    const Run result = run(scene.image, settings(scene));
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->measured);
    REQUIRE(result.cautions.size() == 1);
    CHECK_THAT(result.cautions[0], ContainsSubstring("crosses the edge of the frame"));
    CHECK(result.findings->caution_kinds == std::vector{HaloCaution::edge});
    CHECK(std::abs(result.findings->edge_distance - 30.4) < 0.1);
    CHECK(result.findings->warnings == result.cautions);
    for (const float v : result.image.plane(0)) {
        CHECK(std::isfinite(v));
    }
    const double inner = 1.5 * result.findings->core_radius;
    const Error near = error(scene, result.image, 0, inner, 60.0);
    const Error middle = error(scene, result.image, 0, 60.0, 120.0);
    const Error far = error(scene, result.image, 0, 120.0, 200.0);
    // Measured: |bias| 0.11, 0.10, 0.09; bounds as for a star in the middle.
    CHECK(std::abs(near.bias) < 0.3);
    CHECK(std::abs(middle.bias) < 0.25);
    CHECK(std::abs(far.bias) < 0.2);
}

TEST_CASE("halo_removal judges the edge from the centre the rings are measured about",
          "[halo_removal]") {
    // A free halo centre 10 pixels from the star: towards the left edge, the reach of 100
    // pixels crosses it though the star lies 105 pixels from it; away from the edge, it does not
    // though the star lies 95 pixels from it.
    for (const double shift : {-10.0, 10.0}) {
        CAPTURE(shift);
        SceneOptions o;
        o.x = 100.3 - shift / 2.0;
        o.halo_dx = shift;
        const Scene scene = build(o);
        ParameterSet set = settings(scene, 100.0);
        set.set("free_centre", true);
        const Run result = run(scene.image, set);
        REQUIRE(result.findings != nullptr);
        REQUIRE(result.findings->measured);
        CHECK(std::abs(result.findings->halo_x - (o.x + shift)) < 0.5);
        const auto& kinds = result.findings->caution_kinds;
        const bool edge = std::find(kinds.begin(), kinds.end(), HaloCaution::edge) != kinds.end();
        CHECK(edge == (shift < 0.0));
        if (edge) {
            CHECK(std::abs(result.findings->edge_distance - (o.x + shift)) < 0.5);
        }
    }
}

TEST_CASE("halo_removal finds its reach from the profile", "[halo_removal]") {
    const Scene scene = build(SceneOptions{});
    const Run result = run(scene.image, settings(scene, 0.0));
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->reach_automatic);
    const double inner = 1.5 * result.findings->core_radius;
    const Error near = error(scene, result.image, 0, inner, 60.0);
    const Error middle = error(scene, result.image, 0, 60.0, 120.0);
    // Measured: a reach of 237 pixels, where the halo has fallen to 0.06 noise widths; |bias|
    // 0.09 and 0.07.
    CHECK(std::abs(near.bias) < 0.25);
    CHECK(std::abs(middle.bias) < 0.2);
    CHECK(result.cautions.empty());
    // The reach follows the profile and the noise: the radius at which the true halo falls by
    // 0.05 noise widths over a doubling of the radius, for the noise of the scene and for a
    // third of it, which moves it out by about (1 / 0.3)^(1 / 2.6), on a frame large enough for
    // both.
    for (const double noise : {0.001, 0.0003}) {
        CAPTURE(noise);
        SceneOptions o;
        o.width = 1024;
        o.height = 1024;
        o.x = 512.3;
        o.y = 511.8;
        o.noise = noise;
        const Scene quiet = build(o);
        const Run found = run(quiet.image, settings(quiet, 0.0));
        REQUIRE(found.findings != nullptr);
        const auto halo = [&](double r) {
            return o.amplitude * std::pow(1.0 + (r / o.r0) * (r / o.r0), -o.alpha / 2.0);
        };
        double expected = 16.0;
        while (halo(expected) - halo(2.0 * expected) > 0.05 * noise) {
            expected *= 1.001;
        }
        CAPTURE(expected, found.findings->reach);
        // Measured: 244 and 385 pixels for 237 and 376.
        CHECK(found.findings->reach > 0.8 * expected);
        CHECK(found.findings->reach < 1.25 * expected);
    }
}

TEST_CASE("halo_removal does not depend on the number of threads", "[halo_removal]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    SceneOptions o;
    o.width = 400;
    o.height = 360;
    o.x = 190.7;
    o.y = 170.2;
    o.channels = 3;
    o.neighbours = 30;
    o.spikes = 0.05;
    o.holes = true;
    o.halo_dx = 2.0;
    const Scene scene = build(o);
    for (const bool independent : {false, true}) {
        CAPTURE(independent);
        ParameterSet set = settings(scene, 0.0);
        set.set("free_centre", true);
        set.set("pixel_clamp", true);
        set.set("channels", std::string(independent ? "independent" : "shared"));
        const Run single = run(scene.image, set, 1);
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            const Run multi = run(scene.image, set, threads);
            CHECK(starbench::test::identical(single.image, multi.image));
            CHECK(single.cautions == multi.cautions);
        }
    }
}

TEST_CASE("halo_removal measures far from the star on no grid that a pattern could fall on",
          "[halo_removal]") {
    // Beyond 512 pixels from the star the measurements take one pixel in 4 or more. A periodic
    // pattern there, on every second column and row (as a mask or a defect of the sensor can
    // be), takes a quarter of the pixels taken, not all or none of them.
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    SceneOptions o;
    o.width = 1600;
    o.height = 1600;
    o.x = 800.3;
    o.y = 799.8;
    const Scene scene = build(o);
    const auto patterned = [&](float value, bool add) {
        Image image = scene.image;
        for (std::size_t y = 0; y < o.height; y += 2) {
            for (std::size_t x = 0; x < o.width; x += 2) {
                if (scene.distance(x, y) > 560.0) {
                    float& sample = image.plane(0)[y * o.width + x];
                    sample = add ? sample + value : value;
                }
            }
        }
        return image;
    };
    SECTION("pixels without a value") {
        const Image image = patterned(std::numeric_limits<float>::quiet_NaN(), false);
        const Run result = run(image, settings(scene, 600.0));
        REQUIRE(result.findings != nullptr);
        CHECK(result.findings->measured);
        CHECK(result.cautions.empty());
        // The same for every number of threads.
        for (const unsigned threads : {1U, 5U, cores}) {
            CAPTURE(threads);
            const Run other = run(image, settings(scene, 600.0), threads);
            CHECK(starbench::test::identical(result.image, other.image));
        }
    }
    SECTION("pixels 2 noise widths brighter") {
        const Image image = patterned(static_cast<float>(2.0 * o.noise), true);
        const Run result = run(image, settings(scene, 600.0));
        REQUIRE(result.findings != nullptr);
        REQUIRE(result.findings->measured);
        // A quarter of the sky 2 noise widths brighter lifts its robust level by about half a
        // noise width (measured: 0.46); on the grid it would be lifted by 2.
        CHECK(std::abs(result.findings->background[0] - o.sky) < 1.0 * o.noise);
    }
}

TEST_CASE("halo_removal stops when cancelled and leaves the image as it was", "[halo_removal]") {
    const Scene scene = build(SceneOptions{});
    const ParameterSet set = settings(scene, 0.0);
    std::size_t total = 0;
    {
        ExecutionContext context;
        context.thread_limit = 1;
        context.progress = [&](double) { ++total; };
        Image image = scene.image;
        removal().apply(image, set, context);
    }
    REQUIRE(total > 3);
    for (const std::size_t at : {std::size_t{1}, total / 2, total - 1}) {
        CAPTURE(at);
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.thread_limit = 1;
        context.cancel = &cancel;
        std::size_t reports = 0;
        context.progress = [&](double) {
            if (++reports == at) {
                cancel = true;
            }
        };
        Image image = scene.image;
        CHECK_THROWS_AS(removal().apply(image, set, context), starbench::ProcessCancelled);
        CHECK(reports == at);
        CHECK(starbench::test::identical(image, scene.image));
    }
}

TEST_CASE("halo_removal keeps the overlay of a mask in many pieces small", "[halo_removal]") {
    // Every eighth column clipped across the frame: some 125000 runs of clipped pixels in the
    // measured box. The findings keep 100000 of them and say that they are cut; every clipped
    // pixel stays as it was.
    SceneOptions o;
    o.width = 1024;
    o.height = 1024;
    o.x = 512.3;
    o.y = 511.8;
    Scene scene = build(o);
    // Above the star's peak: the highest samples of the image.
    constexpr float clip = 1.0F;
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 3; x < o.width; x += 8) {
            scene.image.plane(0)[y * o.width + x] = clip;
        }
    }
    const Run result = run(scene.image, settings(scene, 400.0));
    REQUIRE(result.findings != nullptr);
    CHECK_FALSE(result.findings->overlay_complete);
    CHECK(result.findings->clipped.size() == 100000);
    CHECK(result.findings->masked.size() <= 100000);
    std::size_t changed = 0;
    for (std::size_t i = 0; i < o.width * o.height; ++i) {
        if (scene.image.plane(0)[i] == clip && !same_bits(result.image.plane(0)[i], clip)) {
            ++changed;
        }
    }
    CHECK(changed == 0);
    // A plain scene keeps all of its lists.
    const Scene plain = build(SceneOptions{});
    const Run whole = run(plain.image, settings(plain));
    REQUIRE(whole.findings != nullptr);
    CHECK(whole.findings->overlay_complete);
}

TEST_CASE("halo_removal can be cancelled in the centre search about a large plateau",
          "[halo_removal]") {
    // A plateau of about 75 pixels: each trial centre of the search compares some 50000 pairs.
    SceneOptions o;
    o.core_peak = 1000.0;
    o.core_sigma = 20.0;
    o.clip = 0.8;
    const Scene scene = build(o);
    const ParameterSet set = settings(scene);
    // The search reports its progress row by row of its trials (the first 2 % of the step).
    std::vector<double> fractions;
    {
        ExecutionContext context;
        context.thread_limit = 1;
        context.progress = [&](double fraction) { fractions.push_back(fraction); };
        Image image = scene.image;
        removal().apply(image, set, context);
    }
    const auto in_search = static_cast<std::size_t>(std::count_if(
        fractions.begin(), fractions.end(), [](double f) { return f > 0.0 && f < 0.02; }));
    CHECK(in_search > 30);
    // A cancel at one of those reports ends the step before the next.
    for (const std::size_t at : {std::size_t{3}, std::size_t{20}}) {
        CAPTURE(at);
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.thread_limit = 1;
        context.cancel = &cancel;
        std::vector<double> seen;
        context.progress = [&](double fraction) {
            seen.push_back(fraction);
            if (seen.size() == at) {
                cancel = true;
            }
        };
        Image image = scene.image;
        CHECK_THROWS_AS(removal().apply(image, set, context), starbench::ProcessCancelled);
        REQUIRE(seen.size() == at);
        CHECK(seen.back() > 0.0);
        CHECK(seen.back() < 0.02);
        CHECK(starbench::test::identical(image, scene.image));
    }
}

TEST_CASE("halo_removal warns about what it cannot measure well", "[halo_removal]") {
    SECTION("a stretched image") {
        SceneOptions o;
        o.sky = 0.3;
        const Scene scene = build(o);
        const Run result = run(scene.image, settings(scene));
        REQUIRE(result.cautions.size() == 1);
        CHECK_THAT(result.cautions[0], ContainsSubstring("looks stretched"));
        REQUIRE(result.findings != nullptr);
        CHECK(result.findings->caution_kinds == std::vector{HaloCaution::stretched});
        CHECK(result.findings->measured);
        CHECK(result.findings->warnings == result.cautions);
    }
    SECTION("no star at the position") {
        const Scene scene = build(SceneOptions{});
        ParameterSet set = settings(scene);
        set.set("x", 400.0);
        set.set("y", 120.0);
        const Run result = run(scene.image, set);
        REQUIRE(result.findings != nullptr);
        CHECK_FALSE(result.findings->star_found);
        REQUIRE_FALSE(result.cautions.empty());
        CHECK_THAT(result.cautions[0], ContainsSubstring("no star stands out"));
        CHECK(result.findings->caution_kinds.front() == HaloCaution::no_star);
    }
    SECTION("the halo centre at its bound") {
        SceneOptions o;
        o.halo_dx = 9.0;
        const Scene scene = build(o);
        ParameterSet set = settings(scene);
        set.set("free_centre", true);
        set.set("centre_bound", 3.0);
        const Run result = run(scene.image, set);
        REQUIRE_FALSE(result.cautions.empty());
        CHECK_THAT(result.cautions[0], ContainsSubstring("at the bound of 3 pixels"));
        REQUIRE(result.findings != nullptr);
        CHECK(result.findings->caution_kinds.front() == HaloCaution::centre_at_bound);
        CHECK(result.findings->centre_bound == 3.0);
    }
    SECTION("no room outside the core") {
        SceneOptions o;
        o.width = 24;
        o.height = 20;
        o.x = 12.2;
        o.y = 10.1;
        const Scene scene = build(o);
        const Run result = run(scene.image, settings(scene, 6.0));
        REQUIRE(result.findings != nullptr);
        CHECK_FALSE(result.findings->measured);
        REQUIRE_FALSE(result.cautions.empty());
        CHECK_THAT(result.cautions.back(), ContainsSubstring("the halo could not be measured"));
        CHECK(result.findings->caution_kinds.back() == HaloCaution::no_room);
        CHECK(result.findings->caution_kinds.size() == result.cautions.size());
        CHECK_THAT(result.cautions.back(), ContainsSubstring("The image is left as it is."));
        CHECK(starbench::test::identical(result.image, scene.image));
        // With Result: Halo model the model is 0, and the caution says so.
        ParameterSet model_set = settings(scene, 6.0);
        model_set.set("result", std::string("model"));
        const Run model = run(scene.image, model_set);
        REQUIRE_FALSE(model.cautions.empty());
        CHECK_THAT(model.cautions.back(), ContainsSubstring("The model is 0."));
        CHECK(std::all_of(model.image.samples().begin(), model.image.samples().end(),
                          [](float v) { return v == 0.0F; }));
    }
    SECTION("no sky beyond the reach") {
        const Scene scene = build(SceneOptions{});
        Image image = scene.image;
        // From just inside the reach: the centre found differs from the given by a fraction of
        // a pixel.
        set_annulus(image, scene.options.x, scene.options.y, 99.0, 1000.0,
                    std::numeric_limits<float>::quiet_NaN());
        const Run result = run(image, settings(scene, 100.0));
        REQUIRE(result.findings != nullptr);
        CHECK_FALSE(result.findings->measured);
        CHECK(result.findings->caution_kinds == std::vector{HaloCaution::no_background});
        REQUIRE(result.cautions.size() == 1);
        CHECK_THAT(result.cautions[0], ContainsSubstring("fewer than 3 pixels of sky"));
        CHECK(starbench::test::identical(result.image, image));
    }
    SECTION("no rings with pixels") {
        const Scene scene = build(SceneOptions{});
        Image image = scene.image;
        set_annulus(image, scene.options.x, scene.options.y, 6.0, 100.0,
                    std::numeric_limits<float>::quiet_NaN());
        const Run result = run(image, settings(scene, 100.0));
        REQUIRE(result.findings != nullptr);
        CHECK_FALSE(result.findings->measured);
        REQUIRE_FALSE(result.findings->caution_kinds.empty());
        CHECK(result.findings->caution_kinds.back() == HaloCaution::no_rings);
        CHECK_THAT(result.cautions.back(), ContainsSubstring("fewer than 3 rings"));
        CHECK(starbench::test::identical(result.image, image));
    }
    SECTION("a reach beyond the frame") {
        const Scene scene = build(SceneOptions{});
        const Run result = run(scene.image, settings(scene, 2000.0));
        REQUIRE(result.findings != nullptr);
        CHECK_FALSE(result.findings->measured);
        CHECK(result.findings->caution_kinds ==
              std::vector{HaloCaution::edge, HaloCaution::no_background});
        CHECK(starbench::test::identical(result.image, scene.image));
    }
    SECTION("samples not scaled to the range 0 to 1 are not taken for stretched") {
        SceneOptions o;
        o.sky = 1.5;
        const Scene scene = build(o);
        const Run result = run(scene.image, settings(scene));
        REQUIRE(result.findings != nullptr);
        CHECK(result.findings->measured);
        CHECK(result.cautions.empty());
    }
}

TEST_CASE("halo_removal subtracts nothing at strength 0", "[halo_removal]") {
    const Scene scene = build(SceneOptions{});
    ParameterSet set = settings(scene);
    set.set("strength", 0.0);
    const Run result = run(scene.image, set);
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->measured);
    CHECK(starbench::test::identical(result.image, scene.image));
    set.set("result", std::string("model"));
    const Run model = run(scene.image, set);
    CHECK(std::all_of(model.image.samples().begin(), model.image.samples().end(),
                      [](float v) { return v == 0.0F; }));
}

TEST_CASE("halo_removal: its pixel clamp keeps each pixel it lowers at or above the background",
          "[halo_removal]") {
    SceneOptions o;
    o.nebula = 0.004;
    const Scene scene = build(o);
    ParameterSet clamped_set = settings(scene);
    clamped_set.set("pixel_clamp", true);
    const Run clamped = run(scene.image, clamped_set);
    const Run plain = run(scene.image, settings(scene));
    REQUIRE(clamped.findings != nullptr);
    const double background = clamped.findings->background[0];
    std::size_t below = 0;
    std::size_t lowered = 0;
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 0; x < o.width; ++x) {
            const std::size_t i = y * o.width + x;
            const double in = scene.image.plane(0)[i];
            const double out = clamped.image.plane(0)[i];
            if (out < in) {
                ++lowered;
                // The plane's tilt over the reach is below 1e-5 here.
                below += out < std::min(in, background) - 5.0e-5 ? 1U : 0U;
            }
        }
    }
    CHECK(lowered > 50000);
    CHECK(below == 0);
    // The clamp acts: measured 42 % of the pixels lowered by it.
    CHECK(clamped.findings->pixels_clamped[0] > 0.2);
    CHECK_FALSE(starbench::test::identical(clamped.image, plain.image));
}

TEST_CASE("halo_removal does not take the photon noise of a bright halo for over-subtraction",
          "[halo_removal]") {
    // The noise near the star grows with the halo's light; within the reach a pixel is judged
    // against the noise of its ring where that is larger than the background's width.
    SceneOptions o;
    o.photon = 4.0e-4;
    const Scene scene = build(o);
    const Run result = run(scene.image, settings(scene, 60.0));
    REQUIRE(result.findings != nullptr);
    CHECK(result.findings->measured);
    // Measured: 1.2 % within the reach; with the background's width alone it would be far more.
    CHECK(result.findings->below_background[0] < 0.05);
    CHECK(result.cautions.empty());
}

TEST_CASE("halo_removal says what it did not obtain", "[halo_removal]") {
    SECTION("no fit with fewer than 5 rings") {
        const Scene scene = build(SceneOptions{});
        const Run first = run(scene.image, settings(scene));
        REQUIRE(first.findings != nullptr);
        const double reach = 1.5 * first.findings->core_radius + 3.6;
        const Run result = run(scene.image, settings(scene, reach));
        REQUIRE(result.findings != nullptr);
        CHECK(result.findings->measured);
        CHECK(result.findings->rings.size() < 5);
        CHECK_FALSE(result.findings->fitted);
        CHECK(std::isnan(result.findings->alpha));
        CHECK(std::isnan(result.findings->r0));
        // The model follows the rings throughout: the blend lies at the reach.
        CHECK(result.findings->blend_radius == result.findings->reach);
    }
    SECTION("the fit from the first ring on") {
        // A halo that stands below 2 times the scatter of every ring.
        SceneOptions o;
        o.amplitude = 0.002;
        const Scene scene = build(o);
        const Run result = run(scene.image, settings(scene, 100.0));
        REQUIRE(result.findings != nullptr);
        CHECK(result.findings->fitted);
        CHECK(std::isfinite(result.findings->alpha));
        CHECK(result.findings->blend_radius == 1.5 * result.findings->core_radius);
    }
}

namespace {

/// A run with Reflection disc on.
Run run_with_disc(const Scene& scene, unsigned threads = 0) {
    ParameterSet set = settings(scene);
    set.set("disc", true);
    return run(scene.image, set, threads);
}

/// The scene of the disc tests: a disc of amplitude 0.004 (4 noise widths) and outer radius 60
/// about the star, with a hole of 22 pixels and its centre 14 pixels right of and 9 above the
/// star's.
SceneOptions disc_scene() {
    SceneOptions o;
    o.disc = {0.004};
    o.disc_inner = 22.0;
    o.disc_dx = 14.0;
    o.disc_dy = -9.0;
    return o;
}

/// Checks the disc found against the scene's: its centre within 0.3 pixels, its outer radius within
/// 0.5, its hole within 1 (or none), its softness within the bounds and each channel's amplitude
/// within share of the truth.
void check_disc(const HaloRemovalFindings& findings, const SceneOptions& o, double share) {
    const starbench::HaloDisc& d = findings.disc;
    CHECK(d.sought);
    CHECK(d.edge_found);
    REQUIRE(d.found);
    CHECK(std::abs(d.x - o.x - o.disc_dx) < 0.3);
    CHECK(std::abs(d.y - o.y - o.disc_dy) < 0.3);
    CHECK(std::abs(d.outer - o.disc_outer) < 0.5);
    CHECK(std::abs(d.inner - o.disc_inner) < 1.0);
    CHECK(d.softness > 0.6 * o.disc_edge);
    CHECK(d.softness < 1.5 * o.disc_edge);
    CHECK(d.edge_significance >= starbench::halo_disc_edge_level);
    CHECK_FALSE(d.at_bound);
    CHECK_FALSE(d.at_limit);
    REQUIRE(d.amplitude.size() == o.channels);
    REQUIRE(d.significance.size() == o.channels);
    for (std::size_t c = 0; c < o.channels; ++c) {
        CAPTURE(c);
        const double truth = o.disc[c % o.disc.size()];
        CHECK(std::abs(d.amplitude[c] - truth) < share * truth);
        CHECK(d.amplitude[c] == d.fitted[c]);
        CHECK(d.significance[c] >= starbench::halo_disc_amplitude_level);
    }
}

} // namespace

TEST_CASE("halo_removal fits a reflection disc with the wing and subtracts it", "[halo_removal]") {
    struct Case {
        const char* name;
        SceneOptions options;
        double share;
    };
    std::vector<Case> cases;
    SceneOptions concentric;
    concentric.disc = {0.004};
    cases.push_back({"concentric, no hole", concentric, 0.08});
    SceneOptions hole = concentric;
    hole.disc_inner = 30.0;
    cases.push_back({"concentric, with a hole", hole, 0.12});
    cases.push_back({"off the star, with a hole", disc_scene(), 0.06});
    SceneOptions coloured = disc_scene();
    coloured.channels = 3;
    coloured.disc = {0.001, 0.003, 0.006};
    cases.push_back({"coloured", coloured, 0.1});
    SceneOptions sloped = disc_scene();
    sloped.ramp_x = 4e-5;
    sloped.ramp_y = -2e-5;
    cases.push_back({"on a sloped sky", sloped, 0.06});
    SceneOptions neighbour = disc_scene();
    neighbour.placed = {{neighbour.x + 14.0 + 60.0, neighbour.y - 9.0, 0.3}};
    cases.push_back({"a neighbour on the edge", neighbour, 0.06});
    SceneOptions faint = disc_scene();
    faint.disc = {0.0012};
    cases.push_back({"faint", faint, 0.06});
    for (const Case& c : cases) {
        CAPTURE(c.name);
        const Scene scene = build(c.options);
        const Run result = run_with_disc(scene);
        REQUIRE(result.findings != nullptr);
        // Measured: centres within 0.1 pixels, outer radii 60.1, holes within 0.3 pixels (the
        // faint disc's hole, 22 pixels at 1.2 noise widths, within 0.6), amplitudes within 3 %
        // (5 % with a hole on the star's centre, whose wing takes part of it; 7 % for the faintest
        // colour); bounds about twice that.
        SceneOptions truth = c.options;
        if (std::string_view(c.name) == "faint") {
            // A hole this faint may stay unseen: the disc is subtracted whole there.
            if (result.findings->disc.inner == 0.0) {
                truth.disc_inner = 0.0;
            }
        }
        check_disc(*result.findings, truth, c.share);
        CHECK(std::none_of(result.cautions.begin(), result.cautions.end(), [](const auto& text) {
            return text.find("disc") != std::string::npos;
        }));
        // What is left against the truth over the rings from the core's ramp to 180 pixels and
        // over those about the disc's edge. Measured: |bias| at most 0.16 noise widths, rings
        // at most 0.17, root mean square at most 0.18 (0.26 about the edge); without the option
        // the disc off the star's centre leaves 0.9 widths root mean square.
        const double inner = 1.5 * result.findings->core_radius;
        for (std::size_t ch = 0; ch < c.options.channels; ++ch) {
            CAPTURE(ch);
            const Error all = error(scene, result.image, ch, inner, 180.0);
            const Error edge = error(scene, result.image, ch, 50.0, 72.0);
            CHECK(std::abs(all.bias) < 0.3);
            CHECK(all.rings < 0.4);
            CHECK(all.rms < 0.3);
            CHECK(edge.rms < 0.4);
        }
        // The findings' rings give the disc's part.
        bool disc_in_rings = false;
        for (const starbench::HaloRing& ring : result.findings->rings) {
            REQUIRE(ring.disc.size() == c.options.channels);
            disc_in_rings = disc_in_rings || ring.disc[0] > 0.0;
        }
        CHECK(disc_in_rings);
    }

    // Without the option the disc off the star stays in part.
    const Scene scene = build(disc_scene());
    const Run plain = run(scene.image, settings(scene));
    REQUIRE(plain.findings != nullptr);
    CHECK_FALSE(plain.findings->disc.sought);
    CHECK(plain.findings->disc.amplitude.empty());
    const Error left = error(scene, plain.image, 0, 1.5 * plain.findings->core_radius, 180.0);
    CHECK(left.rms > 0.6);
}

TEST_CASE("halo_removal finds a disc from its given position", "[halo_removal]") {
    SceneOptions o = disc_scene();
    o.disc_dx = 40.0;
    o.disc_dy = 25.0;
    const Scene scene = build(o);
    ParameterSet set = settings(scene);
    set.set("disc", true);
    // Beyond the default bound of the star: given near its centre, with a bound of 8 pixels.
    set.set("disc_x", o.x + 43.0);
    set.set("disc_y", o.y + 22.0);
    set.set("disc_bound", 8.0);
    const Run result = run(scene.image, set);
    REQUIRE(result.findings != nullptr);
    check_disc(*result.findings, o, 0.06);
    CHECK(result.findings->disc.start_x == o.x + 43.0);
    CHECK(result.findings->disc.start_y == o.y + 22.0);
    CHECK(result.findings->disc.bound == 8.0);

    // Given too far off for its bound: the centre ends at the bound, which is a guess: nothing
    // of the disc is subtracted, and the process says so.
    set.set("disc_x", o.x + 52.0);
    set.set("disc_y", o.y + 25.0);
    set.set("disc_bound", 4.0);
    const Run far = run(scene.image, set);
    REQUIRE(far.findings != nullptr);
    CHECK_FALSE(far.findings->disc.found);
    const auto& kinds = far.findings->caution_kinds;
    const bool at_bound =
        std::find(kinds.begin(), kinds.end(), starbench::HaloCaution::disc_at_bound) != kinds.end();
    const bool none =
        std::find(kinds.begin(), kinds.end(), starbench::HaloCaution::no_disc) != kinds.end();
    CHECK(at_bound != none);
    CHECK(at_bound == far.findings->disc.at_bound);
    ParameterSet off = settings(scene);
    CHECK(starbench::test::identical(far.image, run(scene.image, off).image));
}

TEST_CASE("halo_removal subtracts no disc where none stands out", "[halo_removal]") {
    // A plain halo, and one over clouds (structure from 24 to 200 pixels, about two noise widths
    // across) that hold no disc: nothing is found, the image is that of the option off to the
    // bit, and the process says that it subtracted no disc.
    for (const double clouds : {0.0, 0.002}) {
        for (const unsigned seed : {1U, 2U, 3U}) {
            CAPTURE(clouds, seed);
            SceneOptions o;
            o.clouds = clouds;
            o.seed = seed;
            const Scene scene = build(o);
            const Run with = run_with_disc(scene);
            const Run without = run(scene.image, settings(scene));
            REQUIRE(with.findings != nullptr);
            const starbench::HaloDisc& d = with.findings->disc;
            CHECK(d.sought);
            CHECK_FALSE(d.found);
            CHECK(std::all_of(d.amplitude.begin(), d.amplitude.end(),
                              [](double a) { return a == 0.0; }));
            CHECK(starbench::test::identical(with.image, without.image));
            CHECK(std::find(with.findings->caution_kinds.begin(),
                            with.findings->caution_kinds.end(),
                            starbench::HaloCaution::no_disc) != with.findings->caution_kinds.end());
            CHECK(std::any_of(with.cautions.begin(), with.cautions.end(), [](const auto& text) {
                return text.find("no reflection disc stands out") != std::string::npos;
            }));
            for (const starbench::HaloRing& ring : with.findings->rings) {
                CHECK(ring.disc == std::vector<double>(o.channels, 0.0));
            }
        }
    }
}

TEST_CASE("halo_removal keeps the structure about a reflection disc", "[halo_removal]") {
    // The disc over clouds: the clouds stay about as well as without a disc, and much better than
    // with the disc left to the rings.
    SceneOptions o = disc_scene();
    o.clouds = 0.002;
    o.seed = 2;
    const Scene scene = build(o);
    const Run result = run_with_disc(scene);
    REQUIRE(result.findings != nullptr);
    const starbench::HaloDisc& d = result.findings->disc;
    REQUIRE(d.found);
    CHECK(std::abs(d.x - o.x - o.disc_dx) < 0.5);
    CHECK(std::abs(d.y - o.y - o.disc_dy) < 2.5);
    CHECK(std::abs(d.outer - o.disc_outer) < 1.0);
    CHECK(std::abs(d.amplitude[0] - 0.004) < 0.0008);
    // Measured: the root mean square of what is left against the truth 0.36 noise widths (0.25
    // for the clouds without a disc, 0.87 with the option off); the rings inside the disc lose
    // a noise width of the clouds as without a disc, where the halo's model takes them in part.
    const double inner = 1.5 * result.findings->core_radius;
    const Error all = error(scene, result.image, 0, inner, 180.0);
    CHECK(all.rms < 0.6);
    CHECK(std::abs(all.bias) < 0.4);
    const Error outside = error(scene, result.image, 0, 72.0, 180.0);
    CHECK(outside.rms < 0.3);
    const Run plain = run(scene.image, settings(scene));
    CHECK(error(scene, plain.image, 0, inner, 180.0).rms > 1.5 * all.rms);
}

TEST_CASE("halo_removal: its disc option is off by default and checks its position",
          "[halo_removal]") {
    const Process& process = removal();
    const ParameterSet defaults = process.default_parameters();
    CHECK_FALSE(defaults.boolean("disc"));
    CHECK(defaults.real("disc_x") == -1.0);
    CHECK(defaults.real("disc_y") == -1.0);
    CHECK(defaults.real("disc_bound") == 32.0);
    ParameterSet set = defaults;
    set.set("x", 100.0);
    set.set("y", 80.0);
    set.set("disc", true);
    CHECK_FALSE(process.check(set).has_value());
    set.set("disc_x", 120.0);
    const auto half = process.check(set);
    REQUIRE(half.has_value());
    CHECK_THAT(*half, ContainsSubstring("set both Disc x and Disc y"));
    set.set("disc_y", 96.0);
    CHECK_FALSE(process.check(set).has_value());
    const auto outside = process.check_for(set, starbench::ImageSize{128, 96, 1});
    REQUIRE(outside.has_value());
    CHECK_THAT(*outside, ContainsSubstring("the disc's position (120.0, 96.0) lies outside"));
    // With the option off its position is not looked at.
    set.set("disc", false);
    set.set("disc_y", -1.0);
    CHECK_FALSE(process.check(set).has_value());
    CHECK_FALSE(process.check_for(set, starbench::ImageSize{128, 96, 1}).has_value());
}

TEST_CASE("halo_removal fits its disc alike for every number of threads", "[halo_removal]") {
    SceneOptions o = disc_scene();
    o.channels = 3;
    o.disc = {0.002, 0.003, 0.004};
    const Scene scene = build(o);
    const Run one = run_with_disc(scene, 1);
    const Run many = run_with_disc(scene, 4);
    REQUIRE(one.findings != nullptr);
    REQUIRE(many.findings != nullptr);
    CHECK(one.findings->disc.found);
    CHECK(starbench::test::identical(one.image, many.image));
    CHECK(one.findings->disc.x == many.findings->disc.x);
    CHECK(one.findings->disc.outer == many.findings->disc.outer);
    CHECK(one.findings->disc.amplitude == many.findings->disc.amplitude);

    // The model and the corrected image add up to the input, the disc's part included.
    ParameterSet set = settings(scene);
    set.set("disc", true);
    set.set("result", std::string("model"));
    const Run model = run(scene.image, set);
    for (std::size_t c = 0; c < o.channels; ++c) {
        const auto input = scene.image.plane(c);
        const auto corrected = one.image.plane(c);
        const auto modelled = model.image.plane(c);
        std::size_t wrong = 0;
        for (std::size_t i = 0; i < input.size(); ++i) {
            if (static_cast<float>(static_cast<double>(input[i]) - modelled[i]) != corrected[i]) {
                ++wrong;
            }
        }
        CHECK(wrong == 0);
    }
}

// --- Several stars
// --------------------------------------------------------------------------------

namespace {

/// The settings for every star of a scene: the first as Star x and Star y, the others as More
/// stars.
ParameterSet all_stars(const Scene& scene, double reach = 0.0) {
    ParameterSet set = settings(scene, reach);
    std::vector<starbench::HaloStarPosition> more;
    for (const auto& star : scene.options.more) {
        more.push_back({star[0], star[1]});
    }
    set.set("more_stars", starbench::halo_stars_text(more));
    return set;
}

#if defined(__x86_64__) && defined(__GLIBC__)
/// A digest of the bits of every sample (FNV-1a over 32-bit words).
std::uint64_t digest(const Image& image) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (const float value : image.plane(c)) {
            hash ^= std::bit_cast<std::uint32_t>(value);
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}
#endif

/// A frame of 768 by 768 pixels with saturated stars on faint clouds.
SceneOptions field_scene() {
    SceneOptions o;
    o.width = 768;
    o.height = 768;
    o.clip = 0.6;
    o.core_peak = 2.0;
    o.clouds = 0.001;
    return o;
}

} // namespace

TEST_CASE("halo_removal reads and checks its list of stars", "[halo_removal]") {
    using starbench::read_halo_stars;
    const starbench::HaloStarList list = read_halo_stars(" 812.4, 300; 1520 988.5 ;\n3,4 ");
    CHECK(list.problem.empty());
    REQUIRE(list.positions.size() == 3);
    CHECK(list.positions[0] == starbench::HaloStarPosition{812.4, 300.0});
    CHECK(list.positions[1] == starbench::HaloStarPosition{1520.0, 988.5});
    CHECK(list.positions[2] == starbench::HaloStarPosition{3.0, 4.0});
    CHECK(starbench::halo_stars_text(list.positions) == "812.4, 300.0; 1520.0, 988.5; 3.0, 4.0");
    CHECK(read_halo_stars("").positions.empty());
    CHECK(read_halo_stars("  ").positions.empty());
    CHECK_FALSE(read_halo_stars("12").problem.empty());
    CHECK_FALSE(read_halo_stars("12, 13, 14").problem.empty());
    CHECK_FALSE(read_halo_stars("12, x").problem.empty());
    CHECK_FALSE(read_halo_stars("-1, 13").problem.empty());

    const Process& process = removal();
    ParameterSet set = process.default_parameters();
    CHECK(set.text("more_stars").empty());
    CHECK(set.choice("star_shape") == "each");
    set.set("x", 10.0);
    set.set("y", 10.0);
    set.set("more_stars", std::string("20, 30; 40"));
    REQUIRE(process.check(set).has_value());
    CHECK_THAT(*process.check(set), ContainsSubstring("More stars"));
    // At most halo_most_stars in all.
    std::vector<starbench::HaloStarPosition> many(starbench::halo_most_stars - 1, {20.0, 30.0});
    set.set("more_stars", starbench::halo_stars_text(many));
    CHECK_FALSE(process.check(set).has_value());
    many.push_back({20.0, 30.0});
    set.set("more_stars", starbench::halo_stars_text(many));
    CHECK(process.check(set).has_value());
    // Every position inside the image.
    set.set("more_stars", std::string("20, 30; 127.9, 95"));
    CHECK_FALSE(process.check_for(set, starbench::ImageSize{128, 96, 1}).has_value());
    set.set("more_stars", std::string("20, 30; 128, 95"));
    REQUIRE(process.check_for(set, starbench::ImageSize{128, 96, 1}).has_value());
    CHECK_THAT(*process.check_for(set, starbench::ImageSize{128, 96, 1}),
               ContainsSubstring("128.0, 95.0"));
}

TEST_CASE("halo_removal gives one star the result it gave before several stars", "[halo_removal]") {
    // The result of one star is that of the process before it took several, bit for bit: the
    // digests were taken from that version on these frames (with the C library of the build
    // machines; another one may round its functions otherwise, in the frame as in the process).
    SceneOptions o;
    o.channels = 3;
    o.clip = 0.6;
    o.core_peak = 2.0;
    o.clouds = 0.002;
    o.neighbours = 30;
    const Scene scene = build(o);
    ParameterSet set = settings(scene);
    const Run given = run(scene.image, set);
    set.set("reach", 0.0);
    set.set("free_centre", true);
    const Run automatic = run(scene.image, set);
    REQUIRE(given.findings != nullptr);
    REQUIRE(given.findings->stars.size() == 1);
    CHECK(given.findings->passes == 1);
    CHECK(given.findings->settled);
    CHECK_FALSE(given.findings->shape.sought);
#if defined(__x86_64__) && defined(__GLIBC__)
    CHECK(digest(scene.image) == 0xd4fdddaec7fa8d51ULL);
    CHECK(digest(given.image) == 0x47fe89bccd5303ffULL);
    CHECK(digest(automatic.image) == 0x8c93f0e17c0a93dfULL);
#endif
    // The star's entry is the run's findings.
    const HaloRemovalFindings& star = given.findings->stars.front();
    CHECK(star.star_x == given.findings->star_x);
    CHECK(star.reach == given.findings->reach);
    CHECK(star.alpha == given.findings->alpha);
    CHECK(star.warnings == given.findings->warnings);
}

TEST_CASE("halo_removal separates overlapping halos better than one star after the other",
          "[halo_removal]") {
    // Two halos alike 50 pixels apart. Measured together, each with the model of the other taken
    // out, the subtracted halo errs near the stars by about half as much as with one star removed
    // after the other (an rms of 0.4 to 0.9 noise widths against 1.2 to 1.7 within 40 pixels).
    for (const unsigned seed : {1U, 2U, 3U}) {
        SceneOptions o = field_scene();
        o.x = 330.3;
        o.y = 384.2;
        o.seed = seed;
        o.more = {{380.3, 380.7, 0.4, 8.0, 2.6}};
        const Scene scene = build(o);
        const Run joint = run(scene.image, all_stars(scene));
        REQUIRE(joint.findings != nullptr);
        const HaloRemovalFindings& found = *joint.findings;
        REQUIRE(found.stars.size() == 2);
        CHECK(found.stars[0].measured);
        CHECK(found.stars[1].measured);
        CHECK(found.stars[1].index == 1);
        CHECK(found.passes >= 2);
        CHECK(found.passes <= starbench::halo_most_passes);
        CHECK(found.settled);
        CHECK(found.change <= starbench::halo_settled_change);
        CHECK(std::abs(found.stars[1].star_x - 380.3) < 0.5);
        // The findings at the top are those of the first star.
        CHECK(found.star_x == found.stars[0].star_x);

        ParameterSet first = settings(scene, 0.0);
        const Run one = run(scene.image, first);
        first.set("x", o.more[0][0]);
        first.set("y", o.more[0][1]);
        const Run after = run(one.image, first);
        const Error near = error(scene, joint.image, 0, 15.0, 40.0);
        CAPTURE(seed, near.bias, near.rms);
        CHECK(near.rms < 0.7 * error(scene, after.image, 0, 15.0, 40.0).rms);
        // Measured up to 0.52, 0.30 and 0.14.
        CHECK(std::abs(near.bias) < 0.7);
        CHECK(std::abs(error(scene, joint.image, 0, 40.0, 100.0).bias) < 0.4);
        CHECK(std::abs(error(scene, joint.image, 0, 100.0, 250.0).bias) < 0.2);
    }
}

TEST_CASE("halo_removal measures overlapping halos of a grey image as of a colour one",
          "[halo_removal]") {
    // Each star is measured on the image less the other stars' models, the brightness in which
    // its compact sources are found included, for every number of channels: a grey image gives
    // what three equal channels give, up to the rounding of fits that take the three channels
    // together. With the samples as they are in the grey image's brightness, the shapes differed
    // by 0.0006 and 0.017 and the results by 1.6e-4.
    SceneOptions o = field_scene();
    o.x = 330.3;
    o.y = 384.2;
    o.more = {{380.3, 380.7, 0.4, 8.0, 2.6}};
    const Scene scene = build(o);
    Scene colour = scene;
    colour.image = Image(o.width, o.height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(scene.image.plane(0).begin(), scene.image.plane(0).end(),
                  colour.image.plane(c).begin());
    }
    const Run mono = run(scene.image, all_stars(scene));
    const Run rgb = run(colour.image, all_stars(colour));
    REQUIRE(mono.findings != nullptr);
    REQUIRE(rgb.findings != nullptr);
    REQUIRE(mono.findings->stars.size() == 2);
    REQUIRE(rgb.findings->stars.size() == 2);
    CHECK(mono.findings->passes == rgb.findings->passes);
    for (std::size_t s = 0; s < 2; ++s) {
        CAPTURE(s);
        CHECK(std::abs(mono.findings->stars[s].alpha - rgb.findings->stars[s].alpha) < 1e-8);
        CHECK(mono.findings->stars[s].reach == rgb.findings->stars[s].reach);
    }
    double largest = 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < o.width * o.height; ++i) {
            largest = std::max(largest, std::abs(static_cast<double>(mono.image.plane(0)[i]) -
                                                 static_cast<double>(rgb.image.plane(c)[i])));
        }
    }
    CHECK(largest < 1e-7);
}

TEST_CASE("halo_removal measures stars far apart as it measures each alone", "[halo_removal]") {
    SceneOptions o = field_scene();
    o.width = 800;
    o.height = 400;
    o.x = 150.3;
    o.y = 200.2;
    o.more = {{620.6, 190.4, 0.3, 8.0, 2.6}};
    const Scene scene = build(o);
    const Run both = run(scene.image, all_stars(scene, 120.0));
    ParameterSet set = settings(scene, 120.0);
    const Run first = run(scene.image, set);
    set.set("x", o.more[0][0]);
    set.set("y", o.more[0][1]);
    const Run second = run(scene.image, set);
    REQUIRE(both.findings != nullptr);
    CHECK(both.findings->passes == 2);
    CHECK(both.findings->change == 0.0);
    // Within each star's reach the result is that of the star alone, bit for bit.
    std::size_t differ = 0;
    for (std::size_t y = 0; y < o.height; ++y) {
        for (std::size_t x = 0; x < o.width; ++x) {
            const std::size_t i = y * o.width + x;
            const double px = static_cast<double>(x) + 0.5;
            const double py = static_cast<double>(y) + 0.5;
            const Image* alone = nullptr;
            if (std::hypot(px - o.x, py - o.y) < 120.0) {
                alone = &first.image;
            } else if (std::hypot(px - o.more[0][0], py - o.more[0][1]) < 120.0) {
                alone = &second.image;
            }
            if (alone != nullptr && !same_bits(alone->plane(0)[i], both.image.plane(0)[i])) {
                ++differ;
            }
        }
    }
    CHECK(differ == 0);
    CHECK(both.findings->stars[0].alpha == first.findings->alpha);
    CHECK(both.findings->stars[1].alpha == second.findings->alpha);
    CHECK(both.findings->stars[1].reach == second.findings->reach);
}

TEST_CASE("halo_removal shares one wing shape among stars of one shape", "[halo_removal]") {
    // Four stars of one shape with amplitudes from 0.5 to 0.04 on clouds: the shape measured from
    // all, each star with its own amplitude, errs less near the stars than each star's own
    // (an rms within 60 pixels of 0.53 to 0.68 against 0.75 to 0.99 noise widths).
    double each_sum = 0.0;
    double shared_sum = 0.0;
    for (const unsigned seed : {1U, 2U, 3U, 4U}) {
        SceneOptions o = field_scene();
        o.width = 800;
        o.height = 800;
        o.x = 200.3;
        o.y = 200.2;
        o.amplitude = 0.5;
        o.alpha = 2.7;
        o.clouds = 0.003;
        o.seed = seed;
        o.more = {{560.6, 220.7, 0.2, 8.0, 2.7},
                  {380.4, 560.6, 0.08, 8.0, 2.7},
                  {600.2, 600.3, 0.04, 8.0, 2.7}};
        const Scene scene = build(o);
        ParameterSet set = all_stars(scene, 200.0);
        const Run each = run(scene.image, set);
        set.set("star_shape", std::string("shared"));
        const Run shared = run(scene.image, set);
        REQUIRE(shared.findings != nullptr);
        const starbench::HaloShape& shape = shared.findings->shape;
        CHECK(shape.sought);
        REQUIRE(shape.used);
        // The faintest, whose halo stands well above the background in too few rings to give
        // its amplitude, may keep its own shape, and is said to.
        REQUIRE(shape.stars.size() >= 3);
        CHECK(std::vector(shape.stars.begin(), shape.stars.begin() + 3) ==
              std::vector<std::size_t>{0, 1, 2});
        REQUIRE(shape.alpha.size() == 1);
        // Measured 2.65 to 3.04.
        CHECK(std::abs(shape.alpha[0] - 2.7) < 0.45);
        for (const HaloRemovalFindings& star : shared.findings->stars) {
            CAPTURE(star.index);
            if (star.shape_shared) {
                CHECK(star.shape_misfit < starbench::halo_shape_misfit_limit);
                CHECK(star.amplitude_rings >= 3);
                CHECK(star.alpha == shape.alpha[0]);
            } else {
                CHECK(star.index == 3);
                CHECK(std::isnan(star.shape_misfit));
                CHECK(std::count(star.caution_kinds.begin(), star.caution_kinds.end(),
                                 HaloCaution::own_shape) == 1);
            }
        }
        CHECK_FALSE(each.findings->shape.sought);
        const double each_rms = error(scene, each.image, 0, 20.0, 60.0).rms;
        const double shared_rms = error(scene, shared.image, 0, 20.0, 60.0).rms;
        CAPTURE(seed, each_rms, shared_rms);
        CHECK(shared_rms < each_rms);
        each_sum += each_rms;
        shared_sum += shared_rms;
        // Far from the stars both are alike.
        CHECK(std::abs(error(scene, shared.image, 0, 150.0, 250.0).bias) < 0.15);
    }
    CHECK(shared_sum < 0.9 * each_sum);
}

TEST_CASE("halo_removal keeps the own shape of a star whose halo differs", "[halo_removal]") {
    SceneOptions o = field_scene();
    o.x = 200.3;
    o.y = 200.2;
    o.amplitude = 0.5;
    o.alpha = 2.7;
    o.seed = 4;
    o.more = {{560.6, 220.7, 0.3, 8.0, 2.7}, {380.4, 560.6, 0.4, 20.0, 1.6}};
    const Scene scene = build(o);
    ParameterSet set = all_stars(scene, 250.0);
    set.set("star_shape", std::string("shared"));
    const Run run_three = run(scene.image, set);
    REQUIRE(run_three.findings != nullptr);
    const HaloRemovalFindings& found = *run_three.findings;
    REQUIRE(found.shape.used);
    CHECK(found.shape.stars == std::vector<std::size_t>{0, 1});
    CHECK(found.stars[0].shape_shared);
    CHECK(found.stars[1].shape_shared);
    CHECK_FALSE(found.stars[2].shape_shared);
    CHECK(found.stars[2].shape_misfit > 10.0 * starbench::halo_shape_misfit_limit);
    CHECK(std::abs(found.stars[2].alpha - 1.6) < 0.3);
    REQUIRE(found.stars[2].caution_kinds.size() >= 1);
    CHECK(std::count(found.caution_kinds.begin(), found.caution_kinds.end(),
                     HaloCaution::own_shape) == 1);
    CHECK(std::any_of(run_three.cautions.begin(), run_three.cautions.end(),
                      [](const std::string& caution) {
                          return caution.starts_with("Halo Removal, star 3 at 380.4, 560.6: ") &&
                                 caution.find("keeps its own") != std::string::npos;
                      }));

    // Two stars of other shapes: no shape is shared, and the result is that of Each star.
    o.more = {{380.4, 560.6, 0.4, 20.0, 1.6}};
    const Scene two = build(o);
    ParameterSet pair = all_stars(two, 250.0);
    const Run each = run(two.image, pair);
    pair.set("star_shape", std::string("shared"));
    const Run refused = run(two.image, pair);
    REQUIRE(refused.findings != nullptr);
    CHECK(refused.findings->shape.sought);
    CHECK_FALSE(refused.findings->shape.used);
    CHECK(std::count(refused.findings->caution_kinds.begin(), refused.findings->caution_kinds.end(),
                     HaloCaution::shape_refused) == 1);
    CHECK(std::any_of(refused.cautions.begin(), refused.cautions.end(),
                      [](const std::string& caution) {
                          return caution.find("do not fit one shape") != std::string::npos;
                      }));
    CHECK(starbench::test::identical(each.image, refused.image));
}

TEST_CASE("halo_removal measures a star of the list near the border", "[halo_removal]") {
    SceneOptions o = field_scene();
    o.x = 384.3;
    o.y = 384.6;
    o.more = {{30.2, 40.7, 0.3, 8.0, 2.6}};
    const Scene scene = build(o);
    const Run found = run(scene.image, all_stars(scene));
    REQUIRE(found.findings != nullptr);
    const HaloRemovalFindings& border = found.findings->stars[1];
    CHECK(border.measured);
    CHECK(std::abs(border.star_x - 30.2) < 0.5);
    CHECK(std::count(border.caution_kinds.begin(), border.caution_kinds.end(), HaloCaution::edge) ==
          1);
    CHECK(std::any_of(found.cautions.begin(), found.cautions.end(), [](const std::string& c) {
        return c.starts_with("Halo Removal, star 2 at 30.2, 40.7: the reach of ");
    }));
    // Scored about each star: measured |bias| 0.62 and 0.25 about the star at the border (0.48
    // within 60 pixels where it is removed alone), 0.75 and 0.17 about the other.
    const Where by_border = [](double x, double y) { return x < 200.0 && y < 200.0; };
    const Where by_middle = [](double x, double y) { return x > 250.0 && y > 250.0; };
    CHECK(std::abs(error(scene, found.image, 0, 15.0, 60.0, by_border).bias) < 0.9);
    CHECK(std::abs(error(scene, found.image, 0, 60.0, 150.0, by_border).bias) < 0.4);
    CHECK(std::abs(error(scene, found.image, 0, 15.0, 60.0, by_middle).bias) < 1.0);
    CHECK(std::abs(error(scene, found.image, 0, 60.0, 150.0, by_middle).bias) < 0.3);

    // A position given twice finds the same star, which is measured once.
    ParameterSet twice = all_stars(scene);
    twice.set("more_stars", std::string("30.2, 40.7; 31, 41.5"));
    const Run again = run(scene.image, twice);
    REQUIRE(again.findings != nullptr);
    REQUIRE(again.findings->stars.size() == 3);
    CHECK(again.findings->stars[2].same_as == std::optional<std::size_t>(1));
    CHECK_FALSE(again.findings->stars[2].measured);
    CHECK(starbench::test::identical(again.image, found.image));
}

TEST_CASE("halo_removal separates several stars alike for every number of threads",
          "[halo_removal]") {
    SceneOptions o = field_scene();
    o.channels = 3;
    o.x = 330.3;
    o.y = 384.2;
    o.more = {{390.3, 380.7, 0.3, 8.0, 2.6}, {600.4, 200.2, 0.1, 8.0, 2.6}};
    const Scene scene = build(o);
    ParameterSet set = all_stars(scene);
    set.set("star_shape", std::string("shared"));
    const Run one = run(scene.image, set, 1);
    const Run many = run(scene.image, set, 4);
    REQUIRE(one.findings != nullptr);
    REQUIRE(many.findings != nullptr);
    CHECK(starbench::test::identical(one.image, many.image));
    CHECK(one.findings->passes == many.findings->passes);
    CHECK(one.findings->change == many.findings->change);
    CHECK(one.findings->shape.alpha == many.findings->shape.alpha);
    CHECK(one.cautions == many.cautions);
}

TEST_CASE("halo_removal proposes the stars whose halo is worth removing", "[halo_removal]") {
    SceneOptions o = field_scene();
    o.width = 800;
    o.height = 800;
    o.x = 200.3;
    o.y = 200.2;
    o.amplitude = 0.5;
    o.alpha = 2.7;
    o.neighbours = 300;
    o.more = {{560.6, 220.7, 0.2, 8.0, 2.7}, {380.4, 560.6, 0.08, 8.0, 2.7}};
    const Scene scene = build(o);
    ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    const std::vector<starbench::HaloStarProposal> proposal =
        starbench::propose_halo_stars(scene.image);
    REQUIRE(proposal.size() == 3);
    CHECK(std::abs(proposal[0].x - 200.3) < 0.5);
    CHECK(std::abs(proposal[1].x - 560.6) < 0.5);
    CHECK(std::abs(proposal[2].x - 380.4) < 0.5);
    for (std::size_t k = 0; k < proposal.size(); ++k) {
        CHECK(proposal[k].saturated);
        CHECK(proposal[k].level >= starbench::halo_worth_level);
        CHECK(proposal[k].reach >= 4.0 * proposal[k].core);
        if (k > 0) {
            CHECK(proposal[k].level <= proposal[k - 1].level);
        }
    }
    const std::vector<starbench::HaloStarProposal> again =
        starbench::propose_halo_stars(scene.image, starbench::halo_proposed_stars, one_thread);
    REQUIRE(again.size() == proposal.size());
    CHECK(again[2].x == proposal[2].x);
    CHECK(again[2].level == proposal[2].level);
    CHECK(starbench::propose_halo_stars(scene.image, 2).size() == 2);

    // The same stars without a halo: none worth removing.
    o.amplitude = 0.0;
    for (auto& star : o.more) {
        star[2] = 0.0;
    }
    CHECK(starbench::propose_halo_stars(build(o).image).empty());
}
