// SPDX-License-Identifier: GPL-3.0-or-later

// The progress of a save (save_image, save_project) as the share of its expected time: the work
// done and the work still expected are both counted in the time they took on the computer the
// costs below were measured on, so that a step that is slow per byte, such as reading the file
// back for its digest, has the share of the time it takes rather than none. Internal.

#pragma once

#include "external/sha256.h"

#include <starbench/process.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace starbench::detail {

/// What the steps of a save cost, in nanoseconds per byte. Measured with tests/
/// engine_benchmark_save.cpp ("engine_benchmark save") on a workstation with 32 cores and a
/// solid-state disk, saving a colour image of 24 megapixels with 2 to 24 pixel layers of noise
/// (which compresses to about 84 %) and of gradients (which compresses to almost nothing), and
/// as a picture. Only their ratios matter; on another computer they differ (a slower disk, fewer
/// cores), and the fraction is then less exact.
namespace save_cost {
/// The XXH64 of a project's composite (its composite hash).
inline constexpr double hash = 0.11;
/// Writing the project's composite, including passing its complete pieces to the disk.
inline constexpr double copy = 0.58;
/// Converting and writing a picture's samples (FITS 0.28, XISF 0.73).
inline constexpr double picture = 0.5;
/// Passing a stored byte from the system's cache to the disk.
inline constexpr double disk = 1.0;
/// Shuffling, compressing and writing a byte of a layer, mask or selection with zstd while the
/// disk takes the pieces before: base + ratio times the share the compressed bytes have of it
/// (0.39 for gradients, 1.45 for noise; 1.2 for noise when the disk received the whole file at
/// the end), with as many subblocks at once as the reference had (the default memory limit
/// allows 7 of 16 MiB).
inline constexpr double compress_base = 0.39;
inline constexpr double compress_ratio = 1.26;
inline constexpr double compress_threads = 7.0;
/// Shuffling, compressing and writing a byte of the project's composite, which is compressed
/// on one zstd stream as one frame, whatever the threads: base + ratio times the share the
/// compressed bytes have of it, as for a layer. Measured apart from the others, with a program
/// that compresses 100 MiB into the system's cache as the writer does (0.84 for gradients, 2.04
/// for noise that compresses to 81 %, where the costs of a layer give 1.41).
inline constexpr double composite_compress_base = 0.84;
inline constexpr double composite_compress_ratio = 1.48;
/// The share of the original size a block is expected to take once compressed, until the
/// blocks written tell.
inline constexpr double expected_ratio = 0.5;
/// Reading a byte from the system's cache and including it in the file's SHA-256 digest.
/// The hardware estimate uses the x86-64 measurements also for Arm.
inline double digest() noexcept { return Sha256::hardware_available() ? 0.50 : 3.07; }
/// Reading a byte of the samples of a snapshot that was not loaded yet back from its project
/// file (reading such projects back took 2.3 to 3.0).
inline constexpr double snapshot = 2.5;
} // namespace save_cost

/// Reports done / (done + left) of the work of a save to a context when it has grown: never
/// less than before, and below 1 until finish.
class SaveProgress {
  public:
    explicit SaveProgress(const ExecutionContext& context) : context_(context) {}

    [[nodiscard]] const ExecutionContext& context() const noexcept { return context_; }

    void report(double done, double left) {
        if (!(done + left > 0.0)) {
            return;
        }
        const double fraction = std::clamp(done / (done + left), reported_, last_before_end);
        if (fraction > reported_) {
            reported_ = fraction;
            context_.report_progress(fraction);
        }
    }

    void finish() const { context_.report_progress(1.0); }

  private:
    /// The most reported before the save has ended.
    static constexpr double last_before_end = 0.999;
    const ExecutionContext& context_;
    double reported_ = 0.0;
};

/// The digest of the written file (read_file_digest), its reading reported from done to
/// done + its cost, with left after it. Polls the context's cancellation.
[[nodiscard]] std::optional<std::string> written_file_digest(const std::filesystem::path& file,
                                                             std::uint64_t bytes,
                                                             SaveProgress& progress, double done,
                                                             double left);

} // namespace starbench::detail
