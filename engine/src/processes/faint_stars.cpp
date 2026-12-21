// SPDX-License-Identifier: GPL-3.0-or-later

// faint_stars: a gain for a whole star, chosen by its height above its surroundings.
//
// On the compact model S of the brightness, return x + (g - 1) S, or just (g - 1) S.
// Limit is an image difference a user can read off the star and the sky. Detection uses
// the noise of a difference of means instead. This lets several pixels of a faint star
// speak for it without counting correlated noise as independent evidence.
//
// The choices come from made-up fields (tests/faint_stars_test.cpp). A threshold of 5 with a
// transition of one noise width gave fewer than one false peak per megapixel over six
// megapixels each of white noise and noise blurred by 0.7 pixels. At 4 there were 15 to 22.
// The least directional contrast divided by the mean reached 0.54 on a winding ridge, against
// 0.76 at the fifth percentile for 4-sigma stars on white noise. The transition from 0.55
// to 0.75 separates the two. The mean profile at 3 pixels falls from 0.54 to 0.40 of the
// peak between Gaussian widths of 2.75 and 2.25 pixels; broader peaks fade out of the lift.
//
// The window of the gain follows the star: flat out to 2 s and 0 at 5 s, s the Gaussian width
// that gives the model's share at radius 3, at least 1 pixel. For stars of widths 1 to 2.25
// pixels well above the noise, the light within 3 widths of the centre then gains within 3.4 per
// cent of the peak at Amount 2 and 4 over three noise fields (a fixed window flat to 2 pixels and
// 0 at 5 lost up to a quarter of it at width 2.25), and the half width changes by at most 2.6 per
// cent at Amount 2 and 3.9 at Amount 4 (the fields of the test of broad stars). In every window a
// sample more than 2 pixels out takes part only if it lies nearer the centre than every brighter
// local maximum of the model; a sample as near such a peak as the centre is the peak's. The peaks
// are sought out to twice the window's radius, the farthest a peak can lie and still be as near a
// sample of the window as the centre. A brighter maximum within a squared distance of 8 (about
// 2.8 pixels) counts as the centre's own, as the model's peak of a star in noise can lie off its
// centre. So a brighter star or a defective pixel that close is lifted with the centre as one
// source, with the gain of the greater height and the confidence of the centre's checks: in a
// test field a star of 0.04 and width 0.6 two pixels across and down from one of 0.02 gained
// 0.037 there against 0.011 alone, and a defective pixel of 20 noise widths gained 15 noise widths
// where alone it gained nothing. Beyond the disc of 5 pixels a sample takes part only while the
// model stays within twice the star's own Gaussian there. So a brighter neighbour's side is left
// alone. A source at Limit and above gains nothing itself but keeps its window in the weights: a
// bright star keeps a fainter neighbour's gain off its own surroundings as a brighter source below
// Limit does, and the light added to the neighbour does not jump when Limit crosses the bright
// star's height. A fainter centre whose window reaches it still adds a little there, as where a
// star is found at two centres on either side of Limit (0.00009 seen at the brighter one).
// A star the user protects gains nothing and gives no weight. A plain disc about its centre,
// flat to 2 pixels and 0 at 5 whatever the star's width and whichever source a sample belongs
// to, takes what its neighbours' windows add off its samples, whatever the order of the centres:
// nothing is added within 2 pixels of it, a sample 3 pixels out keeps 0.26 of what the others
// add there, and from 5 pixels out nothing changes. A brighter star close by loses that part of
// its lift too, a neighbour's centre 5 pixels or more away none of it.
//
// A star spreads its light: with its two brightest neighbours set aside, the other six about
// its brightest sample still hold 1.2 to 1.3 of that sample's height for a width of 0.7 pixels
// and 0.75 to 0.85 for 0.6, but nothing for a hot pixel, a pair of them or a line of three.
// Confidence rises from 0 to 1 as this share rises from 0.5 to 0.9. Both are measured above a
// base that mixes the mean of the sky ring with that of the 16 samples two steps out. The mix is
// the one that leaves the six the least noise under the fitted noise when the neighbours to the
// left and right are the two set aside: about 0.3 of the nearer ring for white noise, 0.94 for
// noise blurred by 0.7 pixels and all of it from 1 pixel. For other pairs set aside it leaves at
// most 0.2 per cent more variance than their own best mix. Noise that neighbours share could
// otherwise put light on all six at once. For four ways of setting two neighbours aside the six
// then vary about 1 to 1.6 times as much as white noise leaves them above the sky ring (7 times a
// sample's variance), against 1.4 to 3.4 times above the sky ring alone on noise blurred by 0.5
// to 1 pixel. Over the 20 grid fields of seeds 1 to 20 in the test, with 64 each of pairs,
// diagonal pairs and lines of three of 15 noise widths (3840 defects for each blur), against the
// sky ring alone 35 took more than half a noise width of added light on noise blurred by 0.7
// pixels and 117 on noise blurred by 1 pixel, up to 13 and 18 noise widths. With the mixed base
// none did on white noise, and 2, 3 and 1 on noise blurred by 0.5, 0.7 and 1 pixel, up to 4.1
// noise widths, all at one place of one field (seed 4) where the noise itself forms a lump. Of
// such defects of 10 noise widths 8 did on white noise (13 against the sky ring alone), 22, 19
// and 12 on blurred noise (58, 148 and 166), up to 11 noise widths.
// Stars of 15 noise widths over seeds 1 to 12 gained as against the sky ring alone from a width
// of 0.8 pixels, within 1.2 per cent at 0.7 and 0.2 to 9 per cent less at 0.6.
// Stars whose light sits in one or two pixels without wings cannot be told from such defects: of
// equal light far above the noise, a star of width 0.4 is not lifted when it is centred on a
// pixel or between two and fully between four; at 0.5 it gains 1.36, 1.74 and 2.07 times its
// light, from 0.6 on about 2.05 at each place.
//
// A measured noise of 0 means that no noise could be measured: no differences outside areas
// without noise (multiscale/neighbour_noise.h), or more than half of them exactly 0, as in
// noise far below the steps of integer data. Nothing can then be shown to stand clear of the
// noise, and nothing is lifted. A noiseless star field on a flat sky still measures the
// spread of its stars' flanks and lifts them.
//
// Starbench's own construction on the compact sources and noise estimates of Multiscale
// Detail. See the headers of those building blocks for their sources.

