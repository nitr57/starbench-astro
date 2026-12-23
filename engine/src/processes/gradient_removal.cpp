// SPDX-License-Identifier: GPL-3.0-or-later

// gradient_removal: fits a smooth surface to the sky background of each channel and subtracts it
// (or divides by it), so that large-scale gradients from light pollution, moonlight or
// vignetting go.
//
// Method. Three steps, each from a published description:
//
// 1. Background samples on a grid. The image is divided into a grid of cells, about
//    samples_across of them along the longer side. The background level of a cell is the median
//    of its finite samples after iterative clipping at +-k noise widths around the median, the
//    noise width being 1.4826 times the median absolute deviation (MAD). This is the background
//    estimate in a mesh of E. Bertin and S. Arnouts, "SExtractor: Software for source
//    extraction", Astronomy and Astrophysics Supplement Series 117 (1996), 393-404, in its
//    section on background estimation (local background in a grid of meshes, each histogram
//    clipped iteratively around its median until convergence), with the MAD as the robust width
//    (P. J. Rousseeuw and C. Croux, cited in starbench/statistics.h). The clipping stops when no
//    sample is left out or the median moves by at most a thousandth of the noise width. Stars
//    inside a cell fall outside the clipping range; a cell in which less than half of the pixels
//    survive the clipping is dominated by something other than sky and is not used.
//
// 2. A low-order polynomial surface fitted to the cell levels by linear least squares, in double
//    precision. The basis is the product of Legendre polynomials P_i(u) P_j(v) with
//    i + j <= degree, in coordinates u, v scaled to -1 .. 1 across the image, which keeps the
//    least-squares problem well conditioned (the recurrence (n + 1) P_{n+1}(t) =
//    (2n + 1) t P_n(t) - n P_{n-1}(t) is formula 22.7.10 of M. Abramowitz and I. A. Stegun,
//    "Handbook of Mathematical Functions", 1964). The problem is solved by Householder QR
//    factorisation and back substitution (G. H. Golub and C. F. Van Loan, "Matrix
//    Computations", 4th ed., 2013, chapter 5: Householder reflections, the Householder QR
//    factorisation and the QR method for the full-rank least-squares problem), in one fixed
//    order of operations, so the result does not depend on the number of threads.
//
// 3. Rejection of cells that are not sky (nebulae, galaxies, bright star halos larger than a
//    cell): cells whose level is more than k robust widths from the median of all cell levels are
//    left out of the first fit; after each fit, cells whose residual is more than k widths
//    (1.4826 times the MAD of the residuals of the cells in use) from the median residual are left
//    out, and the fit is repeated until the set of cells no longer changes (at most max_rounds
//    fits), or until a further round would leave fewer than twice as many cells as the surface
//    has coefficients; then the last surface is kept. This is iterative kappa-sigma clipping of a
//    least-squares fit, as in step 1, applied to the residuals.
//
// The flexible surface (Model: Flexible surface) replaces steps 2 and 3 with a surface that is
// not bound to a polynomial, so that it can follow an off-centre light dome together with the
// remains of vignetting:
//
// 4. Grid. The cells of step 1, flexible_cells of them along the longer side, as close to square
//    as possible; their levels are measured exactly as in step 1. Cells without a level (no
//    finite sample, or less than half of the pixels left by the clipping) get weight 0.
//
// 5. Surface. The surface on the grid minimises sum w_i (y_i - z_i)^2 + lambda Q(z), with Q the
//    thin-plate energy in second divided differences at the cell centres (not always evenly
//    spaced, so that a plane costs nothing), mixed term included (processes/flexible_surface.h:
//    the two-dimensional Whittaker smoother of P. H. C. Eilers, "A perfect smoother",
//    Analytical Chemistry 75 (2003), 3631-3636, solved exactly by a band Cholesky factorisation in
//    double precision). Lengths are measured in cells of the longer side, and lambda =
//    (s N / (2 pi))^4 for the Stiffness s (a fraction of the longer side) and N cells along it:
//    a ripple of wavelength s N cells is followed with half its amplitude by a surface with all
//    weights 1 (the transfer function of a smoother of order 2 is 1 / (1 + lambda w^4)), longer
//    ones closely, shorter ones hardly. lambda towards 0 gives the cell levels, towards infinity
//    the least-squares plane.
//
// 6. Weights. The fit is made asymmetric by iterative reweighting, so that the surface passes
//    under nebulae, galaxies and star halos instead of through them: cells that stand above the
//    current surface keep only the small weight p = object_weight, all others weight 1, and the
//    surface is fitted again until the weights no longer change (at most max_flexible_rounds
//    fits). This is the asymmetric least squares of P. H. C. Eilers and H. F. M. Boelens,
//    "Baseline correction with asymmetric least squares smoothing" (2005), with three changes
//    that the tests on synthetic skies called for:
//    - In that method every cell above the surface gets the weight p, so the surface sinks to
//      the lower edge of the scatter of the cells: where the cell levels scatter normally about
//      the sky, by 2.4 times their scatter for p = 0.001, 1.2 times for p = 0.05 and 0.6 times
//      for p = 0.2 (the level z at which p E[(y - z)+] = E[(z - y)+]), and more where the
//      surface cannot follow the gradient exactly. That edge moves with the noise, which is
//      larger under a bright light dome, so the error is not even a constant. Here a cell counts as
//      standing above only when its local residual exceeds Tolerance times the scatter. The
//      scatter is 1.4826 times the median magnitude of the negative local residuals, with a
//      lower limit for quiet skies. Within that band cells normally weigh 1, as
//      in ordinary least squares, so the surface lies at the level of the sky itself; the
//      clipped median of step 1 is the cell statistic, since a mean takes in the stars.
//    - The local residual is the residual less its median over a window of about a quarter of the
//      stiffness (2k + 1 cells square, k = s N / 4, at least 2). An object
//      stands out from the cells around it, while a gradient that a stiff surface follows less
//      closely leaves residuals that change slowly. Without this, the top of a bright light dome
//      that the surface does not quite reach was taken for an object, the surface sank under it
//      and took more of it for an object in the next round.
//    - A cell next to one that stands out (left, right, above or below) is taken for an object
//      too if it also lies above its neighbourhood: the faint edge of a nebula is then not taken
//      for sky. A negative local residual of magnitude above twice Tolerance times the scatter
//      (borders without data that are 0, dark clouds) also gives the cell the weight p.
//    Applying the method to the sky background of astronomical images is an idea after VeraLux
//    Nox 1.0.1 by Riccardo Paterniti (GPL-3.0-or-later),
//    https://gitlab.com/free-astro/siril-scripts; no code of it was taken.
//
// 7. Interpolation. The surface is brought to every pixel by the natural cubic spline through
//    the cell centres along each row of cells, then along each column of pixels (a tensor
//    product: continuous with two continuous derivatives, so no grid shows, and planes come out
//    exactly), continued as a straight line beyond the outer cell centres.
//
// The surface S is then subtracted, out = in - (S - L), or divided out, out = in / (S / L), where
// L, the background level that is kept, is the median of the levels of the cells in use (0 when
// the level is not kept, which only subtraction allows); for the flexible surface the cells in use
// are those of weight 1. The correction C = S - L (or S / L) is computed in double precision and
// rounded once to a float sample, and out is the blend mode Subtract (or Divide) of in and C, by
// the very function that blends layers (document/blending.h): so a layer that holds C above the
// image, with that blend mode, makes the composite equal to out bit for bit, and the program can
// keep the correction as such a layer (FittedModel, Document::apply_keeping_model). With Result:
// Background model the output is S itself, rounded once; with Result: Correction layer it is C.
//
// 8. Check of the polynomial (GradientModelCheck in starbench/background_model_check.h), made
//    whenever the corrected image or the correction layer is the result, so also when the
//    correction is kept as a layer. A polynomial fitted to an image that a nebula fills for the
//    most part takes the nebula for background where the nebula covers more cells than the sky:
//    the rejection of step 3 then leaves out the sky between the bright parts instead of the
//    nebula. Such a model lies above the sky there, so the darkest cells lie well below it. The
//    depth is the median residual of the cells in use less the 5 % quantile of the residuals of
//    all cells with a level (detail::model_depth); the noise width is the median over the cells
//    of the noise width of the samples each kept after its clipping; the measuring scatter the
//    median over the cells of 1.2533 noise widths over the square root of those samples, the
//    standard error of a median. The check warns where the noise width is above 0, the model
//    spans at least 3 noise widths and 10 measuring scatters, and the depth is at least 0.4
//    noise widths and 5 measuring scatters (the floors keep a model of the measuring scatter of
//    small cells from warning). On synthetic frames (linear, quadratic and vignetting-like
//    gradients, nebulae filling 20 to 90 % of the frame, stars, noise and faint small structure)
//    this separated models that hold the nebula from those that do not for degrees 1 and 2; the
//    false warnings came where the degree is too low for the gradient, which gives the same sign.
//    The flexible surface passes under objects that stand above their surroundings by design and
//    holds a nebula that fills the frame smoothly, so the depth does not tell there; it is not
//    checked. The check reads the levels and the model only and changes no pixel.

