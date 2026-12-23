// SPDX-License-Identifier: GPL-3.0-or-later

// Measurements of the engine on large images, for review; not a test.
//
//     engine_benchmark interactive <process> cpu|gpu 24|60 1|3 [profile|sweep] (Qt builds)
//     engine_benchmark chain cpu|gpu 24|60 1|3 1|2|4 [slider]
//     engine_benchmark history <image> <history folder> [<pause>]
//     engine_benchmark process <image> <process> <threads> [holes] [<parameter>=<value>...]
//     engine_benchmark process <image> <process> gpu|fast [holes] [<parameter>=<value>...]
//
// history: the history of a document with a memory budget of three images and a folder for the
// states that cannot be recomputed quickly. 40 midtone stretches are applied and then undone one
// by one, with a pause of the given milliseconds between them (none by default, as a user who
// holds Ctrl+Z). After each undo the whole image is converted for a screen of 1600 pixels across
// (render_display on all cores, as the graphical program does), and the time of the undo and of
// that conversion is printed with where the state was. A thread watches the memory the history
// holds and reports how far and how long it was above its budget.
//
// process: applies a process on the CPU with the given number of threads (0: all cores) three
// times and prints the times and a hash of the result's samples, so that results can be
// compared between builds and thread counts. With holes, one sample in 1009 of each plane (at
// other places in each plane) is made NaN first, which takes the paths for unusable samples.
// With gpu or fast instead of a number of threads, the process runs on the GPU device of the
// automatic choice, with its GPU implementation (gpu) or its fast variant for previews (fast),
// five times (the first run includes compiling the kernels); the largest difference of a finite
// sample from the CPU result is printed too. A sixth run measures the steps of the tile loop
// (gpu/tiled_kernel.h): creating the buffers and the result, the copies to and from the device
// and the kernels, waiting for each kernel so that the copies do not overlap it, and the time
// outside the loop. For adaptive_histogram_equalisation it also prints the device stages
// before the tile loop and where the tables were made.
//
// integration: integrate_frames and combine_frames on generated frames, with the time split into
// its parts; see engine_benchmark_integration.cpp.
//
//     engine_benchmark calibration <folder> [<frames> [<threads> [<budget MiB>]]]
//
// calibration: synthetic raw frames of 24 and 60 megapixels, monochrome and with a colour filter
// array (RGGB), stored as 16-bit FITS files in the folder with a master bias, dark and flat and a
// defect map, are calibrated with the default options and with everything on (dark scaling, the
// defect map and detection, an automatic pedestal, the noise and clipping). For each case one
// frame is taken through the steps on one thread (reading, the arithmetic with its scans, the
// automatic pedestal, the noise, the defect correction, writing), and then calibrate_frames
// calibrates the batch of frames (8 by default) with the threads given (0, the default: all
// cores) and the memory budget given (the default of CalibrationOutput if none). The times per
// frame are printed with a hash of the results, which must not change between builds that give
// the same bits. The folder is emptied of its files at the end.
//
//     engine_benchmark save <folder> <layers> noise|smooth|picture [<repeats>]
//
// save: the progress of saving a project or a picture; see engine_benchmark_save.cpp.

#include "document/history_store.h"
#include "gpu/tiled_kernel.h"
#include "process/parallel.h"
#include "processes/adaptive_histogram_equalisation_device.h"

#include <starbench/calibration.h>
#include <starbench/defects.h>
#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

