// SPDX-License-Identifier: GPL-3.0-or-later

// Pixel Math with other images. The process "pixel_math" (find_process) computes every sample of
// an image from an expression; image("name") in the expression reads another image of the same
// width and height by its name, which the process gets through ExecutionContext::images (in the
// program the open images, on the command line files). The language is described in
// processes/pixel_math_language.h and in docs/architecture.md, section "Pixel Math".
//
// Applied as a process, the result replaces the image and keeps its channels. pixel_math_new_image
// below makes a new image instead and leaves the image computed from as it is; its channels
// follow the expression (pixel_math_new_image_channels), so that three grey images can make a
// colour image: by_channel(image("SII"), image("Ha"), image("OIII")).

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view pixel_math_identifier = "pixel_math";

/// How an expression names the image of that name: image("name"), a quotation mark in the name
/// doubled.
[[nodiscard]] std::string pixel_math_image_reference(std::string_view name);

/// The message with which Pixel Math refuses a name that no image has.
[[nodiscard]] std::string pixel_math_missing_image(std::string_view name);

/// The number of channels of a new image made with these parameters from an image of the given
/// size, with the other images given by their names and sizes: the number of values of
/// by_channel where the expression has it (one for a grey image, three for a colour image);
/// otherwise the most channels among the image computed from and the other images the
/// expression reads without naming a channel, so that a grey image and a colour image make a
/// colour image. An image that images lacks counts as grey. For an expression with a mistake,
/// the channels of the image computed from. Throws ParameterError if the set belongs to another
/// process.
[[nodiscard]] std::size_t pixel_math_new_image_channels(const ParameterSet& parameters,
                                                        const ImageSize& size,
                                                        std::span<const NamedImageSize> images);

/// Why pixel_math_new_image cannot make an image with these parameters from an image of the given
/// size, for the user; nothing if it can, as far as the images given by their names and sizes
/// tell (an image that images lacks is not checked): the process's check, the other images'
/// width and height, and the mistakes that depend on the channels. Throws ParameterError if the
/// set belongs to another process.
[[nodiscard]] std::optional<std::string>
pixel_math_new_image_problem(const ParameterSet& parameters, const ImageSize& size,
                             std::span<const NamedImageSize> images);

/// The new image: the expression computed from image, which stays as it is, with the channels of
/// pixel_math_new_image_channels, the width and height of image and its metadata (without its
/// colour profile when the channels differ). The other images come from context.images. Refuses
/// as Process::apply does (ParameterError, ProcessError, ProcessCancelled), with the problems of
/// pixel_math_new_image_problem.
[[nodiscard]] Image pixel_math_new_image(const Image& image, const ParameterSet& parameters,
                                         const ExecutionContext& context = {});

} // namespace starbench
