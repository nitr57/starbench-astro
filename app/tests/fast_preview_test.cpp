// SPDX-License-Identifier: GPL-3.0-or-later

// Previews with the fast GPU variant of a process (GpuAccuracy::fast): which previews use it, that
// they agree with the step within the declared tolerance, that a fast result never ends up in the
// document or its history, and the fallback to the step's computation when the variant fails. A
// process whose fast variant may be kept (Masked Stretch): its preview and its step on the chosen
// device give the same bits, which the history keeps, also with the processor chosen afterwards.

#include "app_test_support.h"
#include "compute_devices.h"
#include "image_session.h"
#include "log.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QObject>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

using starbench::GpuAccuracy;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::app::ComputeChoice;
using starbench::app::ComputeDevices;
using starbench::app::ImageSession;
using starbench::app::LogEntry;
using starbench::app::PreviewChoice;
using starbench::app::StepResult;
using starbench::app::test::image_after;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

struct StepRecorder {
    explicit StepRecorder(ImageSession& session) {
        QObject::connect(
            &session, &ImageSession::step_finished, &context,
            [this](QObject* /*owner*/, const StepResult& result) { results.push_back(result); });
    }
    QObject context;
    std::vector<StepResult> results;
};

/// Runs a step of the session (apply, undo or redo, as start does) and waits for its end.
template <typename Start> void run_step(StepRecorder& recorder, Start start) {
    const std::size_t before = recorder.results.size();
    REQUIRE(start());
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    REQUIRE(recorder.results.back().kind != StepResult::Kind::failed);
}

/// The parameters of the previews below: settings whose fast result differs from the
/// reference's in some samples.
ParameterSet parameters_for(const Process& process) {
    ParameterSet parameters = process.default_parameters();
    if (process.declaration().identifier == "gaussian_blur") {
        parameters.set("radius", 4.0);
    }
    if (process.declaration().identifier == "masked_stretch") {
        parameters.set("steps", std::int64_t{300});
        parameters.set("background_ceiling", 0.3);
    }
    return parameters;
}

} // namespace

TEST_CASE("fast preview: the processes and devices a preview uses", "[app][fast_preview]") {
    ComputeDevices devices;
    const Process& blur = starbench::app::test::process("gaussian_blur");
    const Process& noise = starbench::app::test::process("wavelet_noise_reduction");
    const Process& balance = starbench::app::test::process("colour_balance");
    const Process& stretch = starbench::app::test::process("midtone_stretch");

    // With the CPU chosen: the neighbourhood filters on the device of the automatic choice if it
    // is a real GPU, the pointwise processes on the CPU, and steps on the CPU.
    const std::optional<std::size_t> automatic = devices.preview_device();
    if (automatic) {
        const auto kind = devices.devices().devices[*automatic].kind;
        CHECK((kind == starbench::GpuDeviceKind::discrete ||
               kind == starbench::GpuDeviceKind::integrated));
    }
    CHECK_FALSE(devices.preview(blur).device.gpu_index);
    CHECK(devices.preview(blur).fast_gpu_index == automatic);
    CHECK(devices.preview(noise).fast_gpu_index == automatic);
    CHECK_FALSE(devices.preview(balance).fast_gpu_index);
    CHECK_FALSE(devices.preview(stretch).fast_gpu_index);
    // A variant that may be kept runs only where the step runs: here on the CPU, exactly.
    const Process& masked = starbench::app::test::process("masked_stretch");
    CHECK_FALSE(devices.preview(masked).fast_gpu_index);
    CHECK(step_accuracy(masked, devices.current()) == GpuAccuracy::reference);

    // With a GPU device chosen: every fast variant on it; processes without one as the step.
    devices.choose(0);
    CHECK(devices.preview(blur).device.gpu_index == std::optional<std::size_t>(0));
    CHECK(devices.preview(blur).fast_gpu_index == std::optional<std::size_t>(0));
    CHECK(devices.preview(balance).fast_gpu_index == std::optional<std::size_t>(0));
    CHECK_FALSE(devices.preview(stretch).fast_gpu_index);
    CHECK(devices.preview(masked).fast_gpu_index == std::optional<std::size_t>(0));
    // Steps: the fast variant only for a process whose declaration lets a step keep it, and only
    // for a choice that asks for it (the windows' choice does; an agent's only when asked).
    CHECK(step_accuracy(masked, devices.current()) == GpuAccuracy::fast);
    CHECK(step_accuracy(blur, devices.current()) == GpuAccuracy::reference);
    CHECK(step_accuracy(stretch, devices.current()) == GpuAccuracy::reference);
    ComputeChoice exact = devices.current();
    exact.accuracy = GpuAccuracy::reference;
    CHECK(step_accuracy(masked, exact) == GpuAccuracy::reference);
    ComputeChoice cpu = ComputeDevices::cpu();
    cpu.accuracy = GpuAccuracy::fast;
    CHECK(step_accuracy(masked, cpu) == GpuAccuracy::reference);
}