#include "document/blending.h"
#include "process/credits.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/background_cells.h"
#include "processes/flexible_surface.h"
#include "text/number_text.h"

#include <starbench/background_model_check.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration gradient_removal_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "gradient_removal";
    declaration.label = "Gradient Removal";
    declaration.summary = "Removes smooth brightness gradients from the sky background, such as "
                          "light pollution towards the horizon or the remains of vignetting.";
    declaration.description =
        "Makes the sky background of a linear image even. Light pollution, moonlight and "
        "imperfect flat frames leave the background brighter on one side or in the corners; "
        "this process measures the background all over the image, fits a smooth surface to it "
        "and removes that surface, so that the background has the same level everywhere. Stars, "
        "galaxies and nebulae stay.\n"
        "\n"
        "Use it on the linear image, after cropping away the borders of the stack and before "
        "Neutral Background and stretching. Each colour channel is corrected on its own, so a "
        "gradient that has a different colour on each side goes too; the overall colour of the "
        "background stays (Neutral Background makes it grey).\n"
        "\n"
        "How it works: the image is divided into a grid of cells (Samples across sets how many "
        "along the longer side). In each cell the typical sky brightness is measured, leaving "
        "out stars and other pixels that stand out from the sky by more than Tolerance noise "
        "widths. A smooth surface (a polynomial of the chosen Degree) is fitted to these "
        "measurements; cells that lie on a galaxy or nebula stand out from the surface and are "
        "left out, and the surface is fitted again until no more cells are left out.\n"
        "\n"
        "Model chooses the kind of surface. A polynomial is stiff everywhere: it keeps large "
        "nebulae well but cannot follow a light dome to one side together with dark corners. "
        "The flexible surface bends wherever the background does, on a finer grid of 64 cells "
        "along the longer side; Stiffness sets the size of the smallest bumps it follows. Cells "
        "that stand above their surroundings are taken for objects and the surface passes "
        "under them. Like every model of the background alone it cannot tell a nebula from a "
        "gradient of the same size: what is larger than the stiffness is taken for background. "
        "Result: Background model shows the fitted surface instead of the corrected image, and "
        "Result: Correction layer what is subtracted from the image or divided out of it.\n"
        "\n"
        "Subtract removes gradients that add light, such as light pollution and moonlight; this "
        "is the usual choice. Divide removes gradients that dim the light, such as vignetting "
        "that the flat frames did not correct. Keep background level adds the former average "
        "background brightness back after subtracting, so that the image keeps its brightness; "
        "without it the background ends up around 0.\n"
        "\n"
        "The surface is smooth by design: it cannot follow, and so does not remove, anything "
        "smaller than a few grid cells. A large nebula that fills much of the frame can be taken "
        "for background; then lower the degree or Tolerance, or raise the stiffness. The "
        "polynomial warns after the step when the darkest cells of the grid lie well below it, "
        "the sign of such a nebula (or of a gradient it cannot follow), with the figures and "
        "what to try; the image is corrected all the same. Values are not clipped: pixels "
        "darker than the background can go below 0. Pixels without a value stay without a "
        "value and infinite values stay infinite; neither is measured. A channel without any "
        "finite value is left as it is. The process stops with a message, and leaves the image "
        "as it was, if too few cells look like sky to fix the surface (as in very small "
        "images), or if with Divide the surface reaches 0 or below.";
    declaration.credits = {detail::veralux_credit(CreditKind::idea, "VeraLux Nox")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it models the background of the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;

    const ParameterCondition when_polynomial{.parameter = "model", .options = {"polynomial"}};
    const ParameterCondition when_flexible{.parameter = "model", .options = {"flexible"}};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "model",
            .label = "Model",
            .help = "The kind of surface fitted to the background. Polynomial (the default) for "
                    "simple gradients and for images filled with nebulae; Flexible surface for "
                    "gradients that a polynomial cannot follow, such as a light dome to one side "
                    "together with darker corners.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "polynomial",
                                         .label = "Polynomial",
                                         .help = "A polynomial surface of the chosen Degree: "
                                                 "stiff all over the image."},
                            ChoiceOption{.identifier = "flexible",
                                         .label = "Flexible surface",
                                         .help = "A smooth surface that bends wherever the "
                                                 "background does, as far as Stiffness allows, "
                                                 "and passes under stars, galaxies and "
                                                 "nebulae."},
                        },
                    .default_value = "polynomial"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "sampling",
            .label = "Background sampling",
            .help = "Automatic measures the whole image and applies the result through any "
                    "enabled selection. Inside or Outside uses the selection only to measure "
                    "the sky and corrects the whole image. At least half the pixels of a cell "
                    "must belong to the sampling area. Automatic rejection remains active.",
            .kind =
                ChoiceParameter{
                    .options =
                        {ChoiceOption{.identifier = "automatic",
                                      .label = "Automatic",
                                      .help = "Measure the whole image."},
                         ChoiceOption{.identifier = "inside",
                                      .label = "Inside the selection",
                                      .help = "Select patches of clear sky to measure."},
                         ChoiceOption{
                             .identifier = "outside",
                             .label = "Outside the selection",
                             .help = "Select nebulae or galaxies to protect them from the fit."}},
                    .default_value = "automatic"},
            .advanced = false,
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "excluded_cells",
            .label = "Excluded sampling cells",
            .help = "Cells excluded on the sampling grid. Empty for none, otherwise columns "
                    "x rows, a colon and one digit per cell in row order (1 excludes, 0 leaves "
                    "automatic rejection in charge). Other grid sizes use relative positions.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 10016,
                                  .examples = {"2x2:0100"}},
            .advanced = true,
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "degree",
            .label = "Degree",
            .help = "How complex the removed gradient may be. 1 removes a plain slope from one "
                    "side to the other; 2 (the default) also a gentle curve, such as light "
                    "pollution near the horizon or a brighter middle; 3 to 6 more and more complex "
                    "shapes. Higher degrees follow the background more closely, but can also eat "
                    "into large faint nebulae. Only for the Polynomial model.",
            .kind = IntegerParameter{.default_value = 2,
                                     .minimum = 1,
                                     .maximum =
                                         static_cast<std::int64_t>(gradient_removal_highest_degree),
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = false,
            .used_when = when_polynomial,
        },
        ParameterDeclaration{
            .identifier = "stiffness",
            .label = "Stiffness",
            .help = "How stiff the flexible surface is: the size, in per cent of the longer side "
                    "of the image, of the smallest bumps and dips of the background that it "
                    "follows (with about half their height, less exactly near the edges of the "
                    "image; larger ones closely). 20 % (the default) follows a light dome and the "
                    "corners of vignetting. Raise it when nebulae lose their faint parts; lower it "
                    "when a gradient is left. At 100 % it follows only shapes about as large as "
                    "the image, such as vignetting. Only for the Flexible surface model.",
            .kind = RealParameter{.default_value = 20.0,
                                  .minimum = 2.0,
                                  .maximum = 100.0,
                                  .step = 1.0,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "%",
                                  .decimals = 1},
            .advanced = false,
            .used_when = when_flexible,
        },
        ParameterDeclaration{
            .identifier = "correction",
            .label = "Correction",
            .help = "Subtract for gradients that add light (light pollution, moonlight); Divide "
                    "for gradients that dim the light (vignetting).",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "subtract",
                                         .label = "Subtract",
                                         .help = "Subtracts the fitted background: for light "
                                                 "pollution, moonlight and sky glow."},
                            ChoiceOption{.identifier = "divide",
                                         .label = "Divide",
                                         .help = "Divides by the fitted background: for "
                                                 "vignetting and other dimming that the flat "
                                                 "frames did not correct."},
                        },
                    .default_value = "subtract"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "Corrected image (the default); the fitted background model itself, to see "
                    "what is removed; or the correction layer, which the blend mode Subtract (or "
                    "Divide) of a layer above the image turns into the correction.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "corrected",
                                         .label = "Corrected image",
                                         .help = "The image with the background gradient "
                                                 "removed."},
                            ChoiceOption{.identifier = "background",
                                         .label = "Background model",
                                         .help = "The fitted background surface of every "
                                                 "channel, in place of the image: what Subtract "
                                                 "or Divide takes away."},
                            ChoiceOption{.identifier = "correction",
                                         .label = "Correction layer",
                                         .help = "What is subtracted from the image (the "
                                                 "background less the kept level) or what it is "
                                                 "divided by (the background over the level), "
                                                 "in place of the image. Laid above the image as "
                                                 "a layer with the blend mode Subtract or Divide "
                                                 "it gives the corrected image exactly."},
                        },
                    .default_value = "corrected"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "samples_across",
            .label = "Samples across",
            .help = "Number of grid cells, each giving one background measurement, along the "
                    "longer side of the image. More cells avoid objects better and follow the "
                    "background more closely; fewer cells measure each point with less noise. "
                    "Must be at least twice the degree plus 2. Only for the Polynomial model "
                    "(the flexible surface always uses 64).",
            .kind = IntegerParameter{.default_value = 24,
                                     .minimum = 4,
                                     .maximum = 100,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = true,
            .used_when = when_polynomial,
        },
        ParameterDeclaration{
            .identifier = "tolerance",
            .label = "Tolerance",
            .help = "How far, in noise widths, a pixel may stand out from the sky in its cell, "
                    "and a cell from the fitted surface, and still count as background. Smaller "
                    "values leave out more stars, nebulae and galaxies; larger values keep more "
                    "cells, which helps when the gradient is strong and the field is empty.",
            // Below about 1.7 noise widths, repeated clipping of noise keeps narrowing the range
            // (each round measures a smaller spread than the last) until fewer than half of a
            // cell's pixels remain and the cell is dropped; 2 keeps a margin.
            .kind = RealParameter{.default_value = 2.5,
                                  .minimum = 2.0,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "keep_level",
            .label = "Keep background level",
            .help = "On: the average background brightness is kept, only its unevenness goes. "
                    "Off: the background ends up around 0 (only with Subtract; Divide always "
                    "keeps the level).",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
        },
    };
    return declaration;
}

