// SPDX-License-Identifier: GPL-3.0-or-later

// convolution: convolves each channel with a kernel given by a shape, by a matrix written as
// text, or by another image (a measured point spread function, for example).
//
// Method. The kernels and their rules are those of processes/convolution_kernel.h; the
// convolution itself, with its treatment of samples without a value and its two ways of
// computing (direct sums for small kernels, the Fourier transform in tiles for large ones) and
// their error bounds, is multiscale/convolution_2d.h. The shape with Shape 2 and Aspect ratio 1 is
// the Gaussian of Gaussian Blur, and goes the same way, as a row pass and a column pass of
// smooth_plane (multiscale/plane_filters.h), with the same results bit for bit (with Keep
// brightness off, multiplied by the sum of the weights afterwards). See R. C. Gonzalez and R. E.
// Woods, "Digital Image Processing", 3rd ed., Pearson (2008), sections 3.4 (spatial filtering),
// 3.5 (smoothing filters) and 3.6 (sharpening filters: the Laplacian, the Sobel operators); the
// templates of the matrix are such well-known filters, written out here.
//
// Result. As computed, the samples of the convolution as they are, also below 0 (a high-pass or
// edge filter gives values of both signs); Absolute their magnitudes; Rescaled the smallest and
// the largest finite result over all channels mapped to 0 and 1 (all 0 for an even result).
// Nothing is clipped. Samples without a value or with an infinite one keep it.
//
// Flux calibration. With Keep brightness, a kernel whose sum does not count as 0 and the result
// as computed, a unit of the samples stands for the same light as before, and a flux calibration
// in the header holds; otherwise the step removes it (ProcessDeclaration::
// changes_flux_scale_with). A kernel image's sum is known only when it is read, so with Keep
// brightness one whose sum is not above 0 is refused.
//
// Other images. The kernel image is read when the step runs; its samples, a whole image, do not
// fit into parameters, so the step settles nothing (settles_images false): a document keeps its
// result and never computes it again. Shape and matrix read no other image and can be an
// adjustment layer (layer_without_images).
//
// On a GPU device. The CPU chooses between its two ways from the kernel, the size of the image and
// its samples (convolution_way), and the ways give different bits; a run on a device gives the
// CPU's bits, so it computes there exactly where the CPU sums directly: the separable Gaussian
// up to radius 100 through gaussian_smoothing.comp, as Gaussian Blur does, its result multiplied
// by the factor of the sum on the CPU without Keep brightness; and the direct sums of other
// kernels of at most largest_device_taps taps through convolution.comp (convolution_gpu.h). Both
// give the CPU's results bit for bit. A kernel of at most taps_always_direct taps goes the direct
// way for every image, without measuring it; for a larger one the run measures the image's ranges
// of magnitudes as the CPU does: of one kernel for every channel over all planes, of a kernel
// image with the image's channels each kernel on its own plane, so that each channel takes the
// way of its own kernel. The device computes a run only where every channel takes the direct
// way. Where the CPU transforms for any channel, for a larger kernel and for an image with a
// side beyond largest_device_side, the CPU computes the result also with a device, and the run
// says so (ExecutionContext::report_processor). Result is applied on the CPU to the convolution
// of either, with the CPU's bits: Rescaled needs the range of every channel first.
//
// The fast variant for previews computes the same sums in 32-bit floating point
// (convolution_fast.comp, gaussian_smoothing_fast.comp for the separable Gaussian), whatever way
// the CPU takes, where its bound lies within fast_convolution_tolerance for each channel with
// its own kernel and way. It leaves to the exact way above Rescaled, whose division by the range
// of the results no bound of a sample covers, and the normalised convolution of a channel with
// samples without a value where the CPU transforms that channel (the CPU's allowance there
// grows as the share of the weights on usable samples shrinks) or where its kernel has a weight
// other than 0 below smallest_fast_normalised_weight. The exact kernel in the device's 64-bit
// floating point costs about as much per tap as the CPU's direct sums; the fast variant costs a
// fraction of that.
//
// Previews on a reduced copy scale the radius of a shape; a matrix or an image kernel is in the
// pixels of the full image, and the sum of the weights of a shape without Keep brightness grows
// with the square of its radius, so those settings are previewed at full size.

#include "multiscale/convolution_2d.h"
#include "multiscale/plane_filters.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/convolution_gpu.h"
#include "processes/convolution_kernel.h"
#include "processes/gaussian_smoothing.h"
#include "text/number_text.h"

#include <starbench/convolution_kernel.h>
#include <starbench/process.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::processes {

