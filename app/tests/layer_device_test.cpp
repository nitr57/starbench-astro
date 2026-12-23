// SPDX-License-Identifier: GPL-3.0-or-later

// Rendering the layers of an image on the device of the Device menu (ImageSession::
// set_device_source): adjustment layers after every kind of change of the layers and every move
// in the history, the CPU when the device fails (also in the render after a step), one warning
// in each failure episode, exact recomputation of the history, and that choosing another device
// changes no picture whose layers do not depend on the accuracy. With the fast accuracy, a
// process whose fast variant may be kept (Masked Stretch) renders its layers with it, in every
// render alike, and the reference when the variant fails; a new choice in the Device menu renders
// such layers again at once.

#include "app_test_support.h"
#include "gpu/gpu_common.h"
#include "image_session.h"
#include "image_window.h"
#include "layer_input.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "multiscale/median_device.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/history.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QJsonObject>
#include <QObject>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::Document;
using starbench::GpuAccuracy;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::RenderStatistics;
using starbench::StateLocation;
using starbench::app::ComputeChoice;
using starbench::app::ImageSession;
using starbench::app::LogLevel;
using starbench::app::StepResult;
using starbench::app::test::applied;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::app::test::within_tolerance;
using starbench::test::identical;

namespace {

/// Records the results of the steps of a session.
struct StepRecorder {
    explicit StepRecorder(ImageSession& session) {
        QObject::connect(
            &session, &ImageSession::step_finished, &context,
            [this](QObject* /*owner*/, const StepResult& result) { results.push_back(result); });
    }
    QObject context;
    std::vector<StepResult> results;
};

/// Starts a step of the session with call and waits until it has ended; requires that it was
/// done, that the session is free again, and returns its result.
StepResult run(ImageSession& session, StepRecorder& recorder,
               const std::function<bool(QObject*)>& call) {
    QObject owner;
    const std::size_t before = recorder.results.size();
    REQUIRE(call(&owner));
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    const StepResult result = recorder.results.back();
    INFO(result.message.toStdString());
    REQUIRE(result.kind != StepResult::Kind::failed);
    REQUIRE(result.kind != StepResult::Kind::cancelled);
    REQUIRE_FALSE(session.busy());
    return result;
}

/// What the last render of the session's document computed.
RenderStatistics last_render(const ImageSession& session) {
    return session.document().last_render_statistics();
}

/// The entries of the log from position first on, at the level.
std::vector<QString> entries_from(const starbench::app::Log& log, std::size_t first,
                                  LogLevel level) {
    std::vector<QString> found;
    const auto& entries = log.entries();
    for (std::size_t i = first; i < entries.size(); ++i) {
        if (entries[i].level == level) {
            found.push_back(entries[i].text);
        }
    }
    return found;
}

ParameterSet blur(double radius) {
    ParameterSet parameters = starbench::app::test::process("gaussian_blur").default_parameters();
    parameters.set("radius", radius);
    return parameters;
}

/// A process with a GPU implementation that fails on every device with a GpuError, as a device
/// that is lost or out of memory does; on the CPU it adds "offset" to every sample.
class LostDeviceProcess final : public starbench::Process {
  public:
    LostDeviceProcess() : Process(make_declaration()) {}

    [[nodiscard]] ParameterSet with(double offset) const {
        ParameterSet parameters = default_parameters();
        parameters.set("offset", offset);
        return parameters;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& /*context*/) const override {
        Image output(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto offset = static_cast<float>(parameters.real("offset"));
        for (std::size_t i = 0; i < input.samples().size(); ++i) {
            output.samples()[i] = input.samples()[i] + offset;
        }
        return output;
    }

    [[nodiscard]] Image
    compute_on_gpu(const Image& /*input*/, const ParameterSet& /*parameters*/,
                   const starbench::ExecutionContext& /*context*/) const override {
        throw starbench::GpuError("the device was lost, as the test asked.");
    }

  private:
    static starbench::ProcessDeclaration make_declaration() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "test_lost_device";
        declaration.label = "Test Lost Device";
        declaration.summary = "Adds a number to every sample; fails on a GPU device.";
        declaration.description = "A process for the tests of failing devices.";
        declaration.gpu = starbench::GpuImplementation{.tolerance = 0.0};
        declaration.parameters = {
            starbench::ParameterDeclaration{.identifier = "offset",
                                            .label = "Offset",
                                            .help = "Added to every sample.",
                                            .kind = starbench::RealParameter{.default_value = 0.0,
                                                                             .minimum = -1.0,
                                                                             .maximum = 1.0,
                                                                             .step = 0.001,
                                                                             .scale = {},
                                                                             .unit = "",
                                                                             .decimals = 3},
                                            .advanced = false},
        };
        return declaration;
    }
};

/// A process whose fast variant may be kept and fails on every device with a GpuError, as a
/// device out of memory does; its reference, on the CPU and on a device, adds "offset" to every
/// sample.
class FailingFastProcess final : public starbench::Process {
  public:
    FailingFastProcess() : Process(make_declaration()) {}

    [[nodiscard]] ParameterSet with(double offset) const {
        ParameterSet parameters = default_parameters();
        parameters.set("offset", offset);
        return parameters;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& /*context*/) const override {
        Image output(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto offset = static_cast<float>(parameters.real("offset"));
        for (std::size_t i = 0; i < input.samples().size(); ++i) {
            output.samples()[i] = input.samples()[i] + offset;
        }
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const starbench::ExecutionContext& context) const override {
        return compute(input, parameters, context);
    }

    [[nodiscard]] Image
    compute_fast_on_gpu(const Image& /*input*/, const ParameterSet& /*parameters*/,
                        const starbench::ExecutionContext& /*context*/) const override {
        throw starbench::GpuError("the device ran out of memory, as the test asked.");
    }

  private:
    static starbench::ProcessDeclaration make_declaration() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "test_failing_fast";
        declaration.label = "Test Failing Fast";
        declaration.summary = "Adds a number to every sample; its fast variant fails.";
        declaration.description = "A process for the tests of failing fast variants.";
        declaration.gpu = starbench::GpuImplementation{.tolerance = 0.0};
        declaration.fast_gpu = starbench::FastGpuImplementation{.tolerance = 1e-4,
                                                                .outlier_fraction = 0.0,
                                                                .outweighs_copying = true,
                                                                .may_be_kept = true};
        declaration.parameters = {
            starbench::ParameterDeclaration{.identifier = "offset",
                                            .label = "Offset",
                                            .help = "Added to every sample.",
                                            .kind = starbench::RealParameter{.default_value = 0.0,
                                                                             .minimum = -1.0,
                                                                             .maximum = 1.0,
                                                                             .step = 0.001,
                                                                             .scale = {},
                                                                             .unit = "",
                                                                             .decimals = 3},
                                            .advanced = false},
        };
        return declaration;
    }
};

/// The image with offset added to every sample.
Image with_offset(const Image& input, float offset) {
    Image output(input.width(), input.height(), input.channels());
    output.metadata() = input.metadata();
    for (std::size_t i = 0; i < input.samples().size(); ++i) {
        output.samples()[i] = input.samples()[i] + offset;
    }
    return output;
}

/// A process that adds "offset" to every sample, with a reference on the GPU that gives the CPU's
/// samples and a fast variant that may be kept and adds fast_mark more, so that a picture tells
/// which computed it. While failing is set, both fail on every device with a GpuError, as a
/// device out of memory does; the CPU never fails.
class SwitchingDeviceProcess final : public starbench::Process {
  public:
    static constexpr float fast_mark = 1e-5F;