/// Most fits of the surface.
constexpr int max_rounds = 10;

/// Share of the progress range taken by measuring the cells; the rest is the correction.
constexpr double measuring_share = 0.4;

/// Cells of the flexible surface along the longer side of the image (step 4). The tests on
/// synthetic skies of 1500 x 1000 pixels left about twice the error of the gradient with 24 or 32
/// cells than with 48 to 96, which differed little; finer cells also tell objects from sky in
/// smaller pieces.
constexpr std::size_t flexible_cells = 64;

/// The weight p of a cell taken for an object (step 6). Small enough that such cells hardly
/// pull, and above 0 so that every cell with a level takes part and the system stays definite.
constexpr double object_weight = 0.001;

/// Most fits of the flexible surface (step 6). The weights settle within a few rounds on the
/// synthetic skies; the limit only ends a rare exchange of a few cells back and forth.
constexpr int max_flexible_rounds = 20;

/// Cells this many times Tolerance below their surroundings are left out too (step 6).
constexpr double dark_factor = 2.0;

/// End of the progress range of fitting the flexible surfaces.
constexpr double flexible_fit_end = 0.6;

/// Rows (of all channels together) per block of the correction loop.
constexpr std::size_t rows_per_block = 16;

/// The standard error of the median of n samples is this many noise widths over the square root
/// of n (sqrt(pi / 2)).
constexpr double median_error = 1.2533;

/// What the process gives (the parameter Result).
enum class Output { corrected, model, correction };

Output output_of(const ParameterSet& parameters) {
    const std::string& result = parameters.choice("result");
    if (result == "background") {
        return Output::model;
    }
    return result == "correction" ? Output::correction : Output::corrected;
}

/// Where the correction of one pixel row goes: the output row, the row of the model when it is
/// kept, the row of the input, the level and the kind of correction.
struct RowTarget {
    std::span<const float> source;
    std::span<float> target;
    std::span<float> model; // empty when the model is not kept
    Output output = Output::corrected;
    bool divide = false;
    double level = 0.0;
};

/// The output, and the model if kept, at pixel x of a row for the surface value there. Returns
/// false where a surface to divide by is not above 0.
bool correct_pixel(const RowTarget& row, std::size_t x, double surface) {
    if (!row.model.empty()) {
        row.model[x] = detail::float_result(surface);
    }
    if (row.output == Output::model) {
        row.target[x] = detail::float_result(surface);
        return true;
    }
    // The correction layer C, rounded once, and the blend of the input with it (see the top of
    // this file).
    const float layer =
        detail::float_result(row.divide ? surface / row.level : surface - row.level);
    row.target[x] = row.output == Output::correction
                        ? layer
                        : detail::blend_sample(row.divide ? BlendMode::divide : BlendMode::subtract,
                                               row.source[x], layer);
    return !row.divide || surface > 0.0;
}

/// A channel without a background is left as it is; its model is the channel itself (as the
/// Result Background model gives it) and its correction layer changes nothing: 0 to subtract, 1
/// to divide by.
void leave_row(const RowTarget& row) {
    if (row.output == Output::correction) {
        std::fill(row.target.begin(), row.target.end(), row.divide ? 1.0F : 0.0F);
    } else {
        std::copy(row.source.begin(), row.source.end(), row.target.begin());
    }
    if (!row.model.empty()) {
        std::copy(row.source.begin(), row.source.end(), row.model.begin());
    }
}

/// Number of coefficients of a surface of the given degree: the pairs i, j with i + j <= degree.
std::size_t coefficient_count(std::size_t degree) { return (degree + 1) * (degree + 2) / 2; }

/// "the image" for one channel, "the red channel" and so on for RGB, otherwise "channel <n>".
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

/// The grid of cells (processes/background_cells.h).
using Grid = detail::CellGrid;

/// The median of values (reordered), exactly: the middle value, or the mean of the two middle
/// values for an even count. values must not be empty.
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

/// Median and MAD of values (values is left unchanged; scratch is used for the work).
struct Spread {
    double median = 0.0;
    double mad = 0.0;
};

Spread spread_of(const std::vector<double>& values, std::vector<double>& scratch) {
    scratch = values;
    const double median = median_of(scratch);
    for (std::size_t i = 0; i < values.size(); ++i) {
        scratch[i] = std::abs(values[i] - median);
    }
    return Spread{.median = median, .mad = median_of(scratch)};
}

/// Legendre polynomials P_0(t) .. P_degree(t) (Abramowitz and Stegun 22.7.10).
void legendre(double t, std::size_t degree, double* values) {
    values[0] = 1.0;
    if (degree >= 1) {
        values[1] = t;
    }
    for (std::size_t n = 1; n < degree; ++n) {
        const auto k = static_cast<double>(n);
        values[n + 1] = ((2.0 * k + 1.0) * t * values[n] - k * values[n - 1]) / (k + 1.0);
    }
}

/// The surface: coefficients c(i, j) of P_i(u) P_j(v) for i + j <= degree, in the order of
/// basis_index.
struct Surface {
    std::size_t degree = 0;
    std::vector<double> coefficients;
};

/// Position of the coefficient of P_i(u) P_j(v): by total degree i + j, then by falling i.
std::size_t basis_index(std::size_t i, std::size_t j) {
    const std::size_t total = i + j;
    return total * (total + 1) / 2 + j;
}

/// The coordinate of a pixel position (in pixel edges, 0 to extent) on the scale -1 to 1.
double scaled(double position, std::size_t extent) {
    return 2.0 * position / static_cast<double>(extent) - 1.0;
}

