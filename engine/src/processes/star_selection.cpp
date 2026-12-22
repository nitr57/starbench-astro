// SPDX-License-Identifier: GPL-3.0-or-later

// star_selection: selects the stars of an image, with soft edges, and leaves out extended
// objects such as galaxies and nebulae as far as their shape allows.
//
// Method (Starbench's own, built on the starlet transform and the multiresolution support of
// J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution support applied to image filtering
// and restoration", Graphical Models and Image Processing 57 (1995), 420-431, which marks the
// wavelet coefficients that stand out from the noise):
//
// 1. Brightness. The plane b is the sample of a mono image or the luminance of red, green and
//    blue (Recommendation ITU-R BT.709-6, item 3.2; processes/brightness.h), of the samples as
//    they are, linear or stretched.
//
// 2. Scales. b is smoothed with the starlet transform (multiscale/starlet.h) to the planes c_1,
//    c_J and c_K, with J = ceil(log2(largest)) (at least 2) and K = J + 2. The detail image
//    D = c_1 - c_J is the sum of the detail layers 2 to J: structures from about 2 to 2^J pixels
//    across, without the pixel-to-pixel noise of layer 1 and without the background and large
//    objects, which lie in c_J. E = c_J - c_K holds the structures of 2^J to 2^K pixels.
//
// 3. Noise. The noise of D changes over the image: in a linear image it grows with the
//    brightness (photon noise), so a bright galaxy core is noisier than the sky. The pixels are
//    sorted into up to 32 classes of equal count by their local level c_K. In each class the
//    noise of the finest layer w_1 = c_0 - c_1, where stars and structures take few pixels, is
//    measured as 1.4826 times the median absolute deviation from its median (D. L. Donoho and
//    I. M. Johnstone, Biometrika 81 (1994), 425-455), and turned into the noise of D by the
//    ratio of the two noises over the whole image. Between the mean levels of the classes, the
//    noise sigma(x) of each pixel is interpolated linearly in its level; it is at least a quarter
//    of the noise over the whole image. The method only measures, so it is the same for linear
//    and stretched images.
//
// 4. Detection. Pixels with D above the footprint level (faintest / 2 noise widths, at least
//    1.5) are footprint pixels; a star is found by its peak and covered to its fainter edge (a
//    two-level threshold as in J. Canny, "A computational approach to edge detection", IEEE
//    Transactions on Pattern Analysis and Machine Intelligence 8 (1986), 679-698). The peaks are
//    the footprint pixels at which D is highest among their eight neighbours and D / sigma lies
//    above faintest: stars are found as local maxima of the image filtered with a kernel of sum
//    zero as in P. B. Stetson, "DAOPHOT: a computer program for crowded-field stellar
//    photometry", Publications of the Astronomical Society of the Pacific 99 (1987), 191-222
//    (its routine FIND), with the band of starlet layers 2 to J in place of its lowered
//    Gaussian. From the highest peak down, each peak that no region holds yet claims the free
//    footprint pixels it reaches by steps to one of the eight neighbours that rise by at most
//    the noise sigma of the neighbour, within 2^K pixels of the peak (flooding from markers, as
//    in the watershed of L. Vincent and P. Soille, "Watersheds in digital spaces: an efficient
//    algorithm based on immersion simulations", IEEE Transactions on Pattern Analysis and
//    Machine Intelligence 13 (1991), 583-598). A lower peak inside that region belongs to it.
//    So stars on a galaxy, close pairs, and a galaxy core with the structures around it get
//    regions of their own where their footprints touch. Each region is a candidate.
//
// 5. Extended objects. A star is a point source blurred by the seeing: most of its light above
//    its surroundings lies in the small structures. An extended object has much of its light in
//    larger structures. For each candidate the compactness is the sum of D over its region
//    divided by the sum of D + E (both taken where positive); a star's compactness reaches the
//    setting. A region wider than the largest star (the diameter of the disk of its area) must
//    also be round (the longer axis of the ellipse of its second moments at most 1.6 times the
//    shorter) or thin (the standard deviation of its pixels across at most an eighth of the
//    largest star, as a diffraction spike is): this leaves out edge-on galaxies and the bright
//    inner parts of spirals, which are wide and elongated. Objects larger than 2^K pixels lie
//    mostly in c_K and are left out because their own small structures do not stand out from
//    their (higher) noise.
//
// 6. Profile. Every star has the profile of the seeing, so all stars of one height have the same
//    profile, while a galaxy core or a knot of a nebula of that height is wider: star and galaxy
//    separation by the stellar locus, the narrow sequence that stars form in the plane of a
//    profile measure against brightness, off which galaxies lie (S. J. Maddox, G. Efstathiou,
//    W. J. Sutherland and J. Loveday, "The APM Galaxy Survey - I. APM measurements and
//    star-galaxy separation", Monthly Notices of the Royal Astronomical Society 243 (1990),
//    692-712). The locus is measured in the image itself, so it fits its seeing, sampling and
//    stretch. The height h of a candidate is D at its peak. Its hill is the set of pixels with D
//    at least h / 4 reached from the peak by the steps of step 4, whatever the regions, within
//    the largest star (in pixels) of the peak: the whole profile of a star even where a higher
//    neighbour claimed a part of it, while a peak on a ridge of a larger structure spreads along
//    the ridge. The profile measure is the edge width e = 2 (sqrt(A_25 / pi) - sqrt(A_90 / pi)),
//    the difference of the diameters of the disks of the areas A_25 of the hill and A_90 of its
//    pixels with D at least 0.9 h (Starbench's own choice: the edge from 90 to 25 per cent
//    leaves out the flat top of a star clipped at the white point, so clipped stars stay near
//    the locus). The references are the candidates that pass step 5 with h at least
//    8 x footprint level x sigma at the peak. The locus e_ref(h) is the median of e over the 51
//    references nearest in h (the lower middle value of an even count), made non-decreasing
//    in h by taking at each height the least median at that height and above: a star's
//    profile does not narrow as it gets brighter (it widens where the white point clips it in
//    a linear image, and where a stretch compresses its top), and this keeps a crowd of
//    galaxy structures at some heights from raising the locus there. The locus of A_25,
//    A_ref(h), is made in the same way. A candidate sharper than any star, a hot pixel or a
//    cosmic ray hit whose peak pixel stands alone, is no reference: on the brightness its four
//    edge neighbours stand less than 0.05 of the peak's height above the sky (the median of
//    the 16 pixels two away from the peak), where a star sampled at 1 pixel per FWHM keeps
//    0.13 and a Gaussian of sigma 0.3 pixels 0.05. Its edge width is narrower than any star's,
//    and since the least median is carried downwards, a few dozen of them at one height would
//    lower the locus below the faint stars and every fainter star would be refused; frames
//    without such spots keep the same references and stars, bit for bit. Such a candidate
//    stays a star of the selection, and the profile fit of measure_stars refuses it.
//
//    A candidate with h at least 4 x footprint level x sigma (so that its quarter-height edge
//    lies above the footprint level) is a star only if e <= e_ref(h) (1.3 + 4 sigma / h): 1.3
//    for the spread of the stars, and 4 sigma / h for two noise widths of the diameter at
//    quarter height of a Gaussian profile, 2 sigma divided by the slope there, about
//    2 e sigma / h. Its hill must also be as round as those of the stars, which many small
//    galaxies are not (the roundness test of the FIND routine of Stetson, 1987, here with
//    second moments and against the image's own stars): with r the ratio of the longer to the
//    shorter axis of the ellipse of the second moments of the hill, each pixel weighted by
//    min(D, 0.9 h) - h / 4, r <= 1.2 r_ref(h) + 3 sigma / h. The locus r_ref(h) is that of the
//    references' r, made like e_ref(h): about 1 where the stars are round, and the stars' own
//    ratio in a frame whose stars are all drawn out by the tracking or the optics, so that such
//    a frame keeps its stars. A hill with a flat top (A_90 at least a quarter of A_25: clipped
//    at the white point, or compressed by a stretch) is not tested for roundness, since
//    clipping merges close pairs and bleeds. A fainter
//    candidate lies within the quarter-height isophote of a star of its height, so its region
//    may cover at most twice A_ref(h); the test is about the noise of its edge. When there is no
//    reference, no candidate is tested. Small, faint galaxies, knots of nebulae and star-like
//    nuclei of galaxies whose profile is that of a star can still be taken for stars.
//
//    A diffraction spike is broken into thin, elongated candidates (as in step 5) that fail
//    these tests. Such a candidate is taken with a star at least 10 times higher whose centroid
//    lies within 2 x 2^K pixels of its own and within the radius of the star's region of its
//    longer axis (a spike points at its star).
//
// 7. Halos. A bright star's halo is larger than its region and lies in E, not D. For each star
//    the profile m(r) is the median of b over 16 rays at the whole radii r about its centroid,
//    from the radius of its region (so a core without values does not matter) out to 2^K pixels,
//    and n(r) the median of sigma over the same pixels (the median ignores spikes and neighbours
//    on a few rays). From the radius of its region on, the halo ends at the first radius r at which
//    the profile no longer falls by more than t n(r') out to r' = min(2 r, 2^K): so it ends at a
//    flat sky as well as on the slowly changing light of a galaxy on which the star stands. t is
//    the footprint level times the ratio of the noise of a difference of two such medians to that
//    of D for white noise (sqrt(2) x 1.2533 / sqrt(16) for the median of 16 samples, divided by the
//    noise factor of D, starlet_noise_factor). The extent of the star is that radius, at least the
//    radius sqrt(area / pi) of its region and at most three times it. A spike piece taken with a
//    star has no halo of its own: its extent is the radius of its region.
//
// 8. Edges. The selected core is every star's region, and for a star whose halo reaches
//    farther, the disk of its extent, grown by growth x extent (a disk of that radius around each
//    pixel on the edge of the region, and the disk of (1 + growth) x extent around the
//    centroid). Each pixel outside the core gets its weight from its exact Euclidean distance d
//    to the core (multiscale/morphology.h): 1 - (3 u^2 - 2 u^3) with u = d / softness, 0 beyond.
//    So the cores of all stars are selected fully, bright stars with their larger extents get
//    wider margins, and the edges are soft.
//
// Steps 1 to 6 are shared with the measurement of stars for registering frames
// (stars/star_detection.h).
//
// Special values: NaN and infinite samples take no part in the smoothing and the measurements
// (normalised convolution, multiscale/plane_filters.h) and are never star pixels; they get their
// weight by their distance from the stars like other pixels. An image without any noise (sigma
// 0 everywhere) takes every pixel with D above 0 for a footprint pixel and every local maximum
// of D above 0 for a peak. Every step is computed per pixel, per star or in a fixed order, so the
// result does not depend on the number of threads.