double milliseconds_since(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

/// Render without room for intermediate composites, or with the default cache while
/// changing the top Histogram Stretch of a stack.
int chain_benchmark(const std::vector<std::string_view>& arguments) {
    using namespace starbench;
    const bool slider = arguments.size() == 6 && arguments[5] == "slider";
    if ((!slider && arguments.size() != 5) || (arguments[1] != "cpu" && arguments[1] != "gpu")) {
        throw std::invalid_argument("chain cpu|gpu 24|60 1|3 1|2|4 [slider]");
    }
    const auto mp = std::stoi(std::string(arguments[2]));
    const auto channels = std::stoul(std::string(arguments[3]));
    const auto steps = std::stoul(std::string(arguments[4]));
    if ((mp != 24 && mp != 60) || (channels != 1 && channels != 3) ||
        (steps != 1 && steps != 2 && steps != 4) || (slider && steps == 1)) {
        throw std::invalid_argument("chain cpu|gpu 24|60 1|3 1|2|4 [slider]");
    }
    std::optional<GpuDevice> device;
    ExecutionContext context;
    if (arguments[1] == "gpu") {
        device.emplace(open_gpu_device());
        if (device->info().kind == GpuDeviceKind::software) {
            throw std::runtime_error("A hardware GPU is required");
        }
        context.gpu.device = &*device;
        std::printf("device %s\n", device->info().name.c_str());
    }
    Image image = Image::uninitialized(mp == 24 ? 6000 : 10000, mp == 24 ? 4000 : 6000, channels);
    auto samples = image.samples();
    detail::parallel_for(samples.size(), 65536, {}, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            const auto v = static_cast<std::uint32_t>(i) * 2654435761U;
            samples[i] = static_cast<float>(v >> 8U) * 0x1p-24F;
        }
    });
    Document document(std::move(image));
    if (!slider) {
        document.set_render_cache_limit(0);
    }
    for (std::size_t k = 0; k < steps; ++k) {
        const auto* process = find_process(k % 2 == 0 ? "invert" : "midtone_stretch");
        auto parameters = process->default_parameters();
        if (k % 2 != 0) {
            parameters.set("midtone", k == 1 ? 0.41 : 0.32);
        }
        document.add_adjustment_layer(*process, parameters, process->declaration().label, k + 1);
    }
    std::array<double, 5> times{};
    if (slider) {
        const auto top = document.active_layer();
        auto parameters = *document.layer(top).parameters();
        static_cast<void>(document.render(context));
        std::array<double, 5> warm{};
        for (std::size_t i = 0; i < times.size(); ++i) {
            document.drop_render_cache();
            const auto start = Clock::now();
            static_cast<void>(document.render(context));
            times[i] = milliseconds_since(start);
            parameters.set("midtone", 0.35 + static_cast<double>(i) * 0.01);
            document.set_adjustment_parameters(top, parameters);
            const auto changed = Clock::now();
            const auto output = document.render(context);
            warm[i] = milliseconds_since(changed);
            const auto stats = document.last_render_statistics();
            if (stats.reused_layers != steps - 1 || stats.device_layers != (device ? 1U : 0U)) {
                throw std::runtime_error("Unexpected composite or device use");
            }
            std::printf("change %zu cold %.3f warm %.3f hash %016" PRIx64 "\n", i, times[i],
                        warm[i], detail::sample_hash(*output));
        }
        std::sort(times.begin(), times.end());
        std::sort(warm.begin(), warm.end());
        std::printf("median cold %.3f warm %.3f\n", times[2], warm[2]);
        return 0;
    }
    std::optional<std::uint64_t> expected;
    for (std::size_t i = 0; i < 12; ++i) {
        document.drop_render_cache();
        detail::TileRunTimes profile;
        const bool profiling = i >= 7;
        if (profiling) {
            detail::measure_tile_runs(&profile);
        }
        const auto start = Clock::now();
        auto result = document.render(context);
        const double elapsed = milliseconds_since(start);
        detail::measure_tile_runs(nullptr);
        const auto hash = detail::sample_hash(*result);
        if ((expected && *expected != hash) ||
            document.last_render_statistics().device_layers != (device ? steps : 0)) {
            throw std::runtime_error("Inconsistent result or unexpected device");
        }
        expected = hash;
        if (i >= 2 && !profiling) {
            times[i - 2] = elapsed;
        }
        std::printf("run %zu ms %.3f hash %016" PRIx64 " tiles %zu runs %zu "
                    "buffers %.3f upload %.3f kernel %.3f download %.3f\n",
                    i, elapsed, hash, profile.tiles, profile.runs, profile.buffers * 1e3,
                    profile.write * 1e3, profile.kernel * 1e3, profile.read * 1e3);
    }
    std::sort(times.begin(), times.end());
    std::printf("median ms %.3f\n", times[2]);
    return 0;
}

const char* location_name(starbench::StateLocation location) {
    switch (location) {
    case starbench::StateLocation::memory:
        return "memory";
    case starbench::StateLocation::disk:
        return "disk";
    case starbench::StateLocation::recomputed:
        return "recomputed";
    case starbench::StateLocation::unavailable:
        break;
    }
    return "unavailable";
}

