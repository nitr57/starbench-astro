// SPDX-License-Identifier: GPL-3.0-or-later

// The image session: previews computed exactly as the step, latest-wins cancellation, a preview
// paused by a step, steps that replace the image or leave it unchanged, GPU devices, saving, and
// the document's history with undo, redo and the modified state.

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/flux_scale.h>

#include "app_test_support.h"
#include "file_io.h"
#include "image_session.h"
#include "log.h"
#include "test_support.h"

#include <starbench/background_model_check.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QDir>
#include <QObject>
#include <QSettings>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>

#include <algorithm>
#include <any>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::app::Failure;
using starbench::app::ImageSession;
using starbench::app::StepResult;
using starbench::app::test::applied;
using starbench::app::test::image_after;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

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

} // namespace

TEST_CASE("session: a preview is the result of the step, bit for bit", "[app][session]") {
    SessionEnvironment environment;
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        for (const starbench::Process* process : starbench::test::builtin_processes()) {
            INFO("process " << process->declaration().identifier << ", channels " << channels);
            const Image image = starbench::app::test::linear_image(97, 61, channels, 4);
            auto session = environment.session(image);
            QObject owner;
            const ParameterSet parameters = starbench::test::defaults_without_catalogue(*process);
            if (process->check_for(parameters, {image.width(), image.height(), channels})) {
                // It refuses an image of this size (Broadband Star Colour and Dual-Band
                // Separation a grey one; their windows say why).
                continue;
            }
            session->show_preview(&owner, *process, parameters, cpu());
            CHECK(session->shown().preview);
            CHECK_FALSE(session->shown().preview_result);
            REQUIRE(wait_until([&] { return session->shown().preview_result; }));
            const ImageSession::Shown shown = session->shown();
            CHECK(identical(*shown.image, image_after(image, *process, parameters)));
            // The preview of a process that makes a selection shows the selection.
            const bool selects = process->declaration().makes_selection;
            CHECK(shown.selection_preview == selects);
            if (selects) {
                REQUIRE(shown.selection.weights != nullptr);
                CHECK(identical(*shown.selection.weights, applied(image, *process, parameters)));
            } else {
                CHECK(shown.selection.weights == nullptr);
            }
            REQUIRE(shown.statistics != nullptr);
            CHECK(shown.statistics->size() == channels);
            // The image itself is unchanged.
            CHECK(identical(*session->image(), image));
            CHECK_FALSE(session->modified());
            session->end_preview(&owner);
            CHECK_FALSE(session->shown().preview);
            CHECK(session->shown().image == session->image());
        }
    }
}

TEST_CASE("session: under rapid changes the latest preview request wins", "[app][session]") {
    SessionEnvironment environment;
    const auto& process = starbench::app::test::process("midtone_stretch");
    // Large enough that a computation is still running when the next request comes.
    const Image image = starbench::app::test::linear_image(1500, 1000, 3, 7);
    auto session = environment.session(image);
    QObject owner;

    std::vector<double> midtones;
    std::size_t latest = 0;
    struct Seen {
        std::shared_ptr<const Image> image;
        std::size_t latest_request;
    };
    std::vector<Seen> seen;
    QObject context;
    QObject::connect(session.get(), &ImageSession::shown_changed, &context, [&] {
        const ImageSession::Shown shown = session->shown();
        if (shown.preview_result) {
            seen.push_back(Seen{shown.image, latest});
        }
    });
    QSignalSpy busy(session.get(), &ImageSession::preview_busy_changed);

    for (int round = 0; round < 40; ++round) {
        midtones.push_back(0.01 + 0.02 * round);
        latest = midtones.size() - 1;
        ParameterSet parameters = process.default_parameters();
        parameters.set("midtone", midtones.back());
        session->show_preview(&owner, process, parameters, cpu());
        // Now and then the event loop runs, as it does between slider moves.
        if (round % 5 == 4) {
            QApplication::processEvents();
        }
    }
    REQUIRE(wait_until([&] { return !session->preview_busy(); }));
    REQUIRE_FALSE(seen.empty());

    // Every result that was shown belongs to the request that was the latest when it arrived;
    // the last one shown is that of the last request.
    for (const Seen& result : seen) {
        ParameterSet parameters = process.default_parameters();
        parameters.set("midtone", midtones[result.latest_request]);
        CHECK(identical(*result.image, applied(image, process, parameters)));
    }
    CHECK(seen.back().latest_request == midtones.size() - 1);
    CHECK(session->shown().image == seen.back().image);
    // Far fewer results than requests were computed to the end.
    CHECK(seen.size() < midtones.size() / 2);
    CHECK(busy.count() >= 2);
}

namespace {

/// Adds "offset" to every sample. With "hold" it first waits until the test opens the gate, or
/// until the run is cancelled; with "fail" it then fails. Records the offsets of the runs it
/// started, in their order.
class GatedProcess final : public starbench::Process {
  public:
    GatedProcess() : Process(make_declaration()) {}

    [[nodiscard]] ParameterSet with(double offset, bool hold, bool fail = false) const {
        ParameterSet parameters = default_parameters();
        parameters.set("offset", offset);
        parameters.set("hold", hold);
        parameters.set("fail", fail);
        return parameters;
    }

    void open() {
        {
            const std::lock_guard lock(mutex_);
            open_ = true;
        }
        changed_.notify_all();
    }

    [[nodiscard]] std::vector<double> started() const {
        const std::lock_guard lock(mutex_);
        return started_;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& context) const override {
        {
            std::unique_lock lock(mutex_);
            started_.push_back(parameters.real("offset"));
            if (parameters.boolean("hold")) {
                // The flag of cancellation has no signal of its own: looked at now and then.
                while (!open_) {
                    if (context.cancel_requested()) {
                        throw starbench::ProcessCancelled();
                    }
                    changed_.wait_for(lock, std::chrono::milliseconds(5));
                }
            }
        }
        if (parameters.boolean("fail")) {
            throw starbench::ProcessError("Test Gated: failing as the test asked");
        }
        Image output(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto offset = static_cast<float>(parameters.real("offset"));
        const auto in = input.samples();
        const auto out = output.samples();
        for (std::size_t i = 0; i < in.size(); ++i) {
            out[i] = in[i] + offset;
        }
        return output;
    }

  private:
    static starbench::ProcessDeclaration make_declaration() {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = "test_gated";
        declaration.label = "Test Gated";
        declaration.summary = "Adds a number to every sample once the test lets it.";
        declaration.description = "A process for the tests of a preview paused by a step.";
        const auto flag = [](const char* identifier, const char* label) {
            return starbench::ParameterDeclaration{
                .identifier = identifier,
                .label = label,
                .help = "For the test.",
                .kind = starbench::BooleanParameter{.default_value = false},
                .advanced = false};
        };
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
            flag("hold", "Hold"),
            flag("fail", "Fail"),
        };
        return declaration;
    }

    mutable std::mutex mutex_;
    mutable std::condition_variable changed_;
    bool open_ = false;
    mutable std::vector<double> started_;
};

} // namespace

