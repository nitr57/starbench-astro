// SPDX-License-Identifier: GPL-3.0-or-later

// reference_gradient_removal: removes from a plate-solved linear image what differs at large
// scales from a reference image of the same sky, so that large faint nebulae that the reference
// shows stay. docs/processes/reference_gradient_removal.md derives the method and states its
// limits.
//
// Method.
//
// 1. Overlap. A lattice of 33 x 33 points over the image goes to the sky by the image's
//    astrometric solution and into the reference by the reference's (starbench/
//    world_coordinates.h, its SIP distortion and parity included, so a mirrored reference with a
//    solution that says so needs nothing more). The share of the points that land inside the
//    reference is the coverage; below a quarter the process stops. The field ratio is the square
//    root of the ratio of the areas, w h p_R^2 / (W H p_T^2), with the pixel scales p.
//
// 2. The reference's own gradient. Optionally flattened first over its whole field by Gradient
//    Removal with a plane or a second-degree polynomial: where the image is a small part of the
//    reference, nebulae are a small part of the reference's cells and are rejected there.
//    Automatic removes a plane from an open image at a field ratio of 3 or more. It leaves
//    narrower references and survey maps as they are.
//
// 3. One working grid. The image's own pixel grid, every pixel of it f x f pixels of the image,
//    f = max(1, p_R / p_T, longer side / 1024): about the reference's pixel scale, so that the
//    finer image is averaged rather than the coarser reference sharpened. The image comes onto
//    it with the triangle kernel widened to f (an area average), the reference by its map
//    through the sky, interpolated with the triangle kernel widened to the ratio of the working
//    pixel to its own (sampling/interpolation.h); both are surface brightness.
//
// 4. Stars. The coarse plane of three scales of the multiscale median transform, radii 1, 2 and
//    4 (multiscale/median_transform.h; J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing
//    and Data Analysis: The Multiscale Approach", 1998, chapter 1), holds the structures wider
//    than about eight working pixels, as the large-scale layer of a multiscale median transform
//    does in the published description of the method by V. Peris (below); the plane less it is
//    the star layer. A pixel more than 3 noise widths above 0 in the star layer of either image,
//    and every pixel within 2 pixels of one, is left out of both, as is every pixel where either
//    has no value; the cells average the pixels that remain, the same pixels in both. A mean is
//    linear in the sky, as a median is not, so the faint stars that stay add their flux to both
//    images alike whatever their widths, and a gradient across a cell does not bias it. The
//    coarse plane itself is not used for the cells: a reference with wider stars keeps more of
//    them there than the image does. Halos wider than the mask remain; step 5 rejects their
//    cells. Sharpness: the median second moment of single bright stars in each star layer
//    (star_sharpness) gives sigma_T and sigma_R; the sharper plane is blurred for the fit by a
//    Gaussian of sigma_k^2 = |sigma_R^2 - sigma_T^2| (the matching kernel of Alard and Lupton,
//    below, in its simplest form), and the mask widened by 2 sigma_k, so that structures near the
//    size of a cell lose as much contrast to the cells around them in both.
//
// 5. The fit, per channel, on a grid of cells (8 working pixels across, 16 to 64 along the
//    longer side; cells of which less than a quarter of the pixels remain left out). The model of
//    the image's cells T is
//
//        T = B(x) R + S(x),
//
//    R the reference's cells, B its scale (a constant b, or with the vignetting part
//    B = beta_0 + beta_1 u + beta_2 v + beta_3 (u^2 + v^2 - 1/3), u and v from the centre in half
//    diagonals), S a smooth surface that holds the gradient, the sky levels of both and the
//    reference's offset. S is the Whittaker smoother of Gradient Removal's flexible surface
//    (processes/flexible_surface.h; P. H. C. Eilers, "A perfect smoother", Analytical Chemistry
//    75 (2003), 3631-3636), whose stiffness lambda = (s N / (2 pi))^4 makes the Gradient scale s
//    the size of the smallest structure that is taken for a gradient. With X_0 = R and
//    X_k = phi_k (R - m) for the terms that vary (m the median of R; vignetting dims the sky's
//    light, not the reference's level, and phi_k m, a surface of second degree, would otherwise
//    tie the gains to the curvature of the gradient), the penalised least-squares problem
//
//        min over beta and S of  sum w (T - sum beta_k X_k - S)^2 + lambda Q(S)
//
//    is solved exactly: for given beta, S = H (T - sum beta_k X_k) with the smoother's hat matrix
//    H = (W + lambda P)^-1 W, and what is left is the quadratic r^T M r in beta with M = W - W
//    (W + lambda P)^-1 W, whose minimum solves
//
//        sum_l [sum_i w_i (X_k,i (X_l - H X_l)_i - phi_k,i phi_l,i sigma_R,i^2 (1 - H_ii))] beta_l
//            = sum_i w_i X_k,i (T - H T)_i.
//
//    So the scale is the regression of the parts of T and R that the smoother does not take: the
//    structures smaller than the Gradient scale and larger than the stars, which the gradient
//    does not have. This is the profiled form of the joint fit of a scale and a smooth additive
//    term (C. Alard and R. H. Lupton, "A method for optimal image subtraction", ApJ 503 (1998),
//    325, fit a kernel with a smooth differential background jointly); fitting the scale on
//    band-passed maps, where an offset and a smooth term cannot enter, is the approach of M.-A.
//    Miville-Deschenes and G. Lagache, "IRIS: a new generation of IRAS maps", ApJS 157 (2005),
//    302-323, and of A. M. Meisner and D. P. Finkbeiner, ApJ 781 (2014), 5. The term in
//    sigma_R^2, the noise of the reference's cells, takes off what that noise adds to every
//    product of a regressor with itself, which would pull the scale towards 0 (errors in
//    variables; W. A. Fuller, "Measurement Error Models", 1987, section 1.1); sigma_R is the
//    noise of a reference pixel (1.4826 times the MAD of x - (left + right) / 2 along its rows,
//    divided by sqrt(3/2)) over the square root of the reference pixels a cell averages, and
//    the factor 1 - H_ii keeps only the part of that noise that the smoother leaves (H_ii from
//    probe vectors, see fit_channel). The cells are
//    then reweighted: a cell whose residual T - B R - S lies more than Tolerance robust widths
//    (1.4826 times the MAD of the residuals of the cells in use, at least 0.002 times the spread
//    of T from its 10th to its 90th percentile) from their median keeps only the weight 0.001
//    (star halos, saturated cores, a comet, a sky that differs), and the fit is repeated until the
//    weights no longer change (at most 20 fits). One factorisation of the smoother serves every
//    right-hand side of a round.
//
//    The scale's standard error is sigma sqrt(g^T A^-1 g) (A the matrix above, g the means of
//    the phi_k over the cells in use, sigma the residual width). Where the reference shows no
//    structure here, the scale does not matter as long as the error times the spread of R is
//    below the residual width; otherwise a scale with a relative error above 20 % or at or below
//    0 is replaced by the ratio of the header's flux factors (header_flux_factor), or the
//    process stops and asks for a given scale. A scale that lies more than three errors below 0
//    means the two images disagree. With the noise of the reference taken off, A need not be
//    positive definite; the error has no value then. Such a scale matters with the vignetting
//    part, and where the spread of R is above 4 times the noise of its cells: below, the
//    reference is even, and so is any multiple of it.
//
// 6. Same sky. On the working grid the removed parts of step 4 hold the stars of both images. A
//    pixel more than 5 noise widths above 0 is a star pixel; where both have at least 20, at least
//    a sixth of the image's star pixels must fall on or next to one of the reference's (share c),
//    and either three times as many as chance gives (share p, the part of the image that lies
//    on or next to a star of the reference) or, where the reference's stars are dense, at least
//    a third of the way from chance to all, (c - p) / (1 - p) >= 1/3; otherwise the process
//    stops: the solutions do not put the same sky on the same place (a wrong solution, a
//    mirrored image whose solution does not say so, another field).
//
// 7. The correction. L, the level kept, is the median of S over the cells in use. The correction
//    C = S - L is brought from the cells to a grid of nodes (natural cubic splines through the
//    cell centres; nodes from edge to edge, 3 per Gradient scale, 6 to 25 along the longer side),
//    rounded to float there, and from the nodes to every pixel by the same splines
//    (PixelSurface). Additive: out = in - C, the blend mode Subtract of the layer C
//    (document/blending.h), so that a correction layer gives the corrected image bit for bit, as
//    Gradient Removal's does. With the vignetting part: out = (in - S) / V + L, V = B / mean(B).
//    Only the smooth model touches the samples: no sample of the reference enters the result.
//
// Settling. The model at the nodes, the levels and the gains are written into the parameters
// (Model: Given), so that a history step and a process icon made of it correct without the
// reference. The text holds at most 25 x 25 values per channel, and fewer for images of many
// channels, so that it fits into a process icon (32000 characters).
//
// A survey as the reference (Reference: H-alpha all-sky map, starbench/sky_survey.h). Its cutout
// for the image's field, on the grid of the grid rule, takes the place of the open image, asked
// for through ExecutionContext::catalogue (the cache, the switch for online queries and the
// question of the star catalogue), and settled like it. Before the fetch the process refuses a
// colour image, an image whose header names another filter than the survey's (and cautions
// where it names none), and a field whose longer side spans fewer than 64 working pixels of half
// the survey's finest resolution (3.2 degrees for 6'), the rule of step 3. After it, it refuses
// a cutout with values for less than a quarter of the field, and a field too small for the
// coarsest resolution where the cutout shows only that (survey_resolution; 32 degrees for 1
// degree), and cautions where the field is partly so. Automatic takes the map as it is: the
// field ratio says nothing about it. The cutout's header states the resolution (BMAJ, BMIN),
// and a reference whose header does so is taken as a map without stars, far coarser than the
// image's: the working grid of step 3 keeps the image's pixels (up to most_working along the
// longer side) rather than the map's, where the image's stars would fill every pixel; step 4
// removes the image's stars with its coarse plane and blurs what is left by the stated
// resolution, takes the map's coarse plane alike, and leaves no star out of the cells; step 6
// is left out, there being no stars to compare. An open reference image whose header states a
// resolution is taken alike, so that the same data as an open image give the same model.
//
// Sources besides the papers above. The comparison at large scales after a multiscale median
// transform: V. Peris, "Multiscale Gradient Correction", PixInsight tutorial (Pleiades Astrophoto),
// 8 April 2020, https://pixinsight.com/tutorials/multiscale-gradient-correction/. The idea of
// bringing image and reference to one scale through their flux calibrations: posts by V. Peris of
// 30 November 2024 in "The New MultiscaleGradientCorrection Tool", PixInsight Forum,
// https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/;
// here the scale is fitted from the structures both images show, and the ratio of the flux factors
// is taken only where these do not fix it. The least coverage of a quarter of the field is a value
// taken from "Survey Reference Gradient Correction" of Seti Astro Suite Pro by Franklin Marek
// (GPL-3.0, src/setiastro/saspro/survey_gradient.py,
// https://github.com/setiastro/setiastrosuitepro), read for the study, which fits a polynomial and
// a reference scale jointly. No code of either is used. For the survey: D. P. Finkbeiner, "A
// Full-Sky H-alpha Template for Microwave Foreground Prediction", ApJS 146, 407 (2003), and J. E.
// Gaustad et al., "A Robotic Wide-Angle H-alpha Survey of the Southern Sky", PASP 113, 1326 (2001),
// section 2.2 (the [N II] lines within the filter).
// Read as well, nothing taken: V. Peris, J. Conejero et al., "The Multiscale All-Sky Reference
// Survey Project", 12 November 2023, https://pixinsight.com/doc/docs/MARS/MARS.html.
// Read as well, nothing taken: Pleiades Astrophoto, "MARS DR2", 21 June 2026,
// https://pixinsight.net/dev/index.php?articles/mars-dr2.18/.
// The survey cutouts and their projection are described by CDS, hips2fits,
// https://alasky.cds.unistra.fr/hips-image-services/hips2fits.

#include "document/blending.h"
#include "multiscale/median_transform.h"
#include "process/credits.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/background_cells.h"
#include "processes/flexible_surface.h"
#include "sampling/interpolation.h"
#include "text/number_text.h"

#include <starbench/channels.h>
#include <starbench/flux_scale.h>
#include <starbench/process.h>
#include <starbench/reference_gradient.h>
#include <starbench/sky_survey.h>
#include <starbench/star_catalogue.h>
#include <starbench/statistics.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <limits>
#include <locale>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

constexpr const char* label = "Gradient Removal by Reference";

/// Least share of the image that the reference must cover (step 1).
constexpr double least_coverage = 0.25;
/// Points of the lattice along each side for the coverage (step 1).
constexpr std::size_t coverage_points = 33;
/// The field ratio from which Automatic flattens the reference, and below which a caution says
/// that the reference's own gradient comes in (step 2).
constexpr double wide_ratio = 3.0;
/// Longest side of the working grid, and the least one (step 3).
constexpr std::size_t most_working = 1024;
constexpr std::size_t least_working = 64;
/// Working pixels per cell, and the cells along the longer side (step 5).
constexpr std::size_t pixels_per_cell = 8;
constexpr std::size_t least_cells = 16;
constexpr std::size_t most_cells = 64;
/// The scales of the median transform that remove the stars (step 4): radii 1, 2, 4.
constexpr std::size_t star_scales = 3;
/// Working memory of one scale of the median transform.
constexpr std::size_t median_scratch = std::size_t{64} << 20U;
/// Most fits per channel, and the weight of a rejected cell (step 5).
constexpr int most_rounds = 20;
constexpr double rejected_weight = 0.001;
/// Largest relative error of a fitted scale that counts as pinned (step 5).
constexpr double pinned_error = 0.2;
/// The largest spread of the reference's cells (the 10th to the 90th percentile), in widths of
/// their noise, that counts as an even reference (step 5). Normal noise alone gives 2.56.
constexpr double even_widths = 4.0;
/// The least residual width, as a share of the spread of the image's cells (step 5).
constexpr double least_width_share = 0.002;
/// Star pixels: noise widths, the least number, and the least share that coincides (step 6).
constexpr double star_widths = 5.0;
constexpr std::size_t least_star_pixels = 20;
constexpr double least_coincidence = 1.0 / 6.0;
/// The same sky: the share that coincides at least above_chance times the share chance gives,
/// or, where the reference's stars are dense, at least least_excess of the way from chance to
/// all of them (step 6).
constexpr double above_chance = 3.0;
constexpr double least_excess = 1.0 / 3.0;
/// Pixels this many noise widths above 0 in a star layer, and those within star_reach pixels of
/// them, take the coarse plane (step 4).
constexpr double star_mask_widths = 3.0;
constexpr int star_reach = 2;
/// Stars that measure the sharpness of an image (step 4): peaks this many noise widths above 0
/// in the star layer, the half width of the box of their moments, and the least number of them.
constexpr double sharpness_widths = 20.0;
constexpr int sharpness_reach = 3;
constexpr std::size_t least_sharpness_stars = 5;
/// Nodes of the settled surface along the longer side (step 7), and the longest text of the
/// model, which a process icon can hold.
constexpr std::size_t least_nodes = 6;
constexpr std::size_t most_nodes = 25;
constexpr std::size_t longest_model_text = 32000;
/// The longest text of a node's value (a float in its shortest form and a space), and of a
/// channel's line with its level and gains.
constexpr std::size_t longest_value_text = 16;
constexpr std::size_t longest_channel_text = 200;
/// Probe vectors for the diagonal of the smoother's hat matrix (step 5).
constexpr std::size_t noise_probes = 16;
/// Terms of the scale with the vignetting part: 1, two slopes and the square of the distance
/// from the centre (gain_basis).
constexpr std::size_t gain_terms = 4;
/// Rows per block of the correction loop.
constexpr std::size_t rows_per_block = 16;