double evaluate(const Surface& surface, double u, double v) {
    std::vector<double> pu(surface.degree + 1);
    std::vector<double> pv(surface.degree + 1);
    legendre(u, surface.degree, pu.data());
    legendre(v, surface.degree, pv.data());
    double sum = 0.0;
    for (std::size_t total = 0; total <= surface.degree; ++total) {
        for (std::size_t j = 0; j <= total; ++j) {
            const std::size_t i = total - j;
            sum += surface.coefficients[basis_index(i, j)] * pu[i] * pv[j];
        }
    }
    return sum;
}

/// One background measurement: the centre of a cell on the -1 .. 1 scale and its level.
struct Point {
    double u = 0.0;
    double v = 0.0;
    double level = 0.0;
};

/// The least-squares surface through the points (step 2 at the top of this file), or nothing if
/// the points do not fix it (they lie on too few rows or columns).
std::optional<Surface> fit(const std::vector<Point>& points, std::size_t degree) {
    const std::size_t n = coefficient_count(degree);
    const std::size_t m = points.size();
    if (m < n) {
        return std::nullopt;
    }
    // The matrix A (m x n, column after column) and the right-hand side b.
    std::vector<double> a(m * n);
    std::vector<double> b(m);
    std::vector<double> pu(degree + 1);
    std::vector<double> pv(degree + 1);
    for (std::size_t r = 0; r < m; ++r) {
        legendre(points[r].u, degree, pu.data());
        legendre(points[r].v, degree, pv.data());
        for (std::size_t total = 0; total <= degree; ++total) {
            for (std::size_t j = 0; j <= total; ++j) {
                const std::size_t i = total - j;
                a[basis_index(i, j) * m + r] = pu[i] * pv[j];
            }
        }
        b[r] = points[r].level;
    }

    // Householder QR: a reflection turns column k into R(k, k) with zeros below the diagonal,
    // and the same reflection is applied to the columns after it and to b (Golub and Van Loan,
    // chapter 5).
    std::vector<double> diagonal(n);
    double largest_diagonal = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
        double* column = &a[k * m];
        double norm = 0.0;
        for (std::size_t r = k; r < m; ++r) {
            norm = std::hypot(norm, column[r]);
        }
        if (norm == 0.0) {
            return std::nullopt;
        }
        // The sign that avoids cancellation in column[k] - alpha.
        const double alpha = column[k] > 0.0 ? -norm : norm;
        column[k] -= alpha;
        // v = column[k..m); H = I - 2 v v^T / (v^T v), and v^T v = 2 norm (norm + |x_k|).
        double vv = 0.0;
        for (std::size_t r = k; r < m; ++r) {
            vv += column[r] * column[r];
        }
        const auto reflect = [&](double* target) {
            double dot = 0.0;
            for (std::size_t r = k; r < m; ++r) {
                dot += column[r] * target[r];
            }
            const double scale = 2.0 * dot / vv;
            for (std::size_t r = k; r < m; ++r) {
                target[r] -= scale * column[r];
            }
        };
        for (std::size_t c = k + 1; c < n; ++c) {
            reflect(&a[c * m]);
        }
        reflect(b.data());
        diagonal[k] = alpha;
        largest_diagonal = std::max(largest_diagonal, std::abs(alpha));
    }
    // A diagonal element that is tiny against the largest means that the columns are nearly
    // dependent: the points do not fix the surface.
    for (std::size_t k = 0; k < n; ++k) {
        if (!(std::abs(diagonal[k]) > 1e-10 * largest_diagonal)) {
            return std::nullopt;
        }
    }
    // Back substitution R x = Q^T b; R(k, c) for c > k is a[c * m + k].
    Surface surface{.degree = degree, .coefficients = std::vector<double>(n)};
    for (std::size_t k = n; k-- > 0;) {
        double sum = b[k];
        for (std::size_t c = k + 1; c < n; ++c) {
            sum -= a[c * m + k] * surface.coefficients[c];
        }
        surface.coefficients[k] = sum / diagonal[k];
    }
    return surface;
}

/// The fitted background of one channel and the level to keep, with the cells it was fitted to
/// (every cell with a level) and which of them the final fit used.
struct Background {
    Surface surface;
    double level = 0.0;
    std::vector<Point> cells;
    std::vector<char> used;
};

/// Steps 2 and 3 at the top of this file for one channel. levels holds the level of every cell
/// (NaN for cells not used). Throws ProcessError if too few cells are usable.
Background fit_background(const Grid& grid, const std::vector<double>& levels, std::size_t width,
                          std::size_t height, std::size_t degree, double tolerance,
                          const std::string& name) {
    std::vector<Point> candidates;
    for (std::size_t row = 0; row < grid.rows(); ++row) {
        for (std::size_t column = 0; column < grid.columns(); ++column) {
            const double level = levels[row * grid.columns() + column];
            if (std::isnan(level)) {
                continue;
            }
            const double x =
                0.5 * static_cast<double>(grid.x_edges[column] + grid.x_edges[column + 1]);
            const double y = 0.5 * static_cast<double>(grid.y_edges[row] + grid.y_edges[row + 1]);
            candidates.push_back(
                Point{.u = scaled(x, width), .v = scaled(y, height), .level = level});
        }
    }
    const std::size_t needed = 2 * coefficient_count(degree);
    const auto too_few = [&](std::size_t usable) {
        return ProcessError("Gradient Removal: only " + std::to_string(usable) + " of the " +
                            std::to_string(grid.cells()) + " grid cells of " + name +
                            " look like sky background, too few to fit a surface of degree " +
                            std::to_string(degree) + ", which needs at least " +
                            std::to_string(needed) +
                            ". Lower the degree, raise Samples across or Tolerance, or crop "
                            "away borders without data. Very small images cannot be corrected.");
    };
    if (candidates.size() < needed) {
        throw too_few(candidates.size());
    }

    std::vector<double> values;
    std::vector<double> scratch;
    values.reserve(candidates.size());
    for (const Point& point : candidates) {
        values.push_back(point.level);
    }
    // Differences below the precision of the samples carry no information; this floor keeps a
    // noiseless image (all residuals rounding errors) from rejecting cells at random.
    double largest_level = 0.0;
    for (const double value : values) {
        largest_level = std::max(largest_level, std::abs(value));
    }
    const double floor =
        std::max(static_cast<double>(std::numeric_limits<float>::epsilon()) * largest_level,
                 std::numeric_limits<double>::min());
    const auto limit = [&](double mad) {
        return tolerance * std::max(mad_to_standard_deviation * mad, floor);
    };

    // The first selection: cells near the median of all levels.
    std::vector<char> used(candidates.size(), 0);
    {
        const Spread spread = spread_of(values, scratch);
        const double allowed = limit(spread.mad);
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            used[i] = std::abs(candidates[i].level - spread.median) <= allowed ? 1 : 0;
        }
        // A strong gradient can leave too few cells near the median; then all are fitted first.
        if (static_cast<std::size_t>(std::count(used.begin(), used.end(), 1)) < needed) {
            std::fill(used.begin(), used.end(), 1);
        }
    }
    const auto selected = [&] {
        std::vector<Point> points;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (used[i] != 0) {
                points.push_back(candidates[i]);
            }
        }
        return points;
    };
    std::vector<Point> points = selected();
    std::optional<Surface> first = fit(points, degree);
    if (!first) {
        throw ProcessError("Gradient Removal: the background cells of " + name +
                           " lie on too few rows or columns of the grid to fit a surface of "
                           "degree " +
                           std::to_string(degree) + ". Lower the degree or raise Samples across.");
    }
    Surface surface = std::move(*first);
    for (int round = 1; round < max_rounds; ++round) {
        // Residuals of all candidates; their spread is measured over the cells in use.
        std::vector<double> residuals(candidates.size());
        values.clear();
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            residuals[i] =
                candidates[i].level - evaluate(surface, candidates[i].u, candidates[i].v);
            if (used[i] != 0) {
                values.push_back(residuals[i]);
            }
        }
        const Spread spread = spread_of(values, scratch);
        const double allowed = limit(spread.mad);
        std::vector<char> next(candidates.size());
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            next[i] = std::abs(residuals[i] - spread.median) <= allowed ? 1 : 0;
        }
        if (next == used) {
            break;
        }
        // Rejection stops, keeping the last surface, where it would leave too few cells or cells
        // that no longer fix the surface.
        if (static_cast<std::size_t>(std::count(next.begin(), next.end(), 1)) < needed) {
            break;
        }
        std::swap(used, next);
        std::vector<Point> next_points = selected();
        std::optional<Surface> next_surface = fit(next_points, degree);
        if (!next_surface) {
            std::swap(used, next);
            break;
        }
        points = std::move(next_points);
        surface = std::move(*next_surface);
    }

    values.clear();
    for (const Point& point : points) {
        values.push_back(point.level);
    }
    const double level = median_of(values);
    return Background{.surface = std::move(surface),
                      .level = level,
                      .cells = std::move(candidates),
                      .used = std::move(used)};
}