TEST_CASE("session: a preview asked for while a step has paused it computes once afterwards",
          "[app][session]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(40, 30, 3, 5);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    GatedProcess process;
    QObject owner;
    QObject stepper;
    // The exact pass of a preview runs when a step starts: the step stops it, to have the
    // memory it holds.
    session->show_preview(&owner, process, process.with(0.2, true), cpu());
    REQUIRE(wait_until([&] { return process.started().size() == 1; }));
    REQUIRE(session->apply(&stepper, process, process.with(0.5, true, true), cpu()));
    REQUIRE(wait_until([&] { return process.started().size() == 2; }));

    // Asked for twice while the step runs: once the stopped pass has ended, nothing computes
    // until the step has ended.
    session->show_preview(&owner, process, process.with(0.3, true), cpu());
    session->show_preview(&owner, process, process.with(0.4, true), cpu());
    CHECK(wait_until([&] { return !session->preview_busy(); }, std::chrono::seconds(10)));
    CHECK(process.started() == std::vector<double>{0.2, 0.5});
    CHECK(session->busy());

    // The step fails and leaves the image as it was; the latest request computes, once.
    process.open();
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    CHECK(recorder.results.front().kind == StepResult::Kind::failed);
    REQUIRE(wait_until([&] {
        return session->shown().preview_result && !session->preview_busy() && !session->busy();
    }));
    CHECK(process.started() == std::vector<double>{0.2, 0.5, 0.4});
    CHECK(identical(*session->shown().image, applied(image, process, process.with(0.4, false))));
}

TEST_CASE("session: applying replaces the image and logs the step", "[app][session]") {
    SessionEnvironment environment;
    const auto& process = starbench::app::test::process("midtone_stretch");
    const Image image = starbench::app::test::linear_image(120, 80, 3);
    auto session = environment.session(image, QStringLiteral("/images/m42.fits"));
    StepRecorder recorder(*session);
    QSignalSpy modified(session.get(), &ImageSession::modified_changed);
    QObject owner;
    ParameterSet parameters = process.default_parameters();
    parameters.set("midtone", 0.05);
    parameters.set("black_point", 0.001);

    // A preview ends when the step replaces the image.
    session->show_preview(&owner, process, parameters, cpu());
    REQUIRE(session->apply(&owner, process, parameters, cpu()));
    CHECK(session->busy());
    CHECK(session->busy_text() == QStringLiteral("Histogram Stretch is running on CPU"));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    const StepResult& result = recorder.results.front();
    CHECK(result.kind == StepResult::Kind::applied);
    CHECK(identical(*session->image(), applied(image, process, parameters)));
    CHECK(session->modified());
    CHECK(modified.count() == 1);
    CHECK_FALSE(session->shown().preview);
    CHECK(session->preview_owner() == nullptr);
    const QString logged = environment.log.entries().back().text;
    CHECK(logged.startsWith(QStringLiteral("Histogram Stretch applied to m42 on CPU in ")));
    CHECK(logged.contains(QStringLiteral("black_point=0.001, midtone=0.05, white_point=1")));
}

TEST_CASE("session: what a process measured is logged as information, not as a warning",
          "[app][session]") {
    SessionEnvironment environment;
    const auto& process = starbench::app::test::process("masked_stretch");
    const Image image = starbench::app::test::linear_image(120, 80, 3);
    auto session = environment.session(image, QStringLiteral("/images/m42.fits"));
    StepRecorder recorder(*session);
    QObject owner;
    ParameterSet parameters = process.default_parameters();
    parameters.set("background_ceiling", 1.0);
    session->show_preview(&owner, process, parameters, cpu());
    REQUIRE(wait_until([&] { return !session->preview_busy(); }));
    REQUIRE(session->shown().preview_result);
    const auto preview = session->shown().image;
    REQUIRE(session->apply(&owner, process, parameters, cpu()));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    REQUIRE(recorder.results.front().kind == StepResult::Kind::applied);
    REQUIRE(!environment.log.entries().empty());
    CHECK(session->image() == preview);
    const auto measured = environment.log.entries().back();
    CHECK(measured.level == starbench::app::LogLevel::info);
    CHECK(measured.text.startsWith(QStringLiteral("Masked Stretch: black point ")));
    CHECK(measured.text.contains(QStringLiteral("midtone")));

    // Applied to the stretched image with a lower target, it leaves it as it is: that is a
    // warning.
    recorder.results.clear();
    parameters.set("background_target", 0.05);
    REQUIRE(session->apply(&owner, process, parameters, cpu()));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    CHECK(environment.log.entries().back().level == starbench::app::LogLevel::warning);
    CHECK(environment.log.entries().back().text.contains(QStringLiteral("left as it is")));
}

TEST_CASE("session: a step that makes the flux calibration wrong removes it with a warning",
          "[app][session]") {
    SessionEnvironment environment;
    Image image = starbench::app::test::linear_image(120, 80, 3);
    starbench::FluxScale scale;
    scale.channels.resize(3);
    for (starbench::FluxChannelScale& channel : scale.channels) {
        channel.zero_point = 22.0;
        channel.zero_point_error = 0.02;
        channel.pivot_wavelength = 600.0;
        channel.passband = "invented";
    }
    scale.pixel_scale = 1.5;
    scale.catalogue = "invented";
    starbench::write_flux_scale(image.metadata(), scale);
    auto session = environment.session(image, QStringLiteral("/images/m42.fits"));
    StepRecorder recorder(*session);
    QObject owner;
    const auto warnings = [&] {
        QStringList found;
        for (const auto& entry : environment.log.entries()) {
            if (entry.level == starbench::app::LogLevel::warning) {
                found << entry.text;
            }
        }
        return found;
    };
    const auto run = [&](const std::function<bool()>& start) {
        recorder.results.clear();
        REQUIRE(start());
        REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
        REQUIRE(recorder.results.front().kind == StepResult::Kind::applied);
    };

    // A blur keeps what a sample unit stands for: nothing is removed and nothing said.
    const auto& blur = starbench::app::test::process("gaussian_blur");
    run([&] { return session->apply(&owner, blur, blur.default_parameters(), cpu()); });
    CHECK(starbench::holds_flux_scale(session->document().metadata()));
    CHECK(warnings().isEmpty());

    // An adjustment layer of a stretch puts the stretch between the samples and what is shown.
    const auto& stretch = starbench::app::test::process("midtone_stretch");
    run([&] {
        return session->add_adjustment_layer(&owner, stretch, stretch.default_parameters());
    });
    CHECK_FALSE(starbench::holds_flux_scale(session->document().metadata()));
    REQUIRE(warnings().size() == 1);
    CHECK(warnings().front() ==
          QString::fromStdString(starbench::flux_scale_removed_message("Histogram Stretch")));

    // Undone, the calibration is back; a stretch applied to the pixels removes it the same way.
    recorder.results.clear();
    REQUIRE(session->undo(&owner));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    CHECK(starbench::holds_flux_scale(session->document().metadata()));
    session->show_preview(&owner, stretch, stretch.default_parameters(), cpu());
    REQUIRE(wait_until([&] { return !session->preview_busy(); }));
    REQUIRE(session->shown().preview_result);
    CHECK(warnings().size() == 1);
    const auto preview = session->shown().image;
    run([&] { return session->apply(&owner, stretch, stretch.default_parameters(), cpu()); });
    CHECK(session->image() == preview);
    CHECK_FALSE(starbench::holds_flux_scale(session->document().metadata()));
    CHECK(warnings().size() == 2);
    CHECK(warnings().back() == warnings().front());

    // An edit of the header that changes a part of the calibration is made, with a warning.
    recorder.results.clear();
    REQUIRE(session->undo(&owner));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    const auto& editor = starbench::app::test::process("image_header");
    ParameterSet edits = editor.default_parameters();
    edits.set("edits", std::string("set FLUXPSCL = 2.0"));
    run([&] { return session->apply(&owner, editor, edits, cpu()); });
    REQUIRE(warnings().size() == 3);
    CHECK(warnings().back().contains(QStringLiteral("(FLUXPSCL)")));
}

