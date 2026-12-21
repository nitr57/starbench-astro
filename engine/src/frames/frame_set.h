// SPDX-License-Identifier: GPL-3.0-or-later

// A list of frames of equal size, read a range of rows at a time: directly from their files where
// ImageRowReader can, otherwise from a temporary file to which the frame is decoded once; and the
// reading of strips of rows of all frames, each strip read while the one before it is combined.

#pragma once

#include <starbench/frame_io.h>
#include <starbench/process.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace starbench::detail {

/// "9576 x 6388 pixels with 1 channel", for messages.
[[nodiscard]] std::string size_text(std::size_t width, std::size_t height, std::size_t channels);

/// Durations in seconds of the parts of integrate_frames and combine_frames, summed over the runs
/// measured (tests/engine_benchmark_integration.cpp). Each part ends where the next begins on the
/// calling thread; what overlaps it on other threads is not counted again.
struct FrameStackTimes {
    double decoding = 0.0;    ///< frames decoded to temporary files
    double statistics = 0.0;  ///< location and scale of the frames
    double noise = 0.0;       ///< noise of the frames
    double preparation = 0.0; ///< normalisation, weights, the result's and the strips' memory
    double reading = 0.0;     ///< waiting for strips to be read
    double combining = 0.0;   ///< rejection and combination of the strips
    double evaluation = 0.0;  ///< statistics and noise of the result, its metadata
    std::size_t runs = 0;
};

/// While sink is not null, every integrate_frames and combine_frames adds its durations to
/// *sink. Not for use while several of them run at once.
void measure_frame_stacks(FrameStackTimes* sink) noexcept;

/// Marks the ends of the parts of one run in the sink of measure_frame_stacks, if any.
class FrameStackClock {
  public:
    FrameStackClock() noexcept;
    /// Adds the time since the last mark (or since the clock was made) to the part.
    void mark(double FrameStackTimes::*part) noexcept;

  private:
    FrameStackTimes* sink_;
    std::chrono::steady_clock::time_point last_;
};

class FrameSet {
  public:
    /// Opens every frame and checks that all have the size and channel count of the first.
    /// Throws ImageIoError for a file that cannot be read and ProcessError for an empty list or
    /// frames of different sizes; the message names the frames.
    explicit FrameSet(std::span<const std::filesystem::path> paths, const FrameIO& io = {});
    ~FrameSet();
    FrameSet(const FrameSet&) = delete;
    FrameSet& operator=(const FrameSet&) = delete;
    FrameSet(FrameSet&&) = delete;
    FrameSet& operator=(FrameSet&&) = delete;

    /// Decodes the frames whose rows cannot be read directly, each into a file of uncompressed
    /// 32-bit samples in a new folder below temporary_directory (the system's temporary
    /// directory if empty), as many at once as the memory budget allows for whole images, at
    /// least one. The folder is removed by the destructor. Throws ImageIoError, ProcessError if
    /// the folder or a file cannot be written, and ProcessCancelled.
    void decode_indirect_frames(const std::filesystem::path& temporary_directory,
                                std::size_t memory_budget, const ExecutionContext& context);

    /// Stage transformed samples in the same private storage, one image at a time.
    /// The readers retain the raw headers. Width and height describe the staged samples.
    void stage_frames(const std::filesystem::path& directory, const FrameIO& io,
                      const std::function<Image(Image, const std::filesystem::path&)>& transform,
                      const ExecutionContext& context);

    [[nodiscard]] std::size_t count() const noexcept { return readers_.size(); }
    [[nodiscard]] std::size_t width() const noexcept { return width_; }
    [[nodiscard]] std::size_t height() const noexcept { return height_; }
    [[nodiscard]] std::size_t channels() const noexcept { return channels_; }
    [[nodiscard]] const ImageRowReader& reader(std::size_t frame) const {
        return readers_.at(frame);
    }
    /// Number of frames that decode_indirect_frames decoded.
    [[nodiscard]] std::size_t decoded_count() const noexcept;
    /// Whether every frame is read without decoding the whole image: directly or from its
    /// decoded copy.
    [[nodiscard]] bool rows_read_directly() const noexcept;

    /// Removes the decoded copies and their folder now rather than in the destructor. No read may
    /// run at the same time or follow; the destructor and decode_indirect_frames may.
    void remove_decoded_frames() noexcept;

    /// Reads rows of a frame as ImageRowReader::read_rows does. May be called by several threads
    /// at once. A frame whose rows cannot be read directly is read from its decoded copy, if
    /// decode_indirect_frames made one, and decoded whole otherwise.
    void read_rows(std::size_t frame, std::size_t first_row, std::size_t row_count,
                   std::span<float> out) const;

