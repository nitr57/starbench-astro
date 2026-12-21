// SPDX-License-Identifier: GPL-3.0-or-later

#include "processes/convolution_kernel.h"

#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail::convolution {

namespace {

// --- The reach of a shape ---

/// The regularised upper incomplete gamma function Q(a, x) for a > 0 and x >= 0: below a + 1
/// one minus the series of the lower function, above it the continued fraction of the upper one
/// (NIST Digital Library of Mathematical Functions, https://dlmf.nist.gov/, sections 8.7 and
/// 8.9), each summed until a term no longer changes the sum.
double upper_gamma_share(double a, double x) {
    if (x <= 0.0) {
        return 1.0;
    }
    const double front = std::exp(-x + a * std::log(x) - std::lgamma(a));
    if (x < a + 1.0) {
        // P(a, x) = x^a e^-x / Gamma(a + 1) * sum x^n / ((a + 1) ... (a + n)).
        double term = 1.0 / a;
        double sum = term;
        for (int n = 1; n < 1000; ++n) {
            term *= x / (a + static_cast<double>(n));
            sum += term;
            if (term < sum * 1e-17) {
                break;
            }
        }
        return 1.0 - front * sum;
    }
    // Gamma(a, x) = e^-x x^a / (x + 1 - a - 1 (1 - a) / (x + 3 - a - 2 (2 - a) / (x + 5 - a -
    // ...))), evaluated from the front by the modified method of Lentz.
    constexpr double tiny = 1e-300;
    double b = x + 1.0 - a;
    double c = 1.0 / tiny;
    double d = 1.0 / b;
    double fraction = d;
    for (int n = 1; n < 1000; ++n) {
        const double an = -static_cast<double>(n) * (static_cast<double>(n) - a);
        b += 2.0;
        d = an * d + b;
        if (std::abs(d) < tiny) {
            d = tiny;
        }
        c = b + an / c;
        if (std::abs(c) < tiny) {
            c = tiny;
        }
        d = 1.0 / d;
        const double step = d * c;
        fraction *= step;
        if (std::abs(step - 1.0) < 1e-16) {
            break;
        }
    }
    return front * fraction;
}

/// cos and sin of an angle in degrees, exact at the multiples of 90.
std::pair<double, double> turn(double degrees) {
    if (degrees == 0.0 || degrees == 180.0) {
        return {degrees == 0.0 ? 1.0 : -1.0, 0.0};
    }
    if (degrees == 90.0) {
        return {0.0, 1.0};
    }
    const double a = degrees * std::numbers::pi / 180.0;
    return {std::cos(a), std::sin(a)};
}

/// The weights times the power of two that takes the largest magnitude to [1, 2): their sums,
/// and the sums of their magnitudes, stay finite (weights far below the largest may lose bits to
/// the subnormal range, below any share of the sums that matters).
std::vector<double> scaled_to_largest(std::vector<double> weights) {
    double largest = 0.0;
    for (const double w : weights) {
        largest = std::max(largest, std::abs(w));
    }
    if (largest > 0.0 && std::isfinite(largest)) {
        const int exponent = std::ilogb(largest);
        for (double& w : weights) {
            w = std::scalbn(w, -exponent);
        }
    }
    return weights;
}

/// Divides the weights by their sum where Keep brightness asks it and the sum does not count as
/// 0.
void keep_brightness(Kernel2d& kernel, bool keep) {
    if (!keep || sum_counts_as_zero(kernel.weights)) {
        return;
    }
    double sum = 0.0;
    for (const double w : kernel.weights) {
        sum += w;
    }
    if (std::isfinite(sum)) {
        for (double& w : kernel.weights) {
            w /= sum;
        }
    } else {
        // Finite weights whose sum passes the largest double: divided by the sum of the weights
        // scaled by a power of two (exactly), which gives the same quotients.
        const std::vector<double> scaled = scaled_to_largest(kernel.weights);
        double scaled_sum = 0.0;
        for (const double w : scaled) {
            scaled_sum += w;
        }
        for (std::size_t i = 0; i < scaled.size(); ++i) {
            kernel.weights[i] = scaled[i] / scaled_sum;
        }
    }
    kernel.divided_by_sum = true;
}

// --- Kernel images ---

/// The median of the outermost ring of pixels of a plane of width x height samples.
double ring_median(std::span<const float> plane, std::size_t width, std::size_t height) {
    std::vector<double> ring;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if (y == 0 || y + 1 == height || x == 0 || x + 1 == width) {
                ring.push_back(static_cast<double>(plane[y * width + x]));
            }
        }
    }
    const std::size_t middle = ring.size() / 2;
    std::nth_element(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(middle), ring.end());
    const double upper = ring[middle];
    if (ring.size() % 2 == 1) {
        return upper;
    }
    const double lower =
        *std::max_element(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(middle));
    return 0.5 * (lower + upper);
}