TEST_CASE("session: a new adjustment layer takes the selection as its mask", "[app][session]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(24, 16, 1));
    StepRecorder recorder(*session);
    QObject owner;
    const auto run = [&](const std::function<bool()>& start) {
        recorder.results.clear();
        REQUIRE(start());
        REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
        REQUIRE(recorder.results.front().kind == StepResult::Kind::applied);
    };
    auto weights = std::make_shared<starbench::Image>(24, 16, 1);
    for (std::size_t i = 0; i < weights->sample_count(); ++i) {
        weights->samples()[i] = i % 24 < 12 ? 1.0F : 0.25F;
    }
    run([&] {
        return session->set_selection_from_image(&owner, weights, QStringLiteral("Weights"));
    });
    REQUIRE(session->document().selection());
    const auto& invert = starbench::app::test::process("invert");
    const std::size_t steps = session->document().history().size();
    run([&] { return session->add_adjustment_layer(&owner, invert, invert.default_parameters()); });
    const auto& document = session->document();
    CHECK(document.history().size() == steps + 1);
    CHECK_FALSE(document.selection());
    REQUIRE(document.layer(document.active_layer()).mask());
    CHECK(starbench::test::identical(*document.layer(document.active_layer()).mask(), *weights));
    // The next one finds no selection.
    run([&] { return session->add_adjustment_layer(&owner, invert, invert.default_parameters()); });
    CHECK_FALSE(session->document().layer(session->document().active_layer()).mask());
}

TEST_CASE("session: the findings of a step are those of its process, not of the layers above",
          "[app][session][gradient_removal]") {
    SessionEnvironment environment;
    QObject owner;
    const auto& removal = starbench::app::test::process("gradient_removal");
    const auto& stretch = starbench::app::test::process("statistical_stretch");
    const auto& invert = starbench::app::test::process("invert");
    const auto model_findings = [](const StepResult& result) {
        const auto* found =
            std::any_cast<std::shared_ptr<const starbench::GradientRemovalFindings>>(
                &result.findings);
        return found != nullptr ? *found : nullptr;
    };
    // Steps on the pixel layer below an adjustment layer of the process given, which renders
    // after each step.
    const auto below = [&](const starbench::Process& above, const starbench::Process& step) {
        auto session = environment.session(starbench::app::test::filled_nebula_image());
        StepRecorder recorder(*session);
        REQUIRE(session->add_adjustment_layer(&owner, above, above.default_parameters()));
        REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
        REQUIRE(recorder.results.front().kind == StepResult::Kind::applied);
        REQUIRE(session->set_active_layer(&owner, session->document().layer_ids().front()));
        recorder.results.clear();
        REQUIRE(session->apply(&owner, step, step.default_parameters(), cpu()));
        REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
        REQUIRE(recorder.results.front().kind == StepResult::Kind::applied);
        return recorder.results.front();
    };
    // Gradient Removal below a stretch layer: its own check, not what the stretch measured.
    const auto model = model_findings(below(stretch, removal));
    REQUIRE(model != nullptr);
    CHECK(model->channels.front().warned);
    // Another process below a layer of Gradient Removal: not the layer's check.
    const StepResult inverted = below(removal, invert);
    CHECK(model_findings(inverted) == nullptr);
    CHECK_FALSE(inverted.findings.has_value());
}

TEST_CASE("session: a failed step leaves the image unchanged", "[app][session]") {
    SessionEnvironment environment;
    // auto_stretch refuses an image whose background is 0.
    auto session = environment.session(Image(50, 40, 1));
    const auto before = session->image();
    StepRecorder recorder(*session);
    QObject owner;
    const auto& process = starbench::app::test::process("auto_stretch");
    REQUIRE(session->apply(&owner, process, process.default_parameters(), cpu()));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    CHECK(recorder.results.front().kind == StepResult::Kind::failed);
    CHECK(recorder.results.front().message.contains(QStringLiteral("at or below 0")));
    CHECK(session->image() == before);
    CHECK_FALSE(session->modified());
    CHECK(environment.log.entries().back().level == starbench::app::LogLevel::error);

    // A preview that fails says so and shows the image.
    QSignalSpy failed(session.get(), &ImageSession::preview_failed);
    session->show_preview(&owner, process, process.default_parameters(), cpu());
    REQUIRE(wait_until([&] { return failed.count() == 1; }));
    CHECK(session->shown().image == before);
    CHECK_FALSE(session->shown().preview_result);
}

TEST_CASE("session: a cancelled step leaves the image unchanged", "[app][session]") {
    SessionEnvironment environment;
    // Large enough that the step is still running when it is cancelled.
    auto session = environment.session(starbench::app::test::linear_image(4000, 3000, 3));
    const auto before = session->image();
    StepRecorder recorder(*session);
    QObject owner;
    const auto& process = starbench::app::test::process("arcsinh_stretch");
    REQUIRE(session->apply(&owner, process, process.default_parameters(), cpu()));
    // A second step is refused while the first runs.
    QSignalSpy refused(session.get(), &ImageSession::step_refused);
    CHECK_FALSE(session->apply(&owner, process, process.default_parameters(), cpu()));
    CHECK(refused.count() == 1);
    session->cancel_step();
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    CHECK(recorder.results.front().kind == StepResult::Kind::cancelled);
    CHECK(session->image() == before);
    CHECK_FALSE(session->busy());
}

TEST_CASE("session: closing a session while it computes", "[app][session]") {
    SessionEnvironment environment;
    const auto& process = starbench::app::test::process("arcsinh_stretch");
    QObject owner;
    auto session = environment.session(starbench::app::test::linear_image(3000, 2000, 3));
    session->show_preview(&owner, process, process.default_parameters(), cpu());
    REQUIRE(session->apply(&owner, process, process.default_parameters(), cpu()));
    // The work is cancelled and ends on its own; nothing is delivered to the closed session.
    session.reset();
    environment.pool.waitForDone();
    QApplication::processEvents();
    SUCCEED();
}

TEST_CASE("session: a step on every GPU device stays within the declared tolerance",
          "[app][session][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        SessionEnvironment environment(messages.options());
        const starbench::app::ComputeChoice device{index, QStringLiteral("device under test")};
        for (const starbench::Process* process : starbench::test::builtin_processes()) {
            const auto& declaration = process->declaration();
            INFO("process " << declaration.identifier << " on device " << index);
            const Image image = starbench::app::test::linear_image(211, 157, 3, 11);
            auto session = environment.session(image);
            StepRecorder recorder(*session);
            QObject owner;
            const ParameterSet defaults = starbench::test::defaults_without_catalogue(*process);
            if (process->check_for(defaults, {image.width(), image.height(), image.channels()})) {
                // Defaults that no image suits by itself: Continuum Subtraction needs a
                // continuum image chosen and a one-channel image; it has no GPU implementation.
                continue;
            }
            REQUIRE(session->apply(&owner, *process, defaults, device));
            REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
            REQUIRE(recorder.results.front().kind == StepResult::Kind::applied);
            const Image cpu_result = image_after(image, *process, defaults);
            const double tolerance = declaration.gpu ? declaration.gpu->tolerance : 0.0;
            CHECK(starbench::app::test::within_tolerance(cpu_result, *session->image(), tolerance));

            // The preview on the device agrees as well. It shows the process on the result of the
            // step, whose sky Masked Stretch has brought to its target, above its default
            // Ceiling, which it refuses.
            ParameterSet parameters = defaults;
            if (declaration.identifier == "masked_stretch") {
                parameters.set("background_ceiling", 0.5);
            }
            session->show_preview(&owner, *process, parameters, device);
            REQUIRE(wait_until([&] { return session->shown().preview_result; }));
            CHECK(starbench::app::test::within_tolerance(
                image_after(*session->image(), *process, parameters), *session->shown().image,
                tolerance));
        }
    }
    messages.check_none();
}