#include "multiscale/morphology.h"
#include "multiscale/starlet.h"
#include "process/parallel.h"
#include "stars/star_detection.h"

#include <starbench/process.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration star_selection_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "star_selection";
    declaration.label = "Star Selection";
    declaration.summary = "Selects the stars, with soft edges, and leaves out galaxies and "
                          "nebulae as far as it can tell them apart.";
    declaration.description =
        "Makes a selection of the stars: they are found as small bright spots that stand out "
        "from the noise, each is selected fully in its core and with a soft margin around it, "
        "and the rest of the image is not selected. Use it with Invert to protect the stars "
        "while you stretch, sharpen or reduce the noise of the background and the object, or "
        "without Invert to treat only the stars, for example to make them smaller or less "
        "colourful.\n"
        "\n"
        "Faintest star sets how far above the noise a star must stand to be found: lower "
        "values find fainter stars and, below about 4, also noise. Largest star is the size "
        "beyond which bright spots count as extended objects rather than stars. Growth widens "
        "the selection around each star in proportion to its size, so that bright stars get "
        "their halos selected too; Softness is the width of the soft edge in pixels.\n"
        "\n"
        "Galaxy cores and bright knots of nebulae can look like stars. They are left out when "
        "much of their light lies in structures larger than Largest star (Compactness says how "
        "strictly), and when their profile is wider or less round than that of the stars of "
        "the same brightness in the image. Small, sharp knots and the nuclei of small galaxies "
        "may still be taken for stars. The image may be linear or stretched; the noise and the "
        "profile of the stars are measured from the image itself. Applied as a plain process (on "
        "the command line or in Python), the result is "
        "the selection itself as a grey image: white is selected, black is not.";
    declaration.keeps_size = true;
    // A reduced preview: it finds stars of a few pixels and makes a selection.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    declaration.makes_selection = true;
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "faintest",
            .label = "Faintest star",
            .help = "How far above the noise the peak of a star must stand to be found, in "
                    "noise widths. Lower values find fainter stars; below about 4, spots of "
                    "noise are taken for stars too.",
            .kind = RealParameter{.default_value = 5.0,
                                  .minimum = 2.0,
                                  .maximum = 100.0,
                                  .step = 0.5,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = false,
            .group = "Stars",
        },
        ParameterDeclaration{
            .identifier = "largest",
            .label = "Largest star",
            .help = "Size in pixels up to which bright spots are looked at as stars. Spots of "
                    "this size and larger count as extended objects; raise it for images with "
                    "large stars (long focal length, poor seeing).",
            .kind = IntegerParameter{.default_value = 16,
                                     .minimum = 4,
                                     .maximum = 128,
                                     .step = 1,
                                     .scale = ControlScale::logarithmic,
                                     .unit = "px"},
            .advanced = false,
            .group = "Stars",
        },
        ParameterDeclaration{
            .identifier = "growth",
            .label = "Growth",
            .help = "Widens the selection around each star by this fraction of the star's "
                    "radius, so that larger, brighter stars get wider margins. 0 selects the "
                    "stars as they were found.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.0,
                                  .maximum = 4.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = false,
            .group = "Selection",
        },
        ParameterDeclaration{
            .identifier = "softness",
            .label = "Softness",
            .help = "Width of the soft edge around each star, in pixels: the selection falls "
                    "from full to none over this distance. 0 gives hard edges.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 0.0,
                                  .maximum = 50.0,
                                  .step = 0.5,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = false,
            .group = "Selection",
        },
        ParameterDeclaration{
            .identifier = "invert",
            .label = "Invert",
            .help = "Selects everything except the stars, to protect them.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
            .group = "Selection",
        },
        ParameterDeclaration{
            .identifier = "compactness",
            .label = "Compactness",
            .help = "How much of its light above the surroundings a spot must have in small "
                    "structures to count as a star (0 to 1). Higher values leave out more "
                    "galaxy cores and nebula knots, and also more of the largest stars; 0 takes "
                    "every spot.",
            .kind = RealParameter{.default_value = 0.3,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
        },
    };
    return declaration;
}