/// The weights of each channel of a kernel image (its background subtracted where asked), its
/// centre, and the first problem.
struct ReadKernelImage {
    std::vector<std::vector<double>> channels;
    KernelImageFacts facts;
    std::optional<std::string> problem;
};

std::string quoted(std::string_view name) { return "\u201C" + std::string(name) + "\u201D"; }

ReadKernelImage read_kernel_image(const Image& kernel, std::string_view name, std::size_t channels,
                                  bool remove_background, bool centroid, bool keep) {
    ReadKernelImage read;
    const std::size_t width = kernel.width();
    const std::size_t height = kernel.height();
    const std::string label = "The kernel image " + quoted(name);
    if (kernel.channels() != 1 && kernel.channels() != channels) {
        read.problem = label + " has " + std::to_string(kernel.channels()) +
                       " channels; a kernel needs one channel, which serves every channel, or as "
                       "many as the image (" +
                       std::to_string(channels) + ").";
        return read;
    }
    if (width == 0 || height == 0 || width > largest_kernel_image_side ||
        height > largest_kernel_image_side) {
        read.problem =
            label + " is " + std::to_string(width) + " x " + std::to_string(height) +
            " pixels; a kernel may be at most " + std::to_string(largest_kernel_image_side) +
            " x " + std::to_string(largest_kernel_image_side) + ". Crop it closer around the star.";
        return read;
    }
    for (std::size_t c = 0; c < kernel.channels(); ++c) {
        const auto plane = kernel.plane(c);
        if (!std::all_of(plane.begin(), plane.end(), [](float v) { return std::isfinite(v); })) {
            read.problem = label +
                           " has pixels without a value or with an infinite value; a kernel needs "
                           "a value in every pixel.";
            return read;
        }
        const double background = remove_background ? ring_median(plane, width, height) : 0.0;
        if (remove_background) {
            read.facts.background.push_back(background);
        }
        std::vector<double> weights(plane.size());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            weights[i] = static_cast<double>(plane[i]) - background;
        }
        read.channels.push_back(std::move(weights));
    }
    read.facts.width = width;
    read.facts.height = height;
    read.facts.centre_x = width / 2;
    read.facts.centre_y = height / 2;
    if (centroid) {
        std::vector<double> total(width * height, 0.0);
        for (const auto& weights : read.channels) {
            for (std::size_t i = 0; i < total.size(); ++i) {
                total[i] += weights[i];
            }
        }
        const double peak = *std::max_element(total.begin(), total.end());
        if (!(peak > 0.0)) {
            read.problem = label + " has no sample above 0" +
                           (remove_background ? " once its background is removed" : "") +
                           ", so it has no centroid. Choose Image centre as Centre, or another "
                           "image.";
            return read;
        }
        double sum = 0.0;
        double sum_x = 0.0;
        double sum_y = 0.0;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double v = total[y * width + x];
                if (v >= 0.5 * peak) {
                    sum += v;
                    sum_x += v * static_cast<double>(x);
                    sum_y += v * static_cast<double>(y);
                }
            }
        }
        read.facts.centre_x = static_cast<std::size_t>(std::lround(sum_x / sum));
        read.facts.centre_y = static_cast<std::size_t>(std::lround(sum_y / sum));
    }
    const std::size_t farthest = std::max({read.facts.centre_x, width - 1 - read.facts.centre_x,
                                           read.facts.centre_y, height - 1 - read.facts.centre_y});
    if (farthest > largest_kernel_reach) {
        read.problem = label + " reaches " + std::to_string(farthest) +
                       " pixels from its centre at (" + std::to_string(read.facts.centre_x) + ", " +
                       std::to_string(read.facts.centre_y) + "); a kernel may reach at most " +
                       std::to_string(largest_kernel_reach) + ". Crop it closer around its centre.";
        return read;
    }
    if (keep) {
        for (const auto& weights : read.channels) {
            double sum = 0.0;
            for (const double w : weights) {
                sum += w;
            }
            if (sum_counts_as_zero(weights) || !(sum > 0.0)) {
                read.problem = label + " has a sum of weights that is not above 0" +
                               (read.channels.size() > 1 ? " in a channel" : "") +
                               (remove_background ? " once its background is removed" : "") +
                               ", so Keep brightness cannot scale it to a sum of 1. Turn off "
                               "Keep brightness or Remove background, or choose another image.";
                return read;
            }
        }
    }
    return read;
}

} // namespace