namespace options {
constexpr const char* image = "image";
constexpr const char* fit = "fit";
constexpr const char* given = "given";
constexpr const char* matching = "matching";
constexpr const char* luminance = "luminance";
constexpr const char* automatic = "automatic";
constexpr const char* none = "none";
constexpr const char* plane = "plane";
constexpr const char* curved = "curved";
constexpr const char* corrected = "corrected";
constexpr const char* background = "background";
constexpr const char* correction = "correction";
} // namespace options

// --- Header flux factors ---

/// What one sample unit of a channel of an image stands for as a surface brightness, in janskys
/// per square arcsecond, from the flux calibration its header holds (read_flux_scale,
/// starbench/flux_scale.h): the channel's factor over the area of a pixel, at the pixel scale
/// of the image's solution, which is 1 for samples scaled to that unit. Nothing where the header
/// holds no calibration for an image of that many channels, or for a luminance (channel empty),
/// whose channels have factors of their own. The one function that reads a flux calibration.
std::optional<double> header_flux_factor(const ImageMetadata& metadata, std::size_t channels,
                                         std::optional<std::size_t> channel) {
    if (!channel) {
        return std::nullopt;
    }
    const std::optional<FluxScale> scale = read_flux_scale(metadata, channels);
    if (!scale || *channel >= scale->channels.size()) {
        return std::nullopt;
    }
    const double factor =
        scale->channels[*channel].factor() / (scale->pixel_scale * scale->pixel_scale);
    if (!std::isfinite(factor) || !(factor > 0.0)) {
        return std::nullopt;
    }
    return factor;
}

// --- Texts ---

std::string number_text(double value, int digits = 4) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(digits) << value;
    return stream.str();
}

std::string percent_text(double share) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(0) << 100.0 * share << " %";
    return stream.str();
}

std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return "the image";
    }
    if (channels == 3) {
        constexpr const char* colours[] = {"red", "green", "blue"};
        return std::string("the ") + colours[channel] + " channel";
    }
    return "channel " + std::to_string(channel + 1);
}

std::string capitalised(std::string text) {
    if (!text.empty() && text.front() >= 'a' && text.front() <= 'z') {
        text.front() = static_cast<char>(text.front() - 'a' + 'A');
    }
    return text;
}

/// The shortest text that reads back as the same float.
std::string float_text(float value) {
    std::array<char, 32> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return error == std::errc() ? std::string(buffer.data(), end) : std::string("0");
}

// --- The declaration ---

ProcessDeclaration declaration_of_process() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(reference_gradient_identifier);
    declaration.label = label;
    declaration.summary = "Removes the gradients of a plate-solved linear image by comparing it "
                          "with a reference image of the same sky, so that large faint nebulae "
                          "stay.";
    declaration.description =
        "Gradient Removal measures the background of the image alone, and no such model can "
        "tell a gradient from a faint nebula of the same size. A reference that shows the same "
        "sky without the gradients of this night settles it: what the image has at large scales "
        "and the reference has not is the gradient. The reference is any plate-solved image of "
        "the region: a wide-field frame of a short lens taken under the same or a darker sky, a "
        "stack from a darker site, or a survey image. It may differ in scale, rotation, "
        "resolution, depth, filter and level.\n"
        "\n"
        "How it works: both images are brought onto one coarse grid through their astrometric "
        "solutions, their stars are removed, and the reference is scaled to the image by the "
        "structures both show, nebulae and dust, at sizes between the stars and Gradient scale. "
        "A smooth surface then takes up what differs; it is the gradient, and only this surface "
        "is subtracted. Nothing of the reference, neither its noise nor its detail, comes into "
        "the image.\n"
        "\n"
        "Gradient scale is the size of the smallest structure taken for a gradient, in per cent "
        "of the image's longer side. A nebula larger than that stays as long as the reference "
        "shows it. The reference's own gradient is small over the image when the image is a "
        "small part of it: its field should be at least three times as wide. Reference "
        "gradient flattens the reference over its whole field first. Automatic does this from "
        "that ratio up for an open image and leaves a survey map as it is. Where bright "
        "nebulae fill much of the reference, a surface fitted to it "
        "takes part of their slope for a gradient, so choose As it is for a reference known to "
        "be flat. The console says the share of the image the reference covers, the "
        "ratio of the fields, the scale and level fitted in each channel, the largest "
        "correction and how well the two agree before and after it.\n"
        "\n"
        "The filter matters: the scale is fitted per channel, which matches a reference "
        "through another filter only where the nebulae have one colour. A grey reference for a "
        "colour image is used for every channel. Vignetting part also fits a scale that varies "
        "smoothly over the image, for flat frames that left a dimmer edge; the correction then "
        "subtracts and divides and cannot be kept as one layer.\n"
        "\n"
        "Both images need an astrometric solution (Plate Solve). The process stops with a "
        "message where the reference covers less than a quarter of the image, where the stars "
        "of the two do not lie on each other (another field, or an image mirrored or turned "
        "after it was solved), and where the structures do not fix the scale; then give it in "
        "Reference scale. When the step is applied, the fitted surface is written into it, so that "
        "undo, redo and a process icon made from the step correct without the reference; an icon "
        "made from the settings of the window fits again and needs it. Use it on the linear image, "
        "after cropping and before stretching.\n"
        "\n"
        "Reference: H-alpha all-sky map takes the map of D. P. Finkbeiner (2003) instead of an "
        "open image, for an H-alpha image of a wide field. It is fetched for the image's field "
        "from hips2fits at the CDS in Strasbourg: the request sends the field's centre, size and "
        "orientation, nothing else, under the switch and question of the star catalogue (Edit > "
        "Settings > Star Catalogue), and the answer is kept in its cache. The map resolves 6' "
        "where the surveys VTSS or SHASSA cover the sky and only about 1 degree where only WHAM "
        "does, so only structures larger than that are compared: the image's longer side must "
        "span at least 3.2 degrees, and 32 degrees where only WHAM covers it. The map shows "
        "H-alpha (with part of the [N II] lines where SHASSA covers the sky), without stars; it "
        "is no reference for a colour image, a luminance or another filter, whose light is "
        "mostly continuum.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it reads another image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    declaration.uses_images = true;
    declaration.settles_images = true;
    declaration.images_of_any_size = true;
    declaration.needs_solution = true;
    // The solutions in the headers place the reference.
    declaration.reads_metadata = true;
    // Reference: a survey fetches its cutout through the star catalogue's access; the model
    // fitted against it is settled, so that the step needs neither network nor cache again.
    declaration.uses_catalogue = true;
    declaration.settles_catalogue = true;
    declaration.credits = {detail::seti_astro_suite_pro_credit(
        CreditKind::defaults, "Survey Reference Gradient Correction", "least coverage")};
    std::vector<ChoiceOption> sources{
        {.identifier = options::image,
         .label = "Image",
         .help = "An image of the same sky: in the program an open image, on the command line "
                 "a file."}};
    for (const SkySurvey& survey : sky_surveys()) {
        sources.push_back({.identifier = std::string(survey.identifier),
                           .label = std::string(survey.label),
                           .help = "Fetched for the image's field from hips2fits at the CDS; "
                                   "for an image through the survey's filter."});
        for (Credit& credit : survey_credits(survey, "survey reference")) {
            declaration.credits.push_back(std::move(credit));
        }
    }

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "reference_source",
            .label = "Reference",
            .help = "What the image is compared with: another image of the same sky, or the "
                    "H-alpha all-sky map, fetched for the image's field (online, or from the "
                    "cache), for an H-alpha image of a field at least 3.2 degrees wide.",
            .kind = ChoiceParameter{.options = std::move(sources), .default_value = options::image},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "reference",
            .label = "Reference image",
            .help = "The image of the same sky without this night's gradients: in the program "
                    "the name of an open image, on the command line the path of a file. It "
                    "needs an astrometric solution and may have any size.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {"Wide field"},
                                  .names_image = true},
            .advanced = false,
            .used_when =
                ParameterCondition{.parameter = "reference_source", .options = {options::image}},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "reference_channel",
            .label = "Reference channel",
            .help = "Which channel of the reference each channel of the image is compared with: "
                    "the same channel (a grey reference for every channel, the luminance of a "
                    "colour reference for a grey image), the luminance, or one channel, such as "
                    "red for an H-alpha image.",
            .kind = ChoiceParameter{.options = {{.identifier = options::matching,
                                                 .label = "Matching",
                                                 .help = "The same channel, or what matches it."},
                                                {.identifier = options::luminance,
                                                 .label = "Luminance",
                                                 .help = "The luminance of a colour reference."},
                                                {.identifier = "red",
                                                 .label = "Red",
                                                 .help = "The red channel of a colour reference."},
                                                {.identifier = "green",
                                                 .label = "Green",
                                                 .help = "The green channel of a colour "
                                                         "reference."},
                                                {.identifier = "blue",
                                                 .label = "Blue",
                                                 .help = "The blue channel of a colour "
                                                         "reference."}},
                                    .default_value = options::matching},
            .advanced = false,
            .used_when =
                ParameterCondition{.parameter = "reference_source", .options = {options::image}},
        },
        ParameterDeclaration{
            .identifier = "gradient_scale",
            .label = "Gradient scale",
            .help = "The size of the smallest structure taken for a gradient, in per cent of the "
                    "longer side of the image. Smaller values follow a gradient more closely and "
                    "leave the scale fewer structures to be fitted on; larger structures of the "
                    "image stay where the reference shows them.",
            .kind = RealParameter{.default_value = 20.0,
                                  .minimum = 10.0,
                                  .maximum = 100.0,
                                  .step = 1.0,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "%",
                                  .decimals = 1},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "reference_gradient",
            .label = "Reference gradient",
            .help = "How to treat the reference's own gradient over its whole field. Automatic "
                    "removes a plane from an open reference at least three times as wide as the "
                    "image. It leaves narrower references and survey maps as they are.",
            .kind = ChoiceParameter{.options = {{.identifier = options::automatic,
                                                 .label = "Automatic",
                                                 .help = "Removes a plane only from a wide "
                                                         "enough open image. Leaves survey "
                                                         "maps as they are."},
                                                {.identifier = options::none,
                                                 .label = "As it is",
                                                 .help = "For a reference without a gradient, "
                                                         "or not much wider than the image."},
                                                {.identifier = options::plane,
                                                 .label = "Remove a plane",
                                                 .help = "A slope across the reference."},
                                                {.identifier = options::curved,
                                                 .label = "Remove a curved surface",
                                                 .help = "A second-degree surface, for a wide "
                                                         "reference with a light dome."}},
                                    .default_value = options::automatic},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "vignetting",
            .label = "Vignetting part",
            .help = "Off (the default): the gradient is added light, subtracted. On: the scale "
                    "may also vary smoothly over the image, for vignetting the flat frames left; "
                    "the image is divided by that variation too.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "Corrected image (the default); the fitted background model, to see what is "
                    "removed; or the correction layer, which the blend mode Subtract of a layer "
                    "above the image turns into the correction.",
            .kind = ChoiceParameter{.options = {{.identifier = options::corrected,
                                                 .label = "Corrected image",
                                                 .help = "The image with its gradients removed."},
                                                {.identifier = options::background,
                                                 .label = "Background model",
                                                 .help = "The fitted surface of every channel, "
                                                         "with the level kept."},
                                                {.identifier = options::correction,
                                                 .label = "Correction layer",
                                                 .help = "What is subtracted: the surface less "
                                                         "the level kept. Not with the "
                                                         "vignetting part."}},
                                    .default_value = options::corrected},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "reference_scale",
            .label = "Reference scale",
            .help = "Fit finds the scale between reference and image from the structures both "
                    "show, or from the flux factors in both headers where the structures do not "
                    "fix it. Given takes it from Given scales.",
            .kind = ChoiceParameter{.options = {{.identifier = options::fit,
                                                 .label = "Fit",
                                                 .help = "From the structures both images show."},
                                                {.identifier = options::given,
                                                 .label = "Given",
                                                 .help = "From Given scales."}},
                                    .default_value = options::fit},
            .advanced = true,
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "given_scales",
            .label = "Given scales",
            .help = "The scale of each channel, image over reference, separated by semicolons "
                    "(red; green; blue), or one for all.",
            .kind = TextParameter{.default_value = "1",
                                  .maximum_length = 200,
                                  .examples = {"0.8; 1; 1.3"}},
            .advanced = true,
            .used_when =
                ParameterCondition{.parameter = "reference_scale", .options = {options::given}},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "tolerance",
            .label = "Tolerance",
            .help = "How far, in robust widths, a cell may differ from the model and still be "
                    "fitted; cells beyond it, such as star halos, are left out.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 2.0,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "model",
            .label = "Model",
            .help = "Fit compares the image with the reference. Given takes the model from Given "
                    "model and reads no other image; every step stores its model in this form.",
            .kind = ChoiceParameter{.options = {{.identifier = options::fit,
                                                 .label = "Fit",
                                                 .help = "Fits the model against the reference."},
                                                {.identifier = options::given,
                                                 .label = "Given",
                                                 .help = "Uses the model in Given model; no "
                                                         "reference is needed."}},
                                    .default_value = options::fit},
            .advanced = true,
            .group = "Recorded Model",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "given_model",
            .label = "Given model",
            .help = "The fitted model as a step stores it: the size and the nodes on the first "
                    "line, then for each channel its level (and gains) and the correction at the "
                    "nodes.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = longest_model_text,
                                  .examples = {"model 64 48 2 2 1 additive\nchannel 0.05\n"
                                               "0.002 0.001 0.001 0"}},
            .advanced = true,
            .used_when = ParameterCondition{.parameter = "model", .options = {options::given}},
            .group = "Recorded Model",
            .of_image = true,
        },
    };
    return declaration;
}

