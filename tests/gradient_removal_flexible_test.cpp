// SPDX-License-Identifier: GPL-3.0-or-later

// gradient_removal with the flexible surface (Model: Flexible surface), and the two numerical
// parts of it in processes/flexible_surface.h against plain reference computations. The skies are
// synthetic, built in the test with a known background: a vignetting bowl, a light dome near one
// corner and a ramp (no polynomial), stars of all brightnesses with wide wings, a faint nebula
// in many clumps over much of one half, a small bright galaxy and noise. The fitted background
// (Result: Background model) is compared with the true one.

#include "test_support.h"

#include "processes/flexible_surface.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& removal() {
    const Process* process = starbench::find_process("gradient_removal");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet flexible(double stiffness = 20.0, const char* correction = "subtract",
                      bool keep_level = true, const char* result = "corrected") {
    ParameterSet set = removal().default_parameters();
    set.set("model", std::string("flexible"));
    set.set("stiffness", stiffness);
    set.set("correction", std::string(correction));
    set.set("keep_level", keep_level);
    set.set("result", std::string(result));
    return set;
}

/// The background model the process fits (Result: Background model) for the parameters.
Image model_of(const Image& image, ParameterSet set) {
    set.set("result", std::string("background"));
    Image model = image;
    removal().apply(model, set);
    return model;
}

/// A synthetic sky (see the top of this file); every part kept for the measurements.
struct Sky {
    std::size_t width = 0;
    std::size_t height = 0;
    double noise = 0.0;
    std::vector<double> background;
    std::vector<double> nebula;
    /// All light on top of the background: stars, galaxy and nebula.
    std::vector<double> light;
    /// Centres of the stars brighter than 0.3 and of the galaxy.
    std::vector<std::array<double, 2>> bright;
    Image image;
};

/// u and v: positions in units of half the longer side, 0 at the centre.
struct Scaled {
    double u;
    double v;
};

Scaled scaled(double x, double y, std::size_t width, std::size_t height) {
    const double half = 0.5 * static_cast<double>(std::max(width, height));
    return Scaled{(x - 0.5 * static_cast<double>(width)) / half,
                  (y - 0.5 * static_cast<double>(height)) / half};
}

/// The background: vignetting (1 + 0.35 r^2)^-2, a light dome with a Lorentzian profile near the
/// lower right corner, and a ramp; about 0.04 to 0.12, 20 to 60 noise widths.
double true_background(double x, double y, std::size_t width, std::size_t height) {
    const auto [u, v] = scaled(x, y, width, height);
    const double r2 = u * u + v * v;
    const double bowl = 1.0 + 0.35 * r2;
    const double du = u - 0.9;
    const double dv = v - 0.6;
    return 0.08 / (bowl * bowl) + 0.03 / (1.0 + (du * du + dv * dv) / (0.45 * 0.45)) + 0.006 * u -
           0.004 * v;
}

/// The sky; without objects only the background and the noise, without the gradient a constant
/// background of 0.05.
Sky make_sky(std::size_t width, std::size_t height, unsigned seed, bool objects = true,
             bool gradient = true) {
    constexpr double nebula_peak = 0.006;
    Sky sky;
    sky.width = width;
    sky.height = height;
    sky.noise = 0.002;
    const std::size_t pixels = width * height;
    sky.background.resize(pixels);
    sky.nebula.assign(pixels, 0.0);
    sky.light.assign(pixels, 0.0);
    const double half = 0.5 * static_cast<double>(std::max(width, height));
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            sky.background[y * width + x] =
                gradient ? true_background(static_cast<double>(x) + 0.5,
                                           static_cast<double>(y) + 0.5, width, height)
                         : 0.05;
        }
    }
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    if (objects) {
        // The nebula: 25 Gaussian clumps 1.5 to 3.5 % of the longer side wide over the left
        // half, scaled to a peak of nebula_peak.
        for (int k = 0; k < 25; ++k) {
            const double cu = -0.85 + 0.7 * uniform(generator);
            const double cv = -0.5 + uniform(generator);
            const double width_of = (0.015 + 0.02 * uniform(generator)) * half;
            const double amplitude = 0.4 + 0.6 * uniform(generator);
            const double cx = cu * half + 0.5 * static_cast<double>(width);
            const double cy = cv * half + 0.5 * static_cast<double>(height);
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    const double dx = static_cast<double>(x) + 0.5 - cx;
                    const double dy = static_cast<double>(y) + 0.5 - cy;
                    const double q = (dx * dx + dy * dy) / (2.0 * width_of * width_of);
                    if (q < 30.0) {
                        sky.nebula[y * width + x] += amplitude * std::exp(-q);
                    }
                }
            }
        }
        const double highest = *std::max_element(sky.nebula.begin(), sky.nebula.end());
        for (double& value : sky.nebula) {
            value *= nebula_peak / highest;
        }
        // The galaxy: an exponential disc of scale 6 pixels, elongated, peak 0.3.
        const double gx = 0.35 * half + 0.5 * static_cast<double>(width);
        const double gy = -0.3 * half + 0.5 * static_cast<double>(height);
        sky.bright.push_back({gx, gy});
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double dx = static_cast<double>(x) + 0.5 - gx;
                const double dy = (static_cast<double>(y) + 0.5 - gy) / 0.6;
                sky.light[y * width + x] += 0.3 * std::exp(-std::sqrt(dx * dx + dy * dy) / 6.0);
            }
        }
        // Stars: Moffat profiles (beta 2.5, FWHM 3 pixels), one per 600 pixels, peaks from
        // 0.003 to 1 with many more faint than bright ones; the brightest are clipped at 1.
        const double beta = 2.5;
        const double alpha = 3.0 / (2.0 * std::sqrt(std::pow(2.0, 1.0 / beta) - 1.0));
        for (std::size_t s = 0; s < pixels / 600; ++s) {
            const double sx = uniform(generator) * static_cast<double>(width);
            const double sy = uniform(generator) * static_cast<double>(height);
            const double t = uniform(generator);
            const double peak = 0.003 * std::pow(1.0 / 0.003, t * t * t);
            if (peak > 0.3) {
                sky.bright.push_back({sx, sy});
            }
            const double reach = std::min(150.0, 6.0 + 40.0 * std::pow(peak / 0.003, 0.25));
            const auto x0 = static_cast<std::size_t>(std::max(0.0, sx - reach));
            const auto x1 =
                static_cast<std::size_t>(std::min(static_cast<double>(width), sx + reach + 1.0));
            const auto y0 = static_cast<std::size_t>(std::max(0.0, sy - reach));
            const auto y1 =
                static_cast<std::size_t>(std::min(static_cast<double>(height), sy + reach + 1.0));
            for (std::size_t y = y0; y < y1; ++y) {
                for (std::size_t x = x0; x < x1; ++x) {
                    const double dx = static_cast<double>(x) + 0.5 - sx;
                    const double dy = static_cast<double>(y) + 0.5 - sy;
                    sky.light[y * width + x] +=
                        peak * std::pow(1.0 + (dx * dx + dy * dy) / (alpha * alpha), -beta);
                }
            }
        }
        for (std::size_t i = 0; i < pixels; ++i) {
            sky.light[i] += sky.nebula[i];
        }
    }
    std::normal_distribution<double> gauss(0.0, 1.0);
    sky.image = Image(width, height, 1);
    for (std::size_t i = 0; i < pixels; ++i) {
        const double value = sky.background[i] + sky.light[i] + sky.noise * gauss(generator);
        sky.image.plane(0)[i] = static_cast<float>(std::min(value, 1.0));
    }
    return sky;
}