#include "multiscale/compact_sources.h"
#include "multiscale/neighbour_noise.h"
#include "multiscale/noise_level.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/support_estimate.h"
#include "process/float_result.h"
#include "process/parallel.h"

#include <starbench/faint_stars.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

std::string faint_star_edits(std::size_t width, std::size_t height, const FaintStarEdits& edits) {
    std::string text;
    for (const auto& [index, edit] : edits) {
        if (text.empty()) {
            text = std::to_string(width) + "x" + std::to_string(height) + ":";
        } else {
            text += ',';
        }
        text += edit == FaintStarEdit::add ? '+' : edit == FaintStarEdit::exclude ? '-' : '!';
        text += std::to_string(index);
    }
    return text;
}

} // namespace starbench

namespace starbench::processes {
namespace {

std::optional<FaintStarFindings> read_edits(std::string_view text) {
    FaintStarFindings result{};
    if (text.empty()) {
        return result;
    }
    const char* next = text.data();
    const char* end = next + text.size();
    const auto dimension = [&](std::size_t& count, char separator) {
        const auto read = std::from_chars(next, end, count);
        next = read.ptr;
        return read.ec == std::errc{} && count > 0 && next != end && *next++ == separator;
    };
    if (!dimension(result.width, 'x') || !dimension(result.height, ':') ||
        result.width > std::numeric_limits<std::size_t>::max() / result.height) {
        return std::nullopt;
    }
    while (next != end) {
        const char command = *next++;
        if (command != '+' && command != '-' && command != '!') {
            return std::nullopt;
        }
        std::size_t index = 0;
        const auto read = std::from_chars(next, end, index);
        const auto edit = command == '+'   ? FaintStarEdit::add
                          : command == '-' ? FaintStarEdit::exclude
                                           : FaintStarEdit::exclude_added;
        if (read.ec != std::errc{} || index >= result.width * result.height ||
            !result.edits.emplace(index, edit).second) {
            return std::nullopt;
        }
        next = read.ptr;
        if (next == end) {
            return result;
        }
        if (*next++ != ',') {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

ProcessDeclaration faint_stars_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "faint_stars";
    declaration.label = "Faint Stars";
    declaration.summary = "Lifts faint stars while leaving bright stars and the sky alone.";
    declaration.description =
        "Use after stretching, when a stronger stretch would make the bright stars too large. "
        "Faint Stars measures the light of each small star above its surroundings and adds "
        "some of that light back in the shape and colour of the star. The higher its peak, "
        "the less it gains. At Limit and above a star gains nothing itself, though a fainter "
        "star close beside it can still add a little to it. Values are not clipped.\n"
        "\n"
        "Choose Lifted stars to see the light added. Small galaxies and bright knots in a "
        "nebula can look like stars too. A single bright pixel, a pair of them or a short line "
        "is mostly not taken for a star, so hot pixels and traces of cosmic rays mostly stay "
        "as they are, but not always: those that stand only a little above the noise are "
        "lifted more often, and those right beside a star can be lifted with it. "
        "Stars sharper than a Gaussian width of about 0.7 pixels gain less, and so do stars "
        "broader than about 2.3 pixels, which gain nothing from about 3 pixels. A star whose "
        "light falls almost all in one pixel or two looks like a hot pixel and may gain "
        "nothing. Close stars can count as one, so a faint companion may stay faint. Stars "
        "near the edge or a gap can be missed. Raise Detection threshold if specks of noise "
        "show up. Where no noise can be measured, as in an image whose noise lies far below "
        "the steps of its stored values, nothing is lifted.\n"
        "\n"
        "In a colour image the mean of red, green and blue gives the brightness. An image with "
        "two channels is lifted in its first, one with more than three in its first three; the "
        "others, such as a transparency, keep their values. On a linear image the lift changes "
        "the relative brightness of the stars and the result counts as stretched. Only Image "
        "with Amount 1 keeps a linear image linear and keeps its flux calibration. Missing and "
        "infinite samples keep their values. An image with a channel in data numbers, more "
        "than half of whose finite samples lie above 1, is refused, except as an adjustment "
        "layer, which takes the picture below it as it is.";
    declaration.keeps_size = true;
    // The gain depends on height, but does not set the viewing tones of the whole picture.
    // Only the neutral image keeps the calibration, including its header keywords.
    declaration.keeps_linearity = true;
    declaration.keeps_flux_scale = true;
    declaration.changes_linearity_with = [](const ParameterSet& parameters) {
        return parameters.real("amount") != 1.0 || parameters.choice("result") != "image";
    };
    declaration.changes_flux_scale_with = declaration.changes_linearity_with;
    declaration.reduced_preview = ReducedPreview::full;
    // Limit and the Gaussian shapes are set for samples of 0 to 1.
    declaration.assumes_unit_range = true;
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How much to lift the faintest stars that stand clear of the noise. "
                    "2 about doubles their light and 1 leaves the image as it is. Very sharp "
                    "and broad stars gain less.",
            .kind = RealParameter{.default_value = 2.0,
                                  .minimum = 1.0,
                                  .maximum = 4.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
        },
        ParameterDeclaration{
            .identifier = "limit",
            .label = "Limit",
            .help = "The height above the local sky at which a star gains nothing itself, in "
                    "image values. For a peak of 0.4 on a sky of 0.1 set 0.3. Lower it to lift "
                    "only the faintest stars.",
            .kind = RealParameter{.default_value = 0.25,
                                  .minimum = 0.0001,
                                  .maximum = 1.0,
                                  .step = 0.005,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 4},
        },
        ParameterDeclaration{
            .identifier = "threshold",
            .label = "Detection threshold",
            .help = "How far the centre of a star must stand above its surroundings, in noise "
                    "widths of that difference. Raise it to keep more noise out. Lower it to "
                    "pick up fainter stars at the risk of lifting noise.",
            .kind = RealParameter{.default_value = 5.0,
                                  .minimum = 3.0,
                                  .maximum = 12.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "The changed image or just the light added to it.",
            .kind =
                ChoiceParameter{
                    .options = {ChoiceOption{.identifier = "image",
                                             .label = "Image",
                                             .help = "The image with its faint stars lifted."},
                                ChoiceOption{.identifier = "stars",
                                             .label = "Lifted stars",
                                             .help =
                                                 "The light added to the stars on a black sky."}},
                    .default_value = "image"},
        },
        ParameterDeclaration{
            .identifier = "star_edits",
            .label = "Star edits",
            .help = "Protect or add individual stars on the preview. The image width and "
                    "height precede a colon and comma-separated pixel indices, counted from "
                    "zero in row order. Use - to protect, + to add or ! to protect an added "
                    "star. Added stars still need a compact profile below the brightness limit.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = faint_star_edit_bytes,
                                  .examples = {"128x96:-4128,+8256"}},
            .advanced = true,
            .of_image = true,
        },
    };
    return declaration;
}

constexpr std::size_t block = 1 << 16;
constexpr int radius = 5;
// The Gaussian width at which the shoulder check ends the lift (its share 0.55 at radius 3).
constexpr double widest = 2.8;
// The eight neighbours of a centre, as offsets plus 1.
constexpr std::array<std::array<std::size_t, 2>, 8> neighbour_offsets{
    {{0, 0}, {1, 0}, {2, 0}, {0, 1}, {2, 1}, {0, 2}, {1, 2}, {2, 2}}};

double smooth_step(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// For a <= 2 the derivative of t (1 + (a - 1) (1 - t^2)^2) is at least 1/5
// (minimum at t^2 = 3/5). Two such maps in succession give amounts up to 4, still
// increasing and joining the identity with slope 1 at the limit.
double extra_gain(double t, double amount) {
    const auto gain = [](double x, double a) {
        const double left = 1.0 - x * x;
        return 1.0 + (a - 1.0) * left * left;
    };
    const double first = gain(t, std::min(amount, 2.0));
    return first * gain(t * first, std::max(1.0, amount / 2.0)) - 1.0;
}

// Each pair of opposite sectors of the sky ring measures the fall in one direction.
// A ridge can fall away steeply across its width but hardly at all along its length.
struct Offset {
    int x;
    int y;
    double contrast;
    std::size_t direction;
    bool shoulder;
};

std::vector<Offset> aperture() {
    std::vector<Offset> disc;
    for (int y = -radius; y <= radius; ++y) {
        for (int x = -radius; x <= radius; ++x) {
            const int d2 = x * x + y * y;
            if (d2 <= radius * radius) {
                // Nine samples in the core and 36 in the sky ring (radii 4 to 5).
                const double contrast = d2 <= 2 ? 1.0 / 9.0 : (d2 >= 16 ? -1.0 / 36.0 : 0.0);
                const std::size_t direction = std::abs(x) > 2 * std::abs(y)   ? 0
                                              : std::abs(y) > 2 * std::abs(x) ? 1
                                              : x * y > 0                     ? 2
                                                                              : 3;
                disc.push_back({x, y, contrast, direction, d2 >= 7 && d2 <= 12});
            }
        }
    }
    return disc;
}

// Variance of the contrast: sum of each pair of weights times the covariance of the two
// samples. The fitted Gaussian blur is separable. This sum is needed only once per plane.
double contrast_noise(const detail::NeighbourNoise& noise, const std::vector<Offset>& disc) {
    std::array<double, 2 * radius + 1> correlation{};
    for (std::size_t i = 0; i < correlation.size(); ++i) {
        correlation.at(i) = detail::blurred_noise_correlation(noise.blur, i);
    }
    double variance = 0.0;
    for (const Offset& p : disc) {
        for (const Offset& q : disc) {
            variance += p.contrast * q.contrast *
                        correlation.at(static_cast<std::size_t>(std::abs(p.x - q.x))) *
                        correlation.at(static_cast<std::size_t>(std::abs(p.y - q.y)));
        }
    }
    return noise.sigma * std::sqrt(variance);
}

struct Settings {
    double amount;
    double limit;
    double threshold;
    bool stars;
    const FaintStarEdits& edits;
    std::vector<FaintStar>* findings;
};

using Inputs = std::span<const std::span<const float>>;
using Outputs = std::span<const std::span<float>>;

// Accumulate the gain and colour of each source under its window. At an overlap take
// the weighted mean, tapered by the union of the windows (one minus the product of their
// complements). Two centres on the same star must not give it the lift twice.
struct GainMap {
    Outputs output;
    std::span<float> weights;
    std::span<float> coverage;
    // The samples within 5 pixels of the protected stars, each with its disc's weight.
    std::vector<std::pair<std::size_t, float>>& protected_samples;
};

// The noise of the plane as the checks of a source need it.
struct Noise {
    // The noise of the contrast, for a level factor of 1.
    double contrast;
    // The share of the ring two steps out in the base of the six neighbours (add_source).
    double near;
};

// The base of the six neighbours of a sample is (1 - l) times the mean of the sky ring plus l
// times the mean of the 16 samples two steps out. Under the fitted noise its variance, with the
// six, is quadratic in l; near is the l of the least variance in [0, 1], for the six about a
// centre whose neighbours to its left and right are set aside. Other pairs set aside have their
// least a little lower (0.89 rather than 0.94 on noise blurred by 0.7 pixels for two opposite
// diagonal neighbours), where this near leaves at most 0.2 per cent more variance.
Noise plane_noise(const detail::NeighbourNoise& measured, const std::vector<Offset>& disc) {
    std::array<double, 2 * radius + 1> correlation{};
    for (std::size_t i = 0; i < correlation.size(); ++i) {
        correlation.at(i) = detail::blurred_noise_correlation(measured.blur, i);
    }
    using Weight = std::pair<std::array<int, 2>, double>;
    const auto variance = [&](double l) {
        std::vector<Weight> weights;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) == 2) {
                    weights.push_back({{dx, dy}, -6.0 * l / 16.0});
                } else if (dy != 0) {
                    weights.push_back({{dx, dy}, 1.0});
                }
            }
        }
        for (const Offset& p : disc) {
            if (p.contrast < 0.0) {
                weights.push_back({{p.x, p.y}, -6.0 * (1.0 - l) / 36.0});
            }
        }
        double sum = 0.0;
        for (const auto& [a, wa] : weights) {
            for (const auto& [b, wb] : weights) {
                sum += wa * wb * correlation.at(static_cast<std::size_t>(std::abs(a[0] - b[0]))) *
                       correlation.at(static_cast<std::size_t>(std::abs(a[1] - b[1])));
            }
        }
        return sum;
    };
    const double v0 = variance(0.0);
    const double v1 = variance(0.5);
    const double v2 = variance(1.0);
    const double curvature = 2.0 * (v2 - 2.0 * v1 + v0);
    const double least = curvature > 0.0 ? (3.0 * v0 + v2 - 4.0 * v1) / (2.0 * curvature) : 0.0;
    return {contrast_noise(measured, disc), std::clamp(least, 0.0, 1.0)};
}

