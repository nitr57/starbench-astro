// SPDX-License-Identifier: GPL-3.0-or-later

// The integration cases of engine_benchmark (engine_benchmark.cpp): integrate_frames and
// combine_frames on generated frames of 6000 x 4000 pixels (or another size), with the time of
// every run split into the parts of frames/frame_set.h (FrameStackTimes).
//
//     engine_benchmark integration <folder> [<setting>=<value>...]
//
// The frames are written to <folder> (best a RAM disk, so that the files lie in memory as they
// would in the page cache) one format at a time and removed when that format's cases are done;
// the frames decoded to temporary files go to <folder>/temporary, which must be empty at the end.
// Settings, each a comma-separated list:
//
//     formats=f32,u16,xisf   FITS of 32-bit floating point or 16-bit samples, and XISF compressed
//                            with zlib (decoded to temporary files; only with XISF support)
//     frames=20,50           frames per case (xisf: the smallest only)
//     rejections=none,min_max,percentile_clipping,sigma_clipping,winsorised_sigma_clipping
//                            (xisf: winsorised_sigma_clipping only)
//     combine=yes            also combine_frames (automatic rejection) on the f32 frames
//     local=no               with yes, also compute_local_normalisation (the default options:
//                            scale 1024, the reference integrated from the best frames) on the
//                            f32 and u16 frames, and each integration again with its data
//     drizzle=yes            also drizzle_frames on the f32 frames (registered with shifts of
//                            fractions of a pixel) at the scales 1 and 2, without rejection and
//                            with the default one
//     turn=0                 with an angle in degrees, the drizzle's frames are turned against
//                            the first by it (and by up to an eighth of a degree more or less);
//                            from 90 on only the second half of them, as after a meridian flip,
//                            the first half by up to an eighth of a degree; each frame shows the
//                            sky turned so
//     weighting=noise        weighting for integrate_frames, e.g. psf_signal
//     channels=1             monochrome (1) or RGB (3) with independent noise per channel
//     runs=2                 runs per case; fastest with its parts, plus the median for odd
//                            counts of at least three
//     threads=0              threads (0: all cores)
//     devices=cpu            where integrate_frames rejects and combines: cpu, and gpu for the
//                            GPU device of the automatic choice (the case's name ends in "gpu")
//     share=0                the GPU device's share of the rows of every strip, 0 for the share
//                            the speeds give (1 measures the device alone)
//     size=24                megapixels of the frames: 12 (4000 x 3000), 24 (6000 x 4000) or 60
//                            (9504 x 6336)
//
// Each case prints the total and its parts in milliseconds: decoding, statistics, noise,
// preparation (normalisation, weights, the memory of the result and the strips), reading (the
// time spent waiting for strips to be read), combining, evaluation (the result's statistics, noise
// and metadata) and the rest (from there to the return: waiting for temporary files to be removed
// and memory to be released), the slowest run's total, and a hash of the result and its maps, to
// compare builds (and the CPU's results with the GPU's). For the
// local normalisation the parts are those of the integration of its reference; a second line
// gives the peak memory of the process during the run (VmHWM, reset before it).

#include "document/history_store.h"
#include "frames/frame_set.h"
#include "frames/integration_device.h"
#include "process/parallel.h"

#include <starbench/drizzle.h>
#include <starbench/frame_combination.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/local_normalisation.h>
#include <starbench/process.h>
#include <starbench/registration_record.h>

#if STARBENCH_BENCHMARK_XISF
#include <libxisf.h>
#endif

#include <algorithm>
#include <bit>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

// The size of the frames (setting size).
std::size_t frame_width = 6000;
std::size_t frame_height = 4000;

std::uint64_t mix(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31U);
}

/// Uniform in (0, 1) from a counter.
double uniform(std::uint64_t& state) {
    state = mix(state);
    return (static_cast<double>(state >> 11U) + 0.5) / 9007199254740992.0;
}