double median(std::vector<double> values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// How well a fitted background matches the true one, in noise widths where not said otherwise.
struct Quality {
    /// RMS of (fitted - true) over the sky, after taking away its median (a constant offset of
    /// the model is kept by keeping the level and does not matter).
    double rms = 0.0;
    /// The largest |fitted - true| over the sky, offset taken away likewise.
    double worst = 0.0;
    /// The fraction of the nebula's light that the correction leaves.
    double nebula_kept = 1.0;
    /// The largest rise of the fitted background within 40 pixels of a bright star or the galaxy
    /// over its median from 40 to 120 pixels: the depth of a dark halo the correction leaves.
    double halo = 0.0;
};

Quality quality(const Sky& sky, const Image& model) {
    const std::size_t pixels = sky.width * sky.height;
    std::vector<double> error(pixels);
    std::vector<double> on_sky;
    for (std::size_t i = 0; i < pixels; ++i) {
        error[i] = static_cast<double>(model.plane(0)[i]) - sky.background[i];
        if (sky.light[i] < 0.1 * sky.noise) {
            on_sky.push_back(error[i]);
        }
    }
    const double offset = median(on_sky);
    Quality result;
    double squares = 0.0;
    for (const double value : on_sky) {
        squares += (value - offset) * (value - offset);
        result.worst = std::max(result.worst, std::abs(value - offset) / sky.noise);
    }
    result.rms = std::sqrt(squares / static_cast<double>(on_sky.size())) / sky.noise;
    const double highest = *std::max_element(sky.nebula.begin(), sky.nebula.end());
    if (highest > 0.0) {
        double taken = 0.0;
        double light = 0.0;
        for (std::size_t i = 0; i < pixels; ++i) {
            if (sky.nebula[i] > 0.02 * highest) {
                taken += error[i] - offset;
                light += sky.nebula[i];
            }
        }
        result.nebula_kept = 1.0 - taken / light;
    }
    for (const auto& [cx, cy] : sky.bright) {
        double inner = 0.0;
        double inner_count = 0.0;
        double ring = 0.0;
        double ring_count = 0.0;
        for (std::size_t y = 0; y < sky.height; ++y) {
            const double dy = static_cast<double>(y) + 0.5 - cy;
            if (std::abs(dy) > 120.0) {
                continue;
            }
            for (std::size_t x = 0; x < sky.width; ++x) {
                const double dx = static_cast<double>(x) + 0.5 - cx;
                const double r2 = dx * dx + dy * dy;
                if (r2 < 40.0 * 40.0) {
                    inner += error[y * sky.width + x];
                    inner_count += 1.0;
                } else if (r2 < 120.0 * 120.0) {
                    ring += error[y * sky.width + x];
                    ring_count += 1.0;
                }
            }
        }
        if (ring_count > 0.0 && inner_count > 0.0) {
            result.halo =
                std::max(result.halo, (inner / inner_count - ring / ring_count) / sky.noise);
        }
    }
    return result;
}

/// FNV-1a over the bytes of the samples.
std::uint64_t fingerprint(const Image& image) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const float sample : image.samples()) {
        const auto bits = std::bit_cast<std::uint32_t>(sample);
        for (unsigned byte = 0; byte < 4; ++byte) {
            hash ^= (bits >> (8U * byte)) & 0xFFU;
            hash *= 0x100000001b3ULL;
        }
    }
    return hash;
}

/// The message of the ProcessError the process throws, and checks that the image stays.
std::string refusal(const Image& original, const ParameterSet& set) {
    Image image = original;
    std::string message;
    try {
        removal().apply(image, set);
    } catch (const starbench::ProcessError& error) {
        message = error.what();
    }
    CHECK(starbench::test::identical(image, original));
    return message;
}

/// A mono image with the values of a function of the pixel centre and Gaussian noise.
template <typename Function>
Image image_of(std::size_t width, std::size_t height, Function function, double noise,
               unsigned seed) {
    std::mt19937 generator(seed);
    std::normal_distribution<double> gauss(0.0, 1.0);
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double value =
                function(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            image.plane(0)[y * width + x] =
                static_cast<float>(value + (noise > 0.0 ? noise * gauss(generator) : 0.0));
        }
    }
    return image;
}