struct Field {
    Inputs input;
    detail::PlaneSize size;
    std::span<const float> plane;
    std::span<const std::uint8_t> usable;
    std::span<const float> model;
    // 1 where the model is positive and no neighbour of the eight is higher.
    std::span<const std::uint8_t> maxima;
    std::span<const Offset> disc;
    Noise noise;

    void add_source(std::size_t x, std::size_t y, double level, const Settings& settings,
                    const GainMap& map) const;
};

// Inspect only complete discs. An incomplete sky ring on a gradient can turn the gradient
// into an apparent source. The height is the greatest model sample under the disc: a companion
// inside it takes at most the gain of the brighter star. Check also the observed peak over the
// sky ring in case the model underestimates it. A star's wings can still reach the ring. Where
// possible, check against the same ring twice as far out as well. The window beyond the disc
// has checks of its own (below). level is the factor of the noise at the centre.
void Field::add_source(std::size_t x, std::size_t y, double level, const Settings& settings,
                       const GainMap& map) const {
    const double local = noise.contrast * level;
    const auto index = [&](const Offset& p, std::size_t step = 1) {
        const auto row = y - step * radius + step * static_cast<std::size_t>(radius + p.y);
        const auto col = x - step * radius + step * static_cast<std::size_t>(radius + p.x);
        return row * size.width + col;
    };
    bool far_ring = x >= 2 * radius && x + 2 * radius < size.width && y >= 2 * radius &&
                    y + 2 * radius < size.height;
    double far_sky = 0.0;
    std::array<double, 3> light{};
    std::array<double, 4> sectors{};
    double sky = 0.0;
    const std::size_t centre = y * size.width + x;
    double peak = plane[centre];
    double height = 0.0;
    double shoulder = 0.0;
    for (const Offset& p : disc) {
        const auto i = index(p);
        if (!usable.empty() && !usable[i]) {
            return;
        }
        height = std::max(height, static_cast<double>(model[i]));
        peak = std::max(peak, static_cast<double>(plane[i]));
        if (p.shoulder) {
            shoulder += model[i];
        }
        if (p.contrast < 0.0) {
            sky -= p.contrast * plane[i];
            sectors.at(p.direction) += plane[i];
            if (far_ring) {
                const auto far = index(p, 2);
                if (usable.empty() || usable[far]) {
                    far_sky -= p.contrast * plane[far];
                } else {
                    far_ring = false;
                }
            }
        }
        for (std::size_t c = 0; c < input.size(); ++c) {
            light.at(c) += p.contrast * static_cast<double>(input[c][i]);
        }
    }
    const double channels = static_cast<double>(input.size());
    const double contrast = (light[0] + light[1] + light[2]) / channels;
    const auto edit = settings.edits.find(centre);
    const bool marked = edit != settings.edits.end();
    const bool automatic = contrast > settings.threshold * local;
    // Manual additions can recover a source below the chosen threshold, but only
    // down to the detector's lowest setting. Do not invent a profile at a click.
    constexpr double minimum = 3.0;
    // Without a measurable noise nothing can be shown to stand clear of it.
    if (!(local > 0.0 && contrast > minimum * local && height > 0.0) ||
        (!automatic && !marked && !settings.findings)) {
        return;
    }
    // Sixteen samples about radius 3. Reject broad peaks as well as ridges.
    const double shape = shoulder / (16.0 * height);
    const double compact = smooth_step((0.55 - shape) / 0.15);
    const double high =
        std::max({sectors[0] / 8, sectors[1] / 8, sectors[2] / 10, sectors[3] / 10});
    const double round = smooth_step((0.45 - (high - sky) / contrast) / 0.2);
    // A star shares its light with its neighbours. A hot pixel, a pair of them or a short line
    // keeps it to itself once its two brightest neighbours are set aside. Look at the brightest
    // sample next to the centre, which a pair can leave between its two pixels.
    std::size_t brightest = centre;
    for (const auto& [dx, dy] : neighbour_offsets) {
        const std::size_t i = (y + dy - 1) * size.width + x + dx - 1;
        brightest = plane[i] > plane[brightest] ? i : brightest;
    }
    // Measure the six above a base that noise shared by neighbours disturbs much less than the
    // sky ring alone: shared noise can lift all six at once, but it lifts the samples two steps
    // out as well (plane_noise, and the top of this file).
    double two_out = 0.0;
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (std::max(std::abs(dx), std::abs(dy)) == 2) {
                two_out +=
                    plane[brightest + static_cast<std::size_t>(radius + dy) * size.width +
                          static_cast<std::size_t>(radius + dx) - radius * size.width - radius];
            }
        }
    }
    const double base = noise.near * two_out / 16.0 + (1.0 - noise.near) * sky;
    double around = 0.0;
    std::array<double, 2> largest{-std::numeric_limits<double>::infinity(),
                                  -std::numeric_limits<double>::infinity()};
    for (const auto& [dx, dy] : neighbour_offsets) {
        const double value = plane[brightest + dy * size.width + dx - size.width - 1] - base;
        around += value;
        if (value > largest[0]) {
            largest = {value, largest[0]};
        } else {
            largest[1] = std::max(largest[1], value);
        }
    }
    const double top = plane[brightest] - base;
    const double wide =
        top > 0.0 ? smooth_step(((around - largest[0] - largest[1]) / top - 0.5) / 0.4) : 0.0;
    height = std::max(height, peak - (far_ring ? std::min(sky, far_sky) : sky));
    const bool bright = height >= settings.limit;
    // Isolated one-pixel spikes supply just 1/9 of their height to the mean of the nine core
    // pixels, even on a flat sky. An addition and a candidate need a fifth.
    const bool profile = !(contrast < 0.2 * height);
    // Whether an edit counts does not depend on Detection threshold, so the result stays
    // continuous in it. A protected centre that passes the checks of every source stays
    // protected and in the findings. An addition counts only with the profile above, whether or
    // not the centre passes the threshold; without it the centre stays as the detector finds it.
    const bool excluded = marked && edit->second != FaintStarEdit::add;
    const bool added = marked && edit->second == FaintStarEdit::add && profile;
    const bool candidate = !automatic && !excluded && !added;
    if (!(round > 0.0 && compact > 0.0 && wide > 0.0) || (candidate && (!profile || bright))) {
        return;
    }
    const double threshold = added ? minimum : settings.threshold;
    const double confidence = smooth_step(contrast / local - threshold);
    // At Limit and above the source gains nothing itself, but its window still takes its part of
    // the weights: a bright star shields its own surroundings from a fainter neighbour's gain as
    // a brighter source below Limit does, and the result does not jump where it crosses Limit.
    // A fainter centre whose window reaches it can still add a little there.
    const double gain = bright || excluded || candidate
                            ? 0.0
                            : extra_gain(height / settings.limit, settings.amount);
    if (settings.findings) {
        using State = FaintStar::State;
        const auto state = excluded    ? State::excluded
                           : bright    ? State::above_limit
                           : added     ? State::added
                           : candidate ? State::candidate
                                       : State::lifted;
        // Equivalent Gaussian from the covariance of the compact light, centred on
        // its centroid. The geometric mean of the two axes gives a single width.
        double mass = 0, mx = 0, my = 0, xx = 0, yy = 0, xy = 0;
        for (const Offset& p : disc) {
            const double value = model[index(p)];
            mass += value;
            mx += value * p.x;
            my += value * p.y;
            xx += value * p.x * p.x;
            yy += value * p.y * p.y;
            xy += value * p.x * p.y;
        }
        mx /= mass;
        my /= mass;
        xx = xx / mass - mx * mx;
        yy = yy / mass - my * my;
        xy = xy / mass - mx * my;
        const double difference = std::hypot(xx - yy, 2 * xy);
        const double major = std::max(0.0, (xx + yy + difference) / 2);
        const double minor = std::max(0.0, (xx + yy - difference) / 2);
        const double fwhm = 2.354820045 * std::sqrt(std::sqrt(major * minor));
        const double eccentricity = major > 0 ? std::sqrt(1 - minor / major) : 0;
        settings.findings->push_back({centre, state, height,
                                      1 + gain * confidence * round * compact * wide, fwhm,
                                      eccentricity});
    }
    if (candidate) {
        return;
    }
    // A protected star keeps its values within 5 pixels, whatever the windows of its neighbours
    // add there (lift): a plain disc over the usable samples, flat to 2 pixels and 0 at 5
    // whatever the star's width, without the checks below that give a sample to a brighter
    // neighbour. A sample within 2 pixels of the protected centre gains nothing, whichever source
    // it belongs to; from 5 pixels out the lift of the other windows stays as it is. A centre
    // lies at least 5 pixels inside the image.
    if (excluded) {
        for (std::size_t v = y - radius; v <= y + radius; ++v) {
            for (std::size_t u = x - radius; u <= x + radius; ++u) {
                const std::size_t i = v * size.width + u;
                const double d = std::hypot(static_cast<double>(u) - static_cast<double>(x),
                                            static_cast<double>(v) - static_cast<double>(y));
                const double t = smooth_step((radius - d) / 3.0);
                if ((usable.empty() || usable[i] != 0) && t > 0.0) {
                    map.protected_samples.emplace_back(i, static_cast<float>(t));
                }
            }
        }
        return;
    }
    // The window follows the width of the star: flat out to 2 s and 0 at 5 s, s the Gaussian
    // width that gives the shoulder's share of the height (mean d^2 of its samples 37 / 4), at
    // least 1 and at most the width at which the shoulder check ends the lift. A wider window
    // leaves out what belongs to a brighter neighbour (see the top of this file).
    const double width =
        shape > 0.0 && shape < 1.0 ? std::sqrt(-37.0 / (8.0 * std::log(shape))) : 0.0;
    const double scale = std::clamp(width, 1.0, widest);
    const auto reach = static_cast<std::size_t>(std::ceil(5.0 * scale));
    const std::size_t left = x >= reach ? x - reach : 0;
    const std::size_t right = std::min(size.width - 1, x + reach);
    const std::size_t lowest = y >= reach ? y - reach : 0;
    const std::size_t highest = std::min(size.height - 1, y + reach);
    const double own = model[centre];
    // The peaks of brighter sources that can lie nearer a sample of the window than the centre:
    // local maxima of the model above the centre's, less than twice the window's radius away.
    const double ends = 5.0 * scale;
    const auto far = static_cast<std::size_t>(std::ceil(2.0 * ends));
    std::vector<std::array<double, 2>> peaks;
    for (std::size_t v = y >= far ? y - far : 0; v <= std::min(size.height - 1, y + far); ++v) {
        for (std::size_t u = x >= far ? x - far : 0; u <= std::min(size.width - 1, x + far); ++u) {
            const std::size_t i = v * size.width + u;
            if (maxima[i] == 0 || !(model[i] > own)) {
                continue;
            }
            const double px = static_cast<double>(u) - static_cast<double>(x);
            const double py = static_cast<double>(v) - static_cast<double>(y);
            const double p2 = px * px + py * py;
            // A maximum next to the centre is the star's own, off the pixel grid.
            if (p2 > 8.0 && p2 < 4.0 * ends * ends) {
                peaks.push_back({px, py});
            }
        }
    }
    const auto weight = [&](std::size_t u, std::size_t v) {
        const double dx = static_cast<double>(u) - static_cast<double>(x);
        const double dy = static_cast<double>(v) - static_cast<double>(y);
        const double d2 = dx * dx + dy * dy;
        const std::size_t i = v * size.width + u;
        if (!(usable.empty() || usable[i] != 0)) {
            return 0.0;
        }
        if (d2 > 4.0) {
            if (d2 > radius * radius &&
                !(model[i] <= 2.0 * own * std::exp(-d2 / (2.0 * scale * scale)))) {
                return 0.0;
            }
            // A sample as near a brighter peak as the centre is that peak's.
            for (const auto& [px, py] : peaks) {
                if ((dx - px) * (dx - px) + (dy - py) * (dy - py) <= d2) {
                    return 0.0;
                }
            }
        }
        return smooth_step((ends - std::sqrt(d2)) / (3.0 * scale));
    };
    double sum = 0.0;
    for (double& value : light) {
        value = std::max(value, 0.0);
        sum += value;
    }
    // The colour of the source above its own sky. Each multiplier is in [0,3]
    // even where the pixel itself has zero brightness.
    for (std::size_t v = lowest; v <= highest; ++v) {
        for (std::size_t u = left; u <= right; ++u) {
            const double taper = weight(u, v);
            if (!(taper > 0.0)) {
                continue;
            }
            const auto i = v * size.width + u;
            const auto w = static_cast<float>(taper * confidence * round * compact * wide);
            map.weights[i] += w;
            map.coverage[i] += (1.0F - map.coverage[i]) * w;
            for (std::size_t c = 0; c < input.size(); ++c) {
                map.output[c][i] += static_cast<float>(static_cast<double>(w) * gain * channels *
                                                       light.at(c) / sum);
            }
        }
    }
}