namespace {

namespace kernels = detail::convolution;

/// Whether the parameters change what a unit of the samples stands for (see the top).
bool changes_flux_scale(const ParameterSet& parameters) {
    if (!parameters.boolean("keep_brightness")) {
        return true;
    }
    const std::string& kind = parameters.choice("kernel");
    if (kind != "shape" && parameters.choice("result") != "as_computed") {
        return true;
    }
    if (kind == "matrix") {
        const auto parsed = kernels::parse_matrix(parameters.text("matrix"));
        const auto* matrix = std::get_if<kernels::Matrix>(&parsed);
        return matrix == nullptr || kernels::sum_counts_as_zero(matrix->weights);
    }
    return false;
}

ParameterCondition when_kernel(std::vector<std::string> options) {
    return ParameterCondition{.parameter = "kernel", .options = std::move(options), .hide = true};
}

ProcessDeclaration convolution_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "convolution";
    declaration.label = "Convolution";
    declaration.summary =
        "Convolves the image with a kernel given by a shape, by a matrix of weights or by "
        "another image.";
    declaration.description =
        "Replaces every pixel by a weighted sum of the pixels around it, with the weights of a "
        "kernel. Kernel says where the weights come from.\n"
        "\n"
        "Shape: a smooth spot of the given Radius. Shape 2 is a Gaussian, whose standard deviation "
        "is Radius; a smaller Shape gives a sharper peak with wider wings, a larger one a flat "
        "top with a steep edge (there Radius is no longer the standard deviation). Aspect ratio "
        "below 1 makes the spot an ellipse whose short axis is that share of the long one, turned "
        "by Rotation anticlockwise from the horizontal as the image is shown. The kernel reaches "
        "about four radii for Shape 2, further for a smaller Shape and less for a larger one, at "
        "most 1024 pixels on each side. Shape 2 with Aspect ratio 1 gives exactly what Gaussian "
        "Blur gives with the same radius.\n"
        "\n"
        "Matrix: weights you write, one row per line or with a semicolon between rows, the "
        "numbers separated by spaces, such as 1 2 1; 2 4 2; 1 2 1. Write decimals with a point "
        "(0.5). Rows and columns are each an odd number from 1 to 15; the middle weight is the "
        "centre. The templates hold smoothing filters, sharpening filters, the Laplacian, the "
        "Sobel edge filters and an emboss filter.\n"
        "\n"
        "Image: an open image (on the command line a file) is the kernel, such as a star cut out "
        "of an exposure, to give one image the blur of another. A kernel image of one channel "
        "serves every channel; one with the image's channels gives each its own. It may be at "
        "most 2049 x 2049 pixels and must have a value in every pixel. Remove background "
        "subtracts the median of its outermost ring of pixels, the sky around the star. Centre "
        "says which pixel of the kernel image stands for the pixel being computed: Centroid "
        "finds the middle of the star (of all channels together, so that colours do not shift "
        "against each other); Image centre takes the middle pixel, half a pixel off the true "
        "middle where a side has an even number of pixels. A step with a kernel image keeps its "
        "result and is not computed again, and it cannot be an adjustment layer.\n"
        "\n"
        "The kernel is applied as a convolution: a single bright pixel turns into the kernel as "
        "it is written or shown, not mirrored. Keep brightness divides the weights by their sum, "
        "so that the image keeps its brightness; a kernel whose weights add up to about 0 "
        "(within a millionth of the sum of their magnitudes), such as an edge filter, is used as "
        "it is. Without Keep brightness the weights are used as they are, and a shape, whose "
        "largest weight is 1, brightens the image by the sum of its weights. With Keep "
        "brightness, a kernel image must have a sum above 0.\n"
        "\n"
        "Result (matrix and image): As computed keeps the result as it is, also below 0; Absolute "
        "takes its magnitude, to see the edges of an edge filter; Rescaled maps the smallest and "
        "the largest value over all channels to 0 and 1. Nothing is clipped. With Absolute or "
        "Rescaled the result no longer counts as linear data. A flux calibration in the header "
        "stays only with Keep brightness, a sum not about 0 and the result as computed.\n"
        "\n"
        "Each channel is convolved on its own. At the borders the image is mirrored, also where "
        "the kernel is larger than the image. Pixels without a value (NaN) or with an infinite "
        "value keep their value; around them, a kernel of weights of at least 0 takes the "
        "weighted mean of the pixels with a value, and a kernel with negative weights counts a "
        "pixel without a value as the pixel at the centre, so that a level area stays level.\n"
        "\n"
        "Small kernels are summed directly, on a graphics card where one is chosen, with the same "
        "results as on the processor; whether a kernel counts as small depends on its number of "
        "weights other than 0, the size of the image and the spread of its values (with up to "
        "120 such weights it always does; a kernel image of several channels decides for each "
        "channel's kernel), and a graphics card takes those of up to 4096 where every channel's "
        "kernel is summed directly. Shape 2 with Aspect ratio 1 is computed as in Gaussian Blur, "
        "with its accuracy. Other large kernels are computed by Fourier transform in tiles of up "
        "to 4096 x 4096 pixels, on the processor also where a graphics card is chosen, which takes "
        "working memory of up to about 750 MB besides the image and its result; each result then "
        "differs from the exact convolution by at most its own rounding to the precision of the "
        "samples plus 4e-8 times the sum of the magnitudes of the weights times the largest value "
        "within the kernel's reach, so that a bright star elsewhere does not disturb a faint "
        "result, and pixels with nothing but 0 within the reach stay exactly 0. Next to pixels "
        "without a value, the allowance of a kernel of weights of at least 0 is divided by the "
        "share of the weights that falls on pixels with a value; where that share is at most about "
        "a thousandth, the pixel is summed directly.";
    declaration.keeps_size = true;
    // Convolution is linear: a linear image stays linear. The magnitude of the result and its
    // range mapped to 0 to 1 are not.
    declaration.keeps_linearity = true;
    declaration.changes_linearity_with = [](const ParameterSet& parameters) {
        return parameters.choice("kernel") != "shape" &&
               parameters.choice("result") != "as_computed";
    };
    // With the settings that keep the brightness; changes_flux_scale_with names the others.
    declaration.keeps_flux_scale = true;
    declaration.changes_flux_scale_with = changes_flux_scale;
    // A preview on a reduced copy (ReducedPreview): the radius of a shape scales with the pixels;
    // a matrix, an image kernel and a shape whose brightness follows its sum do not.
    declaration.reduced_preview = ReducedPreview::scaled;
    declaration.previewed_full_with = [](const ParameterSet& parameters) {
        return parameters.choice("kernel") != "shape" || !parameters.boolean("keep_brightness");
    };
    declaration.uses_images = true;
    declaration.settles_images = false;
    declaration.layer_without_images = true;
    declaration.images_of_any_size = true;
    // Bit-identical results where the device computes; see convolution.comp and convolve below.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // 32-bit floating point for previews; see convolution_fast.comp.
    declaration.fast_gpu = FastGpuImplementation{.tolerance = detail::fast_convolution_tolerance,
                                                 .outlier_fraction = 0.0,
                                                 .outweighs_copying = true};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "kernel",
            .label = "Kernel",
            .help = "Where the weights come from: a shape, a matrix you write, or an image.",
            .kind = ChoiceParameter{.options = {{.identifier = "shape",
                                                 .label = "Shape",
                                                 .help = "A smooth spot given by its radius, "
                                                         "shape, aspect ratio and rotation."},
                                                {.identifier = "matrix",
                                                 .label = "Matrix",
                                                 .help = "Weights written as rows of numbers, "
                                                         "up to 15 x 15."},
                                                {.identifier = "image",
                                                 .label = "Image",
                                                 .help = "Another image, such as a star cut out "
                                                         "of an exposure."}},
                                    .default_value = "shape"},
        },
        ParameterDeclaration{
            .identifier = "radius",
            .label = "Radius",
            .help = "The size of the spot along its long axis, in pixels: for Shape 2 the "
                    "standard deviation of the Gaussian. Only for Kernel Shape.",
            .kind = RealParameter{.default_value = 2.0,
                                  .minimum = 0.3,
                                  .maximum = 250.0,
                                  .step = 0.1,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "px",
                                  .decimals = 1},
            .used_when = when_kernel({"shape"}),
            .scaling = PixelScaling::length,
            // As for Gaussian Blur (gaussian_blur.cpp), whose result Shape 2 with Aspect ratio 1
            // gives: a narrower Gaussian on a reduced copy shows too little of its effect. Not
            // measured for other shapes or for the short axis of an ellipse.
            .shortest_reduced = 0.75,
        },
        ParameterDeclaration{
            .identifier = "shape",
            .label = "Shape",
            .help = "How the weights fall off: 2 is a Gaussian, below 2 a sharper peak with wider "
                    "wings, above 2 a flatter top with a steeper edge. Only for Kernel Shape.",
            .kind = RealParameter{.default_value = 2.0,
                                  .minimum = 0.5,
                                  .maximum = 10.0,
                                  .step = 0.05,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 2},
            .used_when = when_kernel({"shape"}),
        },
        ParameterDeclaration{
            .identifier = "aspect_ratio",
            .label = "Aspect ratio",
            .help = "The short axis of the spot as a share of the long one; 1 is round. The short "
                    "axis is at least 0.3 pixels. Only for Kernel Shape.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.1,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .used_when = when_kernel({"shape"}),
        },
        ParameterDeclaration{
            .identifier = "rotation",
            .label = "Rotation",
            .help = "The angle of the long axis, anticlockwise from the horizontal as the image "
                    "is shown. No effect at Aspect ratio 1. Only for Kernel Shape.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 180.0,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "°",
                                  .decimals = 1},
            .used_when = when_kernel({"shape"}),
        },
        ParameterDeclaration{
            .identifier = "matrix",
            .label = "Matrix",
            .help = "The weights, one row per line or with a semicolon between rows, the numbers "
                    "separated by spaces, such as 1 2 1; 2 4 2; 1 2 1. An odd number of rows and "
                    "of columns, each up to 15; decimals with a point. Only for Kernel Matrix.",
            .kind =
                TextParameter{
                    .default_value = "1 2 1\n2 4 2\n1 2 1",
                    .maximum_length = 8192,
                    .examples = {"1 4 6 4 1\n4 16 24 16 4\n6 24 36 24 6\n4 16 24 16 4\n1 4 6 4 1",
                                 "1 1 1\n1 1 1\n1 1 1",
                                 "1 1 1 1 1\n1 1 1 1 1\n1 1 1 1 1\n1 1 1 1 1\n1 1 1 1 1",
                                 "0 -1 0\n-1 5 -1\n0 -1 0", "-1 -1 -1\n-1 9 -1\n-1 -1 -1",
                                 "0 1 0\n1 -4 1\n0 1 0", "1 1 1\n1 -8 1\n1 1 1",
                                 "-1 -2 -1\n0 0 0\n1 2 1", "-1 0 1\n-2 0 2\n-1 0 1",
                                 "-2 -1 0\n-1 1 1\n0 1 2"},
                    .example_labels = {"Binomial smoothing, 5 x 5", "Mean, 3 x 3", "Mean, 5 x 5",
                                       "Sharpen, four neighbours", "Sharpen, eight neighbours",
                                       "Laplacian, four neighbours", "Laplacian, eight neighbours",
                                       "Sobel, horizontal edges", "Sobel, vertical edges",
                                       "Emboss"},
                    .holds_matrix = true,
                },
            .used_when = when_kernel({"matrix"}),
        },
        ParameterDeclaration{
            .identifier = "kernel_image",
            .label = "Kernel image",
            .help = "The image that is the kernel: in the program the name of an open image, on "
                    "the command line the path of a file; in Python, "
                    "starbench.convolve_with_image takes the image itself. One channel, or as "
                    "many as the image; at most 2049 x 2049 pixels. Only for Kernel Image.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {"PSF"},
                                  .names_image = true},
            .used_when = when_kernel({"image"}),
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "kernel_centre",
            .label = "Centre",
            .help = "Which pixel of the kernel image stands for the pixel being computed. Only "
                    "for Kernel Image.",
            .kind =
                ChoiceParameter{.options = {{.identifier = "image_centre",
                                             .label = "Image centre",
                                             .help = "The middle pixel; half a pixel off the "
                                                     "middle along a side of an even number of "
                                                     "pixels."},
                                            {.identifier = "centroid",
                                             .label = "Centroid",
                                             .help = "The middle of the bright part (samples of "
                                                     "at least half the largest), of all "
                                                     "channels together."}},
                                .default_value = "centroid"},
            .used_when = when_kernel({"image"}),
        },
        ParameterDeclaration{
            .identifier = "remove_background",
            .label = "Remove background",
            .help = "Subtracts from each channel of the kernel image the median of its outermost "
                    "ring of pixels, the sky around a star, so that it does not widen the kernel. "
                    "Only for Kernel Image.",
            .kind = BooleanParameter{.default_value = true},
            .used_when = when_kernel({"image"}),
        },
        ParameterDeclaration{
            .identifier = "keep_brightness",
            .label = "Keep brightness",
            .help = "Divides the weights by their sum, so that the image keeps its brightness. A "
                    "matrix whose weights add up to about 0, such as an edge filter, is used as "
                    "it is; a kernel image with such a sum is refused. Off, the weights are used "
                    "as they are: a shape brightens the image by "
                    "the sum of its weights.",
            .kind = BooleanParameter{.default_value = true},
        },
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "As computed, also below 0; Absolute, its magnitude; Rescaled, the smallest "
                    "and largest value over all channels mapped to 0 and 1. Only for Kernel "
                    "Matrix and Image.",
            .kind = ChoiceParameter{.options = {{.identifier = "as_computed",
                                                 .label = "As computed",
                                                 .help = "The convolution as it is, also below 0."},
                                                {.identifier = "absolute",
                                                 .label = "Absolute",
                                                 .help = "The magnitude of the convolution, such "
                                                         "as the strength of an edge."},
                                                {.identifier = "rescaled",
                                                 .label = "Rescaled",
                                                 .help = "The range of the convolution mapped to "
                                                         "0 to 1 over all channels."}},
                                    .default_value = "as_computed"},
            .used_when = when_kernel({"matrix", "image"}),
        },
    };
    return declaration;
}

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// The factor of the separable Gaussian of that kernel with these parameters: with Keep
/// brightness off, the sum of the weights of the two-dimensional kernel before they were scaled
/// to a sum of 1; nothing with Keep brightness.
std::optional<double> separable_factor(const ParameterSet& parameters,
                                       const detail::SymmetricKernel& kernel) {
    if (parameters.boolean("keep_brightness")) {
        return std::nullopt;
    }
    // The weights before they were scaled to a sum of 1: the square of the sum of the
    // one-dimensional ones.
    const double radius = parameters.real("radius");
    double line = 0.0;
    for (std::size_t k = 0; k < kernel.weights.size(); ++k) {
        const auto d = static_cast<double>(k);
        const double w = std::exp(-0.5 * d * d / (radius * radius));
        line += k == 0 ? w : 2.0 * w;
    }
    return line * line;
}