/// The flexible surface of one channel, ready for the interpolation to every pixel (step 7), and
/// the level to keep.
struct FlexibleBackground {
    double level = 0.0;
    std::optional<detail::PixelSurface> surface;
};

/// The centres of the cells along one side, in pixels.
std::vector<double> cell_centres(const std::vector<std::size_t>& cell_edges) {
    std::vector<double> centres(cell_edges.size() - 1);
    for (std::size_t i = 0; i < centres.size(); ++i) {
        centres[i] = 0.5 * static_cast<double>(cell_edges[i] + cell_edges[i + 1]);
    }
    return centres;
}

/// Steps 5 and 6 at the top of this file for one channel. levels holds the level of every cell
/// (NaN for cells without one). Throws ProcessError if the cells do not fix a surface, and
/// ProcessCancelled.
FlexibleBackground fit_flexible(const Grid& grid, const std::vector<double>& levels,
                                std::size_t width, std::size_t height, double stiffness,
                                double tolerance, const std::string& name,
                                const ExecutionContext& context, GradientSamples& samples) {
    const std::size_t columns = grid.columns();
    const std::size_t rows = grid.rows();
    const std::size_t n = grid.cells();
    std::vector<char> usable(n, 0);
    std::vector<double> values(n, 0.0);
    std::vector<double> weights(n, 0.0);
    double largest_level = 0.0;
    std::size_t usable_count = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isnan(levels[i])) {
            usable[i] = 1;
            values[i] = levels[i];
            weights[i] = 1.0;
            largest_level = std::max(largest_level, std::abs(levels[i]));
            ++usable_count;
        }
    }
    const auto too_few = [&] {
        return ProcessError("Gradient Removal: only " + std::to_string(usable_count) + " of the " +
                            std::to_string(n) + " grid cells of " + name +
                            " look like sky background, too few to fit a flexible surface, which "
                            "needs at least 3 that do not lie on one line. Raise Tolerance, or "
                            "crop away borders without data. Very small images cannot be "
                            "corrected.");
    };
    if (usable_count < 3) {
        throw too_few();
    }

    // Lengths in cells of the longer side (step 5).
    const std::size_t longer_cells = std::max(columns, rows);
    const double cell =
        static_cast<double>(std::max(width, height)) / static_cast<double>(longer_cells);
    const std::vector<double> x_centres = cell_centres(grid.x_edges);
    const std::vector<double> y_centres = cell_centres(grid.y_edges);
    detail::SurfaceGrid shape{.x = x_centres, .y = y_centres};
    for (double& position : shape.x) {
        position /= cell;
    }
    for (double& position : shape.y) {
        position /= cell;
    }
    const double wavelength = stiffness * static_cast<double>(longer_cells);
    const double root = wavelength / (2.0 * std::numbers::pi);
    const double lambda = root * root * root * root;
    // The window of the comparison with the surroundings (step 6).
    const auto reach =
        static_cast<std::ptrdiff_t>(std::max<long long>(2, std::llround(wavelength / 4.0)));

    // As in fit_background: differences below the precision of the samples carry no information.
    const double floor =
        std::max(static_cast<double>(std::numeric_limits<float>::epsilon()) * largest_level,
                 std::numeric_limits<double>::min());

    std::vector<double> surface;
    std::vector<double> residuals(n, 0.0);
    std::vector<double> local(n, 0.0);
    std::vector<double> window;
    std::vector<double> scratch;
    for (int round = 0; round < max_flexible_rounds; ++round) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        std::optional<std::vector<double>> solved =
            detail::smooth_surface(values, weights, shape, lambda);
        if (!solved) {
            throw ProcessError("Gradient Removal: the background cells of " + name +
                               " lie on one line of the grid, so they do not fix a flexible "
                               "surface. Crop away borders without data, or use the Polynomial "
                               "model.");
        }
        surface = std::move(*solved);
        for (std::size_t i = 0; i < n; ++i) {
            residuals[i] = usable[i] != 0 ? values[i] - surface[i] : 0.0;
        }
        // Record the weights of this solve, even if the last round proposes another change.
        for (std::size_t i = 0; i < n; ++i) {
            if (usable[i] != 0) {
                samples.cells[i] = weights[i] == 1.0 ? GradientCell::sky : GradientCell::rejected;
                samples.residuals[i] = residuals[i];
            }
        }
        // Each residual against the median of the residuals around it.
        scratch.clear();
        for (std::size_t y = 0; y < rows; ++y) {
            for (std::size_t x = 0; x < columns; ++x) {
                const std::size_t i = y * columns + x;
                if (usable[i] == 0) {
                    continue;
                }
                window.clear();
                const auto sy = static_cast<std::ptrdiff_t>(y);
                const auto sx = static_cast<std::ptrdiff_t>(x);
                for (std::ptrdiff_t wy = std::max<std::ptrdiff_t>(0, sy - reach);
                     wy <=
                     std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(rows) - 1, sy + reach);
                     ++wy) {
                    for (std::ptrdiff_t wx = std::max<std::ptrdiff_t>(0, sx - reach);
                         wx <= std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(columns) - 1,
                                                        sx + reach);
                         ++wx) {
                        const auto j =
                            static_cast<std::size_t>(wy) * columns + static_cast<std::size_t>(wx);
                        if (usable[j] != 0) {
                            window.push_back(residuals[j]);
                        }
                    }
                }
                local[i] = residuals[i] - median_of(window);
                if (local[i] < 0.0) {
                    scratch.push_back(-local[i]);
                }
            }
        }
        const double scatter =
            scratch.empty() ? floor
                            : std::max(mad_to_standard_deviation * median_of(scratch), floor);
        const double above = tolerance * scatter;
        const double below = -dark_factor * tolerance * scatter;
        std::vector<double> next(n, 0.0);
        for (std::size_t y = 0; y < rows; ++y) {
            for (std::size_t x = 0; x < columns; ++x) {
                const std::size_t i = y * columns + x;
                if (usable[i] == 0) {
                    continue;
                }
                const auto stands_out = [&](std::size_t j) {
                    return usable[j] != 0 && local[j] > above;
                };
                bool object = local[i] > above || local[i] < below;
                if (!object && local[i] > 0.0) {
                    object = (x > 0 && stands_out(i - 1)) ||
                             (x + 1 < columns && stands_out(i + 1)) ||
                             (y > 0 && stands_out(i - columns)) ||
                             (y + 1 < rows && stands_out(i + columns));
                }
                next[i] = object ? object_weight : 1.0;
            }
        }
        if (next == weights) {
            break;
        }
        weights = std::move(next);
    }

    // The level: the median of the cells of weight 1, or of all cells with a level if every one
    // was taken for an object.
    std::vector<double> sky;
    std::vector<double> all;
    for (std::size_t i = 0; i < n; ++i) {
        if (usable[i] != 0) {
            all.push_back(values[i]);
            if (weights[i] == 1.0) {
                sky.push_back(values[i]);
            }
        }
    }
    FlexibleBackground background;
    background.level = sky.empty() ? median_of(all) : median_of(sky);

    // Step 7, the part shared by all pixel rows (processes/flexible_surface.h, PixelSurface).
    background.surface.emplace(x_centres, y_centres, surface, width);
    return background;
}