void lift(Inputs input, Outputs output, detail::PlaneSize size, const Settings& settings,
          const ExecutionContext& context) {
    const auto count = size.count();
    const auto usable = detail::finite_mask(input, context.part(0.0, 0.0));
    detail::PlaneBuffer brightness;
    std::span<const float> plane = input[0];
    if (input.size() == 3) {
        brightness.resize(count);
        detail::parallel_for(
            count, block, context.part(0.0, 0.01), [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    brightness[i] = detail::float_result(
                        detail::to_opponent(input[0][i], input[1][i], input[2][i]).i1);
                }
            });
        plane = brightness;
    }

    const auto noise = detail::neighbour_noise(plane, size, usable, context.part(0.01, 0.05));
    // Without a measurable noise nothing is lifted, and the model is not needed.
    const auto unchanged = [&](const ExecutionContext& part) {
        detail::parallel_for(count, block, part, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                for (std::size_t c = 0; c < input.size(); ++c) {
                    const float value = input[c][i];
                    output[c][i] = settings.stars && std::isfinite(value) ? 0.0F : value;
                }
            }
        });
    };
    if (!(noise.sigma > 0.0)) {
        unchanged(context.part(0.05, 1.0));
        return;
    }
    std::array<double, detail::support_estimate_layers> layers{};
    for (std::size_t j = 0; j < layers.size(); ++j) {
        layers.at(j) = noise.layer_noise(j);
    }
    detail::PlaneBuffer factor(count);
    const auto level =
        detail::measure_noise_level(plane, size, usable, factor, context.part(0.05, 0.16));
    detail::noise_level_factors(level, factor, context.part(0.16, 0.16));
    const auto model = detail::compact_source_model(plane, size, usable, layers, noise.sigma,
                                                    factor, context.part(0.16, 0.92));
    const auto disc = aperture();
    const Noise checks = plane_noise(noise, disc);
    detail::PlaneBuffer weights(count, 0.0F);
    detail::PlaneBuffer coverage(count, 0.0F);
    std::vector<std::pair<std::size_t, float>> protected_samples;
    const GainMap map{output, weights, coverage, protected_samples};
    // The local maxima of the model, which mark the peaks of brighter neighbours.
    std::vector<std::uint8_t> maxima(count);
    detail::parallel_for(
        size.height, 64, context.part(0.92, 0.92), [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                for (std::size_t u = 0; u < size.width; ++u) {
                    const float here = model.model[v * size.width + u];
                    bool highest = here > 0.0F;
                    for (const auto& [ox, oy] : neighbour_offsets) {
                        // Offsets plus 1: u + ox - 1 lies in the image when u + ox >= 1.
                        if (highest && u + ox >= 1 && v + oy >= 1 && u + ox <= size.width &&
                            v + oy <= size.height) {
                            highest = !(model.model[(v + oy - 1) * size.width + u + ox - 1] > here);
                        }
                    }
                    maxima[v * size.width + u] = highest ? 1 : 0;
                }
            }
        });
    const Field field{input, size, plane, usable, model.model, maxima, disc, checks};
    for (auto channel : output) {
        detail::fill_plane(channel, 0.0F, context.part(0.92, 0.92));
    }
    // A centre is exactly where the compact model's distance weight exp(-d^2 / 0.98)
    // is 1. Visit these in row order, so overlapping sums have a fixed order too.
    const ExecutionContext scan = context.part(0.92, 0.96);
    const std::size_t rows = size.height > 2 * radius ? size.height - 2 * radius : 0;
    for (std::size_t y = radius; y + radius < size.height; ++y) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        for (std::size_t x = radius; x + radius < size.width; ++x) {
            const auto centre = y * size.width + x;
            if (model.core[centre] == 1.0F) {
                field.add_source(x, y, factor[centre], settings, map);
            }
        }
        scan.report_progress(static_cast<double>(y + 1 - radius) / static_cast<double>(rows));
    }

    // A neighbouring centre can also illuminate a protected core. Apply the inverse of the
    // protected star's plain disc to the union, independent of the order of the centres.
    for (const auto& [i, taper] : protected_samples) {
        coverage[i] *= 1.0F - taper;
    }

    detail::parallel_for(
        count, block, context.part(0.96, 1.0), [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                for (std::size_t c = 0; c < input.size(); ++c) {
                    const float value = input[c][i];
                    if (output[c][i] == 0.0F || model.model[i] == 0.0F) {
                        output[c][i] = settings.stars && std::isfinite(value) ? 0.0F : value;
                    } else {
                        const double added = static_cast<double>(model.model[i]) * output[c][i] *
                                             coverage[i] / weights[i];
                        output[c][i] = detail::float_result(settings.stars ? added : value + added);
                    }
                }
            }
        });
}