    SwitchingDeviceProcess() : Process(make_declaration()) {}

    [[nodiscard]] ParameterSet with(double offset) const {
        ParameterSet parameters = default_parameters();
        parameters.set("offset", offset);
        return parameters;
    }

    void fail_allocation() const { memory_failure_ = true; }
    void set_failing(bool failing) const { failing_ = failing; }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& /*context*/) const override {
        return with_offset(input, static_cast<float>(parameters.real("offset")));
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const starbench::ExecutionContext& context) const override {
        fail_if_asked();
        return compute(input, parameters, context);
    }

    [[nodiscard]] Image
    compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                        const starbench::ExecutionContext& /*context*/) const override {
        fail_if_asked();
        return with_offset(input, static_cast<float>(parameters.real("offset")) + fast_mark);
    }

  private:
    void fail_if_asked() const {
        if (failing_) {
            if (memory_failure_) {
                throw starbench::GpuMemoryError("allocation failed");
            }
            throw starbench::GpuError("the device ran out of memory, as the test asked.");
        }
    }

    static starbench::ProcessDeclaration make_declaration() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "test_switching_device";
        declaration.label = "Test Switching Device";
        declaration.summary = "Adds a number to every sample; may fail on a GPU device.";
        declaration.description = "A process for the tests of devices that fail at times.";
        declaration.gpu = starbench::GpuImplementation{.tolerance = 0.0};
        declaration.fast_gpu = starbench::FastGpuImplementation{.tolerance = 1e-4,
                                                                .outlier_fraction = 0.0,
                                                                .outweighs_copying = true,
                                                                .may_be_kept = true};
        declaration.parameters = {
            starbench::ParameterDeclaration{.identifier = "offset",
                                            .label = "Offset",
                                            .help = "Added to every sample.",
                                            .kind = starbench::RealParameter{.default_value = 0.0,
                                                                             .minimum = -1.0,
                                                                             .maximum = 1.0,
                                                                             .step = 0.001,
                                                                             .scale = {},
                                                                             .unit = "",
                                                                             .decimals = 3},
                                            .advanced = false},
        };
        return declaration;
    }

    mutable std::atomic<bool> memory_failure_{false};
    mutable std::atomic<bool> failing_{false};
};

/// The image with offset added to every sample, as the fast variant of SwitchingDeviceProcess
/// computes it with fast set and its reference (and the CPU) otherwise.
Image switched(const Image& image, double offset, bool fast) {
    const auto added = static_cast<float>(offset);
    return with_offset(image, fast ? added + SwitchingDeviceProcess::fast_mark : added);
}

/// Masked Stretch with settings whose fast result differs from the reference in some samples.
ParameterSet masked(std::int64_t steps) {
    ParameterSet parameters = starbench::app::test::process("masked_stretch").default_parameters();
    parameters.set("steps", steps);
    parameters.set("background_ceiling", 0.3);
    return parameters;
}

} // namespace

TEST_CASE("layer render: adjustment layers run on the chosen device after every change",
          "[app][session][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(64, 48, 3, 21);
        auto session = environment.session(image, QStringLiteral("/images/m31.fits"));
        session->set_device_source(
            [index] { return ComputeChoice{index, QStringLiteral("device under test")}; });
        StepRecorder recorder(*session);
        const auto& gaussian = starbench::app::test::process("gaussian_blur");
        const auto& compression = starbench::app::test::process("dynamic_range_compression");
        const double compression_tolerance = compression.declaration().gpu->tolerance;

        // Runs a change of the layers and checks that every adjustment layer the render
        // computed ran on the device; returns how many it computed.
        const auto change = [&](const char* what, const std::function<bool(QObject*)>& call) {
            INFO(what);
            const std::size_t first = environment.log.entries().size();
            const StepResult result = run(*session, recorder, call);
            const RenderStatistics statistics = last_render(*session);
            CHECK(statistics.device_layers == statistics.processed_layers);
            // The step's line says where it ran when it computed an adjustment layer.
            const std::vector<QString> lines = entries_from(environment.log, first, LogLevel::info);
            if (statistics.processed_layers > 0 && result.kind == StepResult::Kind::applied &&
                !lines.empty()) {
                CHECK(lines.back().contains(QStringLiteral(" s on device under test")));
            }
            CHECK(entries_from(environment.log, first, LogLevel::warning).empty());
            return statistics.processed_layers;
        };

        // Added: on the device, as the CPU computes it (Gaussian Blur has tolerance 0).
        CHECK(change("add", [&](QObject* owner) {
                  return session->add_adjustment_layer(owner, gaussian, blur(1.5));
              }) == 1);
        const LayerId blurred = session->document().active_layer();
        CHECK(identical(*session->image(), applied(image, gaussian, blur(1.5))));
        CHECK(change("parameters", [&](QObject* owner) {
                  return session->set_adjustment_parameters(owner, blurred, blur(2.5));
              }) == 1);
        CHECK(identical(*session->image(), applied(image, gaussian, blur(2.5))));
        CHECK(change("opacity", [&](QObject* owner) {
                  return session->set_layer_opacity(owner, blurred, 0.6);
              }) == 1);
        CHECK(change("blend mode", [&](QObject* owner) {
                  return session->set_layer_blend_mode(owner, blurred,
                                                       starbench::BlendMode::screen);
              }) == 1);
        CHECK(change("mask", [&](QObject* owner) {
                  return session->add_layer_mask(owner, blurred, false);
              }) == 1);
        CHECK(change("hide", [&](QObject* owner) {
                  return session->set_layer_visible(owner, blurred, false);
              }) == 0);
        CHECK(identical(*session->image(), image));
        // Shown again: its composite was kept while it was hidden.
        CHECK(change("show", [&](QObject* owner) {
                  return session->set_layer_visible(owner, blurred, true);
              }) == 0);
        CHECK(change("clip", [&](QObject* owner) {
                  return session->set_layer_clipped(owner, blurred, true);
              }) == 1);
        CHECK(change("release", [&](QObject* owner) {
                  return session->set_layer_clipped(owner, blurred, false);
              }) == 1);

        // A second adjustment layer, with a tolerance above 0, within it of the CPU.
        CHECK(change("add another", [&](QObject* owner) {
                  return session->add_adjustment_layer(owner, compression,
                                                       compression.default_parameters());
              }) == 1);
        const LayerId compressed = session->document().active_layer();
        CHECK(change("hide the first", [&](QObject* owner) {
                  return session->set_layer_visible(owner, blurred, false);
              }) == 1);
        CHECK(within_tolerance(applied(image, compression, compression.default_parameters()),
                               *session->image(), compression_tolerance));
        // Only the layer above it is computed again.
        CHECK(change("show the first", [&](QObject* owner) {
                  return session->set_layer_visible(owner, blurred, true);
              }) == 1);
        CHECK(change("move", [&](QObject* owner) {
                  return session->move_layer(owner, blurred, LayerId{}, 2);
              }) == 2);
        // Grouping gives the compressed layer a group of its own as its base, and the group's
        // opacity changes what the blurred layer above it sees: both are computed again.
        CHECK(change("group",
                     [&](QObject* owner) { return session->group_layer(owner, compressed); }) == 2);
        const LayerId group = session->document().active_layer();
        CHECK(change("group opacity", [&](QObject* owner) {
                  return session->set_layer_opacity(owner, group, 0.5);
              }) == 1);
        CHECK(change("ungroup", [&](QObject* owner) { return session->ungroup(owner, group); }) ==
              2);

        // Undo, redo and moves render on the device as well.
        const auto& document = session->document();
        const std::size_t position = document.history_position();
        for (std::size_t back = position; back-- > position - 4;) {
            change("undo", [&](QObject* owner) { return session->undo(owner); });
        }
        CHECK(change("redo", [&](QObject* owner) { return session->redo(owner); }) > 0);
        CHECK(change("move back", [&](QObject* owner) { return session->move_to(owner, 2); }) == 1);
        CHECK(identical(*session->image(), applied(image, gaussian, blur(2.5))));
        CHECK(change("move forward",
                     [&](QObject* owner) { return session->move_to(owner, position); }) == 2);

        // Merging and flattening keep the picture: they take the composites the device made.
        const Image shown = *session->image();
        change("flatten the image", [&](QObject* owner) { return session->flatten_image(owner); });
        CHECK(identical(*session->image(), shown));
        CHECK(session->document().layer_count() == 1);
    }
    messages.check_none();
}