// --- The settled model ---

/// The model as a step stores it (step 7).
struct SettledModel {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t nodes_x = 0;
    std::size_t nodes_y = 0;
    bool vignetting = false;
    struct Channel {
        double level = 0.0;
        /// The scale B / mean(B) in the terms of gain_basis (vignetting part only).
        std::array<double, gain_terms> gains{1.0, 0.0, 0.0, 0.0};
        /// C = S - L at the nodes, row after row.
        std::vector<float> correction;
    };
    std::vector<Channel> channels;
};

std::string model_text(const SettledModel& model) {
    std::string text = "model " + std::to_string(model.width) + " " + std::to_string(model.height) +
                       " " + std::to_string(model.nodes_x) + " " + std::to_string(model.nodes_y) +
                       " " + std::to_string(model.channels.size()) +
                       (model.vignetting ? " vignetting" : " additive");
    for (const SettledModel::Channel& channel : model.channels) {
        text += "\nchannel " + detail::shortest_real_text(channel.level);
        if (model.vignetting) {
            text += " gains";
            for (const double gain : channel.gains) {
                text += " " + detail::shortest_real_text(gain);
            }
        }
        text += "\n";
        for (std::size_t i = 0; i < channel.correction.size(); ++i) {
            text += (i == 0 ? "" : " ") + float_text(channel.correction[i]);
        }
    }
    return text;
}

std::vector<std::string_view> words_of(std::string_view line) {
    std::vector<std::string_view> words;
    std::size_t at = 0;
    while (at < line.size()) {
        const std::size_t start = line.find_first_not_of(" \t\r", at);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end = std::min(line.find_first_of(" \t\r", start), line.size());
        words.push_back(line.substr(start, end - start));
        at = end;
    }
    return words;
}

/// The model of a text, or the problem with it.
std::optional<SettledModel> parse_model(std::string_view text, std::string& problem) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        if (!words_of(text.substr(start, end - start)).empty()) {
            lines.push_back(text.substr(start, end - start));
        }
        start = end + 1;
    }
    const auto fail = [&](const std::string& what) {
        problem = "Given model: " + what +
                  " Apply the process with Model: Fit, which writes the model in this form.";
        return std::nullopt;
    };
    if (lines.empty()) {
        return fail("there is no model.");
    }
    const std::vector<std::string_view> head = words_of(lines[0]);
    const auto count = [](std::string_view word) -> std::optional<std::size_t> {
        const auto value = detail::parse_integer(word);
        if (!value || *value < 1 || *value > 1000000) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(*value);
    };
    if (head.size() != 7 || head[0] != "model" || !count(head[1]) || !count(head[2]) ||
        !count(head[3]) || !count(head[4]) || !count(head[5]) ||
        (head[6] != "additive" && head[6] != "vignetting")) {
        return fail("the first line must be \"model <width> <height> <nodes across> <nodes down> "
                    "<channels> additive\" (or vignetting).");
    }
    SettledModel model;
    model.width = *count(head[1]);
    model.height = *count(head[2]);
    model.nodes_x = *count(head[3]);
    model.nodes_y = *count(head[4]);
    const std::size_t channels = *count(head[5]);
    model.vignetting = head[6] == "vignetting";
    if (model.nodes_x < 2 || model.nodes_y < 2 || model.nodes_x > most_nodes ||
        model.nodes_y > most_nodes || channels > 64) {
        return fail("the nodes must be 2 to " + std::to_string(most_nodes) +
                    " along each side, and the channels at most 64.");
    }
    if (lines.size() != 1 + 2 * channels) {
        return fail("it needs two lines for each of its " + std::to_string(channels) +
                    " channels.");
    }
    const std::size_t nodes = model.nodes_x * model.nodes_y;
    for (std::size_t c = 0; c < channels; ++c) {
        const std::vector<std::string_view> line = words_of(lines[1 + 2 * c]);
        SettledModel::Channel channel;
        const std::size_t expected = model.vignetting ? 3 + gain_terms : 2;
        if (line.size() != expected || line[0] != "channel" ||
            (model.vignetting && line[2] != "gains")) {
            return fail("the line of channel " + std::to_string(c + 1) +
                        " must be \"channel <level>\"" +
                        (model.vignetting ? " followed by \"gains\" and 4 numbers." : "."));
        }
        const auto level = detail::parse_real(line[1]);
        if (!level) {
            return fail("the level of channel " + std::to_string(c + 1) + " is not a number.");
        }
        channel.level = *level;
        for (std::size_t k = 0; model.vignetting && k < gain_terms; ++k) {
            const auto gain = detail::parse_real(line[3 + k]);
            if (!gain) {
                return fail("a gain of channel " + std::to_string(c + 1) + " is not a number.");
            }
            channel.gains[k] = *gain;
        }
        const std::vector<std::string_view> values = words_of(lines[2 + 2 * c]);
        if (values.size() != nodes) {
            return fail("channel " + std::to_string(c + 1) + " needs " + std::to_string(nodes) +
                        " values at the nodes and has " + std::to_string(values.size()) + ".");
        }
        channel.correction.reserve(nodes);
        for (const std::string_view word : values) {
            const auto value = detail::parse_real(word);
            if (!value) {
                return fail("\"" + std::string(word) + "\" in channel " + std::to_string(c + 1) +
                            " is not a number.");
            }
            channel.correction.push_back(static_cast<float>(*value));
        }
        model.channels.push_back(std::move(channel));
    }
    return model;
}

/// The positions of count nodes from edge to edge of an extent of pixels.
std::vector<double> node_positions(std::size_t count, std::size_t extent) {
    std::vector<double> positions(count);
    for (std::size_t k = 0; k < count; ++k) {
        positions[k] =
            static_cast<double>(k) * static_cast<double>(extent) / static_cast<double>(count - 1);
    }
    return positions;
}

/// The terms of the scale at a pixel position of an image of the size: 1, u, v and u^2 + v^2 -
/// 1/3, with u and v the offsets from the centre in half diagonals, so that the last is the
/// square of the distance from the centre less its mean over the image. Vignetting falls off
/// with the distance from the optical axis; the slopes move its centre.
std::array<double, gain_terms> gain_basis(double x, double y, std::size_t width,
                                          std::size_t height) {
    const double half_diagonal =
        0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height));
    const double u = (x - 0.5 * static_cast<double>(width)) / half_diagonal;
    const double v = (y - 0.5 * static_cast<double>(height)) / half_diagonal;
    return {1.0, u, v, u * u + v * v - 1.0 / 3.0};
}

/// The least and the largest scale B / mean(B) over an image of the size, on a lattice of
/// 17 x 17 points from edge to edge.
std::pair<double, double> gain_range(const std::array<double, gain_terms>& gains, std::size_t width,
                                     std::size_t height) {
    double least = std::numeric_limits<double>::infinity();
    double most = -least;
    for (int j = 0; j <= 16; ++j) {
        for (int i = 0; i <= 16; ++i) {
            const auto basis = gain_basis(i / 16.0 * static_cast<double>(width),
                                          j / 16.0 * static_cast<double>(height), width, height);
            double gain = 0.0;
            for (std::size_t k = 0; k < gain_terms; ++k) {
                gain += gains[k] * basis[k];
            }
            least = std::min(least, gain);
            most = std::max(most, gain);
        }
    }
    return {least, most};
}

// --- The parts of the fit ---

/// The median of values (reordered); values must not be empty.
double median_of(std::vector<double>& values) {
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (n % 2 == 1) {
        return upper;
    }
    const double lower = *std::max_element(values.begin(), middle);
    return (lower + upper) * 0.5;
}

/// The value at a share (0 to 1) of the sorted values (reordered).
double quantile_of(std::vector<double>& values, double share) {
    const auto rank = static_cast<std::size_t>(share * static_cast<double>(values.size() - 1));
    const auto at = values.begin() + static_cast<std::ptrdiff_t>(rank);
    std::nth_element(values.begin(), at, values.end());
    return *at;
}

/// What the parameters ask of the fit.
struct FitOptions {
    /// The survey of Reference; null for an image.
    const SkySurvey* survey = nullptr;
    std::string reference;
    std::string reference_channel;
    double gradient_scale = 0.2;
    std::string reference_gradient;
    bool vignetting = false;
    std::optional<std::vector<double>> given_scales;
    double tolerance = 3.0;
};

std::optional<std::vector<double>> parse_scales(std::string_view text, std::string& problem) {
    std::vector<double> scales;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(';', start), text.size());
        const std::vector<std::string_view> words = words_of(text.substr(start, end - start));
        const auto value = words.size() == 1 ? detail::parse_real(words[0]) : std::nullopt;
        if (!value || !(*value > 0.0)) {
            problem = "Given scales: write one number above 0 per channel, separated by "
                      "semicolons, such as 0.8; 1; 1.3, or one for all.";
            return std::nullopt;
        }
        scales.push_back(*value);
        start = end + 1;
    }
    return scales;
}

FitOptions fit_options(const ParameterSet& parameters) {
    FitOptions options;
    options.survey = find_sky_survey(parameters.choice("reference_source"));
    options.reference = parameters.text("reference");
    options.reference_channel = parameters.choice("reference_channel");
    options.gradient_scale = parameters.real("gradient_scale") / 100.0;
    options.reference_gradient = parameters.choice("reference_gradient");
    options.vignetting = parameters.boolean("vignetting");
    options.tolerance = parameters.real("tolerance");
    if (parameters.choice("reference_scale") == options::given) {
        std::string problem;
        options.given_scales = parse_scales(parameters.text("given_scales"), problem);
    }
    return options;
}

/// The plane of the reference (or its luminance) for each channel of the image, and the channel
/// of the reference whose flux factor applies (none for a luminance).
struct ReferencePlanes {
    std::shared_ptr<const Image> image;
    std::vector<std::span<const float>> planes;
    std::vector<std::optional<std::size_t>> channels;
};

/// The problem with the channels of a reference for an image of image_channels channels.
std::optional<std::string> channels_problem(const std::string& choice, std::size_t image_channels,
                                            std::size_t reference_channels,
                                            const std::string& name) {
    const std::string reference = "The reference " + name + " has " +
                                  std::to_string(reference_channels) +
                                  (reference_channels == 1 ? " channel" : " channels");
    if (choice == options::matching) {
        if (reference_channels == 1 || reference_channels == image_channels ||
            (image_channels == 1 && reference_channels == 3)) {
            return std::nullopt;
        }
        return reference + " and the image " + std::to_string(image_channels) +
               ": choose one of its channels in Reference channel.";
    }
    if (choice == options::luminance) {
        if (reference_channels == 1 || reference_channels == 3) {
            return std::nullopt;
        }
        return reference + ", and only a colour reference of three has a luminance.";
    }
    if (reference_channels != 3) {
        return reference + ", so it has no " + choice + " channel: choose Matching.";
    }
    return std::nullopt;
}

// --- A survey as the reference ---

/// Why a survey is no reference for an image of so many channels (other than 1).
std::string survey_channels_problem(const SkySurvey& survey, std::size_t channels) {
    return std::string(label) + ": the " + std::string(survey.label) +
           " is a reference for an H-alpha image of one channel, and this image has " +
           std::to_string(channels) +
           " channels, whose light is mostly continuum, which the map does not show. Extract "
           "the H-alpha channel of a narrowband or dual-band image first, or choose an image as "
           "the reference.";
}

/// The name of a filter in a sentence.
std::string filter_text(ChannelFilter filter) {
    switch (filter) {
    case ChannelFilter::red:
        return "a red";
    case ChannelFilter::green:
        return "a green";
    case ChannelFilter::blue:
        return "a blue";
    case ChannelFilter::luminance:
        return "a luminance";
    case ChannelFilter::h_alpha:
        return "an H-alpha";
    case ChannelFilter::o_iii:
        return "an O III";
    case ChannelFilter::s_ii:
        return "an S II";
    case ChannelFilter::other:
        break;
    }
    return "another";
}

/// The reference the fit takes: an open image, or the cutout of a survey with what it states.
struct ReferenceInput {
    std::shared_ptr<const Image> image;
    std::shared_ptr<const OtherImageHeader> header;
    /// As the texts name it after "the reference ".
    std::string name;
    const SkySurvey* survey = nullptr;
};

