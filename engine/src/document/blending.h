// SPDX-License-Identifier: GPL-3.0-or-later

// Blend modes of layers: the blended sample B(below, layer) of each mode, and the pass that
// blends two images and mixes the result with the one below by a weight per pixel (see BlendMode
// in starbench/layer.h and the rules at the top of starbench/document.h).

#pragma once

#include "document/mixing.h"

#include <starbench/layer.h>
#include <starbench/process.h>

#include <array>
#include <cstddef>

namespace starbench::detail {

/// The blended sample of a mode that acts on each channel alone, or of hue, saturation, colour
/// and luminosity on a channel that is treated as grey (hue, saturation and colour give below,
/// luminosity gives layer).
[[nodiscard]] float blend_sample(BlendMode mode, float below, float layer) noexcept;

/// The blended pixel of hue, saturation, colour or luminosity for a pixel of three channels (red,
/// green, blue); other modes act on each channel alone.
[[nodiscard]] std::array<float, 3> blend_colour_pixel(BlendMode mode,
                                                      const std::array<float, 3>& below,
                                                      const std::array<float, 3>& layer) noexcept;

/// Blends planar images of plane_size pixels and the given number of channels and mixes the
/// result with below: out = mix(below, B(below, above), weights.at(pixel)) for every sample, with
/// B the blended sample of the mode. below may be null, which stands for black (every sample +0).
/// out may be the same buffer as above (blending in place), but must not overlap below
/// otherwise. For the normal mode this is exactly mix_images. Runs with detail::parallel_for
/// over blocks of pixels, so the result does not depend on the number of threads; honours
/// progress and cancellation as parallel_for does.
void blend_images(const float* below, const float* above, float* out, std::size_t plane_size,
                  std::size_t channels, BlendMode mode, const MixWeights& weights,
                  const ExecutionContext& context);

} // namespace starbench::detail