/// The shape with Shape 2 and Aspect ratio 1 as Gaussian Blur computes it, into output; with
/// Keep brightness off multiplied by the sum of the weights of the two-dimensional kernel.
void separable(const Image& input, Image& output, const ParameterSet& parameters,
               const ExecutionContext& context) {
    const double radius = parameters.real("radius");
    const detail::SymmetricKernel kernel = detail::gaussian_kernel(radius);
    const std::optional<double> factor = separable_factor(parameters, kernel);
    const detail::PlaneSize size{.width = input.width(), .height = input.height()};
    const double share = 1.0 / static_cast<double>(input.channels());
    std::vector<float> denominators;
    for (std::size_t c = 0; c < input.channels(); ++c) {
        const auto plane = input.plane(c);
        const auto target = output.plane(c);
        const std::vector<std::uint8_t> usable =
            detail::finite_mask(std::span<const std::span<const float>>(&plane, 1), context);
        const ExecutionContext part =
            context.part(share * static_cast<double>(c), share * static_cast<double>(c + 1));
        detail::smooth_plane(plane, target, size, kernel, usable, denominators,
                             part.part(0.0, 0.95));
        detail::parallel_for(plane.size(), samples_per_block, part.part(0.95, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (!usable.empty() && usable[i] == 0) {
                                         target[i] = plane[i];
                                     } else if (factor) {
                                         target[i] = detail::float_result(
                                             static_cast<double>(target[i]) * *factor);
                                     }
                                 }
                             });
    }
}