TEST_CASE("session: what a process says about its run goes to the console", "[app][session][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        // Without 64-bit floating point, Dynamic Range Compression runs on the processor and
        // says so.
        starbench::GpuDeviceOptions options = messages.options();
        options.float64 = false;
        SessionEnvironment environment(options);
        const starbench::app::ComputeChoice device{index, QStringLiteral("device under test")};
        const auto& process = starbench::app::test::process("dynamic_range_compression");
        const Image image = starbench::app::test::linear_image(64, 48, 3, 5);
        auto session = environment.session(image, QStringLiteral("/images/m31.fits"));
        StepRecorder recorder(*session);
        QObject owner;
        REQUIRE(session->apply(&owner, process, process.default_parameters(), device));
        REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
        REQUIRE(recorder.results.front().kind == StepResult::Kind::applied);
        CHECK(identical(*session->image(), applied(image, process, process.default_parameters())));
        const auto& entries = environment.log.entries();
        REQUIRE(entries.size() >= 2);
        // The step's line names where it ran.
        CHECK(entries[entries.size() - 2].text.startsWith(
            QStringLiteral("Dynamic Range Compression applied to m31 on CPU in ")));
        CHECK(entries.back().level == starbench::app::LogLevel::warning);
        CHECK(entries.back().text.startsWith(
            QStringLiteral("Dynamic Range Compression ran on the processor: the GPU device ")));
        CHECK(entries.back().text.contains(QStringLiteral("64-bit floating point")));

        // A process that says nothing adds only its step.
        const std::size_t before = entries.size();
        const auto& stretch = starbench::app::test::process("midtone_stretch");
        REQUIRE(session->apply(&owner, stretch, stretch.default_parameters(), cpu()));
        REQUIRE(wait_until([&] { return recorder.results.size() == 2; }));
        CHECK(environment.log.entries().size() == before + 1);
    }
    messages.check_none();
}

TEST_CASE("session: saving writes the image and makes it the session's file", "[app][session]") {
    SessionEnvironment environment;
    const std::filesystem::path directory = starbench::test::fresh_directory("app_session_save");
    const Image image = starbench::test::varied_image(31, 17, 3);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    QObject owner;
    const QString path = QString::fromStdString((directory / "saved.fits").string());
    starbench::SaveOptions options;
    options.format = starbench::FileFormat::fits;
    REQUIRE(session->save_as(&owner, path, options, std::nullopt));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    CHECK(recorder.results.front().kind == StepResult::Kind::saved);
    CHECK(session->file_path() == path);
    CHECK(session->name() == QStringLiteral("saved"));
    const Image read = starbench::load_image(directory / "saved.fits");
    CHECK(read.width() == image.width());
    CHECK(std::equal(read.samples().begin(), read.samples().end(), image.samples().begin(),
                     [](float a, float b) { return (std::isnan(a) && std::isnan(b)) || a == b; }));

    // A file that cannot be written: an error, and the session keeps its file.
    recorder.results.clear();
    REQUIRE(session->save_as(&owner,
                             QString::fromStdString((directory / "none" / "x.fits").string()),
                             options, std::nullopt));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    CHECK(recorder.results.front().kind == StepResult::Kind::failed);
    CHECK(session->file_path() == path);
}

TEST_CASE("session: the name from a file is the file's name without its extension",
          "[app][session][names]") {
    using starbench::app::name_without_extension;
    // Every extension of a format the program reads, in any case.
    for (const char* extension : {"fits", "fit", "fts", "xisf", "tif", "tiff", "FITS", "Xisf"}) {
        CAPTURE(extension);
        CHECK(name_without_extension(QStringLiteral("M31.") + QLatin1String(extension)) ==
              QStringLiteral("M31"));
    }
    // Only the last suffix, and only an image format's: other dots stay.
    CHECK(name_without_extension(QStringLiteral("NGC 7000.Ha.fits")) ==
          QStringLiteral("NGC 7000.Ha"));
    CHECK(name_without_extension(QStringLiteral("M42.fits.fits")) == QStringLiteral("M42.fits"));
    CHECK(name_without_extension(QStringLiteral("2026-11-13_L_-9.90_0.50s.xisf")) ==
          QStringLiteral("2026-11-13_L_-9.90_0.50s"));
    CHECK(name_without_extension(QStringLiteral("NGC 7000.Ha")) == QStringLiteral("NGC 7000.Ha"));
    CHECK(name_without_extension(QStringLiteral("M31.fits.gz")) == QStringLiteral("M31.fits.gz"));
    CHECK(name_without_extension(QStringLiteral("notes.txt")) == QStringLiteral("notes.txt"));
    CHECK(name_without_extension(QStringLiteral("M42 copy")) == QStringLiteral("M42 copy"));
    CHECK(name_without_extension(QStringLiteral("M31 [2]")) == QStringLiteral("M31 [2]"));
    // Nothing before the extension, or nothing after the dot: no name to cut it from.
    CHECK(name_without_extension(QStringLiteral(".fits")) == QStringLiteral(".fits"));
    CHECK(name_without_extension(QStringLiteral("M31.")) == QStringLiteral("M31."));
    CHECK(name_without_extension(QString()).isEmpty());

    // A session takes it from its file; without a file it has none.
    SessionEnvironment environment;
    const Image image = starbench::test::varied_image(8, 6, 1);
    auto session = environment.session(image, QStringLiteral("/data/NGC 7000.Ha.xisf"));
    CHECK(session->name() == QStringLiteral("NGC 7000.Ha"));
    CHECK(session->default_name() == QStringLiteral("NGC 7000.Ha"));
    CHECK(session->file_name() == QStringLiteral("NGC 7000.Ha.xisf"));
    CHECK_FALSE(session->name_chosen());
    const std::unique_ptr<ImageSession> copy(
        session->make_copy(QStringLiteral("NGC 7000.Ha copy")));
    CHECK(copy->default_name().isEmpty());
    CHECK(copy->start_text() == QStringLiteral("Copy of NGC 7000.Ha"));
}