/// Converts the whole image for a screen 1600 pixels wide, on all cores; returns milliseconds.
double convert_for_screen(const starbench::Image& image, std::vector<std::uint32_t>& pixels) {
    constexpr std::size_t width = 1600;
    const double scale = static_cast<double>(width) / static_cast<double>(image.width());
    const auto height = static_cast<std::size_t>(static_cast<double>(image.height()) * scale);
    pixels.resize(width * height);
    const auto start = Clock::now();
    starbench::render_display(
        image, starbench::DisplayView{.left = 0.0, .top = 0.0, .scale = scale}, {},
        starbench::DisplayBuffer{
            .pixels = pixels, .width = width, .height = height, .stride = width});
    return milliseconds_since(start);
}

int history(const std::filesystem::path& file, const std::filesystem::path& folder, int pause_ms) {
    starbench::Image image = starbench::load_image(file);
    image.metadata() = {};
    const std::size_t image_bytes = image.sample_count() * sizeof(float);
    std::filesystem::create_directories(folder);
    starbench::HistorySettings settings;
    settings.memory_budget = 3 * image_bytes;
    settings.directory = folder;
    settings.disk_budget = std::size_t{2800} << 20U;
    starbench::HistoryStorage storage(settings);
    starbench::Document document(std::move(image), storage);
    std::vector<std::uint32_t> pixels;

    // The watcher of the memory over the budget.
    std::atomic<bool> stop{false};
    // Phase 0 applies the steps, phase 1 undoes them.
    std::atomic<int> phase{0};
    std::atomic<std::size_t> largest_excess[2] = {0, 0};
    std::atomic<std::int64_t> excess_microseconds[2] = {0, 0};
    std::thread watcher([&] {
        auto last = Clock::now();
        while (!stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            const auto now = Clock::now();
            const std::size_t memory = storage.usage().memory;
            if (memory > settings.memory_budget) {
                const int p = phase.load();
                largest_excess[p] =
                    std::max(largest_excess[p].load(), memory - settings.memory_budget);
                excess_microseconds[p] +=
                    std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();
            }
            last = now;
        }
    });

    const starbench::Process& stretch = *starbench::find_process("midtone_stretch");
    constexpr int steps = 40;
    double apply_total = 0.0;
    for (int step = 0; step < steps; ++step) {
        starbench::ParameterSet parameters = stretch.default_parameters();
        parameters.set("midtone", step % 2 == 0 ? 0.48 : 0.52);
        const auto start = Clock::now();
        document.apply(stretch, parameters);
        const std::shared_ptr<const starbench::Image> shown = document.render();
        apply_total += milliseconds_since(start);
        convert_for_screen(*shown, pixels);
    }
    std::printf("40 steps applied, %.0f ms each on average\n", apply_total / steps);
    storage.wait_until_idle();
    phase = 1;
    std::printf("idle: conversion %.1f ms\n", convert_for_screen(*document.render(), pixels));

    // Conversions after an undo that recomputed, after the undo that follows it, and the others.
    std::vector<double> recomputed;
    std::vector<double> next;
    std::vector<double> others;
    std::vector<double> recomputing_undos;
    bool previous_recomputed = false;
    for (int step = 0; step < steps && document.can_undo(); ++step) {
        const std::size_t position = document.history_position();
        const starbench::StateLocation location = document.state_info(position - 1).location;
        const auto start = Clock::now();
        document.undo();
        const std::shared_ptr<const starbench::Image> shown = document.render();
        const double undo_ms = milliseconds_since(start);
        const double convert_ms = convert_for_screen(*shown, pixels);
        std::printf("undo %2d, state in %-10s: undo %6.1f ms, conversion %6.1f ms\n", step + 1,
                    location_name(location), undo_ms, convert_ms);
        const bool recomputing = location == starbench::StateLocation::recomputed;
        (recomputing ? recomputed : (previous_recomputed ? next : others)).push_back(convert_ms);
        if (recomputing) {
            recomputing_undos.push_back(undo_ms);
        }
        previous_recomputed = recomputing;
        std::this_thread::sleep_for(std::chrono::milliseconds(pause_ms));
    }
    storage.wait_until_idle();
    stop = true;
    watcher.join();
    const auto summary = [](std::vector<double> values) {
        std::sort(values.begin(), values.end());
        if (values.empty()) {
            return std::string("none");
        }
        char text[128];
        std::snprintf(text, sizeof(text), "median %.1f ms, max %.1f ms (%zu)",
                      values[values.size() / 2], values.back(), values.size());
        return std::string(text);
    };
    std::printf("undos that recomputed: %s\n", summary(recomputing_undos).c_str());
    std::printf("conversion after an undo that recomputed: %s\n", summary(recomputed).c_str());
    std::printf("conversion after the undo that follows it: %s\n", summary(next).c_str());
    std::printf("conversion after the other undos: %s\n", summary(others).c_str());
    for (int p = 0; p < 2; ++p) {
        std::printf("memory over budget while %s: at most %.0f MiB, for %.2f s in all\n",
                    p == 0 ? "applying" : "undoing",
                    static_cast<double>(largest_excess[p].load()) / (1024.0 * 1024.0),
                    static_cast<double>(excess_microseconds[p].load()) / 1e6);
    }
    return 0;
}