/// The RMS of the values (row after row, width x height) minus their least-squares plane.
double bend(const std::vector<double>& values, std::size_t width, std::size_t height) {
    // The plane a + b x + c y over centred coordinates, where the normal equations separate.
    const double cx = 0.5 * static_cast<double>(width);
    const double cy = 0.5 * static_cast<double>(height);
    double sum = 0.0;
    double sum_x = 0.0;
    double sum_y = 0.0;
    double xx = 0.0;
    double yy = 0.0;
    double xy = 0.0;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double u = static_cast<double>(x) + 0.5 - cx;
            const double v = static_cast<double>(y) + 0.5 - cy;
            const double value = values[y * width + x];
            sum += value;
            sum_x += value * u;
            sum_y += value * v;
            xx += u * u;
            yy += v * v;
            xy += u * v;
        }
    }
    const double a = sum / static_cast<double>(width * height);
    const double determinant = xx * yy - xy * xy;
    const double b = (sum_x * yy - sum_y * xy) / determinant;
    const double c = (sum_y * xx - sum_x * xy) / determinant;
    double squares = 0.0;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double u = static_cast<double>(x) + 0.5 - cx;
            const double v = static_cast<double>(y) + 0.5 - cy;
            const double rest = values[y * width + x] - (a + b * u + c * v);
            squares += rest * rest;
        }
    }
    return std::sqrt(squares / static_cast<double>(width * height));
}

std::vector<double> plane_values(const Image& image) {
    std::vector<double> values(image.plane(0).size());
    std::transform(image.plane(0).begin(), image.plane(0).end(), values.begin(),
                   [](float sample) { return static_cast<double>(sample); });
    return values;
}

/// The RMS of (model - truth) after taking away its median, over all pixels.
double rms_error(const Image& model, const std::vector<double>& truth) {
    std::vector<double> error(truth.size());
    for (std::size_t i = 0; i < truth.size(); ++i) {
        error[i] = static_cast<double>(model.plane(0)[i]) - truth[i];
    }
    const double offset = median(error);
    double squares = 0.0;
    for (const double value : error) {
        squares += (value - offset) * (value - offset);
    }
    return std::sqrt(squares / static_cast<double>(error.size()));
}

/// The solution of the dense system a x = b (n x n, row after row) by Gaussian elimination with
/// partial pivoting.
std::vector<double> dense_solve(std::vector<double> a, std::vector<double> b) {
    const std::size_t n = b.size();
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t pivot = k;
        for (std::size_t i = k + 1; i < n; ++i) {
            if (std::abs(a[i * n + k]) > std::abs(a[pivot * n + k])) {
                pivot = i;
            }
        }
        for (std::size_t j = 0; j < n; ++j) {
            std::swap(a[k * n + j], a[pivot * n + j]);
        }
        std::swap(b[k], b[pivot]);
        for (std::size_t i = k + 1; i < n; ++i) {
            const double factor = a[i * n + k] / a[k * n + k];
            for (std::size_t j = k; j < n; ++j) {
                a[i * n + j] -= factor * a[k * n + j];
            }
            b[i] -= factor * b[k];
        }
    }
    std::vector<double> x(n);
    for (std::size_t i = n; i-- > 0;) {
        double sum = b[i];
        for (std::size_t j = i + 1; j < n; ++j) {
            sum -= a[i * n + j] * x[j];
        }
        x[i] = sum / a[i * n + i];
    }
    return x;
}

/// The minimum of the sum at the top of processes/flexible_surface.h, from its definition: the
/// matrices of the divided differences written out in full, cells numbered row after row.
std::vector<double> reference_surface(const std::vector<double>& values,
                                      const std::vector<double>& weights,
                                      const std::vector<double>& xs, const std::vector<double>& ys,
                                      double lambda) {
    const std::size_t columns = xs.size();
    const std::size_t rows = ys.size();
    const std::size_t n = columns * rows;
    std::vector<double> a(n * n, 0.0);
    std::vector<double> b(n, 0.0);
    // One row d of a difference matrix with the factor c adds c d^T d.
    const auto add = [&](const std::vector<std::pair<std::size_t, double>>& row, double c) {
        for (const auto& [p, ap] : row) {
            for (const auto& [q, aq] : row) {
                a[p * n + q] += lambda * c * ap * aq;
            }
        }
    };
    const auto at = [&](std::size_t x, std::size_t y) { return y * columns + x; };
    // The second derivative of the parabola through (t0, z0), (t1, z1), (t2, z2) is
    // 2 sum z_k / prod_(j != k) (t_k - t_j).
    const auto parabola = [](double t0, double t1, double t2) {
        return std::array<double, 3>{2.0 / ((t0 - t1) * (t0 - t2)), 2.0 / ((t1 - t0) * (t1 - t2)),
                                     2.0 / ((t2 - t0) * (t2 - t1))};
    };
    // The length a cell stands for along one axis.
    const auto length = [](const std::vector<double>& t, std::size_t k) {
        if (t.size() == 1) {
            return 1.0;
        }
        if (k == 0) {
            return t[1] - t[0];
        }
        if (k + 1 == t.size()) {
            return t[k] - t[k - 1];
        }
        return 0.5 * (t[k + 1] - t[k - 1]);
    };
    for (std::size_t y = 0; y < rows; ++y) {
        for (std::size_t x = 1; x + 1 < columns; ++x) {
            const auto d = parabola(xs[x - 1], xs[x], xs[x + 1]);
            add({{at(x - 1, y), d[0]}, {at(x, y), d[1]}, {at(x + 1, y), d[2]}},
                length(xs, x) * length(ys, y));
        }
    }
    for (std::size_t y = 1; y + 1 < rows; ++y) {
        for (std::size_t x = 0; x < columns; ++x) {
            const auto d = parabola(ys[y - 1], ys[y], ys[y + 1]);
            add({{at(x, y - 1), d[0]}, {at(x, y), d[1]}, {at(x, y + 1), d[2]}},
                length(xs, x) * length(ys, y));
        }
    }
    for (std::size_t y = 0; y + 1 < rows; ++y) {
        for (std::size_t x = 0; x + 1 < columns; ++x) {
            const double area = (xs[x + 1] - xs[x]) * (ys[y + 1] - ys[y]);
            add({{at(x, y), 1.0 / area},
                 {at(x + 1, y), -1.0 / area},
                 {at(x, y + 1), -1.0 / area},
                 {at(x + 1, y + 1), 1.0 / area}},
                2.0 * area);
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        a[i * n + i] += weights[i];
        b[i] = weights[i] * values[i];
    }
    return dense_solve(std::move(a), std::move(b));
}

} // namespace

