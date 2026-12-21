// SPDX-License-Identifier: GPL-3.0-or-later

// The history storage (starbench/history.h): images recomputed and read back from disk exactly,
// for every process; checkpoints at the recompute limit; GPU steps and steps that cannot be
// repeated kept on disk; the files and their removal, also of crashed runs; failures to write and
// read; the memory budget shared by documents; the disk budget; the queries; moves to any state;
// and copies of a document used on several threads while the storage moves their images.

#include "document_test_support.h"
#include "test_support.h"

#include "document/document_implementation.h"
#include "document/history_files.h"
#include "document/history_store.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::HistoryEvent;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::StateInfo;
using starbench::StateLocation;
using starbench::test::DocumentSnapshot;
using starbench::test::OffsetProcess;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace starbench::detail {

/// The private parts of the storage that the tests change.
struct HistoryTestAccess {
    /// Changes the recorded hash of every dropped image that would be recomputed, as if
    /// recomputing gave other samples. Returns the number of images changed.
    static std::size_t corrupt_recomputed_hashes(const HistoryStorage& storage) {
        HistoryStore& store = *HistoryAccess::store(storage);
        const std::lock_guard lock(store.mutex_);
        std::size_t changed = 0;
        for (auto& [id, record] : store.records_) {
            if (record->recipe_ && store.dropped_locked(*record) && record->hash_) {
                *record->hash_ ^= 1U;
                ++changed;
            }
        }
        return changed;
    }

    /// Whether the storage makes room for bytes more on a disk with free_bytes free, when its
    /// files (of no record, so none can be deleted) take in_use bytes.
    static bool room_for(const HistoryStorage& storage, std::size_t in_use, std::size_t bytes,
                         std::uint64_t free_bytes) {
        HistoryStore& store = *HistoryAccess::store(storage);
        const std::lock_guard lock(store.mutex_);
        store.disk_in_use_ = in_use;
        const bool room = store.make_room_locked(bytes, free_bytes);
        store.disk_in_use_ = 0;
        return room;
    }

    /// Lets the storage use these operations on files from now on.
    static void replace_files(const HistoryStorage& storage, HistoryFileOperations operations) {
        HistoryStore& store = *HistoryAccess::store(storage);
        const std::lock_guard lock(store.mutex_);
        store.files_ = std::make_shared<const HistoryFileOperations>(std::move(operations));
    }
};

} // namespace starbench::detail

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

ParameterSet stretch(double midtone) {
    ParameterSet parameters = process("midtone_stretch").default_parameters();
    parameters.set("midtone", midtone);
    return parameters;
}

/// A dark image like a linear image from stacking, with special values.
Image dark_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = varied_image(width, height, channels, seed);
    for (float& sample : image.samples()) {
        sample = std::abs(sample) / 8.0F;
    }
    starbench::test::add_special_values(image, seed);
    return image;
}

/// Whether two steps of the process with its defaults keep the weights of a mask from 0 to 1.
bool keeps_weights(const Process& process, Image weights) {
    try {
        for (int step = 0; step < 2; ++step) {
            process.apply(weights, starbench::test::defaults_without_catalogue(process));
        }
    } catch (const starbench::ProcessError&) {
        // A process that needs a colour image (Broadband Star Colour, Dual-Band Separation)
        // refuses a mask.
        return false;
    }
    return std::all_of(weights.samples().begin(), weights.samples().end(),
                       [](float weight) { return weight >= 0.0F && weight <= 1.0F; });
}

HistorySettings settings(std::size_t memory_budget, std::filesystem::path directory = {},
                         double recompute_limit = 1e9) {
    HistorySettings result;
    result.memory_budget = memory_budget;
    result.directory = std::move(directory);
    result.recompute_limit = recompute_limit;
    return result;
}

std::size_t bytes_of(std::size_t width, std::size_t height, std::size_t channels) {
    return width * height * channels * sizeof(float);
}

/// The image files of the storage's process directory, in the order they were made.
std::vector<std::filesystem::path> image_files(const HistoryStorage& storage) {
    std::vector<std::filesystem::path> files;
    const std::filesystem::path directory = storage.usage().process_directory;
    if (directory.empty()) {
        return files;
    }
    std::error_code error;
    for (auto entry = std::filesystem::directory_iterator(directory, error);
         !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        if (entry->path().extension() == ".raw") {
            files.push_back(entry->path());
        }
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return std::stoull(a.stem().string()) < std::stoull(b.stem().string());
    });
    return files;
}

/// Applies steps and keeps a snapshot of every state, position by position. The visibility of
/// layers is no step: a state is expected with the visibility each layer had when the document
/// last held it (see "History" in document.h).
class Recorder {
  public:
    explicit Recorder(Document& document) : document_(document) {
        states_.push_back(snapshot(document));
        remember_visibility();
    }

    void apply(const Process& process, const ParameterSet& parameters,
               const ExecutionContext& context = {}) {
        document_.apply(process, parameters, context);
        recorded();
    }

    /// Takes the snapshot after a step made directly on the document, or after a change that is
    /// no step (the visibility of a layer, the active layer).
    void recorded() {
        states_.resize(document_.history_position());
        states_.push_back(snapshot(document_));
        remember_visibility();
    }

    [[nodiscard]] DocumentSnapshot state(std::size_t position) const {
        DocumentSnapshot state = states_.at(position);
        for (auto& layer : state.layers) {
            if (const auto found = visibility_.find(layer.id); found != visibility_.end()) {
                layer.visible = found->second;
            }
        }
        return state;
    }

    /// Undoes everything, then redoes everything, comparing every state with its snapshot.
    void undo_and_redo_all(const HistoryStorage& storage) {
        const std::size_t end = document_.history_position();
        while (document_.history_position() > 0) {
            storage.wait_until_idle();
            REQUIRE(document_.can_undo());
            document_.undo();
            CAPTURE(document_.history_position());
            CHECK(same_state(snapshot(document_), state(document_.history_position())));
        }
        while (document_.history_position() < end) {
            storage.wait_until_idle();
            REQUIRE(document_.can_redo());
            document_.redo();
            CAPTURE(document_.history_position());
            CHECK(same_state(snapshot(document_), state(document_.history_position())));
        }
    }

  private:
    void remember_visibility() {
        for (const LayerId id : document_.layer_ids()) {
            visibility_[id] = document_.layer(id).visible();
        }
    }

    Document& document_;
    std::vector<DocumentSnapshot> states_;
    /// The visibility of each layer when the document last held it.
    std::map<LayerId, bool> visibility_;
};

} // namespace

TEST_CASE("the default history settings", "[document][storage]") {
    if (starbench::physical_memory() > 0) {
        CHECK(starbench::default_history_memory_budget() == starbench::physical_memory() / 4);
    } else {
        CHECK(starbench::default_history_memory_budget() == std::size_t{2} << 30U);
    }
    const HistorySettings defaults;
    CHECK(defaults.memory_budget == starbench::default_history_memory_budget());
    CHECK(defaults.directory.empty());
    CHECK(defaults.disk_budget == starbench::default_history_disk_budget);
    CHECK(defaults.recompute_limit == starbench::default_recompute_limit);
    CHECK(HistoryStorage::shared() == HistoryStorage::shared());
    CHECK(HistoryStorage::shared().settings().directory.empty());
    CHECK_FALSE(HistoryStorage::shared().usage().disk_usable);

    const Document document(varied_image(5, 4, 1));
    CHECK(document.history_storage() == HistoryStorage::shared());
    const HistoryStorage own(settings(0));
    const Document other(varied_image(5, 4, 1), own);
    CHECK(other.history_storage() == own);
    CHECK_FALSE(other.history_storage() == HistoryStorage::shared());
    const Document copy = other;
    CHECK(copy.history_storage() == own);
}

TEST_CASE("the hash of the samples does not depend on the threads and sees every bit",
          "[document][storage]") {
    // More than two blocks of the hash.
    Image image = varied_image(1500, 1500, 1, 5);
    const auto hash_with = [&](const Image& of, unsigned threads) {
        ExecutionContext context;
        context.thread_limit = threads;
        return starbench::detail::sample_hash(of, context);
    };
    const std::uint64_t hash = hash_with(image, 1);
    for (const unsigned threads : {2U, 3U, 0U}) {
        CHECK(hash_with(image, threads) == hash);
    }
    Image changed = image;
    changed.samples().back() = std::nextafter(changed.samples().back(), 2.0F);
    CHECK(hash_with(changed, 0) != hash);
    changed = image;
    changed.samples()[1U << 20U] = -changed.samples()[1U << 20U];
    CHECK(hash_with(changed, 0) != hash);
    Image other_shape(1500 * 1500 / 2, 2, 1);
    std::copy(image.samples().begin(), image.samples().end(), other_shape.samples().begin());
    CHECK(hash_with(other_shape, 0) != hash);
}

