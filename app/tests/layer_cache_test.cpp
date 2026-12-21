// SPDX-License-Identifier: GPL-3.0-or-later

// What changing the top adjustment layer computes of the layers below it (Document::render,
// "Render cache"), in a sequence of an image with three adjustment layers: the top layer's
// settings changed several times through the preview of its window, stored, and changed again.
// The layers below are computed at most once in it: also when the image opened with none of
// their composites kept, when a newer request cancelled a preview, on a GPU device with either
// accuracy, after a render left the device for the CPU, with a limit that holds one, two or all
// composites, and in the quick pass. A project opens with the limit it gets once it is open, and
// the console says once when the limit cannot hold the composites. The computations are counted
// by the processes themselves, since the previews render copies of the document.

#include "app_test_support.h"
#include "compute_devices.h"
#include "file_io.h"
#include "image_session.h"
#include "log.h"
#include "quick_preview.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/project_file.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QObject>
#include <QThreadPool>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using starbench::Document;
using starbench::GpuAccuracy;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::app::ComputeChoice;
using starbench::app::ImageSession;
using starbench::app::LogLevel;
using starbench::app::PreviewChoice;
using starbench::app::RenderedDocument;
using starbench::app::StepResult;
using starbench::app::ViewArea;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 40;
constexpr std::size_t height = 30;
constexpr std::size_t composite_bytes = width * height * 3 * sizeof(float);

/// Where a counting process computes: the CPU only; also on a GPU device (with its reference);
/// also with a fast variant that may be kept; or on the CPU, failing with a GpuError on every
/// device, as a device short of memory does.
enum class Variant { cpu, device, fast, failing_device };

/// Adds "offset" to every sample wherever it computes, and counts its computations. While it is
/// held, a computation waits until it is released.
class CountingProcess final : public starbench::Process {
  public:
    CountingProcess(std::string identifier, Variant variant)
        : Process(make_declaration(std::move(identifier), variant)), variant_(variant) {}

    [[nodiscard]] ParameterSet with(double offset) const {
        ParameterSet parameters = default_parameters();
        parameters.set("offset", offset);
        return parameters;
    }

    /// Computations of a result, on the CPU and on a device.
    [[nodiscard]] int computations() const noexcept { return computations_.load(); }