int process(const std::filesystem::path& file, std::string_view identifier, std::string_view mode,
            unsigned threads, const std::vector<std::string_view>& assignments) {
    const starbench::Process* process = starbench::find_process(identifier);
    if (process == nullptr) {
        std::fprintf(stderr, "unknown process\n");
        return 1;
    }
    starbench::ParameterSet parameters = process->default_parameters();
    bool holes = false;
    for (const std::string_view assignment : assignments) {
        if (assignment == "holes") {
            holes = true;
            continue;
        }
        const std::size_t equals = assignment.find('=');
        parameters.set_from_text(assignment.substr(0, equals), assignment.substr(equals + 1));
    }
    starbench::Image input = starbench::load_image(file);
    if (holes) {
        for (std::size_t c = 0; c < input.channels(); ++c) {
            const std::span<float> plane = input.plane(c);
            for (std::size_t i = 101 * c; i < plane.size(); i += 1009) {
                plane[i] = std::numeric_limits<float>::quiet_NaN();
            }
        }
    }
    starbench::ExecutionContext context;
    context.thread_limit = threads;
    std::optional<starbench::GpuDevice> device;
    std::optional<starbench::Image> reference;
    if (mode != "cpu") {
        device.emplace(starbench::open_gpu_device());
        context.gpu.device = &*device;
        context.gpu.accuracy =
            mode == "fast" ? starbench::GpuAccuracy::fast : starbench::GpuAccuracy::reference;
        reference = input;
        process->apply(*reference, parameters);
    }
    const std::string where = mode == "cpu" ? std::to_string(threads) + " threads"
                                            : std::string(mode) + " on " + device->info().name;
    for (int run = 0; run < (device ? 5 : 3); ++run) {
        starbench::Image image = input;
        const auto start = Clock::now();
        process->apply(image, parameters, context);
        const double ms = milliseconds_since(start);
        std::printf("%s, %s: %.0f ms, hash %016" PRIx64, std::string(identifier).c_str(),
                    where.c_str(), ms, starbench::detail::sample_hash(image));
        if (reference) {
            const starbench::ProcessDeclaration& declaration = process->declaration();
            double tolerance = declaration.gpu ? declaration.gpu->tolerance : 0.0;
            if (mode == "fast" && declaration.fast_gpu) {
                tolerance = declaration.fast_gpu->tolerance;
            }
            double largest = 0.0;
            std::size_t beyond = 0;
            const auto a = reference->samples();
            const auto b = image.samples();
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (std::isfinite(a[i]) && std::isfinite(b[i])) {
                    const double difference =
                        std::abs(static_cast<double>(a[i]) - static_cast<double>(b[i]));
                    largest = std::max(largest, difference);
                    beyond += difference > tolerance ? 1U : 0U;
                }
            }
            std::printf(", largest difference from the CPU %.3g, %zu of %zu samples beyond the "
                        "tolerance %.3g",
                        largest, beyond, a.size(), tolerance);
        }
        std::printf("\n");
    }
    if (device) {
        // Once more with the steps of the tile loop measured, which waits for each kernel.
        starbench::detail::TileRunTimes times;
        starbench::detail::EqualisationProfile preparation;
        starbench::GpuUse use;
        context.gpu.use = &use;
        starbench::detail::measure_tile_runs(&times);
        starbench::Image image = input;
        const auto start = Clock::now();
        process->apply(image, parameters, context);
        const double ms = milliseconds_since(start);
        starbench::detail::measure_tile_runs(nullptr);
        std::printf("with the steps measured: %.0f ms; %zu tiles, %zu kernel runs: buffers and "
                    "result %.1f ms, copies to the device %.1f ms, kernels %.1f ms, copies from "
                    "the device %.1f ms, outside the tile loop %.1f ms\n",
                    ms, times.tiles, times.runs, times.buffers * 1e3, times.write * 1e3,
                    times.kernel * 1e3, times.read * 1e3,
                    ms - (times.buffers + times.write + times.kernel + times.read) * 1e3);
        if (identifier == "adaptive_histogram_equalisation") {
            if (use.processor.load() || !use.device.load()) {
                std::printf("equalisation on the CPU\n");
            } else if (preparation.batches == 0) {
                std::printf("host tables, device samples\n");
            } else {
                // Each kernel in the way of its own declaration; those in the same way are
                // named together.
                const auto way = [&](const char* kernel) {
                    return std::string(
                        starbench::detail::float64_way_name(starbench::detail::float64_way(
                            *device, starbench::detail::float64_arithmetic(kernel))));
                };
                const std::array<std::pair<const char*, const char*>, 6> kernels{{
                    {"weights", "equalisation_places"},
                    {"blocks", "equalisation_blocks"},
                    {"nodes", "equalisation_nodes"},
                    {"sums", "equalisation_sums"},
                    {"normalisation", "equalisation_tables"},
                    {"samples", "adaptive_histogram_equalisation"},
                }};
                std::vector<std::pair<std::string, std::string>> groups;
                for (const auto& [label, kernel] : kernels) {
                    const std::string chosen = way(kernel);
                    const auto group =
                        std::find_if(groups.begin(), groups.end(),
                                     [&](const auto& entry) { return entry.second == chosen; });
                    if (group == groups.end()) {
                        groups.emplace_back(label, chosen);
                    } else {
                        group->first += std::string(", ") + label;
                    }
                }
                std::string ways;
                for (const auto& [labels, chosen] : groups) {
                    ways += (ways.empty() ? "" : "; ") + labels + " " + chosen;
                }
                std::printf("device tables (%s; %zu batches), ms: upload %.3f, weights %.3f, "
                            "blocks %.3f, nodes and clipping %.3f, sums %.3f, normalisation "
                            "%.3f, samples %.3f, download %.3f\n",
                            ways.c_str(), preparation.batches,
                            preparation.upload * 1e3, preparation.places * 1e3,
                            preparation.blocks * 1e3, preparation.nodes * 1e3,
                            preparation.sums * 1e3, preparation.tables * 1e3, times.kernel * 1e3,
                            times.read * 1e3);
            }
        }
    }
    return 0;
}