TEST_CASE("states recomputed and read back from disk are bit-identical for every process",
          "[document][storage]") {
    constexpr std::size_t width = 23;
    constexpr std::size_t height = 17;
    for (const Process* each : starbench::test::builtin_processes()) {
        for (const int variant : {0, 1, 2}) {
            // 0: the pixels; 1: the pixels within a selection; 2: a mask within an inverted
            // selection.
            CAPTURE(each->declaration().identifier, variant);
            if (variant == 2 && !keeps_weights(*each, weight_image(width, height, 8))) {
                // The document refuses such a result for a mask (gradient removal, which can
                // take weights below 0); the process is tested on pixels.
                continue;
            }
            if (each->declaration().header_only) {
                // Its steps hold no image to recompute or store (image_header_test.cpp).
                continue;
            }
            if (each->check_for(starbench::test::defaults_without_catalogue(*each),
                                {width, height, 3})) {
                // Defaults that no image suits by itself: Continuum Subtraction needs a
                // continuum image chosen and reads it in every step, which the document keeps
                // (continuum_subtraction_test.cpp).
                continue;
            }
            if (variant < 2 && each->declaration().makes_selection) {
                // Its single-channel result cannot replace colour pixels; the steps that make
                // the selection with it are tested in document_selection_test.cpp.
                continue;
            }
            const auto directory = starbench::test::fresh_directory("storage-every-process-" +
                                                                    each->declaration().identifier +
                                                                    "-" + std::to_string(variant));
            // Nothing stays in memory; every image is recomputed or written to disk.
            const HistoryStorage storage(settings(0, directory));
            Document document(dark_image(width, height, 3, 7), storage);
            Recorder recorder(document);
            const LayerId layer = document.active_layer();
            if (variant == 2) {
                document.set_layer_mask(layer, weight_image(width, height, 8));
                // Choosing the target belongs to the state of the last step.
                document.set_active_layer(layer, true);
                recorder.recorded();
            }
            if (variant > 0) {
                document.set_selection(weight_image(width, height, 9));
                recorder.recorded();
            }
            if (variant == 2) {
                document.invert_selection();
                recorder.recorded();
            }
            const std::size_t first = document.history_position();
            // Two steps in a row: the second is recomputed from the recomputed first.
            recorder.apply(*each, starbench::test::defaults_without_catalogue(*each));
            recorder.apply(*each, starbench::test::defaults_without_catalogue(*each));
            storage.wait_until_idle();

            // A step on a target replaces the target's image; a process that changes the size
            // acts on the whole image and replaces the pixels, the mask and the selection (its
            // defaults keep the size, as crop's do).
            std::size_t bytes = bytes_of(width, height, variant == 2 ? 1 : 3);
            if (!each->declaration().keeps_size) {
                bytes = bytes_of(width, height, 3) +
                        (variant >= 1 ? bytes_of(width, height, 1) : 0) +
                        (variant == 2 ? bytes_of(width, height, 1) : 0);
            }
            const StateInfo before = document.state_info(first);
            CHECK(before.location == StateLocation::disk);
            CHECK(before.disk_bytes == bytes);
            const StateInfo between = document.state_info(first + 1);
            CHECK(between.location == StateLocation::recomputed);
            CHECK(between.recompute_seconds > 0.0);
            CHECK(between.disk_bytes == bytes);
            CHECK(document.state_info(first + 2).location == StateLocation::memory);
            CHECK(document.history_memory() == 0);
            CHECK(document.history_disk() >= bytes);
            CHECK(storage.usage().disk == document.history_disk());

            recorder.undo_and_redo_all(storage);
        }
    }
}

TEST_CASE("states before and after crops are stored and recomputed at their own size",
          "[document][storage]") {
    const auto directory = starbench::test::fresh_directory("storage-crop");
    // Nothing stays in memory; every image is recomputed or written to disk.
    const HistoryStorage storage(settings(0, directory));
    Document document(dark_image(41, 29, 3, 7), storage);
    Recorder recorder(document);
    const LayerId layer = document.active_layer();
    document.set_layer_mask(layer, weight_image(41, 29, 8));
    recorder.recorded();
    document.duplicate_layer(layer);
    recorder.recorded();
    document.set_selection(weight_image(41, 29, 9));
    recorder.recorded();
    document.invert_selection();
    recorder.recorded();
    const std::size_t first = document.history_position();

    // Two crops in a row, then a step on the cropped pixels.
    ParameterSet crop = process("crop").default_parameters();
    crop.set("left", std::int64_t{5});
    crop.set("top", std::int64_t{3});
    crop.set("width", std::int64_t{30});
    crop.set("height", std::int64_t{20});
    recorder.apply(process("crop"), crop);
    crop.set("left", std::int64_t{2});
    crop.set("top", std::int64_t{2});
    crop.set("width", std::int64_t{20});
    crop.set("height", std::int64_t{10});
    recorder.apply(process("crop"), crop);
    recorder.apply(process("midtone_stretch"), stretch(0.3));
    storage.wait_until_idle();
    REQUIRE(document.width() == 20);
    REQUIRE(document.height() == 10);

    // The state before the crops is on disk at the old size: the pixels (shared by the
    // duplicate), the mask and the selection; the crops are recomputed from it.
    const std::size_t old_bytes = bytes_of(41, 29, 3) + 2 * bytes_of(41, 29, 1);
    const StateInfo before = document.state_info(first);
    CHECK(before.location == StateLocation::disk);
    CHECK(before.disk_bytes == old_bytes);
    const StateInfo cropped = document.state_info(first + 1);
    CHECK(cropped.location == StateLocation::recomputed);
    CHECK(cropped.disk_bytes == old_bytes);
    CHECK(document.state_info(first + 3).location == StateLocation::memory);

    recorder.undo_and_redo_all(storage);
}

TEST_CASE("kept images cut chains of recomputed steps at the recompute limit",
          "[document][storage]") {
    constexpr std::size_t width = 160;
    constexpr std::size_t height = 120;
    const Image image = dark_image(width, height, 3, 11);
    // The run time of one step here, so that a few steps fit within the limit.
    std::vector<double> times;
    for (int i = 0; i < 7; ++i) {
        Image copy = image;
        const auto start = std::chrono::steady_clock::now();
        process("midtone_stretch").apply(copy, stretch(0.4));
        times.push_back(
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
    std::sort(times.begin(), times.end());
    const double limit = 3.5 * times[times.size() / 2];
    CAPTURE(limit);

    const HistoryStorage storage(
        settings(0, starbench::test::fresh_directory("storage-checkpoints"), limit));
    Document document(image, storage);
    Recorder recorder(document);
    constexpr std::size_t steps = 30;
    for (std::size_t i = 0; i < steps; ++i) {
        recorder.apply(process("midtone_stretch"), stretch(0.4 + 0.005 * static_cast<double>(i)));
    }
    storage.wait_until_idle();

    std::size_t on_disk = 0;
    std::size_t recomputed = 0;
    for (std::size_t position = 0; position < steps; ++position) {
        CAPTURE(position);
        const StateInfo info = document.state_info(position);
        if (info.location == StateLocation::recomputed) {
            ++recomputed;
            CHECK(info.recompute_seconds <= limit * (1.0 + 1e-9));
        } else {
            CHECK(info.location == StateLocation::disk);
            CHECK(info.disk_bytes == bytes_of(width, height, 3));
            ++on_disk;
        }
    }
    CHECK(document.state_info(0).location == StateLocation::disk);
    // The original image and checkpoints between the recomputed steps.
    CHECK(on_disk >= 2);
    CHECK(recomputed >= 1);
    CHECK(document.history_memory() == 0);

    recorder.undo_and_redo_all(storage);
}

TEST_CASE("steps on a GPU device are kept on disk, never recomputed", "[document][storage][gpu]") {
    starbench::test::on_each_device([](GpuDevice& device) {
        const HistoryStorage storage(settings(0, starbench::test::fresh_directory("storage-gpu")));
        Document document(dark_image(64, 48, 3, 13), storage);
        Recorder recorder(document);
        ExecutionContext on_device;
        on_device.gpu.device = &device;
        REQUIRE(process("midtone_stretch").declaration().gpu);
        const Process& hyperbolic = process("generalised_hyperbolic_stretch");
        REQUIRE_FALSE(hyperbolic.declaration().gpu);
        // On the device; on the CPU; with a device given to a process that runs on the CPU.
        recorder.apply(process("midtone_stretch"), stretch(0.3), on_device);
        recorder.apply(process("midtone_stretch"), stretch(0.6));
        recorder.apply(hyperbolic, hyperbolic.default_parameters(), on_device);
        recorder.apply(process("midtone_stretch"), stretch(0.5));
        storage.wait_until_idle();

        CHECK(document.state_info(0).location == StateLocation::disk);
        CHECK(document.state_info(1).location == StateLocation::disk);
        CHECK(document.state_info(2).location == StateLocation::recomputed);
        CHECK(document.state_info(3).location == StateLocation::recomputed);
        CHECK(document.state_info(3).disk_bytes == bytes_of(64, 48, 3));
        recorder.undo_and_redo_all(storage);
    });
}

TEST_CASE("steps of a fast GPU variant are kept as they came out, also without the device",
          "[document][storage][gpu][fast]") {
    const Process& masked = process("masked_stretch");
    REQUIRE(masked.declaration().fast_gpu);
    REQUIRE(masked.declaration().fast_gpu->may_be_kept);
    ParameterSet parameters = masked.default_parameters();
    parameters.set("steps", std::int64_t{200});
    parameters.set("background_ceiling", 0.3);
    // A linear sky without special values, whose fast result differs from the CPU's.
    Image sky = varied_image(64, 48, 3, 41);
    for (float& sample : sky.samples()) {
        sample = 0.02F + std::abs(sample) / 16.0F;
    }
    Image cpu = sky;
    masked.apply(cpu, parameters);
    const auto fast_with = [&](const ExecutionContext& context) {
        Image result = sky;
        masked.apply(result, parameters, context);
        return result;
    };
    // Memory (a large budget), disk (none in memory), and dropped for good (no directory).
    for (const int tier : {0, 1, 2}) {
        CAPTURE(tier);
        const HistoryStorage storage(
            tier == 0   ? settings(std::size_t{1} << 30U)
            : tier == 1 ? settings(0, starbench::test::fresh_directory("storage-fast"))
                        : settings(0));
        Document document(sky, storage);
        Recorder recorder(document);
        Image fast;
        starbench::test::on_each_device([&](GpuDevice& device) {
            if (!fast.empty()) {
                return;
            }
            ExecutionContext context;
            context.gpu.device = &device;
            context.gpu.accuracy = starbench::GpuAccuracy::fast;
            fast = fast_with(context);
            // Two steps of the fast variant and one on the CPU between them.
            recorder.apply(masked, parameters, context);
            recorder.apply(process("midtone_stretch"), stretch(0.6));
            recorder.apply(masked, parameters, context);
        });
        if (fast.empty()) {
            SKIP("no usable GPU device");
        }
        // The device is gone: what follows runs without it.
        REQUIRE_FALSE(starbench::test::identical(fast, cpu));
        storage.wait_until_idle();
        if (tier == 0) {
            CHECK(document.state_info(1).location == StateLocation::memory);
            CHECK(document.state_info(2).location == StateLocation::memory);
        } else if (tier == 1) {
            // The first fast step's result is kept on disk; the CPU step after it is recomputed
            // from it; never the fast steps.
            CHECK(document.state_info(1).location == StateLocation::disk);
            CHECK(document.state_info(2).location == StateLocation::recomputed);
        } else {
            CHECK(document.state_info(1).location == StateLocation::unavailable);
        }
        if (tier == 2) {
            // Undo stops before the first state that holds an image dropped for good; whatever
            // it reaches is exact.
            while (document.can_undo()) {
                document.undo();
                CHECK(same_state(snapshot(document), recorder.state(document.history_position())));
            }
            CHECK(document.history_position() >= 2);
            while (document.can_redo()) {
                document.redo();
                CHECK(same_state(snapshot(document), recorder.state(document.history_position())));
            }
            CHECK(document.history_position() == 3);
            continue;
        }
        recorder.undo_and_redo_all(storage);
        // The first step's state is the fast result, bit for bit, not the CPU's (a layer holds
        // no metadata, so the samples are compared).
        while (document.history_position() > 1) {
            document.undo();
        }
        const Image& kept = *document.layer(document.active_layer()).pixels();
        CHECK(std::equal(kept.samples().begin(), kept.samples().end(), fast.samples().begin(),
                         fast.samples().end(), [](float a, float b) {
                             return std::bit_cast<std::uint32_t>(a) ==
                                    std::bit_cast<std::uint32_t>(b);
                         }));
        // A copy of the document gives the same states.
        Document copy = document;
        copy.redo();
        copy.redo();
        CHECK(same_state(snapshot(copy), recorder.state(3)));
        copy.undo();
        copy.undo();
        copy.undo();
        CHECK(same_state(snapshot(copy), recorder.state(0)));
    }
}

TEST_CASE("steps that cannot be repeated are written to disk and read back exactly",
          "[document][storage]") {
    constexpr std::size_t width = 19;
    constexpr std::size_t height = 13;
    const OffsetProcess offset;
    const HistoryStorage storage(
        settings(0, starbench::test::fresh_directory("storage-not-repeatable")));
    Document document(varied_image(width, height, 3, 15), storage);
    Recorder recorder(document);
    recorder.apply(offset, offset.with_offset(0.25));
    starbench::ImageMetadata metadata = document.metadata();
    metadata.keywords.push_back({"FILTER", std::string("Ha"), "changed by the test"});
    document.set_metadata(metadata);
    recorder.recorded();
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 16), "Top", 1);
    recorder.recorded();
    document.set_layer_mask(top, weight_image(width, height, 17));
    recorder.recorded();
    document.set_layer_mask(top, weight_image(width, height, 18));
    recorder.recorded();
    document.set_selection(weight_image(width, height, 19));
    // Choosing the target belongs to the state of the last step.
    document.set_active_layer(top, false);
    recorder.recorded();
    recorder.apply(offset, offset.with_offset(-0.5));
    document.rename_layer(top, "Renamed");
    recorder.recorded();
    storage.wait_until_idle();

    // The states that hold an image that the current state does not hold are on disk: the
    // original bottom layer (state 0), the original top layer (states 3 to 6) and the first mask
    // (state 4).
    const std::vector<StateLocation> expected{
        StateLocation::disk, StateLocation::memory, StateLocation::memory,
        StateLocation::disk, StateLocation::disk,   StateLocation::disk,
        StateLocation::disk, StateLocation::memory, StateLocation::memory};
    REQUIRE(document.history_position() + 1 == expected.size());
    for (std::size_t position = 0; position < expected.size(); ++position) {
        CAPTURE(position);
        CHECK(document.state_info(position).location == expected[position]);
    }
    const std::size_t pixels = bytes_of(width, height, 3);
    const std::size_t mask = bytes_of(width, height, 1);
    CHECK(document.state_info(4).disk_bytes == pixels + mask);
    CHECK(document.history_disk() == 2 * pixels + mask);
    CHECK(storage.usage().disk == document.history_disk());
    CHECK(document.history_memory() == 0);
    CHECK(storage.usage().memory == 0);
    CHECK(image_files(storage).size() == 3);
    CHECK_THROWS_MATCHES(document.state_info(document.history().size() + 1), DocumentError,
                         MessageMatches(ContainsSubstring("has no state")));

    recorder.undo_and_redo_all(storage);
}