TEST_CASE("gradient_removal: the flexible surface solves its least-squares problem exactly",
          "[gradient_removal]") {
    using starbench::detail::smooth_surface;
    using starbench::detail::SurfaceGrid;
    std::mt19937 generator(41);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    struct Case {
        std::size_t columns;
        std::size_t rows;
        double hx;
        double hy;
        double lambda;
    };
    // Wider and taller grids (the unknowns are numbered along the shorter side), unequal and
    // uneven spacing, a soft and a very stiff surface, a grid of one row.
    for (const Case& c :
         {Case{5, 4, 1.3, 0.7, 2.5}, Case{3, 7, 0.9, 1.4, 40.0}, Case{6, 6, 1.0, 1.0, 1e4},
          Case{9, 2, 1.0, 1.1, 0.01}, Case{7, 1, 1.0, 1.0, 3.0}}) {
        CAPTURE(c.columns, c.rows, c.lambda);
        const std::size_t n = c.columns * c.rows;
        // Positions spaced by about hx and hy, each moved by up to a tenth of that.
        SurfaceGrid grid;
        for (std::size_t x = 0; x < c.columns; ++x) {
            grid.x.push_back(c.hx * (static_cast<double>(x) + 0.2 * uniform(generator) - 0.1));
        }
        for (std::size_t y = 0; y < c.rows; ++y) {
            grid.y.push_back(c.hy * (static_cast<double>(y) + 0.2 * uniform(generator) - 0.1));
        }
        std::vector<double> values(n);
        std::vector<double> weights(n);
        const double choices[] = {0.0, 0.001, 0.5, 1.0};
        for (std::size_t i = 0; i < n; ++i) {
            values[i] = 0.1 + 0.05 * uniform(generator);
            weights[i] = choices[static_cast<std::size_t>(uniform(generator) * 4.0) % 4];
        }
        // Enough weight in three corners (or in three cells of a row) to fix a plane.
        weights[0] = 1.0;
        weights[n / 2] = 1.0;
        weights[c.columns - 1] = 1.0;
        weights[n - 1] = 1.0;
        const auto surface = smooth_surface(values, weights, grid, c.lambda);
        REQUIRE(surface.has_value());
        const std::vector<double> expected =
            reference_surface(values, weights, grid.x, grid.y, c.lambda);
        for (std::size_t i = 0; i < n; ++i) {
            CAPTURE(i);
            CHECK_THAT((*surface)[i], WithinAbs(expected[i], 1e-11));
        }
        // A plane costs nothing: it comes back whatever the weights, also where they are 0.
        std::vector<double> plane(n);
        for (std::size_t y = 0; y < c.rows; ++y) {
            for (std::size_t x = 0; x < c.columns; ++x) {
                plane[y * c.columns + x] = 0.3 + 0.02 * grid.x[x] - 0.05 * grid.y[y];
            }
        }
        const auto flat = smooth_surface(plane, weights, grid, c.lambda);
        REQUIRE(flat.has_value());
        for (std::size_t i = 0; i < n; ++i) {
            CAPTURE(i);
            CHECK_THAT((*flat)[i], WithinAbs(plane[i], 1e-10));
        }
    }

    // The extremes of lambda: the values themselves, and the weighted least-squares plane.
    {
        SurfaceGrid grid;
        for (std::size_t k = 0; k < 8; ++k) {
            grid.x.push_back(static_cast<double>(k) + 0.1 * uniform(generator));
        }
        for (std::size_t k = 0; k < 5; ++k) {
            grid.y.push_back(1.2 * static_cast<double>(k) + 0.1 * uniform(generator));
        }
        std::vector<double> values(40);
        std::vector<double> weights(40);
        for (std::size_t i = 0; i < 40; ++i) {
            values[i] = 0.1 + 0.05 * uniform(generator);
            weights[i] = 0.5 + uniform(generator);
        }
        const auto loose = smooth_surface(values, weights, grid, 1e-9);
        REQUIRE(loose.has_value());
        for (std::size_t i = 0; i < 40; ++i) {
            CAPTURE(i);
            CHECK_THAT((*loose)[i], WithinAbs(values[i], 1e-8));
        }
        std::vector<double> normal(9, 0.0);
        std::vector<double> right(3, 0.0);
        for (std::size_t i = 0; i < 40; ++i) {
            const double basis[] = {1.0, grid.x[i % 8], grid.y[i / 8]};
            for (std::size_t p = 0; p < 3; ++p) {
                for (std::size_t q = 0; q < 3; ++q) {
                    normal[p * 3 + q] += weights[i] * basis[p] * basis[q];
                }
                right[p] += weights[i] * basis[p] * values[i];
            }
        }
        const std::vector<double> plane = dense_solve(normal, right);
        const auto stiff = smooth_surface(values, weights, grid, 1e9);
        REQUIRE(stiff.has_value());
        for (std::size_t i = 0; i < 40; ++i) {
            CAPTURE(i);
            CHECK_THAT(
                (*stiff)[i],
                WithinAbs(plane[0] + plane[1] * grid.x[i % 8] + plane[2] * grid.y[i / 8], 1e-6));
        }
    }

    // Weights that do not fix a plane.
    const SurfaceGrid grid{{0.0, 1.0, 2.0, 3.0, 4.0}, {0.0, 1.0, 2.0, 3.0}};
    std::vector<double> values(20, 0.1);
    std::vector<double> weights(20, 0.0);
    weights[3] = 1.0;
    weights[17] = 1.0;
    CHECK_FALSE(smooth_surface(values, weights, grid, 1.0).has_value());
    for (std::size_t x = 0; x < 5; ++x) {
        weights[2 * 5 + x] = 1.0; // one whole row
    }
    weights[3] = 0.0;
    weights[17] = 0.0;
    CHECK_FALSE(smooth_surface(values, weights, grid, 1.0).has_value());
    for (std::size_t y = 0; y < 4; ++y) {
        weights[y * 5 + y] = 1.0; // a diagonal is one line as well
    }
    for (std::size_t x = 0; x < 5; ++x) {
        weights[2 * 5 + x] = 0.0;
    }
    CHECK_FALSE(smooth_surface(values, weights, grid, 1.0).has_value());
    weights[4] = 1.0;
    CHECK(smooth_surface(values, weights, grid, 1.0).has_value());
}