/// The cutout of the survey for the image's field, after the refusals and cautions of what it
/// can be a reference for (docs/processes/reference_gradient_removal.md): one channel, through an
/// H-alpha filter where the header names one, a field wide enough for what the map resolves there,
/// the map's values over the field. Its header states the resolution (BMAJ, BMIN) that the fit
/// matches the image to.
ReferenceInput survey_reference(const Image& input, const WorldCoordinates& solution,
                                const SkySurvey& survey, const ExecutionContext& context) {
    const std::string map = "the " + std::string(survey.label);
    if (input.channels() != 1) {
        throw ProcessError(survey_channels_problem(survey, input.channels()));
    }
    if (const std::optional<ChannelFilter> filter = header_channel_filter(input.metadata())) {
        if (*filter != ChannelFilter::h_alpha) {
            throw ProcessError(std::string(label) + ": the image was taken through " +
                               filter_text(*filter) + " filter (FILTER), and " + map +
                               " shows H-alpha only; it is no reference for that light. Choose "
                               "an image through the same filter as the reference.");
        }
    } else {
        context.report_caution(std::string(label) +
                               ": the header names no H-alpha filter (FILTER); " + map +
                               " is a reference only for an H-alpha image, so check that this "
                               "is one.");
    }
    const std::array<double, 2> extent = field_extent(solution, input.width(), input.height());
    const double longer = std::max(extent[0], extent[1]);
    const double pixel = survey_pixel_scale(survey, longer);
    const auto longer_pixels = static_cast<double>(std::max(input.width(), input.height()));
    const double factor = std::max(
        {1.0, pixel / solution.pixel_scale(), longer_pixels / static_cast<double>(most_working)});
    const auto spanned = static_cast<std::size_t>(std::ceil(longer_pixels / factor));
    const auto least_field = [](double resolution) {
        return static_cast<double>(least_working) * resolution / 2.0 / 3600.0;
    };
    if (spanned < least_working) {
        throw ProcessError(
            std::string(label) + ": the image's field spans " + number_text(longer, 3) +
            " degrees along its longer side, and " + map + " resolves " +
            number_text(survey.finest / 60.0, 2) + "' at best: its samples of half that give " +
            std::to_string(spanned) + " of the " + std::to_string(least_working) +
            " working pixels needed to see gradients. It is a reference for fields of at least " +
            number_text(least_field(survey.finest), 2) +
            " degrees; for a smaller one choose an image as the reference.");
    }
    if (context.catalogue == nullptr) {
        throw ProcessError(std::string(label) + ": " + map +
                           " is fetched through the access of the star catalogue, and none was "
                           "given. Run it where the catalogue is opened for it: in the "
                           "program or with 'starbench-cli apply' (--cache, --offline).");
    }
    SurveyCutoutRequest request;
    try {
        request = survey_cutout_request(survey, solution, input.width(), input.height());
    } catch (const std::invalid_argument&) {
        throw ProcessError(std::string(label) +
                           ": the image's field is too wide for one cutout of " + map +
                           "; choose an image as the reference.");
    }
    QueryControl control;
    control.cancel = context.cancel;
    control.progress = [&context](std::string_view message) {
        context.report_message(std::string(label) + ": " + std::string(message));
    };
    SurveyCutout cutout;
    try {
        cutout = context.catalogue->survey_cutout(request, control);
    } catch (const CatalogueCancelled&) {
        throw ProcessCancelled();
    } catch (const CatalogueError& error) {
        throw ProcessError(std::string(label) + ": " + error.what());
    }

    // The map's values over the field.
    const std::span<const float> samples = cutout.image.plane(0);
    const auto finite = static_cast<std::size_t>(std::count_if(
        samples.begin(), samples.end(), [](float value) { return std::isfinite(value); }));
    const double share = static_cast<double>(finite) / static_cast<double>(samples.size());
    if (share < least_coverage) {
        throw ProcessError(std::string(label) + ": " + map + " has values for only " +
                           percent_text(share) +
                           " of the image's field, and at least a quarter is needed. Choose an "
                           "image as the reference.");
    }
    if (share < 0.99) {
        context.report_caution(std::string(label) + ": " + map + " has no values for " +
                               percent_text(1.0 - share) +
                               " of the image's field; there the model is continued smoothly "
                               "and may be off.");
    }

    // What the map resolves over the field.
    const SurveyResolution resolution = survey_resolution(cutout.image, survey, pixel);
    double beam = survey.finest;
    const std::string finest = number_text(survey.finest / 60.0, 2) + "'";
    const std::string coarsest = number_text(survey.coarsest / 3600.0, 2) + " degree";
    switch (resolution) {
    case SurveyResolution::coarsest:
        beam = survey.coarsest;
        if (longer < least_field(survey.coarsest)) {
            throw ProcessError(
                std::string(label) + ": " + map + " resolves only about " + coarsest +
                " over this field (" + std::string(survey.coarsest_where) +
                "), and a reference that coarse needs a field of at least " +
                number_text(least_field(survey.coarsest), 2) + " degrees; this one spans " +
                number_text(longer, 3) + ". Choose an image as the reference.");
        }
        context.report_message(std::string(label) + ": " + map + " resolves about " + coarsest +
                               " over this field (" + std::string(survey.coarsest_where) +
                               "); only structures larger than that are compared.");
        break;
    case SurveyResolution::mixed:
        context.report_caution(std::string(label) + ": " + map + " resolves " + finest +
                               " in part of this field and only about " + coarsest +
                               " in the rest (" + std::string(survey.coarsest_where) +
                               "); there only structures larger than that are compared, and "
                               "the border between the two can show in the model.");
        break;
    case SurveyResolution::finest:
        context.report_message(std::string(label) + ": " + map + " resolves about " + finest +
                               " over this field (" + std::string(survey.finest_where) +
                               "); only structures larger than that are compared.");
        break;
    case SurveyResolution::unknown:
        context.report_message(std::string(label) + ": " + map + " resolves " + finest + " " +
                               std::string(survey.finest_where) + " and about " + coarsest + " " +
                               std::string(survey.coarsest_where) +
                               "; at these samples it cannot be told which holds here, and "
                               "only structures larger than that are compared.");
        break;
    }
    Image image = std::move(cutout.image);
    write_beam(image.metadata(), beam);
    auto header = std::make_shared<OtherImageHeader>();
    header->metadata = image.metadata();
    header->width = image.width();
    header->height = image.height();
    header->channels = image.channels();
    return ReferenceInput{.image = std::make_shared<const Image>(std::move(image)),
                          .header = std::move(header),
                          .name = std::string(survey.label),
                          .survey = &survey};
}

ReferencePlanes reference_planes(std::shared_ptr<const Image> reference, const std::string& choice,
                                 std::size_t image_channels, const ExecutionContext& context) {
    ReferencePlanes result;
    const std::size_t channels = reference->channels();
    std::optional<std::size_t> one;
    bool luminance = false;
    if (choice == "red" || choice == "green" || choice == "blue") {
        one = choice == "red" ? 0 : (choice == "green" ? 1 : 2);
    } else if (channels == 1) {
        one = 0;
    } else if (choice == options::luminance || (image_channels == 1 && channels == 3)) {
        luminance = true;
    }
    if (luminance) {
        result.image = std::make_shared<const Image>(
            extract_luminance(*reference, "reference", LuminanceKind::luminance, context));
        result.planes.assign(image_channels, result.image->plane(0));
        result.channels.assign(image_channels, std::nullopt);
        return result;
    }
    result.image = std::move(reference);
    for (std::size_t c = 0; c < image_channels; ++c) {
        const std::size_t k = one ? *one : c;
        result.planes.push_back(result.image->plane(k));
        result.channels.emplace_back(k);
    }
    return result;
}

/// The working grid (step 3).
struct Working {
    std::size_t width = 0;
    std::size_t height = 0;
    /// Image pixels per working pixel.
    double factor = 1.0;
};

/// A plane of the working grid, NaN where nothing is known.
using Plane = std::vector<double>;

/// The image's plane on the working grid: the triangle kernel widened to the factor (step 3).
Plane working_plane(std::span<const float> plane, std::size_t width, std::size_t height,
                    const Working& working, const ExecutionContext& context) {
    std::vector<detail::Taps> columns(working.width);
    std::vector<detail::Taps> rows(working.height);
    const auto taps = [&](std::vector<detail::Taps>& list, std::size_t extent) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            detail::axis_taps(Interpolation::bilinear,
                              (static_cast<double>(i) + 0.5) * working.factor, working.factor,
                              extent, list[i]);
        }
    };
    taps(columns, width);
    taps(rows, height);
    Plane result(working.width * working.height);
    detail::parallel_for(working.height, 4, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t j = begin; j < end; ++j) {
            const auto y =
                std::min(height - 1,
                         static_cast<std::size_t>((static_cast<double>(j) + 0.5) * working.factor));
            for (std::size_t i = 0; i < working.width; ++i) {
                const auto x =
                    std::min(width - 1, static_cast<std::size_t>((static_cast<double>(i) + 0.5) *
                                                                 working.factor));
                result[j * working.width + i] = detail::interpolate_known<false>(
                    plane.data(), width, columns[i], rows[j], x, y);
            }
        }
    });
    return result;
}

/// Where each working pixel lies in the reference (NaN outside it), and the widening of the
/// kernel there.
struct ReferenceMap {
    std::vector<double> x;
    std::vector<double> y;
    double widen = 1.0;
};

ReferenceMap reference_map(const WorldCoordinates& image, const WorldCoordinates& reference,
                           std::size_t reference_width, std::size_t reference_height,
                           const Working& working, const ExecutionContext& context) {
    ReferenceMap map;
    const std::size_t count = working.width * working.height;
    map.x.assign(count, std::numeric_limits<double>::quiet_NaN());
    map.y.assign(count, std::numeric_limits<double>::quiet_NaN());
    map.widen = std::max(1.0, working.factor * image.pixel_scale() / reference.pixel_scale());
    detail::parallel_for(working.height, 4, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t j = begin; j < end; ++j) {
            for (std::size_t i = 0; i < working.width; ++i) {
                const PixelPosition at{(static_cast<double>(i) + 0.5) * working.factor,
                                       (static_cast<double>(j) + 0.5) * working.factor};
                const auto there = reference.sky_to_pixel(image.pixel_to_sky(at));
                if (there && there->x >= 0.0 && there->y >= 0.0 &&
                    there->x < static_cast<double>(reference_width) &&
                    there->y < static_cast<double>(reference_height)) {
                    map.x[j * working.width + i] = there->x;
                    map.y[j * working.width + i] = there->y;
                }
            }
        }
    });
    return map;
}

Plane mapped_plane(std::span<const float> plane, std::size_t width, std::size_t height,
                   const ReferenceMap& map, const Working& working,
                   const ExecutionContext& context) {
    Plane result(working.width * working.height, std::numeric_limits<double>::quiet_NaN());
    detail::parallel_for(working.height, 4, context, [&](std::size_t begin, std::size_t end) {
        detail::Taps columns;
        detail::Taps rows;
        for (std::size_t j = begin; j < end; ++j) {
            for (std::size_t i = 0; i < working.width; ++i) {
                const std::size_t at = j * working.width + i;
                if (std::isnan(map.x[at])) {
                    continue;
                }
                detail::axis_taps(Interpolation::bilinear, map.x[at], map.widen, width, columns);
                detail::axis_taps(Interpolation::bilinear, map.y[at], map.widen, height, rows);
                result[at] = detail::interpolate_known<false>(
                    plane.data(), width, columns, rows,
                    std::min(width - 1, static_cast<std::size_t>(map.x[at])),
                    std::min(height - 1, static_cast<std::size_t>(map.y[at])));
            }
        }
    });
    return result;
}

/// Step 4: the plane without its stars (the coarse plane of three scales of the median
/// transform).
Plane without_stars(const Plane& plane, const Working& working, const ExecutionContext& context) {
    Plane current = plane;
    Plane next(plane.size());
    const detail::PlaneSize size{working.width, working.height};
    for (std::size_t scale = 0; scale < star_scales; ++scale) {
        detail::median_scale(current, size, detail::median_scale_radius(scale), next,
                             median_scratch, context);
        std::swap(current, next);
    }
    return current;
}

/// The stars of both on the working grid (step 4): each plane less its coarse plane, NaN where
/// either has no value, and the noise of each (1.4826 times the MAD).
struct StarLayers {
    Plane image;
    Plane reference;
    double image_noise = 0.0;
    double reference_noise = 0.0;
};

/// 1.4826 times the MAD of the finite values; 0 for fewer than 16 of them.
double noise_of(const std::vector<double>& values) {
    std::vector<double> finite;
    for (const double value : values) {
        if (std::isfinite(value)) {
            finite.push_back(value);
        }
    }
    if (finite.size() < 16) {
        return 0.0;
    }
    const double median = median_of(finite);
    for (double& value : finite) {
        value = std::abs(value - median);
    }
    return mad_to_standard_deviation * median_of(finite);
}

StarLayers star_layers(const Plane& image, const Plane& image_smooth, const Plane& reference,
                       const Plane& reference_smooth) {
    const std::size_t count = image.size();
    StarLayers layers;
    layers.image.assign(count, std::numeric_limits<double>::quiet_NaN());
    layers.reference.assign(count, std::numeric_limits<double>::quiet_NaN());
    for (std::size_t i = 0; i < count; ++i) {
        if (std::isfinite(image[i]) && std::isfinite(reference[i])) {
            layers.image[i] = image[i] - image_smooth[i];
            layers.reference[i] = reference[i] - reference_smooth[i];
        }
    }
    layers.image_noise = noise_of(layers.image);
    layers.reference_noise = noise_of(layers.reference);
    return layers;
}

/// The pixels within radius pixels (a square) of a set pixel.
std::vector<char> widened(const std::vector<char>& set, const Working& working, int radius) {
    const auto w = static_cast<std::ptrdiff_t>(working.width);
    const auto h = static_cast<std::ptrdiff_t>(working.height);
    // Along the rows, then along the columns.
    std::vector<char> along_rows(set.size(), 0);
    for (std::ptrdiff_t y = 0; y < h; ++y) {
        for (std::ptrdiff_t x = 0; x < w; ++x) {
            if (set[static_cast<std::size_t>(y * w + x)] == 0) {
                continue;
            }
            for (std::ptrdiff_t xx = std::max<std::ptrdiff_t>(0, x - radius);
                 xx <= std::min<std::ptrdiff_t>(w - 1, x + radius); ++xx) {
                along_rows[static_cast<std::size_t>(y * w + xx)] = 1;
            }
        }
    }
    std::vector<char> result(set.size(), 0);
    for (std::ptrdiff_t y = 0; y < h; ++y) {
        for (std::ptrdiff_t x = 0; x < w; ++x) {
            if (along_rows[static_cast<std::size_t>(y * w + x)] == 0) {
                continue;
            }
            for (std::ptrdiff_t yy = std::max<std::ptrdiff_t>(0, y - radius);
                 yy <= std::min<std::ptrdiff_t>(h - 1, y + radius); ++yy) {
                result[static_cast<std::size_t>(yy * w + x)] = 1;
            }
        }
    }
    return result;
}

/// Step 4: the sharpness of an image on the working grid, as the median over its stars of the
/// second moment sigma^2 = sum v r^2 / (2 sum v) of the star layer v in a box of 7 x 7 pixels
/// around each peak (v below 0 counts as 0). A star counts where its peak lies at least
/// sharpness_widths noise widths above 0, is the largest value of its box, and the box holds no
/// pixel without a value and no other peak above half of it. Nothing where fewer than
/// least_sharpness_stars count.
std::optional<double> star_sharpness(const Plane& layer, double noise, const Working& working) {
    if (!(noise > 0.0)) {
        return std::nullopt;
    }
    const auto width = static_cast<std::ptrdiff_t>(working.width);
    const auto height = static_cast<std::ptrdiff_t>(working.height);
    const auto at = [&](std::ptrdiff_t x, std::ptrdiff_t y) {
        return layer[static_cast<std::size_t>(y * width + x)];
    };
    std::vector<double> moments;
    for (std::ptrdiff_t y = sharpness_reach; y + sharpness_reach < height; ++y) {
        for (std::ptrdiff_t x = sharpness_reach; x + sharpness_reach < width; ++x) {
            const double peak = at(x, y);
            if (!(peak > sharpness_widths * noise)) {
                continue;
            }
            bool alone = true;
            double sum = 0.0;
            double second = 0.0;
            for (std::ptrdiff_t dy = -sharpness_reach; dy <= sharpness_reach && alone; ++dy) {
                for (std::ptrdiff_t dx = -sharpness_reach; dx <= sharpness_reach; ++dx) {
                    const double value = at(x + dx, y + dy);
                    if (!std::isfinite(value) || value > peak ||
                        (value == peak && (dy < 0 || (dy == 0 && dx < 0)))) {
                        alone = false;
                        break;
                    }
                    // Another peak in the box: a local maximum above half of this one.
                    const bool inner = std::abs(dx) < sharpness_reach &&
                                       std::abs(dy) < sharpness_reach && (dx != 0 || dy != 0);
                    if (inner && value > 0.5 * peak) {
                        const double right = at(x + dx + 1, y + dy);
                        const double left = at(x + dx - 1, y + dy);
                        const double below = at(x + dx, y + dy + 1);
                        const double above = at(x + dx, y + dy - 1);
                        if (value >= right && value >= left && value >= below && value >= above) {
                            alone = false;
                            break;
                        }
                    }
                    const double v = std::max(value, 0.0);
                    sum += v;
                    second += v * static_cast<double>(dx * dx + dy * dy);
                }
            }
            if (alone && sum > 0.0) {
                moments.push_back(second / (2.0 * sum));
            }
        }
    }
    if (moments.size() < least_sharpness_stars) {
        return std::nullopt;
    }
    return median_of(moments);
}