TEST_CASE("the files of states go when no state refers to them any more", "[document][storage]") {
    const auto parent = starbench::test::fresh_directory("storage-files");
    const std::size_t bytes = bytes_of(17, 11, 3);
    const OffsetProcess offset;
    std::optional<HistoryStorage> storage(HistoryStorage(settings(0, parent)));
    std::filesystem::path process_directory;
    {
        std::optional<Document> document(Document(varied_image(17, 11, 3, 21), *storage));
        for (int i = 1; i <= 4; ++i) {
            document->apply(offset, offset.with_offset(0.1 * i));
        }
        storage->wait_until_idle();
        process_directory = storage->usage().process_directory;
        REQUIRE_FALSE(process_directory.empty());
        CHECK(process_directory.parent_path() == parent);
        CHECK(process_directory.filename().string().starts_with("starbench-history-"));
        // The states before the four steps.
        CHECK(image_files(*storage).size() == 4);
        CHECK(storage->usage().disk == 4 * bytes);
        const auto files_before = image_files(*storage);

        // Undone states are written too; the states read back keep their files.
        document->undo();
        document->undo();
        storage->wait_until_idle();
        CHECK(image_files(*storage).size() == 5);

        // A new step drops the two undone states and their files.
        document->apply(offset, offset.with_offset(0.75));
        storage->wait_until_idle();
        CHECK(image_files(*storage) ==
              std::vector<std::filesystem::path>(files_before.begin(), files_before.end() - 1));
        CHECK(storage->usage().disk == 3 * bytes);
        CHECK(document->history_disk() == 3 * bytes);

        // A copy keeps the files of its states after the original is gone.
        std::optional<Document> copy(*document);
        document.reset();
        storage->wait_until_idle();
        CHECK(image_files(*storage).size() == 3);
        copy->undo();
        copy->undo();
        storage->wait_until_idle();
        CHECK(image_files(*storage).size() == 4);
        copy.reset();
        storage->wait_until_idle();
        CHECK(image_files(*storage).empty());
        CHECK(storage->usage().disk == 0);
        CHECK(storage->usage().memory == 0);
    }
    CHECK(std::filesystem::is_directory(process_directory));
    // The directory of the process and its lock file go with the storage.
    storage.reset();
    CHECK(starbench::test::directory_entries(parent).empty());
}

TEST_CASE("directories left by runs that ended without cleaning up are removed, those of running "
          "programs are not",
          "[document][storage]") {
    using starbench::test::directory_entries;
    using starbench::test::write_file;
    const auto parent = starbench::test::fresh_directory("storage-leftovers");
    // A run that crashed: its lock file is not locked any more.
    std::filesystem::create_directory(parent / "starbench-history-1-dead");
    write_file(parent / "starbench-history-1-dead" / "1.raw", "one");
    write_file(parent / "starbench-history-1-dead" / "22.raw", "two");
    write_file(parent / "starbench-history-1-dead.lock", "");
    // A run that ended after removing its lock file but before its directory.
    std::filesystem::create_directory(parent / "starbench-history-2-dead");
    write_file(parent / "starbench-history-2-dead" / "3.raw", "three");
    // A directory of a crashed run that also holds a file the history never writes.
    std::filesystem::create_directory(parent / "starbench-history-3-dead");
    write_file(parent / "starbench-history-3-dead" / "4.raw", "four");
    write_file(parent / "starbench-history-3-dead" / "notes.txt", "notes");
    write_file(parent / "starbench-history-3-dead.lock", "");
    // Other files and directories.
    std::filesystem::create_directory(parent / "other");
    write_file(parent / "other" / "5.raw", "five");
    write_file(parent / "starbench-notes.txt", "notes");
    // A folder that only begins as the program's do: someone else's.
    std::filesystem::create_directory(parent / "starbench-history-backup");
    write_file(parent / "starbench-history-backup" / "6.raw", "six");
    write_file(parent / "starbench-history-backup.lock", "");
    // A program that runs.
    std::optional<starbench::detail::ProcessDirectory> running(std::in_place, parent);
    const std::filesystem::path running_file = running->file(7);
#ifndef _WIN32
    using std::filesystem::perms;
    const auto permissions = std::filesystem::status(running_file.parent_path()).permissions();
    CHECK((permissions & (perms::group_all | perms::others_all)) == perms::none);
#endif
    starbench::detail::write_samples(running_file, varied_image(3, 2, 1));

    {
        const HistoryStorage storage(settings(0, parent));
        storage.wait_until_idle();
        CHECK_FALSE(std::filesystem::exists(parent / "starbench-history-1-dead"));
        CHECK_FALSE(std::filesystem::exists(parent / "starbench-history-1-dead.lock"));
        CHECK_FALSE(std::filesystem::exists(parent / "starbench-history-2-dead"));
        CHECK(directory_entries(parent / "starbench-history-3-dead") ==
              std::vector<std::string>{"notes.txt"});
        CHECK_FALSE(std::filesystem::exists(parent / "starbench-history-3-dead.lock"));
        CHECK(directory_entries(parent / "other") == std::vector<std::string>{"5.raw"});
        CHECK(std::filesystem::exists(parent / "starbench-notes.txt"));
        CHECK(directory_entries(parent / "starbench-history-backup") ==
              std::vector<std::string>{"6.raw"});
        CHECK(std::filesystem::exists(parent / "starbench-history-backup.lock"));
        CHECK(std::filesystem::exists(running_file));
        CHECK(std::filesystem::exists(running->path().string() + ".lock"));
    }
    // The program that ran ends.
    running.reset();
    CHECK(directory_entries(parent) ==
          std::vector<std::string>{"other", "starbench-history-3-dead", "starbench-history-backup",
                                   "starbench-history-backup.lock", "starbench-notes.txt"});
}

