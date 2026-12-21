// SPDX-License-Identifier: GPL-3.0-or-later

// The document model on GPU devices: adjustment layers and applied processes run on every usable
// device, with validation (see test_support.h), and agree with the CPU within the processes'
// declared tolerances.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>

using starbench::Document;
using starbench::ExecutionContext;
using starbench::GpuAccuracy;
using starbench::GpuDevice;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::StateLocation;
using starbench::test::on_each_device;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// A dark image like a linear image from stacking, with special values.
Image dark_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = varied_image(width, height, channels, seed);
    for (float& sample : image.samples()) {
        sample = std::abs(sample) / 16.0F;
    }
    starbench::test::add_special_values(image, seed);
    return image;
}

ExecutionContext on_device(GpuDevice& device, std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    return context;
}

/// The context of a render on the device that asks for the fast variants (GpuAccuracy::fast).
ExecutionContext fast_on(GpuDevice& device) {
    ExecutionContext context = on_device(device);
    context.gpu.accuracy = GpuAccuracy::fast;
    return context;
}

/// A linear sky of about 0.002 with noise and a few stars, as Masked Stretch expects it.
Image sky_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 random(seed);
    for (std::size_t c = 0; c < channels; ++c) {
        std::normal_distribution<float> noise(0.002F + 0.0004F * static_cast<float>(c), 0.0002F);
        for (float& sample : image.plane(c)) {
            sample = noise(random);
        }
    }
    for (std::size_t star = 0; star < width * height / 200; ++star) {
        const std::size_t x = random() % width;
        const std::size_t y = random() % height;
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(x, y, c) = 0.8F;
        }
    }
    return image;
}

/// Masked Stretch with settings whose fast result differs from the reference in some samples.
ParameterSet masked_parameters(std::int64_t steps) {
    ParameterSet parameters = process("masked_stretch").default_parameters();
    parameters.set("steps", steps);
    parameters.set("background_ceiling", 0.3);
    return parameters;
}

/// The process applied to a copy of the image with the context.
Image applied_with(const Image& image, const Process& applied, const ParameterSet& parameters,
                   const ExecutionContext& context) {
    Image result = image;
    applied.apply(result, parameters, context);
    result.metadata() = {};
    return result;
}

double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.sample_count() == b.sample_count());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
    }
    return largest;
}

/// The tolerance of a process on a GPU device; 0 for a process without a GPU implementation.
double tolerance_of(const Process& process) {
    return process.declaration().gpu ? process.declaration().gpu->tolerance : 0.0;
}

/// Counts the samples of a GPU result that break the rule of starbench::GpuImplementation: NaN in
/// the same places, the same infinities, finite samples within tolerance, where each mixing may
/// add one unit in the last place of the sample (mixings of them).
std::size_t disagreeing(const Image& cpu, const Image& gpu, double tolerance, bool mixed,
                        double mixings = 1.0) {
    REQUIRE(cpu.sample_count() == gpu.sample_count());
    std::size_t count = 0;
    double largest = 0.0;
    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
        const float a = cpu.samples()[i];
        const float b = gpu.samples()[i];
        if (!std::isfinite(a) || !std::isfinite(b)) {
            count += (std::isnan(a) && std::isnan(b)) || a == b ? 0U : 1U;
            continue;
        }
        const double difference = std::abs(static_cast<double>(a) - static_cast<double>(b));
        const double ulp =
            mixed ? mixings *
                        static_cast<double>(std::nextafter(std::max(std::abs(a), std::abs(b)),
                                                           std::numeric_limits<float>::infinity()) -
                                            std::max(std::abs(a), std::abs(b)))
                  : 0.0;
        largest = std::max(largest, difference);
        count += difference <= tolerance + ulp ? 0U : 1U;
    }
    INFO("largest difference " << largest << ", tolerance " << tolerance);
    CHECK(count == 0);
    return count;
}

} // namespace