class FaintStars final : public Process {
  public:
    FaintStars() : Process(faint_stars_declaration()) {}

  protected:
    std::optional<std::string> check_combination(const ParameterSet& parameters) const override {
        if (!read_edits(parameters.text("star_edits"))) {
            return "Invalid star edits. Clear the edits or use a list such as 128x96:-4128,+8256.";
        }
        return std::nullopt;
    }

    std::optional<std::string> check_size(const ParameterSet& parameters,
                                          const ImageSize& size) const override {
        const auto settings = read_edits(parameters.text("star_edits"));
        if (!settings->edits.empty() &&
            (settings->width != size.width || settings->height != size.height)) {
            return "The star edits belong to a different image size. Clear the edits first.";
        }
        return std::nullopt;
    }

    Image compute(const Image& input, const ParameterSet& parameters,
                  const ExecutionContext& context) const override {
        const auto channels = input.channels();
        const detail::PlaneSize size{input.width(), input.height()};
        auto found =
            std::make_shared<FaintStarFindings>(*read_edits(parameters.text("star_edits")));
        found->width = size.width;
        found->height = size.height;
        const Settings settings{parameters.real("amount"),
                                parameters.real("limit"),
                                parameters.real("threshold"),
                                parameters.choice("result") == "stars",
                                found->edits,
                                context.findings ? &found->stars : nullptr};
        // The channels that hold light: the first of one or two, the first three of more.
        // The others, such as a transparency, keep their values.
        const std::size_t lifted = channels >= 3 ? 3 : 1;
        if (settings.amount == 1.0 && !context.findings) {
            Image result = input;
            if (settings.stars) {
                const auto samples = result.samples().first(lifted * result.plane_size());
                detail::parallel_for(samples.size(), block, context,
                                     [&](std::size_t begin, std::size_t end) {
                                         for (std::size_t i = begin; i < end; ++i) {
                                             if (std::isfinite(samples[i])) {
                                                 samples[i] = 0.0F;
                                             }
                                         }
                                     });
            }
            context.report_progress(1.0);
            return result;
        }
        Image result = Image::uninitialized(size.width, size.height, channels);
        result.metadata() = input.metadata();
        for (std::size_t c = lifted; c < channels; ++c) {
            detail::copy_plane(input.plane(c), result.plane(c), context.part(0.0, 0.0));
        }
        if (lifted == 3) {
            const std::array source{input.plane(0), input.plane(1), input.plane(2)};
            const std::array target{result.plane(0), result.plane(1), result.plane(2)};
            lift(source, target, size, settings, context);
        } else {
            const std::array source{input.plane(0)};
            const std::array target{result.plane(0)};
            lift(source, target, size, settings, context);
        }
        if (context.findings) {
            context.report_findings(std::shared_ptr<const FaintStarFindings>(found));
        }
        return result;
    }
};

} // namespace

std::unique_ptr<Process> make_faint_stars() { return std::make_unique<FaintStars>(); }

} // namespace starbench::processes
