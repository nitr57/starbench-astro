// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale_reference.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <stdexcept>
#include <vector>

namespace starbench::test {

std::size_t reflect(std::ptrdiff_t i, std::size_t n) {
    if (n == 1) {
        return 0;
    }
    const auto last = static_cast<std::ptrdiff_t>(n - 1);
    while (i < 0 || i > last) {
        if (i < 0) {
            i = -i;
        }
        if (i > last) {
            i = 2 * last - i;
        }
    }
    return static_cast<std::size_t>(i);
}

std::vector<double> direct_convolution(const std::vector<double>& plane, Size size,
                                       const std::vector<double>& weights, std::size_t spacing,
                                       const std::vector<std::uint8_t>& usable) {
    const auto reach = static_cast<std::ptrdiff_t>(weights.size() - 1);
    const auto step = static_cast<std::ptrdiff_t>(spacing);
    std::vector<double> result(size.count());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            double sum = 0.0;
            double weight_sum = 0.0;
            for (std::ptrdiff_t l = -reach; l <= reach; ++l) {
                const std::size_t yy =
                    reflect(static_cast<std::ptrdiff_t>(y) + l * step, size.height);
                for (std::ptrdiff_t k = -reach; k <= reach; ++k) {
                    const std::size_t xx =
                        reflect(static_cast<std::ptrdiff_t>(x) + k * step, size.width);
                    const std::size_t index = yy * size.width + xx;
                    if (!usable.empty() && usable[index] == 0) {
                        continue;
                    }
                    const double w = weights[static_cast<std::size_t>(std::abs(k))] *
                                     weights[static_cast<std::size_t>(std::abs(l))];
                    sum += w * plane[index];
                    weight_sum += w;
                }
            }
            result[y * size.width + x] = weight_sum > 0.0 ? sum / weight_sum : 0.0;
        }
    }
    return result;
}

std::vector<long double> general_convolution(const std::vector<double>& plane, Size size,
                                             const GeneralKernel& kernel, long double scale) {
    bool negative = false;
    for (const double w : kernel.weights) {
        negative = negative || w < 0.0;
    }
    std::vector<long double> result(size.count());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double own = plane[y * size.width + x];
            if (!std::isfinite(own)) {
                result[y * size.width + x] = own;
                continue;
            }
            long double sum = 0.0L;
            long double usable = 0.0L;
            long double missing = 0.0L;
            for (std::size_t j = 0; j < kernel.height; ++j) {
                for (std::size_t i = 0; i < kernel.width; ++i) {
                    const long double w = kernel.weights[j * kernel.width + i];
                    const std::size_t sx =
                        reflect(static_cast<std::ptrdiff_t>(x) - static_cast<std::ptrdiff_t>(i) +
                                    static_cast<std::ptrdiff_t>(kernel.centre_x),
                                size.width);
                    const std::size_t sy =
                        reflect(static_cast<std::ptrdiff_t>(y) - static_cast<std::ptrdiff_t>(j) +
                                    static_cast<std::ptrdiff_t>(kernel.centre_y),
                                size.height);
                    const double v = plane[sy * size.width + sx];
                    if (std::isfinite(v)) {
                        sum += w * v;
                        usable += w;
                    } else {
                        missing += w;
                    }
                }
            }
            long double value = sum;
            if (missing != 0.0L) {
                value =
                    negative ? sum + missing * own : (usable > 0.0L ? sum / usable * scale : 0.0L);
            }
            result[y * size.width + x] = value;
        }
    }
    return result;
}

std::vector<double> separable_convolution(const std::vector<double>& plane, Size size,
                                          const std::vector<double>& weights,
                                          const std::vector<std::uint8_t>& usable) {
    const auto reach = static_cast<std::ptrdiff_t>(weights.size() - 1);
    // The reflected position of every offset from -reach to n - 1 + reach, once per line length:
    // reflect takes a step per reflection, and a reach far beyond a short line reflects often.
    const auto reflected = [reach](std::size_t n) {
        std::vector<std::size_t> table(n + 2 * static_cast<std::size_t>(reach));
        for (std::size_t i = 0; i < table.size(); ++i) {
            table[i] = reflect(static_cast<std::ptrdiff_t>(i) - reach, n);
        }
        return table;
    };
    const std::vector<std::size_t> columns = reflected(size.width);
    const std::vector<std::size_t> rows = reflected(size.height);
    const auto weight = [&](std::ptrdiff_t k) {
        return static_cast<long double>(weights[static_cast<std::size_t>(std::abs(k))]);
    };
    const std::size_t count = size.count();
    std::vector<long double> sums(count);
    std::vector<long double> weight_sums(count);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            long double sum = 0.0L;
            long double weight_sum = 0.0L;
            for (std::ptrdiff_t k = -reach; k <= reach; ++k) {
                const std::size_t index =
                    y * size.width +
                    columns[static_cast<std::size_t>(static_cast<std::ptrdiff_t>(x) + k + reach)];
                if (!usable.empty() && usable[index] == 0) {
                    continue;
                }
                sum += weight(k) * static_cast<long double>(plane[index]);
                weight_sum += weight(k);
            }
            sums[y * size.width + x] = sum;
            weight_sums[y * size.width + x] = weight_sum;
        }
    }
    std::vector<double> result(count);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            long double sum = 0.0L;
            long double weight_sum = 0.0L;
            for (std::ptrdiff_t l = -reach; l <= reach; ++l) {
                const std::size_t index =
                    rows[static_cast<std::size_t>(static_cast<std::ptrdiff_t>(y) + l + reach)] *
                        size.width +
                    x;
                sum += weight(l) * sums[index];
                weight_sum += weight(l) * weight_sums[index];
            }
            result[y * size.width + x] =
                weight_sum > 0.0L ? static_cast<double>(sum / weight_sum) : 0.0;
        }
    }
    return result;
}

const std::vector<double>& b3_weights() {
    static const std::vector<double> weights{6.0 / 16.0, 4.0 / 16.0, 1.0 / 16.0};
    return weights;
}

std::vector<double> gaussian_weights(double sigma) {
    const auto reach = static_cast<std::size_t>(std::ceil(4.0 * sigma));
    std::vector<double> weights(reach + 1);
    double sum = 0.0;
    for (std::size_t k = 0; k <= reach; ++k) {
        const auto d = static_cast<double>(k);
        weights[k] = std::exp(-d * d / (2.0 * sigma * sigma));
        sum += k == 0 ? weights[k] : 2.0 * weights[k];
    }
    for (double& w : weights) {
        w /= sum;
    }
    return weights;
}