/// Step 8 for one channel, from the fitted background and the noise width and measuring scatter
/// of every cell (NaN for cells without a level). The range and whether it warns are added by the
/// caller, which knows the model at every pixel.
GradientModelCheck check_background(const Background& background, const std::vector<double>& noises,
                                    const std::vector<double>& measuring) {
    GradientModelCheck check;
    std::vector<double> values;
    for (const double noise : noises) {
        if (!std::isnan(noise)) {
            values.push_back(noise);
        }
    }
    check.noise = values.empty() ? 0.0 : median_of(values);
    values.clear();
    for (const double scatter : measuring) {
        if (!std::isnan(scatter)) {
            values.push_back(scatter);
        }
    }
    check.measuring = values.empty() ? 0.0 : median_of(values);
    std::vector<double> residuals;
    std::vector<double> used;
    for (std::size_t i = 0; i < background.cells.size(); ++i) {
        const Point& cell = background.cells[i];
        const double residual = cell.level - evaluate(background.surface, cell.u, cell.v);
        residuals.push_back(residual);
        if (background.used[i] != 0) {
            used.push_back(residual);
        }
    }
    check.depth = detail::model_depth(residuals, used);
    return check;
}

/// A figure for the warning of step 8, with two significant digits.
std::string figure(double value) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(2) << value;
    return text.str();
}

/// A figure in noise widths for the warning of step 8, with one decimal.
std::string noise_widths(double value, double noise) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(1) << value / noise;
    return text.str();
}

/// The caution of step 8 about one channel, with the figures that triggered it and what to try.
std::string warning_text(const GradientModelCheck& check, std::size_t degree) {
    const std::string lower = degree > 1 ? "a lower degree or " : "";
    std::string text =
        "Gradient Removal: the background model of " + check.channel +
        " may hold light of an object, such as a nebula that fills much of the "
        "frame. The darkest cells of the grid lie " +
        noise_widths(check.depth, check.noise) + " noise widths (" + figure(check.depth) +
        ") below the model, which spans " + noise_widths(check.range, check.noise) +
        " noise widths (" + figure(check.range) + "; noise width " + figure(check.noise) +
        "); over smooth sky they stay within " +
        noise_widths(GradientModelCheck::depth_noise_widths, 1.0) +
        " noise widths. Compare Result: Background model with the image: if the model shows "
        "the shape of the object, try " +
        lower + "Gradient Removal by Reference";
    text += degree < gradient_removal_highest_degree
                ? "; if it shows a gradient that it does not follow, a higher degree or the "
                  "flexible surface."
                : "; if it shows a gradient that it does not follow, the flexible surface.";
    return text;
}

/// Compare the typical absolute error on full-weight sky cells with the scatter expected
/// from measuring their medians. A floor at float precision avoids reporting rounding errors.
/// The largest empty square ending at a cell extends the smallest of its three neighbours
/// (left, above and upper left). A gap or a whole missing quadrant makes extrapolation risky.
void check_grid(GradientRemovalFindings& found, const std::vector<std::vector<double>>& levels,
                const std::vector<std::vector<double>>& measuring) {
    const auto columns = found.x_edges.size() - 1;
    const auto rows = found.y_edges.size() - 1;
    for (std::size_t c = 0; c < found.samples.size(); ++c) {
        auto& sample = found.samples[c];
        std::vector<double> residuals;
        std::vector<double> errors;
        std::vector<std::size_t> gaps(sample.cells.size());
        unsigned quadrants = 0;
        double scale = 0.0;
        for (std::size_t i = 0; i < sample.cells.size(); ++i) {
            const auto x = i % columns;
            const auto y = i / columns;
            if (sample.cells[i] == GradientCell::sky) {
                quadrants |= 1U << ((2 * x >= columns ? 1 : 0) + (2 * y >= rows ? 2 : 0));
                residuals.push_back(std::abs(sample.residuals[i]));
                errors.push_back(measuring[c][i]);
                scale = std::max(scale, std::abs(levels[c][i]));
            } else {
                gaps[i] = 1;
                if (x && y) {
                    gaps[i] += std::min({gaps[i - 1], gaps[i - columns], gaps[i - columns - 1]});
                }
                sample.largest_gap = std::max(sample.largest_gap, gaps[i]);
            }
        }
        sample.used = residuals.size();
        if (sample.used == 0) {
            continue;
        }
        sample.median_absolute_residual = median_of(residuals);
        sample.large_residual =
            sample.median_absolute_residual >
            std::max(4.0 * median_of(errors), 16.0 * std::numeric_limits<float>::epsilon() * scale);
        sample.poor_coverage =
            quadrants != 15 ||
            (sample.largest_gap >= 3 && 3 * sample.largest_gap >= std::min(columns, rows));
    }
}

/// Relative positions let a workflow keep the same regions on another grid. Sample the old
/// map at each new cell centre. Both dimensions are bounded by Samples across.
std::optional<std::vector<char>> exclusions(const ParameterSet& parameters, std::size_t columns,
                                            std::size_t rows) {
    std::vector<char> result(columns * rows, 0);
    std::string_view text = parameters.text("excluded_cells");
    constexpr std::string_view whitespace = " \t\r\n";
    const auto first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos) {
        return result;
    }
    text = text.substr(first, text.find_last_not_of(whitespace) - first + 1);
    const char* next = text.data();
    const char* end = next + text.size();
    const auto dimension = [&](std::size_t& count, char separator) {
        const auto read = std::from_chars(next, end, count);
        next = read.ptr;
        return read.ec == std::errc{} && count > 0 && count <= 100 && next != end &&
               *next++ == separator;
    };
    std::size_t width = 0;
    std::size_t height = 0;
    if (!dimension(width, 'x') || !dimension(height, ':') ||
        static_cast<std::size_t>(end - next) != width * height ||
        !std::all_of(next, end, [](char digit) { return digit == '0' || digit == '1'; })) {
        return std::nullopt;
    }
    for (std::size_t y = 0; y < rows; ++y) {
        const auto row = (2 * y + 1) * height / (2 * rows);
        for (std::size_t x = 0; x < columns; ++x) {
            const auto column = (2 * x + 1) * width / (2 * columns);
            result[y * columns + x] = next[row * width + column] == '1';
        }
    }
    return result;
}