/// The transformation of a frame turned by angle degrees about the centre of the frame and
/// shifted by (shift_x, shift_y): from a point of the reference to its image in the frame.
starbench::FrameTransform turned(double angle, double shift_x, double shift_y) {
    const double cosine = std::cos(angle * std::numbers::pi / 180.0);
    const double sine = std::sin(angle * std::numbers::pi / 180.0);
    const double cx = 0.5 * static_cast<double>(frame_width);
    const double cy = 0.5 * static_cast<double>(frame_height);
    starbench::FrameTransform transform = starbench::FrameTransform::identity();
    transform.matrix = {cosine, -sine,  cx - cosine * cx + sine * cy + shift_x,
                        sine,   cosine, cy - sine * cx - cosine * cy + shift_y,
                        0.0,    0.0,    1.0};
    return transform;
}

/// The sky all frames show: a gradient and stars of a Gaussian profile. With a turned frame's
/// transformation (turned), the sky as that frame sees it.
starbench::Image make_sky(const std::optional<starbench::FrameTransform>& to_frame = {}) {
    starbench::Image sky = starbench::Image::uninitialized(frame_width, frame_height, 1);
    const std::span<float> plane = sky.plane(0);
    const auto& m = to_frame ? to_frame->matrix : starbench::FrameTransform::identity().matrix;
    starbench::detail::parallel_for(frame_height, 16, {}, [&](std::size_t begin, std::size_t end) {
        for (std::size_t y = begin; y < end; ++y) {
            for (std::size_t x = 0; x < frame_width; ++x) {
                if (!to_frame) {
                    plane[y * frame_width + x] = static_cast<float>(
                        0.08 + 0.02 * static_cast<double>(x + y) /
                                   static_cast<double>(frame_width + frame_height));
                    continue;
                }
                // The point of the reference the pixel shows (the matrix is a turn).
                const double px = static_cast<double>(x) + 0.5 - m[2];
                const double py = static_cast<double>(y) + 0.5 - m[5];
                const double rx = m[0] * px + m[3] * py - 0.5;
                const double ry = m[1] * px + m[4] * py - 0.5;
                plane[y * frame_width + x] = static_cast<float>(
                    0.08 + 0.02 * (rx + ry) / static_cast<double>(frame_width + frame_height));
            }
        }
    });
    std::uint64_t state = 12345;
    // 3000 stars on 6000 x 4000 pixels, as many per area on other sizes.
    const std::size_t stars = 3000 * frame_width * frame_height / (6000 * 4000);
    for (std::size_t star = 0; star < stars; ++star) {
        double cx = uniform(state) * static_cast<double>(frame_width);
        double cy = uniform(state) * static_cast<double>(frame_height);
        if (to_frame) {
            const double rx = cx + 0.5;
            const double ry = cy + 0.5;
            cx = m[0] * rx + m[1] * ry + m[2] - 0.5;
            cy = m[3] * rx + m[4] * ry + m[5] - 0.5;
        }
        const double peak = 0.7 * std::pow(uniform(state), 4.0) + 0.01;
        const double sigma = 1.6;
        const auto x0 = static_cast<std::ptrdiff_t>(cx) - 8;
        const auto y0 = static_cast<std::ptrdiff_t>(cy) - 8;
        for (std::ptrdiff_t y = std::max<std::ptrdiff_t>(y0, 0);
             y < std::min<std::ptrdiff_t>(y0 + 17, static_cast<std::ptrdiff_t>(frame_height));
             ++y) {
            for (std::ptrdiff_t x = std::max<std::ptrdiff_t>(x0, 0);
                 x < std::min<std::ptrdiff_t>(x0 + 17, static_cast<std::ptrdiff_t>(frame_width));
                 ++x) {
                const double dx = static_cast<double>(x) - cx;
                const double dy = static_cast<double>(y) - cy;
                plane[static_cast<std::size_t>(y) * frame_width + static_cast<std::size_t>(x)] +=
                    static_cast<float>(peak * std::exp(-(dx * dx + dy * dy) / (2 * sigma * sigma)));
            }
        }
    }
    return sky;
}

