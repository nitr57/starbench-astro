// SPDX-License-Identifier: GPL-3.0-or-later

// gaussian_blur: smooths an image with a Gaussian.
//
// Method: each channel is convolved with a two-dimensional Gaussian of standard deviation
// radius, as a row pass and a column pass with the one-dimensional Gaussian (the Gaussian is
// separable), truncated at ceil(4 radius) pixels from the centre and scaled to a sum of 1
// (multiscale/plane_filters.h, gaussian_kernel: the truncation leaves out 6.3e-5 of the weight
// along each axis). Borders follow the mirror rule (plane_filters.h, mirror_index). See for
// example R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008),
// section 3.5 (smoothing spatial filters) and section 4.8.3 (Gaussian lowpass filters).
//
// Width. Up to radius 100 (a reach of 400, largest_direct_taps) the sums are taken directly,
// term by term, about 12 radius operations per sample and pass. Beyond it smooth_plane applies
// the same truncated kernel through its wide sums (plane_filters.h): for a short line, where it
// costs less, direct sums of the kernel folded onto the period of the mirrored line (2 (n - 1)
// operations per sample, whatever the radius; at radius 101 for lines up to 113 samples, at 5000
// up to 1145); otherwise the Fourier transform (multiscale/fourier.h), about 5 (N / n) log2 N
// operations per sample and pass and range of magnitudes, for a line of n samples extended by the
// reach on each side to a length rounded up to a power of two N; at radius 1000 on lines of 18000
// samples some 130 operations instead of 12000 for each range. The samples are transformed by
// ranges of magnitudes (2^8 wide where long double has a 64-bit significand, 2^3 where it is
// double, as with the compilers for Windows and ARM macOS), and the result of a range is kept
// only where one of its samples lies within the reach: a pass's sum is then within 3e-8 M of the
// exact one for extended lines of up to 2^20 samples, M the largest magnitude within the sample's
// reach, so a bright sample elsewhere in the line does not disturb a faint result. With the
// rounding of the row sums to float (2^-24 of them, and up to 2^-150 below the smallest normal
// float) a result lies within half a unit in the last place of its float plus 1.2e-7 M + 2^-150
// of the exact blur, M now the largest magnitude within its two-dimensional reach; the direct sums
// keep half a unit plus 6e-8 M + 2^-150. Next to samples without a value, where W is the sum of
// the weights of the usable samples within reach, the allowance is (2.4e-7 M + 2^-150) / W
// (direct: (1.2e-7 M + 2^-150) / W), the errors of the weights' sums included. Both ways lose
// about the same near the smallest normal float: a lone usable sample of 2^-126 among unusable
// ones comes back as 1.000007 times itself at radius 100 and 0.999992 times at radius 100.5.
// Measured with bright samples from 1 to 1e30 times the others, the results differ from the exact
// blur by less than 0.53 units in the last place, as those of the direct sums do; the ranges of
// 2^3 give the same and cost 1.2 to 1.5 times the time of those of 2^8. The wide sums need
// working memory of about 80 bytes per sample of the extended line for each line computed at
// once: 156 MiB at radius 101 and 267 MiB at 5000 on 18739 x 12232 pixels, but 2.4 GiB for an
// image one pixel wide and 2^24 long, 38 times its plane. A
// sample far from every value other than 0 is 0 exactly. The radius goes up to 5000 pixels, a reach
// of 20000 that spans the long side of a large mosaic: a fixed limit rather than one tied to the
// image, since the declaration, the form, scripts and the schema of the MCP tools state one range
// for every image, and on a smaller image a wider blur only tends towards the mean under the mirror
// rule. A reduced copy blurred and enlarged again would cost less still, but its error has no bound
// as small as these.
//
// Special values: samples that are NaN or infinite take no part (normalised convolution,
// plane_filters.h): each result is the weighted mean of the finite samples around it, and the
// special samples themselves keep their values. Nothing is clipped.
//
// On a GPU device the kernel gaussian_smoothing.comp computes the same sums in the same order in
// the prelude's 64-bit arithmetic, tile by tile with a margin of the reach of the Gaussian,
// and gives the CPU's results bit for bit (tolerance 0), special values included. It sums
// directly, so a radius above 100 is computed on the CPU also with a device (the contract of
// compute_on_gpu), as are the previews of the fast variant: the CPU's transform is faster there
// than the direct sums on the device, whose tiles could not hold the margin of a reach in the
// thousands either.