// --- Calibration ------------------------------------------------------------------------------

/// A random number from 0 to below 1 for a position, the same on every run (SplitMix64).
double uniform(std::uint64_t seed, std::uint64_t position) {
    std::uint64_t z = seed * 0x9E3779B97F4A7C15ULL + position * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z ^= z >> 31U;
    return static_cast<double>(z >> 11U) * 0x1.0p-53;
}

/// Roughly Gaussian noise of standard deviation 1 (the sum of four uniform numbers).
double noise(std::uint64_t seed, std::uint64_t position) {
    double sum = 0.0;
    for (std::uint64_t k = 0; k < 4; ++k) {
        sum += uniform(seed, 4 * position + k);
    }
    return (sum - 2.0) * std::sqrt(3.0);
}

struct CalibrationScene {
    std::size_t width = 0;
    std::size_t height = 0;
    bool cfa = false;
};

/// The flat of a pixel: vignetting, a colour response with a CFA and a little pixel response.
double flat_at(const CalibrationScene& scene, std::size_t x, std::size_t y) {
    const double u = (static_cast<double>(x) / static_cast<double>(scene.width)) - 0.5;
    const double v = (static_cast<double>(y) / static_cast<double>(scene.height)) - 0.5;
    double colour = 1.0;
    if (scene.cfa) {
        const std::size_t place = (y % 2) * 2 + x % 2;
        colour = place == 0 ? 0.8 : place == 3 ? 0.6 : 1.0;
    }
    return colour * (1.0 - 0.6 * (u * u + v * v)) * (1.0 + 0.01 * noise(7, y * scene.width + x));
}

/// Bias and dark current of a pixel in data numbers, with hot pixels.
double bias_at(std::size_t y) { return 500.0 + (y % 2 == 0 ? 2.0 : 0.0); }
double dark_at(const CalibrationScene& scene, std::size_t x, std::size_t y) {
    const double chance = uniform(11, y * scene.width + x);
    return chance < 1.0 / 3000.0 ? 3000.0 + 40000.0 * chance * 3000.0 : 30.0;
}

