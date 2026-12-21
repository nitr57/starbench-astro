// SPDX-License-Identifier: GPL-3.0-or-later

#include "frames/frame_set.h"

#include "frames/acquisition.h"
#include "io/binary_file.h"
#include "io/private_directory.h"
#include "process/parallel.h"
#include "process/worker_pool.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <system_error>
#include <utility>

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace starbench::detail {

namespace {

// A new folder with a random name below base, readable by the user.
std::filesystem::path make_unique_directory(const std::filesystem::path& base) {
    std::random_device device;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::uint64_t value =
            (static_cast<std::uint64_t>(device()) << 32U) ^ static_cast<std::uint64_t>(device()) ^
            static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        constexpr std::array<char, 16> hex{'0', '1', '2', '3', '4', '5', '6', '7',
                                           '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
        std::string name = "starbench-frames-";
        for (int digit = 0; digit < 16; ++digit) {
            name.push_back(hex[(value >> (4U * static_cast<unsigned>(digit))) & 0xFU]);
        }
        const std::filesystem::path candidate = base / name;
        std::error_code error;
        if (create_private_directory(candidate, error)) {
            return candidate;
        }
        if (error && !std::filesystem::exists(base)) {
            throw ProcessError("cannot use the folder " + path_text(base) +
                               " for temporary files: it does not exist");
        }
    }
    throw ProcessError("cannot create a folder for temporary files in " + path_text(base));
}

// Writes the samples of an image as they lie in memory (32-bit floating point, host byte order,
// channel after channel, each row by row).
void write_samples(const Image& image, const std::filesystem::path& path) {
    try {
        OutputFile file(path);
        file.write(std::as_bytes(image.samples()));
        file.close();
    } catch (const std::exception& error) {
        throw ProcessError("cannot write the temporary file " + path_text(path) + ": " +
                           error.what());
    }
}

/// Where every run adds its durations while measurements are made (measure_frame_stacks).
std::atomic<FrameStackTimes*> measured_stacks{nullptr};

} // namespace

void measure_frame_stacks(FrameStackTimes* sink) noexcept { measured_stacks.store(sink); }

FrameStackClock::FrameStackClock() noexcept
    : sink_(measured_stacks.load()), last_(std::chrono::steady_clock::now()) {
    if (sink_ != nullptr) {
        ++sink_->runs;
    }
}

void FrameStackClock::mark(double FrameStackTimes::*part) noexcept {
    if (sink_ == nullptr) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    sink_->*part += std::chrono::duration<double>(now - last_).count();
    last_ = now;
}

std::string size_text(std::size_t width, std::size_t height, std::size_t channels) {
    return std::to_string(width) + " x " + std::to_string(height) + " pixels with " +
           std::to_string(channels) + (channels == 1 ? " channel" : " channels");
}

FrameSet::FrameSet(std::span<const std::filesystem::path> paths, const FrameIO& io) {
    if (paths.empty()) {
        throw ProcessError("the list of frames is empty");
    }
    readers_.reserve(paths.size());
    for (const auto& path : paths) {
        readers_.push_back(io.rows(path));
        const ImageFileInfo& info = readers_.back().info();
        if (readers_.size() == 1) {
            width_ = info.width;
            height_ = info.height;
            channels_ = info.channels;
        } else if (info.width != width_ || info.height != height_ || info.channels != channels_) {
            throw ProcessError("the frames differ in size: " + path_text(path) + " is " +
                               size_text(info.width, info.height, info.channels) + ", but " +
                               path_text(paths.front()) + " is " +
                               size_text(width_, height_, channels_));
        }
    }
    decoded_.resize(readers_.size());
}

FrameSet::~FrameSet() { remove_decoded_frames(); }

std::size_t FrameSet::decoded_count() const noexcept {
    return static_cast<std::size_t>(
        std::count_if(decoded_.begin(), decoded_.end(), [](const auto& p) { return !p.empty(); }));
}

bool FrameSet::rows_read_directly() const noexcept {
    for (std::size_t frame = 0; frame < readers_.size(); ++frame) {
        if (!readers_[frame].direct() && decoded_[frame].empty()) {
            return false;
        }
    }
    return true;
}

void FrameSet::remove_decoded_frames() noexcept {
    if (!decoded_directory_.empty()) {
        std::error_code ignored;
        std::filesystem::remove_all(decoded_directory_, ignored);
        decoded_directory_.clear();
    }
}

void FrameSet::stage_frames(
    const std::filesystem::path& directory, const FrameIO& io,
    const std::function<Image(Image, const std::filesystem::path&)>& transform,
    const ExecutionContext& context) {
    decoded_directory_ = make_unique_directory(
        directory.empty() ? std::filesystem::temp_directory_path() : directory);
    ExecutionContext reading = context;
    reading.progress = {};
    for (std::size_t i = 0; i < count(); ++i) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const auto& path = readers_[i].path();
        Image image = io.load(path, reading);
        const auto& info = readers_[i].info();
        if (image.width() != info.width || image.height() != info.height ||
            image.channels() != channels_) {
            throw ImageIoError(path, "the input size changed while reading");
        }
        image = transform(std::move(image), path);
        if (i == 0) {
            width_ = image.width();
            height_ = image.height();
        }
        if (image.width() != width_ || image.height() != height_ || image.channels() != channels_) {
            throw ImageIoError(path, "the transformed frames have different sizes");
        }
        decoded_[i] = decoded_directory_ / ("frame-" + std::to_string(i) + ".f32");
        write_samples(image, decoded_[i]);
        context.report_progress(static_cast<double>(i + 1) / static_cast<double>(count()));
    }
}