/// Frame k: the sky with another level and scale, Gaussian noise, hot pixels and in every fifth
/// frame a trail.
starbench::Image make_frame(const starbench::Image& sky, std::size_t k, std::size_t channels,
                            const starbench::ExecutionContext& context) {
    starbench::Image frame = starbench::Image::uninitialized(frame_width, frame_height, channels);
    const std::span<const float> source = sky.plane(0);
    const double gain = 1.0 + 0.01 * static_cast<double>(k % 7);
    const double offset = 0.002 * static_cast<double>(k % 5);
    const double noise = 0.006 + 0.0005 * static_cast<double>(k % 3);
    starbench::detail::parallel_for(
        frame_height * channels, 16, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t row = begin; row < end; ++row) {
                const auto plane = frame.plane(row / frame_height);
                const std::size_t y = row % frame_height;
                std::uint64_t state = mix((k << 32U) ^ row);
                for (std::size_t x = 0; x < frame_width; x += 2) {
                    const double r = std::sqrt(-2.0 * std::log(uniform(state)));
                    const double angle = 2.0 * std::numbers::pi * uniform(state);
                    for (std::size_t i = 0; i < 2; ++i) {
                        const std::size_t at = y * frame_width + x + i;
                        const double n = r * (i == 0 ? std::cos(angle) : std::sin(angle));
                        double value = static_cast<double>(source[at]) * gain + offset + noise * n;
                        if (uniform(state) < 2e-5) {
                            value = 0.95;
                        }
                        plane[at] = static_cast<float>(std::clamp(value, 0.0, 1.0));
                    }
                }
                if (k % 5 == 2) {
                    const std::size_t x = (y * 3 + k * 101) % frame_width;
                    plane[y * frame_width + x] = 0.6F;
                }
            }
        });
    starbench::ImageMetadata metadata;
    metadata.keywords.push_back({"EXPTIME", 120.0, "exposure"});
    frame.metadata() = std::move(metadata);
    return frame;
}

#if STARBENCH_BENCHMARK_XISF
void save_compressed_xisf(const starbench::Image& image, const std::filesystem::path& path) {
    const auto space = image.channels() == 3 ? LibXISF::Image::RGB : LibXISF::Image::Gray;
    LibXISF::Image xisf(image.width(), image.height(), image.channels(), LibXISF::Image::Float32,
                        space, LibXISF::Image::Planar);
    std::memcpy(xisf.imageData(), image.samples().data(), image.samples().size_bytes());
    xisf.setCompression(LibXISF::DataBlock::Zlib);
    LibXISF::XISFWriter writer;
    writer.writeImage(xisf);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    writer.save(file);
    file.close();
    if (!file.good()) {
        throw std::runtime_error("cannot write " + path.string());
    }
}
#endif

/// Writes count frames of the format; returns their paths. With turns (one per frame), each
/// frame shows the sky through its transformation.
std::vector<std::filesystem::path>
write_frames(const std::filesystem::path& folder, std::string_view format, std::size_t count,
             const std::vector<std::optional<starbench::FrameTransform>>& turns,
             std::size_t channels) {
    std::filesystem::create_directories(folder);
    const starbench::Image sky = make_sky();
    std::vector<std::filesystem::path> paths(count);
    const std::string extension = format == "xisf" ? ".xisf" : ".fits";
    for (std::size_t k = 0; k < count; ++k) {
        paths[k] = folder / ("frame_" + std::to_string(k) + extension);
    }
    // Compression takes long on one thread: then several frames at once, each on one thread.
    const bool compressed = format == "xisf";
    starbench::ExecutionContext outer;
    outer.thread_limit = compressed && channels == 1 ? 0U : 1U;
    starbench::ExecutionContext inner;
    inner.thread_limit = compressed ? 1U : 0U;
    starbench::detail::parallel_for(count, 1, outer, [&](std::size_t begin, std::size_t end) {
        for (std::size_t k = begin; k < end; ++k) {
            const starbench::Image frame = turns[k]
                                               ? make_frame(make_sky(turns[k]), k, channels, inner)
                                               : make_frame(sky, k, channels, inner);
            if (format == "xisf") {
#if STARBENCH_BENCHMARK_XISF
                save_compressed_xisf(frame, paths[k]);
#endif
            } else {
                starbench::SaveOptions options;
                options.sample_format = format == "u16" ? starbench::SampleFormat::uint16
                                                        : starbench::SampleFormat::float32;
                starbench::save_image(frame, paths[k], options);
            }
        }
    });
    return paths;
}