/// Samples per block of the loops over the plane.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

constexpr double pi = 3.14159265358979323846;

/// A halo reaches at most this many times the radius of the star's region.
constexpr double widest_halo = 3.0;

/// Directions of the rays along which the profile of a star is sampled.
constexpr std::size_t rays = 16;

/// The median of the values (which it reorders); the upper of the two middle ones for an even
/// count.
double median_of(std::vector<float>& values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return static_cast<double>(*middle);
}

/// Scratch space of halo_radius.
struct HaloScratch {
    std::vector<float> ring;
    std::vector<float> ring_noise;
    std::vector<double> profile;
    std::vector<double> profile_noise;
};

/// The radius of the halo of a star centred at (cx, cy). The profile m(r) is the median of the
/// plane over the rays at the whole radii r from first to outer (the samples at distance r in the
/// directions, rounded to pixels; a radius at which fewer than half of the rays reach usable
/// pixels ends the profile), and n(r) the median of the noise plane over the same pixels. The
/// halo ends at the first radius r from first on at which the profile no longer falls by more
/// than factor x n(r') out to r' = min(2 r, last), last the end of the profile: m(r) - m(r') <=
/// factor n(r'); without such a radius at last, or at first if the profile ends before it. So it
/// ends where the star meets a flat sky as well as where it meets the slowly changing light of a
/// galaxy or nebula on which it stands. Starting at first, the radius of the star's footprint,
/// the flat top of a star that is clipped at the white point does not end it.
double halo_radius(std::span<const float> plane, std::span<const float> noise,
                   std::span<const std::uint8_t> usable, detail::PlaneSize size, double cx,
                   double cy, double factor, std::size_t first, std::size_t outer,
                   const std::vector<std::pair<double, double>>& directions, HaloScratch& scratch) {
    scratch.profile.clear();
    scratch.profile_noise.clear();
    for (std::size_t radius = 1; radius <= outer; ++radius) {
        if (radius < first) {
            // Not looked at below: a star whose core has no values still has a halo.
            scratch.profile.push_back(0.0);
            scratch.profile_noise.push_back(0.0);
            continue;
        }
        scratch.ring.clear();
        scratch.ring_noise.clear();
        for (const auto& [dx, dy] : directions) {
            const double x = std::round(cx + static_cast<double>(radius) * dx);
            const double y = std::round(cy + static_cast<double>(radius) * dy);
            if (x < 0.0 || y < 0.0 || x >= static_cast<double>(size.width) ||
                y >= static_cast<double>(size.height)) {
                continue;
            }
            const std::size_t i =
                static_cast<std::size_t>(y) * size.width + static_cast<std::size_t>(x);
            if (usable.empty() || usable[i] != 0) {
                scratch.ring.push_back(plane[i]);
                scratch.ring_noise.push_back(noise[i]);
            }
        }
        if (scratch.ring.size() < directions.size() / 2) {
            break;
        }
        scratch.profile.push_back(median_of(scratch.ring));
        scratch.profile_noise.push_back(median_of(scratch.ring_noise));
    }
    // profile[r - 1] is m(r).
    const std::size_t last = scratch.profile.size();
    for (std::size_t radius = std::max<std::size_t>(first, 1); radius < last; ++radius) {
        const std::size_t far = std::min(2 * radius, last) - 1;
        if (scratch.profile[radius - 1] - scratch.profile[far] <=
            factor * scratch.profile_noise[far]) {
            return static_cast<double>(radius);
        }
    }
    return static_cast<double>(std::max(first, last));
}

