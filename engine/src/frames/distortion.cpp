// SPDX-License-Identifier: GPL-3.0-or-later

// The distortion model of a frame (frames/distortion.h).
//
// The model is a thin-plate spline for each axis (J. Duchon, "Splines minimizing
// rotation-invariant semi-norms in Sobolev spaces", Constructive Theory of Functions of Several
// Variables, Lecture Notes in Mathematics 571, 1977; F. L. Bookstein, "Principal warps:
// thin-plate splines and the decomposition of deformations", IEEE Transactions on Pattern
// Analysis and Machine Intelligence 11, 1989, 567-585) with smoothing: the weights w and the
// affine part a solve
//
//     (K + lambda V) w + P a = d,   P^T w = 0,
//
// with K_ij = phi(|n_i - n_j|), phi(r) = r^2 ln r, V the variances of the offsets relative to
// their mean, and P the rows (1, u_i, v_i): the spline that minimises the weighted squares of
// the misfit plus lambda times its bending energy (G. Wahba, "Spline Models for Observational
// Data", SIAM 1990, chapter 2). lambda is chosen from a ladder of decades by five-fold
// cross-validation, the error of each held-out pair weighted by the inverse of its variance
// (Wahba, chapter 4), and the model is used only if that error is clearly below the error of no
// correction at all: the matrix fitted to all pairs already took what an affine or projective
// map can explain, so a spline that fits only the noise predicts held-out pairs worse than no
// correction. The nodes are the pairs, at most most_nodes of them spread over the field (the
// most precise of each cell first, in turns). A model whose correction anywhere within the
// nodes reaches further than the largest offset of the pairs plus half a pixel is refused as
// unsafe. The pairs that are not nodes test the model once more, a paired test of their gains
// (fit_distortion).

#include "frames/distortion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// The most nodes of a model, and the cells per axis they are spread over.
constexpr std::size_t most_nodes = 300;
constexpr std::size_t node_cells = 16;
/// The folds of the cross-validation.
constexpr std::size_t folds = 5;
/// The smoothings tried, from the stiffest.
constexpr std::array<double, 7> smoothings{10.0, 1.0, 0.1, 0.01, 1e-3, 1e-4, 1e-5};
/// The model is used only if its cross-validated error is below this share of the error of no
/// correction.
constexpr double required_share = 0.8;
/// The pairs that are not nodes, when there are at least least_held_out of them, must gain from
/// the model by held_out_significance standard errors.
constexpr std::size_t least_held_out = 30;
constexpr double held_out_significance = 3.0;
/// How far beyond the largest offset of the pairs the correction may reach, in pixels.
constexpr double reach_margin = 0.5;
/// The points per axis at which the largest correction is found.
constexpr std::size_t probe_points = 17;

/// phi(r) = r^2 ln r from r^2.
double kernel(double r2) { return r2 > 0.0 ? 0.5 * r2 * std::log(r2) : 0.0; }

struct Node {
    double u = 0.0;
    double v = 0.0;
    double dx = 0.0;
    double dy = 0.0;
    /// The variance relative to the mean of all nodes.
    double variance = 1.0;
};

struct Spline {
    std::vector<std::array<double, 2>> weights;
    std::array<double, 3> affine_x{};
    std::array<double, 3> affine_y{};
};