/// A plane blurred by a Gaussian of standard deviation sigma (working pixels), along the rows
/// and then the columns, each sum normalised over the values it finds; NaN stays NaN.
Plane blurred(const Plane& plane, double sigma, const Working& working) {
    const int reach = static_cast<int>(std::ceil(3.0 * sigma));
    std::vector<double> kernel(static_cast<std::size_t>(2 * reach + 1));
    for (int k = -reach; k <= reach; ++k) {
        kernel[static_cast<std::size_t>(k + reach)] =
            std::exp(-0.5 * static_cast<double>(k * k) / (sigma * sigma));
    }
    const auto width = static_cast<std::ptrdiff_t>(working.width);
    const auto height = static_cast<std::ptrdiff_t>(working.height);
    const auto pass = [&](const Plane& in, bool along_rows) {
        Plane out(in.size(), std::numeric_limits<double>::quiet_NaN());
        for (std::ptrdiff_t y = 0; y < height; ++y) {
            for (std::ptrdiff_t x = 0; x < width; ++x) {
                const auto here = static_cast<std::size_t>(y * width + x);
                if (!std::isfinite(in[here])) {
                    continue;
                }
                double sum = 0.0;
                double weight = 0.0;
                for (int k = -reach; k <= reach; ++k) {
                    const std::ptrdiff_t xx = along_rows ? x + k : x;
                    const std::ptrdiff_t yy = along_rows ? y : y + k;
                    if (xx < 0 || yy < 0 || xx >= width || yy >= height) {
                        continue;
                    }
                    const double value = in[static_cast<std::size_t>(yy * width + xx)];
                    if (std::isfinite(value)) {
                        const double w = kernel[static_cast<std::size_t>(k + reach)];
                        sum += w * value;
                        weight += w;
                    }
                }
                out[here] = sum / weight;
            }
        }
        return out;
    };
    return pass(pass(plane, true), false);
}

/// Step 4: the two planes for the cells, each the plane itself, and NaN in both where either
/// has no value or within star_reach pixels of a star of either (star_mask_widths noise widths
/// above 0 in its star layer). The cells thus average the same pixels of both, and means of the
/// planes themselves are linear in the sky, as medians are not. A star is left out rather than
/// filled from the coarse plane: a reference with wider stars keeps more of them there than the
/// image does.
std::pair<Plane, Plane> planes_for_cells(const Plane& image, const Plane& reference,
                                         const StarLayers& layers, const Working& working,
                                         int reach) {
    std::vector<char> stars(image.size(), 0);
    for (std::size_t i = 0; i < image.size(); ++i) {
        stars[i] = static_cast<char>(
            (layers.image_noise > 0.0 && layers.image[i] > star_mask_widths * layers.image_noise) ||
            (layers.reference_noise > 0.0 &&
             layers.reference[i] > star_mask_widths * layers.reference_noise));
    }
    const std::vector<char> close = widened(stars, working, reach);
    std::pair<Plane, Plane> result{image, reference};
    for (std::size_t i = 0; i < image.size(); ++i) {
        if (close[i] != 0 || !std::isfinite(image[i]) || !std::isfinite(reference[i])) {
            result.first[i] = std::numeric_limits<double>::quiet_NaN();
            result.second[i] = std::numeric_limits<double>::quiet_NaN();
        }
    }
    return result;
}

/// The cells of a plane: the mean of the finite values of each cell, NaN where fewer than a
/// quarter of its pixels have one; and the noise of these means where it is known.
struct Cells {
    std::vector<double> means;
    /// The share of each cell's pixels that its mean averages.
    std::vector<double> shares;
    /// The noise of the mean of a whole cell; that of a cell is noise / sqrt(share).
    double noise = 0.0;
};

Cells cell_means(const Plane& plane, const detail::CellGrid& grid, const Working& working) {
    Cells cells;
    cells.means.assign(grid.cells(), std::numeric_limits<double>::quiet_NaN());
    cells.shares.assign(grid.cells(), 0.0);
    for (std::size_t row = 0; row < grid.rows(); ++row) {
        for (std::size_t column = 0; column < grid.columns(); ++column) {
            double sum = 0.0;
            std::size_t finite = 0;
            std::size_t pixels = 0;
            for (std::size_t y = grid.y_edges[row]; y < grid.y_edges[row + 1]; ++y) {
                for (std::size_t x = grid.x_edges[column]; x < grid.x_edges[column + 1]; ++x) {
                    const double value = plane[y * working.width + x];
                    ++pixels;
                    if (std::isfinite(value)) {
                        sum += value;
                        ++finite;
                    }
                }
            }
            if (finite > 0 && 4 * finite >= pixels) {
                cells.means[row * grid.columns() + column] = sum / static_cast<double>(finite);
                cells.shares[row * grid.columns() + column] =
                    static_cast<double>(finite) / static_cast<double>(pixels);
            }
        }
    }
    return cells;
}

/// The noise of a pixel of a plane of the reference, from the pixels the map reaches where the
/// cells keep them (kept finite: away from the stars): 1.4826 times the MAD of
/// x - (left + right) / 2 along the rows, divided by sqrt(3/2), which is the noise of a pixel
/// where it is white. Structure hardly moves the MAD.
double reference_pixel_noise(std::span<const float> plane, std::size_t width, std::size_t height,
                             const ReferenceMap& map, const Plane& kept) {
    std::vector<double> differences;
    differences.reserve(map.x.size());
    for (std::size_t i = 0; i < map.x.size(); ++i) {
        if (std::isnan(map.x[i]) || !std::isfinite(kept[i])) {
            continue;
        }
        const auto x = std::min(width - 1, static_cast<std::size_t>(map.x[i]));
        const auto y = std::min(height - 1, static_cast<std::size_t>(map.y[i]));
        if (x == 0 || x + 1 >= width) {
            continue;
        }
        const std::size_t at = y * width + x;
        const double difference =
            static_cast<double>(plane[at]) -
            0.5 * (static_cast<double>(plane[at - 1]) + static_cast<double>(plane[at + 1]));
        if (std::isfinite(difference)) {
            differences.push_back(difference);
        }
    }
    return noise_of(differences) / std::sqrt(1.5);
}

/// Step 6: whether the stars of the two lie on each other; the share of the image's star pixels
/// that do, and the share chance gives; nothing where either has too few star pixels.
struct Coincidence {
    double share = 0.0;
    double chance = 0.0;
};

std::optional<Coincidence> star_coincidence(const StarLayers& layers, const Working& working) {
    if (!(layers.image_noise > 0.0) || !(layers.reference_noise > 0.0)) {
        return std::nullopt;
    }
    const std::size_t count = layers.image.size();
    std::vector<char> in_image(count, 0);
    std::vector<char> in_reference(count, 0);
    std::size_t both = 0;
    std::size_t image_count = 0;
    std::size_t reference_count = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(layers.image[i])) {
            continue;
        }
        ++both;
        if (layers.image[i] > star_widths * layers.image_noise) {
            in_image[i] = 1;
            ++image_count;
        }
        if (layers.reference[i] > star_widths * layers.reference_noise) {
            in_reference[i] = 1;
            ++reference_count;
        }
    }
    if (image_count < least_star_pixels || reference_count < least_star_pixels) {
        return std::nullopt;
    }
    // The reference's star pixels widened by one pixel in every direction.
    const std::vector<char> close = widened(in_reference, working, 1);
    std::size_t close_count = 0;
    std::size_t hits = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (close[i] != 0 && std::isfinite(layers.image[i])) {
            ++close_count;
            if (in_image[i] != 0) {
                ++hits;
            }
        }
    }
    return Coincidence{.share = static_cast<double>(hits) / static_cast<double>(image_count),
                       .chance = static_cast<double>(close_count) /
                                 static_cast<double>(std::max<std::size_t>(1, both))};
}

/// Solves the small symmetric system a x = b (n x n, row after row) by elimination with
/// partial pivoting; nothing where the size of a pivot is not clearly above 0 against the
/// largest entry. A matrix that is not positive definite is solved too.
std::optional<std::vector<double>> solve_small(std::vector<double> a, std::vector<double> b) {
    const std::size_t n = b.size();
    double largest = 0.0;
    for (const double value : a) {
        largest = std::max(largest, std::abs(value));
    }
    if (!(largest > 0.0)) {
        return std::nullopt;
    }
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t pivot = k;
        for (std::size_t r = k + 1; r < n; ++r) {
            if (std::abs(a[r * n + k]) > std::abs(a[pivot * n + k])) {
                pivot = r;
            }
        }
        if (!(std::abs(a[pivot * n + k]) > 1e-12 * largest)) {
            return std::nullopt;
        }
        if (pivot != k) {
            for (std::size_t c = 0; c < n; ++c) {
                std::swap(a[k * n + c], a[pivot * n + c]);
            }
            std::swap(b[k], b[pivot]);
        }
        for (std::size_t r = k + 1; r < n; ++r) {
            const double factor = a[r * n + k] / a[k * n + k];
            for (std::size_t c = k; c < n; ++c) {
                a[r * n + c] -= factor * a[k * n + c];
            }
            b[r] -= factor * b[k];
        }
    }
    std::vector<double> x(n);
    for (std::size_t k = n; k-- > 0;) {
        double sum = b[k];
        for (std::size_t c = k + 1; c < n; ++c) {
            sum -= a[k * n + c] * x[c];
        }
        x[k] = sum / a[k * n + k];
    }
    return x;
}

/// Whether the small symmetric matrix a (n x n, row after row) is positive definite: whether it
/// has a Cholesky factor, each pivot clearly above 0 against the largest entry.
bool positive_definite(std::vector<double> a, std::size_t n) {
    double largest = 0.0;
    for (const double value : a) {
        largest = std::max(largest, std::abs(value));
    }
    for (std::size_t k = 0; k < n; ++k) {
        const double pivot = a[k * n + k];
        if (!(pivot > 1e-12 * largest)) {
            return false;
        }
        for (std::size_t r = k + 1; r < n; ++r) {
            const double factor = a[r * n + k] / pivot;
            for (std::size_t c = k; c < n; ++c) {
                a[r * n + c] -= factor * a[k * n + c];
            }
        }
    }
    return true;
}

/// The fit of one channel (step 5).
struct ChannelFit {
    /// The mean scale B over the cells in use, its standard error (0 where given, infinite where
    /// the cells do not fix the scale) and where it comes from.
    double scale = 1.0;
    double scale_error = 0.0;
    std::string scale_from;
    /// B / mean(B) in the terms of gain_basis, and the standard error of its last, the fall from
    /// the centre to the corners (vignetting part only).
    std::array<double, gain_terms> gains{1.0, 0.0, 0.0, 0.0};
    double fall_error = 0.0;
    double level = 0.0;
    /// S at every cell.
    std::vector<double> surface;
    std::size_t cells = 0;
    std::size_t rejected = 0;
    /// The width of the residuals T - B R - mean before the surface, and after it.
    double before = 0.0;
    double after = 0.0;
};

/// The cells' positions and the smoother's grid and stiffness.
struct CellLayout {
    detail::CellGrid grid;
    /// Cell centres in pixels of the image.
    std::vector<double> x;
    std::vector<double> y;
    detail::SurfaceGrid shape;
    double lambda = 0.0;
    /// The terms of gain_basis at every cell.
    std::vector<std::array<double, gain_terms>> basis;
};

CellLayout cell_layout(const Working& working, std::size_t width, std::size_t height,
                       double gradient_scale) {
    CellLayout layout;
    const std::size_t longer_working = std::max(working.width, working.height);
    const std::size_t across =
        std::clamp(longer_working / pixels_per_cell, least_cells, most_cells);
    layout.grid = detail::cell_grid(working.width, working.height, across);
    const auto centres = [&](const std::vector<std::size_t>& edges) {
        std::vector<double> result(edges.size() - 1);
        for (std::size_t i = 0; i < result.size(); ++i) {
            result[i] = 0.5 * static_cast<double>(edges[i] + edges[i + 1]) * working.factor;
        }
        return result;
    };
    layout.x = centres(layout.grid.x_edges);
    layout.y = centres(layout.grid.y_edges);
    // Lengths in cells of the longer side, as Gradient Removal's flexible surface measures them.
    const std::size_t longer_cells = std::max(layout.grid.columns(), layout.grid.rows());
    const double cell =
        static_cast<double>(std::max(width, height)) / static_cast<double>(longer_cells);
    layout.shape.x = layout.x;
    layout.shape.y = layout.y;
    for (double& position : layout.shape.x) {
        position /= cell;
    }
    for (double& position : layout.shape.y) {
        position /= cell;
    }
    const double root =
        gradient_scale * static_cast<double>(longer_cells) / (2.0 * std::numbers::pi);
    layout.lambda = root * root * root * root;
    for (std::size_t row = 0; row < layout.grid.rows(); ++row) {
        for (std::size_t column = 0; column < layout.grid.columns(); ++column) {
            layout.basis.push_back(gain_basis(layout.x[column], layout.y[row], width, height));
        }
    }
    return layout;
}

