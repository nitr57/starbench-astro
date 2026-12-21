// SPDX-License-Identifier: GPL-3.0-or-later

// colour_balance: multiplies each colour channel by a factor, the manual white balance.
//
// Multiplying the channels of a linear image by separate factors is the von Kries coefficient
// rule of white balance: each channel's response is scaled on its own (described in G. Wyszecki
// and W. S. Stiles, "Color Science", 2nd ed., Wiley 1982, in the treatment of chromatic
// adaptation).
// With "keep brightness" the factors are divided by their mean, so that a grey pixel keeps the
// mean of its channels, the brightness measure that arcsinh_stretch uses as well.
//
// On a GPU device the same products are computed by the kernel channel_scale.comp, in the prelude's
// 64-bit arithmetic, which gives the CPU's results bit for bit (tolerance 0).

#include "gpu/tiled_kernel.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/channel_scale.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

RealParameter factor_kind() {
    return RealParameter{.default_value = 1.0,
                         .minimum = 0.01,
                         .maximum = 100.0,
                         .step = 0.001,
                         .scale = ControlScale::logarithmic,
                         .unit = "",
                         .decimals = 3};
}

ProcessDeclaration colour_balance_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "colour_balance";
    declaration.label = "Colour Balance";
    declaration.summary = "Multiplies the red, green and blue channels by factors of your choice: "
                          "the manual white balance.";
    declaration.description =
        "Makes the image warmer, cooler or less green by multiplying every sample of the red "
        "channel by Red, of the green channel by Green and of the blue channel by Blue. A factor "
        "above 1 strengthens a channel, below 1 weakens it, and 1 leaves it as it is.\n"
        "\n"
        "Use it on the linear image, before stretching, when the colours are off as a whole: a "
        "camera that records more green than red and blue, a filter that dims one channel, or "
        "stars that should be white but look tinted. Making the sky background neutral grey is a "
        "different task, done by Neutral Background, which works on the background level rather "
        "than on the whole range of brightness. Typical factors lie between 0.5 and 2.\n"
        "\n"
        "With Keep brightness on, the three factors are scaled by the same amount so that their "
        "mean is 1: only the balance between the channels changes, and a grey pixel keeps its "
        "brightness (the mean of its channels).\n"
        "\n"
        "Values are not clipped: a strengthened channel may go above 1 (white) and is clipped "
        "only when the image is stretched or saved as integers. Pixels without a value stay "
        "without a value, and infinite values stay infinite. A mono image is left as it is; in "
        "an image with more than three channels, the channels after the third are left as they "
        "are, and an image with two channels uses Red and Green.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every pixel is mapped on its own.
    declaration.pointwise = true;
    declaration.keeps_linearity = true;
    // Bit-identical results; see channel_scale.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // 32-bit floating point for previews; see channel_scale_fast.comp.
    declaration.fast_gpu = FastGpuImplementation{.tolerance = detail::fast_channel_scale_tolerance,
                                                 .outlier_fraction = 0.0,
                                                 .outweighs_copying = false};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "red",
            .label = "Red",
            .help = "Factor for the red channel. Above 1 makes the image redder, below 1 less "
                    "red. 1 leaves the channel as it is.",
            .kind = factor_kind(),
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "green",
            .label = "Green",
            .help = "Factor for the green channel. Below 1 removes a green tint, which many "
                    "colour cameras give. 1 leaves the channel as it is.",
            .kind = factor_kind(),
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "blue",
            .label = "Blue",
            .help = "Factor for the blue channel. Above 1 makes the image bluer, below 1 warmer. "
                    "1 leaves the channel as it is.",
            .kind = factor_kind(),
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "keep_brightness",
            .label = "Keep brightness",
            .help = "On: the factors are scaled together so that their mean is 1, which changes "
                    "only the colour and keeps the brightness of grey pixels. Off: the factors "
                    "are used as given, so raising one also brightens the image.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
        },
    };
    return declaration;
}

/// Samples per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 16U;

class ColourBalance final : public detail::PointwiseAdjustment {
  public:
    ColourBalance() : PointwiseAdjustment(colour_balance_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::vector<double> factors = factors_for(input.channels(), parameters);
        // Every sample is written by the loop below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane = input.plane_size();
        detail::parallel_for(
            source.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                // A block may cross from one plane into the next.
                for (std::size_t i = begin; i < end;) {
                    const std::size_t channel = i / plane;
                    const std::size_t stop = std::min(end, (channel + 1) * plane);
                    const double factor = factors[channel];
                    if (factor == 1.0) {
                        // Copied, so that every bit stays (the payload of NaN included).
                        std::copy(source.begin() + static_cast<std::ptrdiff_t>(i),
                                  source.begin() + static_cast<std::ptrdiff_t>(stop),
                                  target.begin() + static_cast<std::ptrdiff_t>(i));
                        i = stop;
                        continue;
                    }
                    for (; i < stop; ++i) {
                        // NaN and infinities pass through the product unchanged
                        // (the factor is finite and above 0).
                        target[i] = detail::float_result(static_cast<double>(source[i]) * factor);
                    }
                }
            });
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        return detail::scale_channels_on_gpu(input, scales_for(input.channels(), parameters),
                                             context);
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        return detail::fast_scale_channels_on_gpu(input, scales_for(input.channels(), parameters),
                                                  context);
    }

  private:
    [[nodiscard]] std::optional<detail::TileOperation>
    operation(std::size_t channels, const ParameterSet& parameters) const override {
        return detail::channel_scale_operation(scales_for(channels, parameters));
    }

    /// The scales of the GPU implementations: a copy where the factor is 1.
    static std::vector<detail::ChannelScale> scales_for(std::size_t channels,
                                                        const ParameterSet& parameters) {
        std::vector<detail::ChannelScale> scales;
        for (const double factor : factors_for(channels, parameters)) {
            scales.push_back({.form = factor == 1.0 ? detail::ChannelScale::Form::copy
                                                    : detail::ChannelScale::Form::scale,
                              .factor = factor,
                              .offset = 0.0});
        }
        return scales;
    }

    /// The factor of every channel: 1 for a mono image and for channels after the third.
    static std::vector<double> factors_for(std::size_t channels, const ParameterSet& parameters) {
        std::vector<double> factors(channels, 1.0);
        if (channels < 2) {
            return factors;
        }
        const std::array<double, 3> given{parameters.real("red"), parameters.real("green"),
                                          parameters.real("blue")};
        const std::size_t used = channels < 3 ? channels : 3;
        double sum = 0.0;
        for (std::size_t c = 0; c < used; ++c) {
            factors[c] = given[c];
            sum += given[c];
        }
        if (parameters.boolean("keep_brightness")) {
            const double mean = sum / static_cast<double>(used);
            for (std::size_t c = 0; c < used; ++c) {
                factors[c] /= mean;
            }
        }
        return factors;
    }
};

} // namespace

std::unique_ptr<Process> make_colour_balance() { return std::make_unique<ColourBalance>(); }

} // namespace starbench::processes