TEST_CASE("a history directory that cannot be used is reported once, and the history works on "
          "without it",
          "[document][storage]") {
    const auto parent = starbench::test::fresh_directory("storage-unusable");
    starbench::test::write_file(parent / "file", "not a directory");
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(13, 9, 1);
    // Room for one image that only the history holds.
    HistoryStorage storage(settings(bytes, parent / "file" / "history"));
    Document document(varied_image(13, 9, 1, 23), storage);
    Recorder recorder(document);
    recorder.apply(offset, offset.with_offset(0.25));
    recorder.apply(offset, offset.with_offset(0.5));
    storage.wait_until_idle();
    std::vector<HistoryEvent> events = storage.take_events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].kind == HistoryEvent::Kind::disk_unusable);
    CHECK_THAT(events[0].message, ContainsSubstring("cannot be created") &&
                                      ContainsSubstring("dropped instead of being written"));
    CHECK_FALSE(storage.usage().disk_usable);
    // As without a directory: the newest state that fits stays, the oldest is dropped.
    CHECK(document.state_info(0).location == StateLocation::unavailable);
    CHECK(document.state_info(1).location == StateLocation::memory);
    CHECK(same_state(snapshot(document), recorder.state(2)));
    recorder.apply(offset, offset.with_offset(0.75));
    storage.wait_until_idle();
    CHECK(storage.take_events().empty());

    // New settings let the storage try again.
    HistorySettings usable = storage.settings();
    usable.directory = parent / "history";
    usable.memory_budget = 0;
    storage.set_settings(usable);
    recorder.apply(offset, offset.with_offset(1.0));
    storage.wait_until_idle();
    events = storage.take_events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].kind == HistoryEvent::Kind::disk_in_use);
    // With the system's separators (on Windows, '\' also in the part given with '/').
    CHECK_THAT(events[0].message,
               ContainsSubstring((parent / "history").make_preferred().string()));
    CHECK(storage.usage().disk_usable);
    CHECK(document.state_info(3).location == StateLocation::disk);
    document.undo();
    CHECK(same_state(snapshot(document), recorder.state(3)));
    document.redo();
    CHECK(same_state(snapshot(document), recorder.state(4)));
    // A new state that was never written. (The state after step 4 may have been written while it
    // was undone, depending on when the storage's thread ran.)
    recorder.apply(offset, offset.with_offset(1.125));
    storage.wait_until_idle();

    // Writing fails when the directory of the process is gone.
    std::filesystem::remove_all(storage.usage().process_directory);
    recorder.apply(offset, offset.with_offset(1.25));
    storage.wait_until_idle();
    events = storage.take_events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].kind == HistoryEvent::Kind::disk_unusable);
    CHECK_THAT(events[0].message, ContainsSubstring("cannot write"));
    CHECK_FALSE(storage.usage().disk_usable);
    // The current state is intact, and steps go on.
    CHECK(same_state(snapshot(document), recorder.state(6)));
    CHECK(document.state_info(5).location == StateLocation::unavailable);
    recorder.apply(offset, offset.with_offset(1.5));
    storage.wait_until_idle();
    CHECK(storage.take_events().empty());
    CHECK(same_state(snapshot(document), recorder.state(7)));
}

TEST_CASE("a file that cannot be read back makes undo fail and leaves the document as it was",
          "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(13, 9, 3);
    struct Damage {
        const char* name;
        const char* message;
    };
    for (const Damage damage :
         {Damage{"removed", "cannot be found"}, Damage{"shorter", "instead of"},
          Damage{"longer", "instead of"}, Damage{"changed", "samples differ from those written"}}) {
        CAPTURE(damage.name);
        const HistoryStorage storage(settings(
            0, starbench::test::fresh_directory(std::string("storage-read-") + damage.name)));
        Document document(varied_image(13, 9, 3, 25), storage);
        Recorder recorder(document);
        recorder.apply(offset, offset.with_offset(0.25));
        recorder.apply(offset, offset.with_offset(0.5));
        storage.wait_until_idle();
        const auto files = image_files(storage);
        REQUIRE(files.size() == 2);
        // The file of the state before the last step.
        const std::filesystem::path& file = files.back();
        const std::string name = damage.name;
        if (name == "removed") {
            std::filesystem::remove(file);
        } else if (name == "shorter") {
            std::filesystem::resize_file(file, bytes - 4);
        } else if (name == "longer") {
            std::filesystem::resize_file(file, bytes + 4);
        } else {
            std::fstream stream(file, std::ios::in | std::ios::out | std::ios::binary);
            stream.seekg(40);
            const auto byte = static_cast<unsigned char>(stream.get());
            stream.seekp(40);
            stream.put(static_cast<char>(~byte));
        }
        CHECK(document.state_info(1).location == StateLocation::disk);
        CHECK(document.can_undo());
        CHECK_THROWS_MATCHES(document.undo(), DocumentError,
                             MessageMatches(ContainsSubstring("cannot be read back") &&
                                            ContainsSubstring(damage.message)));
        CHECK(document.history_position() == 2);
        CHECK(same_state(snapshot(document), recorder.state(2)));
        CHECK_FALSE(document.can_undo());
        CHECK(document.state_info(1).location == StateLocation::unavailable);
        CHECK_THROWS_MATCHES(document.undo(), DocumentError,
                             MessageMatches(ContainsSubstring("cannot be undone any more")));
        // The file is of no use and goes.
        storage.wait_until_idle();
        CHECK(image_files(storage).size() == 1);
        CHECK(storage.usage().disk == bytes);
        // Steps go on.
        recorder.apply(offset, offset.with_offset(0.75));
        document.undo();
        CHECK(same_state(snapshot(document), recorder.state(2)));
    }
}

TEST_CASE("an image whose file cannot be read back is recomputed if it can be",
          "[document][storage]") {
    // With a limit of 0, every image is written to disk.
    const HistoryStorage storage(
        settings(0, starbench::test::fresh_directory("storage-read-recompute"), 0.0));
    Document document(dark_image(13, 9, 3, 27), storage);
    Recorder recorder(document);
    recorder.apply(process("midtone_stretch"), stretch(0.3));
    recorder.apply(process("midtone_stretch"), stretch(0.7));
    storage.wait_until_idle();
    const auto files = image_files(storage);
    REQUIRE(files.size() == 2);
    CHECK(document.state_info(1).location == StateLocation::disk);
    std::filesystem::remove(files.back());
    document.undo();
    CHECK(same_state(snapshot(document), recorder.state(1)));
    document.undo();
    CHECK(same_state(snapshot(document), recorder.state(0)));
    storage.wait_until_idle();
    recorder.undo_and_redo_all(storage);
}

TEST_CASE("a recomputed image that differs from the one it replaces is never shown",
          "[document][storage]") {
    const HistoryStorage storage(settings(0, starbench::test::fresh_directory("storage-mismatch")));
    Document document(dark_image(13, 9, 3, 29), storage);
    Recorder recorder(document);
    recorder.apply(process("midtone_stretch"), stretch(0.3));
    recorder.apply(process("midtone_stretch"), stretch(0.7));
    storage.wait_until_idle();
    CHECK(document.state_info(1).location == StateLocation::recomputed);
    CHECK(starbench::detail::HistoryTestAccess::corrupt_recomputed_hashes(storage) == 1);
    CHECK_THROWS_MATCHES(document.undo(), DocumentError,
                         MessageMatches(ContainsSubstring("gave other samples")));
    CHECK(document.history_position() == 2);
    CHECK(same_state(snapshot(document), recorder.state(2)));
    CHECK_FALSE(document.can_undo());
    CHECK(document.state_info(1).location == StateLocation::unavailable);
}

TEST_CASE("undo that recomputes reports progress and can be cancelled", "[document][storage]") {
    const HistoryStorage storage(settings(0, starbench::test::fresh_directory("storage-cancel")));
    Document document(dark_image(31, 23, 3, 31), storage);
    Recorder recorder(document);
    for (int i = 0; i < 4; ++i) {
        recorder.apply(process("midtone_stretch"), stretch(0.3 + 0.1 * i));
    }
    storage.wait_until_idle();
    document.undo();
    storage.wait_until_idle();
    REQUIRE(document.state_info(2).location == StateLocation::recomputed);

    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(document.undo(cancelled), ProcessCancelled);
    CHECK(document.history_position() == 3);
    CHECK(same_state(snapshot(document), recorder.state(3)));
    CHECK(document.can_undo());

    std::vector<double> fractions;
    ExecutionContext watched;
    watched.progress = [&](double fraction) { fractions.push_back(fraction); };
    document.undo(watched);
    CHECK(same_state(snapshot(document), recorder.state(2)));
    REQUIRE_FALSE(fractions.empty());
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    CHECK(fractions.back() == 1.0);
}

TEST_CASE("undo and redo of states held in memory can be cancelled", "[document][storage]") {
    // A budget that keeps every image in memory: nothing is recomputed or read back.
    const HistoryStorage storage(
        settings(std::size_t{1} << 30U, starbench::test::fresh_directory("storage-resident")));
    Document document(dark_image(31, 23, 3, 33), storage);
    Recorder recorder(document);
    for (int i = 0; i < 2; ++i) {
        recorder.apply(process("midtone_stretch"), stretch(0.3 + 0.1 * i));
    }
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(document.undo(cancelled), ProcessCancelled);
    CHECK(document.history_position() == 2);
    CHECK(same_state(snapshot(document), recorder.state(2)));
    document.undo();
    CHECK_THROWS_AS(document.redo(cancelled), ProcessCancelled);
    CHECK(document.history_position() == 1);
    CHECK(same_state(snapshot(document), recorder.state(1)));
}

TEST_CASE("an undo keeps what it needs while the storage drops images for good meanwhile",
          "[document][storage]") {
    // Without a directory, an image that no recipe makes again is dropped for good when no other
    // image can leave memory. Here the budget falls to nothing while the undo recomputes the
    // bottom layer and before it restores the top one, which only the history holds.
    const std::size_t bytes = bytes_of(31, 17, 3);
    HistoryStorage storage(settings(100 * bytes));
    Document document(varied_image(31, 17, 3, 1), storage);
    const LayerId bottom = document.layer_at(0).id();
    (void)document.add_pixel_layer(varied_image(31, 17, 3, 2), "Top", 1);
    document.set_active_layer(bottom);
    document.apply(process("midtone_stretch"), stretch(0.3));
    document.apply(process("midtone_stretch"), stretch(0.4));
    const DocumentSnapshot before_crop = snapshot(document);
    // Every image is replaced; the history alone holds the two stretched ones, the original
    // and the top layer.
    ParameterSet crop = process("crop").default_parameters();
    crop.set("left", std::int64_t{2});
    crop.set("top", std::int64_t{1});
    crop.set("width", std::int64_t{25});
    crop.set("height", std::int64_t{14});
    document.apply(process("crop"), crop);

    // The stretched images are dropped to be recomputed; the original and the top layer stay.
    storage.set_settings(settings(2 * bytes));
    storage.wait_until_idle();
    REQUIRE(document.state_info(3).location == StateLocation::recomputed);
    REQUIRE(storage.usage().memory == 2 * bytes);

    bool squeezed = false;
    ExecutionContext squeezing;
    squeezing.progress = [&](double) {
        if (!squeezed) {
            squeezed = true;
            storage.set_settings(settings(0));
            storage.wait_until_idle();
        }
    };
    REQUIRE(document.can_undo());
    document.undo(squeezing);
    CHECK(squeezed);
    CHECK(document.history_position() == 3);
    CHECK(same_state(snapshot(document), before_crop));
    storage.wait_until_idle();
    CHECK(document.can_redo());
}