std::vector<std::vector<double>> starlet_planes(const std::vector<double>& plane, Size size,
                                                std::size_t layers,
                                                const std::vector<std::uint8_t>& usable) {
    std::vector<std::vector<double>> planes{plane};
    for (std::size_t j = 0; j < layers; ++j) {
        planes.push_back(
            direct_convolution(planes.back(), size, b3_weights(), std::size_t{1} << j, usable));
    }
    return planes;
}

double reference_noise_factor(std::size_t layer) {
    static std::mutex mutex;
    static std::map<std::size_t, double> cache;
    const std::lock_guard lock(mutex);
    if (const auto found = cache.find(layer); found != cache.end()) {
        return found->second;
    }
    // The impulse response of c_{layer+1} reaches 2 (2^(layer+1) - 1) samples.
    const std::size_t reach = 2 * ((std::size_t{1} << (layer + 1)) - 1);
    const Size size{2 * reach + 3, 2 * reach + 3};
    std::vector<double> impulse(size.count(), 0.0);
    impulse[(reach + 1) * size.width + reach + 1] = 1.0;
    const auto planes = starlet_planes(impulse, size, layer + 1, {});
    double squares = 0.0;
    for (std::size_t i = 0; i < size.count(); ++i) {
        const double w = planes[layer][i] - planes[layer + 1][i];
        squares += w * w;
    }
    const double factor = std::sqrt(squares);
    cache[layer] = factor;
    return factor;
}

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
}

double robust_sigma(const std::vector<double>& values) {
    const double m = median(values);
    std::vector<double> deviations;
    deviations.reserve(values.size());
    for (const double v : values) {
        deviations.push_back(std::abs(v - m));
    }
    return 1.4826 * median(deviations);
}

double reference_noise(const std::vector<std::vector<double>>& planes,
                       const std::vector<std::uint8_t>& usable) {
    std::vector<double> details;
    for (std::size_t i = 0; i < planes[0].size(); ++i) {
        if (usable.empty() || usable[i] != 0) {
            details.push_back(planes[0][i] - planes[1][i]);
        }
    }
    return robust_sigma(details) / reference_noise_factor(0);
}

double reference_support_noise(const std::vector<double>& plane, Size size,
                               const std::vector<std::uint8_t>& usable, std::size_t* layers) {
    const auto planes = starlet_planes(plane, size, 4, usable);
    const double seed = reference_noise(planes, usable);
    if (layers != nullptr) {
        *layers = 0;
    }
    std::size_t count = 0;
    for (std::size_t i = 0; i < plane.size(); ++i) {
        count += usable.empty() || usable[i] != 0 ? 1U : 0U;
    }
    if (!(seed > 0.0)) {
        return seed;
    }
    // The narrowing of the standard deviation of w_1 by the cut, for J = 2, 3, 4: computed
    // separately (by quadrature of the correlated normal layers, confirmed by Monte Carlo;
    // tests/make_noise_narrowing_reference.py computes them again).
    const std::vector<double> narrowing{0.9852885, 0.9852975, 0.9852979};
    const std::size_t needed = std::max<std::size_t>(
        64, static_cast<std::size_t>(std::ceil(0.05 * static_cast<double>(count))));
    for (std::size_t J = 4; J >= 2; --J) {
        std::vector<double> x;
        std::vector<double> m;
        for (std::size_t i = 0; i < plane.size(); ++i) {
            if (!usable.empty() && usable[i] == 0) {
                continue;
            }
            double significance = 0.0;
            for (std::size_t j = 0; j < J; ++j) {
                significance = std::max(significance, std::abs(planes[j][i] - planes[j + 1][i]) /
                                                          reference_noise_factor(j));
            }
            x.push_back((planes[0][i] - planes[1][i]) / reference_noise_factor(0));
            m.push_back(significance);
        }
        // f(sigma) and the number of samples it keeps.
        const auto f = [&](double sigma, std::size_t& kept) {
            double sum = 0.0;
            double squares = 0.0;
            kept = 0;
            for (std::size_t i = 0; i < x.size(); ++i) {
                if (m[i] < 3.0 * sigma) {
                    sum += x[i];
                    squares += x[i] * x[i];
                    ++kept;
                }
            }
            if (kept < 2) {
                return 0.0;
            }
            const double n = static_cast<double>(kept);
            const double mean = sum / n;
            return std::sqrt(std::max(0.0, squares / n - mean * mean)) / narrowing[J - 2];
        };
        double sigma = seed;
        double below = 0.0;   // f above the identity here
        double above = 1e300; // f at or below the identity here
        bool found = false;
        std::size_t kept = 0;
        for (int step = 0; step < 200 && !found; ++step) {
            const double next = f(sigma, kept);
            if (next == sigma) {
                found = true;
                break;
            }
            if (next > sigma) {
                below = sigma;
            } else {
                above = sigma;
            }
            if (above - below <= 1e-6 * above) {
                sigma = 0.5 * (below + above);
                found = true;
                break;
            }
            sigma = step < 40 && next > below && next < above ? next : 0.5 * (below + above);
        }
        if (!found) {
            continue;
        }
        f(sigma, kept);
        if (kept >= needed) {
            if (layers != nullptr) {
                *layers = J;
            }
            return sigma;
        }
    }
    return seed;
}

std::vector<double> star_field(Size size, double background, const std::vector<Star>& stars) {
    std::vector<double> plane(size.count(), background);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            for (const Star& star : stars) {
                const double dx = static_cast<double>(x) - star.x;
                const double dy = static_cast<double>(y) - star.y;
                plane[y * size.width + x] +=
                    star.peak * std::exp(-(dx * dx + dy * dy) / (2.0 * star.width * star.width));
            }
        }
    }
    return plane;
}

std::vector<float> as_floats(const std::vector<double>& plane) {
    std::vector<float> floats(plane.size());
    std::transform(plane.begin(), plane.end(), floats.begin(),
                   [](double value) { return static_cast<float>(value); });
    return floats;
}

