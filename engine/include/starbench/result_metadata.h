// SPDX-License-Identifier: GPL-3.0-or-later

// The header of an image made from other images: a combination of channels, a channel or
// component taken out of a colour image, a stack of frames, the stars a star removal took out.
// One rule for every producer, so that an astrometric solution and the facts of the
// acquisition travel with the pixels wherever the result's pixels lie where the sources' do.
//
// The astrometric solution (starbench/world_coordinates.h) is carried over when
// - every source that has one has the result's width and height, and
// - where only some sources have one, every source has that size (registered channels, of
//   which only some were solved), and
// - the solutions of the sources that have one show the same field: over the corners and the
//   centre of the result, the pixel where one puts the sky of a pixel of the other is at most
//   same_field_share of the diagonal (at least least_same_field_pixels) away from it. Beyond
//   solution_agreement_pixels a note says by how much they differ.
// It is then the first one in the order of the sources (luminance, red, green, blue for a
// combination of channels), with its keywords as that source writes them. Otherwise the result
// has none, and the notes say why: which sources differ and by how much, or which source has
// another size. A wrong solution is worse than none.
//
// The other keywords, in the order of the first source:
// - a keyword is kept when every source has it with the same value (numbers compare as
//   numbers, texts without trailing blanks), such as OBJECT, TELESCOP, FOCALLEN, XPIXSZ,
//   XBINNING, or an EXPTIME that every source has alike; one that differs, such as DATE-OBS or
//   the EXPTIME of stacks of different exposures, is left out rather than taken from one source,
//   so that no time is invented;
// - the approximate pointing (RA, DEC, OBJCTRA, OBJCTDEC) is kept from the first source when
//   every source has it: it only starts a plate solver, and sources of one field point at the
//   same sky within their dithering;
// - COMMENT and HISTORY entries are kept when every source has the same entry; the producer
//   adds its own HISTORY after them;
// - a colour image made from one-channel images (colour_from_channels) gets neither FILTER nor
//   NCOMBINE, which describe a channel, not the colour image, nor the filters of channels of a
//   source made by combining (FILTER_R, FILTER_G, FILTER_B), which the producer writes anew.
// With a single source of the result's size, every keyword is kept as it is.

#pragma once

#include <starbench/image.h>
#include <starbench/world_coordinates.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench {

/// One image a result is made from: its header, its size and the name messages give it.
struct MetadataSource {
    /// Must not be null and must outlive the call.
    const ImageMetadata* metadata = nullptr;
    std::string name;
    std::size_t width = 0;
    std::size_t height = 0;
};

/// The largest distance in pixels at which two solutions count as the same without a note.
inline constexpr double solution_agreement_pixels = 0.5;

/// The largest distance at which two solutions still show the same field, as a share of the
/// result's diagonal and in pixels at least: solutions of registered images found one by one
/// differ by less (most at the corners, where few stars hold the distortion), images that
/// were not registered differ by their dithering.
inline constexpr double same_field_share = 0.002;
inline constexpr double least_same_field_pixels = 5.0;

/// Whose solution a result gets, by the rule at the top of this file.
struct CarriedSolution {
    /// The source whose solution the result gets; nothing when it gets none.
    std::optional<std::size_t> source;
    /// Sentences for a log when the sources have a solution that the result does not get,
    /// naming the sources and the distances; empty otherwise.
    std::vector<std::string> notes;
};

/// The largest distance in pixels, over the corners and the centre of an image of the size,
/// between a pixel and where the second solution puts the sky that the first one gives that
/// pixel; infinite where the second one cannot place it.
[[nodiscard]] double solution_difference(const WorldCoordinates& first,
                                         const WorldCoordinates& second, std::size_t width,
                                         std::size_t height);

/// Whose astrometric solution a result of width x height pixels made from the sources gets.
[[nodiscard]] CarriedSolution carried_solution(std::span<const MetadataSource> sources,
                                               std::size_t width, std::size_t height);

/// The header of a result.
struct ResultMetadata {
    /// The header keywords; no ICC profile and no display function, which the producer decides.
    ImageMetadata metadata;
    /// The source whose solution the result has, if it has one.
    std::optional<std::size_t> solution_source;
    /// As CarriedSolution::notes.
    std::vector<std::string> notes;
};

/// The header of a result of width x height pixels made from the sources, in their order, by the
/// rules at the top of this file. Throws std::invalid_argument for an empty list or a source
/// without metadata.
[[nodiscard]] ResultMetadata result_metadata(std::span<const MetadataSource> sources,
                                             std::size_t width, std::size_t height,
                                             bool colour_from_channels = false);

/// The header of a result made from one image of the same size: every keyword of it.
[[nodiscard]] ImageMetadata result_metadata(const Image& source);

} // namespace starbench