/// Solves a x = b in place for a matrix of n x n (row by row) and two right-hand sides (b as n
/// rows of two), by Gaussian elimination with partial pivoting (G. H. Golub and C. F. Van Loan,
/// "Matrix Computations", 4th edition, 2013, section 3.4). False if a pivot vanishes.
bool solve(std::vector<double>& a, std::size_t n, std::vector<std::array<double, 2>>& b) {
    double largest = 0.0;
    for (const double value : a) {
        largest = std::max(largest, std::abs(value));
    }
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t pivot = k;
        for (std::size_t r = k + 1; r < n; ++r) {
            if (std::abs(a[r * n + k]) > std::abs(a[pivot * n + k])) {
                pivot = r;
            }
        }
        if (!(std::abs(a[pivot * n + k]) > 1e-14 * largest)) {
            return false;
        }
        if (pivot != k) {
            for (std::size_t c = 0; c < n; ++c) {
                std::swap(a[k * n + c], a[pivot * n + c]);
            }
            std::swap(b[k], b[pivot]);
        }
        const double diagonal = a[k * n + k];
        for (std::size_t r = k + 1; r < n; ++r) {
            const double factor = a[r * n + k] / diagonal;
            if (factor == 0.0) {
                continue;
            }
            for (std::size_t c = k; c < n; ++c) {
                a[r * n + c] -= factor * a[k * n + c];
            }
            b[r][0] -= factor * b[k][0];
            b[r][1] -= factor * b[k][1];
        }
    }
    for (std::size_t k = n; k-- > 0;) {
        for (std::size_t e = 0; e < 2; ++e) {
            double sum = b[k][e];
            for (std::size_t c = k + 1; c < n; ++c) {
                sum -= a[k * n + c] * b[c][e];
            }
            b[k][e] = sum / a[k * n + k];
        }
    }
    return true;
}

/// The spline through the nodes at the indices, with the smoothing.
std::optional<Spline> fit(const std::vector<Node>& nodes, const std::vector<std::size_t>& used,
                          double smoothing) {
    const std::size_t n = used.size();
    const std::size_t size = n + 3;
    std::vector<double> a(size * size, 0.0);
    std::vector<std::array<double, 2>> b(size, {0.0, 0.0});
    for (std::size_t i = 0; i < n; ++i) {
        const Node& p = nodes[used[i]];
        for (std::size_t j = 0; j < n; ++j) {
            const Node& q = nodes[used[j]];
            const double du = p.u - q.u;
            const double dv = p.v - q.v;
            a[i * size + j] = kernel(du * du + dv * dv);
        }
        a[i * size + i] += smoothing * p.variance;
        const std::array<double, 3> row{1.0, p.u, p.v};
        for (std::size_t k = 0; k < 3; ++k) {
            a[i * size + n + k] = row[k];
            a[(n + k) * size + i] = row[k];
        }
        b[i] = {p.dx, p.dy};
    }
    if (!solve(a, size, b)) {
        return std::nullopt;
    }
    Spline spline;
    spline.affine_x = {b[n][0], b[n + 1][0], b[n + 2][0]};
    spline.affine_y = {b[n][1], b[n + 1][1], b[n + 2][1]};
    // The first n of the solution are the weights of the nodes.
    b.resize(n);
    spline.weights = std::move(b);
    return spline;
}

std::array<double, 2> evaluate(const Spline& spline, const std::vector<Node>& nodes,
                               const std::vector<std::size_t>& used, double u, double v) {
    double x = spline.affine_x[0] + spline.affine_x[1] * u + spline.affine_x[2] * v;
    double y = spline.affine_y[0] + spline.affine_y[1] * u + spline.affine_y[2] * v;
    for (std::size_t i = 0; i < used.size(); ++i) {
        const Node& node = nodes[used[i]];
        const double du = u - node.u;
        const double dv = v - node.v;
        const double phi = kernel(du * du + dv * dv);
        x += spline.weights[i][0] * phi;
        y += spline.weights[i][1] * phi;
    }
    return {x, y};
}