std::vector<float> with_noise(const std::vector<double>& plane, double sigma, unsigned seed) {
    // The standard fixes the numbers of std::mt19937 but not those of std::normal_distribution,
    // which every standard library computes its own way. So that the noise, and with it what the
    // tests measure, is the same on every system, the normal deviates are made here from the
    // generator's numbers, in pairs, by the transformation of G. E. P. Box and M. E. Muller, "A
    // note on the generation of random normal deviates", Annals of Mathematical Statistics 29
    // (1958), 610-611: with u and v uniform in (0, 1), sqrt(-2 ln u) cos(2 pi v) and
    // sqrt(-2 ln u) sin(2 pi v) are independent standard normal deviates.
    std::mt19937 generator(seed);
    const auto uniform = [&generator] {
        // The middle of one of 2^32 equal parts of (0, 1): never 0 or 1.
        return (static_cast<double>(generator()) + 0.5) / 4294967296.0;
    };
    constexpr double two_pi = 6.283185307179586476925286766559;
    std::vector<float> result(plane.size());
    for (std::size_t i = 0; i < plane.size(); i += 2) {
        const double radius = std::sqrt(-2.0 * std::log(uniform()));
        const double angle = two_pi * uniform();
        result[i] = static_cast<float>(plane[i] + sigma * radius * std::cos(angle));
        if (i + 1 < plane.size()) {
            result[i + 1] = static_cast<float>(plane[i + 1] + sigma * radius * std::sin(angle));
        }
    }
    return result;
}

namespace {

template <typename Visit>
void within(Size size, double x, double y, double radius, const Visit& visit) {
    for (std::size_t yy = 0; yy < size.height; ++yy) {
        for (std::size_t xx = 0; xx < size.width; ++xx) {
            const double dx = static_cast<double>(xx) - x;
            const double dy = static_cast<double>(yy) - y;
            if (dx * dx + dy * dy <= radius * radius) {
                visit(yy * size.width + xx, dx * dx + dy * dy);
            }
        }
    }
}

} // namespace

double aperture_flux(const std::vector<double>& plane, Size size, double x, double y, double radius,
                     double background) {
    double sum = 0.0;
    within(size, x, y, radius, [&](std::size_t i, double /*r2*/) { sum += plane[i] - background; });
    return sum;
}

double moment_fwhm(const std::vector<double>& plane, Size size, double x, double y, double radius,
                   double background) {
    double sum = 0.0;
    double moment = 0.0;
    within(size, x, y, radius, [&](std::size_t i, double r2) {
        sum += plane[i] - background;
        moment += (plane[i] - background) * r2;
    });
    // For a circular Gaussian, the mean of r^2 is 2 sigma^2.
    const double sigma = std::sqrt(moment / sum / 2.0);
    return 2.0 * std::sqrt(2.0 * std::log(2.0)) * sigma;
}

namespace {

constexpr double no_value = std::numeric_limits<double>::quiet_NaN();

/// Position i of a line of n samples reflected with the edge sample repeated, period 2n.
std::size_t reflect_repeated(long i, std::size_t n) {
    const long period = 2 * static_cast<long>(n);
    long m = i % period;
    if (m < 0) {
        m += period;
    }
    return m >= static_cast<long>(n) ? static_cast<std::size_t>(period - 1 - m)
                                     : static_cast<std::size_t>(m);
}

std::vector<std::uint8_t> finite_marks(const std::vector<double>& plane) {
    std::vector<std::uint8_t> usable(plane.size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        usable[i] = std::isfinite(plane[i]) ? 1 : 0;
    }
    return usable;
}

/// The planes c_0 .. c_layers of the chosen transform, NaN where plane is not finite.
std::vector<std::vector<double>> transform_planes(const std::vector<double>& plane, Size size,
                                                  std::size_t layers, bool median_wavelet) {
    if (median_wavelet) {
        return reference_median_wavelet_planes(plane, size, layers, true);
    }
    const std::vector<std::uint8_t> usable = finite_marks(plane);
    std::vector<std::vector<double>> planes = starlet_planes(plane, size, layers, usable);
    for (auto& c : planes) {
        for (std::size_t i = 0; i < c.size(); ++i) {
            c[i] = usable[i] != 0 ? c[i] : no_value;
        }
    }
    return planes;
}

/// The sampled Gaussian of width blur in two dimensions, (2 reach + 1)^2 weights of sum 1, reach
/// int(6 blur + 1/2); the single weight 1 for blur 0.
std::vector<double> blur_kernel(double blur, std::size_t& reach) {
    reach = blur > 0.0 ? static_cast<std::size_t>(6.0 * blur + 0.5) : 0;
    const std::size_t n = 2 * reach + 1;
    std::vector<double> kernel(n * n);
    double sum = 0.0;
    for (std::size_t y = 0; y < n; ++y) {
        for (std::size_t x = 0; x < n; ++x) {
            const double dx = static_cast<double>(x) - static_cast<double>(reach);
            const double dy = static_cast<double>(y) - static_cast<double>(reach);
            kernel[y * n + x] =
                blur > 0.0 ? std::exp(-(dx * dx + dy * dy) / (2.0 * blur * blur)) : 1.0;
            sum += kernel[y * n + x];
        }
    }
    for (double& k : kernel) {
        k /= sum;
    }
    return kernel;
}

/// The correlation along the rows at the lag of white noise blurred by the kernel.
double kernel_correlation(const std::vector<double>& kernel, std::size_t reach, std::size_t lag) {
    const std::size_t n = 2 * reach + 1;
    double zero = 0.0;
    double at_lag = 0.0;
    for (std::size_t y = 0; y < n; ++y) {
        for (std::size_t x = 0; x < n; ++x) {
            const double k = kernel[y * n + x];
            zero += k * k;
            if (x + lag < n) {
                at_lag += k * kernel[y * n + x + lag];
            }
        }
    }
    return at_lag / zero;
}

} // namespace

ClippedLevel reference_clipped(const std::vector<double>& values, double widths) {
    const auto ceiling = static_cast<double>(std::numeric_limits<float>::max());
    double lower = -std::numeric_limits<double>::max();
    double upper = ceiling;
    std::size_t count = 0;
    bool found = false;
    ClippedLevel result;
    for (int round = 0; round < 10; ++round) {
        std::vector<double> kept;
        for (const double v : values) {
            if (std::isfinite(v) && v >= lower && v <= upper) {
                kept.push_back(v);
            }
        }
        if (kept.empty()) {
            break;
        }
        const double level = median(kept);
        std::vector<double> deviations;
        deviations.reserve(kept.size());
        for (const double v : kept) {
            deviations.push_back(std::abs(v - level));
        }
        const double noise = 1.4826 * median(deviations);
        const bool settled = found && std::abs(level - result.level) <= 0.001 * noise;
        found = true;
        result = ClippedLevel{.level = level, .noise = noise};
        if (kept.size() == count || settled) {
            break;
        }
        count = kept.size();
        const double next_lower = level - widths * noise;
        const double next_upper = std::min(ceiling, level + widths * noise);
        if (next_lower == lower && next_upper == upper) {
            break;
        }
        lower = next_lower;
        upper = next_upper;
    }
    return result;
}