TEST_CASE("gradient_removal: the natural spline matches its definition", "[gradient_removal]") {
    using starbench::detail::NaturalSpline;
    const std::vector<double> t = {0.5, 1.7, 2.0, 4.1, 6.3, 7.0};
    const std::vector<double> v = {0.2, -0.1, 0.4, 0.35, 0.9, 0.1};
    const std::size_t n = t.size();
    // The second derivatives from the tridiagonal system, solved densely: zero at the ends and
    // continuous first derivatives in between.
    std::vector<double> a(n * n, 0.0);
    std::vector<double> b(n, 0.0);
    a[0] = 1.0;
    a[n * n - 1] = 1.0;
    for (std::size_t k = 1; k + 1 < n; ++k) {
        const double left = t[k] - t[k - 1];
        const double right = t[k + 1] - t[k];
        a[k * n + k - 1] = left / 6.0;
        a[k * n + k] = (left + right) / 3.0;
        a[k * n + k + 1] = right / 6.0;
        b[k] = (v[k + 1] - v[k]) / right - (v[k] - v[k - 1]) / left;
    }
    const std::vector<double> m = dense_solve(a, b);
    const NaturalSpline spline(t, v);
    std::vector<double> second(n);
    spline.second_derivatives(v, second);
    for (std::size_t k = 0; k < n; ++k) {
        CAPTURE(k);
        CHECK_THAT(second[k], WithinAbs(m[k], 1e-13));
        CHECK_THAT(spline(t[k]), WithinAbs(v[k], 1e-14));
    }
    const auto expected = [&](double s) {
        if (s < t[0]) {
            const double h = t[1] - t[0];
            return v[0] + (s - t[0]) * ((v[1] - v[0]) / h - h * m[1] / 6.0);
        }
        if (s > t[n - 1]) {
            const double h = t[n - 1] - t[n - 2];
            return v[n - 1] + (s - t[n - 1]) * ((v[n - 1] - v[n - 2]) / h + h * m[n - 2] / 6.0);
        }
        std::size_t k = 0;
        while (k + 2 < n && s > t[k + 1]) {
            ++k;
        }
        const double h = t[k + 1] - t[k];
        const double p = (t[k + 1] - s) / h;
        const double q = 1.0 - p;
        return p * v[k] + q * v[k + 1] +
               ((p * p * p - p) * m[k] + (q * q * q - q) * m[k + 1]) * h * h / 6.0;
    };
    for (double s = -2.0; s <= 9.5; s += 0.0625) {
        CAPTURE(s);
        CHECK_THAT(spline(s), WithinAbs(expected(s), 1e-13));
        const NaturalSpline::Piece piece = spline.piece(s);
        const double from_piece = piece.a * v[piece.index] + piece.b * v[piece.index + 1] +
                                  piece.c * second[piece.index] + piece.d * second[piece.index + 1];
        CHECK_THAT(from_piece, WithinAbs(spline(s), 1e-13));
    }
    // Straight lines come back as they are, inside and beyond the points.
    std::vector<double> line(n);
    for (std::size_t k = 0; k < n; ++k) {
        line[k] = 0.3 - 0.07 * t[k];
    }
    const NaturalSpline straight(t, line);
    for (double s = -5.0; s <= 12.0; s += 0.25) {
        CAPTURE(s);
        CHECK_THAT(straight(s), WithinAbs(0.3 - 0.07 * s, 1e-14));
    }
    // One point: a constant; two: the line through them.
    const std::vector<double> one_t = {2.0};
    const std::vector<double> one_v = {0.4};
    const NaturalSpline one(one_t, one_v);
    CHECK(one(-3.0) == 0.4);
    CHECK(one(7.0) == 0.4);
    const std::vector<double> two_t = {1.0, 3.0};
    const std::vector<double> two_v = {0.2, 0.6};
    const NaturalSpline two(two_t, two_v);
    CHECK_THAT(two(0.0), WithinAbs(0.0, 1e-15));
    CHECK_THAT(two(2.0), WithinAbs(0.4, 1e-15));
    CHECK_THAT(two(5.0), WithinAbs(1.0, 1e-15));
}