TEST_CASE("adjustment layers on a GPU device agree with the CPU", "[document][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const char* identifier :
             {"midtone_stretch", "auto_stretch", "arcsinh_stretch", "star_stretch",
              "statistical_stretch", "balanced_stretch", "detail_preserving_stretch"}) {
            const Process& adjustment = process(identifier);
            for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
                for (const bool mixed : {false, true}) {
                    CAPTURE(identifier, channels, mixed);
                    Document document(dark_image(201, 77, channels, 3));
                    const LayerId over =
                        document.add_pixel_layer(dark_image(201, 77, channels, 4), "Over", 1);
                    document.set_layer_opacity(over, 0.5);
                    const LayerId id = document.add_adjustment_layer(
                        adjustment, adjustment.default_parameters(), "Adjust", 2);
                    if (mixed) {
                        document.set_layer_opacity(id, 0.75);
                        document.set_layer_mask(id, weight_image(201, 77, 5));
                    }
                    Document on_gpu = document;
                    const auto cpu = document.render();
                    // Small tiles, so that the process runs in several.
                    const auto gpu = on_gpu.render(on_device(device, 5000));
                    CHECK(disagreeing(*cpu, *gpu, tolerance_of(adjustment), mixed) == 0);
                }
            }
        }
    });
}

TEST_CASE("clipped adjustment layers on a GPU device agree with the CPU", "[document][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const char* identifier : {"midtone_stretch", "auto_stretch"}) {
            const Process& adjustment = process(identifier);
            for (const bool base_mixes : {false, true}) {
                CAPTURE(identifier, base_mixes);
                Document document(dark_image(201, 77, 3, 9));
                const LayerId base =
                    document.add_pixel_layer(dark_image(201, 77, 3, 10), "Base", 1);
                const LayerId id = document.add_adjustment_layer(
                    adjustment, adjustment.default_parameters(), "Adjust", 2, true);
                document.set_layer_opacity(id, 0.75);
                document.set_layer_mask(id, weight_image(201, 77, 11));
                if (base_mixes) {
                    document.set_layer_opacity(base, 0.5);
                    document.set_layer_mask(base, weight_image(201, 77, 12));
                }
                Document on_gpu = document;
                const auto cpu = document.render();
                const auto gpu = on_gpu.render(on_device(device, 5000));
                // The clipped layer is mixed into the content, and the content by the base: a
                // unit in the last place for each mixing.
                CHECK(disagreeing(*cpu, *gpu, tolerance_of(adjustment), true,
                                  base_mixes ? 2.0 : 1.0) == 0);
            }
        }
    });
}

TEST_CASE("processes applied on a GPU device agree with the CPU", "[document][gpu]") {
    on_each_device([](GpuDevice& device) {
        for (const char* identifier : {"midtone_stretch", "auto_stretch"}) {
            const Process& applied = process(identifier);
            for (const bool with_selection : {false, true}) {
                CAPTURE(identifier, with_selection);
                Document document(dark_image(201, 77, 3, 6));
                if (with_selection) {
                    document.set_selection(weight_image(201, 77, 7));
                }
                Document on_gpu = document;
                const ParameterSet parameters = applied.default_parameters();
                document.apply(applied, parameters);
                on_gpu.apply(applied, parameters, on_device(device, 3000));
                CHECK(disagreeing(*document.layer_at(0).pixels(), *on_gpu.layer_at(0).pixels(),
                                  tolerance_of(applied), with_selection) == 0);
                CHECK(on_gpu.history().back().replayable);
            }
        }
        // A process without a GPU implementation gives exactly its CPU result.
        Document document(dark_image(61, 37, 3, 8));
        Document on_gpu = document;
        const Process& hyperbolic = process("generalised_hyperbolic_stretch");
        document.apply(hyperbolic, hyperbolic.default_parameters());
        on_gpu.apply(hyperbolic, hyperbolic.default_parameters(), on_device(device));
        CHECK(starbench::test::identical(*document.layer_at(0).pixels(),
                                         *on_gpu.layer_at(0).pixels()));
    });
}

TEST_CASE("renders count the layers a device computed and reuse composites across devices",
          "[document][gpu]") {
    on_each_device([](GpuDevice& device) {
        Document document(dark_image(61, 37, 3, 13));
        const Process& blur = process("gaussian_blur");
        const Process& hyperbolic = process("generalised_hyperbolic_stretch");
        const LayerId blurred =
            document.add_adjustment_layer(blur, blur.default_parameters(), "Blur", 1);
        document.add_adjustment_layer(hyperbolic, hyperbolic.default_parameters(), "Hyperbolic", 2);
        // Gaussian Blur runs on the device; Generalised Hyperbolic Stretch has no GPU
        // implementation.
        const Image shown = *document.render(on_device(device));
        CHECK(document.last_render_statistics().processed_layers == 2);
        CHECK(document.last_render_statistics().device_layers == 1);
        // Nothing changed: the CPU reuses what the device computed.
        const Image again = *document.render();
        CHECK(document.last_render_statistics().processed_layers == 0);
        CHECK(starbench::test::identical(again, shown));
        // A change computes on the context's device, or on the CPU without one.
        document.set_layer_opacity(blurred, 0.5);
        static_cast<void>(document.render());
        CHECK(document.last_render_statistics().processed_layers == 2);
        CHECK(document.last_render_statistics().device_layers == 0);
    });
}