/// The fit of a channel from the cells of the image (t) and the reference (r), with the scale
/// given or fitted. Throws ProcessError where the cells do not fix it.
ChannelFit fit_channel(const Cells& image_cells, const Cells& reference_cells,
                       const CellLayout& layout, const FitOptions& options,
                       std::optional<double> given_scale, const std::string& name,
                       const ExecutionContext& context) {
    const std::vector<double>& t = image_cells.means;
    const std::vector<double>& r = reference_cells.means;
    const std::size_t n = t.size();
    const std::size_t terms = given_scale ? 0 : (options.vignetting ? gain_terms : 1);
    std::vector<double> weights(n, 0.0);
    std::vector<char> usable(n, 0);
    std::size_t usable_count = 0;
    double largest = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::isfinite(t[i]) && std::isfinite(r[i])) {
            usable[i] = 1;
            weights[i] = 1.0;
            ++usable_count;
            largest = std::max({largest, std::abs(t[i])});
        }
    }
    if (usable_count < std::max<std::size_t>(3 * terms, 8)) {
        throw ProcessError(std::string(label) + ": only " + std::to_string(usable_count) +
                           " cells of " + name +
                           " have values in both images, too few for a model. Check that the "
                           "reference covers the image.");
    }
    // The least residual width: a share of the spread of the image's cells, so that where both
    // are free of noise, differences far below every structure do not count as outliers.
    std::vector<double> spread;
    for (std::size_t i = 0; i < n; ++i) {
        if (usable[i] != 0) {
            spread.push_back(t[i]);
        }
    }
    const double high = quantile_of(spread, 0.9);
    const double low = quantile_of(spread, 0.1);
    const double floor =
        std::max({static_cast<double>(std::numeric_limits<float>::epsilon()) * largest,
                  least_width_share * (high - low), std::numeric_limits<double>::min()});
    // The noise of the reference's cells, whose square every product of a regressor with the
    // part of another that the smoother leaves holds besides the structure, times 1 - H_ii:
    // taken off, the scale is free of the bias towards 0 that noise in a regressor gives (errors
    // in variables; W. A. Fuller, "Measurement Error Models", 1987, section 1.1). The diagonal of
    // the hat matrix H comes from probe vectors z of random signs, H_ii ~ mean of z_i (H z)_i
    // (M. F. Hutchinson, Communications in Statistics - Simulation and Computation 19 (1990),
    // 433-450; C. Bekas, E. Kokiopoulou and Y. Saad, Applied Numerical Mathematics 57 (2007),
    // 1214-1229), smoothed with the other right-hand sides of each round. The signs come from a
    // fixed sequence, so the fit is the same at every run.
    const double noise_square = reference_cells.noise * reference_cells.noise;
    const std::size_t probes = terms > 0 && noise_square > 0.0 ? noise_probes : 0;
    std::vector<std::vector<double>> probe_vectors(probes, std::vector<double>(n, 0.0));
    for (std::size_t p = 0; p < probes; ++p) {
        for (std::size_t i = 0; i < n; ++i) {
            // splitmix64 (S. Vigna, public domain, https://prng.di.unimi.it/splitmix64.c) of the
            // index: one bit of a well mixed number.
            std::uint64_t z = static_cast<std::uint64_t>(p * n + i) + 0x9E3779B97F4A7C15ULL;
            z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
            z ^= z >> 31U;
            probe_vectors[p][i] = (z & 1U) != 0 ? 1.0 : -1.0;
        }
    }
    // The regressors X_k = phi_k R, and T less the given scale's part. The terms that vary over
    // the image multiply R less its median m: vignetting dims the light of the sky, not the
    // reference's level, and phi_k m, a smooth surface of second degree that the smoother does
    // not pass whole, would otherwise tie the gains to the curvature of the gradient. S then
    // holds - m sum_{k >= 1} beta_k phi_k, which is given back to it below.
    std::vector<double> usable_values;
    for (std::size_t i = 0; i < n; ++i) {
        if (usable[i] != 0) {
            usable_values.push_back(r[i]);
        }
    }
    const double middle = terms > 1 ? median_of(usable_values) : 0.0;
    std::vector<std::vector<double>> regressors(terms, std::vector<double>(n, 0.0));
    std::vector<double> target(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        if (usable[i] == 0) {
            continue;
        }
        target[i] = given_scale ? t[i] - *given_scale * r[i] : t[i];
        for (std::size_t k = 0; k < terms; ++k) {
            regressors[k][i] = layout.basis[i][k] * (k == 0 ? r[i] : r[i] - middle);
        }
    }

    ChannelFit fit;
    std::vector<double> beta(terms, 0.0);
    std::vector<double> residuals(n, 0.0);
    std::vector<double> scratch;
    std::vector<double> inverse_means;
    double fall_variance = 0.0;
    bool fixed = false;
    double sigma = floor;
    for (int round = 0; round < most_rounds; ++round) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        std::vector<std::span<const double>> list;
        list.emplace_back(target);
        for (const std::vector<double>& x : regressors) {
            list.emplace_back(x);
        }
        for (const std::vector<double>& z : probe_vectors) {
            list.emplace_back(z);
        }
        auto smoothed = detail::smooth_surfaces(list, weights, layout.shape, layout.lambda);
        if (!smoothed) {
            throw ProcessError(std::string(label) + ": the cells of " + name +
                               " that both images show lie on one line, so they do not fix a "
                               "surface. Check that the reference covers the image.");
        }
        const std::vector<double>& smooth_target = (*smoothed)[0];
        std::vector<double> means(terms, 0.0);
        double weight_sum = 0.0;
        if (terms > 0) {
            // The normal equations of the profiled problem (step 5).
            std::vector<double> a(terms * terms, 0.0);
            std::vector<double> b(terms, 0.0);
            for (std::size_t i = 0; i < n; ++i) {
                if (usable[i] == 0) {
                    continue;
                }
                const double w = weights[i];
                double diagonal = 0.0;
                for (std::size_t p = 0; p < probes; ++p) {
                    diagonal += probe_vectors[p][i] * (*smoothed)[1 + terms + p][i];
                }
                diagonal = std::clamp(
                    diagonal / static_cast<double>(std::max<std::size_t>(probes, 1)), 0.0, 1.0);
                const double noise_left =
                    noise_square / reference_cells.shares[i] * (1.0 - diagonal);
                for (std::size_t k = 0; k < terms; ++k) {
                    b[k] += w * regressors[k][i] * (target[i] - smooth_target[i]);
                    for (std::size_t l = 0; l < terms; ++l) {
                        a[k * terms + l] +=
                            w * (regressors[k][i] * (regressors[l][i] - (*smoothed)[1 + l][i]) -
                                 layout.basis[i][k] * layout.basis[i][l] * noise_left);
                    }
                }
                if (w == 1.0) {
                    weight_sum += 1.0;
                    for (std::size_t k = 0; k < terms; ++k) {
                        means[k] += layout.basis[i][k];
                    }
                }
            }
            for (std::size_t k = 0; k < terms; ++k) {
                means[k] /= std::max(weight_sum, 1.0);
                for (std::size_t l = 0; l < k; ++l) {
                    const double mean = 0.5 * (a[k * terms + l] + a[l * terms + k]);
                    a[k * terms + l] = mean;
                    a[l * terms + k] = mean;
                }
            }
            const auto solved = solve_small(a, b);
            if (!solved) {
                throw ProcessError(std::string(label) + ": the reference shows no structure in " +
                                   name + " between the stars and Gradient scale" +
                                   (options.vignetting
                                        ? " that is spread widely enough to fit the vignetting "
                                          "part; switch it off, or"
                                        : "; give the scale in Reference scale, or") +
                                   " raise Gradient scale.");
            }
            beta = *solved;
            fixed = positive_definite(a, terms);
            const auto inverse = solve_small(a, means);
            inverse_means = inverse ? *inverse : std::vector<double>(terms, 0.0);
            if (terms == gain_terms) {
                std::vector<double> last(terms, 0.0);
                last.back() = 1.0;
                const auto column = solve_small(a, last);
                fall_variance = column ? std::max(column->back(), 0.0) : 0.0;
            }
        }
        // S = H T - sum beta_k H X_k, by the linearity of the smoother.
        fit.surface.assign(n, 0.0);
        std::vector<double> scale_at(n, given_scale ? *given_scale : 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            double s = smooth_target[i];
            for (std::size_t k = 0; k < terms; ++k) {
                s -= beta[k] * (*smoothed)[1 + k][i];
                scale_at[i] += beta[k] * layout.basis[i][k];
            }
            for (std::size_t k = 1; k < terms; ++k) {
                s -= middle * beta[k] * layout.basis[i][k];
            }
            fit.surface[i] = s;
            residuals[i] = usable[i] != 0 ? t[i] - scale_at[i] * r[i] - s : 0.0;
        }
        scratch.clear();
        for (std::size_t i = 0; i < n; ++i) {
            if (usable[i] != 0 && weights[i] == 1.0) {
                scratch.push_back(residuals[i]);
            }
        }
        const double median = scratch.empty() ? 0.0 : median_of(scratch);
        for (double& value : scratch) {
            value = std::abs(value - median);
        }
        sigma = scratch.empty() ? floor
                                : std::max(mad_to_standard_deviation * median_of(scratch), floor);
        std::vector<double> next(n, 0.0);
        std::size_t kept = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (usable[i] != 0) {
                const bool fits = std::abs(residuals[i] - median) <= options.tolerance * sigma;
                next[i] = fits ? 1.0 : rejected_weight;
                kept += fits ? 1 : 0;
            }
        }
        // The scale: its mean over the cells in use and the standard error.
        if (terms > 0) {
            double mean_scale = 0.0;
            double variance = 0.0;
            for (std::size_t k = 0; k < terms; ++k) {
                mean_scale += beta[k] * means[k];
                variance += means[k] * inverse_means[k];
            }
            fit.scale = mean_scale;
            // With the noise of the reference taken off, the matrix need not be positive definite.
            // The variance has no meaning then: the cells do not fix the scale.
            fit.scale_error = fixed ? sigma * std::sqrt(std::max(variance, 0.0))
                                    : std::numeric_limits<double>::infinity();
            fit.scale_from = "the structures both images show";
        } else {
            fit.scale = *given_scale;
            fit.scale_error = 0.0;
        }
        if (next == weights || kept < std::max<std::size_t>(3 * terms, 8)) {
            break;
        }
        weights = std::move(next);
    }

    fit.cells = 0;
    fit.rejected = 0;
    scratch.clear();
    std::vector<double> before;
    double scale_sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (usable[i] == 0) {
            continue;
        }
        if (weights[i] == 1.0) {
            ++fit.cells;
            scratch.push_back(fit.surface[i]);
            double scale_here = given_scale ? *given_scale : 0.0;
            for (std::size_t k = 0; k < terms; ++k) {
                scale_here += beta[k] * layout.basis[i][k];
            }
            scale_sum += scale_here;
            before.push_back(t[i] - scale_here * r[i]);
        } else {
            ++fit.rejected;
        }
    }
    if (scratch.empty()) {
        throw ProcessError(std::string(label) + ": no cell of " + name +
                           " agrees with the model. Check that the reference shows the same sky.");
    }
    fit.level = median_of(scratch);
    // The widths before and after the surface, over the cells in use.
    const auto width_of = [&](std::vector<double> values) {
        const double median = median_of(values);
        for (double& value : values) {
            value = std::abs(value - median);
        }
        return mad_to_standard_deviation * median_of(values);
    };
    fit.before = width_of(before);
    fit.after = sigma;
    if (options.vignetting && terms == gain_terms) {
        const double mean = scale_sum / static_cast<double>(fit.cells);
        if (mean == 0.0 || !std::isfinite(mean)) {
            throw ProcessError(std::string(label) + ": the fitted mean scale of " + name +
                               " is zero or not finite, so the vignetting cannot be measured. "
                               "Switch Vignetting part off.");
        }
        for (std::size_t k = 0; k < gain_terms; ++k) {
            fit.gains[k] = beta[k] / mean;
        }
        fit.fall_error = sigma * std::sqrt(fall_variance) / std::abs(mean);
    }
    return fit;
}

/// The fitted scale of a channel with its error, for a message.
std::string scale_text(const ChannelFit& fit) {
    return number_text(fit.scale) + (std::isfinite(fit.scale_error)
                                         ? " +- " + number_text(fit.scale_error, 2)
                                         : std::string(", without a measurable error"));
}

/// The spread of the reference's cells in use (the 10th to the 90th percentile).
double reference_spread(const std::vector<double>& t, const std::vector<double>& r) {
    std::vector<double> values;
    for (std::size_t i = 0; i < r.size(); ++i) {
        if (std::isfinite(t[i]) && std::isfinite(r[i])) {
            values.push_back(r[i]);
        }
    }
    if (values.size() < 2) {
        return 0.0;
    }
    const double high = quantile_of(values, 0.9);
    const double low = quantile_of(values, 0.1);
    return high - low;
}

/// The nodes of the settled surface along the longer side for a Gradient scale (step 7): three
/// per Gradient scale.
std::size_t nodes_along(double gradient_scale) {
    const auto wanted = static_cast<std::size_t>(std::ceil(3.0 / gradient_scale)) + 1;
    return std::clamp(wanted, least_nodes, most_nodes);
}

/// C = S - L of the cells at the nodes, rounded to float.
std::vector<float> correction_at_nodes(const ChannelFit& fit, const CellLayout& layout,
                                       const std::vector<double>& node_x,
                                       const std::vector<double>& node_y) {
    const std::size_t columns = layout.x.size();
    const std::size_t rows = layout.y.size();
    // Along x for every row of cells, then along y for every column of nodes.
    std::vector<double> along(rows * node_x.size());
    for (std::size_t row = 0; row < rows; ++row) {
        const std::span<const double> values(&fit.surface[row * columns], columns);
        const detail::NaturalSpline spline(layout.x, values);
        for (std::size_t k = 0; k < node_x.size(); ++k) {
            along[row * node_x.size() + k] = spline(node_x[k]);
        }
    }
    std::vector<float> nodes(node_x.size() * node_y.size());
    std::vector<double> column(rows);
    for (std::size_t k = 0; k < node_x.size(); ++k) {
        for (std::size_t row = 0; row < rows; ++row) {
            column[row] = along[row * node_x.size() + k];
        }
        const detail::NaturalSpline spline(layout.y, column);
        for (std::size_t m = 0; m < node_y.size(); ++m) {
            nodes[m * node_x.size() + k] = static_cast<float>(spline(node_y[m]) - fit.level);
        }
    }
    return nodes;
}

/// What the run gives: the corrected image, the model, the correction layer.
enum class Output { corrected, model, correction };

Output output_of(const ParameterSet& parameters) {
    const std::string& result = parameters.choice("result");
    if (result == options::background) {
        return Output::model;
    }
    return result == options::correction ? Output::correction : Output::corrected;
}

