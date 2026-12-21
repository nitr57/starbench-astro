// SPDX-License-Identifier: GPL-3.0-or-later

// engine_benchmark interactive <process> cpu|gpu 24|60 1|3 [profile|sweep]
// Fresh input, slider change, Apply. The optional profile serialises tile dispatches.
// A sweep times five consecutive slider changes on one unchanged input instead.

#include "document/history_store.h"
#include "gpu/tiled_kernel.h"
#include "process/parallel.h"

#include "image_session.h"
#include "log.h"

#include <QApplication>
#include <QEventLoop>
#include <QThreadPool>

#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <stdexcept>
#include <string_view>

namespace {

using namespace starbench;
using namespace starbench::app;
using Clock = std::chrono::steady_clock;

Image scene(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = Image::uninitialized(width, height, channels);
    auto samples = image.samples();
    detail::parallel_for(samples.size(), 65536, {}, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            auto n = static_cast<std::uint32_t>(i) + seed * 123456789U;
            n = (n ^ (n >> 16)) * 0x7feb352dU;
            n = (n ^ (n >> 15)) * 0x846ca68bU;
            samples[i] = 0.06F + static_cast<float>(n ^ (n >> 16)) * 0x1p-38F;
        }
    });
    return image;
}

void check(const Image& preview, const Image& applied, const Process& process, bool fast) {
    const auto a = preview.samples();
    const auto b = applied.samples();
    if (a.size() != b.size()) {
        throw std::runtime_error("Wrong size");
    }
    if (!fast) {
        if (std::memcmp(a.data(), b.data(), a.size_bytes()) != 0) {
            throw std::runtime_error("Reference preview differs from Apply");
        }
        return;
    }
    const auto& limits = *process.declaration().fast_gpu;
    std::size_t outside = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!std::isfinite(a[i]) || !std::isfinite(b[i])) {
            throw std::runtime_error("Non-finite result");
        }
        if (std::abs(static_cast<double>(a[i]) - b[i]) > limits.tolerance) {
            ++outside;
        }
    }
    if (static_cast<double>(outside) > limits.outlier_fraction * static_cast<double>(a.size())) {
        throw std::runtime_error("Fast preview outside tolerance");
    }
}

} // namespace