TEST_CASE("layer render: Dynamic Range Compression with medians gives the CPU's result",
          "[app][session][gpu]") {
    // With a device chosen the adjustment layer computes the medians of its 4th layer there and
    // the rest on the CPU, bit for bit; the console has a warning only if the device cannot.
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    const Image image = starbench::app::test::linear_image(64, 48, 3, 23);
    bool takes_medians = false;
    {
        starbench::GpuDevice device = starbench::open_gpu_device(index, messages.options());
        starbench::ExecutionContext context;
        context.gpu.device = &device;
        const starbench::detail::DeviceMedian device_medians(
            context, {.width = image.width(), .height = image.height()});
        takes_medians = device_medians.refusal().empty();
    }
    {
        SessionEnvironment environment(messages.options());
        auto session = environment.session(image, QStringLiteral("/images/m31.fits"));
        session->set_device_source(
            [index] { return ComputeChoice{index, QStringLiteral("device under test")}; });
        StepRecorder recorder(*session);
        const auto& compression = starbench::app::test::process("dynamic_range_compression");
        ParameterSet medians = compression.default_parameters();
        medians.set_from_text("smoothing", "median");
        medians.set_from_text("layers", "4");
        const std::size_t first = environment.log.entries().size();
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, compression, medians);
        });
        CHECK(last_render(*session).processed_layers == 1);
        CHECK(identical(*session->image(), applied(image, compression, medians)));
        const std::vector<QString> warnings =
            entries_from(environment.log, first, LogLevel::warning);
        for (const QString& warning : warnings) {
            CHECK(warning.contains(
                QStringLiteral("Dynamic Range Compression ran on the processor: ")));
        }
        CHECK(warnings.size() == (takes_medians ? 0U : 1U));
    }
    messages.check_none();
}

TEST_CASE("layer render: a device that cannot be opened leaves the layers to the CPU",
          "[app][session]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(48, 32, 3, 22);
    auto session = environment.session(image, QStringLiteral("/images/m42.fits"));
    // An index that is no device: opening it fails with a GpuError.
    session->set_device_source([] { return ComputeChoice{999, QStringLiteral("missing device")}; });
    StepRecorder recorder(*session);
    const auto& stretch = starbench::app::test::process("midtone_stretch");
    ParameterSet parameters = stretch.default_parameters();
    parameters.set("midtone", 0.2);

    // The first piece of work warns, once for the device and the reason, not again at each one
    // that fails for it; each says that it ran on the CPU; nothing is lost.
    const auto check_fallback = [&](std::size_t first, bool computed, bool warned) {
        const std::vector<QString> warnings =
            entries_from(environment.log, first, LogLevel::warning);
        REQUIRE(warnings.size() == (warned ? 1U : 0U));
        if (warned) {
            CHECK(warnings.front().startsWith(
                QStringLiteral("The layers of m42 failed on the GPU device missing device: ")));
            CHECK(warnings.front().endsWith(
                QStringLiteral("They were computed on the CPU instead.")));
        }
        if (computed) {
            const std::vector<QString> lines = entries_from(environment.log, first, LogLevel::info);
            REQUIRE_FALSE(lines.empty());
            CHECK(lines.back().contains(QStringLiteral(" s on CPU).")));
        }
    };

    std::size_t first = environment.log.entries().size();
    run(*session, recorder,
        [&](QObject* owner) { return session->add_adjustment_layer(owner, stretch, parameters); });
    check_fallback(first, true, true);
    CHECK(session->document().layer_count() == 2);
    CHECK(identical(*session->image(), applied(image, stretch, parameters)));
    CHECK(last_render(*session).device_layers == 0);

    first = environment.log.entries().size();
    run(*session, recorder, [&](QObject* owner) { return session->undo(owner); });
    check_fallback(first, false, false);
    CHECK(identical(*session->image(), image));
    run(*session, recorder, [&](QObject* owner) { return session->redo(owner); });
    CHECK(identical(*session->image(), applied(image, stretch, parameters)));

    // Saving flattens what the image shows.
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_layer_device_save");
    const QString file = QString::fromStdString((directory / "m42.fits").string());
    first = environment.log.entries().size();
    run(*session, recorder, [&](QObject* owner) {
        return session->save_as(owner, file, starbench::SaveOptions{}, std::nullopt);
    });
    check_fallback(first, false, false);
    CHECK(identical(starbench::load_image(directory / "m42.fits"), *session->image()));
}

TEST_CASE("layer render: a process that fails on the device is computed on the CPU",
          "[app][session][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(40, 30, 1, 23);
        auto session = environment.session(image, QStringLiteral("/images/m33.fits"));
        session->set_device_source(
            [index] { return ComputeChoice{index, QStringLiteral("device under test")}; });
        StepRecorder recorder(*session);
        const LostDeviceProcess process;

        for (const double offset : {0.1, 0.2}) {
            const std::size_t first = environment.log.entries().size();
            if (offset == 0.1) {
                run(*session, recorder, [&](QObject* owner) {
                    return session->add_adjustment_layer(owner, process, process.with(offset));
                });
            } else {
                const LayerId layer = session->document().active_layer();
                run(*session, recorder, [&](QObject* owner) {
                    return session->set_adjustment_parameters(owner, layer, process.with(offset));
                });
            }
            // The change is made and rendered, on the CPU, with one warning that says why at the
            // first change, and none at the next, which fails for the same reason.
            CHECK(identical(*session->image(), applied(image, process, process.with(offset))));
            const std::vector<QString> warnings =
                entries_from(environment.log, first, LogLevel::warning);
            REQUIRE(warnings.size() == (offset == 0.1 ? 1U : 0U));
            if (offset == 0.1) {
                CHECK(warnings.front().contains(QStringLiteral(
                    "failed on the GPU device device under test: the device was lost, as the "
                    "test asked. They were computed on the CPU instead.")));
            }
            const std::vector<QString> lines = entries_from(environment.log, first, LogLevel::info);
            REQUIRE(lines.size() == 1);
            CHECK(lines.front().endsWith(QStringLiteral(" s on CPU).")));
        }
        CHECK(session->document().history_position() == 2);
    }
    messages.check_none();
}