TEST_CASE("an adjustment layer flattened with a device keeps the picture and the history exact",
          "[document][gpu][history]") {
    on_each_device([](GpuDevice& device) {
        const HistoryStorage storage(
            HistorySettings{.memory_budget = 0,
                            .directory = starbench::test::fresh_directory("document-gpu-flatten"),
                            .disk_budget = starbench::default_history_disk_budget,
                            .recompute_limit = 1e9});
        // Gaussian Blur gives the CPU's samples on a device (tolerance 0): flattened on the CPU
        // and recomputed. Midtone Stretch may differ there: flattened from the device's
        // composite, whether the flatten names the device or the CPU after a render on it, and
        // kept on disk.
        struct Case {
            const char* identifier;
            bool flatten_on_device;
            StateLocation location;
        };
        for (const Case& item : {Case{"gaussian_blur", true, StateLocation::recomputed},
                                 Case{"midtone_stretch", true, StateLocation::disk},
                                 Case{"midtone_stretch", false, StateLocation::disk}}) {
            CAPTURE(item.identifier, item.flatten_on_device);
            const Process& adjustment = process(item.identifier);
            REQUIRE(adjustment.declaration().gpu);
            REQUIRE((adjustment.declaration().gpu->tolerance == 0.0) ==
                    (item.location == StateLocation::recomputed));
            Document document(dark_image(61, 37, 3, 14), storage);
            const LayerId layer = document.add_adjustment_layer(
                adjustment, adjustment.default_parameters(), "Adjust", 1);
            const Image shown = *document.render(on_device(device));
            document.flatten_adjustment_layer(layer, item.flatten_on_device ? on_device(device)
                                                                            : ExecutionContext{});
            CHECK(starbench::test::identical(*document.render(), shown));
            const Image flattened = *document.layer_at(0).pixels();
            CHECK(starbench::test::identical(flattened, shown));

            document.undo();
            storage.wait_until_idle();
            CHECK(document.state_info(document.history_position() + 1).location == item.location);
            document.redo();
            CHECK(starbench::test::identical(*document.layer_at(0).pixels(), flattened));
        }
    });
}

TEST_CASE("an adjustment layer whose fast variant may be kept renders with it on request",
          "[document][gpu][fast]") {
    const Process& stretch = process("masked_stretch");
    REQUIRE(stretch.declaration().fast_gpu);
    REQUIRE(stretch.declaration().fast_gpu->may_be_kept);
    const double tolerance = stretch.declaration().fast_gpu->tolerance;
    on_each_device([&](GpuDevice& device) {
        const Image base = sky_image(97, 61, 3, 41);
        const ParameterSet parameters = masked_parameters(300);
        Document document(base);
        document.add_adjustment_layer(stretch, parameters, "Stretch", 1);
        Document on_cpu = document;
        Document exact_on_device = document;
        Document fast = document;
        const Image reference = *on_cpu.render();
        const Image shown = *fast.render(fast_on(device));
        CHECK(fast.last_render_statistics().device_layers == 1);
        // Exactly what the variant gives on the composite below, the base: the input the
        // reference gets as well.
        ExecutionContext variant = fast_on(device);
        variant.composite = true;
        CHECK(starbench::test::identical(shown, applied_with(base, stretch, parameters, variant)));
        CHECK(largest_difference(shown, reference) <= tolerance);
        // Otherwise the comparisons above prove nothing.
        REQUIRE_FALSE(starbench::test::identical(shown, reference));
        // With the reference on the device, or on the CPU: the reference, bit for bit.
        CHECK(starbench::test::identical(*exact_on_device.render(on_device(device)), reference));
        CHECK(exact_on_device.last_render_statistics().device_layers == 1);
        // A copy rendered without a device (a document taken to a machine without one) takes
        // none of the fast composites it shares: the reference.
        Document copy = fast;
        CHECK(starbench::test::identical(*copy.render(), reference));
        CHECK(copy.last_render_statistics().processed_layers == 1);
    });
}