TEST_CASE("session: Save As proposes the image's file, or its name with the format's extension",
          "[app][session][names]") {
    using starbench::FileFormat;
    using starbench::SampleFormat;
    using starbench::app::propose_save_file;
    using starbench::app::SaveFormat;
    using starbench::app::with_save_extension;
    const std::vector<SaveFormat> formats{
        {QStringLiteral("FITS"), FileFormat::fits, SampleFormat::float32, QStringLiteral("fits")},
        {QStringLiteral("XISF"), FileFormat::xisf, SampleFormat::float32, QStringLiteral("xisf")},
        {QStringLiteral("XISF 16"), FileFormat::xisf, SampleFormat::uint16,
         QStringLiteral("xisf")}};

    // An image with a file: that file, with its format chosen, so that saving over it keeps the
    // file's name; the image's name is not used.
    auto proposal =
        propose_save_file(QStringLiteral("/data/M31.xisf"), QStringLiteral("M31"), formats);
    CHECK(proposal.file_path == QStringLiteral("/data/M31.xisf"));
    CHECK(proposal.format == 1);
    proposal =
        propose_save_file(QStringLiteral("/data/M31.fit"), QStringLiteral("Andromeda"), formats);
    CHECK(proposal.file_path == QStringLiteral("/data/M31.fit"));
    CHECK(proposal.format == 0);
    // A file of a format that is not offered: the same folder and name, an offered extension.
    proposal = propose_save_file(QStringLiteral("/data/M31.tif"), QStringLiteral("M31"), formats);
    CHECK(proposal.file_path == QStringLiteral("/data/M31.fits"));
    CHECK(proposal.format == 0);
    // Without a file: the name with the first format's extension, dots and all.
    proposal = propose_save_file(QString(), QStringLiteral("M31 copy"), formats);
    CHECK(proposal.file_path == QStringLiteral("M31 copy.fits"));
    CHECK(proposal.format == 0);
    CHECK(propose_save_file(QString(), QStringLiteral("NGC 7000.Ha"), formats).file_path ==
          QStringLiteral("NGC 7000.Ha.fits"));

    // What the dialog gives ends in an extension of the chosen format.
    CHECK(with_save_extension(QStringLiteral("/data/M31"), formats[1]) ==
          QStringLiteral("/data/M31.xisf"));
    CHECK(with_save_extension(QStringLiteral("/data/NGC 7000.Ha"), formats[0]) ==
          QStringLiteral("/data/NGC 7000.Ha.fits"));
    CHECK(with_save_extension(QStringLiteral("/data/M31.fit"), formats[0]) ==
          QStringLiteral("/data/M31.fit"));
    CHECK(with_save_extension(QStringLiteral("/data/M31.FITS"), formats[0]) ==
          QStringLiteral("/data/M31.FITS"));
    CHECK(with_save_extension(QStringLiteral("/data/M31.fits"), formats[1]) ==
          QStringLiteral("/data/M31.xisf"));
    CHECK(with_save_extension(QStringLiteral("/data/M31.fits.txt"), formats[0]) ==
          QStringLiteral("/data/M31.fits.txt.fits"));
}

// --- The document and its history --------------------------------------------------------------

namespace {

/// The parameters of midtone_stretch with the given midtone.
ParameterSet midtone(double value) {
    ParameterSet parameters = starbench::app::test::process("midtone_stretch").default_parameters();
    parameters.set("midtone", value);
    return parameters;
}

/// Applies midtone_stretch with the midtone on the CPU and waits until the step has ended.
void apply_midtone(ImageSession& session, StepRecorder& recorder, double value) {
    QObject owner;
    const std::size_t before = recorder.results.size();
    REQUIRE(session.apply(&owner, starbench::app::test::process("midtone_stretch"), midtone(value),
                          cpu()));
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    REQUIRE(recorder.results.back().kind == StepResult::Kind::applied);
}

/// Undoes (back) or redoes one step and waits until it has ended.
void move(ImageSession& session, StepRecorder& recorder, bool back) {
    QObject owner;
    const std::size_t before = recorder.results.size();
    REQUIRE((back ? session.undo(&owner) : session.redo(&owner)));
    CHECK(session.busy());
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    REQUIRE(recorder.results.back().kind ==
            (back ? StepResult::Kind::undone : StepResult::Kind::redone));
}

} // namespace

TEST_CASE("session: a workflow draft changes the project without rebuilding history",
          "[app][session]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(12, 8, 3));
    QSignalSpy history(session.get(), &ImageSession::history_changed);
    session->set_workflow("draft", true);
    CHECK(session->document().archive().workflow == "draft");
    CHECK(session->modified());
    CHECK(history.isEmpty());
    session->set_workflow("another workflow");
    CHECK(history.count() == 1);
}

TEST_CASE("session: applying records a step in the document's history", "[app][session]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(60, 40, 3));
    StepRecorder recorder(*session);
    QSignalSpy history(session.get(), &ImageSession::history_changed);
    CHECK(session->document().history().empty());
    CHECK_FALSE(session->undo_description().has_value());
    CHECK_FALSE(session->redo_description().has_value());

    apply_midtone(*session, recorder, 0.1);
    CHECK(history.count() == 1);
    REQUIRE(session->document().history().size() == 1);
    CHECK(session->document().history_position() == 1);
    const starbench::HistoryStep& step = session->document().history().front();
    CHECK(step.kind == starbench::StepKind::process);
    CHECK(step.description == "Histogram Stretch on 'Image'");
    REQUIRE(step.process.has_value());
    CHECK(step.process->process == "midtone_stretch");
    CHECK(session->undo_description() == QStringLiteral("Histogram Stretch"));
    CHECK_FALSE(session->redo_description().has_value());
    // What is shown is the document's render: here the samples of its only layer, not a copy.
    CHECK(session->image() == session->document().layer_at(0).pixels());
}

TEST_CASE("session: undo and redo restore exactly the earlier and later samples",
          "[app][session]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(120, 80, 3, 5);
    auto session = environment.session(image, QStringLiteral("/images/m42.fits"));
    StepRecorder recorder(*session);
    const auto opened = session->image();
    const auto opened_statistics = session->statistics();

    apply_midtone(*session, recorder, 0.2);
    const auto first = session->image();
    const auto first_statistics = session->statistics();
    apply_midtone(*session, recorder, 0.05);
    const auto second = session->image();
    CHECK(identical(
        *first, applied(image, starbench::app::test::process("midtone_stretch"), midtone(0.2))));

    QSignalSpy shown(session.get(), &ImageSession::shown_changed);
    move(*session, recorder, true);
    CHECK(shown.count() >= 1);
    CHECK(identical(*session->image(), *first));
    // Undo hands back the very image the history held, and its statistics are not measured
    // again.
    CHECK(session->image() == first);
    CHECK(session->statistics() == first_statistics);
    CHECK(session->shown().image == first);
    CHECK(session->document().history_position() == 1);
    CHECK(session->redo_description() == QStringLiteral("Histogram Stretch"));
    const QString logged = environment.log.entries().back().text;
    CHECK(logged == QStringLiteral("Histogram Stretch was undone in m42."));
    CHECK(recorder.results.back().message == logged);

    move(*session, recorder, true);
    CHECK(identical(*session->image(), image));
    CHECK(session->image() == opened);
    CHECK(session->statistics() == opened_statistics);
    CHECK_FALSE(session->undo_description().has_value());

    // Nothing more to undo: refused, and the history stays.
    QSignalSpy refused(session.get(), &ImageSession::step_refused);
    QObject owner;
    CHECK_FALSE(session->undo(&owner));
    CHECK(refused.count() == 1);
    CHECK_FALSE(session->busy());
    CHECK(environment.log.entries().back().level == starbench::app::LogLevel::warning);

    move(*session, recorder, false);
    CHECK(session->image() == first);
    move(*session, recorder, false);
    CHECK(session->image() == second);
    CHECK(environment.log.entries().back().text ==
          QStringLiteral("Histogram Stretch was redone in m42."));
    CHECK_FALSE(session->redo(&owner));
    CHECK(refused.count() == 2);
}