void fill_plane(starbench::Image& image,
                const std::function<double(std::size_t, std::size_t)>& at) {
    const std::size_t width = image.width();
    const auto plane = image.plane(0);
    starbench::detail::parallel_for(image.height(), 16, {},
                                    [&](std::size_t begin, std::size_t end) {
                                        for (std::size_t y = begin; y < end; ++y) {
                                            for (std::size_t x = 0; x < width; ++x) {
                                                plane[y * width + x] = static_cast<float>(at(x, y));
                                            }
                                        }
                                    });
}

void add_keywords(starbench::Image& image, const CalibrationScene& scene) {
    image.metadata().keywords.push_back({"EXPTIME", 300.0, "seconds"});
    if (scene.cfa) {
        image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    }
}

struct CalibrationFiles {
    std::filesystem::path bias;
    std::filesystem::path dark;
    std::filesystem::path flat;
    std::filesystem::path defect_map;
    std::vector<std::filesystem::path> lights;
};

/// Writes the masters, the defect map and the raw lights of a scene.
CalibrationFiles write_scene(const CalibrationScene& scene, const std::filesystem::path& folder,
                             std::size_t frames) {
    using starbench::Image;
    CalibrationFiles files;
    const std::string stem = std::to_string(scene.width) + (scene.cfa ? "_cfa" : "_mono");
    const auto save = [&](const Image& image, const std::string& name,
                          starbench::SampleFormat format) {
        const std::filesystem::path path = folder / (stem + "_" + name + ".fits");
        starbench::SaveOptions options;
        options.sample_format = format;
        starbench::save_image(image, path, options);
        return path;
    };
    constexpr double dn = 65535.0;
    Image master = Image::uninitialized(scene.width, scene.height, 1);
    add_keywords(master, scene);
    fill_plane(master, [&](std::size_t x, std::size_t y) {
        return (bias_at(y) + 0.5 * noise(21, y * scene.width + x)) / dn;
    });
    files.bias = save(master, "bias", starbench::SampleFormat::float32);
    fill_plane(master, [&](std::size_t x, std::size_t y) {
        return (bias_at(y) + dark_at(scene, x, y) + 0.5 * noise(22, y * scene.width + x)) / dn;
    });
    files.dark = save(master, "dark", starbench::SampleFormat::float32);
    const starbench::DefectMap map = starbench::make_defect_map(master);
    files.defect_map = save(map.image, "defects", starbench::SampleFormat::float32);
    fill_plane(master, [&](std::size_t x, std::size_t y) {
        return (25000.0 * flat_at(scene, x, y) + 20.0 * noise(23, y * scene.width + x)) / dn;
    });
    files.flat = save(master, "flat", starbench::SampleFormat::float32);

    // Stars of a FWHM of 3 pixels on a sky of 1000 data numbers, moved a little from frame to
    // frame, with shot noise and read noise.
    const std::size_t stars = scene.width * scene.height / 20000;
    std::vector<float> sky(scene.width * scene.height);
    for (std::size_t f = 0; f < frames; ++f) {
        std::fill(sky.begin(), sky.end(), 1000.0F);
        const double sigma = 3.0 / 2.3548;
        for (std::size_t s = 0; s < stars; ++s) {
            const double cx = 10.0 + uniform(31, 2 * s) * static_cast<double>(scene.width - 20) +
                              0.37 * static_cast<double>(f % 4);
            const double cy =
                10.0 + uniform(31, 2 * s + 1) * static_cast<double>(scene.height - 20);
            const double peak = 300.0 + 30000.0 * std::pow(uniform(32, s), 4.0);
            const auto x0 = static_cast<std::size_t>(cx);
            const auto y0 = static_cast<std::size_t>(cy);
            for (std::size_t y = y0 - 6; y <= y0 + 6; ++y) {
                for (std::size_t x = x0 - 6; x <= x0 + 6; ++x) {
                    const double dx = static_cast<double>(x) - cx;
                    const double dy = static_cast<double>(y) - cy;
                    sky[y * scene.width + x] += static_cast<float>(
                        peak * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma)));
                }
            }
        }
        Image light = Image::uninitialized(scene.width, scene.height, 1);
        add_keywords(light, scene);
        fill_plane(light, [&](std::size_t x, std::size_t y) {
            const std::size_t i = y * scene.width + x;
            const double signal = flat_at(scene, x, y) * static_cast<double>(sky[i]);
            const double raw = bias_at(y) + dark_at(scene, x, y) + signal +
                               std::sqrt(signal + 25.0) * noise(100 + f, i);
            return std::clamp(std::round(raw), 0.0, dn) / dn;
        });
        char name[32];
        std::snprintf(name, sizeof(name), "light_%02zu", f);
        files.lights.push_back(save(light, name, starbench::SampleFormat::uint16));
    }
    return files;
}