TEST_CASE("layer render: the history recomputes exactly what it computed with a device chosen",
          "[app][session][history][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        // Room for no image in memory and a folder of the test: older states are recomputed or
        // read back from disk.
        starbench::app::test::TestSettings test(QStringLiteral("layer-device-history"));
        starbench::app::HistoryChoice choice = test.settings.history();
        choice.memory_budget = 1;
        test.settings.set_history(choice);
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(96, 64, 3, 24);
        auto session = environment.session(image);
        session->set_device_source(
            [index] { return ComputeChoice{index, QStringLiteral("device under test")}; });
        StepRecorder recorder(*session);
        const auto& gaussian = starbench::app::test::process("gaussian_blur");
        const auto& compression = starbench::app::test::process("dynamic_range_compression");
        const auto& stretch = starbench::app::test::process("midtone_stretch");
        ParameterSet midtone = stretch.default_parameters();
        midtone.set("midtone", 0.3);

        // What each state showed, by position.
        std::vector<Image> shown{*session->image()};
        const auto step = [&](const std::function<bool(QObject*)>& call) {
            run(*session, recorder, call);
            shown.resize(session->document().history_position());
            shown.push_back(*session->image());
        };
        const auto flatten = [&] {
            const LayerId layer = session->document().active_layer();
            const Image before = *session->image();
            step([&](QObject* owner) { return session->flatten_adjustment_layer(owner, layer); });
            // The picture stays exactly as it was.
            CHECK(identical(*session->image(), before));
        };

        step([&](QObject* owner) {
            return session->apply(owner, stretch, midtone, starbench::app::ComputeDevices::cpu());
        });
        // Bit for bit the CPU's on the device: flattened on the CPU, and recomputed.
        step([&](QObject* owner) {
            return session->add_adjustment_layer(owner, gaussian, blur(1.0));
        });
        flatten();
        const std::size_t recomputable = session->document().history_position();
        // Another result on the device: flattened from the device's composite, and kept.
        step([&](QObject* owner) {
            return session->add_adjustment_layer(owner, compression,
                                                 compression.default_parameters());
        });
        CHECK(last_render(*session).device_layers == 1);
        flatten();
        const std::size_t kept = session->document().history_position();
        step([&](QObject* owner) {
            return session->apply(owner, stretch, midtone, starbench::app::ComputeDevices::cpu());
        });
        test.settings.storage().wait_until_idle();
        CHECK(session->document().state_info(recomputable).location == StateLocation::recomputed);
        CHECK(session->document().state_info(kept).location == StateLocation::disk);

        // Every state comes back as it was shown, the adjustment layers on the device again.
        for (std::size_t position = shown.size(); position-- > 0;) {
            INFO("position " << position);
            if (position != session->document().history_position()) {
                run(*session, recorder,
                    [&](QObject* owner) { return session->move_to(owner, position); });
            }
            CHECK(identical(*session->image(), shown[position]));
            test.settings.storage().wait_until_idle();
        }
        run(*session, recorder,
            [&](QObject* owner) { return session->move_to(owner, shown.size() - 1); });
        CHECK(identical(*session->image(), shown.back()));
    }
    messages.check_none();
}

TEST_CASE("layer render: choosing another device renders nothing and keeps the picture",
          "[app][session][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(64, 48, 3, 25);
        auto session = environment.session(image);
        ComputeChoice chosen{index, QStringLiteral("device under test")};
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        const auto& compression = starbench::app::test::process("dynamic_range_compression");
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, compression,
                                                 compression.default_parameters());
        });
        const LayerId layer = session->document().active_layer();
        REQUIRE(last_render(*session).device_layers == 1);
        const std::shared_ptr<const Image> on_device = session->image();

        // The CPU is chosen: nothing starts, nothing is shown anew.
        QSignalSpy shown(session.get(), &ImageSession::shown_changed);
        chosen = starbench::app::ComputeDevices::cpu();
        QApplication::processEvents();
        CHECK_FALSE(session->busy());
        CHECK(shown.count() == 0);
        CHECK(session->image() == on_device);

        // Changes that leave the adjustment layer as it is reuse its composite from the device.
        run(*session, recorder, [&](QObject* owner) { return session->add_group(owner); });
        CHECK(last_render(*session).processed_layers == 0);
        CHECK(identical(*session->image(), *on_device));
        run(*session, recorder, [&](QObject* owner) {
            return session->select_shape(owner,
                                         starbench::SelectionShape::rectangle(4.0, 4.0, 30.0, 20.0),
                                         0.0, starbench::SelectionCombination::replace);
        });
        CHECK(last_render(*session).processed_layers == 0);
        CHECK(identical(*session->image(), *on_device));

        // Flattening on the CPU takes the device's composite: the picture does not change.
        run(*session, recorder,
            [&](QObject* owner) { return session->flatten_adjustment_layer(owner, layer); });
        CHECK(identical(*session->image(), *on_device));

        // After undo the layer is computed again, now on the CPU.
        run(*session, recorder, [&](QObject* owner) { return session->undo(owner); });
        CHECK(last_render(*session).processed_layers == 1);
        CHECK(last_render(*session).device_layers == 0);
        CHECK(within_tolerance(*session->image(), *on_device,
                               compression.declaration().gpu->tolerance));
    }
    messages.check_none();
}

TEST_CASE("layer render: the main window and its MCP tools render on the Device menu's device",
          "[app][session][gpu][mcp]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        const std::filesystem::path directory =
            starbench::test::fresh_directory("app_layer_device_window");
        starbench::app::test::TestSettings settings(QStringLiteral("layer-device-window"));
        QThreadPool pool;
        starbench::app::MainWindow window(pool, settings.settings, messages.options());
        window.set_confirm_discard(false);
        window.resize(1024, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        const auto file = directory / "image.fits";
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3), file);
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
        ImageSession& session = window.active_image_window()->session();
        window.devices().choose(index);
        CHECK(session.render_device().gpu_index == index);

        starbench::app::MainWindowWorkspace workspace{window, pool};
        starbench::app::McpTools tools{workspace};
        const starbench::app::McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                                               QStringLiteral("2026-07-28")};
        const int id = workspace.images().front().id;
        const auto add_blur = [&] {
            auto result = std::make_shared<std::optional<starbench::app::McpToolResult>>();
            tools.call(QStringLiteral("add_adjustment_layer"),
                       {{QStringLiteral("image"), id},
                        {QStringLiteral("process"), QStringLiteral("gaussian_blur")}},
                       client, [result](starbench::app::McpToolResult value) { *result = value; });
            REQUIRE(wait_until([&] { return result->has_value() && !session.busy(); }));
            REQUIRE_FALSE((*result)->error);
        };
        add_blur();
        CHECK(last_render(session).device_layers == 1);

        // Choosing the CPU renders nothing; the next change renders there.
        QSignalSpy shown(&session, &ImageSession::shown_changed);
        window.devices().choose(std::nullopt);
        QApplication::processEvents();
        CHECK_FALSE(session.busy());
        CHECK(shown.count() == 0);
        add_blur();
        CHECK(last_render(session).processed_layers == 1);
        CHECK(last_render(session).device_layers == 0);
        pool.waitForDone();
    }
    messages.check_none();
}