class GradientRemoval final : public Process {
  public:
    GradientRemoval() : Process(gradient_removal_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (!exclusions(parameters, 0, 0)) {
            return "Invalid excluded cells. Clear the grid or use a map such as 2x2:0100.";
        }
        const std::int64_t degree = parameters.integer("degree");
        const std::int64_t across = parameters.integer("samples_across");
        if (parameters.choice("model") == "polynomial" && across < 2 * (degree + 1)) {
            return "With Degree " + std::to_string(degree) + ", Samples across must be at least " +
                   std::to_string(2 * (degree + 1)) + " (it is " + std::to_string(across) +
                   "), so that enough background measurements fix the surface. Raise Samples "
                   "across or lower the degree.";
        }
        if (parameters.choice("correction") == "divide" && !parameters.boolean("keep_level")) {
            return "Divide always keeps the background level: dividing by the background alone "
                   "would make it white. Switch Keep background level on, or use Subtract.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<FittedModel>
    model_fitted(const ParameterSet& parameters) const override {
        if (output_of(parameters) != Output::corrected) {
            return std::nullopt;
        }
        FittedModel fitted{.name = "Background",
                           .model = parameters,
                           .correction = parameters,
                           .divides = parameters.choice("correction") == "divide"};
        fitted.model.set("result", std::string("background"));
        fitted.correction.set("result", std::string("correction"));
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
    /// The result for the parameters, and the model in the same pass where model is not null
    /// (an image of the input's size).
    static Image run(const Image& input, const ParameterSet& parameters,
                     const ExecutionContext& context, Image* model) {
        const auto degree = static_cast<std::size_t>(parameters.integer("degree"));
        const double tolerance = parameters.real("tolerance");
        const bool divide = parameters.choice("correction") == "divide";
        const bool keep_level = parameters.boolean("keep_level");
        const bool flexible = parameters.choice("model") == "flexible";
        const Output output = output_of(parameters);
        const bool model_only = output == Output::model;
        const std::size_t channels = input.channels();
        const Grid grid = detail::cell_grid(
            input.width(), input.height(),
            flexible ? flexible_cells
                     : static_cast<std::size_t>(parameters.integer("samples_across")));

        const bool selected = measures_selection(parameters);
        const Image* area = selected ? context.measurement_selection : nullptr;
        if (selected && (!area || area->width() != input.width() ||
                         area->height() != input.height() || area->channels() != 1)) {
            throw ProcessError("Gradient Removal: enable a selection on the image to measure "
                               "the background, or choose Automatic.");
        }
        const bool outside = parameters.choice("sampling") == "outside";

        auto found = std::make_shared<GradientRemovalFindings>();
        found->flexible = flexible;
        found->x_edges = grid.x_edges;
        found->y_edges = grid.y_edges;
        found->excluded = *exclusions(parameters, grid.columns(), grid.rows());
        found->samples.resize(channels);
        for (auto& sample : found->samples) {
            sample.cells.resize(grid.cells(), GradientCell::missing);
            sample.residuals.resize(grid.cells(), std::numeric_limits<double>::quiet_NaN());
        }

        // Step 1: the level of every cell in every channel, and whether a channel has any
        // finite sample at all.
        std::vector<std::vector<double>> levels(channels, std::vector<double>(grid.cells()));
        std::vector<std::vector<double>> noises(channels, std::vector<double>(grid.cells()));
        std::vector<std::vector<double>> measuring(channels, std::vector<double>(grid.cells()));
        std::vector<std::vector<char>> finite(channels, std::vector<char>(grid.cells(), 0));
        detail::parallel_for(
            grid.cells(), 1, context.part(0.0, measuring_share),
            [&](std::size_t begin, std::size_t end) {
                std::vector<double> values;
                std::vector<double> scratch;
                for (std::size_t cell = begin; cell < end; ++cell) {
                    const std::size_t row = cell / grid.columns();
                    const std::size_t column = cell % grid.columns();
                    const std::size_t x0 = grid.x_edges[column];
                    const std::size_t x1 = grid.x_edges[column + 1];
                    const std::size_t y0 = grid.y_edges[row];
                    const std::size_t y1 = grid.y_edges[row + 1];
                    for (std::size_t c = 0; c < channels; ++c) {
                        values.clear();
                        const auto plane = input.plane(c);
                        std::size_t allowed = 0;
                        bool has_data = false;
                        for (std::size_t y = y0; y < y1; ++y) {
                            for (std::size_t x = x0; x < x1; ++x) {
                                const auto i = y * input.width() + x;
                                const float sample = plane[i];
                                has_data |= std::isfinite(sample);
                                if (area) {
                                    const double weight = area->samples()[i];
                                    const double active =
                                        context.measurement_inverted ? 1.0 - weight : weight;
                                    if ((active >= 0.5) == outside) {
                                        continue;
                                    }
                                }
                                ++allowed;
                                if (std::isfinite(sample)) {
                                    values.push_back(sample);
                                }
                            }
                        }
                        finite[c][cell] = has_data ? 1 : 0;
                        if (found->excluded[cell] || allowed * 2 < (x1 - x0) * (y1 - y0)) {
                            found->samples[c].cells[cell] = GradientCell::excluded;
                            levels[c][cell] = std::numeric_limits<double>::quiet_NaN();
                            noises[c][cell] = measuring[c][cell] = levels[c][cell];
                            continue;
                        }
                        if (values.size() * 2 >= allowed) {
                            found->samples[c].cells[cell] = GradientCell::rejected;
                        }
                        const detail::CellMeasure measure =
                            detail::clipped_cell_measure(values, scratch, allowed, tolerance);
                        levels[c][cell] = measure.level;
                        noises[c][cell] = measure.noise;
                        measuring[c][cell] = median_error * measure.noise /
                                             std::sqrt(static_cast<double>(measure.samples));
                    }
                }
            });

        // In a restricted fit, say how to recover from excluding too much of the field.
        if (area || !parameters.text("excluded_cells").empty()) {
            const auto needed = flexible ? 3 : 2 * coefficient_count(degree);
            for (std::size_t c = 0; c < channels; ++c) {
                const auto usable = static_cast<std::size_t>(std::count_if(
                    levels[c].begin(), levels[c].end(), [](double v) { return std::isfinite(v); }));
                if (usable < needed &&
                    std::find(finite[c].begin(), finite[c].end(), 1) != finite[c].end()) {
                    throw ProcessError("Gradient Removal: too few sky cells in " +
                                       channel_name(c, channels) + " (" + std::to_string(usable) +
                                       ", need at least " + std::to_string(needed) +
                                       "). Include more sky in the sampling area or clear "
                                       "manual exclusions.");
                }
            }
        }

        if (flexible) {
            Image result =
                correct_flexibly(input, grid, levels, finite, parameters, context, model, *found);
            check_grid(*found, levels, measuring);
            context.report_findings(std::shared_ptr<const GradientRemovalFindings>(found));
            return result;
        }

        // Steps 2 and 3 for every channel that has finite samples.
        std::vector<std::optional<Background>> backgrounds(channels);
        for (std::size_t c = 0; c < channels; ++c) {
            if (std::find(finite[c].begin(), finite[c].end(), 1) == finite[c].end()) {
                continue; // left as it is
            }
            const std::string name = channel_name(c, channels);
            Background background = fit_background(grid, levels[c], input.width(), input.height(),
                                                   degree, tolerance, name);
            if (!keep_level) {
                background.level = 0.0;
            }
            if (divide && !model_only && !(background.level > 0.0)) {
                throw ProcessError("Gradient Removal: the background level of " + name + " is " +
                                   detail::shortest_real_text(background.level) +
                                   ", at or below 0, so the image cannot be divided by its "
                                   "background. Use Subtract.");
            }
            std::size_t candidate = 0;
            for (std::size_t i = 0; i < grid.cells(); ++i) {
                if (!std::isnan(levels[c][i])) {
                    const auto& cell = background.cells[candidate];
                    auto& sample = found->samples[c];
                    sample.cells[i] =
                        background.used[candidate] ? GradientCell::sky : GradientCell::rejected;
                    sample.residuals[i] = cell.level - evaluate(background.surface, cell.u, cell.v);
                    ++candidate;
                }
            }
            backgrounds[c] = std::move(background);
        }

        // The correction. The Legendre polynomials of every column are computed once; each row
        // sums the coefficients over v first, then each pixel over u, always in the same order.
        const std::size_t width = input.width();
        const std::size_t height = input.height();
        const std::size_t terms = degree + 1;
        std::vector<double> columns(width * terms);
        for (std::size_t x = 0; x < width; ++x) {
            legendre(scaled(static_cast<double>(x) + 0.5, width), degree, &columns[x * terms]);
        }
        // Every sample is written by the loop below.
        Image result = Image::uninitialized(width, height, channels);
        result.metadata() = input.metadata();
        // Rows (of all channels) in which a surface to divide by reaches 0 or below. Each row is
        // marked by the block that computes it; the first marked row decides the message, so the
        // message does not depend on the number of threads.
        std::vector<char> failed(height * channels, 0);
        std::vector<double> row_low(height * channels, 0.0);
        std::vector<double> row_high(height * channels, 0.0);
        detail::parallel_for(
            height * channels, rows_per_block, context.part(measuring_share, 1.0),
            [&](std::size_t begin, std::size_t end) {
                std::vector<double> pv(terms);
                std::vector<double> row_coefficients(terms);
                for (std::size_t index = begin; index < end; ++index) {
                    const std::size_t c = index / height;
                    const std::size_t y = index % height;
                    RowTarget row{.source = input.plane(c).subspan(y * width, width),
                                  .target = result.plane(c).subspan(y * width, width),
                                  .model = model != nullptr
                                               ? model->plane(c).subspan(y * width, width)
                                               : std::span<float>(),
                                  .output = output,
                                  .divide = divide,
                                  .level = backgrounds[c] ? backgrounds[c]->level : 0.0};
                    if (!backgrounds[c]) {
                        leave_row(row);
                        continue;
                    }
                    const Background& background = *backgrounds[c];
                    legendre(scaled(static_cast<double>(y) + 0.5, height), degree, pv.data());
                    for (std::size_t i = 0; i < terms; ++i) {
                        double sum = 0.0;
                        for (std::size_t j = 0; i + j <= degree; ++j) {
                            sum += background.surface.coefficients[basis_index(i, j)] * pv[j];
                        }
                        row_coefficients[i] = sum;
                    }
                    double low = std::numeric_limits<double>::infinity();
                    double high = -low;
                    for (std::size_t x = 0; x < width; ++x) {
                        const double* pu = &columns[x * terms];
                        double surface = 0.0;
                        for (std::size_t i = 0; i < terms; ++i) {
                            surface += row_coefficients[i] * pu[i];
                        }
                        low = std::min(low, surface);
                        high = std::max(high, surface);
                        if (!correct_pixel(row, x, surface)) {
                            failed[index] = 1;
                        }
                    }
                    row_low[index] = low;
                    row_high[index] = high;
                }
            });
        const auto first_failed = std::find(failed.begin(), failed.end(), 1);
        if (first_failed != failed.end()) {
            const auto row = static_cast<std::size_t>(first_failed - failed.begin());
            throw ProcessError("Gradient Removal: the fitted background of " +
                               channel_name(row / height, channels) +
                               " reaches 0 or below in part of the image, so the image cannot be "
                               "divided by it. Use Subtract, or a lower degree.");
        }
        // Also for the correction layer: the step that keeps the correction as a layer asks for it.
        if (output != Output::model) {
            check_models(backgrounds, noises, measuring, row_low, row_high, degree, context,
                         *found);
        }
        check_grid(*found, levels, measuring);
        context.report_findings(std::shared_ptr<const GradientRemovalFindings>(found));
        return result;
    }
    /// Steps 4 to 7 at the top of this file and the correction, from the levels of the cells of
    /// every channel (step 1) and whether a channel has any finite sample.
    static Image correct_flexibly(const Image& input, const Grid& grid,
                                  const std::vector<std::vector<double>>& levels,
                                  const std::vector<std::vector<char>>& finite,
                                  const ParameterSet& parameters, const ExecutionContext& context,
                                  Image* model, GradientRemovalFindings& found) {
        const double stiffness = parameters.real("stiffness") / 100.0;
        const double tolerance = parameters.real("tolerance");
        const bool divide = parameters.choice("correction") == "divide";
        const bool keep_level = parameters.boolean("keep_level");
        const Output output = output_of(parameters);
        const bool model_only = output == Output::model;
        const std::size_t channels = input.channels();
        const std::size_t width = input.width();
        const std::size_t height = input.height();

        // The surfaces of the channels, each fitted on its own. A failure is kept with its
        // channel and the first channel's decides, so the message does not depend on the number
        // of threads.
        std::vector<std::optional<FlexibleBackground>> backgrounds(channels);
        std::vector<std::optional<std::string>> failures(channels);
        detail::parallel_for(
            channels, 1, context.part(measuring_share, flexible_fit_end),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t c = begin; c < end; ++c) {
                    if (std::find(finite[c].begin(), finite[c].end(), 1) == finite[c].end()) {
                        continue; // left as it is
                    }
                    const std::string name = channel_name(c, channels);
                    try {
                        FlexibleBackground background =
                            fit_flexible(grid, levels[c], width, height, stiffness, tolerance, name,
                                         context, found.samples[c]);
                        if (!keep_level) {
                            background.level = 0.0;
                        }
                        if (divide && !model_only && !(background.level > 0.0)) {
                            failures[c] = "Gradient Removal: the background level of " + name +
                                          " is " + detail::shortest_real_text(background.level) +
                                          ", at or below 0, so the image cannot be divided by "
                                          "its background. Use Subtract.";
                            continue;
                        }
                        backgrounds[c] = std::move(background);
                    } catch (const ProcessCancelled&) {
                        throw;
                    } catch (const ProcessError& error) {
                        failures[c] = error.what();
                    }
                }
            });
        for (const std::optional<std::string>& failure : failures) {
            if (failure) {
                throw ProcessError(*failure);
            }
        }

        // The correction: the splines along the columns (step 7), each pixel row in one fixed
        // order of operations.
        Image result = Image::uninitialized(width, height, channels);
        result.metadata() = input.metadata();
        std::vector<char> failed(height * channels, 0);
        detail::parallel_for(height * channels, rows_per_block, context.part(flexible_fit_end, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 std::vector<double> surface_row(width);
                                 for (std::size_t index = begin; index < end; ++index) {
                                     const std::size_t c = index / height;
                                     const std::size_t y = index % height;
                                     RowTarget row{
                                         .source = input.plane(c).subspan(y * width, width),
                                         .target = result.plane(c).subspan(y * width, width),
                                         .model = model != nullptr
                                                      ? model->plane(c).subspan(y * width, width)
                                                      : std::span<float>(),
                                         .output = output,
                                         .divide = divide,
                                         .level = backgrounds[c] ? backgrounds[c]->level : 0.0};
                                     if (!backgrounds[c]) {
                                         leave_row(row);
                                         continue;
                                     }
                                     backgrounds[c]->surface->row(y, surface_row);
                                     for (std::size_t x = 0; x < width; ++x) {
                                         if (!correct_pixel(row, x, surface_row[x])) {
                                             failed[index] = 1;
                                         }
                                     }
                                 }
                             });
        const auto first_failed = std::find(failed.begin(), failed.end(), 1);
        if (first_failed != failed.end()) {
            const auto row = static_cast<std::size_t>(first_failed - failed.begin());
            throw ProcessError("Gradient Removal: the fitted background of " +
                               channel_name(row / height, channels) +
                               " reaches 0 or below in part of the image, so the image cannot be "
                               "divided by it. Use Subtract, or a higher stiffness.");
        }
        return result;
    }

    /// Step 8: checks the background of every channel that has one, with the range of its model
    /// over the image (from the lowest and highest value of each row), reports a caution for
    /// each channel it warns about and the findings.
    static void check_models(const std::vector<std::optional<Background>>& backgrounds,
                             const std::vector<std::vector<double>>& noises,
                             const std::vector<std::vector<double>>& measuring,
                             const std::vector<double>& row_low,
                             const std::vector<double>& row_high, std::size_t degree,
                             const ExecutionContext& context, GradientRemovalFindings& findings) {
        findings.degree = degree;
        const std::size_t channels = backgrounds.size();
        const std::size_t height = row_low.size() / std::max<std::size_t>(channels, 1);
        for (std::size_t c = 0; c < channels; ++c) {
            if (!backgrounds[c]) {
                continue;
            }
            GradientModelCheck check = check_background(*backgrounds[c], noises[c], measuring[c]);
            check.channel = channel_name(c, channels);
            const auto lows = std::span(row_low).subspan(c * height, height);
            const auto highs = std::span(row_high).subspan(c * height, height);
            check.range = *std::max_element(highs.begin(), highs.end()) -
                          *std::min_element(lows.begin(), lows.end());
            check.warned = gradient_model_warns(check);
            if (check.warned) {
                findings.warnings.push_back(warning_text(check, degree));
                context.report_caution(findings.warnings.back());
            }
            findings.channels.push_back(std::move(check));
        }
    }
};

} // namespace