#include "multiscale/plane_filters.h"
#include "process/parallel.h"
#include "processes/gaussian_smoothing.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration gaussian_blur_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "gaussian_blur";
    declaration.label = "Gaussian Blur";
    declaration.summary = "Blurs the image evenly with a Gaussian of the chosen radius.";
    declaration.description =
        "Softens the image: every pixel becomes a weighted average of the pixels around it, "
        "with weights that fall off smoothly with distance (a Gaussian). Radius is the standard "
        "deviation of the Gaussian in pixels; structures smaller than about the radius are "
        "smoothed away, and the blur reaches about four times the radius.\n"
        "\n"
        "It is a tool for preparing masks and other helper images rather than a step for the "
        "picture itself: a blurred copy of an image makes a soft-edged mask, and a slightly "
        "blurred colour image has less colour noise. For noise reduction of the picture, Wavelet "
        "Noise Reduction keeps stars and detail much better.\n"
        "\n"
        "Each channel is blurred on its own. At the borders the image is mirrored. Pixels "
        "without a value (NaN) or with an infinite value keep their value and are left out of "
        "the averages of their neighbours. Values are not clipped.\n"
        "\n"
        "Radius goes up to 5000 pixels, enough to blur a large image into its broad shading. "
        "Above 100 the blur is computed in another way (by Fourier transform, on the processor "
        "also where a graphics card is chosen), whose time grows far more slowly with the radius. "
        "Each result then differs from the exact blur by at most its own rounding to the "
        "precision of the samples plus 1.2e-7 times the largest value within its reach (below "
        "100: 6e-8 times it), so that a bright pixel elsewhere in the image does not disturb a "
        "faint one, and pixels with nothing but 0 within their reach stay exactly 0. Next to "
        "pixels without a value that allowance (then 2.4e-7, below 100: 1.2e-7 times the largest "
        "value) is divided by the share of the blur that falls on pixels with a value, and values "
        "below about 1e-38 can lose a further 1e-45 divided by that share. Above 100 the blur "
        "needs working memory of about 80 bytes for each pixel of a line lengthened by eight "
        "radii, for each line computed at the same time: a fraction of an ordinary image, but "
        "tens of times an image only a pixel wide and millions long.";
    declaration.keeps_size = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // A preview on a reduced copy (ReducedPreview): its radius scales with the pixels.
    declaration.reduced_preview = ReducedPreview::scaled;
    // Bit-identical results; see gaussian_smoothing.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // 32-bit floating point for previews; see gaussian_smoothing_fast.comp.
    declaration.fast_gpu = FastGpuImplementation{.tolerance = detail::fast_gaussian_blur_tolerance,
                                                 .outlier_fraction = 0.0,
                                                 .outweighs_copying = true};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "radius",
            .label = "Radius",
            .help = "The standard deviation (sigma) of the Gaussian, in pixels. The blur reaches "
                    "about four times as far.",
            .kind = RealParameter{.default_value = 2.0,
                                  .minimum = 0.3,
                                  .maximum = 5000.0,
                                  .step = 0.1,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = false,
            .scaling = PixelScaling::length,
            // A sampled Gaussian narrower than this hardly reaches the neighbouring pixels: on
            // block means the blur showed 0.29 of its effect at radius 1.5 and blocks of 4,
            // and 0.97 or more wherever the radius on the copy was at least this.
            .shortest_reduced = 0.75,
        },
    };
    return declaration;
}

/// Samples per block of the loop that restores special samples.
constexpr std::size_t samples_per_block = 1 << 16;

class GaussianBlur final : public Process {
  public:
    GaussianBlur() : Process(gaussian_blur_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const detail::SymmetricKernel kernel = detail::gaussian_kernel(parameters.real("radius"));
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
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
            if (!usable.empty()) {
                detail::parallel_for(plane.size(), samples_per_block, part.part(0.95, 1.0),
                                     [&](std::size_t begin, std::size_t end) {
                                         for (std::size_t i = begin; i < end; ++i) {
                                             if (usable[i] == 0) {
                                                 target[i] = plane[i];
                                             }
                                         }
                                     });
            }
        }
        return output;
    }

    // Beyond the kernels it smooths directly, the device leaves the blur to the CPU (below).
    [[nodiscard]] bool on_gpu_with(const ParameterSet& parameters) const override {
        return detail::smooths_directly(detail::gaussian_kernel(parameters.real("radius")));
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const detail::SymmetricKernel kernel = detail::gaussian_kernel(parameters.real("radius"));
        if (!detail::smooths_directly(kernel)) {
            context.report_processor();
            return compute(input, parameters, context);
        }
        return detail::gaussian_smoothing_on_gpu(input, kernel, std::nullopt, context);
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        const detail::SymmetricKernel kernel = detail::gaussian_kernel(parameters.real("radius"));
        if (!detail::smooths_directly(kernel)) {
            context.report_processor();
            return compute(input, parameters, context);
        }
        return detail::fast_gaussian_smoothing_on_gpu(input, kernel, std::nullopt, context);
    }
};

} // namespace

std::unique_ptr<Process> make_gaussian_blur() { return std::make_unique<GaussianBlur>(); }

} // namespace starbench::processes
