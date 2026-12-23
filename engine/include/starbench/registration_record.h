// SPDX-License-Identifier: GPL-3.0-or-later

// The registration record: what a run of register_frames found, in a file of Starbench's own, so
// that an integration that resamples the frames itself, such as a drizzle integration, can map
// the pixels of the frames onto the reference without matching their stars again. It holds the
// reference and its size
// and, for every frame, its file, its size, what happened to it and its transformation from the
// reference to the frame: the matrix and, if one was fitted, the distortion model with its
// nodes and weights, and where the colour channels were aligned each by itself, the shift and
// scale of each channel. docs/formats/registration-record.md describes the file.

#pragma once

#include <starbench/image.h>
#include <starbench/registration.h>

#include <cstddef>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// A frame of a registration record.
struct RecordedFrame {
    std::filesystem::path input;
    /// The registered frame written, if one was.
    std::filesystem::path output;
    RegisteredFrame::Status status = RegisteredFrame::Status::not_started;
    /// Why it failed or was rejected.
    std::string error;
    bool is_reference = false;
    /// The size of the frame; 0 if it could not be read.
    std::size_t width = 0;
    std::size_t height = 0;
    /// The transformation from the reference to the frame, for registered frames.
    FrameTransform transform;
    /// The fitted stars, and their median FWHM (pixels) and elongation; NaN if not measured.
    std::size_t stars = 0;
    double median_fwhm = std::numeric_limits<double>::quiet_NaN();
    double median_elongation = std::numeric_limits<double>::quiet_NaN();
    /// For registered frames: the pairs of stars and their residual (RMS, pixels).
    std::size_t pairs = 0;
    double rms_residual = 0.0;
    /// For registered colour frames whose channels were aligned each by itself: each channel
    /// against the transformation (RegisteredFrame::channels); the transformation of channel c
    /// is channel_transform(transform, channels[c], width, height). Empty otherwise.
    std::vector<ChannelAlignment> channels;
    /// Detected candidates for weight formulas. Older records have only the fitted count.
    std::optional<std::size_t> candidates = std::nullopt;
};

struct RegistrationRecord {
    /// The file of the reference; empty where the reference was an open image of a program
    /// (reference_image), given in memory or written to a file for the run only.
    std::filesystem::path reference;
    std::size_t reference_width = 0;
    std::size_t reference_height = 0;
    /// The name of the open image that was the reference (RegistrationOutput::reference_image);
    /// empty for a reference file.
    std::string reference_image;
    /// The header keywords of that open image as the run took it, with its astrometric solution:
    /// what an integration takes from the reference, such as the header of a drizzle
    /// integration. Empty for a reference file, whose header is in the file.
    std::vector<HeaderKeyword> reference_keywords;
    std::vector<RecordedFrame> frames;
};

/// The transformation of each channel of a frame whose channels were aligned each by itself:
/// channel_transform of the frame's transformation and each of its channels, in the frame's
/// size. Empty for a frame without channels.
[[nodiscard]] std::vector<FrameTransform> channel_transforms(const RecordedFrame& frame);

/// The record of a report of register_frames.
[[nodiscard]] RegistrationRecord registration_record(const RegistrationReport& report);

/// The record as the text of its file (JSON, UTF-8), every number written so that it reads back
/// as the same double.
[[nodiscard]] std::string registration_record_text(const RegistrationRecord& record);

/// Writes the record to a file, under a temporary name renamed when complete. Throws
/// ImageIoError if it cannot be written.
void write_registration_record(const RegistrationRecord& record, const std::filesystem::path& path,
                               const BeforePublish& before_publish = {}, bool replace = true);

/// Reads a record from the text of its file. Throws ProcessError with a message that says what
/// is wrong for text that is no record, a newer version, or values that do not fit.
[[nodiscard]] RegistrationRecord parse_registration_record(std::string_view text);

/// Reads a record file. Throws ImageIoError if it cannot be read, and as
/// parse_registration_record.
[[nodiscard]] RegistrationRecord read_registration_record(const std::filesystem::path& path);

} // namespace starbench
