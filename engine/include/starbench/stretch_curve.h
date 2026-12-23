// SPDX-License-Identifier: GPL-3.0-or-later

// The curves of the stretches that map every sample through one curve (midtone_stretch,
// generalised_hyperbolic_stretch, each per target, and, on each channel or on the brightness,
// arcsinh_stretch), as
// the processes compute them: for a user interface that draws the curve and the histogram it
// gives, and for anything else that needs the values without running the process. Also the
// settings arcsinh_stretch finds from an image, for a user interface that fills them in, and
// what the black points of statistical_stretch clip, for one that shows it, and what
// detail_preserving_stretch measures.

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// A target of the stretches whose colour channels can be stretched apart (midtone_stretch and
/// generalised_hyperbolic_stretch), as Curves has its targets: all channels together, or the red,
/// green or blue channel alone. Each target has a stretch of its own, given by parameters of its
/// own: those of all channels without a suffix, those of a single channel with the same
/// identifiers followed by "_red", "_green" or "_blue". The single channels' stretches act first,
/// each on the first, second or third channel of an image of three channels or more, and the
/// stretch of all channels acts on their float result (in the reverse order with the inverse of
/// generalised_hyperbolic_stretch); an image of fewer than three channels has only the stretch of
/// all channels. A single channel whose stretch is the identity (its defaults) has none.
enum class StretchTarget { all, red, green, blue };

/// The suffix of the parameters of a target: "" for all channels, "_red", "_green", "_blue".
[[nodiscard]] std::string_view stretch_target_suffix(StretchTarget target) noexcept;

/// The identifiers of the parameters of all channels that each single channel has as well, in
/// the order of the declaration, for midtone_stretch and generalised_hyperbolic_stretch; empty for
/// other processes.
[[nodiscard]] std::vector<std::string> stretch_target_parameters(std::string_view process);

/// Whether the process applies the stretch of the target to an image of the given number of
/// channels with these parameters: for all channels, always with midtone_stretch (whose defaults
/// clip to 0..1) and unless its curve is the identity with generalised_hyperbolic_stretch; for a
/// single channel, on an image of three channels or more where its stretch is not the identity
/// and, with midtone_stretch, channels_apart is off.
///
/// Throws ParameterError if the set belongs to neither process.
[[nodiscard]] bool stretch_target_applied(const ParameterSet& parameters, StretchTarget target,
                                          std::size_t channels);

/// Whether the stretch of all channels acts before those of the single channels: with the
/// inverse of generalised_hyperbolic_stretch; after them otherwise.
[[nodiscard]] bool stretch_all_channels_first(const ParameterSet& parameters);

/// The value midtone_stretch gives a sample x for its parameters (black_point, midtone,
/// white_point), at each of the positions xs: the same function as the process, which rounds the
/// sample to a float first and the result to a float. Below the black point 0, above the white
/// point 1; NaN gives NaN.
///
/// Throws ParameterError if the set has no such parameters and std::invalid_argument with the
/// process's message if they are no valid combination (the black point not below the white).
[[nodiscard]] std::vector<double> midtone_stretch_values(const ParameterSet& parameters,
                                                         std::span<const double> xs);
/// The same for the stretch of a target alone: its own black point, midtone and white point.
[[nodiscard]] std::vector<double> midtone_stretch_values(const ParameterSet& parameters,
                                                         std::span<const double> xs,
                                                         StretchTarget target);

/// The value generalised_hyperbolic_stretch gives a sample x for its parameters, at each of the
/// positions xs, in double precision: the curve of the chosen kind (the parameter curve, the
/// linear one included), or its inverse if the parameter inverse is on.
/// The process rounds this value once to a float; in its colour mode it applies the curve to the
/// mean of the channels instead of to each sample.
///
/// Throws ParameterError if the set has no such parameters and std::invalid_argument with the
/// process's message if they are no valid combination.
[[nodiscard]] std::vector<double> hyperbolic_stretch_values(const ParameterSet& parameters,
                                                            std::span<const double> xs);
/// The same for the stretch of a target alone: its own curve, forwards or inverse as the
/// parameter inverse says.
[[nodiscard]] std::vector<double> hyperbolic_stretch_values(const ParameterSet& parameters,
                                                            std::span<const double> xs,
                                                            StretchTarget target);

/// The value arcsinh_stretch gives a sample x on its own (Keep colour off, or one channel) at each
/// of the positions xs, with the strength and black point of the parameters (or the ones given):
/// x after the black point, clipped to 0..1, through asinh(s x) / asinh(s), rounded to a float.
/// In the colour mode the process applies this curve to the brightness of each pixel. The
/// parameters that find settings from the image are not looked at.
///
/// Throws ParameterError if the set belongs to another process.
[[nodiscard]] std::vector<double> arcsinh_stretch_values(const ParameterSet& parameters,
                                                         std::span<const double> xs);
[[nodiscard]] std::vector<double> arcsinh_stretch_values(const ParameterSet& parameters,
                                                         std::span<const double> xs,
                                                         double strength, double black_point);

/// The black point and strength with which arcsinh_stretch stretches an image, and what it says
/// about them.
struct ArcsinhSettings {
    double black_point = 0.0;
    double strength = 0.0;
    /// The sentences the process reports for a log when it finds them; empty for given values.
    std::vector<std::string> notes;
};