TEST_CASE("layer render: a Masked Stretch layer renders with the fast variant where its steps do",
          "[app][session][gpu][fast]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const auto& stretch = starbench::app::test::process("masked_stretch");
        const double tolerance = stretch.declaration().fast_gpu->tolerance;
        const ParameterSet parameters = masked(300);
        const Image image = starbench::app::test::linear_image(211, 157, 3, 26);
        ComputeChoice chosen{index, QStringLiteral("device under test")};
        chosen.accuracy = GpuAccuracy::fast;

        // The step on the chosen device, as the Apply button computes it.
        auto stepped = environment.session(image);
        StepRecorder stepped_recorder(*stepped);
        run(*stepped, stepped_recorder,
            [&](QObject* owner) { return stepped->apply(owner, stretch, parameters, chosen); });
        const Image step = *stepped->image();
        // Otherwise the comparisons below prove nothing.
        REQUIRE_FALSE(identical(step, applied(image, stretch, parameters)));

        auto session = environment.session(image, QStringLiteral("/images/m51.fits"));
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        // The layer: the step's bits.
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, stretch, parameters);
        });
        const LayerId layer = session->document().active_layer();
        CHECK(identical(*session->image(), step));
        CHECK(last_render(*session).device_layers == 1);

        // The preview while its window edits the layer, and the change it stores: the same bits.
        const ParameterSet edited = masked(200);
        QObject owner;
        session->show_adjustment_preview(&owner, layer, edited, chosen);
        REQUIRE(wait_until([&] { return session->shown().preview_result; }));
        const Image preview = *session->shown().image;
        session->end_preview(&owner);
        run(*session, recorder, [&](QObject* caller) {
            return session->set_adjustment_parameters(caller, layer, edited);
        });
        const Image shown = *session->image();
        CHECK(identical(shown, preview));
        CHECK(within_tolerance(applied(image, stretch, edited), shown, tolerance));

        // Saving and flattening write what the image shows.
        const std::filesystem::path directory =
            starbench::test::fresh_directory("app_layer_device_fast");
        const QString file = QString::fromStdString((directory / "m51.fits").string());
        run(*session, recorder, [&](QObject* caller) {
            return session->save_as(caller, file, starbench::SaveOptions{}, std::nullopt);
        });
        CHECK(identical(starbench::load_image(directory / "m51.fits"), shown));
        run(*session, recorder,
            [&](QObject* caller) { return session->flatten_adjustment_layer(caller, layer); });
        CHECK(identical(*session->image(), shown));
        run(*session, recorder, [&](QObject* caller) { return session->undo(caller); });
        CHECK(identical(*session->image(), shown));

        // Exact accuracy chosen: the next render computes the layer with the reference, and
        // takes nothing the fast variant computed.
        chosen.accuracy = GpuAccuracy::reference;
        run(*session, recorder, [&](QObject* caller) { return session->add_group(caller); });
        CHECK(last_render(*session).processed_layers == 1);
        CHECK(identical(*session->image(), applied(image, stretch, edited)));
        // The CPU chosen: the reference's composite serves as it is.
        chosen = starbench::app::ComputeDevices::cpu();
        run(*session, recorder, [&](QObject* caller) {
            return session->select_shape(caller,
                                         starbench::SelectionShape::rectangle(4.0, 4.0, 30.0, 20.0),
                                         0.0, starbench::SelectionCombination::replace);
        });
        CHECK(last_render(*session).processed_layers == 0);
        CHECK(identical(*session->image(), applied(image, stretch, edited)));
    }
    messages.check_none();
}

TEST_CASE("layer render: a fast variant that fails leaves the layer to the reference, told once",
          "[app][session][gpu][fast]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(40, 30, 3, 27);
        auto session = environment.session(image, QStringLiteral("/images/m81.fits"));
        ComputeChoice chosen{index, QStringLiteral("device under test")};
        chosen.accuracy = GpuAccuracy::fast;
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        const FailingFastProcess process;

        // Each change renders on the CPU with the reference and says so in its line; the
        // warning comes once, at the first.
        std::size_t first = environment.log.entries().size();
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, process, process.with(0.1));
        });
        const LayerId layer = session->document().active_layer();
        CHECK(identical(*session->image(), applied(image, process, process.with(0.1))));
        std::vector<QString> warnings = entries_from(environment.log, first, LogLevel::warning);
        REQUIRE(warnings.size() == 1);
        CHECK(warnings.front() ==
              QStringLiteral("The layers of m81 failed on the GPU device device under test: the "
                             "device ran out of memory, as the test asked. They were computed on "
                             "the CPU instead."));
        for (const double offset : {0.2, 0.3}) {
            first = environment.log.entries().size();
            run(*session, recorder, [&](QObject* owner) {
                return session->set_adjustment_parameters(owner, layer, process.with(offset));
            });
            CHECK(identical(*session->image(), applied(image, process, process.with(offset))));
            CHECK(entries_from(environment.log, first, LogLevel::warning).empty());
            const std::vector<QString> lines = entries_from(environment.log, first, LogLevel::info);
            REQUIRE(lines.size() == 1);
            CHECK(lines.front().endsWith(QStringLiteral(" s on CPU).")));
        }
        // The preview of the layer being edited, as often as it is asked for: on the CPU, and
        // no warning.
        first = environment.log.entries().size();
        QObject owner;
        for (const double offset : {0.4, 0.5}) {
            const Image expected = applied(image, process, process.with(offset));
            session->show_adjustment_preview(&owner, layer, process.with(offset), chosen);
            REQUIRE(wait_until([&] {
                return !session->preview_busy() && session->shown().preview_result &&
                       identical(*session->shown().image, expected);
            }));
            CHECK_FALSE(session->shown().preview_failed);
        }
        session->end_preview(&owner);
        CHECK(entries_from(environment.log, first, LogLevel::warning).empty());

        // A step on the layer below on the device (Gaussian Blur, the CPU's samples there): done,
        // and its render of the layers on the CPU.
        const auto& gaussian = starbench::app::test::process("gaussian_blur");
        const LayerId base = session->document().layer_at(0).id();
        REQUIRE(session->set_active_layer(&owner, base));
        first = environment.log.entries().size();
        run(*session, recorder,
            [&](QObject* caller) { return session->apply(caller, gaussian, blur(1.5), chosen); });
        CHECK(session->document().history().back().kind == starbench::StepKind::process);
        CHECK(identical(*session->image(),
                        applied(applied(image, gaussian, blur(1.5)), process, process.with(0.3))));
        CHECK(entries_from(environment.log, first, LogLevel::warning).empty());

        // Exact accuracy chosen: the reference runs on the device.
        chosen.accuracy = GpuAccuracy::reference;
        run(*session, recorder, [&](QObject* caller) {
            return session->set_adjustment_parameters(caller, layer, process.with(0.6));
        });
        CHECK(last_render(*session).device_layers == 1);
        CHECK(identical(*session->image(),
                        applied(applied(image, gaussian, blur(1.5)), process, process.with(0.6))));
    }
    messages.check_none();
}