void FrameSet::decode_indirect_frames(const std::filesystem::path& temporary_directory,
                                      std::size_t memory_budget, const ExecutionContext& context) {
    std::vector<std::size_t> indirect;
    for (std::size_t frame = 0; frame < readers_.size(); ++frame) {
        if (!readers_[frame].direct() && decoded_[frame].empty()) {
            indirect.push_back(frame);
        }
    }
    if (indirect.empty()) {
        context.report_progress(1.0);
        return;
    }
    if (decoded_directory_.empty()) {
        std::filesystem::path base = temporary_directory;
        if (base.empty()) {
            std::error_code error;
            base = std::filesystem::temp_directory_path(error);
            if (error) {
                throw ProcessError("cannot find the system's folder for temporary files: " +
                                   error.message());
            }
        }
        decoded_directory_ = make_unique_directory(base);
    }
    // Decoding holds the image as loaded and, while it is decoded, the stored data: about three
    // times the 32-bit samples.
    const std::size_t image_bytes = width_ * height_ * channels_ * sizeof(float);
    const std::size_t at_once =
        std::max<std::size_t>(1, memory_budget / std::max<std::size_t>(1, 3 * image_bytes));
    ExecutionContext limited = context;
    limited.thread_limit =
        static_cast<unsigned>(std::min<std::size_t>(context.thread_count(), at_once));
    // Each file is decoded on its share of the threads.
    ExecutionContext decoding;
    decoding.cancel = context.cancel;
    decoding.thread_limit =
        std::max(1U, context.thread_count() / static_cast<unsigned>(std::min<std::size_t>(
                                                  limited.thread_limit, indirect.size())));
    std::vector<std::filesystem::path> written(indirect.size());
    parallel_for(indirect.size(), 1, limited, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const std::size_t frame = indirect[i];
            const Image image = load_image(readers_[frame].path(), {}, decoding);
            if (image.width() != width_ || image.height() != height_ ||
                image.channels() != channels_) {
                throw ImageIoError(readers_[frame].path(),
                                   "the file no longer holds the image it held when it was "
                                   "opened");
            }
            const std::filesystem::path target =
                decoded_directory_ / ("frame-" + std::to_string(frame) + ".f32");
            write_samples(image, target);
            written[i] = target;
        }
    });
    for (std::size_t i = 0; i < indirect.size(); ++i) {
        decoded_[indirect[i]] = written[i];
    }
}

void FrameSet::read_rows(std::size_t frame, std::size_t first_row, std::size_t row_count,
                         std::span<float> out) const {
    const std::filesystem::path& decoded = decoded_.at(frame);
    if (decoded.empty()) {
        readers_[frame].read_rows(first_row, row_count, out);
        return;
    }
    if (first_row > height_ || row_count > height_ - first_row ||
        out.size() != channels_ * row_count * width_) {
        throw std::out_of_range("FrameSet::read_rows: rows outside the frame or a buffer of "
                                "another size");
    }
    try {
        InputFile file(decoded);
        for (std::size_t channel = 0; channel < channels_; ++channel) {
            const std::uint64_t offset =
                (static_cast<std::uint64_t>(channel) * height_ + first_row) * width_ *
                sizeof(float);
            file.read_at(offset, std::as_writable_bytes(out.subspan(channel * row_count * width_,
                                                                    row_count * width_)));
        }
    } catch (const std::exception& error) {
        throw ProcessError("cannot read the temporary file " + path_text(decoded) + " of " +
                           path_text(readers_[frame].path()) + ": " + error.what());
    }
}