/// The indices of the samples that become nodes: all of them if they are few, else at most
/// most_nodes, taken in turns from the cells of a grid over their extent, the smallest variance
/// of each cell first.
std::vector<std::size_t> choose_nodes(const std::vector<detail::DistortionSample>& samples) {
    std::vector<std::size_t> chosen(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        chosen[i] = i;
    }
    if (samples.size() <= most_nodes) {
        return chosen;
    }
    double left = std::numeric_limits<double>::infinity();
    double top = left;
    double right = -left;
    double bottom = -left;
    for (const auto& sample : samples) {
        left = std::min(left, sample.x);
        right = std::max(right, sample.x);
        top = std::min(top, sample.y);
        bottom = std::max(bottom, sample.y);
    }
    const auto cell_of = [&](double value, double low, double high) {
        const double share = high > low ? (value - low) / (high - low) : 0.0;
        return std::min(node_cells - 1, static_cast<std::size_t>(share * node_cells));
    };
    std::vector<std::vector<std::size_t>> cells(node_cells * node_cells);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        cells[cell_of(samples[i].y, top, bottom) * node_cells + cell_of(samples[i].x, left, right)]
            .push_back(i);
    }
    for (auto& cell : cells) {
        std::stable_sort(cell.begin(), cell.end(), [&](std::size_t a, std::size_t b) {
            return samples[a].variance < samples[b].variance;
        });
    }
    chosen.clear();
    for (std::size_t turn = 0; chosen.size() < most_nodes; ++turn) {
        bool any = false;
        for (const auto& cell : cells) {
            if (turn < cell.size() && chosen.size() < most_nodes) {
                chosen.push_back(cell[turn]);
                any = true;
            }
        }
        if (!any) {
            break;
        }
    }
    return chosen;
}

} // namespace

std::array<double, 2> DistortionModel::displacement(double x, double y) const noexcept {
    const double cx = std::clamp(x, bounds[0], bounds[2]);
    const double cy = std::clamp(y, bounds[1], bounds[3]);
    const double u = (cx - centre[0]) / scale;
    const double v = (cy - centre[1]) / scale;
    double dx = affine_x[0] + affine_x[1] * u + affine_x[2] * v;
    double dy = affine_y[0] + affine_y[1] * u + affine_y[2] * v;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const double du = u - nodes[i][0];
        const double dv = v - nodes[i][1];
        const double phi = kernel(du * du + dv * dv);
        dx += weights[i][0] * phi;
        dy += weights[i][1] * phi;
    }
    return {dx, dy};
}