TEST_CASE("layer render: recovery after fast allocation failure", "[app][session][gpu]") {
    const auto index = starbench::test::device_under_test();
    SessionEnvironment environment;
    const auto image = starbench::app::test::linear_image(48, 36, 3, 28);
    ComputeChoice chosen{index, QStringLiteral("device under test"), GpuAccuracy::fast};
    const SwitchingDeviceProcess process;
    process.fail_allocation();
    process.set_failing(true);
    auto session = environment.session(image);
    session->set_render_cache_limit(10000000);
    session->set_device_source([&chosen] { return chosen; });
    StepRecorder recorder(*session);
    run(*session, recorder, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, process, process.with(0.1));
    });
    const auto shown = session->image();
    REQUIRE(identical(*shown, switched(image, 0.1, false)));
    SECTION("preview") {
        QObject editor;
        const auto layer = session->document().active_layer();
        for (bool failing : {true, false}) {
            process.set_failing(failing);
            session->show_adjustment_preview(&editor, layer, process.with(0.2), chosen);
            REQUIRE(wait_until(
                [&] { return !session->preview_busy() && session->shown().preview_result; }));
            CHECK(identical(*session->shown().image, switched(image, 0.2, !failing)));
            session->end_preview(&editor);
        }
    }
    SECTION("save and flatten") {
        process.set_failing(false);
        const auto file = starbench::test::fresh_directory("layer_recovery") / "flat.xisf";
        run(*session, recorder, [&](QObject* owner) {
            return session->save_as(owner, QString::fromStdString(file.string()),
                                    starbench::SaveOptions{}, std::nullopt);
        });
        CHECK(identical(starbench::load_image(file), *shown));
        run(*session, recorder, [&](QObject* owner) { return session->flatten_image(owner); });
        CHECK(identical(*session->image(), *shown));
    }
}

TEST_CASE("preview: a fast process that fell back is computed again", "[app][session][gpu]") {
    const auto index = starbench::test::device_under_test();
    SessionEnvironment environment;
    const auto image = starbench::app::test::linear_image(48, 36, 3, 28);
    const SwitchingDeviceProcess process;
    SECTION("the process leaves the device itself") { process.fail_allocation(); }
    SECTION("the device fails") {}
    auto session = environment.session(image);
    session->set_render_cache_limit(10000000);
    const starbench::app::PreviewChoice chosen{starbench::app::ComputeDevices::cpu(), index};
    QObject editor;
    for (bool failing : {true, false}) {
        process.set_failing(failing);
        session->show_preview(&editor, process, process.with(0.2), chosen);
        REQUIRE(wait_until(
            [&] { return !session->preview_busy() && session->shown().preview_result; }));
        CHECK(identical(*session->shown().image, switched(image, 0.2, !failing)));
        session->end_preview(&editor);
    }
}

TEST_CASE("layer render: a new device choice renders again the images whose layers it changes",
          "[app][session][gpu][fast]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(48, 36, 3, 28);
        ComputeChoice chosen{index, QStringLiteral("device under test"), GpuAccuracy::fast};
        const SwitchingDeviceProcess process;
        const auto& gaussian = starbench::app::test::process("gaussian_blur");

        // An image whose layer has a fast variant, and one whose layer has none.
        auto session = environment.session(image, QStringLiteral("/images/m63.fits"));
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        auto other = environment.session(image, QStringLiteral("/images/m64.fits"));
        other->set_device_source([&chosen] { return chosen; });
        StepRecorder other_recorder(*other);
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, process, process.with(0.1));
        });
        const LayerId layer = session->document().active_layer();
        CHECK(identical(*session->image(), switched(image, 0.1, true)));
        CHECK(session->document().depends_on_accuracy());
        run(*other, other_recorder, [&](QObject* owner) {
            return other->add_adjustment_layer(owner, gaussian, blur(1.5));
        });
        CHECK_FALSE(other->document().depends_on_accuracy());
        const std::shared_ptr<const Image> other_shown = other->image();
        QSignalSpy other_changed(other.get(), &ImageSession::shown_changed);

        // The CPU chosen: the first image renders again at once, with the reference, as a
        // change that is no step; the other is left as it is.
        const std::size_t position = session->document().history_position();
        const std::size_t steps = session->document().history().size();
        std::size_t first = environment.log.entries().size();
        std::size_t results = recorder.results.size();
        chosen = starbench::app::ComputeDevices::cpu();
        session->device_choice_changed();
        other->device_choice_changed();
        CHECK(session->busy());
        CHECK_FALSE(other->busy());
        REQUIRE(wait_until([&] { return recorder.results.size() > results && !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::applied);
        CHECK(identical(*session->image(), switched(image, 0.1, false)));
        CHECK(last_render(*session).processed_layers == 1);
        CHECK(session->document().history_position() == position);
        CHECK(session->document().history().size() == steps);
        std::vector<QString> lines = entries_from(environment.log, first, LogLevel::info);
        REQUIRE(lines.size() == 1);
        CHECK(lines.front().startsWith(
            QStringLiteral("The layers of m63 were rendered again for the chosen device in ")));
        CHECK(lines.front().endsWith(QStringLiteral(" s on CPU.")));
        QApplication::processEvents();
        CHECK(other_changed.count() == 0);
        CHECK(other->image() == other_shown);
        CHECK(other_recorder.results.size() == 1);

        // The same choice again renders nothing.
        results = recorder.results.size();
        session->device_choice_changed();
        QApplication::processEvents();
        CHECK_FALSE(session->busy());
        CHECK(recorder.results.size() == results);

        // The device chosen again while a step runs: the step ends with the choice it started
        // with (the CPU), and the render with the new choice follows; the step is not computed
        // again.
        first = environment.log.entries().size();
        results = recorder.results.size();
        REQUIRE(session->set_adjustment_parameters(&recorder.context, layer, process.with(0.2)));
        chosen = ComputeChoice{index, QStringLiteral("device under test"), GpuAccuracy::fast};
        session->device_choice_changed();
        REQUIRE(session->busy());
        REQUIRE(
            wait_until([&] { return recorder.results.size() > results + 1 && !session->busy(); }));
        CHECK(identical(*session->image(), switched(image, 0.2, true)));
        CHECK(last_render(*session).device_layers == 1);
        CHECK(session->document().history_position() == position + 1);
        lines = entries_from(environment.log, first, LogLevel::info);
        REQUIRE(lines.size() == 2);
        CHECK(lines.front().endsWith(QStringLiteral(" s on CPU).")));
        CHECK(lines.back().endsWith(QStringLiteral(" s on device under test.")));

        // The CPU chosen while a layer is being edited: its window asks for the preview again
        // with the new choice, and the image and the preview both come out with the reference.
        QObject editor;
        session->show_adjustment_preview(&editor, layer, process.with(0.3), chosen);
        REQUIRE(wait_until([&] {
            return !session->preview_busy() && session->shown().preview_result &&
                   identical(*session->shown().image, switched(image, 0.3, true));
        }));
        results = recorder.results.size();
        chosen = starbench::app::ComputeDevices::cpu();
        session->device_choice_changed();
        session->show_adjustment_preview(&editor, layer, process.with(0.3), chosen);
        REQUIRE(wait_until([&] { return recorder.results.size() > results && !session->busy(); }));
        REQUIRE(wait_until([&] {
            return !session->preview_busy() && session->shown().preview_result &&
                   identical(*session->shown().image, switched(image, 0.3, false));
        }));
        session->end_preview(&editor);
        CHECK(identical(*session->image(), switched(image, 0.2, false)));

        // Saving writes what the image shows.
        const std::filesystem::path directory =
            starbench::test::fresh_directory("app_layer_device_choice");
        const QString file = QString::fromStdString((directory / "m63.fits").string());
        run(*session, recorder, [&](QObject* owner) {
            return session->save_as(owner, file, starbench::SaveOptions{}, std::nullopt);
        });
        CHECK(identical(starbench::load_image(directory / "m63.fits"), *session->image()));
        CHECK(entries_from(environment.log, 0, LogLevel::warning).empty());
    }
    messages.check_none();
}