std::uint64_t combined_hash(std::uint64_t hash, std::uint64_t part) {
    return hash * 0x100000001B3ULL ^ part;
}

double time_calibration(const starbench::CalibrationOptions& options,
                        const std::filesystem::path& light, starbench::Image* result = nullptr) {
    const starbench::CalibrationMasters masters(options);
    const starbench::ImageFileInfo info = starbench::inspect_image(light);
    starbench::Image image = starbench::load_image(light);
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    const auto start = Clock::now();
    static_cast<void>(masters.calibrate(image, "light", one, &info));
    const double ms = milliseconds_since(start);
    if (result != nullptr) {
        *result = std::move(image);
    }
    return ms;
}

void calibration_case(const CalibrationFiles& files, const std::filesystem::path& folder,
                      bool everything, unsigned threads, std::optional<std::size_t> budget) {
    starbench::CalibrationOptions options;
    options.master_bias = files.bias;
    options.master_dark = files.dark;
    options.master_flat = files.flat;
    if (everything) {
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        options.defect_map = files.defect_map;
        options.detect_defects = true;
        options.output_pedestal_mode = starbench::OutputPedestal::automatic;
        options.clip = true;
    }
    const std::filesystem::path& light = files.lights.front();
    std::printf("  %s\n", everything ? "everything on" : "default options");

    // The steps of one frame on one thread.
    const auto read_start = Clock::now();
    const starbench::ImageFileInfo info = starbench::inspect_image(light);
    const starbench::Image raw = starbench::load_image(light);
    const double read_ms = milliseconds_since(read_start);
    starbench::CalibrationOptions bare = options;
    bare.measure_noise = false;
    bare.defect_map.reset();
    bare.detect_defects = false;
    bare.output_pedestal_mode = starbench::OutputPedestal::literal;
    bare.clip = false;
    starbench::Image calibrated;
    const double arithmetic_ms = time_calibration(bare, light, &calibrated);
    starbench::CalibrationOptions with_noise = bare;
    with_noise.measure_noise = true;
    const double noise_ms = time_calibration(with_noise, light) - arithmetic_ms;
    double pedestal_ms = 0.0;
    double defects_ms = 0.0;
    if (everything) {
        starbench::CalibrationOptions with_pedestal = bare;
        with_pedestal.output_pedestal_mode = starbench::OutputPedestal::automatic;
        pedestal_ms = time_calibration(with_pedestal, light) - arithmetic_ms;
        const starbench::Image map = starbench::load_image(files.defect_map);
        starbench::DefectCorrectionOptions correction;
        correction.detect = true;
        starbench::ExecutionContext one;
        one.thread_limit = 1;
        const auto start = Clock::now();
        static_cast<void>(starbench::correct_defects(calibrated, &map, correction, one));
        defects_ms = milliseconds_since(start);
    }
    starbench::Image whole;
    const double whole_ms = time_calibration(options, light, &whole);
    const std::filesystem::path written = folder / "step_written.fits";
    const auto write_start = Clock::now();
    starbench::save_image(whole, written);
    const double write_ms = milliseconds_since(write_start);
    std::filesystem::remove(written);
    static_cast<void>(info);
    static_cast<void>(raw);
    std::printf("    one frame on one thread: read %.0f ms, arithmetic and scans %.0f ms, "
                "pedestal %.0f ms, noise %.0f ms, defects %.0f ms, write %.0f ms; calibrate "
                "%.0f ms in all, hash %016" PRIx64 "\n",
                read_ms, arithmetic_ms, pedestal_ms, noise_ms, defects_ms, write_ms, whole_ms,
                starbench::detail::sample_hash(whole));

    // The batch.
    starbench::CalibrationOutput output;
    output.directory = folder / "calibrated";
    output.existing = starbench::ExistingResults::replace;
    if (budget) {
        output.memory_budget = *budget;
    }
    starbench::ExecutionContext context;
    context.thread_limit = threads;
    const auto start = Clock::now();
    const starbench::CalibrationReport report =
        starbench::calibrate_frames(files.lights, options, output, context);
    const double batch_ms = milliseconds_since(start);
    std::uint64_t hash = 0;
    for (const starbench::CalibratedFrame& frame : report.frames) {
        if (frame.status != starbench::CalibratedFrame::Status::calibrated) {
            std::printf("    %s: %s\n", frame.input.string().c_str(), frame.error.c_str());
            continue;
        }
        hash = combined_hash(hash,
                             starbench::detail::sample_hash(starbench::load_image(frame.output)));
    }
    std::filesystem::remove_all(output.directory);
    std::printf("    batch of %zu frames, %u threads, budget %zu MiB: %.0f ms, %.0f ms per frame, "
                "hash %016" PRIx64 "\n",
                files.lights.size(), threads, output.memory_budget >> 20U, batch_ms,
                batch_ms / static_cast<double>(files.lights.size()), hash);
}

