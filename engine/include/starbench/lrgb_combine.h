// SPDX-License-Identifier: GPL-3.0-or-later

// LRGB combination: a colour image whose lightness comes from a luminance image (L) and whose
// colour comes from red, green and blue images (R, G, B) or from the colour image itself, with
// transfer curves for the lightness and the saturation and a chrominance noise reduction, in CIE
// L*a*b*. The process "lrgb_combination" (find_process) does it to a colour image: its parameters
// name the other images (TextParameter::names_image, each optional), which it reads through
// ExecutionContext::images, and the image's own channels and lightness stand in for those not
// named; lrgb_combine below makes a new image from red, green and blue images. The method, the
// colour space and what is reconstruction are described in the header comment of
// processes/lrgb_combination.cpp and in docs/architecture.md, section "LRGB Combination".

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view lrgb_process_identifier = "lrgb_combination";

/// The parameters that name its other images, in this order: each the name of a one-channel
/// image of the size of the colour image, or empty for none.
inline constexpr std::string_view lrgb_luminance_parameter = "luminance";
inline constexpr std::string_view lrgb_red_parameter = "red";
inline constexpr std::string_view lrgb_green_parameter = "green";
inline constexpr std::string_view lrgb_blue_parameter = "blue";

/// Why lrgb_combine cannot make an image with these parameters, for the user; empty if it can:
/// red, green and blue must each be named (the luminance is optional), and the named images,
/// given by their names and sizes, must pass Process::check_images for a colour image of the red
/// image's size. A named image that images lacks is not checked. Throws ParameterError if the
/// set belongs to another process.
[[nodiscard]] std::string lrgb_new_image_problem(const ParameterSet& parameters,
                                                 std::span<const NamedImageSize> images);

/// The header of an image of that name where it is not the image's own (the header of a document
/// whose render the image is), or null for the image's own.
using HeaderSource = std::function<const ImageMetadata*(std::string_view name)>;

/// A new colour image from the red, green and blue images that the parameters name and, if they
/// name one, a luminance image, read through the context (ExecutionContext::images, each once):
/// the result of the process with these parameters on an image whose three channels the red,
/// green and blue images replace. The header is that of result_metadata
/// (starbench/result_metadata.h) for the images in the order luminance, red, green, blue (from
/// headers where it gives one), as a colour image made from channels, with a HISTORY entry that
/// names them; why their solution was not carried over goes to the context's messages. Throws
/// ProcessError with the message of lrgb_new_image_problem, or when the context gives no images
/// or not one that is named; ParameterError for parameters of another process or that fail its
/// check; and ProcessCancelled.
[[nodiscard]] Image lrgb_combine(const ParameterSet& parameters, const ExecutionContext& context,
                                 const HeaderSource& headers = {});

} // namespace starbench
