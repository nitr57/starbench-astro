// SPDX-License-Identifier: GPL-3.0-or-later

// Measurements of saving, for review; not a test (engine_benchmark.cpp names the modes).
//
//     engine_benchmark save <folder> <layers> noise|smooth|picture [<repeats>]
//                           [snapshots=<count>] [portable]
//
// A colour image of 24 megapixels is saved in a folder of the benchmark's own, which it creates
// anew in the folder given and removes at the end, as a project with the number of pixel
// layers given (noise: random samples that compress badly; smooth: gradients that compress
// well), or with picture as an XISF and a FITS file of 32-bit floating-point samples. With
// snapshots, the project gets that many snapshots of the document's size with other content;
// it is saved once and opened again with its snapshots left in the file, and that document is
// saved, so that the snapshots are loaded during the save. With portable, the digest is taken
// with the portable SHA-256 code even where the processor has the instructions. Before
// each save the system's cache is written to the disk (sync), so that each save starts from
// a clean cache. The step's progress is recorded as the program shows it, and the digest of the
// written file is read before it takes its name, as the program does. For each save the
// elapsed seconds are printed at each tenth of the fraction, the fraction at each tenth of the
// time, the largest gap between the fraction and the share of the time passed, and what an
// estimate of the time left from the fraction alone (as the step's display computes it) said
// at each tenth of the time against the real time left. A project is read back once, for the
// cost of loading a snapshot. The benchmark stops where it cannot create its folder.

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/project_file.h>

#include "external/sha256.h"
#include "process/parallel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t width = 6000;
constexpr std::size_t height = 4000;

// Samples from 0 to 1 in every mantissa bit (noise) or gradients (smooth), different per seed.
starbench::Image content(bool noise, unsigned seed) {
    starbench::Image image = starbench::Image::uninitialized(width, height, 3);
    auto samples = image.samples();
    starbench::detail::parallel_for(height * 3, 16, {}, [&](std::size_t begin, std::size_t end) {
        for (std::size_t row = begin; row < end; ++row) {
            std::uint64_t state = (row + 1) * 0x9E3779B97F4A7C15ULL ^ seed;
            for (std::size_t x = 0; x < width; ++x) {
                float& sample = samples[row * width + x];
                if (noise) {
                    state ^= state << 13U;
                    state ^= state >> 7U;
                    state ^= state << 17U;
                    sample = static_cast<float>(state >> 40U) / 16777216.0F;
                } else {
                    sample = static_cast<float>((x + row % height + seed * 97) % 6000) / 6000.0F;
                }
            }
        }
    });
    return image;
}

struct Trace {
    Clock::time_point start;
    std::vector<std::pair<double, double>> points; // (seconds, fraction)
    double digest_end = 0;
    double end = 0;
};

double since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

// What the step's display says is left (step_feedback.cpp, remaining_seconds, without rounding).
double estimate_left(double elapsed, double fraction) {
    return fraction > 0 ? elapsed * (1.0 - fraction) / fraction : -1.0;
}

void print(const char* what, const Trace& trace) {
    const double total = trace.end;
    std::printf("%s: %.2f s; written and read back after %.2f s\n", what, total, trace.digest_end);
    std::printf("  seconds at fraction:");
    std::size_t at = 0;
    for (int tenth = 1; tenth <= 10; ++tenth) {
        const double wanted = tenth == 10 ? 0.99 : tenth / 10.0;
        while (at < trace.points.size() && trace.points[at].second < wanted)
            ++at;
        if (at < trace.points.size())
            std::printf(" %s%.0f%%=%.2f", tenth == 10 ? "" : "", wanted * 100,
                        trace.points[at].first);
    }
    std::printf("\n  fraction at time:  ");
    double gap = 0;
    double fraction = 0;
    std::size_t next = 0;
    for (int tenth = 1; tenth <= 9; ++tenth) {
        const double moment = total * tenth / 10.0;
        while (next < trace.points.size() && trace.points[next].first <= moment)
            fraction = trace.points[next++].second;
        std::printf(" %d0%%=%.3f", tenth, fraction);
    }
    std::printf("\n  estimate left / real left:");
    fraction = 0;
    next = 0;
    for (int tenth = 1; tenth <= 9; ++tenth) {
        const double moment = total * tenth / 10.0;
        while (next < trace.points.size() && trace.points[next].first <= moment)
            fraction = trace.points[next++].second;
        std::printf(" %.1f/%.1f", estimate_left(moment, fraction), total - moment);
    }
    // The gap just before each report, against the share of the time.
    double previous = 0;
    for (const auto& [seconds, value] : trace.points) {
        gap = std::max(gap, std::abs(seconds / total - previous));
        gap = std::max(gap, std::abs(seconds / total - value));
        previous = value;
    }
    gap = std::max(gap, std::abs(1.0 - previous));
    std::printf("\n  largest gap between fraction and time share: %.3f\n", gap);
}

void clean_cache() {
#ifndef _WIN32
    ::sync();
#endif
}