std::vector<double> reference_median_scale(const std::vector<double>& plane, Size size, long radius,
                                           bool one_disc) {
    std::vector<double> result(plane.size());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double centre = plane[y * size.width + x];
            if (!std::isfinite(centre)) {
                result[y * size.width + x] = centre;
                continue;
            }
            std::vector<double> inner;
            std::vector<double> outer;
            for (long dy = -radius; dy <= radius; ++dy) {
                for (long dx = -radius; dx <= radius; ++dx) {
                    const long d2 = dx * dx + dy * dy;
                    if (one_disc ? 2 * d2 > 2 * radius * radius + radius
                                 : d2 > radius * radius + radius) {
                        continue;
                    }
                    const double v =
                        plane[reflect_repeated(static_cast<long>(y) + dy, size.height) *
                                  size.width +
                              reflect_repeated(static_cast<long>(x) + dx, size.width)];
                    if (!std::isfinite(v)) {
                        continue;
                    }
                    outer.push_back(v);
                    if (d2 <= radius * radius) {
                        inner.push_back(v);
                    }
                }
            }
            result[y * size.width + x] =
                one_disc ? median(outer) : (median(inner) + median(outer)) / 2.0;
        }
    }
    return result;
}

std::vector<std::vector<double>> reference_median_wavelet_planes(const std::vector<double>& plane,
                                                                 Size size, std::size_t layers,
                                                                 bool one_disc) {
    const std::vector<std::uint8_t> usable = finite_marks(plane);
    std::vector<double> c = plane;
    for (std::size_t i = 0; i < c.size(); ++i) {
        c[i] = usable[i] != 0 ? c[i] : no_value;
    }
    std::vector<std::vector<double>> planes{c};
    for (std::size_t layer = 0; layer < layers; ++layer) {
        const std::vector<double>& finer = planes.back();
        const std::vector<double> medians =
            reference_median_scale(finer, size, 2L << static_cast<long>(layer), one_disc);
        std::vector<double> residuals;
        for (std::size_t i = 0; i < finer.size(); ++i) {
            if (usable[i] != 0) {
                residuals.push_back(finer[i] - medians[i]);
            }
        }
        const double noise = reference_clipped(residuals).noise;
        std::vector<double> smoothed(finer.size(), 0.0);
        for (std::size_t i = 0; i < finer.size(); ++i) {
            if (usable[i] != 0) {
                const double m = finer[i] - medians[i];
                smoothed[i] = std::abs(m) > 3.0 * noise ? finer[i] - m : finer[i];
            }
        }
        std::vector<double> coarser =
            direct_convolution(smoothed, size, b3_weights(), std::size_t{1} << layer, usable);
        for (std::size_t i = 0; i < coarser.size(); ++i) {
            coarser[i] = usable[i] != 0 ? coarser[i] : no_value;
        }
        planes.push_back(std::move(coarser));
    }
    return planes;
}

GuardBranch reference_guard_branch(double i1, double changed, double sigma, bool positive_plane) {
    const double low = 2.0 * sigma;
    const double high = 6.0 * sigma;
    // A comparison with NaN is false: such a pixel takes the addition.
    if (!positive_plane || !(i1 > low) || !(changed > 0.0)) {
        return GuardBranch::addition;
    }
    if (i1 >= high) {
        return GuardBranch::ratio;
    }
    const double t = (i1 - low) / (high - low);
    return t * t * (3.0 - 2.0 * t) < 1.0 ? GuardBranch::blend : GuardBranch::ratio;
}

std::array<double, 3> reference_guarded_brightness(const std::array<double, 3>& channels, double i1,
                                                   double changed, double sigma,
                                                   bool positive_plane) {
    const double d = changed - i1;
    std::array<double, 3> result{};
    switch (reference_guard_branch(i1, changed, sigma, positive_plane)) {
    case GuardBranch::addition:
        for (std::size_t c = 0; c < 3; ++c) {
            result[c] = channels[c] + d;
        }
        break;
    case GuardBranch::blend: {
        const double low = 2.0 * sigma;
        const double t = (i1 - low) / (6.0 * sigma - low);
        const double q = t * t * (3.0 - 2.0 * t);
        for (std::size_t c = 0; c < 3; ++c) {
            result[c] = channels[c] + d * ((1.0 - q) + q * channels[c] / i1);
        }
        break;
    }
    case GuardBranch::ratio:
        for (std::size_t c = 0; c < 3; ++c) {
            result[c] = channels[c] * (changed / i1);
        }
        break;
    }
    return result;
}

std::vector<std::uint8_t> reference_flat_samples(const std::vector<double>& plane, Size size) {
    constexpr std::size_t side = 5;
    std::vector<std::uint8_t> flat(plane.size(), 0);
    for (std::size_t top = 0; top + side <= size.height; ++top) {
        for (std::size_t left = 0; left + side <= size.width; ++left) {
            const double value = plane[top * size.width + left];
            bool even = std::isfinite(value);
            for (std::size_t y = top; y < top + side && even; ++y) {
                for (std::size_t x = left; x < left + side && even; ++x) {
                    even = plane[y * size.width + x] == value;
                }
            }
            for (std::size_t y = top; y < top + side && even; ++y) {
                for (std::size_t x = left; x < left + side; ++x) {
                    flat[y * size.width + x] = 1;
                }
            }
        }
    }
    // Two steps: each round marks the finite neighbours of equal value of the marks so far.
    for (int step = 0; step < 2; ++step) {
        std::vector<std::uint8_t> next = flat;
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const std::size_t i = y * size.width + x;
                if (flat[i] == 0) {
                    continue;
                }
                const auto reach = [&](std::size_t u, std::size_t v) {
                    const std::size_t j = v * size.width + u;
                    if (std::isfinite(plane[j]) && plane[j] == plane[i]) {
                        next[j] = 1;
                    }
                };
                if (x > 0) {
                    reach(x - 1, y);
                }
                if (x + 1 < size.width) {
                    reach(x + 1, y);
                }
                if (y > 0) {
                    reach(x, y - 1);
                }
                if (y + 1 < size.height) {
                    reach(x, y + 1);
                }
            }
        }
        flat = std::move(next);
    }
    return flat;
}

namespace {

/// The differences at the lag of the pairs along the rows and the columns whose samples are both
/// finite and outside the areas without noise, and the count of all pairs.
std::vector<double> taken_differences(const std::vector<double>& plane, Size size, std::size_t lag,
                                      const std::vector<std::uint8_t>& flat, std::size_t& pairs) {
    const auto taken = [&](std::size_t i) { return std::isfinite(plane[i]) && flat[i] == 0; };
    std::vector<double> differences;
    pairs = 0;
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const std::size_t i = y * size.width + x;
            for (const std::size_t j : {x + lag < size.width ? i + lag : i,
                                        y + lag < size.height ? i + lag * size.width : i}) {
                if (j == i) {
                    continue;
                }
                ++pairs;
                if (taken(i) && taken(j)) {
                    differences.push_back(plane[j] - plane[i]);
                }
            }
        }
    }
    return differences;
}

} // namespace