TEST_CASE("documents share the memory budget of their storage", "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(15, 10, 3);
    HistoryStorage storage(settings(3 * bytes));
    Document first(varied_image(15, 10, 3, 33), storage);
    Document second(varied_image(15, 10, 3, 34), storage);
    // A document with a storage of its own keeps everything.
    const HistoryStorage own(settings(100 * bytes));
    Document third(varied_image(15, 10, 3, 35), own);
    for (int i = 1; i <= 4; ++i) {
        first.apply(offset, offset.with_offset(0.1 * i));
        third.apply(offset, offset.with_offset(0.1 * i));
    }
    storage.wait_until_idle();
    CHECK(first.history_memory() == 3 * bytes);
    for (int i = 1; i <= 4; ++i) {
        second.apply(offset, offset.with_offset(0.1 * i));
    }
    storage.wait_until_idle();
    own.wait_until_idle();
    // The images used least recently went, whichever document they belong to.
    CHECK(storage.usage().memory <= 3 * bytes);
    CHECK(first.history_memory() + second.history_memory() == storage.usage().memory);
    CHECK(second.history_memory() == 3 * bytes);
    CHECK(first.history_memory() == 0);
    CHECK_FALSE(first.can_undo());
    CHECK(third.history_memory() == 4 * bytes);
    CHECK(own.usage().memory == 4 * bytes);
    for (int i = 0; i < 3; ++i) {
        CHECK(second.can_undo());
        second.undo();
    }
    CHECK_FALSE(second.can_undo());
    for (int i = 0; i < 4; ++i) {
        CHECK(third.can_undo());
        third.undo();
    }

    // A smaller budget for all documents of the storage.
    HistorySettings smaller = storage.settings();
    smaller.memory_budget = bytes;
    storage.set_settings(smaller);
    storage.wait_until_idle();
    CHECK(storage.usage().memory <= bytes);
}

TEST_CASE("the disk budget keeps the files of the images used most recently",
          "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(13, 9, 3);
    HistorySettings limited = settings(0, starbench::test::fresh_directory("storage-disk-budget"));
    limited.disk_budget = 2 * bytes + bytes / 2;
    HistoryStorage storage(limited);
    Document document(varied_image(13, 9, 3, 37), storage);
    Recorder recorder(document);
    for (int i = 1; i <= 6; ++i) {
        recorder.apply(offset, offset.with_offset(0.1 * i));
        storage.wait_until_idle();
        CHECK(storage.usage().disk <= limited.disk_budget);
    }
    CHECK(image_files(storage).size() == 2);
    CHECK(document.history_disk() == 2 * bytes);
    CHECK(document.state_info(5).location == StateLocation::disk);
    CHECK(document.state_info(4).location == StateLocation::disk);
    CHECK(document.state_info(3).location == StateLocation::unavailable);
    document.undo();
    CHECK(same_state(snapshot(document), recorder.state(5)));
    document.undo();
    CHECK(same_state(snapshot(document), recorder.state(4)));
    CHECK_FALSE(document.can_undo());
    storage.wait_until_idle();

    // Making room for the states after the current one deleted the files of the states that
    // were in memory meanwhile.
    CHECK(image_files(storage).size() == 2);
    CHECK(document.state_info(5).location == StateLocation::disk);
    CHECK(document.state_info(6).location == StateLocation::disk);

    // A smaller budget deletes the file used least recently.
    limited.disk_budget = bytes;
    storage.set_settings(limited);
    storage.wait_until_idle();
    CHECK(storage.usage().disk <= bytes);
    CHECK(image_files(storage).size() == 1);
    CHECK(document.state_info(5).location == StateLocation::disk);
    CHECK(document.state_info(6).location == StateLocation::unavailable);
    REQUIRE(document.can_redo());
    document.redo();
    CHECK(same_state(snapshot(document), recorder.state(5)));
    CHECK_FALSE(document.can_redo());
}

TEST_CASE("the room for files is the disk budget, less what would leave too little free space",
          "[document][storage]") {
    using starbench::detail::HistoryTestAccess;
    constexpr std::size_t gib = std::size_t{1} << 30U;
    constexpr std::uint64_t unlimited = std::numeric_limits<std::uint64_t>::max();
    HistorySettings limited = settings(0);
    limited.disk_budget = 10 * gib;
    const HistoryStorage storage(limited);
    // Free space that is not known does not limit the files, also with more than the reserve in
    // files already.
    CHECK(HistoryTestAccess::room_for(storage, 3 * gib, 0, unlimited));
    CHECK(HistoryTestAccess::room_for(storage, 3 * gib, gib, unlimited));
    CHECK(HistoryTestAccess::room_for(storage, 3 * gib, 7 * gib, unlimited));
    // Beyond the budget.
    CHECK_FALSE(HistoryTestAccess::room_for(storage, 3 * gib, 8 * gib, unlimited));
    CHECK_FALSE(HistoryTestAccess::room_for(storage, 0, 11 * gib, unlimited));
    // The reserve stays free.
    CHECK(HistoryTestAccess::room_for(storage, 3 * gib, gib, 2 * gib));
    CHECK_FALSE(HistoryTestAccess::room_for(storage, 3 * gib, gib, 3 * gib / 2));
    CHECK_FALSE(HistoryTestAccess::room_for(storage, 0, 1, starbench::disk_reserve));
    // Less than the reserve free: the files give back what is missing, also before a file that
    // only replaces one of theirs.
    CHECK(HistoryTestAccess::room_for(storage, 3 * gib, 0, starbench::disk_reserve));
    CHECK_FALSE(HistoryTestAccess::room_for(storage, 3 * gib, 0, gib / 2));
}

namespace {

/// Bytes of the files in a directory.
std::size_t bytes_in(const std::filesystem::path& directory) {
    std::size_t bytes = 0;
    std::error_code error;
    for (auto entry = std::filesystem::directory_iterator(directory, error);
         !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        std::error_code size_error;
        const std::uintmax_t size = std::filesystem::file_size(entry->path(), size_error);
        bytes += size_error ? 0U : static_cast<std::size_t>(size);
    }
    return bytes;
}

/// A disk on which the files of a storage have room bytes beyond the reserve: it reports as free
/// the reserve and what the files leave of their room, and a write that would take more than the
/// room fails as on a full disk, after writing what fits. Records the most the files took.
struct FullDisk {
    std::size_t room = 0;
    std::mutex mutex;
    std::size_t most = 0;

    starbench::detail::HistoryFileOperations operations() {
        starbench::detail::HistoryFileOperations result =
            *starbench::detail::HistoryFileOperations::system();
        result.available =
            [this](const std::filesystem::path& directory) -> std::optional<std::uint64_t> {
            const std::size_t taken = bytes_in(directory);
            return starbench::disk_reserve + room - std::min(taken, starbench::disk_reserve + room);
        };
        result.write = [this](const std::filesystem::path& file, const Image& image) {
            const std::size_t taken = bytes_in(file.parent_path());
            const std::size_t bytes = image.samples().size_bytes();
            {
                const std::lock_guard lock(mutex);
                most = std::max(most, taken + bytes);
            }
            if (taken + bytes > room) {
                std::ofstream part(file, std::ios::binary);
                part << std::string(room > taken ? room - taken : 0U, '\0');
                throw std::runtime_error("the file cannot be written: No space left on device");
            }
            starbench::detail::write_samples(file, image);
        };
        return result;
    }
};

std::vector<HistoryEvent> events_of(std::vector<HistoryEvent> events, HistoryEvent::Kind kind) {
    std::erase_if(events, [&](const HistoryEvent& event) { return event.kind != kind; });
    return events;
}

} // namespace

TEST_CASE("the files deleted to make room are gone before the file that takes the room is written",
          "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(13, 9, 3);
    // The disk outlives the storage, which uses it until it ends.
    FullDisk disk;
    disk.room = 2 * bytes + bytes / 2;
    HistoryStorage storage(settings(0, starbench::test::fresh_directory("storage-full")));
    starbench::detail::HistoryTestAccess::replace_files(storage, disk.operations());
    Document document(varied_image(13, 9, 3, 41), storage);
    Recorder recorder(document);
    for (int i = 1; i <= 5; ++i) {
        recorder.apply(offset, offset.with_offset(0.1 * i));
        storage.wait_until_idle();
        CHECK(storage.usage().disk <= disk.room);
    }
    // Two files fit; each write after the second deleted the oldest file first.
    CHECK(disk.most <= disk.room);
    CHECK(events_of(storage.take_events(), HistoryEvent::Kind::disk_unusable).empty());
    CHECK(storage.usage().disk_usable);
    CHECK(image_files(storage).size() == 2);
    CHECK(storage.usage().disk == 2 * bytes);
    CHECK(document.state_info(4).location == StateLocation::disk);
    CHECK(document.state_info(3).location == StateLocation::disk);
    document.undo();
    CHECK(same_state(snapshot(document), recorder.state(4)));
    document.undo();
    CHECK(same_state(snapshot(document), recorder.state(3)));
}

TEST_CASE("a write that fails leaves no part of its file, and its bytes count until it is gone",
          "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(13, 9, 3);
    // Room for half an image: the first write fails after writing that half.
    FullDisk disk;
    disk.room = bytes / 2;
    std::atomic<bool> fail_deletions{true};
    HistoryStorage storage(settings(0, starbench::test::fresh_directory("storage-part")));
    starbench::detail::HistoryFileOperations operations = disk.operations();
    // The budget is not what refuses the image here: the free space looks larger than it is.
    operations.available = [](const std::filesystem::path&) -> std::optional<std::uint64_t> {
        return std::nullopt;
    };
    operations.remove = [&](const std::filesystem::path& file) {
        return fail_deletions ? std::make_error_code(std::errc::permission_denied)
                              : starbench::detail::remove_file(file);
    };
    starbench::detail::HistoryTestAccess::replace_files(storage, operations);
    Document document(varied_image(13, 9, 3, 43), storage);
    Recorder recorder(document);
    recorder.apply(offset, offset.with_offset(0.25));
    storage.wait_until_idle();
    std::vector<HistoryEvent> events = storage.take_events();
    CHECK(events_of(events, HistoryEvent::Kind::disk_unusable).size() == 1);
    // The part of the file stays while it cannot be deleted, counted as a whole file.
    CHECK(bytes_in(storage.usage().process_directory) == bytes / 2);
    CHECK(storage.usage().disk == bytes);
    CHECK(events_of(events, HistoryEvent::Kind::disk_problem).size() == 1);
    // Deleted once it can be, when the storage needs room again.
    fail_deletions = false;
    disk.room = 4 * bytes;
    // New settings let the storage use the folder again.
    storage.set_settings(storage.settings());
    recorder.apply(offset, offset.with_offset(0.5));
    storage.wait_until_idle();
    CHECK(storage.usage().disk == document.history_disk());
    CHECK(bytes_in(storage.usage().process_directory) == document.history_disk());
    for (const auto& file : image_files(storage)) {
        CHECK(std::filesystem::file_size(file) == bytes);
    }
    CHECK(same_state(snapshot(document), recorder.state(2)));
}