  private:
    std::vector<ImageRowReader> readers_;
    std::size_t width_ = 0;
    std::size_t height_ = 0;
    std::size_t channels_ = 0;
    std::filesystem::path decoded_directory_;
    /// The decoded copy of each frame; empty for frames read directly.
    std::vector<std::filesystem::path> decoded_;
};

/// Work that need not hold up the caller: releasing large buffers and removing temporary files.
/// Each task runs on a thread of its own (or at once on the caller's if no thread can be
/// started); the destructor waits for all of them, so nothing outlives the owner.
class BackgroundTasks {
  public:
    BackgroundTasks() = default;
    ~BackgroundTasks();
    BackgroundTasks(const BackgroundTasks&) = delete;
    BackgroundTasks& operator=(const BackgroundTasks&) = delete;
    BackgroundTasks(BackgroundTasks&&) = delete;
    BackgroundTasks& operator=(BackgroundTasks&&) = delete;

    /// Starts the task, which must not throw.
    void run(std::function<void()> task) noexcept;

  private:
    std::vector<std::thread> threads_;
};

/// The rows of one strip of every frame read by read_strips, in the buffer of the strip: frame
/// after frame, each in slices of slice_rows rows (the last may hold fewer), each slice channel
/// after channel, row after row.
class FrameStrip {
  public:
    FrameStrip(const float* samples, std::size_t first_row, std::size_t rows,
               std::size_t slice_rows, std::size_t width, std::size_t channels) noexcept
        : samples_(samples), first_row_(first_row), rows_(rows), slice_rows_(slice_rows),
          width_(width), channels_(channels) {}

    /// The first row of the frames in the strip and the number of rows.
    [[nodiscard]] std::size_t first_row() const noexcept { return first_row_; }
    [[nodiscard]] std::size_t rows() const noexcept { return rows_; }

    /// The samples of row r of the strip (0 to rows() - 1) in channel c of the k-th frame read.
    [[nodiscard]] const float* row(std::size_t k, std::size_t c, std::size_t r) const noexcept {
        const std::size_t slice = r / slice_rows_;
        const std::size_t first = slice * slice_rows_;
        const std::size_t slice_height = std::min(slice_rows_, rows_ - first);
        return samples_ + k * rows_ * channels_ * width_ + first * channels_ * width_ +
               (c * slice_height + (r - first)) * width_;
    }

  private:
    const float* samples_;
    std::size_t first_row_;
    std::size_t rows_;
    std::size_t slice_rows_;
    std::size_t width_;
    std::size_t channels_;
};

/// What read_strips reads.
struct StripReading {
    /// The frames, in the order in which FrameStrip::row numbers them.
    std::span<const std::size_t> frames;
    /// The rows of the frames to read.
    std::size_t first_row = 0;
    std::size_t row_count = 0;
    /// The rows of all frames the memory budget holds at once, at least 1.
    std::size_t rows_per_strip = 1;
};

/// Reads the rows of the frames a strip at a time and calls combine(strip, part) for each strip
/// in order, on the calling thread, with part the share of the context's progress for combining
/// it.
///
/// With rows_per_strip of 2 or more the strips are read into two buffers by turns, each of at
/// most rows_per_strip / 2 rows of every frame: while one strip is combined, the next is read into
/// the other buffer by a task on the workers of the pool (ParallelTask; read on the calling thread
/// after the combination if no worker took it), so both together hold at most rows_per_strip rows.
/// The first strip, which nothing overlaps, holds a sixteenth of a buffer, and each after it twice
/// the rows of the one before until a buffer is full. With 1 the strips of one row are read and
/// combined one after the other. The buffers are made without initialisation: the threads that read
/// a slice of a frame touch its memory first. Each strip is read by up to context.thread_count()
/// threads, a slice of rows of a frame each. Neither the strips nor the threads change what combine
/// sees: the samples of each row are those of FrameSet::read_rows.
///
/// after_reading is called once when the last rows are read and no read runs any more (on the
/// reading task, or through background); combine may still be running. Buffers no longer needed
/// are released through background. Progress is reported on the calling thread only; reading the
/// first strip takes its share and every strip combined the rest. If combine throws, or reading
/// fails or is cancelled, the reading task is stopped and waited for and the first exception of
/// combine, else of the reading, is rethrown; ProcessCancelled when the context is cancelled.
void read_strips(const FrameSet& frames, const StripReading& reading,
                 const ExecutionContext& context, BackgroundTasks& background,
                 const std::function<void()>& after_reading,
                 const std::function<void(const FrameStrip&, const ExecutionContext&)>& combine,
                 FrameStackClock& clock);

} // namespace starbench::detail