namespace detail {

std::shared_ptr<const DistortionModel>
fit_distortion(const std::vector<DistortionSample>& samples) {
    if (samples.size() < least_distortion_pairs) {
        return nullptr;
    }
    const std::vector<std::size_t> chosen = choose_nodes(samples);
    const std::size_t n = chosen.size();
    // Normalised coordinates: centred on the nodes, scaled to a root mean square distance of 1.
    double cx = 0.0;
    double cy = 0.0;
    double mean_variance = 0.0;
    for (const std::size_t i : chosen) {
        cx += samples[i].x;
        cy += samples[i].y;
        mean_variance += samples[i].variance;
    }
    cx /= static_cast<double>(n);
    cy /= static_cast<double>(n);
    mean_variance /= static_cast<double>(n);
    double spread = 0.0;
    for (const std::size_t i : chosen) {
        spread +=
            (samples[i].x - cx) * (samples[i].x - cx) + (samples[i].y - cy) * (samples[i].y - cy);
    }
    const double scale = std::sqrt(spread / static_cast<double>(n));
    if (!(scale > 0.0) || !(mean_variance > 0.0)) {
        return nullptr;
    }
    std::vector<Node> nodes(n);
    double left = std::numeric_limits<double>::infinity();
    double top = left;
    double right = -left;
    double bottom = -left;
    for (std::size_t k = 0; k < n; ++k) {
        const DistortionSample& sample = samples[chosen[k]];
        nodes[k] = {(sample.x - cx) / scale, (sample.y - cy) / scale, sample.dx, sample.dy,
                    sample.variance / mean_variance};
        left = std::min(left, sample.x);
        right = std::max(right, sample.x);
        top = std::min(top, sample.y);
        bottom = std::max(bottom, sample.y);
    }

    // The error of no correction, and the cross-validated error of each smoothing.
    double uncorrected = 0.0;
    for (const Node& node : nodes) {
        uncorrected += (node.dx * node.dx + node.dy * node.dy) / node.variance;
    }
    double best_error = std::numeric_limits<double>::infinity();
    std::optional<double> best_smoothing;
    for (const double smoothing : smoothings) {
        double error = 0.0;
        bool fitted = true;
        for (std::size_t fold = 0; fold < folds && fitted; ++fold) {
            std::vector<std::size_t> training;
            for (std::size_t k = 0; k < n; ++k) {
                if (k % folds != fold) {
                    training.push_back(k);
                }
            }
            const std::optional<Spline> spline = fit(nodes, training, smoothing);
            if (!spline) {
                fitted = false;
                break;
            }
            for (std::size_t k = fold; k < n; k += folds) {
                const auto predicted = evaluate(*spline, nodes, training, nodes[k].u, nodes[k].v);
                const double ex = nodes[k].dx - predicted[0];
                const double ey = nodes[k].dy - predicted[1];
                error += (ex * ex + ey * ey) / nodes[k].variance;
            }
        }
        // A smoother model wins a tie.
        if (fitted && error < best_error) {
            best_error = error;
            best_smoothing = smoothing;
        }
    }
    if (!best_smoothing || !(best_error < required_share * uncorrected)) {
        return nullptr;
    }
    std::vector<std::size_t> all(n);
    for (std::size_t k = 0; k < n; ++k) {
        all[k] = k;
    }
    const std::optional<Spline> spline = fit(nodes, all, *best_smoothing);
    if (!spline) {
        return nullptr;
    }
    auto model = std::make_shared<DistortionModel>();
    model->centre = {cx, cy};
    model->scale = scale;
    model->bounds = {left, top, right, bottom};
    model->nodes.reserve(n);
    for (const Node& node : nodes) {
        model->nodes.push_back({node.u, node.v});
    }
    model->weights = spline->weights;
    model->affine_x = spline->affine_x;
    model->affine_y = spline->affine_y;
    model->smoothing = *best_smoothing;

    // The largest correction within the bounds, against the largest offset of the pairs.
    double largest_offset = 0.0;
    for (const DistortionSample& sample : samples) {
        largest_offset = std::max(largest_offset, std::hypot(sample.dx, sample.dy));
    }
    double largest = 0.0;
    for (std::size_t j = 0; j < probe_points; ++j) {
        for (std::size_t i = 0; i < probe_points; ++i) {
            const double fx = static_cast<double>(i) / static_cast<double>(probe_points - 1);
            const double fy = static_cast<double>(j) / static_cast<double>(probe_points - 1);
            const auto d =
                model->displacement(left + fx * (right - left), top + fy * (bottom - top));
            largest = std::max(largest, std::hypot(d[0], d[1]));
        }
    }
    for (const Node& node : nodes) {
        const auto d = model->displacement(node.u * scale + cx, node.v * scale + cy);
        largest = std::max(largest, std::hypot(d[0], d[1]));
    }
    if (!std::isfinite(largest) || largest > largest_offset + reach_margin) {
        return nullptr;
    }
    model->largest = largest;

    // The pairs that are not nodes took no part in the fit: the model must predict them clearly
    // better than the matrix alone too. Each such pair's weighted square offset with the matrix
    // alone less the one with the model is its gain; their mean must lie held_out_significance
    // standard errors above 0 (a paired test, which the noise of faint pairs does not tip).
    if (samples.size() >= n + least_held_out) {
        std::vector<bool> node(samples.size(), false);
        for (const std::size_t i : chosen) {
            node[i] = true;
        }
        std::vector<double> gains;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (node[i]) {
                continue;
            }
            const DistortionSample& sample = samples[i];
            const auto d = model->displacement(sample.x, sample.y);
            const double ex = sample.dx - d[0];
            const double ey = sample.dy - d[1];
            const double variance = sample.variance / mean_variance;
            gains.push_back((sample.dx * sample.dx + sample.dy * sample.dy - ex * ex - ey * ey) /
                            variance);
        }
        const auto count = static_cast<double>(gains.size());
        double mean = 0.0;
        for (const double gain : gains) {
            mean += gain;
        }
        mean /= count;
        double scatter = 0.0;
        for (const double gain : gains) {
            scatter += (gain - mean) * (gain - mean);
        }
        const double standard_error = std::sqrt(scatter / (count - 1.0) / count);
        if (!(mean > held_out_significance * standard_error)) {
            return nullptr;
        }
    }
    return model;
}

} // namespace detail

} // namespace starbench