BackgroundTasks::~BackgroundTasks() {
    for (std::thread& thread : threads_) {
        thread.join();
    }
}

void BackgroundTasks::run(std::function<void()> task) noexcept {
    // The thread gets the only copy of the task, so that what the task holds is released there.
    try {
        auto shared = std::make_shared<std::function<void()>>(std::move(task));
        try {
            threads_.emplace_back([shared] { (*shared)(); });
        } catch (...) {
            // No thread could be started (std::system_error, std::bad_alloc): run it here.
            (*shared)();
        }
    } catch (...) {
        // The task could not even be stored: run it here.
        task();
    }
}

namespace {

/// The buffer of one or more strips: made without initialisation, so that the threads that read
/// into it touch its pages first.
using StripBuffer = std::unique_ptr<float[]>;

StripBuffer make_strip_buffer(std::size_t size) {
    StripBuffer buffer = std::make_unique_for_overwrite<float[]>(size);
#if defined(__linux__)
    // Large pages where the system allows them for those who ask: the readers' first touches take
    // a fraction of the page faults, and releasing the buffer is quicker. Only a hint, and only
    // for buffers large enough to be mapped on their own rather than taken from the heap.
    constexpr std::size_t least_bytes = std::size_t{64} << 20U;
    const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    if (size * sizeof(float) >= least_bytes && page > 0) {
        const auto begin =
            (reinterpret_cast<std::uintptr_t>(buffer.get()) + page - 1) / page * page;
        const auto end = reinterpret_cast<std::uintptr_t>(buffer.get() + size) / page * page;
        if (end > begin) {
            madvise(reinterpret_cast<void*>(begin), end - begin, MADV_HUGEPAGE);
        }
    }
#endif
    return buffer;
}

struct StripRows {
    std::size_t first_row = 0;
    std::size_t rows = 0;
};

/// The strips of read_strips. Each one read overlaps the combination of the one before, so the
/// first, which nothing overlaps, is small, and each strip after it twice as large as the one
/// before until a buffer is full.
std::vector<StripRows> plan_strips(const StripReading& reading) {
    const std::size_t largest =
        reading.rows_per_strip >= 2 ? reading.rows_per_strip / 2 : std::size_t{1};
    constexpr std::size_t first_share = 16;
    std::size_t rows = std::max<std::size_t>(largest / first_share, 1);
    std::vector<StripRows> strips;
    for (std::size_t done = 0; done < reading.row_count;) {
        const std::size_t count = std::min(rows, reading.row_count - done);
        strips.push_back({reading.first_row + done, count});
        done += count;
        rows = std::min(2 * rows, largest);
    }
    return strips;
}

/// Rows per slice of a frame read as one piece: about 2^18 samples of each channel, which the
/// reader converts while they are still in the cache and which spread a strip over many threads.
std::size_t slice_rows_for(std::size_t rows, std::size_t width, bool direct) {
    if (!direct) {
        // A frame read through a whole decode: once per strip, not once per slice.
        return rows;
    }
    constexpr std::size_t slice_samples = std::size_t{1} << 18U;
    return std::clamp<std::size_t>(slice_samples / std::max<std::size_t>(width, 1), 1, rows);
}

} // namespace