// A folder the benchmark creates in the folder given and removes with all it holds when it
// ends; no folder (an empty path) where none of the names it tries can be created there anew.
class OwnFolder {
  public:
    explicit OwnFolder(const std::filesystem::path& parent) {
        std::error_code error;
        std::filesystem::create_directories(parent, error);
        for (int number = 1; number <= 100 && !error; ++number) {
            const auto candidate = parent / ("starbench-save-benchmark-" + std::to_string(number));
            if (std::filesystem::create_directory(candidate, error) && !error) {
                path_ = candidate;
                return;
            }
        }
    }
    ~OwnFolder() {
        if (!path_.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path_, error);
        }
    }
    OwnFolder(const OwnFolder&) = delete;
    OwnFolder& operator=(const OwnFolder&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

  private:
    std::filesystem::path path_;
};

} // namespace

int save_benchmark(const std::filesystem::path& parent,
                   const std::vector<std::string_view>& arguments) {
    using namespace starbench;
    constexpr std::string_view snapshots_prefix = "snapshots=";
    std::vector<std::string_view> positional;
    std::size_t snapshots = 0;
    for (const std::string_view argument : arguments) {
        if (argument == "portable") {
            detail::Sha256::use_portable_code();
        } else if (argument.starts_with(snapshots_prefix)) {
            snapshots = std::stoul(std::string(argument.substr(snapshots_prefix.size())));
        } else {
            positional.push_back(argument);
        }
    }
    if (positional.empty() || positional.size() > 3) {
        throw std::invalid_argument("save <folder> <layers> noise|smooth|picture [<repeats>] "
                                    "[snapshots=<count>] [portable]");
    }
    const std::size_t layers = std::stoul(std::string(positional[0]));
    const std::string_view kind = positional.size() > 1 ? positional[1] : "noise";
    const int repeats = positional.size() > 2 ? std::stoi(std::string(positional[2])) : 1;
    const OwnFolder own(parent);
    if (own.path().empty()) {
        std::fprintf(stderr, "cannot create a folder of the benchmark's own in %s, so it stops\n",
                     parent.string().c_str());
        return 1;
    }
    const std::filesystem::path& folder = own.path();
    // The project the snapshots are read from.
    const std::filesystem::path source = folder / "snapshots.xisf";
    const bool with_source = snapshots > 0 && kind != "picture";
    std::printf("SHA-256 on the %s path\n",
                detail::Sha256::hardware_available() ? "hardware" : "portable");
    const bool noise = kind != "smooth";
    unsigned seed = 1;
    const auto make_document = [&](Image& composite) {
        Image base = content(noise, seed++);
        composite = base;
        Document made(std::move(base));
        if (kind != "picture") {
            for (std::size_t i = 0; i < layers; ++i) {
                made.add_pixel_layer(content(noise, seed++), "Layer " + std::to_string(i + 1),
                                     made.layer_count());
            }
        }
        return made;
    };
    Image composite;
    Document document = make_document(composite);
    // The project the snapshots are read from while the document is saved.
    if (with_source) {
        auto archive = document.archive();
        for (std::size_t i = 0; i < snapshots; ++i) {
            Image picture;
            Document state = make_document(picture);
            archive.snapshots.push_back({"Snapshot " + std::to_string(i + 1),
                                         std::make_shared<const Document>(std::move(state)),
                                         std::make_shared<const Image>(std::move(picture))});
        }
        document.set_archive(std::move(archive));
        ProjectSaveOptions options;
        options.replace_existing = false;
        static_cast<void>(save_project(document, composite, source, options));
        document = std::move(
            *read_project(source, HistoryStorage::shared(), {}, SnapshotLoading::on_demand)
                 .document);
    }
    const auto run = [&](const char* what, const std::filesystem::path& path, auto&& save) {
        for (int repeat = 0; repeat < repeats; ++repeat) {
            clean_cache();
            Trace trace;
            ExecutionContext context;
            context.progress = [&](double fraction) {
                trace.points.emplace_back(since(trace.start), fraction);
            };
            // The digest is taken by the save (the options' digest), as the program asks.
            const BeforePublish check = [&](const auto&, const auto&) {
                trace.digest_end = since(trace.start);
            };
            trace.start = Clock::now();
            save(path, context, check);
            trace.end = since(trace.start);
            std::printf("%s, %.0f MB: ", what,
                        static_cast<double>(std::filesystem::file_size(path)) / 1e6);
            print("saved", trace);
            if (kind != "picture" && snapshots == 0) {
                // What reading a snapshot back costs, for its share when one is saved.
                const auto start = Clock::now();
                static_cast<void>(read_project(path));
                std::printf("  read back in %.2f s\n", since(start));
            }
            std::fflush(stdout);
            std::filesystem::remove(path);
        }
    };
    if (kind == "picture") {
        for (const char* extension : {".xisf", ".fits"}) {
            run(extension, folder / (std::string("picture") + extension),
                [&](const auto& path, const auto& context, const auto& check) {
                    SaveOptions options;
                    options.before_publish = check;
                    options.digest = true;
                    if (!save_image(composite, path, options, context).digest)
                        throw std::runtime_error("no digest");
                });
        }
        return 0;
    }
    const std::string what = std::to_string(layers) + " " + std::string(kind) + " layers, " +
                             std::to_string(snapshots) + " snapshots in the file";
    run(what.c_str(), folder / "project.xisf",
        [&](const auto& path, const auto& context, const auto& check) {
            ProjectSaveOptions options;
            options.before_publish = check;
            options.digest = true;
            if (!save_project(document, composite, path, options, context).digest)
                throw std::runtime_error("no digest");
        });
    return 0;
}