double reference_brightness_noise(const std::vector<double>& brightness, Size size) {
    const std::vector<std::uint8_t> flat = reference_flat_samples(brightness, size);
    for (std::size_t lag = 1; lag <= 2; ++lag) {
        std::size_t pairs = 0;
        const std::size_t left = taken_differences(brightness, size, lag, flat, pairs).size();
        if (pairs > 32768 && 4 * left >= pairs) {
            throw std::invalid_argument(
                "reference_brightness_noise: the sample of pairs of a large image is not modelled");
        }
    }
    return reference_neighbour_noise(brightness, size, 0).sigma;
}

std::vector<std::vector<float>> small_border_image() {
    const Size size = small_border_size;
    std::vector<std::vector<float>> channels(3, std::vector<float>(size.count(), 0.0F));
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 8; x < size.width; ++x) {
            const bool even = (x + y) % 2 == 0;
            channels[0][y * size.width + x] = even ? 0.75F : 0.25F;
            channels[1][y * size.width + x] = even ? 0.375F : 0.125F;
        }
    }
    return channels;
}

std::vector<std::vector<float>> large_border_image() {
    const Size size = large_border_size;
    constexpr std::size_t border = 170;
    constexpr double noise = 0.01;
    // I1 about 4 widths of its noise, noise / sqrt(3), above black.
    const std::array<double, 3> level{0.042, 0.018, 0.009};
    std::vector<std::vector<float>> channels;
    for (std::size_t c = 0; c < 3; ++c) {
        const std::vector<float> noisy = with_noise(std::vector<double>(size.count(), level.at(c)),
                                                    noise, 91 + static_cast<unsigned>(c));
        std::vector<float> channel(size.count(), 0.0F);
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = border; x < size.width; ++x) {
                channel[y * size.width + x] = noisy[y * size.width + x];
            }
        }
        channels.push_back(std::move(channel));
    }
    return channels;
}

GuardAgreement reference_guard_agreement(const std::vector<std::vector<float>>& before,
                                         const std::vector<std::vector<float>>& after, double sigma,
                                         double other_sigma) {
    GuardAgreement result;
    for (std::size_t i = 0; i < before.at(0).size(); ++i) {
        std::array<double, 3> was{};
        std::array<double, 3> now{};
        bool finite = true;
        for (std::size_t c = 0; c < 3; ++c) {
            was.at(c) = before.at(c).at(i);
            now.at(c) = after.at(c).at(i);
            finite = finite && std::isfinite(was.at(c)) && std::isfinite(now.at(c));
        }
        if (!finite) {
            continue;
        }
        const double i1 = (was[0] + was[1] + was[2]) / 3.0;
        const double changed = (now[0] + now[1] + now[2]) / 3.0;
        result.changed += std::abs(changed - i1) > 1e-4 ? 1U : 0U;
        const auto want = reference_guarded_brightness(was, i1, changed, sigma);
        const auto other = reference_guarded_brightness(was, i1, changed, other_sigma);
        for (std::size_t c = 0; c < 3; ++c) {
            result.largest = std::max(result.largest, std::abs(now.at(c) - want.at(c)) /
                                                          std::max(1.0, std::abs(want.at(c))));
            result.other = std::max(result.other, std::abs(now.at(c) - other.at(c)) /
                                                      std::max(1.0, std::abs(other.at(c))));
        }
    }
    return result;
}

ReferenceNoise reference_neighbour_noise(const std::vector<double>& plane, Size size,
                                         std::size_t layers) {
    const std::vector<std::uint8_t> flat = reference_flat_samples(plane, size);
    std::array<double, 2> spread{};
    for (std::size_t lag = 1; lag <= 2; ++lag) {
        std::size_t pairs = 0;
        spread.at(lag - 1) =
            reference_clipped(taken_differences(plane, size, lag, flat, pairs)).noise;
    }
    ReferenceNoise result;
    if (spread[0] > 0.0 && spread[1] > 0.0) {
        double nearest = std::numeric_limits<double>::infinity();
        for (int i = 0; i <= 30; ++i) {
            const double blur = i / 20.0;
            std::size_t reach = 0;
            const std::vector<double> kernel = blur_kernel(blur, reach);
            const double model = std::sqrt((1.0 - kernel_correlation(kernel, reach, 1)) /
                                           (1.0 - kernel_correlation(kernel, reach, 2)));
            if (std::abs(model - spread[0] / spread[1]) < nearest) {
                nearest = std::abs(model - spread[0] / spread[1]);
                result.blur = blur;
            }
        }
    }
    std::size_t reach = 0;
    const std::vector<double> kernel = blur_kernel(result.blur, reach);
    result.sigma = spread[0] / std::sqrt(2.0 * (1.0 - kernel_correlation(kernel, reach, 1)));
    // The factors: the blurred impulse decomposed in two dimensions, far from every border.
    const std::size_t half = reach + 2 * ((std::size_t{1} << layers) - 1) + 2;
    const Size impulse_size{2 * half + 1, 2 * half + 1};
    std::vector<double> impulse(impulse_size.count(), 0.0);
    double kernel_squares = 0.0;
    for (std::size_t y = 0; y <= 2 * reach; ++y) {
        for (std::size_t x = 0; x <= 2 * reach; ++x) {
            const double k = kernel[y * (2 * reach + 1) + x];
            impulse[(half - reach + y) * impulse_size.width + half - reach + x] = k;
            kernel_squares += k * k;
        }
    }
    const auto planes = starlet_planes(impulse, impulse_size, layers, {});
    for (std::size_t j = 0; j < layers; ++j) {
        double squares = 0.0;
        for (std::size_t i = 0; i < impulse.size(); ++i) {
            const double w = planes[j][i] - planes[j + 1][i];
            squares += w * w;
        }
        result.layers.push_back(result.sigma * std::sqrt(squares / kernel_squares));
    }
    return result;
}