/// Where a run computes: on the CPU, on the device with the exact kernels, or on the device with
/// the fast variant where its bound allows.
enum class Mode { processor, exact, fast };

/// The fast variant of the separable Gaussian is gaussian_smoothing_fast.comp, within
/// fast_gaussian_blur_tolerance of Gaussian Blur's result t for samples from 0 to 1; times the
/// factor f, each product rounded to float, it is within (fast_gaussian_blur_tolerance + 2^-24) f
/// of the CPU's (|t| <= 1).
bool fast_separable_covers(const std::optional<double>& factor) {
    const double f = factor ? *factor : 1.0;
    return (detail::fast_gaussian_blur_tolerance + 0x1p-24) * f <=
           detail::fast_convolution_tolerance;
}

/// The separable Gaussian on the device: gaussian_smoothing.comp gives Gaussian Blur's bits (or
/// with fast gaussian_smoothing_fast.comp its result within its tolerance), and the samples with a
/// value are multiplied by the factor as separable does.
Image separable_on_gpu(const Image& input, const std::optional<double>& factor,
                       const detail::SymmetricKernel& kernel, bool fast,
                       const ExecutionContext& context) {
    const ExecutionContext smoothing = context.part(0.0, factor ? 0.95 : 1.0);
    Image output =
        fast ? detail::fast_gaussian_smoothing_on_gpu(input, kernel, std::nullopt, smoothing)
             : detail::gaussian_smoothing_on_gpu(input, kernel, std::nullopt, smoothing);
    if (!factor) {
        return output;
    }
    const double share = 1.0 / static_cast<double>(input.channels());
    for (std::size_t c = 0; c < input.channels(); ++c) {
        const auto plane = input.plane(c);
        const auto target = output.plane(c);
        detail::parallel_for(plane.size(), samples_per_block,
                             context.part(0.95 + 0.05 * share * static_cast<double>(c),
                                          0.95 + 0.05 * share * static_cast<double>(c + 1)),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (std::isfinite(plane[i])) {
                                         target[i] = detail::float_result(
                                             static_cast<double>(target[i]) * *factor);
                                     }
                                 }
                             });
    }
    return output;
}