TEST_CASE("the render cache keeps the composites of the fast variant and of the reference apart",
          "[document][gpu][fast]") {
    const Process& stretch = process("masked_stretch");
    const Process& midtone = process("midtone_stretch");
    const Process& blur = process("gaussian_blur");
    on_each_device([&](GpuDevice& device) {
        Document document(sky_image(97, 61, 3, 42));
        const LayerId over = document.add_pixel_layer(sky_image(97, 61, 3, 43), "Over", 1);
        document.set_layer_opacity(over, 0.5);
        document.add_adjustment_layer(stretch, masked_parameters(300), "Stretch", 2);
        document.add_adjustment_layer(midtone, midtone.default_parameters(), "Midtone", 3);
        const Image fast = *document.render(fast_on(device));
        CHECK(document.last_render_statistics().processed_layers == 2);
        // Nothing changed and the same variant: nothing is computed.
        static_cast<void>(document.render(fast_on(device)));
        CHECK(document.last_render_statistics().computed_layers == 0);
        // The reference: from the layer with the fast variant up; the pixel layer below it stays.
        const Image exact = *document.render(on_device(device));
        CHECK(document.last_render_statistics().processed_layers == 2);
        CHECK(document.last_render_statistics().reused_layers == 1);
        CHECK_FALSE(starbench::test::identical(exact, fast));
        // The CPU takes the reference's composites, as it takes those of other devices.
        static_cast<void>(document.render());
        CHECK(document.last_render_statistics().computed_layers == 0);
        // Back to the fast variant: the same bits as before.
        CHECK(starbench::test::identical(*document.render(fast_on(device)), fast));
        CHECK(document.last_render_statistics().processed_layers == 2);
        CHECK(document.last_render_statistics().reused_layers == 1);

        // A fast variant that may not be kept (Gaussian Blur) is not used for a layer: the
        // reference, and its composites serve either accuracy.
        Document blurred(sky_image(97, 61, 3, 44));
        ParameterSet radius = blur.default_parameters();
        radius.set("radius", 4.0);
        blurred.add_adjustment_layer(blur, radius, "Blur", 1);
        Document on_cpu = blurred;
        const Image with_fast = *blurred.render(fast_on(device));
        CHECK(blurred.last_render_statistics().device_layers == 1);
        CHECK(starbench::test::identical(with_fast, *on_cpu.render()));
        static_cast<void>(blurred.render(on_device(device)));
        CHECK(blurred.last_render_statistics().computed_layers == 0);
    });
}

TEST_CASE("a fast adjustment layer gets what the reference would get: masked, over a changed "
          "base, two in a row",
          "[document][gpu][fast]") {
    const Process& stretch = process("masked_stretch");
    const Process& midtone = process("midtone_stretch");
    const double tolerance = stretch.declaration().fast_gpu->tolerance;
    on_each_device([&](GpuDevice& device) {
        ExecutionContext variant = fast_on(device);
        variant.composite = true;
        const ParameterSet parameters = masked_parameters(300);

        // Masked: mixed with the composite below through the mask, within the bound and a unit
        // in the last place of the mixing.
        {
            Document document(sky_image(97, 61, 3, 45));
            const LayerId layer = document.add_adjustment_layer(stretch, parameters, "Stretch", 1);
            document.set_layer_mask(layer, weight_image(97, 61, 46));
            document.set_layer_opacity(layer, 0.8);
            Document on_cpu = document;
            const Image reference = *on_cpu.render();
            const Image shown = *document.render(fast_on(device));
            CHECK(disagreeing(reference, shown, tolerance, true) == 0);
            REQUIRE_FALSE(starbench::test::identical(shown, reference));
        }

        // Over a changed base: a step on the pixels below the layer gives the layer the new
        // pixels, not the old ones.
        {
            Document document(sky_image(97, 61, 3, 47));
            const LayerId base = document.layer_at(0).id();
            document.add_adjustment_layer(stretch, parameters, "Stretch", 1);
            static_cast<void>(document.render(fast_on(device)));
            ParameterSet darker = midtone.default_parameters();
            darker.set("midtone", 0.6);
            document.apply(midtone, darker, starbench::Target{base, starbench::TargetPart::pixels});
            const Image changed = *document.layer_at(0).pixels();
            const Image shown = *document.render(fast_on(device));
            CHECK(document.last_render_statistics().processed_layers == 1);
            CHECK(starbench::test::identical(shown,
                                             applied_with(changed, stretch, parameters, variant)));
            Document fresh(changed);
            fresh.add_adjustment_layer(stretch, parameters, "Stretch", 1);
            CHECK(starbench::test::identical(*fresh.render(fast_on(device)), shown));
        }

        // Two in a row: the second layer gets what the first gave with the variant, as the
        // reference gets the first one's result.
        {
            const Image base = sky_image(97, 61, 3, 48);
            const ParameterSet second = masked_parameters(40);
            Document document(base);
            document.add_adjustment_layer(stretch, parameters, "First", 1);
            document.add_adjustment_layer(stretch, second, "Second", 2);
            const Image shown = *document.render(fast_on(device));
            CHECK(document.last_render_statistics().device_layers == 2);
            const Image first = applied_with(base, stretch, parameters, variant);
            CHECK(starbench::test::identical(shown, applied_with(first, stretch, second, variant)));
        }
    });
}

