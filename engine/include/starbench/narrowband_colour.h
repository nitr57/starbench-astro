// SPDX-License-Identifier: GPL-3.0-or-later

// Add Narrowband: colours a one-channel image, such as an H-alpha or O III stack, by a hue and a
// strength and puts it into a colour image of the same size in one step. The process
// "add_narrowband" (find_process) acts on the colour image; its parameter "source" names the
// one-channel image, which it reads through ExecutionContext::images (in the program an open
// image, on the command line a file). The colour is that of combine_channels
// (starbench/channels.h, ChannelColour): the source s, less its background level b, is weighted
// in each channel k by w_k = strength x the hexcone colour of the hue, and combined with the
// colour image's channel x_k:
//
//     add      x_k + w_k (s - b)                       linear images (the default)
//     screen   x_k + c (1 - x_k), c = w_k (s - b) limited to 0..1     stretched images
//     lighten  max(x_k, w_k (s - b))                   only where it brightens
//
// A channel whose weight is 0 stays as it is, bit for bit. The background level is measured on
// the source (a clipped median, as neutral_background measures it) unless the source is declared
// free of it. The method, its sources and the tests are in processes/add_narrowband.cpp and in
// docs/architecture.md, section "Add Narrowband".
//
// The result depends on the source throughout: the process does not settle the image it reads
// into other parameters (ProcessDeclaration::settles_images), so a document keeps the result of
// its step, which the user can undo like any other.

#pragma once

#include <string_view>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view add_narrowband_identifier = "add_narrowband";

/// The parameter that names the one-channel image to add.
inline constexpr std::string_view add_narrowband_source_parameter = "source";

/// The parameter of the saturation of the colour, and the keyword of the saturation of a colour in
/// the Python functions; a name that is also the identifier of the process Saturation, which the
/// Python package's own code never names.
inline constexpr std::string_view add_narrowband_saturation_parameter = "saturation";

} // namespace starbench