/// Applies a settled model (step 7) to the input; the model image too where model is not null.
Image apply_model(const Image& input, const SettledModel& settled, Output output,
                  const ExecutionContext& context, Image* model) {
    const std::size_t width = input.width();
    const std::size_t height = input.height();
    const std::size_t channels = input.channels();
    const std::vector<double> node_x = node_positions(settled.nodes_x, width);
    const std::vector<double> node_y = node_positions(settled.nodes_y, height);
    std::vector<detail::PixelSurface> surfaces;
    for (const SettledModel::Channel& channel : settled.channels) {
        const std::vector<double> values(channel.correction.begin(), channel.correction.end());
        surfaces.emplace_back(node_x, node_y, values, width);
    }
    Image result = Image::uninitialized(width, height, channels);
    result.metadata() = input.metadata();
    std::vector<char> failed(height * channels, 0);
    detail::parallel_for(
        height * channels, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
            std::vector<double> correction(width);
            for (std::size_t index = begin; index < end; ++index) {
                const std::size_t c = index / height;
                const std::size_t y = index % height;
                const SettledModel::Channel& channel = settled.channels[c];
                surfaces[c].row(y, correction);
                const std::span<const float> source = input.plane(c).subspan(y * width, width);
                const std::span<float> target = result.plane(c).subspan(y * width, width);
                for (std::size_t x = 0; x < width; ++x) {
                    const double surface = correction[x] + channel.level;
                    if (model != nullptr) {
                        model->plane(c)[y * width + x] = detail::float_result(surface);
                    }
                    if (output == Output::model) {
                        target[x] = detail::float_result(surface);
                    } else if (output == Output::correction) {
                        target[x] = detail::float_result(correction[x]);
                    } else if (!settled.vignetting) {
                        // The layer C rounded once, as the correction layer gives it.
                        target[x] = detail::blend_sample(BlendMode::subtract, source[x],
                                                         detail::float_result(correction[x]));
                    } else {
                        const auto basis = gain_basis(static_cast<double>(x) + 0.5,
                                                      static_cast<double>(y) + 0.5, width, height);
                        double gain = 0.0;
                        for (std::size_t k = 0; k < gain_terms; ++k) {
                            gain += channel.gains[k] * basis[k];
                        }
                        if (!(gain > 0.0)) {
                            failed[index] = 1;
                        }
                        target[x] = detail::float_result(
                            (static_cast<double>(source[x]) - surface) / gain + channel.level);
                    }
                }
            }
        });
    if (std::find(failed.begin(), failed.end(), 1) != failed.end()) {
        throw ProcessError(std::string(label) +
                           ": the fitted vignetting reaches 0 or below in part of the image, so "
                           "the image cannot be divided by it. Switch Vignetting part off.");
    }
    return result;
}