int calibration(const std::filesystem::path& folder, std::size_t frames, unsigned threads,
                std::optional<std::size_t> budget) {
    std::filesystem::create_directories(folder);
    const std::array<std::pair<std::size_t, std::size_t>, 2> sizes{{{6000, 4000}, {9600, 6250}}};
    for (const auto& [width, height] : sizes) {
        for (const bool cfa : {false, true}) {
            const CalibrationScene scene{width, height, cfa};
            std::printf("%zu x %zu (%.0f MP), %s\n", width, height,
                        static_cast<double>(width * height) / 1e6, cfa ? "CFA" : "mono");
            std::fflush(stdout);
            const CalibrationFiles files = write_scene(scene, folder, frames);
            calibration_case(files, folder, false, threads, budget);
            std::fflush(stdout);
            calibration_case(files, folder, true, threads, budget);
            std::fflush(stdout);
            for (const auto& entry : std::filesystem::directory_iterator(folder)) {
                if (entry.is_regular_file()) {
                    std::filesystem::remove(entry.path());
                }
            }
        }
    }
    return 0;
}

} // namespace

int integration_benchmark(const std::filesystem::path& folder,
                          const std::vector<std::string_view>& settings);
int save_benchmark(const std::filesystem::path& folder,
                   const std::vector<std::string_view>& arguments);

#ifdef STARBENCH_INTERACTIVE_BENCHMARK
int interactive_benchmark(int argc, char** argv);
#endif

int main(int argc, char** argv) {
    try {
        const std::vector<std::string_view> arguments(argv + 1, argv + argc);
        if (!arguments.empty() && arguments.front() == "chain") {
            return chain_benchmark(arguments);
        }
#ifdef STARBENCH_INTERACTIVE_BENCHMARK
        if (!arguments.empty() && arguments.front() == "interactive") {
            return interactive_benchmark(argc, argv);
        }
#endif
        if ((arguments.size() == 3 || arguments.size() == 4) && arguments[0] == "history") {
            return history(arguments[1], arguments[2],
                           arguments.size() == 4 ? std::stoi(std::string(arguments[3])) : 0);
        }
        if (arguments.size() >= 4 && arguments[0] == "process") {
            const bool gpu = arguments[3] == "gpu" || arguments[3] == "fast";
            return process(arguments[1], arguments[2], gpu ? arguments[3] : "cpu",
                           gpu ? 0U : static_cast<unsigned>(std::stoul(std::string(arguments[3]))),
                           {arguments.begin() + 4, arguments.end()});
        }
        if (arguments.size() >= 2 && arguments[0] == "integration") {
            return integration_benchmark(arguments[1], {arguments.begin() + 2, arguments.end()});
        }
        if (arguments.size() >= 3 && arguments[0] == "save") {
            return save_benchmark(arguments[1], {arguments.begin() + 2, arguments.end()});
        }
        if (arguments.size() >= 2 && arguments.size() <= 5 && arguments[0] == "calibration") {
            const auto number = [&](std::size_t index, std::size_t fallback) {
                return arguments.size() > index ? std::stoul(std::string(arguments[index]))
                                                : fallback;
            };
            std::optional<std::size_t> budget;
            if (arguments.size() == 5) {
                budget = number(4, 0) << 20U;
            }
            return calibration(arguments[1], number(2, 8), static_cast<unsigned>(number(3, 0)),
                               budget);
        }
        std::fprintf(stderr, "usage: engine_benchmark history <image> <history folder> [<pause>]\n"
                             "       engine_benchmark process <image> <process> "
                             "<threads>|gpu|fast [holes] [<parameter>=<value>...]\n"
                             "       engine_benchmark integration <folder> "
                             "[<setting>=<value>...]\n"
                             "       engine_benchmark calibration <folder> [<frames> [<threads> "
                             "[<budget MiB>]]]\n"
                             "       engine_benchmark save <folder> <layers> "
                             "noise|smooth|picture [<repeats>]\n");
        return 2;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