std::vector<double> reference_noise_level(const std::vector<double>& plane, Size size) {
    const std::vector<std::uint8_t> usable = finite_marks(plane);
    const auto planes = starlet_planes(plane, size, 4, usable);
    std::vector<double> levels;
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (usable[i] != 0) {
            levels.push_back(planes[4][i]);
        }
    }
    std::vector<double> factor(plane.size(), 1.0);
    if (levels.empty()) {
        return factor;
    }
    std::vector<double> sorted = levels;
    std::sort(sorted.begin(), sorted.end());
    const std::size_t n = sorted.size();
    const auto quantile = [&](double q) {
        const double position = q * static_cast<double>(n - 1);
        const auto lower = static_cast<std::size_t>(std::floor(position));
        const double fraction = position - static_cast<double>(lower);
        return lower + 1 < n ? sorted[lower] + fraction * (sorted[lower + 1] - sorted[lower])
                             : sorted[lower];
    };
    std::array<double, 25> edges{};
    for (std::size_t k = 0; k < edges.size(); ++k) {
        edges.at(k) = quantile(0.995 * static_cast<double>(k) / 24.0);
    }
    const double sky = median(sorted);
    std::vector<std::array<double, 3>> points; // level, variance, weight
    for (std::size_t k = 0; k < 24; ++k) {
        std::vector<double> in_levels;
        std::vector<double> in_details;
        for (std::size_t i = 0; i < plane.size(); ++i) {
            if (usable[i] != 0 && planes[4][i] >= edges.at(k) && planes[4][i] < edges.at(k + 1)) {
                in_levels.push_back(planes[4][i]);
                in_details.push_back(planes[0][i] - planes[1][i]);
            }
        }
        if (in_levels.size() < 2000) {
            continue;
        }
        const double sigma = reference_clipped(in_details).noise / reference_noise_factor(0);
        points.push_back({median(in_levels), sigma * sigma, static_cast<double>(in_levels.size())});
    }
    if (points.size() < 2) {
        return factor;
    }
    double weight = 0.0;
    double mean_x = 0.0;
    double mean_y = 0.0;
    for (const auto& [x, y, w] : points) {
        weight += w;
        mean_x += w * x;
        mean_y += w * y;
    }
    mean_x /= weight;
    mean_y /= weight;
    double sxx = 0.0;
    double sxy = 0.0;
    for (const auto& [x, y, w] : points) {
        sxx += w * (x - mean_x) * (x - mean_x);
        sxy += w * (x - mean_x) * (y - mean_y);
    }
    const double slope = sxx > 0.0 ? sxy / sxx : 0.0;
    const double offset = mean_y - slope * mean_x;
    const double rise = std::max(slope, 0.0);
    const double floor = offset + rise * sky;
    if (!(floor > 0.0)) {
        return factor;
    }
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (usable[i] != 0) {
            factor[i] = std::sqrt(std::max(offset + rise * planes[4][i], floor) / floor);
        }
    }
    return factor;
}

ReferenceSources reference_compact_sources(const std::vector<double>& plane, Size size,
                                           const std::vector<double>& noise, double sample_noise,
                                           const std::vector<double>& factor) {
    const std::vector<std::uint8_t> usable = finite_marks(plane);
    const std::size_t count = plane.size();
    const double sigma = sample_noise;
    const auto w = static_cast<long>(size.width);
    const auto h = static_cast<long>(size.height);

    // The estimate by iterative filtering with the support of the first five starlet layers.
    const auto planes = starlet_planes(plane, size, 5, usable);
    std::vector<std::uint8_t> support(count, 0);
    std::vector<double> supported(count, 0.0);
    double floor = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < count; ++i) {
        if (usable[i] == 0) {
            continue;
        }
        floor = std::min(floor, planes[2][i]);
        for (std::size_t j = 0; j < 5; ++j) {
            const double d = planes[j][i] - planes[j + 1][i];
            if (std::abs(d) >= 3.0 * noise[j] * factor[i]) {
                support[i] = static_cast<std::uint8_t>(support[i] | (1U << j));
                supported[i] += d;
            }
        }
    }
    std::vector<double> estimate(count, no_value);
    for (std::size_t i = 0; i < count; ++i) {
        if (usable[i] != 0) {
            estimate[i] = planes[5][i] + supported[i];
        }
    }
    for (int round = 0; round < 3; ++round) {
        const auto of_estimate = starlet_planes(estimate, size, 5, usable);
        for (std::size_t i = 0; i < count; ++i) {
            if (usable[i] == 0) {
                continue;
            }
            double back = 0.0;
            for (std::size_t j = 0; j < 5; ++j) {
                if ((support[i] & (1U << j)) != 0) {
                    back += of_estimate[j][i] - of_estimate[j + 1][i];
                }
            }
            estimate[i] = std::max(
                estimate[i] + (planes[5][i] - of_estimate[5][i]) + (supported[i] - back), floor);
        }
    }

    // S0: the estimate above the four finest scales of its median transform.
    std::vector<double> medians = estimate;
    for (long radius = 1; radius <= 8; radius *= 2) {
        medians = reference_median_scale(medians, size, radius, true);
    }
    std::vector<double> sharp(count, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        if (usable[i] != 0) {
            sharp[i] = std::max(estimate[i] - medians[i], 0.0);
        }
    }

    // The centres: local maxima of the layers of 2 and 4 pixels above 3.5 noise widths.
    std::vector<std::size_t> centres;
    for (long y = 0; y < h; ++y) {
        for (long x = 0; x < w; ++x) {
            const auto i = static_cast<std::size_t>(y * w + x);
            if (usable[i] == 0) {
                continue;
            }
            bool centre = false;
            for (std::size_t j = 1; j <= 2; ++j) {
                const double d = planes[j][i] - planes[j + 1][i];
                double highest = -std::numeric_limits<double>::infinity();
                for (long dy = -1; dy <= 1; ++dy) {
                    for (long dx = -1; dx <= 1; ++dx) {
                        if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h) {
                            continue;
                        }
                        const auto k = static_cast<std::size_t>((y + dy) * w + x + dx);
                        if (usable[k] != 0) {
                            highest = std::max(highest, planes[j][k] - planes[j + 1][k]);
                        }
                    }
                }
                centre = centre || (d >= highest && d > 3.5 * noise[j] * factor[i]);
            }
            if (centre) {
                centres.push_back(i);
            }
        }
    }

    // The radius of each source from the rings of S0, the window of the discs.
    std::vector<double> window(count, 0.0);
    for (const std::size_t c : centres) {
        const auto cx = static_cast<long>(c % size.width);
        const auto cy = static_cast<long>(c / size.width);
        long radius = 24;
        double inside = sharp[c];
        for (long ring = 1; ring <= 24; ++ring) {
            double sum = 0.0;
            std::size_t n = 0;
            for (long dy = -24; dy <= 24; ++dy) {
                for (long dx = -24; dx <= 24; ++dx) {
                    if (std::lround(std::hypot(static_cast<double>(dx), static_cast<double>(dy))) !=
                            ring ||
                        cx + dx < 0 || cy + dy < 0 || cx + dx >= w || cy + dy >= h) {
                        continue;
                    }
                    const auto k = static_cast<std::size_t>((cy + dy) * w + cx + dx);
                    if (usable[k] != 0) {
                        sum += sharp[k];
                        ++n;
                    }
                }
            }
            const double mean = n > 0 ? sum / static_cast<double>(n) : 0.0;
            if (n == 0 || mean < 0.5 * sigma * factor[c] || mean > inside) {
                radius = ring;
                break;
            }
            inside = mean;
        }
        const long r = radius + 1;
        for (long y = std::max(cy - r, 0L); y <= std::min(cy + r, h - 1); ++y) {
            for (long x = std::max(cx - r, 0L); x <= std::min(cx + r, w - 1); ++x) {
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) {
                    window[static_cast<std::size_t>(y * w + x)] = 1.0;
                }
            }
        }
    }
    window = direct_convolution(window, size, b3_weights(), 1, {});

    // S1, its smoothing and the blend.
    std::vector<double> windowed(count, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        windowed[i] = sharp[i] * window[i];
    }
    const std::vector<double> smooth = direct_convolution(windowed, size, b3_weights(), 1, usable);
    ReferenceSources result;
    result.sources = centres.size();
    result.model.assign(count, 0.0);
    result.core.assign(count, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        if (usable[i] == 0) {
            continue;
        }
        double nearest = std::numeric_limits<double>::infinity();
        for (const std::size_t c : centres) {
            const double dx =
                static_cast<double>(i % size.width) - static_cast<double>(c % size.width);
            const double dy =
                static_cast<double>(i / size.width) - static_cast<double>(c / size.width);
            nearest = std::min(nearest, dx * dx + dy * dy);
        }
        const double kappa = std::exp(-nearest / (2.0 * 0.7 * 0.7));
        const double scale = 3.0 * sigma * factor[i];
        const double share =
            scale > 0.0 ? std::clamp(smooth[i] / scale, 0.0, 1.0) : (smooth[i] > 0.0 ? 1.0 : 0.0);
        const double a = std::max(share, kappa);
        result.model[i] = a * windowed[i] + (1.0 - a) * smooth[i];
        result.core[i] = kappa;
    }
    return result;
}