TEST_CASE("session: undo and redo are refused while a step runs", "[app][session]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(4000, 3000, 3));
    StepRecorder recorder(*session);
    apply_midtone(*session, recorder, 0.2);
    move(*session, recorder, true);
    const auto before = session->image();
    QSignalSpy refused(session.get(), &ImageSession::step_refused);
    QObject owner;

    const auto& process = starbench::app::test::process("arcsinh_stretch");
    REQUIRE(session->apply(&owner, process, process.default_parameters(), cpu()));
    CHECK_FALSE(session->undo(&owner));
    CHECK_FALSE(session->redo(&owner));
    CHECK(refused.count() == 2);
    CHECK(refused.at(0).at(1).toString().contains(QStringLiteral("is busy")));
    session->cancel_step();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(recorder.results.back().kind == StepResult::Kind::cancelled);

    // Undo and redo are steps themselves: while one runs, nothing else starts.
    REQUIRE(session->redo(&owner));
    CHECK(session->busy_text() == QStringLiteral("redoing Histogram Stretch"));
    CHECK_FALSE(session->apply(&owner, process, process.default_parameters(), cpu()));
    CHECK_FALSE(session->undo(&owner));
    CHECK(refused.count() == 4);
    CHECK(session->image() == before);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(recorder.results.back().kind == StepResult::Kind::redone);
    CHECK(session->document().history_position() == 1);
}

TEST_CASE("session: a failed or cancelled step leaves the history and the image unchanged",
          "[app][session]") {
    SessionEnvironment environment;
    QObject owner;

    SECTION("failed") {
        // A black image stays black under midtone_stretch, and auto_stretch refuses it.
        auto session = environment.session(Image(50, 40, 1));
        StepRecorder recorder(*session);
        apply_midtone(*session, recorder, 0.2);
        apply_midtone(*session, recorder, 0.3);
        move(*session, recorder, true);
        const auto image = session->image();
        const auto statistics = session->statistics();
        QSignalSpy history(session.get(), &ImageSession::history_changed);
        QSignalSpy shown(session.get(), &ImageSession::shown_changed);
        const auto& process = starbench::app::test::process("auto_stretch");
        REQUIRE(session->apply(&owner, process, process.default_parameters(), cpu()));
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::failed);
        CHECK(session->document().history().size() == 2);
        CHECK(session->document().history_position() == 1);
        CHECK(session->redo_description().has_value());
        CHECK(session->image() == image);
        CHECK(session->statistics() == statistics);
        CHECK(history.count() == 0);
        CHECK(shown.count() == 0);
    }
    SECTION("cancelled") {
        auto session = environment.session(starbench::app::test::linear_image(4000, 3000, 3));
        StepRecorder recorder(*session);
        apply_midtone(*session, recorder, 0.2);
        apply_midtone(*session, recorder, 0.3);
        move(*session, recorder, true);
        const auto image = session->image();
        QSignalSpy history(session.get(), &ImageSession::history_changed);
        const auto& process = starbench::app::test::process("arcsinh_stretch");
        REQUIRE(session->apply(&owner, process, process.default_parameters(), cpu()));
        session->cancel_step();
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::cancelled);
        CHECK(session->document().history().size() == 2);
        CHECK(session->document().history_position() == 1);
        CHECK(session->redo_description().has_value());
        CHECK(session->image() == image);
        CHECK(history.count() == 0);
    }
}

TEST_CASE("session: a new step drops the steps that were undone", "[app][session]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(80, 50, 1, 3);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    apply_midtone(*session, recorder, 0.2);
    const auto first = session->image();
    apply_midtone(*session, recorder, 0.3);
    move(*session, recorder, true);
    REQUIRE(session->redo_description().has_value());

    const auto& arcsinh = starbench::app::test::process("arcsinh_stretch");
    QObject owner;
    REQUIRE(session->apply(&owner, arcsinh, arcsinh.default_parameters(), cpu()));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    REQUIRE(recorder.results.back().kind == StepResult::Kind::applied);
    CHECK_FALSE(session->redo_description().has_value());
    REQUIRE(session->document().history().size() == 2);
    CHECK(session->document().history_position() == 2);
    CHECK(session->document().history()[1].process->process == "arcsinh_stretch");
    CHECK(session->undo_description() == QStringLiteral("Arcsinh Stretch"));
    CHECK(identical(*session->image(), applied(*first, arcsinh, arcsinh.default_parameters())));
    move(*session, recorder, true);
    CHECK(session->image() == first);
}

TEST_CASE("session: a preview is the applied result, bit for bit, also after undo",
          "[app][session]") {
    SessionEnvironment environment;
    const auto& stretch = starbench::app::test::process("midtone_stretch");
    for (const starbench::Process* process : starbench::test::builtin_processes()) {
        INFO("process " << process->declaration().identifier);
        const Image image = starbench::app::test::linear_image(97, 61, 3, 8);
        auto session = environment.session(image);
        StepRecorder recorder(*session);
        apply_midtone(*session, recorder, 0.3);
        apply_midtone(*session, recorder, 0.1);
        move(*session, recorder, true);
        const Image current = *session->image();
        CHECK(identical(current, applied(image, stretch, midtone(0.3))));

        QObject owner;
        const ParameterSet parameters = starbench::test::defaults_without_catalogue(*process);
        if (process->check_for(parameters, {image.width(), image.height(), image.channels()})) {
            // Defaults that no image suits by itself (Continuum Subtraction, which has no
            // preview either: it reads other images).
            continue;
        }
        session->show_preview(&owner, *process, parameters, cpu());
        REQUIRE(wait_until([&] { return session->shown().preview_result; }));
        const auto preview = session->shown().image;
        CHECK(identical(*preview, image_after(current, *process, parameters)));
        const auto preview_selection = session->shown().selection.weights;
        REQUIRE(session->apply(&owner, *process, parameters, cpu()));
        REQUIRE(wait_until([&] { return !session->busy(); }));
        REQUIRE(recorder.results.back().kind == StepResult::Kind::applied);
        CHECK(identical(*session->image(), *preview));
        if (process->declaration().makes_selection) {
            REQUIRE(preview_selection != nullptr);
            REQUIRE(session->document().selection().has_value());
            CHECK(identical(*session->document().selection()->image(), *preview_selection));
        }
        CHECK_FALSE(session->shown().preview);
    }
}

