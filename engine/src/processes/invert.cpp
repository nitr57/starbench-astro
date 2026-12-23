// SPDX-License-Identifier: GPL-3.0-or-later

// invert: every sample v becomes 1 - v, the negative of the image.
//
// For 2^-26 <= |v| <= 2^26 the difference is exact in double. Below 1 in magnitude the
// float v is then a multiple of 2^-49, and above it a multiple of 2^-23, so the difference
// fits in 53 bits. Outside that range the smaller operand is less than a quarter of the float
// spacing towards the result. Even after rounding in double the nearest float is still 1 for
// tiny v and -v for large v. Thus float_result gives the nearest float to 1 - v in all cases.
//
// The difference is exact even in float for v from 0.5 to 2 and for multiples of 2^-24 from
// 0 to 1. There inverting twice gives v back bit for bit, apart from -0, which comes back as
// +0. A value from 0 to 0.5 has finer steps than its inverse. Inverting twice gives it back
// within 2^-25. Other values come back within the rounding of the two differences. NaN stays
// NaN, an infinity changes sign and nothing is clipped. For example, 1.25 becomes -0.25.
// Every channel is inverted, also of a mono image and the channels after the third, since the
// channels of an image are all image data.
//
// On a GPU device the same results come from the kernel channel_scale.comp with the factor -1 and
// the offset 1. Since v * (-1) is exact, the sum rounds to the same double and then the same
// float as on the CPU (tolerance 0). There is no fast variant for previews: the fast
// kernel keeps infinities as they are, which is right only for factors above 0, and inverting
// costs less than taking the image to the device.

#include "gpu/tiled_kernel.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/channel_scale.h"

#include <starbench/process.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration invert_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "invert";
    declaration.label = "Invert";
    declaration.summary = "Turns the image into its negative: black becomes white and white "
                          "black, every value v becomes 1 - v.";
    declaration.description =
        "Replaces every sample v of every channel by 1 - v: black becomes white, white becomes "
        "black, and the colours become their complements. Inverting twice gives the image back "
        "within rounding.\n"
        "\n"
        "Faint structure is often easier to see dark on a light ground: invert a stretched mono "
        "image, such as a hydrogen-alpha stack, to look for faint nebulosity, dark dust or the "
        "edges of a galaxy's halo, and invert it again before you go on. Inverting a mask turns "
        "what it showed into what it hides. Choose Layer › Edit Mask to apply Invert to the mask "
        "of the active layer. Like every process, Invert acts only where the selection "
        "selects.\n"
        "\n"
        "An inverted image is no longer linear data: its values fall where the light rises. The "
        "automatic display stretch does not brighten an image whose background is already bright, "
        "and an inverted deep-sky image is one; a display stretch that you set yourself keeps "
        "acting on it.\n"
        "\n"
        "Values are not clipped: a value above 1 becomes negative and a negative value becomes "
        "larger than 1. Pixels without a value stay without a value, and an infinite value "
        "becomes infinite with the other sign. Inverting twice gives values from 0.5 to 1 back "
        "exactly; values below 0.5 are stored more finely than their inverses and may come back "
        "different in the last digit, by at most 0.00000003.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every sample is mapped on its own.
    declaration.pointwise = true;
    // The samples fall where the light rises: the result is no longer the linear measure of the
    // light that the display stretch brightens, and a display function stored for the linear
    // image would show the inverted one wrongly.
    declaration.keeps_linearity = false;
    // Bit-identical results; see channel_scale.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    return declaration;
}

/// Samples per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 16U;

class Invert final : public detail::PointwiseAdjustment {
  public:
    Invert() : PointwiseAdjustment(invert_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& /*parameters*/,
                                const ExecutionContext& context) const override {
        // Every sample is written by the loop below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        detail::parallel_for(
            source.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    target[i] = detail::float_result(1.0 - static_cast<double>(source[i]));
                }
            });
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const auto step = operation(input.channels(), parameters);
        return detail::run_tile_kernel(input, step->kernel, step->parameters, context);
    }

    [[nodiscard]] std::optional<detail::TileOperation>
    operation(std::size_t channels, const ParameterSet& /*parameters*/) const override {
        const std::vector<detail::ChannelScale> scales(
            channels, detail::ChannelScale{.form = detail::ChannelScale::Form::scale_offset,
                                           .factor = -1.0,
                                           .offset = 1.0});
        return detail::channel_scale_operation(scales);
    }
};

} // namespace

std::unique_ptr<Process> make_invert() { return std::make_unique<Invert>(); }

} // namespace starbench::processes