TEST_CASE(
    "a file that cannot be deleted stays counted, is reported once and is deleted once it can be",
    "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(13, 9, 3);
    std::atomic<bool> fail_deletions{false};
    HistoryStorage storage(settings(0, starbench::test::fresh_directory("storage-stuck")));
    starbench::detail::HistoryFileOperations operations =
        *starbench::detail::HistoryFileOperations::system();
    operations.remove = [&](const std::filesystem::path& file) {
        return fail_deletions ? std::make_error_code(std::errc::permission_denied)
                              : starbench::detail::remove_file(file);
    };
    starbench::detail::HistoryTestAccess::replace_files(storage, operations);
    std::optional<Document> document(Document(varied_image(13, 9, 3, 45), storage));
    document->apply(offset, offset.with_offset(0.25));
    document->apply(offset, offset.with_offset(0.5));
    storage.wait_until_idle();
    REQUIRE(image_files(storage).size() == 2);
    static_cast<void>(storage.take_events());

    // The files of a closed document cannot be deleted: their bytes stay counted.
    fail_deletions = true;
    document.reset();
    storage.wait_until_idle();
    CHECK(image_files(storage).size() == 2);
    CHECK(storage.usage().disk == 2 * bytes);
    std::vector<HistoryEvent> events = storage.take_events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].kind == HistoryEvent::Kind::disk_problem);
    CHECK_THAT(events[0].message, ContainsSubstring("cannot delete"));

    // They are tried again when the storage needs room, and said no more.
    Document second(varied_image(13, 9, 3, 46), storage);
    second.apply(offset, offset.with_offset(0.75));
    storage.wait_until_idle();
    CHECK(storage.take_events().empty());
    CHECK(storage.usage().disk == 3 * bytes);
    fail_deletions = false;
    second.apply(offset, offset.with_offset(1.0));
    storage.wait_until_idle();
    CHECK(storage.usage().disk == second.history_disk());
    CHECK(image_files(storage).size() == 2);
    CHECK(storage.take_events().empty());
}

TEST_CASE("an image for which the disk has no room is reported once", "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(13, 9, 3);
    HistorySettings small = settings(0, starbench::test::fresh_directory("storage-no-room"));
    small.disk_budget = bytes / 2;
    HistoryStorage storage(small);
    Document document(varied_image(13, 9, 3, 47), storage);
    document.apply(offset, offset.with_offset(0.25));
    document.apply(offset, offset.with_offset(0.5));
    storage.wait_until_idle();
    std::vector<HistoryEvent> events =
        events_of(storage.take_events(), HistoryEvent::Kind::disk_problem);
    REQUIRE(events.size() == 1);
    CHECK_THAT(events[0].message, ContainsSubstring("no room"));
    CHECK(storage.usage().disk == 0);
    CHECK(storage.usage().disk_usable);
    CHECK(document.state_info(0).location == StateLocation::unavailable);
    document.apply(offset, offset.with_offset(0.75));
    storage.wait_until_idle();
    CHECK(storage.take_events().empty());

    // Room again: the image is written, and the next time there is none it is said again.
    small.disk_budget = 4 * bytes;
    storage.set_settings(small);
    document.apply(offset, offset.with_offset(1.0));
    storage.wait_until_idle();
    CHECK(storage.usage().disk == bytes);
    CHECK(storage.take_events().empty());
    small.disk_budget = bytes / 2;
    storage.set_settings(small);
    document.apply(offset, offset.with_offset(1.25));
    storage.wait_until_idle();
    CHECK(events_of(storage.take_events(), HistoryEvent::Kind::disk_problem).size() == 1);
}

TEST_CASE("a file written lets the next image without room be reported again",
          "[document][storage]") {
    // The settings stay: a small image fits the budget of the files, a large one does not.
    const OffsetProcess offset;
    const std::size_t small_bytes = bytes_of(13, 9, 3);
    HistorySettings fixed = settings(0, starbench::test::fresh_directory("storage-no-room-again"));
    fixed.disk_budget = 2 * small_bytes;
    HistoryStorage storage(fixed);
    const auto refused = [&] {
        Document large(varied_image(40, 30, 3, 51), storage);
        large.apply(offset, offset.with_offset(0.25));
        storage.wait_until_idle();
        return events_of(storage.take_events(), HistoryEvent::Kind::disk_problem).size();
    };
    CHECK(refused() == 1);
    CHECK(refused() == 0);
    {
        Document small(varied_image(13, 9, 3, 52), storage);
        small.apply(offset, offset.with_offset(0.25));
        storage.wait_until_idle();
        CHECK(storage.usage().disk == small_bytes);
    }
    storage.wait_until_idle();
    CHECK(refused() == 1);
}

TEST_CASE("the history goes back within its memory budget when an image held from outside is "
          "released",
          "[document][storage]") {
    const OffsetProcess offset;
    const std::size_t bytes = bytes_of(15, 10, 3);
    // Room for one image that only the history holds.
    const HistoryStorage storage(settings(bytes));
    Document document(varied_image(15, 10, 3, 49), storage);
    // A viewer holds the original image.
    std::shared_ptr<const Image> outside = document.layer_at(0).pixels();
    document.apply(offset, offset.with_offset(0.25));
    document.apply(offset, offset.with_offset(0.5));
    storage.wait_until_idle();
    CHECK(storage.usage().memory == bytes);
    CHECK(document.state_info(0).location == StateLocation::memory);
    outside.reset();
    storage.wait_until_idle();
    CHECK(storage.usage().memory == bytes);
}

TEST_CASE("two hundred cheap steps on a small image are undone and redone within the budget",
          "[document][storage]") {
    constexpr std::size_t width = 64;
    constexpr std::size_t height = 48;
    const std::size_t bytes = bytes_of(width, height, 3);
    const std::size_t budget = 4 * bytes;
    // No directory: everything but the original image is recomputed.
    const HistoryStorage storage(settings(budget, {}, starbench::default_recompute_limit));
    Document document(dark_image(width, height, 3, 39), storage);
    Recorder recorder(document);
    constexpr std::size_t steps = 200;
    for (std::size_t i = 0; i < steps; ++i) {
        recorder.apply(process("midtone_stretch"), stretch(i % 2 == 0 ? 0.45 : 0.55));
        if (i % 20 == 19) {
            storage.wait_until_idle();
            CHECK(storage.usage().memory <= budget);
        }
    }
    storage.wait_until_idle();
    CHECK(storage.usage().memory <= budget);
    CHECK(document.state_info(0).location == StateLocation::memory);
    for (std::size_t position = 1; position < steps; ++position) {
        CHECK(document.state_info(position).location != StateLocation::unavailable);
    }
    while (document.history_position() > 0) {
        REQUIRE(document.can_undo());
        document.undo();
        CHECK(same_state(snapshot(document), recorder.state(document.history_position())));
        if (document.history_position() % 10 == 0) {
            storage.wait_until_idle();
            CHECK(storage.usage().memory <= budget);
        }
    }
    while (document.history_position() < steps) {
        REQUIRE(document.can_redo());
        document.redo();
        CHECK(same_state(snapshot(document), recorder.state(document.history_position())));
        if (document.history_position() % 10 == 0) {
            storage.wait_until_idle();
            CHECK(storage.usage().memory <= budget);
        }
    }
}