TEST_CASE("session: a preview never shows a result of a state that is no longer current",
          "[app][session]") {
    // Undo and redo keep the preview and compute it again from the new state. Results computed
    // from the state before are dropped, also those of requests made while the undo ran.
    SessionEnvironment environment;
    const auto& arcsinh = starbench::app::test::process("arcsinh_stretch");
    const ParameterSet parameters = arcsinh.default_parameters();
    const Image image = starbench::app::test::linear_image(1500, 1000, 3, 9);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    apply_midtone(*session, recorder, 0.2);
    const Image stretched = *session->image();

    struct Seen {
        std::shared_ptr<const Image> preview;
        std::shared_ptr<const Image> state;
    };
    std::vector<Seen> seen;
    QObject context;
    QObject::connect(session.get(), &ImageSession::shown_changed, &context, [&] {
        const ImageSession::Shown shown = session->shown();
        if (shown.preview_result) {
            seen.push_back(Seen{shown.image, session->image()});
        }
    });

    QObject owner;
    session->show_preview(&owner, arcsinh, parameters, cpu());
    REQUIRE(wait_until([&] { return session->shown().preview_result; }));
    REQUIRE(seen.size() == 1);

    bool stale_shown = false;
    QObject::connect(session.get(), &ImageSession::step_finished, &context, [&] {
        // Right after undo or redo, the result of the earlier state is gone: the windows show
        // the new state, marked as a preview that is computing.
        const ImageSession::Shown shown = session->shown();
        stale_shown = !shown.preview || shown.preview_result || shown.image != session->image();
    });
    for (const bool back : {true, false}) {
        INFO((back ? "undo" : "redo"));
        // A new request while the undo runs starts from the state before the undo. The GUI
        // thread waits until all work has finished before it takes the results: the preview of
        // the earlier state has finished then, but arrives after the undo.
        REQUIRE((back ? session->undo(&owner) : session->redo(&owner)));
        session->show_preview(&owner, arcsinh, parameters, cpu());
        environment.pool.waitForDone();
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK_FALSE(stale_shown);
        CHECK(session->preview_owner() == &owner);
        REQUIRE(wait_until([&] { return !session->preview_busy(); }));
        REQUIRE(session->shown().preview_result);
        CHECK(identical(*session->shown().image,
                        applied(back ? image : stretched, arcsinh, parameters)));
    }

    // Every result shown was computed from the state shown with it.
    for (const Seen& result : seen) {
        CHECK(identical(*result.preview, applied(*result.state, arcsinh, parameters)));
    }
    CHECK(seen.size() >= 3);
}

TEST_CASE("session: saving after undo writes the undone state", "[app][session]") {
    SessionEnvironment environment;
    const std::filesystem::path directory = starbench::test::fresh_directory("app_session_undo");
    const Image image = starbench::test::varied_image(31, 17, 3);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    apply_midtone(*session, recorder, 0.3);
    move(*session, recorder, true);
    const QString path = QString::fromStdString((directory / "undone.fits").string());
    starbench::SaveOptions options;
    options.format = starbench::FileFormat::fits;
    QObject owner;
    REQUIRE(session->save_as(&owner, path, options, std::nullopt));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    REQUIRE(recorder.results.back().kind == StepResult::Kind::saved);
    const Image read = starbench::load_image(directory / "undone.fits");
    REQUIRE(read.sample_count() == image.sample_count());
    CHECK(std::equal(read.samples().begin(), read.samples().end(), image.samples().begin(),
                     [](float a, float b) { return (std::isnan(a) && std::isnan(b)) || a == b; }));
    // The document's metadata is written with the flattened image.
    const auto& keywords = read.metadata().keywords;
    CHECK(std::any_of(keywords.begin(), keywords.end(), [](const starbench::HeaderKeyword& k) {
        return k.name == "OBJECT" && k.value == starbench::HeaderValue(std::string("NGC 7000"));
    }));
}

TEST_CASE("session: modified follows the history", "[app][session]") {
    SessionEnvironment environment;
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_session_modified");
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    StepRecorder recorder(*session);
    QSignalSpy changes(session.get(), &ImageSession::modified_changed);
    CHECK_FALSE(session->modified());

    apply_midtone(*session, recorder, 0.2);
    CHECK(session->modified());
    move(*session, recorder, true);
    CHECK_FALSE(session->modified());
    move(*session, recorder, false);
    CHECK(session->modified());
    CHECK(changes.count() == 3);

    // The picture alone does not hold the step.
    starbench::SaveOptions options;
    options.format = starbench::FileFormat::fits;
    QObject owner;
    REQUIRE(session->save_as(&owner, QString::fromStdString((directory / "saved.fits").string()),
                             options, std::nullopt));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->modified());
    options.format = starbench::FileFormat::xisf;
    REQUIRE(session->save_as(&owner, QString::fromStdString((directory / "saved.xisf").string()),
                             options, std::nullopt, true));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK_FALSE(session->modified());
    // Back to the opened state: that is not what the file holds now.
    move(*session, recorder, true);
    CHECK(session->modified());
    move(*session, recorder, false);
    CHECK_FALSE(session->modified());

    // A new step after an undo drops the saved state: no state of the history is the file's.
    move(*session, recorder, true);
    apply_midtone(*session, recorder, 0.4);
    CHECK(session->modified());
    move(*session, recorder, true);
    CHECK(session->modified());
    move(*session, recorder, false);
    CHECK(session->modified());
}

TEST_CASE("session: showing and hiding a layer is no step; modified follows the saved visibility",
          "[app][session]") {
    SessionEnvironment environment;
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_session_visibility");
    auto session = environment.session(starbench::app::test::linear_image(40, 30, 1));
    StepRecorder recorder(*session);
    QSignalSpy history(session.get(), &ImageSession::history_changed);
    const auto change = [&](const std::function<bool(QObject*)>& start) {
        QObject owner;
        const std::size_t before = recorder.results.size();
        REQUIRE(start(&owner));
        REQUIRE(wait_until([&] { return recorder.results.size() > before && !session->busy(); }));
        REQUIRE(recorder.results.back().kind == StepResult::Kind::applied);
    };
    const auto set_visible = [&](starbench::LayerId layer, bool visible) {
        change([&](QObject* owner) { return session->set_layer_visible(owner, layer, visible); });
    };
    const starbench::LayerId bottom = session->document().active_layer();

    // At the opened state: hidden is modified, shown again is not.
    set_visible(bottom, false);
    CHECK(session->modified());
    CHECK(session->document().history().empty());
    CHECK(history.count() == 1);
    CHECK(recorder.results.back().layer == bottom);
    set_visible(bottom, true);
    CHECK_FALSE(session->modified());

    change([&](QObject* owner) { return session->add_pixel_layer(owner, true); });
    const starbench::LayerId top = session->document().active_layer();
    CHECK(session->modified());
    starbench::SaveOptions options;
    options.format = starbench::FileFormat::xisf;
    QObject owner;
    REQUIRE(session->save_as(&owner, QString::fromStdString((directory / "saved.xisf").string()),
                             options, std::nullopt, true));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK_FALSE(session->modified());

    // Hiding a layer at the saved state changes what saving writes.
    set_visible(top, false);
    CHECK(session->modified());
    CHECK(session->document().history().size() == 1);
    set_visible(top, true);
    CHECK_FALSE(session->modified());

    // Undo and redo keep the visibility: back at the saved position with a hidden layer, the
    // image is still modified until the layer is shown again.
    set_visible(bottom, false);
    CHECK(session->modified());
    move(*session, recorder, true);
    CHECK(session->modified());
    CHECK_FALSE(session->document().layer(bottom).visible());
    move(*session, recorder, false);
    CHECK(session->modified());
    CHECK_FALSE(session->document().layer(bottom).visible());
    set_visible(bottom, true);
    CHECK_FALSE(session->modified());

    // A layer hidden after an undo keeps the step that can be redone, and saving the hidden
    // state makes it the unmodified one.
    move(*session, recorder, true);
    set_visible(bottom, false);
    CHECK(session->document().history().size() == 1);
    CHECK(session->redo_description().has_value());
    move(*session, recorder, false);
    CHECK(session->modified());
    REQUIRE(session->save_as(&owner, QString::fromStdString((directory / "hidden.xisf").string()),
                             options, std::nullopt, true));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK_FALSE(session->modified());
    set_visible(bottom, true);
    CHECK(session->modified());
    set_visible(bottom, false);
    CHECK_FALSE(session->modified());
}