TEST_CASE("gradient_removal: the flexible surface removes a gradient no polynomial follows",
          "[gradient_removal]") {
    // The polynomial of degree 2 cannot follow the light dome; degree 6 follows it roughly but
    // takes a part of the nebula with it.
    const Sky sky = make_sky(1200, 800, 31);
    const Quality polynomial = quality(sky, model_of(sky.image, removal().default_parameters()));
    ParameterSet sixth = removal().default_parameters();
    sixth.set("degree", std::int64_t{6});
    const Quality polynomial6 = quality(sky, model_of(sky.image, sixth));
    const Quality surface = quality(sky, model_of(sky.image, flexible()));
    CAPTURE(polynomial.rms, polynomial.nebula_kept, polynomial6.rms, polynomial6.nebula_kept);
    CAPTURE(surface.rms, surface.worst, surface.nebula_kept, surface.halo);
    CHECK(polynomial.rms > 1.0);
    CHECK(surface.rms < 0.12);
    CHECK(surface.rms < 0.7 * polynomial6.rms);
    CHECK(surface.worst < 2.0);
    // Most of the nebula stays, more than with either polynomial.
    CHECK(surface.nebula_kept > 0.85);
    CHECK(surface.nebula_kept < 1.05);
    CHECK(surface.nebula_kept > polynomial.nebula_kept + 0.5);
    CHECK(surface.nebula_kept > polynomial6.nebula_kept);
    // No dark ring of more than a fraction of the noise around the bright stars and the galaxy.
    CHECK(surface.halo < 0.4);

    // A softer surface follows the sky more closely and takes more of the nebula; a stiffer one
    // keeps all of the nebula but follows the dome less.
    const Quality soft = quality(sky, model_of(sky.image, flexible(10.0)));
    const Quality stiff = quality(sky, model_of(sky.image, flexible(50.0)));
    CAPTURE(soft.rms, soft.nebula_kept, stiff.rms, stiff.nebula_kept);
    CHECK(soft.nebula_kept < surface.nebula_kept);
    CHECK(stiff.nebula_kept > surface.nebula_kept);
    CHECK(stiff.rms > surface.rms);
    CHECK(soft.worst < surface.worst);

    // The same sky without stars, galaxy or nebula.
    const Sky empty = make_sky(1200, 800, 32, false);
    const Quality empty_surface = quality(empty, model_of(empty.image, flexible()));
    const Quality empty_polynomial6 = quality(empty, model_of(empty.image, sixth));
    CAPTURE(empty_surface.rms, empty_surface.worst, empty_polynomial6.rms);
    CHECK(empty_surface.rms < 0.15);
    CHECK(empty_surface.worst < 2.5);
}

TEST_CASE("gradient_removal: the flexible surface keeps a flat sky flat and removes a plane",
          "[gradient_removal]") {
    // A plane without noise: removed down to rounding, to the level of the middle (of the cell
    // centres, which lie a fraction of a pixel off the middle of the image where the pixels do
    // not divide evenly into cells).
    const Image plane = image_of(
        300, 200,
        [](double x, double y) {
            return 0.05 + 0.01 * (x - 150.0) / 150.0 - 0.006 * (y - 100.0) / 150.0;
        },
        0.0, 1);
    for (const char* correction : {"subtract", "divide"}) {
        CAPTURE(correction);
        Image image = plane;
        removal().apply(image, flexible(20.0, correction));
        const auto [low, high] =
            std::minmax_element(image.samples().begin(), image.samples().end());
        CHECK(*high - *low < 1e-7F);
        CHECK_THAT(static_cast<double>(*low), WithinAbs(0.05, 1e-4));
    }
    {
        Image image = plane;
        removal().apply(image, flexible(20.0, "subtract", false));
        const auto [low, high] =
            std::minmax_element(image.samples().begin(), image.samples().end());
        CHECK(*high - *low < 1e-7F);
        CHECK_THAT(static_cast<double>(*low), WithinAbs(0.0, 1e-4));
    }

    // A flat sky with stars, a galaxy, a nebula and noise: the model stays flat, the level
    // stays where it was, and without Keep background level the sky goes to 0.
    const Sky sky = make_sky(900, 600, 34, true, false);
    const Image model = model_of(sky.image, flexible());
    const std::vector<double> values = plane_values(model);
    const double model_median = median(values);
    double squares = 0.0;
    for (const double value : values) {
        squares += (value - model_median) * (value - model_median);
    }
    const double flatness = std::sqrt(squares / static_cast<double>(values.size())) / sky.noise;
    CAPTURE(flatness, (model_median - 0.05) / sky.noise);
    CHECK(flatness < 0.08);
    const auto sky_median = [&](const Image& image) {
        std::vector<double> on_sky;
        for (std::size_t i = 0; i < sky.light.size(); ++i) {
            if (sky.light[i] < 0.1 * sky.noise) {
                on_sky.push_back(static_cast<double>(image.plane(0)[i]));
            }
        }
        return median(on_sky);
    };
    Image kept = sky.image;
    removal().apply(kept, flexible());
    CHECK_THAT(sky_median(kept), WithinAbs(sky_median(sky.image), 0.05 * sky.noise));
    Image zero = sky.image;
    removal().apply(zero, flexible(20.0, "subtract", false));
    CHECK_THAT(sky_median(zero), WithinAbs(0.0, 0.3 * sky.noise));
}