    void hold() {
        const std::lock_guard lock(mutex_);
        held_ = true;
        entered_ = false;
    }
    void release() {
        {
            const std::lock_guard lock(mutex_);
            held_ = false;
        }
        released_.notify_all();
    }
    /// Whether a computation waits since the process was held.
    [[nodiscard]] bool entered() const {
        const std::lock_guard lock(mutex_);
        return entered_;
    }

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const starbench::ExecutionContext& /*context*/) const override {
        return counted(input, parameters);
    }

    [[nodiscard]] Image
    compute_on_gpu(const Image& input, const ParameterSet& parameters,
                   const starbench::ExecutionContext& /*context*/) const override {
        if (variant_ == Variant::failing_device) {
            throw starbench::GpuError("the device ran out of memory, as the test asked.");
        }
        return counted(input, parameters);
    }

    [[nodiscard]] Image
    compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                        const starbench::ExecutionContext& /*context*/) const override {
        return counted(input, parameters);
    }

  private:
    Image counted(const Image& input, const ParameterSet& parameters) const {
        {
            std::unique_lock lock(mutex_);
            entered_ = true;
            released_.wait(lock, [this] { return !held_; });
        }
        ++computations_;
        Image output(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto offset = static_cast<float>(parameters.real("offset"));
        for (std::size_t i = 0; i < input.samples().size(); ++i) {
            output.samples()[i] = input.samples()[i] + offset;
        }
        return output;
    }

    static starbench::ProcessDeclaration make_declaration(std::string identifier, Variant variant) {
        starbench::ProcessDeclaration declaration;
        declaration.identifier = std::move(identifier);
        declaration.label = "Test Layer Cache";
        declaration.summary = "Adds a number to every sample.";
        declaration.description = "A process for the tests of the render cache.";
        // Pointwise: the quick pass computes it on a reduced copy.
        declaration.pointwise = true;
        declaration.reduced_preview = starbench::ReducedPreview::exact;
        if (variant != Variant::cpu) {
            declaration.gpu = starbench::GpuImplementation{.tolerance = 0.0};
        }
        if (variant == Variant::fast) {
            declaration.fast_gpu = starbench::FastGpuImplementation{.tolerance = 1e-4,
                                                                    .outlier_fraction = 0.0,
                                                                    .outweighs_copying = true,
                                                                    .may_be_kept = true};
        }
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

    Variant variant_;
    mutable std::atomic<int> computations_{0};
    mutable std::mutex mutex_;
    mutable std::condition_variable released_;
    mutable bool held_ = false;
    mutable bool entered_ = false;
};

/// How often each layer was computed.
struct Counts {
    int low = 0;
    int middle = 0;
    int top = 0;
};

/// An image with three adjustment layers, as a project opens: Low, Middle (computed on the
/// device in the variants that have one) and Top, the active one, which the sequence changes.
/// The opening render keeps what opened_limit holds; the session then gets limit, as the budget
/// of the main window gives it.
struct Stack {
    Stack(Variant middle_variant, std::size_t opened_limit, std::size_t limit,
          starbench::GpuDeviceOptions options = {})
        : middle("test_cache_middle", middle_variant), environment(std::move(options)) {
        auto document =
            std::make_shared<Document>(starbench::app::test::linear_image(width, height, 3, 7));
        static_cast<void>(document->add_adjustment_layer(low, low.with(0.0625), "Low", 1));
        static_cast<void>(document->add_adjustment_layer(middle, middle.with(0.125), "Middle", 2));
        top_layer = document->add_adjustment_layer(top, top.with(0.25), "Top", 3);
        document->set_active_layer(top_layer);
        document->set_render_cache_limit(opened_limit);
        starbench::app::Rendition rendition = starbench::app::render_document(*document, {});
        session = std::make_unique<ImageSession>(
            QStringLiteral("/images/layers.xisf"), RenderedDocument{document, std::move(rendition)},
            environment.devices, environment.pool, environment.log);
        session->set_render_cache_limit(limit);
        session->set_device_source([this] { return choice; });
        opened = now();
    }
    ~Stack() {
        // A computation that waits would never end.
        for (CountingProcess* process : {&low, &middle, &top}) {
            process->release();
        }
        environment.pool.waitForDone();
    }
    Stack(const Stack&) = delete;
    Stack& operator=(const Stack&) = delete;
    Stack(Stack&&) = delete;
    Stack& operator=(Stack&&) = delete;

    [[nodiscard]] Counts now() const {
        return Counts{low.computations(), middle.computations(), top.computations()};
    }
    /// What was computed since the image opened.
    [[nodiscard]] Counts since_opened() const {
        const Counts counts = now();
        return Counts{counts.low - opened.low, counts.middle - opened.middle,
                      counts.top - opened.top};
    }

    /// Shows the preview of the top layer with the offset and waits for its result.
    void preview(double offset) {
        session->show_adjustment_preview(&owner, top_layer, top.with(offset), choice);
        REQUIRE(wait_until([&] {
            return session->shown().preview_result && !session->preview_busy() &&
                   !session->shown().quick;
        }));
    }

    /// Stores the offset as the top layer's settings, as the window's Apply does, and waits.
    void store(double offset) {
        QObject caller;
        std::optional<StepResult> outcome;
        QObject::connect(session.get(), &ImageSession::step_finished, &caller,
                         [&](QObject* from, const StepResult& result) {
                             if (from == &caller) {
                                 outcome = result;
                             }
                         });
        REQUIRE(session->set_adjustment_parameters(&caller, top_layer, top.with(offset)));
        REQUIRE(wait_until([&] { return outcome.has_value() && !session->busy(); }));
        INFO(outcome->message.toStdString());
        REQUIRE(outcome->kind == StepResult::Kind::applied);
    }

    /// The sequence: three previews of the top layer's settings, the last stored, and two
    /// more previews.
    void sequence() {
        for (const double offset : {0.3, 0.31, 0.32}) {
            preview(offset);
        }
        session->end_preview(&owner);
        store(0.32);
        for (const double offset : {0.4, 0.41}) {
            preview(offset);
        }
        session->end_preview(&owner);
    }

    CountingProcess low{"test_cache_low", Variant::cpu};
    CountingProcess middle;
    CountingProcess top{"test_cache_top", Variant::cpu};
    SessionEnvironment environment;
    ComputeChoice choice = starbench::app::ComputeDevices::cpu();
    std::unique_ptr<ImageSession> session;
    LayerId top_layer{};
    QObject owner;
    Counts opened;
};

/// The warnings of the console about the memory for layer composites.
std::size_t cache_warnings(const starbench::app::Log& log) {
    std::size_t count = 0;
    for (const auto& entry : log.entries()) {
        if (entry.level == LogLevel::warning &&
            entry.text.contains(QStringLiteral("memory for layer composites"))) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("layer cache: an image opened with no composite kept computes the layers below once",
          "[app][layers][render_cache]") {
    // The composites of a large image did not fit the limit of the opening render: none was
    // kept. The previews of the top layer render copies of the document; the layers below are
    // computed by the first and kept, not by every preview and the stored change again.
    Stack stack(Variant::cpu, 0, 3 * composite_bytes);
    REQUIRE(stack.session->render_cache_memory() == 0);
    stack.sequence();
    const Counts counts = stack.since_opened();
    CHECK(counts.low == 1);
    CHECK(counts.middle == 1);
    // Each preview and the stored change compute the top layer.
    CHECK(counts.top == 6);
    CHECK(cache_warnings(stack.environment.log) == 0);

    // Opened with its composites kept: the layers below are not computed at all.
    Stack kept(Variant::cpu, 3 * composite_bytes, 3 * composite_bytes);
    kept.sequence();
    CHECK(kept.since_opened().low == 0);
    CHECK(kept.since_opened().middle == 0);
}

TEST_CASE("layer cache: a preview cancelled by a newer request keeps what it computed",
          "[app][layers][render_cache]") {
    Stack stack(Variant::cpu, 0, 3 * composite_bytes);
    // The first request waits in the top layer, with the layers below it computed, while the
    // second comes: latest wins, and the first stops and gives up its top layer.
    stack.top.hold();
    stack.session->show_adjustment_preview(&stack.owner, stack.top_layer, stack.top.with(0.3),
                                           stack.choice);
    REQUIRE(wait_until([&] { return stack.top.entered(); }));
    stack.session->show_adjustment_preview(&stack.owner, stack.top_layer, stack.top.with(0.31),
                                           stack.choice);
    stack.top.release();
    REQUIRE(wait_until(
        [&] { return stack.session->shown().preview_result && !stack.session->preview_busy(); }));
    // The second computes the top layer alone.
    const Counts counts = stack.since_opened();
    CHECK(counts.low == 1);
    CHECK(counts.middle == 1);
    CHECK(counts.top == 2);
    stack.preview(0.32);
    CHECK(stack.since_opened().middle == 1);
    stack.session->end_preview(&stack.owner);
}

TEST_CASE("layer cache: on a GPU device the layers below are computed once, with either accuracy",
          "[app][layers][render_cache][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        // With the reference: composites computed on the CPU when the image opened serve the
        // renders on the device, since the key holds no device.
        Stack kept(Variant::device, 3 * composite_bytes, 3 * composite_bytes, messages.options());
        kept.choice = ComputeChoice{index, QStringLiteral("device under test")};
        kept.sequence();
        CHECK(kept.since_opened().middle == 0);

        Stack none(Variant::device, 0, 3 * composite_bytes, messages.options());
        none.choice = ComputeChoice{index, QStringLiteral("device under test")};
        none.sequence();
        CHECK(none.since_opened().low == 1);
        CHECK(none.since_opened().middle == 1);

        // With the fast accuracy, the middle layer's fast variant: the opening render computed
        // the reference, which a render with the variant does not take. The first preview
        // computes the variant, and the others take it.
        Stack fast(Variant::fast, 3 * composite_bytes, 3 * composite_bytes, messages.options());
        fast.choice = ComputeChoice{index, QStringLiteral("device under test")};
        fast.choice.accuracy = GpuAccuracy::fast;
        fast.sequence();
        CHECK(fast.since_opened().low == 0);
        CHECK(fast.since_opened().middle == 1);
    }
    messages.check_none();
}

TEST_CASE("layer cache: composites computed on the CPU after the device failed serve the device",
          "[app][layers][render_cache][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        // The middle layer fails on the device: the stored change renders all layers on the CPU
        // (run_on_device). The previews that ask the device again take its composites.
        Stack stack(Variant::failing_device, 0, 3 * composite_bytes, messages.options());
        stack.choice = ComputeChoice{index, QStringLiteral("device under test")};
        stack.store(0.3);
        const Counts stored = stack.since_opened();
        CHECK(stored.middle == 1);
        for (const double offset : {0.4, 0.41, 0.42}) {
            stack.preview(offset);
        }
        stack.session->end_preview(&stack.owner);
        CHECK(stack.since_opened().low == stored.low);
        CHECK(stack.since_opened().middle == stored.middle);
    }
    messages.check_none();
}

TEST_CASE("layer cache: a limit of one, two or all composites computes the layers below once",
          "[app][layers][render_cache]") {
    for (const std::size_t held : {std::size_t{1}, std::size_t{2}, std::size_t{3}}) {
        CAPTURE(held);
        Stack stack(Variant::cpu, 0, held * composite_bytes);
        stack.sequence();
        const Counts counts = stack.since_opened();
        CHECK(counts.low == 1);
        CHECK(counts.middle == 1);
        CHECK(stack.session->render_cache_memory() <= held * composite_bytes);
        // The console says it once when the limit cannot hold the composites of all layers: of
        // one composite, the render of the stored change gave up the top layer's.
        CHECK(cache_warnings(stack.environment.log) == (held == 1 ? 1U : 0U));
        stack.store(0.5);
        CHECK(cache_warnings(stack.environment.log) == (held == 1 ? 1U : 0U));
    }
}

TEST_CASE("layer cache: the quick pass computes the layers below once on its reduced copy",
          "[app][layers][render_cache][quick_preview]") {
    Stack stack(Variant::cpu, 3 * composite_bytes, 3 * composite_bytes);
    stack.session->hold_exact_preview(true);
    stack.session->set_exact_preview_delay(std::chrono::milliseconds(0));
    stack.session->show_view_area(ViewArea{0.0, 0.0, 0.3, 12, 9});
    std::vector<std::shared_ptr<const starbench::app::QuickPreview>> results;
    QObject context;
    QObject::connect(stack.session.get(), &ImageSession::quick_preview_changed, &context, [&] {
        if (auto quick = stack.session->quick_preview()) {
            results.push_back(std::move(quick));
        }
    });
    for (const double offset : {0.3, 0.31, 0.32, 0.33}) {
        const std::size_t before = results.size();
        stack.session->show_adjustment_preview(&stack.owner, stack.top_layer,
                                               stack.top.with(offset), stack.choice);
        REQUIRE(wait_until([&] { return results.size() > before; }));
    }
    // The exact pass was held: every computation was of the quick pass.
    const Counts counts = stack.since_opened();
    CHECK(counts.low == 1);
    CHECK(counts.middle == 1);
    CHECK(counts.top == 4);
    stack.session->end_preview(&stack.owner);
}

TEST_CASE("layer cache: a project opens with the limit it is given and keeps what it holds",
          "[app][layers][render_cache][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_layer_cache_project");
    Document document(starbench::app::test::linear_image(width, height, 3, 7));
    const auto& stretch = starbench::app::test::process("midtone_stretch");
    for (std::size_t i = 0; i < 3; ++i) {
        ParameterSet parameters = stretch.default_parameters();
        parameters.set("midtone", 0.2 + 0.1 * static_cast<double>(i));
        static_cast<void>(document.add_adjustment_layer(stretch, parameters, "Stretch", i + 1));
    }
    starbench::save_project(document, document.flattened_image(), directory / "layers.xisf");

    // The limit of one composite, as the budget of the main window would give it; the first
    // render keeps what it holds and nothing beyond it.
    for (const std::size_t held : {std::size_t{1}, std::size_t{3}}) {
        CAPTURE(held);
        QThreadPool loading;
        QObject receiver;
        std::optional<starbench::app::Outcome<starbench::app::LoadedImage>> outcome;
        starbench::app::OpenRequest request;
        request.render_cache_limit = held * composite_bytes;
        starbench::app::load_in_background(
            loading, &receiver,
            QString::fromStdString((directory / "layers.xisf").generic_string()),
            [&](starbench::app::Outcome<starbench::app::LoadedImage> made) {
                outcome = std::move(made);
            },
            true, request);
        REQUIRE(wait_until([&] { return outcome.has_value(); }));
        auto* loaded = std::get_if<starbench::app::LoadedImage>(&*outcome);
        REQUIRE(loaded != nullptr);
        const Document& opened = *loaded->opened.document;
        REQUIRE(opened.layer_count() == 4);
        CHECK(opened.render_cache_limit() == held * composite_bytes);
        CHECK(opened.render_cache_memory() == held * composite_bytes);
    }
}