std::vector<std::string> split(std::string_view text) {
    std::vector<std::string> parts;
    while (!text.empty()) {
        const std::size_t comma = text.find(',');
        parts.emplace_back(text.substr(0, comma));
        text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
    }
    return parts;
}

struct Run {
    double total = 0.0;
    starbench::detail::FrameStackTimes times;
    std::uint64_t hash = 0;
};

/// Runs a case several times and prints the fastest run. body runs the case, sets the seconds
/// from the call to its return, and returns the hash of the result.
void run_case(const std::string& name, int runs,
              const std::function<std::uint64_t(double& seconds)>& body) {
    Run best;
    std::vector<Run> samples;
    double slowest = 0.0;
    for (int run = 0; run < runs; ++run) {
        Run current;
        starbench::detail::measure_frame_stacks(&current.times);
        current.hash = body(current.total);
        starbench::detail::measure_frame_stacks(nullptr);
        if (run > 0 && current.hash != best.hash) {
            std::printf("%s: the runs gave different results\n", name.c_str());
        }
        samples.push_back(current);
        slowest = std::max(slowest, current.total);
        if (run == 0 || current.total < best.total) {
            best = current;
        }
    }
    if (runs >= 3 && runs % 2 == 1) {
        std::sort(samples.begin(), samples.end(),
                  [](const Run& a, const Run& b) { return a.total < b.total; });
        const Run& middle = samples[samples.size() / 2];
        const auto& times = middle.times;
        std::printf("%s median %.1f ms, statistics %.1f, noise %.1f, reading %.1f, "
                    "combining %.1f, evaluation %.1f\n",
                    name.c_str(), middle.total * 1e3, times.statistics * 1e3, times.noise * 1e3,
                    times.reading * 1e3, times.combining * 1e3, times.evaluation * 1e3);
    }
    const auto& t = best.times;
    const double parts = t.decoding + t.statistics + t.noise + t.preparation + t.reading +
                         t.combining + t.evaluation;
    std::printf("%-44s total %6.0f ms: decoding %5.0f, statistics %4.0f, noise %4.0f, preparation "
                "%4.0f, reading %4.0f, combining %5.0f, evaluation %4.0f, rest %4.0f; slowest "
                "%6.0f ms; hash %016" PRIx64 "\n",
                name.c_str(), best.total * 1e3, t.decoding * 1e3, t.statistics * 1e3, t.noise * 1e3,
                t.preparation * 1e3, t.reading * 1e3, t.combining * 1e3, t.evaluation * 1e3,
                (best.total - parts) * 1e3, slowest * 1e3, best.hash);
    std::fflush(stdout);
}

/// Resets the peak resident memory of the process (Linux; elsewhere nothing).
void reset_peak_memory() {
    std::ofstream clear("/proc/self/clear_refs");
    clear << "5";
}

/// The peak resident memory of the process in MiB since the last reset; 0 where unknown.
double peak_memory_mib() {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.rfind("VmHWM:", 0) == 0) {
            return std::stod(line.substr(6)) / 1024.0;
        }
    }
    return 0.0;
}