/// The way convolve_planes takes for the kernel and the planes of input: the direct one without
/// measuring the planes for a kernel of at most taps_always_direct taps, for which
/// convolution_way gives it for any planes, else convolution_way with the dense ranges of
/// magnitudes of the planes (the tiled way transforms each on its own).
detail::ConvolutionWay way_for(const detail::Kernel2d& kernel, const Image& input,
                               std::span<const std::size_t> channels,
                               const ExecutionContext& context) {
    if (detail::nonzero_tap_count(kernel) <= detail::taps_always_direct()) {
        return detail::ConvolutionWay::direct;
    }
    std::size_t ranges = 1;
    for (const std::size_t c : channels) {
        ranges = std::max(ranges, detail::dense_magnitude_ranges(input.plane(c), context));
    }
    return detail::convolution_way(
        kernel, detail::PlaneSize{.width = input.width(), .height = input.height()}, ranges);
}

/// The way of each channel of input: of one kernel for every channel, the way for all planes;
/// of a kernel for each channel, the way of that kernel for its own plane.
std::vector<detail::ConvolutionWay> ways_for(const std::vector<detail::Kernel2d>& kernels,
                                             const Image& input, const ExecutionContext& context) {
    std::vector<std::size_t> all(input.channels());
    for (std::size_t c = 0; c < all.size(); ++c) {
        all[c] = c;
    }
    if (kernels.size() == 1) {
        return std::vector<detail::ConvolutionWay>(input.channels(),
                                                   way_for(kernels.front(), input, all, context));
    }
    std::vector<detail::ConvolutionWay> ways;
    for (std::size_t c = 0; c < input.channels(); ++c) {
        ways.push_back(way_for(kernels[c], input, std::span(all).subspan(c, 1), context));
    }
    return ways;
}