double reference_hard_light(double b, double d) {
    const double end = std::min(std::max(b, 0.0), 1.0);
    const double layer = 0.5 + d / 2.0;
    const double laid =
        layer <= 0.5 ? end * (2.0 * layer) : 1.0 - (1.0 - end) * (1.0 - (2.0 * layer - 1.0));
    return b + (laid - end);
}

// Blend the background, restore the star and keep the result within the available range.
static double protected_light(double value, double d, double star) {
    return std::min(std::max(value, 1.0), star + reference_hard_light(value - star, d));
}

std::array<double, 3> reference_hard_light_brightness(const std::array<double, 3>& channels,
                                                      double d, double sigma, double star) {
    const double top = std::max(channels[0], std::max(channels[1], channels[2]));
    const double mean = (channels[0] + channels[1] + channels[2]) / 3.0;
    const double protected_top = mean > 0.0 ? top * std::min(star, mean) / mean : 0.0;
    const double laid = protected_light(top, d, protected_top);
    std::array<double, 3> result = channels;
    if (d < 0.0) {
        for (double& c : result) {
            if (c > 0.0) {
                c *= laid / top;
            }
        }
        return result;
    }
    // What a change of the brightness by 1 changes a channel by: 1 up to the lower limit of the
    // guard, the channel over the brightness from the upper one on. The largest channel gets
    // its own hard light after setting aside the star.
    const double t = sigma > 0.0 ? std::clamp((mean - 2.0 * sigma) / (4.0 * sigma), 0.0, 1.0)
                                 : (mean > 0.0 ? 1.0 : 0.0);
    const double q = t * t * (3.0 - 2.0 * t);
    const auto slope = [&](double c) {
        return q > 0.0 ? 1.0 - q + q * std::max(c, 0.0) / mean : 1.0;
    };
    const double by = (laid - top) / slope(top);
    for (double& c : result) {
        c += by * slope(c);
    }
    return result;
}

std::vector<double> reference_detail_change(const std::vector<double>& plane, Size size,
                                            const DetailSettings& settings, bool signed_sources,
                                            std::vector<double>* boosts,
                                            std::vector<double>* stars) {
    const std::vector<std::uint8_t> usable = finite_marks(plane);
    const std::size_t count = plane.size();
    std::vector<double> change(count, 0.0);
    if (boosts != nullptr) {
        boosts->assign(count, 0.0);
    }
    if (stars) {
        stars->assign(count, 0.0);
    }
    std::size_t layers = 0;
    bool model = false;
    for (std::size_t j = 0; j < settings.scales.size(); ++j) {
        const DetailScale& scale = settings.scales[j];
        if (scale.amount != 0.0 || scale.reduction != 0.0) {
            layers = j + 1;
        }
        model = model || (scale.reduction > 0.0 && scale.threshold > 0.0 && scale.amount > -1.0) ||
                (settings.protect_stars && scale.amount > 0.0);
    }
    if (layers == 0) {
        return change;
    }
    const ReferenceNoise noise =
        reference_neighbour_noise(plane, size, std::max<std::size_t>(layers, 5));
    const std::vector<double> factor = reference_noise_level(plane, size);
    const auto image = transform_planes(plane, size, layers, settings.median_wavelet);
    std::vector<std::vector<double>> rest;
    std::vector<double> core(count, 0.0);
    if (model) {
        ReferenceSources sources =
            reference_compact_sources(plane, size, noise.layers, noise.sigma, factor);
        if (signed_sources) {
            std::vector<double> negative(count);
            for (std::size_t i = 0; i < count; ++i) {
                negative[i] = -plane[i];
            }
            const ReferenceSources below =
                reference_compact_sources(negative, size, noise.layers, noise.sigma, factor);
            for (std::size_t i = 0; i < count; ++i) {
                sources.model[i] -= below.model[i];
                sources.core[i] = std::max(sources.core[i], below.core[i]);
            }
        }
        std::vector<double> without(count);
        for (std::size_t i = 0; i < count; ++i) {
            without[i] = plane[i] - sources.model[i];
        }
        rest = transform_planes(without, size, layers, settings.median_wavelet);
        core = sources.core;
        if (stars && settings.protect_stars) {
            *stars = sources.model;
        }
    }
    for (std::size_t j = 0; j < layers; ++j) {
        const DetailScale& scale = settings.scales[j];
        for (std::size_t i = 0; i < count; ++i) {
            if (usable[i] == 0) {
                continue;
            }
            // The boost against the noise of the sky, the reduction against the noise there.
            const double t_signal = scale.threshold * noise.layers[j];
            const double t_noise = t_signal * factor[i];
            const double d = image[j][i] - image[j + 1][i];
            const double d_rest = model ? rest[j][i] - rest[j + 1][i] : 0.0;
            const double removed =
                model ? scale.reduction * std::clamp(d_rest, -t_noise, t_noise) * (1.0 - core[i])
                      : 0.0;
            if (scale.amount >= 0.0) {
                const double boosted = settings.protect_stars ? d_rest : d;
                (boosts != nullptr ? *boosts : change)[i] +=
                    scale.amount * (boosted - std::clamp(boosted, -t_signal, t_signal));
                change[i] -= removed;
            } else {
                change[i] += (1.0 + scale.amount) * (d - removed) - d;
            }
        }
    }
    if (boosts != nullptr) {
        for (double& d : *boosts) {
            d = std::clamp(d, -1.0, 1.0);
        }
    }
    return change;
}