std::variant<Matrix, MatrixMistake> parse_matrix(std::string_view text) {
    std::vector<std::vector<double>> rows;
    std::vector<std::size_t> row_starts;
    std::vector<std::size_t> row_ends;
    std::vector<double> row;
    std::size_t row_start = 0;
    // A comma that separated a number from the next, which must follow in the same row.
    std::optional<std::size_t> open_comma;
    const auto is_space = [](char c) { return c == ' ' || c == '\t'; };
    const auto ends_row = [](char c) { return c == '\n' || c == '\r' || c == ';'; };
    const auto mistake = [](std::string message, std::size_t offset) {
        return MatrixMistake{.message = std::move(message), .offset = offset};
    };
    std::size_t i = 0;
    const auto finish_row = [&](std::size_t end) -> std::optional<MatrixMistake> {
        if (open_comma) {
            return mistake("a comma must be followed by another number in the same row",
                           *open_comma);
        }
        if (!row.empty()) {
            rows.push_back(std::move(row));
            row_starts.push_back(row_start);
            row_ends.push_back(end);
        }
        row.clear();
        return std::nullopt;
    };
    while (i <= text.size()) {
        if (i == text.size() || ends_row(text[i])) {
            if (auto failed = finish_row(i)) {
                return *failed;
            }
            ++i;
            row_start = i;
            continue;
        }
        const char c = text[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == ',') {
            const bool after_digit = i > 0 && is_digit(text[i - 1]);
            const bool before_digit = i + 1 < text.size() && is_digit(text[i + 1]);
            if (after_digit && before_digit) {
                return mistake("a comma stands between two digits; write decimal numbers with a "
                               "point, such as 0.5, and separate the numbers by spaces",
                               i);
            }
            if (row.empty() || open_comma) {
                return mistake("a comma must stand between two numbers", i);
            }
            if (i + 1 < text.size() && !is_space(text[i + 1]) && !ends_row(text[i + 1])) {
                return mistake("a comma must be followed by a space", i);
            }
            open_comma = i;
            ++i;
            continue;
        }
        const std::size_t start = i;
        while (i < text.size() && !is_space(text[i]) && !ends_row(text[i]) && text[i] != ',') {
            ++i;
        }
        const std::string_view token = text.substr(start, i - start);
        const std::optional<double> value = parse_real(token);
        if (!value) {
            return mistake("\u201C" + std::string(token) +
                               "\u201D is not a number; write numbers such as 2, -0.5 or 1e-3",
                           start);
        }
        row.push_back(*value);
        open_comma.reset();
    }
    if (rows.empty()) {
        return mistake("the matrix is empty; write at least one number", text.size());
    }
    const std::size_t columns = rows.front().size();
    for (std::size_t r = 1; r < rows.size(); ++r) {
        if (rows[r].size() != columns) {
            return mistake("row " + std::to_string(r + 1) + " has " +
                               std::to_string(rows[r].size()) + " numbers, but the first row has " +
                               std::to_string(columns) + "; every row must be as long as the first",
                           row_starts[r]);
        }
    }
    if (rows.size() > largest_matrix_side) {
        return mistake("the matrix has " + std::to_string(rows.size()) +
                           " rows; it may have at most " + std::to_string(largest_matrix_side),
                       row_starts[largest_matrix_side]);
    }
    if (columns > largest_matrix_side) {
        return mistake("the matrix has " + std::to_string(columns) +
                           " columns; it may have at most " + std::to_string(largest_matrix_side),
                       row_starts.front());
    }
    if (rows.size() % 2 == 0) {
        return mistake("the matrix has " + std::to_string(rows.size()) +
                           " rows; it needs an odd number, so that it has a middle row",
                       text.size());
    }
    if (columns % 2 == 0) {
        return mistake("the matrix has " + std::to_string(columns) +
                           " columns; it needs an odd number, so that it has a middle column",
                       row_ends.front());
    }
    Matrix matrix;
    matrix.rows = rows.size();
    matrix.columns = columns;
    for (const auto& r : rows) {
        matrix.weights.insert(matrix.weights.end(), r.begin(), r.end());
    }
    if (std::all_of(matrix.weights.begin(), matrix.weights.end(),
                    [](double w) { return w == 0.0; })) {
        return mistake("every weight is 0, which would make the image 0", 0);
    }
    return matrix;
}