/// Applies Result to the convolution in output, at the samples whose input had a value.
void apply_result(const Image& input, Image& output, const std::string& result,
                  const ExecutionContext& context) {
    if (result == "as_computed") {
        return;
    }
    const std::size_t channels = input.channels();
    if (result == "absolute") {
        for (std::size_t c = 0; c < channels; ++c) {
            const auto in = input.plane(c);
            const auto out = output.plane(c);
            detail::parallel_for(
                out.size(), samples_per_block,
                context.part(static_cast<double>(c) / static_cast<double>(channels),
                             static_cast<double>(c + 1) / static_cast<double>(channels)),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (std::isfinite(in[i])) {
                            out[i] = std::abs(out[i]);
                        }
                    }
                });
        }
        return;
    }
    // Rescaled: the smallest and largest finite results over all channels.
    std::mutex mutex;
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    for (std::size_t c = 0; c < channels; ++c) {
        const auto in = input.plane(c);
        const auto out = output.plane(c);
        detail::parallel_for(out.size(), samples_per_block, context.part(0.0, 0.0),
                             [&](std::size_t begin, std::size_t end) {
                                 double l = std::numeric_limits<double>::infinity();
                                 double h = -std::numeric_limits<double>::infinity();
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (std::isfinite(in[i]) && std::isfinite(out[i])) {
                                         l = std::min(l, static_cast<double>(out[i]));
                                         h = std::max(h, static_cast<double>(out[i]));
                                     }
                                 }
                                 const std::lock_guard lock(mutex);
                                 low = std::min(low, l);
                                 high = std::max(high, h);
                             });
    }
    const double span = high - low;
    for (std::size_t c = 0; c < channels; ++c) {
        const auto in = input.plane(c);
        const auto out = output.plane(c);
        detail::parallel_for(
            out.size(), samples_per_block,
            context.part(static_cast<double>(c) / static_cast<double>(channels),
                         static_cast<double>(c + 1) / static_cast<double>(channels)),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    if (!std::isfinite(in[i])) {
                        continue;
                    }
                    out[i] = span > 0.0
                                 ? detail::float_result((static_cast<double>(out[i]) - low) / span)
                                 : 0.0F;
                }
            });
    }
}

/// The sentence of a step with a kernel image: its size, centre and background.
std::string kernel_image_message(const std::string& name, const kernels::KernelImageFacts& facts) {
    std::string message = "Convolution: kernel image \u201C" + name + "\u201D, " +
                          std::to_string(facts.width) + " x " + std::to_string(facts.height) +
                          " pixels, centre at pixel (" + std::to_string(facts.centre_x) + ", " +
                          std::to_string(facts.centre_y) + ")";
    if (!facts.background.empty()) {
        message += ", background ";
        for (std::size_t c = 0; c < facts.background.size(); ++c) {
            message += (c == 0 ? "" : ", ") + detail::shortest_real_text(facts.background[c]);
        }
        message += " subtracted";
    }
    return message + ".";
}