std::vector<std::vector<double>>
reference_multiscale_detail(const std::vector<std::vector<float>>& channels, Size size,
                            const DetailSettings& settings) {
    const std::size_t count = size.count();
    std::vector<std::vector<double>> input(channels.size(), std::vector<double>(count));
    for (std::size_t c = 0; c < channels.size(); ++c) {
        for (std::size_t i = 0; i < count; ++i) {
            input[c][i] = channels[c][i];
        }
    }
    std::vector<std::vector<double>> result = input;
    const auto finish = [&] {
        if (settings.details) {
            for (std::size_t c = 0; c < channels.size(); ++c) {
                for (std::size_t i = 0; i < count; ++i) {
                    if (std::isfinite(input[c][i])) {
                        result[c][i] -= input[c][i];
                    }
                }
            }
        }
        return result;
    };
    if (channels.size() == 1 && settings.colour == DetailColour::colour) {
        return finish();
    }
    // Hard light: the boosts of a plane apart from its other changes. Colour does without it.
    const bool hard = settings.hard_light && settings.colour != DetailColour::colour;
    std::vector<double> boosts;
    std::vector<double> stars;
    if (channels.size() != 3 || settings.colour == DetailColour::each_channel) {
        for (std::size_t c = 0; c < channels.size(); ++c) {
            const std::vector<double> change = reference_detail_change(
                input[c], size, settings, false, hard ? &boosts : nullptr, &stars);
            for (std::size_t i = 0; i < count; ++i) {
                result[c][i] += change[i];
                if (hard && channels.size() != 3 && std::isfinite(input[c][i])) {
                    result[c][i] = protected_light(result[c][i], boosts[i], stars[i]);
                }
            }
        }
        if (hard && channels.size() == 3) {
            // The boosts come from the brightness of the image instead.
            std::vector<double> mean(count);
            std::vector<double> rounded(count);
            for (std::size_t i = 0; i < count; ++i) {
                mean[i] = (input[0][i] + input[1][i] + input[2][i]) / 3.0;
                mean[i] = std::isfinite(mean[i]) ? mean[i] : no_value;
                rounded[i] = static_cast<double>(static_cast<float>(mean[i]));
            }
            static_cast<void>(
                reference_detail_change(rounded, size, settings, false, &boosts, &stars));
            const double sigma = reference_brightness_noise(mean, size);
            for (std::size_t i = 0; i < count; ++i) {
                if (std::isfinite(mean[i])) {
                    const auto rgb = reference_hard_light_brightness(
                        {result[0][i], result[1][i], result[2][i]}, boosts[i], sigma, stars[i]);
                    for (std::size_t c = 0; c < 3; ++c) {
                        result[c][i] = rgb[c];
                    }
                }
            }
        }
        return finish();
    }
    std::vector<std::uint8_t> usable(count, 1);
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            usable[i] = std::isfinite(input[c][i]) ? usable[i] : 0;
        }
    }
    // Ohta's transform: I1 = (R + G + B) / 3, I2 = (R - B) / 2, I3 = (2 G - R - B) / 4.
    std::array<std::vector<double>, 3> opponent;
    for (auto& o : opponent) {
        o.assign(count, no_value);
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (usable[i] != 0) {
            const double r = input[0][i];
            const double g = input[1][i];
            const double b = input[2][i];
            opponent[0][i] = (r + g + b) / 3.0;
            opponent[1][i] = (r - b) / 2.0;
            opponent[2][i] = (2.0 * g - r - b) / 4.0;
        }
    }
    if (settings.colour == DetailColour::brightness) {
        // The process decomposes the brightness rounded to a float, and adds the change to the
        // channels wherever that rounded brightness, before or after the change, is not above 0,
        // whatever the brightness of the channels in double precision is.
        std::vector<double> rounded(count, no_value);
        for (std::size_t i = 0; i < count; ++i) {
            if (usable[i] != 0) {
                rounded[i] = static_cast<double>(static_cast<float>(opponent[0][i]));
            }
        }
        const std::vector<double> change = reference_detail_change(
            rounded, size, settings, false, hard ? &boosts : nullptr, &stars);
        const double sigma = reference_brightness_noise(opponent[0], size);
        for (std::size_t i = 0; i < count; ++i) {
            if (usable[i] == 0) {
                continue;
            }
            const double before = opponent[0][i];
            const double after = before + change[i];
            const bool positive_plane = rounded[i] > 0.0 && rounded[i] + change[i] > 0.0;
            auto rgb = reference_guarded_brightness({input[0][i], input[1][i], input[2][i]}, before,
                                                    after, sigma, positive_plane);
            if (hard) {
                rgb = reference_hard_light_brightness(rgb, boosts[i], sigma, stars[i]);
            }
            for (std::size_t c = 0; c < 3; ++c) {
                result[c][i] = rgb[c];
            }
        }
        return finish();
    }
    const std::vector<double> red_blue = reference_detail_change(opponent[1], size, settings, true);
    const std::vector<double> green = reference_detail_change(opponent[2], size, settings, true);
    for (std::size_t i = 0; i < count; ++i) {
        if (usable[i] == 0) {
            continue;
        }
        const double i1 = opponent[0][i];
        const double i2 = opponent[1][i] + red_blue[i];
        const double i3 = opponent[2][i] + green[i];
        result[0][i] = i1 + i2 - 2.0 / 3.0 * i3;
        result[1][i] = i1 + 4.0 / 3.0 * i3;
        result[2][i] = i1 - i2 - 2.0 / 3.0 * i3;
    }
    return finish();
}

} // namespace starbench::test