TEST_CASE("copies of a document are used on several threads while the storage moves their "
          "images",
          "[document][storage][threads]") {
    constexpr std::size_t width = 32;
    constexpr std::size_t height = 24;
    const std::size_t bytes = bytes_of(width, height, 3);
    HistorySettings tight =
        settings(3 * bytes, starbench::test::fresh_directory("storage-threads"), 1e-4);
    tight.disk_budget = 40 * bytes;
    HistoryStorage storage(tight);
    const OffsetProcess offset;
    // Catch2's assertions are not used on the threads.
    const Process& midtone = process("midtone_stretch");
    std::optional<Document> original(Document(dark_image(width, height, 3, 41), storage));
    for (int i = 0; i < 4; ++i) {
        original->apply(midtone, stretch(0.4 + 0.05 * i));
        original->apply(offset, offset.with_offset(0.01 * i));
    }

    constexpr unsigned thread_count = 4;
    constexpr int operations = 150;
    std::mutex failures_mutex;
    std::vector<std::string> failures;
    const auto fail = [&](std::string text) {
        const std::lock_guard lock(failures_mutex);
        failures.push_back(std::move(text));
    };
    std::atomic<bool> done{false};
    std::vector<std::thread> threads;
    std::vector<Document> copies(thread_count, *original);
    for (unsigned t = 0; t < thread_count; ++t) {
        threads.emplace_back([&, t] {
            Document& document = copies[t];
            std::mt19937 generator(100 + t);
            std::vector<DocumentSnapshot> states(document.history_position() + 1);
            states.back() = snapshot(document);
            std::vector<bool> known(states.size(), false);
            known.back() = true;
            try {
                for (int i = 0; i < operations; ++i) {
                    const auto pick = static_cast<unsigned>(generator() % 10U);
                    const std::size_t position = document.history_position();
                    const auto check = [&](const char* what) {
                        const std::size_t now = document.history_position();
                        if (now < known.size() && known[now] &&
                            !same_state(snapshot(document), states[now])) {
                            fail(std::string(what) + " gave another state on thread " +
                                 std::to_string(t));
                        }
                    };
                    if (pick < 3) {
                        if (pick == 0) {
                            document.apply(offset, offset.with_offset(0.001 * i));
                        } else {
                            ParameterSet parameters = midtone.default_parameters();
                            parameters.set("midtone", 0.3 + 0.002 * i);
                            document.apply(midtone, parameters);
                        }
                        states.resize(position + 2);
                        known.resize(position + 2);
                        states.back() = snapshot(document);
                        known.back() = true;
                    } else if (pick < 6 || pick == 9) {
                        const bool undo = pick < 6;
                        if (undo ? !document.can_undo() : !document.can_redo()) {
                            continue;
                        }
                        const DocumentSnapshot before = snapshot(document);
                        try {
                            if (undo) {
                                document.undo();
                            } else {
                                document.redo();
                            }
                        } catch (const DocumentError&) {
                            // The state became unavailable after the query (its file went for
                            // the disk budget); the document must be unchanged.
                            if (document.history_position() != position ||
                                !same_state(snapshot(document), before)) {
                                fail("a failed undo or redo changed the document");
                            }
                            continue;
                        }
                        check(undo ? "undo" : "redo");
                    } else if (pick == 6) {
                        // A move to any state, also past states that cannot be restored.
                        const std::size_t to = generator() % (document.history().size() + 1);
                        if (!document.can_move_to(to)) {
                            continue;
                        }
                        const DocumentSnapshot before = snapshot(document);
                        try {
                            document.move_to(to);
                        } catch (const DocumentError&) {
                            if (document.history_position() != position ||
                                !same_state(snapshot(document), before)) {
                                fail("a failed move changed the document");
                            }
                            continue;
                        }
                        if (document.history_position() != to) {
                            fail("a move went to another state");
                        }
                        check("a move");
                    } else {
                        const auto rendered = document.render();
                        if (!rendered || rendered->width() != width) {
                            fail("rendering failed");
                        }
                    }
                }
            } catch (const std::exception& error) {
                fail(std::string("thread ") + std::to_string(t) + ": " + error.what());
            }
        });
    }
    // Meanwhile the budget changes and the storage is asked what it holds.
    std::thread changer([&] {
        HistorySettings changing = tight;
        int round = 0;
        while (!done.load()) {
            changing.memory_budget = (round++ % 2 == 0 ? 1 : 5) * bytes;
            storage.set_settings(changing);
            static_cast<void>(storage.usage());
            static_cast<void>(storage.take_events());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });
    for (std::thread& thread : threads) {
        thread.join();
    }
    done = true;
    changer.join();
    for (const std::string& failure : failures) {
        UNSCOPED_INFO(failure);
    }
    CHECK(failures.empty());

    storage.set_settings(tight);
    storage.wait_until_idle();
    CHECK(storage.usage().memory <= tight.memory_budget);
    CHECK(storage.usage().disk <= tight.disk_budget);
    copies.clear();
    original.reset();
    storage.wait_until_idle();
    CHECK(storage.usage().memory == 0);
    CHECK(storage.usage().disk == 0);
    CHECK(image_files(storage).empty());
}

// --- Moves to any state (Document::move_to) -----------------------------------------------------

namespace {

const OffsetProcess& offset_process() {
    // Adjustment layers and recipes refer to their process, which must outlive every document.
    static const OffsetProcess process;
    return process;
}

/// Makes steps of every kind at random and records a snapshot of every state: steps of a process
/// on pixels and on masks (repeatable on the CPU, and not repeatable), crops of the whole image,
/// pixel and adjustment layers added, removed, moved, duplicated, renamed, shown, hidden and
/// faded, masks set and removed, selections set, inverted and cleared, metadata, and changes of
/// the active layer, which are not steps but belong to the state.
void random_steps(Document& document, Recorder& recorder, std::mt19937& random, std::size_t steps) {
    const OffsetProcess& offset = offset_process();
    const Process& midtone = process("midtone_stretch");
    unsigned seed = 1000;
    std::size_t made = 0;
    std::size_t tries = 0;
    while (made < steps && tries++ < 20 * steps) {
        const std::size_t position = document.history_position();
        const std::vector<LayerId> ids = document.layer_ids();
        const LayerId some = ids[random() % ids.size()];
        const std::size_t width = document.width();
        const std::size_t height = document.height();
        const std::size_t count = document.layer_count();
        try {
            switch (random() % 18) {
            case 0:
            case 1:
                document.apply(midtone, stretch(0.3 + 0.02 * static_cast<double>(random() % 10)));
                break;
            case 2:
                document.apply(offset,
                               offset.with_offset(0.01 * static_cast<double>(random() % 9)));
                break;
            case 3:
                if (width > 5 && height > 5) {
                    ParameterSet crop = process("crop").default_parameters();
                    crop.set("left", std::int64_t{1});
                    crop.set("top", static_cast<std::int64_t>(random() % 2));
                    crop.set("width", static_cast<std::int64_t>(width - 2));
                    document.apply(process("crop"), crop);
                }
                break;
            case 4:
                document.add_pixel_layer(dark_image(width, height, 3, seed++), "Layer",
                                         random() % (count + 1));
                break;
            case 5:
                document.add_adjustment_layer(midtone, stretch(0.45), "Adjustment",
                                              random() % (count + 1));
                break;
            case 6:
                document.set_layer_mask(some, weight_image(width, height, seed++));
                break;
            case 7:
                if (document.layer(some).mask()) {
                    // A step on the mask; choosing it belongs to the current state.
                    document.set_active_layer(some, true);
                    recorder.recorded();
                    document.apply(midtone, stretch(0.6));
                }
                break;
            case 8:
                document.set_selection(weight_image(width, height, seed++));
                break;
            case 9:
                document.invert_selection();
                break;
            case 10:
                document.clear_selection();
                break;
            case 11:
                document.rename_layer(some, "Renamed " + std::to_string(seed++));
                break;
            case 12:
                document.set_layer_visible(some, !document.layer(some).visible());
                break;
            case 13:
                document.set_layer_opacity(some, 0.25 * static_cast<double>(random() % 5));
                break;
            case 14:
                document.move_layer(some, random() % count);
                break;
            case 15:
                if (random() % 2 == 0) {
                    document.duplicate_layer(some);
                } else {
                    document.remove_layer(some);
                }
                break;
            case 16: {
                starbench::ImageMetadata metadata = document.metadata();
                metadata.keywords.push_back(
                    {"STEP", static_cast<std::int64_t>(seed++), "set by the test"});
                document.set_metadata(metadata);
                break;
            }
            default:
                if (document.layer(some).mask() && random() % 2 == 0) {
                    document.remove_layer_mask(some);
                } else {
                    document.set_active_layer(some, false);
                }
                break;
            }
        } catch (const DocumentError&) {
            // Refused, such as removing the last pixel layer: nothing changed.
        } catch (const starbench::ProcessError&) {
            // A process refused its target.
        }
        recorder.recorded();
        if (document.history_position() > position) {
            ++made;
        }
    }
}

/// Moves from every state that can be reached to every state, directly and by repeated undo or
/// redo, on copies of the document, and compares the results with the recorded states.
void check_every_move(const Document& document, const Recorder& recorder,
                      const HistoryStorage& storage) {
    const std::size_t states = document.history().size() + 1;
    for (std::size_t from = 0; from < states; ++from) {
        Document start = document;
        if (!start.can_move_to(from)) {
            continue;
        }
        start.move_to(from);
        REQUIRE(same_state(snapshot(start), recorder.state(from)));
        for (std::size_t to = 0; to < states; ++to) {
            CAPTURE(from, to);
            storage.wait_until_idle();
            Document direct = start;
            const bool reachable = direct.can_move_to(to);
            CHECK(reachable ==
                  (to == from || direct.state_info(to).location != StateLocation::unavailable));
            // Undo or redo, one step after the other, as far as they go towards the state.
            Document stepwise = start;
            while (stepwise.history_position() != to) {
                const bool back = to < stepwise.history_position();
                if (back ? !stepwise.can_undo() : !stepwise.can_redo()) {
                    break;
                }
                if (back) {
                    stepwise.undo();
                } else {
                    stepwise.redo();
                }
            }
            const bool stepwise_reached = stepwise.history_position() == to;
            // A direct move reaches every state that undo and redo reach.
            CHECK((!stepwise_reached || reachable));
            if (!reachable) {
                CHECK_THROWS_AS(direct.move_to(to), DocumentError);
                CHECK(direct.history_position() == from);
                CHECK(same_state(snapshot(direct), recorder.state(from)));
                continue;
            }
            direct.move_to(to);
            CHECK(direct.history_position() == to);
            CHECK(direct.history().size() == document.history().size());
            CHECK(same_state(snapshot(direct), recorder.state(to)));
            if (stepwise_reached) {
                CHECK(same_state(snapshot(direct), snapshot(stepwise)));
            }
            CHECK(starbench::test::identical(*direct.render(),
                                             starbench::test::reference_composite(direct)));
        }
    }
}

} // namespace

TEST_CASE("a move to any state gives exactly what repeated undo and redo give",
          "[document][storage][move]") {
    constexpr std::size_t width = 11;
    constexpr std::size_t height = 9;
    const std::size_t bytes = bytes_of(width, height, 3);
    struct Storage {
        const char* name;
        HistorySettings settings;
    };
    const auto folder = [](const char* name) {
        return starbench::test::fresh_directory(std::string("storage-move-") + name);
    };
    HistorySettings mixed = settings(2 * bytes, folder("mixed"));
    mixed.disk_budget = 6 * bytes;
    const std::vector<Storage> storages{
        // Everything stays in memory.
        {"memory", settings(1000 * bytes)},
        // Nothing stays in memory: steps on the CPU are recomputed, the rest is on disk.
        {"recomputed", settings(0, folder("recomputed"))},
        // Every image that leaves memory is written to disk.
        {"disk", settings(0, folder("disk"), 0.0)},
        // Without a folder: images that cannot be recomputed are dropped for good.
        {"dropped", settings(0)},
        // A little memory and a small disk budget: some states in memory, some recomputed, some
        // on disk, and the oldest dropped when the files take the budget.
        {"mixed", mixed},
    };
    for (const Storage& each : storages) {
        std::vector<StateLocation> seen;
        for (const unsigned seed : {1U, 2U, 3U}) {
            CAPTURE(each.name, seed);
            const HistoryStorage storage(each.settings);
            Document document(dark_image(width, height, 3, seed), storage);
            Recorder recorder(document);
            std::mt19937 random(seed);
            random_steps(document, recorder, random, 14);
            storage.wait_until_idle();
            for (std::size_t position = 0; position <= document.history().size(); ++position) {
                seen.push_back(document.state_info(position).location);
            }
            check_every_move(document, recorder, storage);
        }
        const auto has = [&](StateLocation location) {
            return std::find(seen.begin(), seen.end(), location) != seen.end();
        };
        CAPTURE(each.name);
        const std::string name = each.name;
        if (name == "memory") {
            CHECK(std::all_of(seen.begin(), seen.end(), [](StateLocation location) {
                return location == StateLocation::memory;
            }));
        } else if (name == "recomputed") {
            CHECK(has(StateLocation::recomputed));
            CHECK(has(StateLocation::disk));
        } else if (name == "disk") {
            CHECK(has(StateLocation::disk));
        } else if (name == "dropped") {
            CHECK(has(StateLocation::unavailable));
        } else {
            CHECK(has(StateLocation::disk));
            CHECK(has(StateLocation::recomputed));
        }
    }
}

TEST_CASE("a move reaches a state behind one that cannot be restored any more",
          "[document][storage][move]") {
    // Without a folder and memory, an image from outside that only the history holds is lost.
    const HistoryStorage storage(settings(0));
    Document document(dark_image(13, 9, 3, 51), storage);
    Recorder recorder(document);
    const LayerId top = document.add_pixel_layer(dark_image(13, 9, 3, 52), "Top", 1);
    recorder.recorded();
    document.remove_layer(top);
    recorder.recorded();
    document.rename_layer(document.active_layer(), "Renamed");
    recorder.recorded();
    storage.wait_until_idle();
    // The added layer's image is lost, so the state with it is gone; the states before and after
    // it hold only the image that the current state holds too.
    REQUIRE(document.state_info(1).location == StateLocation::unavailable);
    REQUIRE(document.state_info(0).location != StateLocation::unavailable);
    CHECK_FALSE(document.can_move_to(1));
    CHECK(document.can_move_to(0));
    CHECK(document.can_move_to(3));
    CHECK_FALSE(document.can_move_to(4));

    // Undo stops at the state that cannot be restored; a move goes past it.
    Document stepwise = document;
    stepwise.undo();
    CHECK_FALSE(stepwise.can_undo());
    document.move_to(0);
    CHECK(document.history_position() == 0);
    CHECK(same_state(snapshot(document), recorder.state(0)));
    CHECK(document.history().size() == 3);
    CHECK_THROWS_MATCHES(document.move_to(1), DocumentError,
                         MessageMatches(ContainsSubstring("cannot be restored any more")));
    CHECK(same_state(snapshot(document), recorder.state(0)));
    document.move_to(3);
    CHECK(same_state(snapshot(document), recorder.state(3)));
    CHECK_THROWS_MATCHES(document.move_to(4), DocumentError,
                         MessageMatches(ContainsSubstring("has no state 4")));
    CHECK(document.history_position() == 3);
    // A move to the current state does nothing.
    document.move_to(3);
    CHECK(same_state(snapshot(document), recorder.state(3)));
}

TEST_CASE("a move that is cancelled or fails leaves the document as it was",
          "[document][storage][move]") {
    const auto directory = starbench::test::fresh_directory("storage-move-failures");
    const HistoryStorage storage(settings(0, directory));
    Document document(dark_image(31, 23, 3, 53), storage);
    Recorder recorder(document);
    const OffsetProcess& offset = offset_process();
    for (int i = 0; i < 4; ++i) {
        recorder.apply(process("midtone_stretch"), stretch(0.3 + 0.1 * i));
    }
    recorder.apply(offset, offset.with_offset(0.25));
    recorder.apply(process("midtone_stretch"), stretch(0.45));
    storage.wait_until_idle();
    REQUIRE(document.history_position() == 6);
    REQUIRE(document.state_info(0).location == StateLocation::disk);
    REQUIRE(document.state_info(3).location == StateLocation::recomputed);
    REQUIRE(document.state_info(5).location == StateLocation::disk);

    // Cancelled before anything is restored, also for a state that costs nothing to restore.
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    for (const std::size_t position : {std::size_t{0}, std::size_t{3}, std::size_t{5}}) {
        CAPTURE(position);
        CHECK_THROWS_AS(document.move_to(position, cancelled), ProcessCancelled);
        CHECK(document.history_position() == 6);
        CHECK(same_state(snapshot(document), recorder.state(6)));
    }
    // Cancelled while it recomputes.
    std::atomic<bool> late{false};
    ExecutionContext cancelled_later;
    cancelled_later.cancel = &late;
    int reports = 0;
    cancelled_later.progress = [&](double /*fraction*/) {
        if (++reports == 2) {
            late = true;
        }
    };
    CHECK_THROWS_AS(document.move_to(3, cancelled_later), ProcessCancelled);
    CHECK(document.history_position() == 6);
    CHECK(same_state(snapshot(document), recorder.state(6)));
    CHECK(document.can_move_to(3));

    // Progress rises to 1 on the calling thread.
    std::vector<double> fractions;
    ExecutionContext watched;
    watched.progress = [&](double fraction) { fractions.push_back(fraction); };
    document.move_to(3, watched);
    CHECK(same_state(snapshot(document), recorder.state(3)));
    REQUIRE_FALSE(fractions.empty());
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    CHECK(fractions.back() == 1.0);
    document.move_to(6);
    storage.wait_until_idle();

    // A recomputation that gives other samples: that state is unavailable from then on.
    REQUIRE(document.state_info(3).location == StateLocation::recomputed);
    CHECK(starbench::detail::HistoryTestAccess::corrupt_recomputed_hashes(storage) > 0);
    CHECK_THROWS_MATCHES(document.move_to(3), DocumentError,
                         MessageMatches(ContainsSubstring("gave other samples")));
    CHECK(document.history_position() == 6);
    CHECK(same_state(snapshot(document), recorder.state(6)));
    CHECK_FALSE(document.can_move_to(3));

    // A file that cannot be read back: the file of the image the document was made from, which
    // the failed recomputation read back into memory and the storage moved out again.
    storage.wait_until_idle();
    const auto files = image_files(storage);
    REQUIRE_FALSE(files.empty());
    std::filesystem::remove(files.front());
    CHECK_THROWS_MATCHES(document.move_to(0), DocumentError,
                         MessageMatches(ContainsSubstring("cannot be read back")));
    CHECK(document.history_position() == 6);
    CHECK(same_state(snapshot(document), recorder.state(6)));
    CHECK_FALSE(document.can_move_to(0));

    // The state on disk after the step that cannot be repeated is still there.
    CHECK(document.can_move_to(5));
    document.move_to(5);
    CHECK(same_state(snapshot(document), recorder.state(5)));
}

TEST_CASE("a copy of a document with its history shares every tier and outlives the original",
          "[document][storage]") {
    constexpr std::size_t width = 23;
    constexpr std::size_t height = 15;
    const OffsetProcess offset;
    // No room in memory: the image the document was made from and the steps that cannot be
    // repeated go to disk, the others are recomputed.
    const HistoryStorage storage(
        settings(0, starbench::test::fresh_directory("storage-copy-with-history")));
    std::optional<Document> original(Document(dark_image(width, height, 3, 61), storage));
    Recorder recorder(*original);
    recorder.apply(offset, offset.with_offset(0.1));
    recorder.apply(process("midtone_stretch"), stretch(0.3));
    recorder.apply(offset, offset.with_offset(0.2));
    recorder.apply(process("midtone_stretch"), stretch(0.2));
    // A position in the middle, with two steps to redo.
    original->undo();
    original->undo();
    storage.wait_until_idle();
    REQUIRE(original->state_info(0).location == StateLocation::disk);
    REQUIRE(original->state_info(3).location == StateLocation::disk);
    REQUIRE(original->state_info(4).location == StateLocation::recomputed);
    const auto files = image_files(storage);
    const starbench::HistoryUsage before = storage.usage();

    // The copy shares the records: nothing is written, hashed or held again.
    std::optional<Document> copy(*original);
    storage.wait_until_idle();
    CHECK(image_files(storage) == files);
    CHECK(storage.usage().disk == before.disk);
    CHECK(storage.usage().memory == before.memory);
    CHECK(copy->history_position() == 2);
    CHECK(copy->history().size() == 4);
    for (std::size_t position = 0; position <= 4; ++position) {
        CAPTURE(position);
        CHECK(copy->state_info(position).location == original->state_info(position).location);
    }

    // The original drops the steps it undid, then goes away: the copy keeps their files and the
    // inputs of their recipes.
    original->apply(offset, offset.with_offset(0.5));
    original.reset();
    storage.wait_until_idle();
    CHECK(storage.usage().disk == before.disk);
    copy->redo();
    CHECK(same_state(snapshot(*copy), recorder.state(3)));
    copy->redo();
    CHECK(same_state(snapshot(*copy), recorder.state(4)));
    storage.wait_until_idle();
    copy->move_to(0);
    CHECK(same_state(snapshot(*copy), recorder.state(0)));

    // With the last holder gone, so are the files.
    copy.reset();
    storage.wait_until_idle();
    CHECK(storage.usage().memory == 0);
    CHECK(storage.usage().disk == 0);
    CHECK(image_files(storage).empty());
}

TEST_CASE("a file that the disk budget deletes is gone for every copy that shares it",
          "[document][storage]") {
    constexpr std::size_t width = 21;
    constexpr std::size_t height = 13;
    const std::size_t bytes = bytes_of(width, height, 3);
    const OffsetProcess offset;
    // No room in memory, room for one file on disk; the steps cannot be repeated.
    HistorySettings tight =
        settings(0, starbench::test::fresh_directory("storage-copy-disk-budget"));
    tight.disk_budget = bytes;
    const HistoryStorage storage(tight);
    Document original(dark_image(width, height, 3, 62), storage);
    original.apply(offset, offset.with_offset(0.1));
    storage.wait_until_idle();
    REQUIRE(original.state_info(0).location == StateLocation::disk);

    // Sharing the record keeps the file from being deleted when one of them lets go of it, but
    // not from the budget: the copy's next state needs the room, and the file used least
    // recently, the first state's, makes it for both.
    Document copy = original;
    copy.apply(offset, offset.with_offset(0.2));
    copy.apply(offset, offset.with_offset(0.3));
    storage.wait_until_idle();
    CHECK(storage.usage().disk <= bytes);
    CHECK(copy.state_info(2).location == StateLocation::disk);
    CHECK(copy.state_info(0).location == StateLocation::unavailable);
    CHECK(original.state_info(0).location == StateLocation::unavailable);
    CHECK_FALSE(original.can_undo());
    CHECK_FALSE(copy.can_move_to(0));
    // As for one document alone, in a storage of its own with the same budgets.
    HistorySettings alone_settings = tight;
    alone_settings.directory = starbench::test::fresh_directory("storage-alone-disk-budget");
    const HistoryStorage alone_storage(alone_settings);
    Document alone(dark_image(width, height, 3, 62), alone_storage);
    alone.apply(offset, offset.with_offset(0.1));
    alone_storage.wait_until_idle();
    REQUIRE(alone.state_info(0).location == StateLocation::disk);
    alone.apply(offset, offset.with_offset(0.2));
    alone.apply(offset, offset.with_offset(0.3));
    alone_storage.wait_until_idle();
    CHECK(alone.state_info(2).location == StateLocation::disk);
    CHECK(alone.state_info(0).location == StateLocation::unavailable);
}