int interactive_benchmark(int argc, char** argv) {
    const bool sweep = argc == 7 && std::string_view(argv[6]) == "sweep";
    const bool profile = argc == 7 && std::string_view(argv[6]) == "profile";
    if (argc < 6 || argc > 7 || (argc == 7 && !profile && !sweep)) {
        throw std::invalid_argument("interactive <process> cpu|gpu 24|60 1|3 [profile|sweep]");
    }
    const auto* process = find_process(argv[2]);
    const bool stretch = std::string_view(argv[2]) == "auto_stretch";
    const bool gpu = std::string_view(argv[3]) == "gpu";
    const auto mp = std::stoi(argv[4]);
    const auto channels = std::stoul(argv[5]);
    if (!process ||
        (!stretch && std::string_view(argv[2]) != "wavelet_sharpening" &&
         std::string_view(argv[2]) != "wavelet_noise_reduction") ||
        (!gpu && std::string_view(argv[3]) != "cpu") || (mp != 24 && mp != 60) ||
        (channels != 1 && channels != 3)) {
        throw std::invalid_argument("Expected Auto Stretch or a wavelet, cpu|gpu 24|60 1|3");
    }
    QApplication application(argc, argv);
    QThreadPool pool;
    Log log;
    auto devices = std::make_shared<GpuDevicePool>();
    ComputeChoice choice = ComputeDevices::cpu();
    if (gpu) {
        const auto& info = devices->device(0)->info();
        if (info.kind == GpuDeviceKind::software) {
            throw std::runtime_error("No hardware Vulkan device");
        }
        std::printf("%s controls=%d fma=%d\n", info.name.c_str(), info.float64_float_controls,
                    info.float64_fma);
        choice.gpu_index = 0;
        choice.name = QString::fromStdString(info.name);
    }
    const bool fast = gpu && !stretch;
    const PreviewChoice preview(choice, fast ? choice.gpu_index : std::nullopt);
    std::array<std::array<double, 5>, 4> results{};
    for (unsigned run = 0; run < 5; ++run) {
        ImageSession session({},
                             make_rendered_document(scene(mp == 24 ? 6000 : 10000,
                                                          mp == 24 ? 4000 : 6000, channels, run)),
                             devices, pool, log);
        QObject owner;
        QEventLoop loop;
        QObject::connect(&session, &ImageSession::preview_busy_changed, &loop, [&](bool busy) {
            if (!busy)
                loop.quit();
        });
        bool applied = false;
        QObject::connect(&session, &ImageSession::step_finished, &loop,
                         [&](QObject*, const StepResult& step) {
                             applied = step.kind == StepResult::Kind::applied;
                             loop.quit();
                         });
        auto parameters = process->default_parameters();
        detail::TileRunTimes times;
        if (profile)
            detail::measure_tile_runs(&times);
        const auto cpu = std::clock();
        std::array<double, 5> changes{};
        for (unsigned slider = 0; slider < (sweep ? 6U : 2U); ++slider) {
            if (slider) {
                parameters.set(stretch ? "background_target" : "amount",
                               (stretch ? 0.31 : 0.8) + 0.01 * (slider - 1));
            }
            const auto start = Clock::now();
            session.show_preview(&owner, *process, parameters, preview);
            if (session.preview_busy())
                loop.exec();
            const double elapsed =
                std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            if (!session.shown().preview_result ||
                session.exact_generation() != session.preview_generation()) {
                throw std::runtime_error("Missing full preview");
            }
            if (!sweep) {
                results[slider][run] = elapsed;
            } else if (slider) {
                changes[slider - 1] = elapsed;
                std::printf("change %u ms %.3f preview %016" PRIx64 "\n", slider, elapsed,
                            detail::sample_hash(*session.shown().image));
            }
        }
        if (sweep) {
            std::sort(changes.begin(), changes.end());
            std::printf("median ms change %.3f\n", changes[2]);
            return 0;
        }
        const auto shown = session.shown().image;
        const auto start = Clock::now();
        if (!session.apply(&owner, *process, parameters, choice)) {
            throw std::runtime_error("Apply refused");
        }
        if (session.busy())
            loop.exec();
        results[2][run] = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        results[3][run] = results[1][run] + results[2][run];
        const double cores = 1000.0 * static_cast<double>(std::clock() - cpu) / CLOCKS_PER_SEC /
                             (results[0][run] + results[3][run]);
        detail::measure_tile_runs(nullptr);
        if (!applied || (profile && gpu && times.tiles == 0)) {
            throw std::runtime_error("Missing step or device execution");
        }
        check(*shown, *session.image(), *process, fast);
        if (profile && gpu && stretch) {
            Image reference = scene(mp == 24 ? 6000 : 10000, mp == 24 ? 4000 : 6000, channels, run);
            process->apply(reference, parameters);
            const auto actual = session.image()->samples();
            const auto expected = reference.samples();
            double largest = 0.0;
            for (std::size_t i = 0; i < actual.size(); ++i) {
                const double difference = std::abs(static_cast<double>(actual[i]) - expected[i]);
                if (!(difference <= process->declaration().gpu->tolerance)) {
                    throw std::runtime_error("Auto Stretch outside device tolerance");
                }
                largest = std::max(largest, difference);
            }
            std::printf("maximum GPU error %.9g\n", largest);
        }
        std::printf("run %u cold %.3f slider %.3f apply %.3f cores %.2f "
                    "hash %016" PRIx64 " preview %016" PRIx64 " tiles %zu "
                    "buffers %.3f upload %.3f kernel %.3f download %.3f\n",
                    run, results[0][run], results[1][run], results[2][run], cores,
                    detail::sample_hash(*session.image()), detail::sample_hash(*shown), times.tiles,
                    1e3 * times.buffers, 1e3 * times.write, 1e3 * times.kernel, 1e3 * times.read);
        std::fflush(stdout);
    }
    for (auto& values : results)
        std::sort(values.begin(), values.end());
    std::printf("median ms cold %.3f slider %.3f apply %.3f slider+apply %.3f\n", results[0][2],
                results[1][2], results[2][2], results[3][2]);
    return 0;
}