std::unique_ptr<Process> make_gradient_removal() { return std::make_unique<GradientRemoval>(); }

} // namespace starbench::processes

namespace starbench {

std::string gradient_exclusions(std::size_t columns, std::size_t rows,
                                const std::vector<char>& excluded) {
    if (columns == 0 || columns > 100 || rows == 0 || rows > 100 ||
        excluded.size() != columns * rows) {
        throw ParameterError("Invalid dimensions of the sampling grid.");
    }
    if (std::none_of(excluded.begin(), excluded.end(), [](char flag) { return flag != 0; })) {
        return {};
    }
    std::string text = std::to_string(columns) + "x" + std::to_string(rows) + ":";
    for (const char flag : excluded) {
        text += flag ? '1' : '0';
    }
    return text;
}

bool measures_selection(const ParameterSet& parameters) {
    return parameters.declaration().identifier == "gradient_removal" &&
           parameters.choice("sampling") != "automatic";
}

bool gradient_model_warns(const GradientModelCheck& check) {
    const double noise = check.noise;
    return std::isfinite(noise) && noise > 0.0 &&
           check.range >= GradientModelCheck::range_noise_widths * noise &&
           check.range >= GradientModelCheck::range_measuring_widths * check.measuring &&
           check.depth >= GradientModelCheck::depth_noise_widths * noise &&
           check.depth >= GradientModelCheck::depth_measuring_widths * check.measuring;
}

} // namespace starbench