void read_strips(const FrameSet& frames, const StripReading& reading,
                 const ExecutionContext& context, BackgroundTasks& background,
                 const std::function<void()>& after_reading,
                 const std::function<void(const FrameStrip&, const ExecutionContext&)>& combine,
                 FrameStackClock& clock) {
    const std::size_t n = reading.frames.size();
    const std::size_t width = frames.width();
    const std::size_t channels = frames.channels();
    const std::vector<StripRows> strips = plan_strips(reading);
    if (n == 0 || strips.empty()) {
        after_reading();
        context.report_progress(1.0);
        return;
    }
    const bool overlap = reading.rows_per_strip >= 2 && strips.size() > 1;
    const bool direct = frames.rows_read_directly();
    std::size_t most_rows = 0;
    for (const StripRows& strip : strips) {
        most_rows = std::max(most_rows, strip.rows);
    }
    const std::size_t buffer_size = most_rows * channels * width * n;
    std::array<StripBuffer, 2> buffers;
    buffers[0] = make_strip_buffer(buffer_size);
    if (overlap) {
        buffers[1] = make_strip_buffer(buffer_size);
    }
    const auto slice_rows = [&](std::size_t s) {
        return slice_rows_for(strips[s].rows, width, direct);
    };

    // Set when the strip being read is no longer wanted: its slices not yet started are skipped.
    std::atomic<bool> abandon{false};
    const auto read = [&](std::size_t s, float* buffer, const ExecutionContext& part) {
        const StripRows strip = strips[s];
        const std::size_t slice = slice_rows(s);
        const std::size_t slices = (strip.rows + slice - 1) / slice;
        const std::size_t frame_size = strip.rows * channels * width;
        parallel_for(n * slices, 1, part, [&](std::size_t begin, std::size_t end) {
            for (std::size_t task = begin; task < end; ++task) {
                if (abandon.load(std::memory_order_relaxed)) {
                    return;
                }
                const std::size_t k = task / slices;
                const std::size_t first = (task % slices) * slice;
                const std::size_t rows = std::min(slice, strip.rows - first);
                frames.read_rows(
                    reading.frames[k], strip.first_row + first, rows,
                    std::span<float>(buffer + k * frame_size + first * channels * width,
                                     rows * channels * width));
            }
        });
    };

    // The reading task: reads one strip on a worker of the pool while the caller combines the one
    // before.
    ExecutionContext quiet;
    quiet.thread_limit = context.thread_limit;
    quiet.cancel = context.cancel;
    std::optional<ParallelTask> reader;
    struct Join {
        std::optional<ParallelTask>& task;
        std::atomic<bool>& abandon;
        ~Join() {
            if (task) {
                abandon.store(true, std::memory_order_relaxed);
                task.reset();
            }
        }
    } join{reader, abandon};

    // Progress by rows: the first half of a strip's share for reading it, the second for
    // combining it. Only the first strip is read on this thread; the others are read while the
    // strip before them is combined and report nothing.
    const auto fraction = [&](std::size_t s, double share) {
        return (static_cast<double>(strips[s].first_row - reading.first_row) +
                share * static_cast<double>(strips[s].rows)) /
               static_cast<double>(reading.row_count);
    };
    read(0, buffers[0].get(), context.part(0.0, fraction(0, 0.5)));
    if (strips.size() == 1) {
        background.run(after_reading);
    }
    clock.mark(&FrameStackTimes::reading);

    for (std::size_t s = 0; s < strips.size(); ++s) {
        StripBuffer& buffer = buffers[overlap ? s % 2 : 0];
        StripBuffer& next = buffers[overlap ? (s + 1) % 2 : 0];
        const bool read_next = s + 1 < strips.size();
        const bool last_read = s + 2 == strips.size();
        if (read_next && overlap) {
            try {
                reader.emplace([&, s, last_read, target = next.get()] {
                    read(s + 1, target, quiet);
                    if (last_read) {
                        after_reading();
                    }
                });
            } catch (...) {
                // The task could not be made: the strip is read after this one is combined.
            }
        }
        combine(FrameStrip(buffer.get(), strips[s].first_row, strips[s].rows, slice_rows(s), width,
                           channels),
                context.part(fraction(s, 0.5), fraction(s, 1.0)));
        clock.mark(&FrameStackTimes::combining);
        if (reader) {
            // Reads the strip here if no worker has taken the task yet.
            reader->wait();
            reader.reset();
        } else if (read_next) {
            read(s + 1, next.get(), quiet);
            if (last_read) {
                background.run(after_reading);
            }
        }
        clock.mark(&FrameStackTimes::reading);
        // A buffer that holds no strip to come is released while the work goes on.
        const bool reused = overlap ? s + 2 < strips.size() : s + 1 < strips.size();
        if (!reused) {
            background.run([released = std::shared_ptr<float[]>(std::move(buffer))]() mutable {
                released.reset();
            });
        }
    }
    context.report_progress(1.0);
}

} // namespace starbench::detail