class Convolution final : public Process {
  public:
    Convolution() : Process(convolution_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        const std::string& kind = parameters.choice("kernel");
        if (kind == "shape") {
            const kernels::ShapeReach reach =
                kernels::shape_reach(parameters.real("radius"), parameters.real("shape"),
                                     parameters.real("aspect_ratio"), parameters.real("rotation"));
            const std::size_t farthest = std::max(reach.x, reach.y);
            if (farthest > detail::largest_kernel_reach) {
                return ParameterProblem{.message =
                                            "The kernel would reach " + std::to_string(farthest) +
                                            " pixels from its centre; it may reach at most " +
                                            std::to_string(detail::largest_kernel_reach) +
                                            ". Lower Radius or raise Shape.",
                                        .position = std::nullopt};
            }
            return std::nullopt;
        }
        if (kind == "matrix") {
            const std::string& text = parameters.text("matrix");
            const auto parsed = kernels::parse_matrix(text);
            if (const auto* mistake = std::get_if<kernels::MatrixMistake>(&parsed)) {
                return ParameterProblem{.message = "The matrix has a mistake " +
                                                   kernels::position_text(text, mistake->offset) +
                                                   ": " + mistake->message + ".",
                                        .position = ParameterProblem::TextPosition{
                                            .parameter = "matrix", .offset = mistake->offset}};
            }
            return std::nullopt;
        }
        if (parameters.text("kernel_image").empty()) {
            return ParameterProblem{.message = "Choose the kernel image: in the program an open "
                                               "image, on the command line a file.",
                                    .position = std::nullopt};
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        if (parameters.choice("kernel") != "image") {
            return {};
        }
        return {parameters.text("kernel_image")};
    }

    [[nodiscard]] std::optional<std::string>
    check_read_image(const ParameterSet& parameters, const NamedImageSize& image,
                     const ImageSize& size) const override {
        if (parameters.choice("kernel") != "image" ||
            image.name != parameters.text("kernel_image")) {
            return std::nullopt;
        }
        const std::string label = "The kernel image \u201C" + image.name + "\u201D";
        if (image.size.channels != 1 && image.size.channels != size.channels) {
            return label + " has " + std::to_string(image.size.channels) +
                   " channels; a kernel needs one channel, which serves every channel, or as "
                   "many as the image (" +
                   std::to_string(size.channels) + ").";
        }
        if (image.size.width > kernels::largest_kernel_image_side ||
            image.size.height > kernels::largest_kernel_image_side) {
            return label + " is " + std::to_string(image.size.width) + " x " +
                   std::to_string(image.size.height) + " pixels; a kernel may be at most " +
                   std::to_string(kernels::largest_kernel_image_side) + " x " +
                   std::to_string(kernels::largest_kernel_image_side) +
                   ". Crop it closer around the star.";
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        return convolve(input, parameters, context, Mode::processor);
    }

    // The separable Gaussian beyond the kernels the device smooths directly stays on the CPU, as
    // for Gaussian Blur. Every other setting runs on the device where the CPU takes the direct
    // way, which the kernel and the image decide (convolve).
    [[nodiscard]] bool on_gpu_with(const ParameterSet& parameters) const override {
        if (kernels::separable_gaussian(parameters)) {
            return detail::smooths_directly(detail::gaussian_kernel(parameters.real("radius")));
        }
        return true;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        return convolve(input, parameters, context, Mode::exact);
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        return convolve(input, parameters, context, Mode::fast);
    }

  private:
    /// Whether the fast variant covers these kernels on input, whose CPU result comes for each
    /// channel by its way: for each channel, its kernel within largest_device_taps and
    /// fast_convolution_bound for that way within the tolerance, and not the normalised
    /// convolution of a channel with samples without a value where the CPU transforms its
    /// kernel (its allowance there grows as the share of the weights on usable samples shrinks)
    /// or where the kernel has a weight other than 0 below smallest_fast_normalised_weight (as a
    /// float the usable share could vanish).
    [[nodiscard]] static bool fast_covers(const std::vector<detail::Kernel2d>& kernels,
                                          const Image& input,
                                          const std::vector<detail::ConvolutionWay>& ways,
                                          const ExecutionContext& context) {
        for (std::size_t c = 0; c < input.channels(); ++c) {
            const detail::Kernel2d& kernel = kernels[kernels.size() == 1 ? 0 : c];
            const bool tiled = ways[c] == detail::ConvolutionWay::tiled;
            const std::size_t taps = detail::nonzero_tap_count(kernel);
            double magnitudes = 0.0;
            double smallest = std::numeric_limits<double>::infinity();
            for (const double w : kernel.weights) {
                magnitudes += std::abs(w);
                if (w != 0.0) {
                    smallest = std::min(smallest, std::abs(w));
                }
            }
            if (taps > detail::largest_device_taps ||
                !(detail::fast_convolution_bound(taps, magnitudes, tiled) <=
                  detail::fast_convolution_tolerance)) {
                return false;
            }
            if (!detail::has_negative_weight(kernel) &&
                (tiled || smallest < detail::smallest_fast_normalised_weight) &&
                !detail::all_finite(input.plane(c), context)) {
                return false;
            }
        }
        return true;
    }

    /// The convolution of each channel of input with its kernel by its way into output: the
    /// channels of one way in one run of convolve_planes, those of the other in another.
    static void convolve_on_processor(const Image& input, Image& output,
                                      const std::vector<detail::Kernel2d>& kernels,
                                      const std::vector<detail::ConvolutionWay>& ways,
                                      const ExecutionContext& context) {
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const std::size_t tiled = static_cast<std::size_t>(
            std::count(ways.begin(), ways.end(), detail::ConvolutionWay::tiled));
        const double share =
            static_cast<double>(input.channels() - tiled) / static_cast<double>(input.channels());
        for (const detail::ConvolutionWay way :
             {detail::ConvolutionWay::direct, detail::ConvolutionWay::tiled}) {
            std::vector<detail::PlaneConvolution> planes;
            for (std::size_t c = 0; c < input.channels(); ++c) {
                if (ways[c] == way) {
                    planes.push_back(
                        detail::PlaneConvolution{.source = input.plane(c),
                                                 .target = output.plane(c),
                                                 .kernel = &kernels[kernels.size() == 1 ? 0 : c]});
                }
            }
            if (planes.empty()) {
                continue;
            }
            const bool first = way == detail::ConvolutionWay::direct;
            const ExecutionContext part =
                planes.size() == input.channels()
                    ? context
                    : context.part(first ? 0.0 : share, first ? share : 1.0);
            detail::convolve_planes(planes, size, way, part);
        }
    }

    /// The result on the CPU, or on the device context.gpu.device where the CPU would sum
    /// directly (the separable Gaussian through gaussian_smoothing.comp, other kernels of at most
    /// largest_device_taps taps through convolution.comp, where every channel's kernel takes
    /// the direct way), bit for bit the same; with Mode::fast through the fast variants where
    /// their bounds lie within the tolerance for every channel, whatever way the CPU takes, else
    /// as with Mode::exact. An image with a side beyond largest_device_side and everything else
    /// is computed on the CPU and reported so.
    [[nodiscard]] static Image convolve(const Image& input, const ParameterSet& parameters,
                                        const ExecutionContext& context, Mode mode) {
        const bool device = mode != Mode::processor;
        if (kernels::separable_gaussian(parameters)) {
            const detail::SymmetricKernel kernel =
                detail::gaussian_kernel(parameters.real("radius"));
            const std::optional<double> factor = separable_factor(parameters, kernel);
            if (device && detail::smooths_directly(kernel) &&
                detail::device_takes_image(input.width(), input.height())) {
                const bool fast = mode == Mode::fast && fast_separable_covers(factor);
                return separable_on_gpu(input, factor, kernel, fast, context);
            }
            if (device) {
                context.report_processor();
            }
            Image output = Image::uninitialized(input.width(), input.height(), input.channels());
            output.metadata() = input.metadata();
            separable(input, output, parameters, context);
            return output;
        }
        std::shared_ptr<const Image> kernel_image;
        if (parameters.choice("kernel") == "image") {
            const std::string& name = parameters.text("kernel_image");
            if (!context.images) {
                throw ProcessError("Convolution: these settings read the kernel image " + name +
                                   ", and no images were given to read.");
            }
            kernel_image = context.images(name);
            if (kernel_image == nullptr) {
                throw ProcessError("Convolution: there is no image " + name + " to read.");
            }
        }
        kernels::KernelImageFacts facts;
        const std::vector<detail::Kernel2d> kernels =
            kernels::kernels_for(parameters, kernel_image.get(), input.channels(), &facts);
        if (kernel_image != nullptr) {
            context.report_message(kernel_image_message(parameters.text("kernel_image"), facts));
        }
        const std::string result = parameters.choice("kernel") != "shape"
                                       ? parameters.choice("result")
                                       : std::string("as_computed");
        const bool post = result != "as_computed";
        const ExecutionContext convolving = context.part(0.0, post ? 0.95 : 1.0);
        const std::vector<detail::ConvolutionWay> ways = ways_for(kernels, input, context);
        const bool direct = std::all_of(ways.begin(), ways.end(), [](detail::ConvolutionWay way) {
            return way == detail::ConvolutionWay::direct;
        });
        const bool on_device =
            device && detail::device_takes_image(input.width(), input.height()) &&
            std::all_of(kernels.begin(), kernels.end(), [](const detail::Kernel2d& kernel) {
                return detail::nonzero_tap_count(kernel) <= detail::largest_device_taps;
            });
        std::optional<Image> output;
        // Rescaled divides by the range of the results, which no bound of a sample covers.
        if (on_device && mode == Mode::fast && result != "rescaled" &&
            fast_covers(kernels, input, ways, context)) {
            output = detail::fast_convolution_on_gpu(input, kernels, convolving);
        } else if (on_device && direct) {
            // The device gives the CPU's bits only where every channel's kernel is summed
            // directly.
            output = detail::convolution_on_gpu(input, kernels, convolving);
        } else {
            if (device) {
                context.report_processor();
            }
            output = Image::uninitialized(input.width(), input.height(), input.channels());
            output->metadata() = input.metadata();
            convolve_on_processor(input, *output, kernels, ways, convolving);
        }
        if (post) {
            apply_result(input, *output, result, context.part(0.95, 1.0));
        }
        return std::move(*output);
    }
};

} // namespace

std::unique_ptr<Process> make_convolution() { return std::make_unique<Convolution>(); }

} // namespace starbench::processes