TEST_CASE("layer render: the input of a layer computed with the reference after the device "
          "failed is obtained again",
          "[app][session][gpu][fast]") {
    // What a process window shows of the input of an adjustment layer (LayerInput) where the
    // device fails while the input is computed: the reference's input, held as such, so that
    // the next follow obtains the input again with the fast variants the session asks for.
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(40, 30, 3, 29);
        auto session = environment.session(image, QStringLiteral("/images/m82.fits"));
        ComputeChoice chosen = starbench::app::ComputeDevices::cpu();
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        const SwitchingDeviceProcess process;
        const auto& gaussian = starbench::app::test::process("gaussian_blur");
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, process, process.with(0.1));
        });
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, gaussian, blur(1.5));
        });
        const LayerId top = session->document().active_layer();

        // The device with the fast variants chosen; the render cache holds the composites of the
        // CPU, so the input is computed, and the device fails.
        chosen = ComputeChoice{index, QStringLiteral("device under test"), GpuAccuracy::fast};
        SECTION("memory failure handled inside the process") {
            process.fail_allocation();
            Document copy(image);
            copy.add_adjustment_layer(process, process.with(0.1), "Offset", 1);
            const auto device = environment.devices->device(index);
            starbench::ExecutionContext context;
            context.gpu.device = device.get();
            context.gpu.accuracy = GpuAccuracy::fast;
            process.set_failing(true);
            CHECK(identical(*copy.render(context), switched(image, 0.1, false)));
            process.set_failing(false);
            CHECK(identical(*copy.render(context), switched(image, 0.1, true)));

            const auto& stretch = starbench::app::test::process("statistical_stretch");
            copy.add_adjustment_layer(stretch, stretch.default_parameters(), "Stretch", 2);
            copy.drop_render_cache();
            process.set_failing(true);
            CHECK(starbench::app::render_document(copy, context).measurements.empty());
            process.set_failing(false);
            CHECK_FALSE(starbench::app::render_document(copy, context).measurements.empty());
        }
        SECTION("device failure handled outside the process") {}
        process.set_failing(true);
        starbench::app::LayerInput input(environment.devices);
        input.follow(session.get(), top);
        REQUIRE(wait_until([&] { return !input.fetching(); }));
        REQUIRE(input.image() != nullptr);
        CHECK(identical(*input.image(), switched(image, 0.1, false)));

        // The device works again: the input held is not what the session's render asks for,
        // and is obtained again.
        process.set_failing(false);
        input.follow(session.get(), top);
        CHECK(input.fetching());
        REQUIRE(wait_until([&] { return !input.fetching(); }));
        REQUIRE(input.image() != nullptr);
        CHECK(identical(*input.image(), switched(image, 0.1, true)));
        // Now it is: nothing is obtained again.
        const std::shared_ptr<const Image> held = input.image();
        input.follow(session.get(), top);
        CHECK_FALSE(input.fetching());
        CHECK(input.image() == held);
    }
    messages.check_none();
}

TEST_CASE("layer render: a device that fails again after it has worked is told again",
          "[app][session][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(40, 30, 3, 29);
        auto session = environment.session(image, QStringLiteral("/images/m82.fits"));
        // Exact accuracy: the layer's reference runs on the device.
        const ComputeChoice chosen{index, QStringLiteral("device under test")};
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        const SwitchingDeviceProcess process;

        // Adds the layer or sets its offset; returns how many warnings the change gave.
        std::optional<LayerId> layer;
        const auto change = [&](double offset) {
            const std::size_t first = environment.log.entries().size();
            run(*session, recorder, [&](QObject* owner) {
                return layer
                           ? session->set_adjustment_parameters(owner, *layer, process.with(offset))
                           : session->add_adjustment_layer(owner, process, process.with(offset));
            });
            if (!layer) {
                layer = session->document().active_layer();
            }
            CHECK(identical(*session->image(), switched(image, offset, false)));
            const std::vector<QString> warnings =
                entries_from(environment.log, first, LogLevel::warning);
            for (const QString& warning : warnings) {
                CHECK(warning ==
                      QStringLiteral("The layers of m82 failed on the GPU device device under "
                                     "test: the device ran out of memory, as the test asked. They "
                                     "were computed on the CPU instead."));
            }
            return warnings.size();
        };

        // A failure episode: told at its first render, not at the next.
        process.set_failing(true);
        CHECK(change(0.1) == 1);
        CHECK(change(0.2) == 0);
        CHECK(last_render(*session).device_layers == 0);
        // The device works: the episode ends.
        process.set_failing(false);
        CHECK(change(0.3) == 0);
        CHECK(last_render(*session).device_layers == 1);
        // It fails again: a new episode, told again, once.
        process.set_failing(true);
        CHECK(change(0.4) == 1);
        CHECK(change(0.5) == 0);
        // A render that computes no layer on the device (here: all from the render cache) leaves
        // the episode as it is.
        process.set_failing(false);
        run(*session, recorder, [&](QObject* owner) { return session->add_group(owner); });
        CHECK(last_render(*session).device_layers == 0);
        process.set_failing(true);
        CHECK(change(0.6) == 0);
        // A new choice in the Device menu ends the episode too. The choice asks for the
        // reference as before, so the image renders nothing for it.
        session->device_choice_changed();
        QApplication::processEvents();
        CHECK_FALSE(session->busy());
        CHECK(change(0.7) == 1);
    }
    messages.check_none();
}

TEST_CASE("layer render: a render after a step that fails on the device leaves the layers to the "
          "CPU with exact accuracy",
          "[app][session][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(40, 30, 3, 30);
        auto session = environment.session(image, QStringLiteral("/images/m83.fits"));
        // Exact accuracy: the layer's reference runs on the device.
        const ComputeChoice chosen{index, QStringLiteral("device under test")};
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        const SwitchingDeviceProcess process;
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, process, process.with(0.1));
        });
        CHECK(last_render(*session).device_layers == 1);

        // A step on the layer below, on the device: it is done, and the layer above it renders
        // on the CPU with the reference when the device fails for it, with a warning.
        process.set_failing(true);
        const auto& gaussian = starbench::app::test::process("gaussian_blur");
        QObject owner;
        const LayerId base = session->document().layer_at(0).id();
        REQUIRE(session->set_active_layer(&owner, base));
        const std::size_t first = environment.log.entries().size();
        const StepResult result = run(*session, recorder, [&](QObject* caller) {
            return session->apply(caller, gaussian, blur(1.5), chosen);
        });
        CHECK(result.kind == StepResult::Kind::applied);
        CHECK(session->document().history().back().kind == starbench::StepKind::process);
        CHECK(last_render(*session).device_layers == 0);
        CHECK(identical(*session->image(),
                        switched(applied(image, gaussian, blur(1.5)), 0.1, false)));
        const std::vector<QString> warnings =
            entries_from(environment.log, first, LogLevel::warning);
        REQUIRE(warnings.size() == 1);
        CHECK(warnings.front() ==
              QStringLiteral("The layers of m83 failed on the GPU device device under test: the "
                             "device ran out of memory, as the test asked. They were computed on "
                             "the CPU instead."));

        // A step whose own process fails on the device still fails, as before.
        const std::size_t position = session->document().history_position();
        const std::size_t results = recorder.results.size();
        REQUIRE(session->apply(&owner, process, process.with(0.2), chosen));
        REQUIRE(wait_until([&] { return recorder.results.size() > results && !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::gpu_failed);
        CHECK(session->document().history_position() == position);
    }
    messages.check_none();
}