TEST_CASE("session: undo says when it reads from disk or recomputes, if that takes a moment",
          "[app][session]") {
    using starbench::StateInfo;
    using starbench::StateLocation;
    using starbench::app::history_move_text;
    CHECK(history_move_text(true, QStringLiteral("Step"), StateInfo{}) ==
          QStringLiteral("undoing Step"));
    CHECK(history_move_text(false, QStringLiteral("Step"),
                            StateInfo{StateLocation::disk, 0.0, 5'000'000}) ==
          QStringLiteral("redoing Step, reading it back from disk (5 MB)"));
    CHECK(history_move_text(true, QStringLiteral("Step"),
                            StateInfo{StateLocation::recomputed, 1.34, 0}) ==
          QStringLiteral("undoing Step, recomputing it from steps that took 1.3 s when they ran"));

    // The documents of sessions keep their history in the storage of the process; here with
    // room for no image in memory and a folder in the test's directory.
    starbench::app::test::TestSettings test(QStringLiteral("session-status"));
    starbench::app::HistoryChoice choice = test.settings.history();
    choice.memory_budget = 1;
    test.settings.set_history(choice);
    SessionEnvironment environment;
    // One thread, which the test keeps busy, so that an undo waits longer than its delay.
    environment.pool.setMaxThreadCount(1);
    const Image image = starbench::app::test::linear_image(64, 48, 3, 7);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    apply_midtone(*session, recorder, 0.2);
    apply_midtone(*session, recorder, 0.05);
    test.settings.storage().wait_until_idle();
    REQUIRE(session->document().state_info(1).location == StateLocation::recomputed);
    REQUIRE(session->document().state_info(0).location == StateLocation::disk);
    session->set_status_delay(std::chrono::milliseconds(0));
    QSignalSpy text_changed(session.get(), &ImageSession::step_text_changed);

    struct Blocker {
        std::atomic<bool> released{false};
        ~Blocker() { released = true; }
    };
    for (const bool from_disk : {false, true}) {
        CAPTURE(from_disk);
        Blocker blocker;
        environment.pool.start([&blocker] {
            while (!blocker.released.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        QObject owner;
        REQUIRE(session->undo(&owner));
        CHECK(session->busy_text() == QStringLiteral("undoing Histogram Stretch"));
        REQUIRE(wait_until([&] { return text_changed.count() == (from_disk ? 2 : 1); }));
        CHECK(session->busy_text().contains(from_disk
                                                ? QStringLiteral(", reading it back from disk")
                                                : QStringLiteral(", recomputing it from steps")));
        blocker.released = true;
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(recorder.results.back().kind == StepResult::Kind::undone);
        test.settings.storage().wait_until_idle();
    }
    CHECK(identical(*session->image(), image));
    // The status changes only for undo and redo that take longer than the delay.
    session->set_status_delay(std::chrono::seconds(60));
    move(*session, recorder, false);
    CHECK(
        identical(*session->image(),
                  applied(image, starbench::app::test::process("midtone_stretch"), midtone(0.2))));
    move(*session, recorder, false);
    CHECK(text_changed.count() == 2);
}

TEST_CASE("session: a process that changes the size previews, applies, undoes and redoes",
          "[app][session]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(90, 60, 3, 5);
    auto session = environment.session(image);
    StepRecorder recorder(*session);
    QObject owner;
    const auto& crop = starbench::app::test::process("crop");
    ParameterSet parameters = crop.default_parameters();
    parameters.set("left", std::int64_t{10});
    parameters.set("top", std::int64_t{5});
    parameters.set("width", std::int64_t{40});
    parameters.set("height", std::int64_t{30});
    const Image cropped = applied(image, crop, parameters);
    REQUIRE(cropped.width() == 40);

    // The preview has the new size; the image keeps its own.
    session->show_preview(&owner, crop, parameters, cpu());
    REQUIRE(wait_until([&] { return session->shown().preview_result; }));
    CHECK(identical(*session->shown().image, cropped));
    CHECK(session->document().width() == 90);
    CHECK(identical(*session->image(), image));

    // Applied, it acts on the whole image and changes the document's size.
    REQUIRE(session->apply(&owner, crop, parameters, cpu()));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    REQUIRE(recorder.results.back().kind == StepResult::Kind::applied);
    CHECK(session->document().width() == 40);
    CHECK(session->document().height() == 30);
    CHECK(identical(*session->image(), cropped));
    CHECK(session->document().history().back().kind == starbench::StepKind::whole_image_process);
    CHECK(session->undo_description() == QStringLiteral("Crop on the whole image"));
    CHECK_FALSE(session->shown().preview);

    // Undo and redo bring back each size and its samples.
    move(*session, recorder, true);
    CHECK(session->document().width() == 90);
    CHECK(identical(*session->image(), image));
    move(*session, recorder, false);
    CHECK(session->document().width() == 40);
    CHECK(identical(*session->image(), cropped));

    // A rectangle beyond the (now smaller) image fails and changes nothing.
    const auto before = session->image();
    const std::size_t steps = session->document().history().size();
    const std::size_t results = recorder.results.size();
    REQUIRE(session->apply(&owner, crop, parameters, cpu()));
    REQUIRE(wait_until([&] { return recorder.results.size() > results; }));
    CHECK(recorder.results.back().kind == StepResult::Kind::failed);
    CHECK(recorder.results.back().message.contains(QStringLiteral("the image is 40 x 30 pixels")));
    CHECK(session->image() == before);
    CHECK(session->document().history().size() == steps);
}

TEST_CASE("the Open and Save dialogs start in the folder used last", "[app][files]") {
    using starbench::app::in_remembered_folder;
    using starbench::app::remember_file_folder;
    using starbench::app::remembered_file_folder;
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString settings_file = QDir(folder.path()).filePath(QStringLiteral("s.ini"));
    const QString images = QDir(folder.path()).filePath(QStringLiteral("images"));
    REQUIRE(QDir().mkpath(images));
    {
        QSettings store(settings_file, QSettings::IniFormat);
        // Nothing kept: the dialog chooses, and a proposal stays as it is.
        CHECK(remembered_file_folder(store).isEmpty());
        CHECK(in_remembered_folder(store, QStringLiteral("M31.fits")) ==
              QStringLiteral("M31.fits"));
        remember_file_folder(store, QDir(images).filePath(QStringLiteral("M31.fits")));
        // An empty path, as of a cancelled dialog, changes nothing.
        remember_file_folder(store, QString());
        CHECK(remembered_file_folder(store) == images);
    }
    // The next start reads it from the settings file.
    QSettings store(settings_file, QSettings::IniFormat);
    CHECK(remembered_file_folder(store) == images);
    // An image without a file is proposed there; one with a file keeps its own folder.
    CHECK(in_remembered_folder(store, QStringLiteral("M31 copy.fits")) ==
          QDir(images).filePath(QStringLiteral("M31 copy.fits")));
    const QString elsewhere = QDir(folder.path()).filePath(QStringLiteral("other/M31.fits"));
    CHECK(in_remembered_folder(store, elsewhere) == elsewhere);
    // A folder that is gone is not offered.
    REQUIRE(QDir(images).removeRecursively());
    CHECK(remembered_file_folder(store).isEmpty());
    CHECK(in_remembered_folder(store, QStringLiteral("M31.fits")) == QStringLiteral("M31.fits"));
}