class ReferenceGradientRemoval final : public Process {
  public:
    ReferenceGradientRemoval() : Process(declaration_of_process()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const bool given = parameters.choice("model") == options::given;
        if (given || !parameters.text("given_model").empty()) {
            std::string problem;
            const auto model = parse_model(parameters.text("given_model"), problem);
            if (!model) {
                return problem;
            }
            if (given && model->vignetting && output_of(parameters) == Output::correction) {
                return "The given model has a vignetting part, which one correction layer cannot "
                       "hold: choose Corrected image or Background model.";
            }
        }
        if (given) {
            return std::nullopt;
        }
        if (parameters.boolean("vignetting") && output_of(parameters) == Output::correction) {
            return "With the vignetting part the correction subtracts and divides, which one "
                   "correction layer cannot hold: choose Corrected image or Background model, or "
                   "switch Vignetting part off.";
        }
        if (parameters.choice("reference_scale") == options::given) {
            if (parameters.boolean("vignetting")) {
                return "A given scale is the same all over the image, and the vignetting part "
                       "fits one that varies: switch Vignetting part off, or let the scale be "
                       "fitted.";
            }
            std::string problem;
            if (!parse_scales(parameters.text("given_scales"), problem)) {
                return problem;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        if (parameters.choice("model") == options::given) {
            std::string problem;
            const auto model = parse_model(parameters.text("given_model"), problem);
            if (model->width != size.width || model->height != size.height ||
                model->channels.size() != size.channels) {
                return std::string(label) + ": the given model was fitted to an image of " +
                       std::to_string(model->width) + " x " + std::to_string(model->height) +
                       " pixels with " + std::to_string(model->channels.size()) +
                       " channel(s), and this one has " + std::to_string(size.width) + " x " +
                       std::to_string(size.height) + " with " + std::to_string(size.channels) + ".";
            }
            return std::nullopt;
        }
        if (const SkySurvey* survey = find_sky_survey(parameters.choice("reference_source"));
            survey != nullptr && size.channels != 1) {
            return survey_channels_problem(*survey, size.channels);
        }
        if (parameters.choice("reference_scale") == options::given) {
            std::string problem;
            const std::size_t count =
                parse_scales(parameters.text("given_scales"), problem)->size();
            if (count != 1 && count != size.channels) {
                return std::string(label) + ": Given scales holds " + std::to_string(count) +
                       " scales, and the image has " + std::to_string(size.channels) +
                       " channels. Give one per channel, or one for all.";
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string>
    check_read_image(const ParameterSet& parameters, const NamedImageSize& image,
                     const ImageSize& size) const override {
        if (const auto problem = channels_problem(parameters.choice("reference_channel"),
                                                  size.channels, image.size.channels, image.name)) {
            return std::string(label) + ": " + *problem;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        if (parameters.choice("model") == options::given ||
            parameters.choice("reference_source") != options::image) {
            return {};
        }
        return {parameters.text("reference")};
    }

    [[nodiscard]] bool asks_catalogue(const ParameterSet& parameters) const override {
        return parameters.choice("model") == options::fit &&
               parameters.choice("reference_source") != options::image;
    }

    [[nodiscard]] Settlement settle_with_catalogue(const Image& image,
                                                   const ParameterSet& parameters,
                                                   const ExecutionContext& context) const override {
        return settle_with_images(image, parameters, context);
    }

    [[nodiscard]] Settlement settle_with_images(const Image& image, const ParameterSet& parameters,
                                                const ExecutionContext& context) const override {
        const SettledModel model = fitted_model_of(image, parameters, context);
        ParameterSet settled = parameters;
        settled.set("model", std::string(options::given));
        settled.set("given_model", model_text(model));
        return Settlement{.parameters = std::move(settled), .metadata = std::nullopt};
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        if (const SkySurvey* survey = find_sky_survey(parameters.choice("reference_source"))) {
            return "against the " + std::string(survey->label);
        }
        const std::string& reference = parameters.text("reference");
        return reference.empty() ? std::string() : "against " + reference;
    }

    [[nodiscard]] std::optional<FittedModel>
    model_fitted(const ParameterSet& parameters) const override {
        if (output_of(parameters) != Output::corrected || vignetting_of(parameters)) {
            return std::nullopt;
        }
        FittedModel fitted{
            .name = "Background", .model = parameters, .correction = parameters, .divides = false};
        fitted.model.set("result", std::string(options::background));
        fitted.correction.set("result", std::string(options::correction));
        return fitted;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        return run(input, parameters, context, nullptr);
    }

    [[nodiscard]] Image compute_with_model(const Image& input, const ParameterSet& parameters,
                                           const ExecutionContext& context,
                                           Image& model) const override {
        model = Image::uninitialized(input.width(), input.height(), input.channels());
        model.metadata() = input.metadata();
        return run(input, parameters, context, &model);
    }

  private:
    static bool vignetting_of(const ParameterSet& parameters) {
        if (parameters.choice("model") == options::given) {
            std::string problem;
            const auto model = parse_model(parameters.text("given_model"), problem);
            return model && model->vignetting;
        }
        return parameters.boolean("vignetting");
    }

    Image run(const Image& input, const ParameterSet& parameters, const ExecutionContext& context,
              Image* model) const {
        if (parameters.choice("model") == options::given) {
            std::string problem;
            const auto settled = parse_model(parameters.text("given_model"), problem);
            return apply_model(input, *settled, output_of(parameters), context, model);
        }
        const SettledModel settled = fitted_model_of(input, parameters, context.part(0.0, 0.85));
        return apply_model(input, settled, output_of(parameters), context.part(0.85, 1.0), model);
    }

    /// Steps 1 to 7 up to the settled model, with the report to the context.
    static SettledModel fitted_model_of(const Image& input, const ParameterSet& parameters,
                                        const ExecutionContext& context) {
        const FitOptions options = fit_options(parameters);
        const SkySurvey* survey = options.survey;
        if (survey == nullptr && options.reference.empty()) {
            throw ProcessError(std::string(label) +
                               ": choose the reference image, an image of the same sky without "
                               "this night's gradients.");
        }
        const WorldCoordinatesReading own = read_world_coordinates(input.metadata());
        if (!own.solution) {
            throw ProcessError(std::string(label) + ": the image has no astrometric solution" +
                               (own.problem.empty() ? std::string() : " (" + own.problem + ")") +
                               ". Solve it with Plate Solve first.");
        }
        ReferenceInput chosen;
        if (survey != nullptr) {
            chosen = survey_reference(input, *own.solution, *survey, context);
        } else {
            if (!context.images) {
                throw ProcessError(std::string(label) + ": no images were given to read the "
                                                        "reference from.");
            }
            chosen.name = options.reference;
            chosen.image = context.images(chosen.name);
            if (chosen.image == nullptr) {
                throw ProcessError(std::string(label) + ": there is no image " + chosen.name +
                                   " to read.");
            }
            chosen.header = image_header_of(context, chosen.name);
        }
        const std::string& name = chosen.name;
        std::shared_ptr<const Image> reference = chosen.image;
        const std::shared_ptr<const OtherImageHeader> header = chosen.header;
        const WorldCoordinatesReading theirs = read_world_coordinates(header->metadata);
        if (!theirs.solution) {
            throw ProcessError(
                std::string(label) + ": the reference " + name + " has no astrometric solution" +
                (theirs.problem.empty() ? std::string() : " (" + theirs.problem + ")") +
                ". Solve it with Plate Solve first.");
        }
        if (const auto problem = channels_problem(options.reference_channel, input.channels(),
                                                  reference->channels(), name)) {
            throw ProcessError(std::string(label) + ": " + *problem);
        }
        for (const auto& [whose, reading] :
             {std::pair{std::string("the image"), &own}, std::pair{name, &theirs}}) {
            if (!reading->note.empty()) {
                context.report_caution(std::string(label) + ", solution of " + whose + ": " +
                                       reading->note + ".");
            }
        }
        const WorldCoordinates& image_solution = *own.solution;
        const WorldCoordinates& reference_solution = *theirs.solution;
        const std::size_t width = input.width();
        const std::size_t height = input.height();

        // Step 1: the coverage and the ratio of the fields.
        std::size_t inside = 0;
        for (std::size_t j = 0; j < coverage_points; ++j) {
            for (std::size_t i = 0; i < coverage_points; ++i) {
                const PixelPosition at{(static_cast<double>(i) + 0.5) * static_cast<double>(width) /
                                           static_cast<double>(coverage_points),
                                       (static_cast<double>(j) + 0.5) *
                                           static_cast<double>(height) /
                                           static_cast<double>(coverage_points)};
                const auto there = reference_solution.sky_to_pixel(image_solution.pixel_to_sky(at));
                if (there && there->x >= 0.0 && there->y >= 0.0 &&
                    there->x < static_cast<double>(reference->width()) &&
                    there->y < static_cast<double>(reference->height())) {
                    ++inside;
                }
            }
        }
        const double coverage =
            static_cast<double>(inside) / static_cast<double>(coverage_points * coverage_points);
        if (inside == 0) {
            throw ProcessError(std::string(label) + ": the reference " + name +
                               " does not overlap the image: by their astrometric solutions "
                               "they show different parts of the sky.");
        }
        if (coverage < least_coverage) {
            throw ProcessError(std::string(label) + ": the reference " + name + " covers only " +
                               percent_text(coverage) +
                               " of the image, and at least a quarter is needed. Choose a "
                               "reference that holds the image's field.");
        }
        const double image_scale = image_solution.pixel_scale();
        const double reference_scale = reference_solution.pixel_scale();
        const double ratio =
            std::sqrt(static_cast<double>(reference->width() * reference->height()) /
                      static_cast<double>(width * height)) *
            reference_scale / image_scale;
        std::string flattening = options.reference_gradient;
        if (flattening == options::automatic) {
            // A survey's map has no gradient of this night: Automatic takes it as it is.
            flattening = ratio >= wide_ratio && survey == nullptr ? options::plane : options::none;
        }
        if (survey != nullptr) {
            context.report_message(
                std::string(label) + ": the " + name + " covers the image's field in samples " +
                number_text(reference_scale / image_scale, 3) + " times as large as its pixels; " +
                (flattening == options::none
                     ? "it was taken as it is, its level tied to WHAM, which measures H-alpha "
                       "without the glow of the Earth's own hydrogen."
                 : flattening == options::plane ? "a plane was removed from it first."
                                                : "a curved surface was removed from it first."));
        } else {
            context.report_message(
                std::string(label) + ": the reference " + name + " covers " +
                percent_text(coverage) + " of the image, its field is " + number_text(ratio, 3) +
                " times as wide, its pixels " + number_text(reference_scale / image_scale, 3) +
                " times as large; " +
                (flattening == options::none    ? "its own gradient was left as it is."
                 : flattening == options::plane ? "a plane was removed from it first."
                                                : "a curved surface was removed from it first."));
        }
        if (coverage < 0.99) {
            context.report_caution(
                std::string(label) + ": the reference covers " + percent_text(coverage) +
                " of the image; beyond it the model is continued smoothly and may be off.");
        }
        if (ratio < wide_ratio && survey == nullptr) {
            context.report_caution(
                std::string(label) + ": the reference's field is only " + number_text(ratio, 3) +
                " times as wide as the image's, so its own gradient comes into the image at "
                "about 1/" +
                number_text(ratio, 2) + " of its size. A reference at least " +
                number_text(wide_ratio, 2) + " times as wide keeps that small.");
        }

        // Step 2: the reference's own gradient.
        if (flattening != options::none) {
            const Process* removal = find_process("gradient_removal");
            ParameterSet flat = removal->default_parameters();
            flat.set("model", std::string("polynomial"));
            flat.set("degree", std::int64_t{flattening == options::plane ? 1 : 2});
            Image copy = *reference;
            // Its own report would read as one of the image.
            ExecutionContext quiet = context.part(0.0, 0.15);
            quiet.messages = nullptr;
            quiet.cautions = nullptr;
            quiet.findings = nullptr;
            try {
                removal->apply(copy, flat, quiet);
            } catch (const ProcessCancelled&) {
                throw;
            } catch (const ProcessError& error) {
                throw ProcessError(std::string(label) +
                                   ": the reference's own gradient could "
                                   "not be removed: " +
                                   error.what() + " Choose Reference gradient: As it is.");
            }
            reference = std::make_shared<const Image>(std::move(copy));
        }
        const ReferencePlanes planes = reference_planes(reference, options.reference_channel,
                                                        input.channels(), context.part(0.15, 0.2));

        // The resolution the reference's header states, in arcseconds (BMAJ and BMIN; a survey's
        // cutout states its own). Such a reference is taken as a map without stars, far coarser
        // than the image's stars, which are told apart from the sky on the image's own grid.
        const std::optional<double> beam = read_beam(header->metadata);

        // Step 3: the working grid: the reference's pixels, or the image's for a map that states
        // its resolution, and no more than most_working along the longer side.
        Working working;
        const auto longer = static_cast<double>(std::max(width, height));
        const double coarser = std::max(1.0, reference_scale / image_scale);
        working.factor =
            std::max({1.0, beam ? 1.0 : coarser, longer / static_cast<double>(most_working)});
        working.width = std::max<std::size_t>(
            1, static_cast<std::size_t>(std::ceil(static_cast<double>(width) / working.factor)));
        working.height = std::max<std::size_t>(
            1, static_cast<std::size_t>(std::ceil(static_cast<double>(height) / working.factor)));
        // The reference's samples along the image's longer side, as the working grid spans them.
        const std::size_t spanned =
            beam ? static_cast<std::size_t>(std::ceil(
                       longer / std::max(coarser, longer / static_cast<double>(most_working))))
                 : std::max(working.width, working.height);
        if (spanned < least_working) {
            throw ProcessError(
                std::string(label) + ": the image spans only " + std::to_string(spanned) +
                " pixels of the reference " + name + " along its longer side, and at least " +
                std::to_string(least_working) +
                " are needed to see its gradients. Choose a reference of finer pixels.");
        }
        const ReferenceMap map =
            reference_map(image_solution, reference_solution, planes.image->width(),
                          planes.image->height(), working, context.part(0.2, 0.3));

        // Steps 3 and 4 for every channel, and the cells.
        const std::size_t channels = input.channels();
        const CellLayout layout = cell_layout(working, width, height, options.gradient_scale);
        std::vector<Cells> image_cells(channels);
        std::vector<Cells> reference_cells(channels);
        std::optional<Coincidence> coincidence;
        bool coincidence_measured = false;
        for (std::size_t c = 0; c < channels; ++c) {
            const double start =
                0.3 + 0.45 * static_cast<double>(c) / static_cast<double>(channels);
            const double step = 0.45 / static_cast<double>(channels);
            const ExecutionContext part = context.part(start, start + step);
            const Plane own_plane =
                working_plane(input.plane(c), width, height, working, part.part(0.0, 0.2));
            const Plane own_smooth = without_stars(own_plane, working, part.part(0.2, 0.5));
            const Plane their_plane =
                mapped_plane(planes.planes[c], planes.image->width(), planes.image->height(), map,
                             working, part.part(0.5, 0.7));
            if (beam) {
                // A map that states its resolution, such as a survey's without stars: the
                // image's stars go with the median transform on the image's grid, and what is
                // left is blurred by the beam itself (its width less the image's stars', which
                // are far narrower). The map has no stars to leave out, nor to confirm where it
                // lies (step 6), but goes through the same median transform, so that the
                // structures near the size of a star that the transform takes from the image
                // are taken from the map as well and do not lower the scale.
                const double kernel = *beam / 2.3548 / (working.factor * image_scale);
                if (c == 0) {
                    context.report_message(
                        std::string(label) + ": the reference's header states a resolution of " +
                        number_text(*beam / 60.0, 3) + "' (BMAJ), " +
                        number_text(2.3548 * kernel, 3) +
                        " working pixels (FWHM); the image, its stars removed, was blurred to it "
                        "for the fit.");
                }
                const Plane own_matched =
                    kernel > 0.25 ? blurred(own_smooth, kernel, working) : own_smooth;
                const Plane their_matched =
                    without_stars(their_plane, working, part.part(0.7, 1.0));
                const auto [own_cells, their_cells] =
                    planes_for_cells(own_matched, their_matched, StarLayers{}, working, 0);
                image_cells[c] = cell_means(own_cells, layout.grid, working);
                reference_cells[c] = cell_means(their_cells, layout.grid, working);
                const double reference_pixels =
                    static_cast<double>(working.width * working.height) /
                    static_cast<double>(layout.grid.cells()) *
                    std::pow(working.factor * image_scale / reference_scale, 2.0);
                reference_cells[c].noise =
                    reference_pixel_noise(planes.planes[c], planes.image->width(),
                                          planes.image->height(), map, their_cells) /
                    std::sqrt(std::max(reference_pixels, 1.0));
                continue;
            }
            const Plane their_smooth = without_stars(their_plane, working, part.part(0.7, 1.0));
            const StarLayers layers = star_layers(own_plane, own_smooth, their_plane, their_smooth);
            if (!coincidence_measured) {
                coincidence = star_coincidence(layers, working);
                coincidence_measured = true;
            }
            // The sharper of the two blurred to the sharpness of the other, so that structures
            // near the size of a cell lose as much of their contrast to the cells around them
            // in both (the kernel of C. Alard and R. H. Lupton, above, in its simplest form: a
            // Gaussian whose square width is the difference of those of the stars).
            const std::optional<double> own_sharpness =
                star_sharpness(layers.image, layers.image_noise, working);
            const std::optional<double> their_sharpness =
                star_sharpness(layers.reference, layers.reference_noise, working);
            double kernel = 0.0;
            bool blur_image = true;
            if (own_sharpness && their_sharpness) {
                kernel = std::sqrt(std::abs(*their_sharpness - *own_sharpness));
                blur_image = *their_sharpness > *own_sharpness;
            }
            if (c == 0) {
                context.report_message(
                    own_sharpness && their_sharpness
                        ? std::string(label) + ": the stars are " +
                              number_text(2.3548 * std::sqrt(*own_sharpness), 3) +
                              " working pixels wide in the image and " +
                              number_text(2.3548 * std::sqrt(*their_sharpness), 3) +
                              " in the reference (FWHM); the " +
                              (blur_image ? "image" : "reference") +
                              " was blurred to match for the fit."
                        : std::string(label) +
                              ": too few single stars to compare the sharpness of the two; "
                              "they are compared as they are.");
            }
            const bool blur = kernel > 0.25;
            const Plane own_matched =
                blur && blur_image ? blurred(own_plane, kernel, working) : own_plane;
            const Plane their_matched =
                blur && !blur_image ? blurred(their_plane, kernel, working) : their_plane;
            const int reach = star_reach + (blur ? static_cast<int>(std::ceil(2.0 * kernel)) : 0);
            const auto [own_cells, their_cells] =
                planes_for_cells(own_matched, their_matched, layers, working, reach);
            image_cells[c] = cell_means(own_cells, layout.grid, working);
            reference_cells[c] = cell_means(their_cells, layout.grid, working);
            // A cell's mean averages this many pixels of the reference, whose noise is
            // independent from pixel to pixel where it is white.
            const double reference_pixels =
                static_cast<double>(working.width * working.height) /
                static_cast<double>(layout.grid.cells()) *
                std::pow(working.factor * image_scale / reference_scale, 2.0);
            reference_cells[c].noise =
                reference_pixel_noise(planes.planes[c], planes.image->width(),
                                      planes.image->height(), map, their_cells) /
                std::sqrt(reference_pixels);
        }

        // Step 6: the same sky. A map that states its resolution, such as a survey's, has no
        // stars to compare: the astrometric solutions alone place it.
        if (survey != nullptr) {
            context.report_message(std::string(label) + ": the " + name +
                                   " has its stars removed, so they cannot confirm where it "
                                   "lies; the image's astrometric solution places it.");
        } else if (beam) {
            context.report_message(std::string(label) + ": the reference " + name +
                                   " states its resolution, as a map without stars does; its "
                                   "stars were not compared with the image's, and the "
                                   "astrometric solutions alone place it.");
        } else if (coincidence) {
            context.report_message(std::string(label) + ": " + percent_text(coincidence->share) +
                                   " of the image's star pixels lie on the reference's stars, "
                                   "against " +
                                   percent_text(coincidence->chance) + " by chance.");
            const double excess = (coincidence->share - coincidence->chance) /
                                  std::max(1.0 - coincidence->chance, 1e-12);
            if (coincidence->share < least_coincidence ||
                (coincidence->share < above_chance * coincidence->chance &&
                 excess < least_excess)) {
                throw ProcessError(
                    std::string(label) + ": the stars of the reference " + name +
                    " do not lie on the image's stars where the astrometric solutions put them (" +
                    percent_text(coincidence->share) + " of them, " +
                    percent_text(coincidence->chance) +
                    " by chance). The two show different skies, or one of them was mirrored, "
                    "turned or cropped after it was solved: solve it again.");
            }
        } else {
            context.report_caution(std::string(label) +
                                   ": too few stars stand out in the two images to confirm that "
                                   "they show the same sky; check the result.");
        }
        if (input.channels() == 3 && planes.image->channels() == 1) {
            context.report_caution(std::string(label) +
                                   ": one grey reference serves all three channels; where "
                                   "nebulae of different colours lie side by side, the "
                                   "differences of their colours are taken for gradient.");
        }

        // Step 5: the fit of every channel.
        SettledModel settled;
        settled.width = width;
        settled.height = height;
        settled.vignetting = options.vignetting;
        std::size_t along_longer = nodes_along(options.gradient_scale);
        const auto shorter_nodes = [&](std::size_t shorter, std::size_t longer_side) {
            return std::clamp<std::size_t>(
                static_cast<std::size_t>(std::llround(static_cast<double>(along_longer - 1) *
                                                      static_cast<double>(shorter) /
                                                      static_cast<double>(longer_side))) +
                    1,
                2, most_nodes);
        };
        // Fewer nodes where the text of every channel would not fit into the parameter.
        for (;;) {
            settled.nodes_x = width >= height ? along_longer : shorter_nodes(width, height);
            settled.nodes_y = height > width ? along_longer : shorter_nodes(height, width);
            const std::size_t length =
                channels * (longest_channel_text +
                            settled.nodes_x * settled.nodes_y * longest_value_text) +
                longest_channel_text;
            if (length <= longest_model_text || along_longer <= 2) {
                break;
            }
            --along_longer;
        }
        const std::vector<double> node_x = node_positions(settled.nodes_x, width);
        const std::vector<double> node_y = node_positions(settled.nodes_y, height);
        for (std::size_t c = 0; c < channels; ++c) {
            const std::string channel = channel_name(c, channels);
            std::optional<double> given;
            if (options.given_scales) {
                given = options.given_scales->size() == 1 ? options.given_scales->front()
                                                          : (*options.given_scales)[c];
            }
            ChannelFit fit = fit_channel(image_cells[c], reference_cells[c], layout, options, given,
                                         channel, context);
            if (given) {
                fit.scale_from = "Given scales";
            } else {
                // Whether the structures pin the scale, and what replaces it where they do not.
                const double spread =
                    reference_spread(image_cells[c].means, reference_cells[c].means);
                // Without an error the scale matters unless the reference shows no more than its
                // noise: any scale of an even picture is even. The vignetting part divides by it.
                const bool matters =
                    std::isfinite(fit.scale_error)
                        ? fit.scale_error * spread > fit.after
                        : options.vignetting || spread > even_widths * reference_cells[c].noise;
                const bool against = fit.scale + 3.0 * fit.scale_error < 0.0;
                const auto header_ratio = [&]() -> std::optional<double> {
                    const auto theirs_factor = header_flux_factor(
                        header->metadata, planes.image->channels(), planes.channels[c]);
                    const auto own_factor = header_flux_factor(input.metadata(), channels, c);
                    if (!theirs_factor || !own_factor) {
                        return std::nullopt;
                    }
                    return *theirs_factor / *own_factor;
                }();
                if (against && matters) {
                    throw ProcessError(
                        std::string(label) + ": the structures of " + channel +
                        " and of the reference " + name + " run against each other (a scale of " +
                        number_text(fit.scale) +
                        "): the two do not show the same sky where the solutions put them.");
                }
                if (matters &&
                    (!(fit.scale > 0.0) || fit.scale_error > pinned_error * std::abs(fit.scale))) {
                    if (!header_ratio || options.vignetting) {
                        // The vignetting part takes no scale that is the same all over the image.
                        const char* help =
                            options.vignetting
                                ? "with the vignetting part no other scale can take its place: "
                                  "raise Gradient scale, or switch Vignetting part off."
                            : survey != nullptr
                                ? "the map's rayleighs have no flux factor of the image to fall "
                                  "back on. Give the scale in Reference scale: Given, or raise "
                                  "Gradient scale."
                                : "the headers hold no flux factors. Give the scale in Reference "
                                  "scale: Given, or raise Gradient scale.";
                        throw ProcessError(
                            std::string(label) +
                            ": the structures that both images show do not fix the scale of " +
                            channel + " (" + scale_text(fit) + "), and " + help);
                    }
                    context.report_message(capitalised(channel) +
                                           ": the structures do not fix the scale (" +
                                           scale_text(fit) + "); the headers' flux factors give " +
                                           number_text(*header_ratio) + ".");
                    fit = fit_channel(image_cells[c], reference_cells[c], layout, options,
                                      *header_ratio, channel, context);
                    fit.scale_from = "the flux factors of the headers";
                } else if (header_ratio) {
                    context.report_message(capitalised(channel) +
                                           ": the headers' flux factors give a scale of " +
                                           number_text(*header_ratio) + ".");
                }
                if (!matters &&
                    (!(fit.scale > 0.0) || fit.scale_error > pinned_error * std::abs(fit.scale))) {
                    fit.scale_from = "the structures both images show, which the reference shows "
                                     "too faintly here for the scale to matter";
                }
            }
            SettledModel::Channel kept;
            kept.level = fit.level;
            kept.gains = fit.gains;
            kept.correction = correction_at_nodes(fit, layout, node_x, node_y);
            float largest = 0.0F;
            for (const float value : kept.correction) {
                largest = std::max(largest, std::abs(value));
            }
            std::string line = capitalised(channel) + ": scale " + number_text(fit.scale);
            if (!std::isfinite(fit.scale_error)) {
                line += " without a measurable error";
            } else if (fit.scale_error > 0.0) {
                line += " +- " + number_text(fit.scale_error, 2);
            }
            line += " from " + fit.scale_from + "; level " + number_text(fit.level) +
                    "; largest correction " + number_text(largest) + "; the two differ by " +
                    number_text(fit.before) + " before and " + number_text(fit.after) +
                    " after it (robust widths over " + std::to_string(fit.cells) + " cells, " +
                    std::to_string(fit.rejected) + " left out).";
            if (options.vignetting) {
                const auto [least, most] = gain_range(fit.gains, width, height);
                line += " Vignetting: the scale runs from " + number_text(least, 3) + " to " +
                        number_text(most, 3) + " times its mean over the image (+- " +
                        number_text(fit.fall_error, 2) + " from the centre to the corners).";
            }
            context.report_message(line);
            settled.channels.push_back(std::move(kept));
        }
        context.report_progress(1.0);
        return settled;
    }
};

} // namespace

std::unique_ptr<Process> make_reference_gradient_removal() {
    return std::make_unique<ReferenceGradientRemoval>();
}

} // namespace starbench::processes