TEST_CASE("layer render: a copy made while the render for a new device choice runs follows the "
          "choice",
          "[app][session][gpu][fast]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(48, 36, 3, 29);
        ComputeChoice chosen{index, QStringLiteral("device under test"), GpuAccuracy::fast};
        const SwitchingDeviceProcess process;
        auto session = environment.session(image, QStringLiteral("/images/m63.fits"));
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, process, process.with(0.1));
        });
        REQUIRE(identical(*session->image(), switched(image, 0.1, true)));

        // The CPU chosen; the copies are made before the source's render for it has ended, so
        // they take the fast render and hear neither the choice nor that end.
        chosen = starbench::app::ComputeDevices::cpu();
        session->device_choice_changed();
        REQUIRE(session->busy());
        const std::unique_ptr<ImageSession> plain(session->make_copy(QStringLiteral("plain")));
        const std::unique_ptr<ImageSession> with_history(
            session->make_copy(QStringLiteral("with history"), true));
        CHECK(identical(*plain->image(), switched(image, 0.1, true)));
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(identical(*session->image(), switched(image, 0.1, false)));
        // Each copy renders again by itself, with the choice: it shows what saving writes.
        for (ImageSession* copy : {plain.get(), with_history.get()}) {
            CAPTURE(copy->name().toStdString());
            REQUIRE(wait_until([&] {
                return !copy->busy() && identical(*copy->image(), switched(image, 0.1, false));
            }));
            CHECK(copy->document().history().size() ==
                  (copy == plain.get() ? 0U : session->document().history().size()));
        }
    }
    messages.check_none();
}

TEST_CASE("layer render: a change of a layer waits for the device memory other runs hold",
          "[app][session][gpu][reservation]") {
    // The settings of an adjustment layer of Dynamic Range Compression change while its window
    // previews them on the device, and the change is stored while another run of the program
    // (a preview, here stood in for by a reservation of the test) holds the device's memory: the
    // step waits for it rather than computing on the processor, says so, and its line names the
    // device. Where the memory would not hold even one run, the step computes on the processor
    // and its line says so.
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::GpuMemoryAllowance;
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Image image = starbench::app::test::linear_image(400, 300, 3, 27);
        auto session = environment.session(image, QStringLiteral("/images/m33.fits"));
        const ComputeChoice chosen{index, QStringLiteral("device under test")};
        session->set_device_source([&chosen] { return chosen; });
        StepRecorder recorder(*session);
        std::vector<QString> step_texts;
        QObject::connect(
            session.get(), &ImageSession::step_text_changed, &recorder.context,
            [&](QObject* /*owner*/, const QString& text) { step_texts.push_back(text); });
        const auto& compression = starbench::app::test::process("dynamic_range_compression");
        const double tolerance = compression.declaration().gpu->tolerance;
        const auto with_amount = [&](double amount) {
            ParameterSet parameters = compression.default_parameters();
            parameters.set("amount", amount);
            return parameters;
        };
        run(*session, recorder, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, compression, with_amount(1.0));
        });
        const LayerId layer = session->document().active_layer();
        REQUIRE(last_render(*session).device_layers == 1);

        const std::shared_ptr<starbench::GpuDevice> device = environment.devices->device(index);
        const std::uint64_t memory = device->info().device_local_memory;
        // 400 x 300 RGB pixels: the whole image on the device takes about 9.6 MB, one plane after
        // the other 3.84 MB. 12 MB hold one run; 3 MB hold none.
        const auto allow = [&](std::uint64_t bytes) {
            fix_gpu_memory_allowance(
                *device, GpuMemoryAllowance{
                             .bytes = bytes, .device_memory = memory, .free = bytes, .held = 0});
        };
        QObject editor;
        const auto preview = [&](double amount) {
            session->show_adjustment_preview(&editor, layer, with_amount(amount - 0.1), chosen);
            session->show_adjustment_preview(&editor, layer, with_amount(amount), chosen);
        };
        const auto ended = [&](double amount) {
            session->end_preview(&editor);
            REQUIRE(wait_until([&] { return !session->preview_busy(); }));
            CHECK(within_tolerance(applied(image, compression, with_amount(amount)),
                                   *session->image(), tolerance));
        };

        allow(12'000'000);
        preview(0.8);
        std::size_t first = environment.log.entries().size();
        {
            starbench::ExecutionContext other;
            other.gpu.device = device.get();
            auto held = starbench::detail::reserve_gpu_memory(other, 12'000'000, 12'000'000);
            REQUIRE(held.granted());
            QObject owner;
            const std::size_t before = recorder.results.size();
            REQUIRE(session->set_adjustment_parameters(&owner, layer, with_amount(0.8)));
            // The text of the change names the step and what it waits for.
            REQUIRE(wait_until([&] {
                return !step_texts.empty() &&
                       step_texts.back().endsWith(
                           QStringLiteral(": waiting for memory of the GPU device device under "
                                          "test, which other runs of this program hold"));
            }));
            held.release();
            REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
            const StepResult& result = recorder.results.back();
            REQUIRE(result.kind == StepResult::Kind::applied);
            CHECK(result.message.contains(QStringLiteral("for memory of the GPU device")));
        }
        ended(0.8);
        std::vector<QString> lines = entries_from(environment.log, first, LogLevel::info);
        REQUIRE_FALSE(lines.empty());
        CHECK(lines.back().contains(QStringLiteral(" s on device under test")));
        CHECK(entries_from(environment.log, first, LogLevel::warning).empty());
        CHECK(last_render(*session).device_layers == 1);

        allow(3'000'000);
        preview(0.6);
        first = environment.log.entries().size();
        run(*session, recorder, [&](QObject* caller) {
            return session->set_adjustment_parameters(caller, layer, with_amount(0.6));
        });
        ended(0.6);
        lines = entries_from(environment.log, first, LogLevel::info);
        REQUIRE_FALSE(lines.empty());
        CHECK(lines.back().contains(QStringLiteral(" s on CPU")));
        const std::vector<QString> warnings =
            entries_from(environment.log, first, LogLevel::warning);
        REQUIRE(warnings.size() == 1);
        CHECK(warnings.front().contains(QStringLiteral("ran on the processor")));
        CHECK(last_render(*session).processed_layers == 1);
        CHECK(last_render(*session).device_layers == 0);
        fix_gpu_memory_allowance(*device, std::nullopt);
    }
    messages.check_none();
}