/// A hash of the local normalisation data of every frame.
std::uint64_t normalisation_hash(const starbench::LocalNormalisationReport& report) {
    std::uint64_t hash = 0;
    const auto add = [&hash](double value) {
        hash = mix(hash ^ std::bit_cast<std::uint64_t>(value));
    };
    for (const starbench::NormalisedFrame& frame : report.frames) {
        if (!frame.data) {
            hash = mix(hash ^ 1U);
            continue;
        }
        for (std::size_t c = 0; c < frame.data->channels; ++c) {
            add(frame.data->brightness[c]);
            for (const double offset : frame.data->offsets[c]) {
                add(offset);
            }
        }
    }
    return hash;
}

std::uint64_t integration_hash(const starbench::Integration& result) {
    std::uint64_t hash = starbench::detail::sample_hash(result.image);
    if (result.low_rejection_map) {
        hash = mix(hash ^ starbench::detail::sample_hash(*result.low_rejection_map));
        hash = mix(hash ^ starbench::detail::sample_hash(*result.high_rejection_map));
    }
    return hash;
}

} // namespace

/// engine_benchmark integration <folder> [<setting>=<value>...]; see above.
int integration_benchmark(const std::filesystem::path& folder,
                          const std::vector<std::string_view>& settings) {
    std::map<std::string, std::string, std::less<>> values{
        {"formats", "f32,u16,xisf"},
        {"frames", "20,50"},
        {"rejections", "none,min_max,percentile_clipping,sigma_clipping,winsorised_sigma_clipping"},
        {"combine", "yes"},
        {"local", "no"},
        {"drizzle", "yes"},
        {"runs", "2"},
        {"channels", "1"},
        {"weighting", "noise"},
        {"threads", "0"},
        {"devices", "cpu"},
        {"size", "24"},
        {"share", "0"},
        {"turn", "0"},
    };
    for (const std::string_view setting : settings) {
        const std::size_t equals = setting.find('=');
        const auto entry = values.find(setting.substr(0, equals));
        if (equals == std::string_view::npos || entry == values.end()) {
            std::fprintf(stderr, "unknown setting %.*s\n", static_cast<int>(setting.size()),
                         setting.data());
            return 2;
        }
        entry->second = setting.substr(equals + 1);
    }
    std::vector<std::size_t> frame_counts;
    for (const std::string& count : split(values["frames"])) {
        frame_counts.push_back(std::stoul(count));
    }
    std::sort(frame_counts.begin(), frame_counts.end());
    const int runs = std::stoi(values["runs"]);
    const auto weighting = starbench::integration_weighting_from(values["weighting"]);
    if (!weighting) {
        std::fprintf(stderr, "unknown weighting %s\n", values["weighting"].c_str());
        return 2;
    }
    const auto channels = std::stoul(values["channels"]);
    if ((channels != 1 && channels != 3) || runs < 1) {
        std::fprintf(stderr, "expected channels=1 or 3 and at least one run\n");
        return 2;
    }
    if (values["size"] == "12") {
        frame_width = 4000;
        frame_height = 3000;
    } else if (values["size"] == "60") {
        frame_width = 9504;
        frame_height = 6336;
    } else if (values["size"] != "24") {
        std::fprintf(stderr, "unknown size %s\n", values["size"].c_str());
        return 2;
    }
    starbench::detail::set_device_integration_share(std::stod(values["share"]));
    starbench::ExecutionContext context;
    context.thread_limit = static_cast<unsigned>(std::stoul(values["threads"]));
    // The contexts of the integrations: on the CPU, and with the GPU device.
    std::vector<std::pair<std::string, starbench::ExecutionContext>> devices;
    std::optional<starbench::GpuDevice> device;
    for (const std::string& name : split(values["devices"])) {
        if (name == "cpu") {
            devices.emplace_back("", context);
        } else if (name == "gpu") {
            device.emplace(starbench::open_gpu_device());
            starbench::ExecutionContext on_device = context;
            on_device.gpu.device = &*device;
            devices.emplace_back(" gpu", on_device);
            std::printf("GPU device: %s\n", device->info().name.c_str());
        } else {
            std::fprintf(stderr, "unknown device %s\n", name.c_str());
            return 2;
        }
    }
    const std::filesystem::path temporary = folder / "temporary";
    std::filesystem::create_directories(temporary);
    std::printf("integration of %zu x %zu frames on %u threads\n", frame_width, frame_height,
                context.thread_count());

    for (const std::string& format : split(values["formats"])) {
        if (format != "f32" && format != "u16" && format != "xisf") {
            std::fprintf(stderr, "unknown format %s\n", format.c_str());
            return 2;
        }
#if !STARBENCH_BENCHMARK_XISF
        if (format == "xisf") {
            std::printf("xisf: skipped, built without XISF support\n");
            continue;
        }
#endif
        const std::vector<std::size_t> counts =
            format == "xisf" ? std::vector<std::size_t>{frame_counts.front()} : frame_counts;
        // The drizzle's transformations: every frame shifted by fractions of a pixel against the
        // first, and turned as the setting turn asks (then each frame is drawn turned so).
        const double turn = std::stod(values["turn"]);
        std::vector<starbench::FrameTransform> transforms;
        std::vector<std::optional<starbench::FrameTransform>> turns(counts.back());
        {
            std::uint64_t state = 777;
            std::uint64_t turn_state = 4242;
            for (std::size_t k = 0; k < counts.back(); ++k) {
                starbench::FrameTransform transform = starbench::FrameTransform::identity();
                if (k > 0) {
                    transform.matrix[2] = uniform(state) - 0.5;
                    transform.matrix[5] = uniform(state) - 0.5;
                    if (turn != 0.0 && format == "f32") {
                        const double jitter = 0.25 * (uniform(turn_state) - 0.5);
                        const bool whole = turn < 90.0 || 2 * k >= counts.back();
                        transform = turned((whole ? turn : 0.0) + jitter, transform.matrix[2],
                                           transform.matrix[5]);
                        turns[k] = transform;
                    }
                }
                transforms.push_back(std::move(transform));
            }
        }
        const auto start = Clock::now();
        const std::vector<std::filesystem::path> all =
            write_frames(folder / format, format, counts.back(), turns, channels);
        std::printf("%s: %zu frames written in %.1f s\n", format.c_str(), all.size(),
                    std::chrono::duration<double>(Clock::now() - start).count());
        for (const std::size_t count : counts) {
            const std::vector<std::filesystem::path> paths(
                all.begin(), all.begin() + static_cast<std::ptrdiff_t>(count));
            const std::vector<std::string> rejections =
                format == "xisf" ? std::vector<std::string>{"winsorised_sigma_clipping"}
                                 : split(values["rejections"]);
            std::vector<std::shared_ptr<const starbench::LocalNormalisationData>> local;
            if (values["local"] == "yes" && format != "xisf") {
                starbench::LocalNormalisationOptions normalisation;
                normalisation.output_directory =
                    folder / format / ("normalisation_" + std::to_string(count));
                normalisation.overwrite = true;
                normalisation.temporary_directory = temporary;
                const std::string name = "normalise " + format + " " + std::to_string(count);
                double peak = 0.0;
                run_case(name, runs, [&](double& seconds) {
                    reset_peak_memory();
                    const auto begun = Clock::now();
                    const starbench::LocalNormalisationReport report =
                        starbench::compute_local_normalisation(paths, normalisation, context);
                    seconds = std::chrono::duration<double>(Clock::now() - begun).count();
                    peak = std::max(peak, peak_memory_mib());
                    local.clear();
                    for (const starbench::NormalisedFrame& frame : report.frames) {
                        local.push_back(frame.data);
                    }
                    return normalisation_hash(report);
                });
                std::printf("%-44s peak memory %.0f MiB\n", name.c_str(), peak);
            }
            for (const std::string& rejection : rejections) {
                starbench::IntegrationOptions options;
                const auto method = starbench::integration_rejection_from(rejection);
                if (!method) {
                    std::fprintf(stderr, "unknown rejection %s\n", rejection.c_str());
                    return 2;
                }
                options.rejection = *method;
                options.weighting = *weighting;
                options.temporary_directory = temporary;
                for (const auto& [suffix, on] : devices) {
                    std::string note;
                    run_case("integrate " + format + " " + std::to_string(count) + " " + rejection +
                                 suffix,
                             runs, [&](double& seconds) {
                                 const auto begun = Clock::now();
                                 const starbench::Integration result =
                                     starbench::integrate_frames(paths, options, on);
                                 seconds =
                                     std::chrono::duration<double>(Clock::now() - begun).count();
                                 note = result.report.device_note;
                                 return integration_hash(result);
                             });
                    if (!note.empty()) {
                        std::printf("%s\n", note.c_str());
                    }
                }
                if (!local.empty()) {
                    options.local_normalisation = local;
                    run_case("integrate " + format + " " + std::to_string(count) + " " + rejection +
                                 " local",
                             runs, [&](double& seconds) {
                                 const auto begun = Clock::now();
                                 const starbench::Integration result =
                                     starbench::integrate_frames(paths, options, context);
                                 seconds =
                                     std::chrono::duration<double>(Clock::now() - begun).count();
                                 return integration_hash(result);
                             });
                }
            }
            if (values["combine"] == "yes" && format == "f32") {
                starbench::FrameCombinationOptions options;
                options.temporary_directory = temporary;
                run_case("combine " + format + " " + std::to_string(count) + " automatic", runs,
                         [&](double& seconds) {
                             const auto begun = Clock::now();
                             const starbench::FrameCombination result =
                                 starbench::combine_frames(paths, options, context);
                             seconds = std::chrono::duration<double>(Clock::now() - begun).count();
                             return starbench::detail::sample_hash(result.image);
                         });
            }
            if (values["drizzle"] == "yes" && format == "f32") {
                starbench::RegistrationRecord record;
                record.reference = paths.front();
                record.reference_width = frame_width;
                record.reference_height = frame_height;
                for (std::size_t k = 0; k < count; ++k) {
                    starbench::RecordedFrame frame;
                    frame.input = paths[k];
                    frame.status = starbench::RegisteredFrame::Status::registered;
                    frame.is_reference = k == 0;
                    frame.width = frame_width;
                    frame.height = frame_height;
                    frame.transform = transforms[k];
                    record.frames.push_back(std::move(frame));
                }
                for (const double scale : {1.0, 2.0}) {
                    for (const bool rejection : {false, true}) {
                        starbench::DrizzleOptions options;
                        options.scale = scale;
                        options.integration.temporary_directory = temporary;
                        if (!rejection) {
                            options.integration.rejection = starbench::IntegrationRejection::none;
                        }
                        const std::string name =
                            "drizzle " + format + " " + std::to_string(count) + " scale " +
                            std::to_string(static_cast<int>(scale)) +
                            (rejection ? " rejection" : " none") +
                            (turn != 0.0 ? " turned " + values["turn"] : std::string());
                        run_case(name, runs, [&](double& seconds) {
                            const auto begun = Clock::now();
                            const starbench::Drizzle result = starbench::drizzle_frames(
                                record, folder / format, options, context);
                            seconds = std::chrono::duration<double>(Clock::now() - begun).count();
                            return starbench::detail::sample_hash(result.image);
                        });
                    }
                }
            }
        }
        std::filesystem::remove_all(folder / format);
        if (!std::filesystem::is_empty(temporary)) {
            std::printf("temporary files were left behind in %s\n", temporary.string().c_str());
            return 1;
        }
    }
    std::filesystem::remove_all(temporary);
    return 0;
}