TEST_CASE("an adjustment layer flattened with the fast variant keeps the picture",
          "[document][gpu][fast][history]") {
    const Process& stretch = process("masked_stretch");
    on_each_device([&](GpuDevice& device) {
        const HistoryStorage storage(HistorySettings{
            .memory_budget = 0,
            .directory = starbench::test::fresh_directory("document-gpu-flatten-fast"),
            .disk_budget = starbench::default_history_disk_budget,
            .recompute_limit = 1e9});
        // With the fast variant: flattened from the composite the image shows, and kept on disk.
        // On the CPU after a render with the variant: the CPU's picture, as a render on the CPU
        // shows it, and recomputed.
        for (const bool flatten_fast : {true, false}) {
            CAPTURE(flatten_fast);
            Document document(sky_image(97, 61, 3, 49), storage);
            const LayerId layer =
                document.add_adjustment_layer(stretch, masked_parameters(300), "Stretch", 1);
            const Image shown = *document.render(fast_on(device));
            Document on_cpu = document;
            const Image reference = *on_cpu.render();
            document.flatten_adjustment_layer(layer,
                                              flatten_fast ? fast_on(device) : ExecutionContext{});
            const Image flattened = *document.layer_at(0).pixels();
            CHECK(starbench::test::identical(flattened, flatten_fast ? shown : reference));
            CHECK(starbench::test::identical(*document.render(), flattened));

            document.undo();
            storage.wait_until_idle();
            CHECK(document.state_info(document.history_position() + 1).location ==
                  (flatten_fast ? StateLocation::disk : StateLocation::recomputed));
            document.redo();
            CHECK(starbench::test::identical(*document.layer_at(0).pixels(), flattened));
        }
    });
}

TEST_CASE("a document depends on the accuracy while a layer with a fast variant takes part",
          "[document][fast]") {
    const Process& stretch = process("masked_stretch");
    const Process& blur = process("gaussian_blur");
    Document document(sky_image(32, 24, 3, 45));
    CHECK_FALSE(document.depends_on_accuracy());
    // A fast variant that may not be kept is not used for a layer.
    document.add_adjustment_layer(blur, blur.default_parameters(), "Blur", 1);
    CHECK_FALSE(document.depends_on_accuracy());
    const LayerId stretched =
        document.add_adjustment_layer(stretch, masked_parameters(300), "Stretch", 2);
    CHECK(document.depends_on_accuracy());
    // Hidden, it takes no part; in a group, it does, unless the group is hidden.
    document.set_layer_visible(stretched, false);
    CHECK_FALSE(document.depends_on_accuracy());
    document.set_layer_visible(stretched, true);
    const LayerId group = document.group_layer(stretched, "Group");
    CHECK(document.depends_on_accuracy());
    document.set_layer_visible(group, false);
    CHECK_FALSE(document.depends_on_accuracy());
    // Nothing was computed.
    CHECK(document.last_render_statistics().computed_layers == 0);
}