/// Marks the pixels whose centres lie within the disk of radius r around (cx, cy).
void stamp_disk(std::vector<std::uint8_t>& set, detail::PlaneSize size, double cx, double cy,
                double r) {
    if (!(r >= 0.0)) {
        return;
    }
    const double top = std::max(0.0, std::ceil(cy - r));
    const double bottom = std::min(static_cast<double>(size.height) - 1.0, std::floor(cy + r));
    for (double y = top; y <= bottom; y += 1.0) {
        const double half = std::sqrt(std::max(0.0, r * r - (y - cy) * (y - cy)));
        const double left = std::max(0.0, std::ceil(cx - half));
        const double right = std::min(static_cast<double>(size.width) - 1.0, std::floor(cx + half));
        if (right < left) {
            continue;
        }
        const std::size_t row = static_cast<std::size_t>(y) * size.width;
        std::fill(set.begin() + static_cast<std::ptrdiff_t>(row + static_cast<std::size_t>(left)),
                  set.begin() + static_cast<std::ptrdiff_t>(row + static_cast<std::size_t>(right)) +
                      1,
                  std::uint8_t{1});
    }
}

class StarSelection final : public Process {
  public:
    StarSelection() : Process(star_selection_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const double growth = parameters.real("growth");
        const double softness = parameters.real("softness");
        const bool invert = parameters.boolean("invert");
        const detail::StarDetectionSettings settings{
            .faintest = parameters.real("faintest"),
            .largest = static_cast<double>(parameters.integer("largest")),
            .compactness = parameters.real("compactness")};

        // 1. to 6. The candidates and which of them are stars.
        detail::StarCandidates found = detail::find_star_candidates(input, settings, context);
        const detail::PlaneSize size = found.size;
        const std::size_t count = size.count();
        const std::size_t small_layers = found.small_layers;
        const std::size_t outer = found.outer;
        const double footprint_level = found.footprint_level;
        std::vector<float>& brightness = found.brightness;
        std::vector<float>& noise = found.noise;
        const std::vector<std::uint8_t>& usable = found.usable;
        std::vector<std::uint32_t>& labels = found.labels;
        const std::vector<detail::StarCandidate>& parts = found.parts;

        // 7. Halos, from the profile of each star along the rays.
        std::vector<std::pair<double, double>> directions;
        for (std::size_t k = 0; k < rays; ++k) {
            const double angle = 2.0 * pi * static_cast<double>(k) / static_cast<double>(rays);
            directions.emplace_back(std::cos(angle), std::sin(angle));
        }
        // The noise of one sample of b from that of D (white noise; starlet_noise_factor), and
        // of the median of the rays (1.2533 sigma / sqrt(n) for n Gaussian samples).
        double detail_factor = 0.0;
        for (std::size_t layer = 1; layer < small_layers; ++layer) {
            detail_factor +=
                detail::starlet_noise_factor(layer) * detail::starlet_noise_factor(layer);
        }
        const double profile_factor =
            1.2533 / (std::sqrt(static_cast<double>(rays)) * std::sqrt(detail_factor));
        std::vector<double> extent(parts.size(), 0.0);
        detail::parallel_for(
            parts.size(), 256, context.part(0.67, 0.72), [&](std::size_t begin, std::size_t end) {
                HaloScratch scratch;
                for (std::size_t p = begin; p < end; ++p) {
                    const detail::StarCandidate& part = parts[p];
                    if (!part.star) {
                        continue;
                    }
                    const double cx = part.shape.x / part.shape.n;
                    const double cy = part.shape.y / part.shape.n;
                    const double own = std::sqrt(static_cast<double>(part.area) / pi);
                    if (part.attached) {
                        extent[p] = own;
                        continue;
                    }
                    const double halo = halo_radius(
                        brightness, noise, usable, size, cx, cy,
                        footprint_level * profile_factor * std::sqrt(2.0),
                        static_cast<std::size_t>(std::ceil(own)), outer, directions, scratch);
                    extent[p] = std::clamp(halo, own, widest_halo * own);
                }
            });
        brightness = {};
        noise = {};

        // 8. The selected core: every star with its region and halo, grown by its growth
        // radius (disks stamped into the set; the union does not depend on the order).
        std::vector<std::uint8_t> in_set(count);
        bool any_star = false;
        for (std::size_t p = 1; p < parts.size(); ++p) {
            const detail::StarCandidate& part = parts[p];
            if (part.star && extent[p] > std::sqrt(static_cast<double>(part.area) / pi)) {
                stamp_disk(in_set, size, part.shape.x / part.shape.n, part.shape.y / part.shape.n,
                           (1.0 + growth) * extent[p]);
            }
        }
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const std::size_t i = y * size.width + x;
                const std::uint32_t label = labels[i];
                if (label == 0 || !parts[label].star) {
                    continue;
                }
                any_star = true;
                in_set[i] = 1;
                // Pixels on the edge of the region carry the growth.
                const bool edge = x == 0 || y == 0 || x + 1 == size.width || y + 1 == size.height ||
                                  labels[i - 1] != label || labels[i + 1] != label ||
                                  labels[i - size.width] != label ||
                                  labels[i + size.width] != label;
                if (edge && growth > 0.0) {
                    stamp_disk(in_set, size, static_cast<double>(x), static_cast<double>(y),
                               growth * extent[label]);
                }
            }
        }
        labels = {};
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }

        // Weights by the distance to the selected core.
        Image output = Image::uninitialized(input.width(), input.height(), 1);
        output.metadata() = input.metadata();
        const auto target = output.plane(0);
        if (!any_star) {
            std::fill(target.begin(), target.end(), invert ? 1.0F : 0.0F);
            context.report_progress(1.0);
            return output;
        }
        const detail::NearestPixels nearest =
            detail::nearest_set_pixels(in_set, size, context.part(0.74, 0.95));
        detail::parallel_for(count, samples_per_block, context.part(0.95, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     const double distance = std::sqrt(
                                         static_cast<double>(nearest.squared_distance[i]));
                                     double weight = 0.0;
                                     if (distance == 0.0) {
                                         weight = 1.0;
                                     } else if (distance < softness) {
                                         const double u = distance / softness;
                                         weight = 1.0 - u * u * (3.0 - 2.0 * u);
                                     }
                                     target[i] = static_cast<float>(invert ? 1.0 - weight : weight);
                                 }
                             });
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_star_selection() { return std::make_unique<StarSelection>(); }

} // namespace starbench::processes