std::string position_text(std::string_view text, std::size_t offset) {
    if (offset >= text.size()) {
        return "at the end";
    }
    std::size_t characters = 1;
    for (std::size_t i = 0; i < offset; ++i) {
        // Bytes that do not continue a UTF-8 sequence start a character.
        if ((static_cast<unsigned char>(text[i]) & 0xC0U) != 0x80U) {
            ++characters;
        }
    }
    return "at character " + std::to_string(characters);
}

bool sum_counts_as_zero(const std::vector<double>& weights) {
    double sum = 0.0;
    double magnitudes = 0.0;
    for (const double w : weights) {
        sum += w;
        magnitudes += std::abs(w);
    }
    if (!std::isfinite(magnitudes)) {
        // Finite weights whose magnitudes add up beyond the largest double: compared scaled by a
        // power of two.
        return sum_counts_as_zero(scaled_to_largest(weights));
    }
    return std::abs(sum) <= zero_sum_share * magnitudes;
}

double shape_reach_radii(double shape) {
    if (shape == 2.0) {
        return 4.0;
    }
    // Q(2 / k, T) falls from 1 at T = 0; the T where it reaches exp(-8), by halving.
    const double a = 2.0 / shape;
    const double target = std::exp(-8.0);
    double low = 0.0;
    double high = 1.0;
    while (upper_gamma_share(a, high) > target) {
        high *= 2.0;
    }
    for (int step = 0; step < 200 && high - low > 1e-13 * high; ++step) {
        const double middle = 0.5 * (low + high);
        if (upper_gamma_share(a, middle) > target) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return std::pow(shape * high, 1.0 / shape);
}

ShapeReach shape_reach(double radius, double shape, double aspect_ratio, double rotation_degrees) {
    const double reach = shape_reach_radii(shape);
    const double s = radius;
    const double t = std::max(radius * aspect_ratio, narrowest_axis);
    const double along = reach * s;
    const double across = reach * t;
    if (along == across) {
        const auto r = static_cast<std::size_t>(std::ceil(along));
        return ShapeReach{.x = r, .y = r};
    }
    const auto [c, sn] = turn(rotation_degrees);
    const double x = std::sqrt(along * along * c * c + across * across * sn * sn);
    const double y = std::sqrt(along * along * sn * sn + across * across * c * c);
    return ShapeReach{.x = static_cast<std::size_t>(std::ceil(x)),
                      .y = static_cast<std::size_t>(std::ceil(y))};
}

namespace {

/// The weights of a shape at the taps stride apart, outwards from the centre: column i and row
/// j of the result are the tap (i - reach.x / stride) stride and (j - reach.y / stride) stride
/// from the centre, the quotients rounded down.
Kernel2d shape_taps(double radius, double shape, double aspect_ratio, double rotation_degrees,
                    std::size_t stride) {
    const ShapeReach reach = shape_reach(radius, shape, aspect_ratio, rotation_degrees);
    const double s = radius;
    const double t = std::max(radius * aspect_ratio, narrowest_axis);
    const auto [c, sn] = turn(rotation_degrees);
    Kernel2d kernel;
    const std::size_t half_x = reach.x / stride;
    const std::size_t half_y = reach.y / stride;
    kernel.width = 2 * half_x + 1;
    kernel.height = 2 * half_y + 1;
    kernel.centre_x = half_x;
    kernel.centre_y = half_y;
    kernel.weights.resize(kernel.width * kernel.height);
    const auto step = static_cast<double>(stride);
    for (std::size_t j = 0; j < kernel.height; ++j) {
        const double y = (static_cast<double>(j) - static_cast<double>(half_y)) * step;
        for (std::size_t i = 0; i < kernel.width; ++i) {
            const double x = (static_cast<double>(i) - static_cast<double>(half_x)) * step;
            const double u = (x * c - y * sn) / s;
            const double v = (x * sn + y * c) / t;
            const double d2 = u * u + v * v;
            kernel.weights[j * kernel.width + i] =
                shape == 2.0 ? std::exp(-0.5 * d2) : std::exp(-std::pow(d2, 0.5 * shape) / shape);
        }
    }
    return kernel;
}

} // namespace

Kernel2d shape_kernel(double radius, double shape, double aspect_ratio, double rotation_degrees,
                      bool keep) {
    Kernel2d kernel = shape_taps(radius, shape, aspect_ratio, rotation_degrees, 1);
    keep_brightness(kernel, keep);
    return kernel;
}

Kernel2d shape_kernel_taps(double radius, double shape, double aspect_ratio,
                           double rotation_degrees, std::size_t stride) {
    return shape_taps(radius, shape, aspect_ratio, rotation_degrees,
                      std::max<std::size_t>(stride, 1));
}

Kernel2d matrix_kernel(const Matrix& matrix, bool keep) {
    Kernel2d kernel;
    kernel.width = matrix.columns;
    kernel.height = matrix.rows;
    kernel.centre_x = matrix.columns / 2;
    kernel.centre_y = matrix.rows / 2;
    kernel.weights = matrix.weights;
    keep_brightness(kernel, keep);
    return kernel;
}

std::optional<std::string> kernel_image_problem(const Image& kernel, std::string_view name,
                                                std::size_t channels, bool remove_background,
                                                bool centroid, bool keep) {
    return read_kernel_image(kernel, name, channels, remove_background, centroid, keep).problem;
}

std::vector<Kernel2d> image_kernels(const Image& kernel, std::string_view name,
                                    std::size_t channels, bool remove_background, bool centroid,
                                    bool keep, KernelImageFacts* facts) {
    ReadKernelImage read =
        read_kernel_image(kernel, name, channels, remove_background, centroid, keep);
    if (read.problem) {
        throw ProcessError(*read.problem);
    }
    std::vector<Kernel2d> kernels;
    for (auto& weights : read.channels) {
        Kernel2d k;
        k.width = read.facts.width;
        k.height = read.facts.height;
        k.centre_x = read.facts.centre_x;
        k.centre_y = read.facts.centre_y;
        k.weights = std::move(weights);
        keep_brightness(k, keep);
        kernels.push_back(std::move(k));
    }
    if (facts != nullptr) {
        *facts = read.facts;
    }
    return kernels;
}

bool separable_gaussian(const ParameterSet& parameters) {
    return parameters.choice("kernel") == "shape" && parameters.real("shape") == 2.0 &&
           parameters.real("aspect_ratio") == 1.0;
}

std::vector<Kernel2d> kernels_for(const ParameterSet& parameters, const Image* kernel_image,
                                  std::size_t channels, KernelImageFacts* facts) {
    const std::string& kind = parameters.choice("kernel");
    const bool keep = parameters.boolean("keep_brightness");
    if (kind == "shape") {
        return {shape_kernel(parameters.real("radius"), parameters.real("shape"),
                             parameters.real("aspect_ratio"), parameters.real("rotation"), keep)};
    }
    if (kind == "matrix") {
        const auto parsed = parse_matrix(parameters.text("matrix"));
        if (const auto* failed = std::get_if<MatrixMistake>(&parsed)) {
            throw ProcessError("The matrix has a mistake " +
                               position_text(parameters.text("matrix"), failed->offset) + ": " +
                               failed->message + ".");
        }
        return {matrix_kernel(std::get<Matrix>(parsed), keep)};
    }
    const std::string& name = parameters.text("kernel_image");
    if (kernel_image == nullptr) {
        throw ProcessError("Convolution: there is no kernel image " + quoted(name) + " to read.");
    }
    return image_kernels(*kernel_image, name, channels, parameters.boolean("remove_background"),
                         parameters.choice("kernel_centre") == "centroid", keep, facts);
}

} // namespace starbench::detail::convolution