TEST_CASE("fast preview: a fast result never ends up in the document or its history",
          "[app][fast_preview][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        for (const char* identifier : {"gaussian_blur", "wavelet_noise_reduction"}) {
            const Process& process = starbench::app::test::process(identifier);
            INFO("process " << identifier << " on device " << index);
            const ParameterSet parameters = parameters_for(process);
            const Image image = starbench::app::test::linear_image(211, 157, 3, 11);
            const Image reference = image_after(image, process, parameters);
            auto session = environment.session(image);
            StepRecorder recorder(*session);
            QObject owner;

            // Steps on the device with the reference, previews with the fast variant.
            const ComputeChoice device{index, QStringLiteral("device under test")};
            const PreviewChoice choice(device, index);
            session->show_preview(&owner, process, parameters, choice);
            REQUIRE(wait_until([&] { return session->shown().preview_result; }));
            const Image preview = *session->shown().image;
            const double tolerance = process.declaration().fast_gpu->tolerance;
            CHECK(starbench::app::test::within_tolerance(reference, preview, tolerance));
            // Otherwise the test below proves nothing.
            REQUIRE_FALSE(identical(reference, preview));
            // The document is not touched by a preview.
            CHECK(session->document().history().empty());
            CHECK(identical(*session->image(), image));

            // Applying computes the step again with the reference, while the preview is on.
            run_step(recorder, [&] { return session->apply(&owner, process, parameters, device); });
            CHECK(identical(*session->image(), reference));
            CHECK(session->document().history().size() == 1);
            CHECK(session->document().history_position() == 1);

            // Undo and redo restore the states of the history: the image and the reference.
            session->end_preview(&owner);
            run_step(recorder, [&] { return session->undo(&owner); });
            CHECK(identical(*session->image(), image));
            run_step(recorder, [&] { return session->redo(&owner); });
            CHECK(identical(*session->image(), reference));
        }
    }
    messages.check_none();
}

TEST_CASE("fast preview: a variant that may be kept gives the preview's bits to the step and the "
          "history",
          "[app][fast_preview][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const Process& process = starbench::app::test::process("masked_stretch");
        const ParameterSet parameters = parameters_for(process);
        const Image image = starbench::app::test::linear_image(211, 157, 3, 11);
        const Image reference = image_after(image, process, parameters);
        auto session = environment.session(image);
        StepRecorder recorder(*session);
        QObject owner;
        ComputeChoice device{index, QStringLiteral("device under test")};
        device.accuracy = GpuAccuracy::fast;

        const PreviewChoice choice(device, index);
        session->show_preview(&owner, process, parameters, choice);
        REQUIRE(wait_until([&] { return session->shown().preview_result; }));
        const Image preview = *session->shown().image;
        CHECK(starbench::app::test::within_tolerance(reference, preview,
                                                     process.declaration().fast_gpu->tolerance));
        // Otherwise the test below proves nothing.
        REQUIRE_FALSE(identical(reference, preview));

        // The step on the same device with the same settings: the preview's bits.
        run_step(recorder, [&] { return session->apply(&owner, process, parameters, device); });
        CHECK(identical(*session->image(), preview));
        CHECK(session->document().history().size() == 1);
        // The console says how it was computed, with the figure of the bound.
        const auto& entries = environment.log.entries();
        CHECK(std::any_of(entries.begin(), entries.end(), [](const LogEntry& entry) {
            return entry.text.contains(
                       QStringLiteral("computed on the GPU in 32-bit floating point")) &&
                   entry.text.contains(QStringLiteral("0.0001"));
        }));
        session->end_preview(&owner);

        // Undo and redo give the kept bits back, with the processor chosen meanwhile.
        session->set_device_source([] { return ComputeDevices::cpu(); });
        run_step(recorder, [&] { return session->undo(&owner); });
        CHECK(identical(*session->image(), image));
        run_step(recorder, [&] { return session->redo(&owner); });
        CHECK(identical(*session->image(), preview));

        // The same step with a choice that does not ask for the fast variant: the CPU's result.
        run_step(recorder, [&] { return session->undo(&owner); });
        ComputeChoice exact = device;
        exact.accuracy = GpuAccuracy::reference;
        run_step(recorder, [&] { return session->apply(&owner, process, parameters, exact); });
        CHECK(identical(*session->image(), reference));
    }
    messages.check_none();
}

TEST_CASE("fast preview: a failing fast variant falls back to the step's computation",
          "[app][fast_preview]") {
    SessionEnvironment environment;
    const Process& process = starbench::app::test::process("gaussian_blur");
    const ParameterSet parameters = parameters_for(process);
    const Image image = starbench::app::test::linear_image(97, 61, 3, 5);
    auto session = environment.session(image);
    QObject owner;
    // A device that does not exist: opening it fails with a GpuError, also in a build without
    // GPU support; the preview is then computed on the CPU exactly as the step.
    const PreviewChoice choice(ComputeDevices::cpu(), 9999);
    session->show_preview(&owner, process, parameters, choice);
    REQUIRE(wait_until([&] { return session->shown().preview_result; }));
    CHECK_FALSE(session->shown().preview_failed);
    CHECK(identical(*session->shown().image, image_after(image, process, parameters)));
}