TEST_CASE("gradient_removal: the flexible surface divides out vignetting", "[gradient_removal]") {
    // Sky and objects multiplied by vignetting and a tilt, noise added afterwards.
    const Sky sky = make_sky(900, 600, 35, true, false);
    const auto vignetting = [&](double x, double y) {
        const auto [u, v] = scaled(x, y, sky.width, sky.height);
        const double bowl = 1.0 + 0.4 * (u * u + v * v);
        return (1.0 + 0.1 * u) / (bowl * bowl);
    };
    Image image = sky.image;
    std::vector<double> truth(sky.light.size());
    for (std::size_t y = 0; y < sky.height; ++y) {
        for (std::size_t x = 0; x < sky.width; ++x) {
            const std::size_t i = y * sky.width + x;
            const double factor =
                vignetting(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            truth[i] = sky.background[i] * factor;
            const double noise =
                static_cast<double>(sky.image.plane(0)[i]) - (sky.background[i] + sky.light[i]);
            image.plane(0)[i] =
                static_cast<float>((sky.background[i] + sky.light[i]) * factor + noise);
        }
    }
    const Image model = model_of(image, flexible(20.0, "divide"));
    const double error = rms_error(model, truth) / sky.noise;
    CAPTURE(error);
    CHECK(error < 0.1);
    // The corrected sky is flat and keeps the level: the mean over blocks of 150 x 150 pixels
    // (noise and object pixels left out) is the same everywhere, near the median of the
    // vignetted background.
    Image corrected = image;
    removal().apply(corrected, flexible(20.0, "divide"));
    std::vector<double> blocks;
    for (std::size_t by = 0; by < 4; ++by) {
        for (std::size_t bx = 0; bx < 6; ++bx) {
            double sum = 0.0;
            double count = 0.0;
            for (std::size_t y = by * 150; y < by * 150 + 150; ++y) {
                for (std::size_t x = bx * 150; x < bx * 150 + 150; ++x) {
                    const std::size_t i = y * sky.width + x;
                    if (sky.light[i] < 0.1 * sky.noise) {
                        sum += static_cast<double>(corrected.plane(0)[i]);
                        count += 1.0;
                    }
                }
            }
            blocks.push_back(sum / count);
        }
    }
    const auto [low, high] = std::minmax_element(blocks.begin(), blocks.end());
    const double level = median(truth);
    CAPTURE(*low / level, *high / level);
    CHECK(*high - *low < 0.005 * level);
    CHECK_THAT(median(blocks), WithinAbs(level, 0.01 * level));
}

TEST_CASE("gradient_removal: the stiffness goes from the cell levels to a plane",
          "[gradient_removal]") {
    const Sky empty = make_sky(1200, 800, 36, false);
    const double truth_bend = bend(empty.background, empty.width, empty.height);
    double previous = std::numeric_limits<double>::infinity();
    std::vector<double> errors;
    for (const double stiffness : {2.0, 5.0, 10.0, 20.0, 40.0, 70.0, 100.0}) {
        CAPTURE(stiffness);
        const Image model = model_of(empty.image, flexible(stiffness));
        const double bent = bend(plane_values(model), empty.width, empty.height);
        errors.push_back(rms_error(model, empty.background) / empty.noise);
        CAPTURE(bent / truth_bend, errors.back());
        // The stiffer, the closer to a plane (where the surface follows the cells closely, the
        // bend is that of the sky, the same apart from the noise).
        CHECK(bent < previous + 0.001 * truth_bend);
        previous = bent;
    }
    // At 100 % the surface follows only the shapes as large as the image, the vignetting and the
    // wide part of the dome; at 2 % it follows the levels of the cells, noise included (the
    // median of about 350 pixels scatters by 0.07 noise widths).
    CHECK(previous < 0.8 * truth_bend);
    CHECK(errors.front() > 0.04);
    CHECK(errors.front() < 0.12);
    CHECK(errors.front() > errors[2]);
}

TEST_CASE("gradient_removal: the flexible surface has no preferred side or direction",
          "[gradient_removal]") {
    // Mirrored and transposed images give the mirrored and transposed model.
    const Sky sky = make_sky(640, 400, 37);
    const Image model = model_of(sky.image, flexible());
    Image mirrored(640, 400, 1);
    for (std::size_t y = 0; y < 400; ++y) {
        for (std::size_t x = 0; x < 640; ++x) {
            mirrored.plane(0)[y * 640 + x] = sky.image.plane(0)[(399 - y) * 640 + (639 - x)];
        }
    }
    const Image mirrored_model = model_of(mirrored, flexible());
    double largest = 0.0;
    for (std::size_t y = 0; y < 400; ++y) {
        for (std::size_t x = 0; x < 640; ++x) {
            largest =
                std::max(largest, std::abs(static_cast<double>(model.plane(0)[y * 640 + x]) -
                                           mirrored_model.plane(0)[(399 - y) * 640 + (639 - x)]));
        }
    }
    CHECK(largest < 1e-3 * sky.noise);

    const Sky square = make_sky(512, 512, 38);
    const Image square_model = model_of(square.image, flexible());
    Image transposed(512, 512, 1);
    for (std::size_t y = 0; y < 512; ++y) {
        for (std::size_t x = 0; x < 512; ++x) {
            transposed.plane(0)[x * 512 + y] = square.image.plane(0)[y * 512 + x];
        }
    }
    const Image transposed_model = model_of(transposed, flexible());
    largest = 0.0;
    for (std::size_t y = 0; y < 512; ++y) {
        for (std::size_t x = 0; x < 512; ++x) {
            largest =
                std::max(largest, std::abs(static_cast<double>(square_model.plane(0)[y * 512 + x]) -
                                           transposed_model.plane(0)[x * 512 + y]));
        }
    }
    CHECK(largest < 1e-3 * sky.noise);

    // A ridge of light along a line through the middle is followed equally well along the
    // axes and diagonally.
    std::vector<double> errors;
    for (const double degrees : {0.0, 30.0, 45.0, 90.0}) {
        CAPTURE(degrees);
        const double angle = degrees * std::numbers::pi / 180.0;
        const auto ridge = [&](double x, double y) {
            const double across = -(x - 256.0) * std::sin(angle) + (y - 256.0) * std::cos(angle);
            const double width = 0.15 * 512.0;
            return 0.05 + 0.02 * std::exp(-across * across / (2.0 * width * width));
        };
        const Image image = image_of(512, 512, ridge, 0.002, 39);
        std::vector<double> truth(512 * 512);
        for (std::size_t y = 0; y < 512; ++y) {
            for (std::size_t x = 0; x < 512; ++x) {
                truth[y * 512 + x] =
                    ridge(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            }
        }
        errors.push_back(rms_error(model_of(image, flexible()), truth) / 0.002);
        CAPTURE(errors.back());
    }
    const auto [low, high] = std::minmax_element(errors.begin(), errors.end());
    CAPTURE(*low, *high);
    CHECK(*high < 1.5 * *low);
    CHECK(*high < 0.3);
}

TEST_CASE("gradient_removal: the flexible surface handles missing data and small images",
          "[gradient_removal]") {
    const auto tilted = [](double x, double y) { return 0.05 + 0.0001 * x - 0.00005 * y; };
    // The left 40 % without data: it stays without data and the rest is flattened.
    Image image = image_of(300, 200, tilted, 0.002, 42);
    for (std::size_t y = 0; y < 200; ++y) {
        for (std::size_t x = 0; x < 120; ++x) {
            image.plane(0)[y * 300 + x] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    Image corrected = image;
    removal().apply(corrected, flexible());
    for (std::size_t y = 0; y < 200; ++y) {
        for (std::size_t x = 0; x < 300; ++x) {
            CAPTURE(x, y);
            const float sample = corrected.plane(0)[y * 300 + x];
            if (x < 120) {
                CHECK(std::isnan(sample));
            } else {
                // Removed apart from the noise: the image's tilt over the part with data is
                // about 0.018, 9 noise widths.
                CHECK(std::abs(static_cast<double>(sample) - 0.05 - 0.0001 * 210.0 +
                               0.00005 * 100.0) < 5.0 * 0.002);
            }
        }
    }

    // Too few cells, and cells on one line.
    Image few = image_of(300, 200, tilted, 0.002, 43);
    for (std::size_t i = 0; i < few.plane(0).size(); ++i) {
        const std::size_t x = i % 300;
        const std::size_t y = i / 300;
        // Two whole cells (64 x 43 cells, edges at k * 300 / 64 and k * 200 / 43).
        const bool first = x < 4 && y < 4;
        const bool second = x >= 150 && x < 154 && y >= 97 && y < 102;
        if (!first && !second) {
            few.plane(0)[i] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    CHECK_THAT(refusal(few, flexible()),
               ContainsSubstring("only 2 of the") &&
                   ContainsSubstring("too few to fit a flexible surface"));
    Image line = image_of(300, 200, tilted, 0.002, 44);
    for (std::size_t i = 0; i < line.plane(0).size(); ++i) {
        // The pixels of one row of cells.
        if (i / 300 < 97 || i / 300 >= 102) {
            line.plane(0)[i] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    CHECK_THAT(refusal(line, flexible()), ContainsSubstring("lie on one line of the grid"));

    // Small images: corrected, or refused with the image left as it was.
    const std::pair<std::size_t, std::size_t> sizes[] = {{1, 1},   {2, 1},  {3, 1},  {1, 7},
                                                         {2, 2},   {3, 3},  {7, 3},  {64, 2},
                                                         {200, 3}, {5, 90}, {65, 65}};
    for (const auto& [width, height] : sizes) {
        CAPTURE(width, height);
        const Image small = image_of(width, height, tilted, 0.002, 45);
        Image result = small;
        try {
            removal().apply(result, flexible());
            for (const float sample : result.samples()) {
                CHECK(std::isfinite(sample));
            }
            CHECK((width * height >= 3));
        } catch (const starbench::ProcessError& error) {
            CHECK(width * height < 3);
            CHECK_THAT(std::string(error.what()), ContainsSubstring("Very small images"));
            CHECK(starbench::test::identical(result, small));
        }
    }
}

TEST_CASE("gradient_removal: the flexible surface treats each channel like a mono image and "
          "does not depend on the threads",
          "[gradient_removal]") {
    const std::size_t width = 613;
    const std::size_t height = 409;
    Image colour(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const Sky sky = make_sky(width, height, 46 + static_cast<unsigned>(c));
        std::copy(sky.image.samples().begin(), sky.image.samples().end(), colour.plane(c).begin());
    }
    starbench::test::add_special_values(colour, 16);
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const char* correction : {"subtract", "divide"}) {
        CAPTURE(correction);
        const ParameterSet set = flexible(12.0, correction);
        Image single = colour;
        ExecutionContext one_thread;
        one_thread.thread_limit = 1;
        removal().apply(single, set, one_thread);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            Image mono(width, height, 1);
            std::copy(colour.plane(c).begin(), colour.plane(c).end(), mono.samples().begin());
            removal().apply(mono, set);
            Image expected(width, height, 1);
            std::copy(single.plane(c).begin(), single.plane(c).end(), expected.samples().begin());
            CHECK(starbench::test::identical(mono, expected));
        }
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = colour;
            ExecutionContext context;
            context.thread_limit = threads;
            removal().apply(multi, set, context);
            CHECK(fingerprint(multi) == fingerprint(single));
            CHECK(starbench::test::identical(single, multi));
        }
    }
}

TEST_CASE("gradient_removal: the flexible surface stops when cancelled", "[gradient_removal]") {
    const Sky sky = make_sky(512, 512, 49);
    Image original(512, 512, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(sky.image.samples().begin(), sky.image.samples().end(),
                  original.plane(c).begin());
    }
    std::size_t total = 0;
    {
        ExecutionContext context;
        context.thread_limit = 1;
        context.progress = [&](double) { ++total; };
        Image image = original;
        removal().apply(image, flexible(), context);
    }
    REQUIRE(total > 3);
    // While measuring, while fitting and while correcting.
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
        Image image = original;
        CHECK_THROWS_AS(removal().apply(image, flexible(), context), starbench::ProcessCancelled);
        CHECK(reports == at);
        CHECK(starbench::test::identical(image, original));
    }
}

TEST_CASE("gradient_removal shows the background model of both models", "[gradient_removal]") {
    const Sky sky = make_sky(400, 300, 50);
    ParameterSet polynomial = removal().default_parameters();
    polynomial.set("degree", std::int64_t{3});
    for (ParameterSet set : {polynomial, flexible()}) {
        CAPTURE(set.choice("model"));
        const Image model = model_of(sky.image, set);
        Image corrected = sky.image;
        removal().apply(corrected, set);
        // Subtract: corrected = image - model + level, the same level everywhere.
        double low = std::numeric_limits<double>::infinity();
        double high = -low;
        for (std::size_t i = 0; i < sky.light.size(); ++i) {
            const double level = static_cast<double>(corrected.plane(0)[i]) + model.plane(0)[i] -
                                 sky.image.plane(0)[i];
            low = std::min(low, level);
            high = std::max(high, level);
        }
        CHECK(high - low < 1e-6);
        CHECK_THAT(low, WithinAbs(median(sky.background), 0.01));
        // The model does not depend on Correction or Keep background level.
        set.set("correction", std::string("divide"));
        CHECK(starbench::test::identical(model_of(sky.image, set), model));
        set.set("correction", std::string("subtract"));
        set.set("keep_level", false);
        CHECK(starbench::test::identical(model_of(sky.image, set), model));
    }
}
