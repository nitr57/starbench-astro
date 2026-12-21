// SPDX-License-Identifier: GPL-3.0-or-later

// The memory that calibrating a frame and measuring its noise and PSF signal take, for the memory
// budget of calibrate_frames (starbench/calibration.h): the most each step holds at one time,
// counted from the buffers it makes (tests/frame_memory_test.cpp measures them).

#pragma once

#include <cstddef>

namespace starbench::detail {

/// The most memory measure_psf_signal (starbench/psf_signal.h) holds at one time for a frame of
/// the size and channels on threads threads, in bytes, besides the frame: a copy of the channel
/// measured, for a frame of several, and what find_star_candidates holds for it
/// (star_candidates_memory in stars/star_detection.h), which is more than the fits of the stars
/// and the distances below the background take after it. masked: some samples are not finite.
[[nodiscard]] std::size_t psf_signal_memory(std::size_t width, std::size_t height,
                                            std::size_t channels, bool masked,
                                            unsigned threads) noexcept;

/// A frame of calibrate_frames, for its memory.
struct CalibrationFrameShape {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 1;
    /// Bytes of the frame while it is calibrated: the samples as loaded, and with overscan the
    /// cut-out as well; 0 for width x height x channels floats.
    std::size_t frame_bytes = 0;
    /// The noise is measured on the four places of a CFA, and no PSF signal.
    bool cfa = false;
    /// What is measured and corrected.
    bool noise = true;
    bool defects = false;
    /// The most threads one frame works on.
    unsigned threads = 1;
};

/// The most memory one frame of calibrate_frames holds at one time, in bytes: the frame, which is
/// calibrated in its own samples, and the most of what it needs besides at any one time: as much
/// again for reading and writing its file; with defect correction the differences and kinds of a
/// plane; with the noise the noise of its planes (noise_support_memory in
/// multiscale/noise_estimate.h, and the mask of a plane, and a copy of each place of a CFA) and
/// then the PSF signal (psf_signal_memory). The samples are taken to be not all finite, which a
/// frame shows only once it is calibrated.
[[nodiscard]] std::size_t calibration_frame_memory(const CalibrationFrameShape& shape) noexcept;

/// The frames calibrate_frames calibrates at once: as many as the budget holds besides the masters
/// at frame_memory bytes each, at most one per thread and one per frame, and at least one.
[[nodiscard]] std::size_t calibration_frames_at_once(std::size_t budget, std::size_t masters,
                                                     std::size_t frame_memory, unsigned threads,
                                                     std::size_t frames) noexcept;

} // namespace starbench::detail