/// The settings arcsinh_stretch uses for the image with these parameters: the given black point
/// and strength, or those it finds from the image (Black point from Sky background, Strength
/// from Background target), exactly as the process finds them, rounded to the decimals of the
/// parameters. Applying the process with these values given gives the same result.
///
/// Throws ParameterError if the set belongs to another process, and ProcessError with the
/// process's message where it refuses the image (an empty image, a background at or below the
/// black point); ProcessCancelled when the context's flag is set.
[[nodiscard]] ArcsinhSettings arcsinh_stretch_settings(const Image& image,
                                                       const ParameterSet& parameters,
                                                       const ExecutionContext& context = {});

/// The identifier of the process Statistical Stretch.
inline constexpr std::string_view statistical_stretch_identifier = "statistical_stretch";

/// What one black point of statistical_stretch clips to black: the samples above 0 at or below
/// it, which the stretch makes 0, so that what they held is lost. Samples at or below 0 are not
/// counted: they are black before the stretch already (the empty border of a registered image).
struct BlackPointClip {
    /// What the black point belongs to: "image" (an image of one channel); with the channels
    /// each on their own "red", "green", "blue" (three channels) or "channel 1", "channel 2", ...
    /// (another number); "linked" (the linked channels, also the linked part of the luminance
    /// mode) and "luminance" (the luminance of each pixel).
    std::string subject;
    double black_point = 0.0;
    /// The finite samples above 0 that lie at or below the black point; for the luminance, the
    /// pixels whose luminance does.
    std::uint64_t clipped = 0;
    /// The finite samples above 0 that the sky is measured on (for linked channels those of all
    /// of them together); for the luminance, the pixels whose luminance is finite and above 0.
    std::uint64_t counted = 0;

    /// clipped / counted, from 0 to 1; 0 where nothing is counted.
    [[nodiscard]] double share() const noexcept {
        return counted == 0 ? 0.0 : static_cast<double>(clipped) / static_cast<double>(counted);
    }
};

/// The black points of statistical_stretch for an image and what each clips, in the order of
/// its messages: one per channel that has a sample above 0 with the channels each on their own,
/// one for linked channels (or for an image of one channel), and in the luminance mode of an
/// image of three channels or more the linked one and the luminance's. The process reports them
/// as findings, a std::shared_ptr<const BlackPointClipping>.
struct BlackPointClipping {
    std::vector<BlackPointClip> black_points;
};

/// The black points statistical_stretch finds for the image with these parameters, measured
/// exactly as the process measures them, and what each clips; for a user interface that shows
/// it before the process is applied.
///
/// Throws ParameterError if the set belongs to another process, and ProcessError with the
/// process's message where it refuses the image (no sample above 0, a sky at or above 1; in a
/// composite below an adjustment layer such a sky gives no black points instead, since the image
/// stays as it is); ProcessCancelled when the context's flag is set.
[[nodiscard]] BlackPointClipping statistical_stretch_clipping(const Image& image,
                                                              const ParameterSet& parameters,
                                                              const ExecutionContext& context = {});

/// The identifier of the process Detail-Preserving Stretch.
inline constexpr std::string_view detail_preserving_stretch_identifier =
    "detail_preserving_stretch";

/// What detail_preserving_stretch measures on an image and the curve it derives from it. The
/// process reports it as findings, a std::shared_ptr<const DetailPreservingSettings>.
struct DetailPreservingSettings {
    /// What each channel was lowered by to make the sky neutral (Neutral background), one per
    /// channel; all 0 otherwise and for a one-channel image.
    std::vector<double> offsets;
    /// The sky of the brightness (after the offsets): the median of its samples above 0, and its
    /// noise width measured on the darker half of them.
    double sky = 0.0;
    double noise = 0.0;
    /// The black point, Shadow clipping noise widths below the sky.
    double black_point = 0.0;
    /// The sky after the black point, (sky - black point) / (1 - black point).
    double background = 0.0;
    /// The midtone of the curve that brings that sky to Background target: the midtone transfer
    /// function of Histogram Stretch with that midtone is the curve of every pixel whose
    /// surroundings are as dark as the sky.
    double midtone = 0.0;
    /// The brightness after the black point at which bright areas take half of their full
    /// adaptation (Contrast recovery moves it up); 0 where all are adapted alike.
    double knee = 0.0;
    /// The sky after the black point lies at or above Background target: the image looks
    /// stretched already and is left as it is.
    bool unchanged = false;
    /// The sentences the process reports for a log.
    std::vector<std::string> notes;
};

/// What detail_preserving_stretch measures on the image with these parameters, exactly as the
/// process measures it, for a user interface that shows it before Apply.
///
/// Throws ParameterError if the set belongs to another process, and ProcessError with the
/// process's message where it refuses the image (no sample above 0, a sky at or above 1);
/// ProcessCancelled when the context's flag is set.
[[nodiscard]] DetailPreservingSettings
detail_preserving_stretch_settings(const Image& image, const ParameterSet& parameters,
                                   const ExecutionContext& context = {});

} // namespace starbench