namespace starbench {

std::variant<ConvolutionMatrix, ConvolutionMatrixMistake>
read_convolution_matrix(std::string_view text) {
    namespace kernels = detail::convolution;
    auto parsed = kernels::parse_matrix(text);
    if (const auto* mistake = std::get_if<kernels::MatrixMistake>(&parsed)) {
        // The message of check_combination_problem.
        return ConvolutionMatrixMistake{.message = "The matrix has a mistake " +
                                                   kernels::position_text(text, mistake->offset) +
                                                   ": " + mistake->message + ".",
                                        .offset = mistake->offset};
    }
    auto& matrix = std::get<kernels::Matrix>(parsed);
    return ConvolutionMatrix{
        .rows = matrix.rows, .columns = matrix.columns, .weights = std::move(matrix.weights)};
}

ConvolutionKernel convolution_kernel(const ParameterSet& parameters, std::size_t most_samples) {
    namespace kernels = detail::convolution;
    if (parameters.declaration().identifier != convolution_process_identifier) {
        throw ParameterError("These parameters belong to " + parameters.declaration().label +
                             ", not to Convolution.");
    }
    if (const auto problem = find_process(convolution_process_identifier)->check(parameters)) {
        throw ParameterError(*problem);
    }
    const std::string& kind = parameters.choice("kernel");
    if (kind == "image") {
        throw ProcessError("Convolution: the kernel of a kernel image is known only from the "
                           "image.");
    }
    ConvolutionKernel result;
    std::size_t stride = 1;
    detail::Kernel2d kernel;
    if (kind == "shape" && most_samples != 0) {
        const kernels::ShapeReach reach =
            kernels::shape_reach(parameters.real("radius"), parameters.real("shape"),
                                 parameters.real("aspect_ratio"), parameters.real("rotation"));
        const std::size_t farthest = std::max(reach.x, reach.y);
        const std::size_t half = (std::max<std::size_t>(most_samples, 3) - 1) / 2;
        if (farthest > half) {
            // The smallest stride at which farthest / stride, rounded down, is at most half.
            stride = farthest / (half + 1) + 1;
        }
        result.width = 2 * reach.x + 1;
        result.height = 2 * reach.y + 1;
        result.centre_x = reach.x;
        result.centre_y = reach.y;
    }
    if (stride > 1) {
        kernel = kernels::shape_kernel_taps(parameters.real("radius"), parameters.real("shape"),
                                            parameters.real("aspect_ratio"),
                                            parameters.real("rotation"), stride);
    } else {
        kernel = std::move(kernels::kernels_for(parameters, nullptr, 1).front());
        result.width = kernel.width;
        result.height = kernel.height;
        result.centre_x = kernel.centre_x;
        result.centre_y = kernel.centre_y;
    }
    result.stride = stride;
    result.columns = kernel.width;
    result.rows = kernel.height;
    result.centre_column = kernel.centre_x;
    result.centre_row = kernel.centre_y;
    result.weights = std::move(kernel.weights);
    return result;
}

} // namespace starbench
