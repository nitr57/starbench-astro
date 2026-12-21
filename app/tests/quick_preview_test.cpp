// SPDX-License-Identifier: GPL-3.0-or-later

// The quick pass of previews of pointwise processes (quick_preview.h, ImageSession): the route
// from samples to the screen, exact at stride 1 and of the blocks' means below 50 %, the two
// passes of a preview in the session (driven by holding the exact pass back, never by waiting for
// a time), latest wins in both, the readers of the shown image, a single bright pixel that no
// longer fills a pixel of the screen, the cases that fall back to the exact preview alone, and
// that no quick result stays anywhere.

#include "app_test_support.h"
#include "display_stretch.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "quick_preview.h"
#include "test_support.h"

#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QObject>
#include <QSemaphore>
#include <QTest>

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

using starbench::DisplayBuffer;
using starbench::DisplayView;
using starbench::Document;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Point;
using starbench::PointList;
using starbench::Process;
using starbench::app::ComputeChoice;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::PixelSpan;
using starbench::app::QuickGrid;
using starbench::app::QuickPreview;
using starbench::app::StepResult;
using starbench::app::ViewArea;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

const Process& curves() { return starbench::app::test::process("curves"); }

ParameterSet curve(double middle, const char* acts_on = "each_channel") {
    ParameterSet parameters = curves().default_parameters();
    parameters.set("points", PointList{{0.0, 0.0}, {0.3, middle}, {1.0, 1.0}});
    parameters.set("acts_on", std::string(acts_on));
    return parameters;
}

const ComputeChoice cpu{std::nullopt, QStringLiteral("CPU")};

/// An image with values mostly in 0..1, some outside, and NaN and infinities where specials.
Image test_image(std::size_t width, std::size_t height, std::size_t channels, bool specials) {
    Image image = starbench::test::varied_image(width, height, channels, 17);
    if (specials) {
        starbench::test::add_special_values(image, 5);
    } else {
        for (float& sample : image.samples()) {
            if (std::isnan(sample)) {
                sample = 0.5F;
            }
        }
    }
    return image;
}

/// What render_display shows of image in the area, with the transfers (none by default),
/// outside the image 0.
std::vector<std::uint32_t> displayed(const Image& image, const ViewArea& area,
                                     std::span<const starbench::DisplayTransfer> transfers = {}) {
    std::vector<std::uint32_t> pixels(area.width * area.height, 0);
    starbench::render_display(
        image, DisplayView{.left = area.left, .top = area.top, .scale = area.scale}, transfers,
        DisplayBuffer{
            .pixels = pixels, .width = area.width, .height = area.height, .stride = area.width},
        0U);
    return pixels;
}

/// The quick result of an image without a process for the area: at stride 1 the grid's pixels,
/// which for a pointwise process are exactly what the process gives there, at a larger stride the
/// means of the grid's blocks.
QuickPreview quick_from(const Image& image, const ViewArea& area) {
    QuickPreview quick;
    quick.grid = starbench::app::quick_grid(area, image.width(), image.height());
    quick.width = image.width();
    quick.height = image.height();
    quick.result = std::make_shared<const Image>(
        quick.grid.stride == 1
            ? starbench::app::pick_pixels(image, quick.grid.columns, quick.grid.rows)
            : starbench::app::block_means(image, quick.grid.columns, quick.grid.rows,
                                          quick.grid.stride));
    return quick;
}

std::vector<std::uint32_t> converted(const QuickPreview& quick, const ViewArea& area,
                                     std::size_t* missed = nullptr,
                                     std::span<const starbench::DisplayTransfer> transfers = {}) {
    std::vector<std::uint32_t> pixels(area.width * area.height, 0);
    const std::size_t not_written =
        starbench::app::convert_quick(quick, area, pixels, area.width, transfers);
    if (missed != nullptr) {
        *missed = not_written;
    }
    return pixels;
}

std::uint32_t level(float sample) {
    const float clipped = sample <= 0.0F ? 0.0F : (sample >= 1.0F ? 1.0F : sample);
    return static_cast<std::uint32_t>(static_cast<double>(clipped) * 255.0 + 0.5);
}

/// The channel c (0 red, 1 green, 2 blue) of a pixel 0xffRRGGBB.
std::uint32_t channel_of(std::uint32_t pixel, std::size_t c) {
    return (pixel >> (16U - 8U * c)) & 0xFFU;
}

/// Counts the pixels of quick (on an image without NaN) whose channels do not lie between the
/// darkest and the brightest of the image's samples in their spans widened by reach on each
/// side, converted to 8 bits. A block that starts in a span, or that holds it, lies within the
/// span widened by the stride less one.
std::size_t outside_bound(const Image& exact, const ViewArea& area,
                          const std::vector<std::uint32_t>& quick, std::size_t reach) {
    const auto columns =
        starbench::app::view_spans(area.width, area.left, area.scale, exact.width());
    const auto rows = starbench::app::view_spans(area.height, area.top, area.scale, exact.height());
    std::size_t outside = 0;
    for (std::size_t j = 0; j < area.height; ++j) {
        for (std::size_t i = 0; i < area.width; ++i) {
            if (columns[i].empty() || rows[j].empty()) {
                continue;
            }
            for (std::size_t c = 0; c < 3; ++c) {
                std::uint32_t low = 255;
                std::uint32_t high = 0;
                const std::size_t top = rows[j].begin - std::min(rows[j].begin, reach);
                const std::size_t bottom = std::min(exact.height(), rows[j].end + reach);
                const std::size_t left = columns[i].begin - std::min(columns[i].begin, reach);
                const std::size_t right = std::min(exact.width(), columns[i].end + reach);
                for (std::size_t y = top; y < bottom; ++y) {
                    for (std::size_t x = left; x < right; ++x) {
                        const std::uint32_t value = level(exact.at(x, y, c));
                        low = std::min(low, value);
                        high = std::max(high, value);
                    }
                }
                const std::uint32_t shown = channel_of(quick[j * area.width + i], c);
                if (shown < low || shown > high) {
                    ++outside;
                }
            }
        }
    }
    return outside;
}

/// Records the quick results a session shows.
struct QuickRecorder {
    explicit QuickRecorder(ImageSession& session) {
        QObject::connect(&session, &ImageSession::quick_preview_changed, &context,
                         [this, &session] {
                             if (auto quick = session.quick_preview()) {
                                 results.push_back(std::move(quick));
                             }
                         });
    }
    QObject context;
    std::vector<std::shared_ptr<const QuickPreview>> results;
};

/// Runs a step of the session and waits for its end.
StepResult run(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    std::optional<StepResult> outcome;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* from, const StepResult& result) {
                         if (from == &owner) {
                             outcome = result;
                         }
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return outcome.has_value() && !session.busy(); }));
    return *outcome;
}

/// The exact preview of the process on the session's document: the step on a copy, rendered.
Image exact_preview(const ImageSession& session, const ParameterSet& parameters) {
    Document copy = session.document();
    copy.apply(curves(), parameters);
    return *copy.render();
}

/// Waits until the exact result of the latest request is shown.
void wait_for_exact(ImageSession& session) {
    REQUIRE(wait_until([&] {
        return session.shown().preview_result && !session.preview_busy() && !session.shown().quick;
    }));
}

/// The pixels of the quick result's grid of an image.
Image on_grid(const Image& image, const QuickPreview& quick) {
    return starbench::app::pick_pixels(image, quick.grid.columns, quick.grid.rows);
}

/// What the quick pass gives for Curves with the parameters on the session's document: at stride
/// 1 the exact result at the grid's pixels, at a larger stride Curves on the means of the grid's
/// blocks, rendered.
Image quick_expected(const ImageSession& session, const ParameterSet& parameters,
                     const QuickPreview& quick) {
    if (quick.grid.stride == 1) {
        return on_grid(exact_preview(session, parameters), quick);
    }
    Document reduced = starbench::app::test::reduced_to_blocks(session.document(), quick.grid);
    reduced.apply(curves(), parameters);
    return *reduced.render();
}

const ViewArea fitted{0.0, 0.0, 0.3, 60, 45};

} // namespace

TEST_CASE("quick preview: the quick picture takes the view's route from samples to the screen",
          "[app][quick_preview]") {
    const Image exact = test_image(211, 157, 3, true);
    // Stride 1, from 50 % on, with fractional positions and parts outside the image: every
    // pixel of the view as render_display shows it, bit for bit.
    for (const ViewArea& area :
         {ViewArea{-3.3, 2.7, 0.5, 120, 90}, ViewArea{10.25, 5.5, 0.73, 100, 80},
          ViewArea{0.0, 0.0, 1.0, 211, 157}, ViewArea{50.5, 20.25, 2.5, 90, 70},
          ViewArea{100.1, 80.9, 4.0, 60, 50}, ViewArea{-10.0, -10.0, 1.0, 250, 200}}) {
        CAPTURE(area.left, area.top, area.scale);
        const QuickPreview quick = quick_from(exact, area);
        CHECK(quick.grid.stride == 1);
        CHECK(quick.exact_on_screen());
        std::size_t missed = 1;
        CHECK(converted(quick, area, &missed) == displayed(exact, area));
        CHECK(missed == 0);
        // With the transfers of a display stretch, as the view applies them: also bit for bit.
        for (const std::vector<starbench::DisplayTransfer>& transfers :
             {std::vector<starbench::DisplayTransfer>(3,
                                                      starbench::DisplayTransfer{0.01, 0.2, 0.9}),
              std::vector<starbench::DisplayTransfer>{
                  {0.0, 0.1, 1.0}, {0.02, 0.3, 0.95, -0.1, 1.2}, starbench::DisplayTransfer{}}}) {
            missed = 1;
            CHECK(converted(quick, area, &missed, transfers) == displayed(exact, area, transfers));
            CHECK(missed == 0);
        }
        // Transfers that do not fit the result write nothing.
        const std::vector<starbench::DisplayTransfer> one(1);
        missed = 0;
        CHECK(converted(quick, area, &missed, one) ==
              std::vector<std::uint32_t>(area.width * area.height, 0));
        CHECK(missed == area.width * area.height);
    }

    // Below 50 %: the means of the blocks that start in each span (or hold it), so within the
    // darkest and brightest samples of the span widened by the stride less one, and every pixel
    // covered, at many random views.
    const Image smooth = test_image(211, 157, 3, false);
    std::mt19937 generator(3);
    std::uniform_real_distribution<double> scale(0.04, 0.499);
    std::uniform_real_distribution<double> offset(-30.0, 120.0);
    for (int run = 0; run < 60; ++run) {
        const ViewArea area{offset(generator), offset(generator), scale(generator), 37, 29};
        CAPTURE(area.left, area.top, area.scale);
        const QuickPreview quick = quick_from(smooth, area);
        CHECK(quick.grid.stride == starbench::app::quick_stride(area.scale));
        CHECK(quick.grid.stride >= 2);
        CHECK_FALSE(quick.exact_on_screen());
        std::size_t missed = 1;
        const auto pixels = converted(quick, area, &missed);
        CHECK(missed == 0);
        CHECK(outside_bound(smooth, area, pixels, quick.grid.stride - 1) == 0);
    }

    // At the view's whole ratios 1:k the spans are the blocks: without a transfer, which would
    // act on the means rather than on each sample, the picture of the blocks' means is the exact
    // one within a level (the means are rounded to 32 bits before they are shown), for samples
    // within 0 to 1.
    Image inside = smooth;
    for (float& sample : inside.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    for (const std::size_t k : {std::size_t{3}, std::size_t{4}, std::size_t{5}, std::size_t{8}}) {
        for (const double left : {0.0, 2.0 * static_cast<double>(k)}) {
            CAPTURE(k, left);
            const ViewArea area{left, static_cast<double>(k), 1.0 / static_cast<double>(k),
                                211 / k - 1, 157 / k - 2};
            const QuickPreview quick = quick_from(inside, area);
            REQUIRE(quick.grid.stride == k);
            std::size_t missed = 1;
            const auto pixels = converted(quick, area, &missed);
            CHECK(missed == 0);
            const auto shown = displayed(inside, area);
            int largest = 0;
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                for (std::size_t c = 0; c < 3; ++c) {
                    largest =
                        std::max(largest, std::abs(static_cast<int>(channel_of(pixels[i], c)) -
                                                   static_cast<int>(channel_of(shown[i], c))));
                }
            }
            CHECK(largest <= 1);
        }
    }
}

TEST_CASE("quick preview: a grid serves the views it covers at its stride",
          "[app][quick_preview]") {
    const ViewArea area{400.0, 300.0, 1.0, 200, 100};
    const QuickGrid grid = starbench::app::quick_grid(area, 2000, 1000);
    // A margin of an eighth of the view on each side.
    CHECK(grid.left == 375);
    CHECK(grid.right == 625);
    CHECK(grid.top == 287);
    CHECK(grid.bottom == 413);
    CHECK(starbench::app::grid_serves(grid, area, 2000, 1000));
    // A pan within the margin needs nothing new; beyond it, or another stride, does.
    CHECK(starbench::app::grid_serves(grid, ViewArea{420.0, 310.0, 1.0, 200, 100}, 2000, 1000));
    CHECK_FALSE(
        starbench::app::grid_serves(grid, ViewArea{500.0, 300.0, 1.0, 200, 100}, 2000, 1000));
    CHECK_FALSE(
        starbench::app::grid_serves(grid, ViewArea{400.0, 300.0, 0.3, 200, 100}, 2000, 1000));
    // Below 50 % the grid is of whole blocks of the stride: they start at its multiples, from the
    // one at or before the margin's start, and the last ones are cut at the image's edge.
    const QuickGrid whole = starbench::app::quick_grid(ViewArea{0.0, 0.0, 0.2, 50, 50}, 23, 17);
    CHECK(whole.stride == 5);
    CHECK(whole.columns == std::vector<std::size_t>{0, 5, 10, 15, 20});
    CHECK(whole.rows == std::vector<std::size_t>{0, 5, 10, 15});
    CHECK(whole.right == 23);
    CHECK(whole.bottom == 17);
    const QuickGrid part = starbench::app::quick_grid(ViewArea{40.0, 0.0, 0.25, 20, 20}, 400, 300);
    CHECK(part.stride == 4);
    CHECK(part.left == 28);
    CHECK(part.right == 132);
    CHECK(part.columns.front() == 28);
    CHECK(part.columns.back() == 128);
    CHECK(part.top == 0);
    CHECK(part.bottom == 92);
    CHECK(starbench::app::grid_serves(part, ViewArea{40.0, 0.0, 0.25, 20, 20}, 400, 300));
    // The whole ratios of the view have their own stride.
    CHECK(starbench::app::quick_stride(1.0 / 3.0) == 3);
    CHECK(starbench::app::quick_stride(0.25) == 4);
    CHECK(starbench::app::quick_stride(0.125) == 8);
    CHECK(starbench::app::quick_stride(0.3) == 3);
    CHECK(starbench::app::quick_stride(0.5) == 1);
    CHECK(starbench::app::quick_stride(0.49) == 2);
    CHECK(starbench::app::quick_grid(ViewArea{30.0, 0.0, 1.0, 10, 10}, 23, 17).empty());
}

TEST_CASE("quick preview: the quick result is shown first and the exact one replaces it",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    for (const char* acts_on : {"each_channel", "luminance"}) {
        CAPTURE(acts_on);
        auto session = environment.session(test_image(240, 180, 3, true));
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        session->set_exact_preview_delay(std::chrono::milliseconds(0));
        for (const ViewArea& area :
             {fitted, ViewArea{20.5, 10.25, 1.0, 100, 80}, ViewArea{60.0, 40.0, 4.0, 120, 90}}) {
            CAPTURE(area.scale);
            session->show_view_area(area);
            const ParameterSet parameters = curve(0.45 + area.scale / 100.0, acts_on);
            const std::size_t before = recorder.results.size();
            session->show_preview(&owner, curves(), parameters, cpu);
            REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
            // Held: the quick result alone, the preview busy.
            const auto quick = session->quick_preview();
            REQUIRE(quick);
            CHECK(session->shown().quick);
            CHECK(session->preview_busy());
            CHECK(session->shown().preview);
            const Image exact = exact_preview(*session, parameters);
            CHECK(identical(*quick->result, quick_expected(*session, parameters, *quick)));
            CHECK(quick->exact_on_screen() == (area.scale >= 0.5));
            const auto quick_pixels = converted(*quick, area);
            if (area.scale >= 0.5) {
                CHECK(quick_pixels == displayed(exact, area));
            }

            session->hold_exact_preview(false);
            wait_for_exact(*session);
            CHECK_FALSE(session->quick_preview());
            CHECK(identical(*session->shown().image, exact));
            session->hold_exact_preview(true);
        }
        session->end_preview(&owner);
    }
}

TEST_CASE("quick preview: latest wins in both passes", "[app][quick_preview]") {
    SessionEnvironment environment;
    auto session = environment.session(test_image(300, 200, 3, false));
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->set_exact_preview_delay(std::chrono::milliseconds(0));
    session->show_view_area(fitted);
    // Three requests before any result can come back: only the last one's result is shown.
    for (const double middle : {0.35, 0.5, 0.65}) {
        session->show_preview(&owner, curves(), curve(middle), cpu);
    }
    const Image last = exact_preview(*session, curve(0.65));
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    for (const auto& quick : recorder.results) {
        CHECK(identical(*quick->result, quick_expected(*session, curve(0.65), *quick)));
    }
    // The exact pass, released, computes the last request only.
    session->hold_exact_preview(false);
    wait_for_exact(*session);
    CHECK(identical(*session->shown().image, last));

    // A newer request while the exact pass runs: its result is never shown.
    session->set_exact_preview_delay(std::chrono::milliseconds(0));
    session->show_preview(&owner, curves(), curve(0.2), cpu);
    REQUIRE(wait_until([&] { return session->preview_busy() && !recorder.results.empty(); }));
    session->show_preview(&owner, curves(), curve(0.8), cpu);
    wait_for_exact(*session);
    CHECK(identical(*session->shown().image, exact_preview(*session, curve(0.8))));
}

TEST_CASE("quick preview: a view moved away and back keeps the result that serves it",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    environment.pool.setMaxThreadCount(1);
    auto session = environment.session(test_image(900, 120, 3, false));
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    const ViewArea here{0.0, 0.0, 1.0, 100, 80};
    const ViewArea there{700.0, 0.0, 1.0, 100, 80};
    const auto serves = [&](const ViewArea& area) {
        return starbench::app::grid_serves(session->quick_preview()->grid, area, 900, 120);
    };
    session->show_view_area(here);
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    REQUIRE(wait_until([&] { return recorder.results.size() == 1; }));
    REQUIRE(serves(here));
    REQUIRE_FALSE(serves(there));

    // The other area is asked for and left again before it could be computed.
    auto gate = std::make_shared<QSemaphore>();
    environment.pool.start([gate] { gate->acquire(); });
    session->show_view_area(there);
    const auto edge = session->quick_preview()->grid.right;
    const auto across = session->shown_samples(QRect(static_cast<int>(edge) - 1, 0, 2, 1));
    CHECK(across.at(0, 0) == session->quick_preview()->result->at(edge - 1, 0));
    CHECK(across.at(1, 0) == session->image()->at(edge, 0));
    const auto sample = session->shown_samples(QRect(710, 0, 1, 1));
    CHECK(sample.at(0, 0, 0) == session->image()->at(710, 0, 0));
    session->show_view_area(here);
    SECTION("its late result does not replace the one shown") {
        gate->release();
        environment.pool.waitForDone();
        QCoreApplication::processEvents();
        CHECK(recorder.results.size() == 1);
        CHECK(serves(here));
    }
    SECTION("going there once more computes it") {
        session->show_view_area(there);
        gate->release();
        REQUIRE(wait_until([&] { return recorder.results.size() >= 2; }));
        CHECK(serves(there));
        CHECK(identical(*session->quick_preview()->result,
                        quick_expected(*session, curve(0.6), *session->quick_preview())));
    }
}

TEST_CASE("quick preview: a selection is covered, taken at the same pixels",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    const Image image = test_image(160, 120, 3, true);
    auto session = environment.session(image);
    // Weights from a varied grey image, inverted.
    Image weights = test_image(160, 120, 1, false);
    for (float& sample : weights.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    run(*session, [&](QObject* owner) {
        return session->set_selection_from_image(owner, std::make_shared<const Image>(weights),
                                                 QStringLiteral("weights"));
    });
    run(*session, [&](QObject* owner) { return session->invert_selection(owner); });
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(ViewArea{5.5, 3.25, 1.0, 100, 80});
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    const Image exact = exact_preview(*session, curve(0.6));
    CHECK(identical(*session->quick_preview()->result, on_grid(exact, *session->quick_preview())));
    CHECK(session->shown().selection.weights);
    // The selection switched off: the process acts everywhere, in both passes.
    run(*session, [&](QObject* step) { return session->set_selection_enabled(step, false); });
    REQUIRE(wait_until([&] { return recorder.results.size() >= 2; }));
    const Image everywhere = exact_preview(*session, curve(0.6));
    CHECK(identical(*session->quick_preview()->result,
                    on_grid(everywhere, *session->quick_preview())));
    session->hold_exact_preview(false);
    wait_for_exact(*session);
    CHECK(identical(*session->shown().image, everywhere));
}

TEST_CASE("quick preview: where it cannot be right the preview is computed as before",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    const Image image = test_image(120, 90, 3, false);
    const Process& noise = starbench::app::test::process("wavelet_noise_reduction");
    const Process& stars = starbench::app::test::process("brightness_selection");

    struct Case {
        const char* name;
        std::function<void(ImageSession&)> prepare;
        std::function<void(ImageSession&, QObject&)> preview;
        /// The process and parameters of the exact preview to compare with; null for none.
        const Process* process;
        ParameterSet parameters;
    };
    const auto curves_preview = [](ImageSession& session, QObject& owner) {
        session.show_preview(&owner, curves(), curve(0.6), cpu);
    };
    const std::vector<Case> cases{
        {"no view has said what it shows", [](ImageSession&) {}, curves_preview, &curves(),
         curve(0.6)},
        {"an adjustment layer above the target that a reduced copy would mislead",
         [&](ImageSession& session) {
             run(session, [&](QObject* owner) {
                 return session.add_adjustment_layer(owner, noise, noise.default_parameters());
             });
             const auto bottom = session.document().layer_ids().front();
             REQUIRE(session.set_active_layer(nullptr, bottom));
         },
         curves_preview, &curves(), curve(0.6)},
        {"the preview resolution Full",
         [](ImageSession& session) {
             session.set_preview_resolution(starbench::app::PreviewResolution::full);
         },
         curves_preview, &curves(), curve(0.6)},
        {"a process that a reduced copy would mislead", [](ImageSession&) {},
         [&](ImageSession& session, QObject& owner) {
             session.show_preview(&owner, noise, noise.default_parameters(), cpu);
         },
         &noise, noise.default_parameters()},
        {"a process that makes a selection", [](ImageSession&) {},
         [&](ImageSession& session, QObject& owner) {
             session.show_preview(&owner, stars, stars.default_parameters(), cpu);
         },
         nullptr, stars.default_parameters()},
    };
    for (const Case& test : cases) {
        CAPTURE(test.name);
        auto session = environment.session(image);
        test.prepare(*session);
        QuickRecorder recorder(*session);
        QObject owner;
        // Held back, the exact pass would never come; a preview without a quick pass does not wait
        // for it.
        session->hold_exact_preview(true);
        if (std::string(test.name) != "no view has said what it shows") {
            session->show_view_area(fitted);
        }
        test.preview(*session, owner);
        REQUIRE(wait_until(
            [&] { return session->shown().preview_result && !session->preview_busy(); }));
        CHECK(recorder.results.empty());
        CHECK_FALSE(session->shown().quick);
        // Still the exact preview: the step on a copy of the document, rendered.
        if (test.process != nullptr) {
            Document copy = session->document();
            copy.apply(*test.process, test.parameters);
            CHECK(identical(*session->shown().image, *copy.render()));
        }
        session->end_preview(&owner);
    }
}

TEST_CASE("quick preview: a full preview that was asked for is not a rule for the next ones",
          "[app][quick_preview]") {
    using starbench::app::full_preview_waits;
    // Never asked: the budget decides.
    CHECK_FALSE(full_preview_waits(1.9, 2.0, false));
    CHECK(full_preview_waits(2.1, 2.0, false));
    // Asked once and it took nearly the budget: it waits to be asked again.
    CHECK(full_preview_waits(1.9, 2.0, true));
    CHECK(full_preview_waits(0.6, 2.0, true));
    // Asked once and the estimate proved far too high: it follows on its own.
    CHECK_FALSE(full_preview_waits(0.5, 2.0, true));
    CHECK_FALSE(full_preview_waits(0.1, 2.0, true));
}

TEST_CASE("quick preview: a hidden adjustment layer that a reduced copy would mislead does not "
          "hold it back",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    const Process& noise = starbench::app::test::process("wavelet_noise_reduction");
    auto session = environment.session(test_image(240, 180, 3, true));
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, noise, noise.default_parameters());
    });
    const auto ids = session->document().layer_ids();
    const auto bottom = ids.front();
    const auto layer = ids.back();
    REQUIRE(session->document().layer(layer).kind() == starbench::LayerKind::adjustment);
    run(*session, [&](QObject* owner) { return session->set_layer_visible(owner, layer, false); });
    REQUIRE(session->set_active_layer(nullptr, bottom));

    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->set_exact_preview_delay(std::chrono::milliseconds(0));
    session->show_view_area(fitted);
    const ParameterSet parameters = curve(0.6);
    session->show_preview(&owner, curves(), parameters, cpu);
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    const auto quick = session->quick_preview();
    REQUIRE(quick);
    CHECK(session->shown().quick);
    CHECK(identical(*quick->result, quick_expected(*session, parameters, *quick)));
    const Image exact = exact_preview(*session, parameters);
    session->hold_exact_preview(false);
    wait_for_exact(*session);
    CHECK(identical(*session->shown().image, exact));
    session->end_preview(&owner);

    // Shown again, the layer decides as before: the exact preview alone.
    run(*session, [&](QObject* owner_of_run) {
        return session->set_layer_visible(owner_of_run, layer, true);
    });
    const std::size_t before = recorder.results.size();
    session->show_preview(&owner, curves(), parameters, cpu);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    CHECK(recorder.results.size() == before);
    CHECK_FALSE(session->shown().quick);
    session->end_preview(&owner);
}

TEST_CASE("quick preview: a process that measures the whole image is previewed on all of it",
          "[app][quick_preview]") {
    // Dynamic Range Compression scales by the extremes of a measure over the whole image and
    // balances by its median, so the part of the image a view shows cannot be computed alone.
    // Its preview, while the view shows a small part at 200 %, is the step on the whole document.
    SessionEnvironment environment;
    const Image image = test_image(120, 90, 3, false);
    const Process& compression = starbench::app::test::process("dynamic_range_compression");
    REQUIRE_FALSE(compression.declaration().pointwise);
    ParameterSet parameters = compression.default_parameters();
    parameters.set("layers", std::int64_t{4});
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    const ViewArea part{30.0, 20.0, 2.0, 40, 30};
    session->show_view_area(part);
    session->show_preview(&owner, compression, parameters, cpu);
    REQUIRE(
        wait_until([&] { return session->shown().preview_result && !session->preview_busy(); }));
    CHECK(recorder.results.empty());
    CHECK_FALSE(session->shown().quick);
    Document copy = session->document();
    copy.apply(compression, parameters);
    const auto whole = copy.render();
    CHECK(identical(*session->shown().image, *whole));
    // The part shown, treated alone, would look different.
    Image alone(20, 15, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 15; ++y) {
            for (std::size_t x = 0; x < 20; ++x) {
                alone.plane(c)[y * 20 + x] = image.plane(c)[(y + 20) * 120 + x + 30];
            }
        }
    }
    compression.apply(alone, parameters);
    double largest = 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 15; ++y) {
            for (std::size_t x = 0; x < 20; ++x) {
                const float a = alone.plane(c)[y * 20 + x];
                const float b = whole->plane(c)[(y + 20) * 120 + x + 30];
                largest = std::max(largest, std::abs(static_cast<double>(a) - b));
            }
        }
    }
    CHECK(largest > 0.01);
    session->end_preview(&owner);
}

TEST_CASE("quick preview: ending, undo, redo, Apply and closing leave no trace",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    const Image image = test_image(200, 150, 3, false);
    auto session = environment.session(image);
    const auto original = session->image();
    const Process& balance = starbench::app::test::process("colour_balance");
    ParameterSet gains = balance.default_parameters();
    gains.set("red", 1.2);
    run(*session, [&](QObject* owner) { return session->apply(owner, balance, gains, cpu); });
    const auto opened = session->image();
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(fitted);

    const auto quick_of = [&](const ParameterSet& parameters) {
        const std::size_t before = recorder.results.size();
        session->show_preview(&owner, curves(), parameters, cpu);
        REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
        REQUIRE(session->shown().quick);
    };

    // Ending the preview during the quick pass shows the image as it is.
    quick_of(curve(0.6));
    session->end_preview(&owner);
    CHECK_FALSE(session->quick_preview());
    CHECK_FALSE(session->shown().quick);
    CHECK(session->shown().image == opened);
    CHECK_FALSE(session->preview_busy());

    // Undo during the quick pass: the preview is computed again from the earlier state.
    quick_of(curve(0.6));
    run(*session, [&](QObject* owner_of_step) { return session->undo(owner_of_step); });
    REQUIRE(wait_until([&] {
        const auto quick = session->quick_preview();
        return quick && identical(*quick->result, quick_expected(*session, curve(0.6), *quick));
    }));
    CHECK(identical(*session->image(), *original));
    // Redo likewise.
    run(*session, [&](QObject* owner_of_step) { return session->redo(owner_of_step); });
    REQUIRE(wait_until([&] {
        const auto quick = session->quick_preview();
        return quick && identical(*quick->result, quick_expected(*session, curve(0.6), *quick));
    }));

    // A copy of the image during the quick pass is the document's state.
    std::unique_ptr<ImageSession> copy(session->make_copy(QStringLiteral("copy")));
    CHECK(copy->image() == session->image());
    CHECK_FALSE(copy->shown().quick);

    // Apply during the quick pass computes the step with the reference; the preview ends.
    const Image expected = exact_preview(*session, curve(0.7));
    quick_of(curve(0.7));
    run(*session, [&](QObject* owner_of_step) {
        return session->apply(owner_of_step, curves(), curve(0.7), cpu);
    });
    CHECK(identical(*session->image(), expected));
    CHECK_FALSE(session->quick_preview());
    CHECK_FALSE(session->shown().quick);
    CHECK(session->shown().image == session->image());

    // Apply while the exact pass runs; then closing the image during the quick pass.
    session->hold_exact_preview(false);
    session->set_exact_preview_delay(std::chrono::milliseconds(0));
    session->show_preview(&owner, curves(), curve(0.3), cpu);
    const Image again = exact_preview(*session, curve(0.3));
    run(*session, [&](QObject* owner_of_step) {
        return session->apply(owner_of_step, curves(), curve(0.3), cpu);
    });
    CHECK(identical(*session->image(), again));
    CHECK_FALSE(session->preview_busy());
    session->hold_exact_preview(true);
    session->show_preview(&owner, curves(), curve(0.5), cpu);
    session.reset();
    environment.pool.waitForDone();
}

TEST_CASE("quick preview: the readers of the shown image read the values of the quick state",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    const Image image = test_image(160, 120, 3, true);
    auto owned = environment.session(image);
    ImageSession& session = *owned;
    ImageWindow window(owned.release());
    window.view().set_display_stretch(true);
    window.resize(400, 300);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.view().set_scale_at_centre(0.35);
    QTest::qWait(0);
    QuickRecorder recorder(session);
    QObject owner;
    session.hold_exact_preview(true);
    const QPoint point = window.view().rect().center() + QPoint(3, 1);
    QTest::mouseMove(&window.view(), point);
    REQUIRE(wait_until([&] { return window.pointer_text().startsWith(QStringLiteral("x ")); }));
    const QString before = window.pointer_text();

    session.show_preview(&owner, curves(), curve(0.7, "luminance"), cpu);
    REQUIRE(wait_until([&] { return !recorder.results.empty(); }));
    REQUIRE(session.shown().quick);
    const QString quick_text = window.pointer_text();
    CHECK(quick_text != before);
    CHECK(quick_text.contains(QStringLiteral("preview")));
    // The samples the readers take: those of the exact result, also between the grid's pixels.
    const Image exact = exact_preview(session, curve(0.7, "luminance"));
    for (const QRect& area :
         {QRect(0, 0, 1, 1), QRect(57, 33, 1, 1), QRect(158, 119, 5, 5), QRect(10, 11, 5, 5)}) {
        const Image samples = session.shown_samples(area);
        const QRect clipped = area.intersected(QRect(0, 0, 160, 120));
        std::vector<std::size_t> columns;
        std::vector<std::size_t> rows;
        for (int x = clipped.left(); x <= clipped.right(); ++x) {
            columns.push_back(static_cast<std::size_t>(x));
        }
        for (int y = clipped.top(); y <= clipped.bottom(); ++y) {
            rows.push_back(static_cast<std::size_t>(y));
        }
        CHECK(identical(samples, starbench::app::pick_pixels(exact, columns, rows)));
    }
    // The display stretch is that of the document's state, as for the exact result.
    const starbench::app::DisplayStretch stretch = window.view().shown_display_stretch();
    CHECK(stretch.on);
    CHECK(stretch.transfers ==
          starbench::app::choose_display_stretch(true, *session.statistics(), 3).transfers);

    session.hold_exact_preview(false);
    wait_for_exact(session);
    QTest::mouseMove(&window.view(), point);
    REQUIRE(wait_until([&] { return window.pointer_text() == quick_text; }));
}

TEST_CASE("quick preview: a single bright pixel adds its share to its block and fills no pixel "
          "of the screen",
          "[app][quick_preview]") {
    // A hot pixel on a flat background, on the grid of every stride: a single sample of the grid
    // would show it at full brightness in a whole pixel of the screen; the mean of its block shows
    // it as the exact picture does.
    SessionEnvironment environment;
    Image image(160, 120, 3);
    for (float& sample : image.samples()) {
        sample = 0.1F;
    }
    for (std::size_t c = 0; c < 3; ++c) {
        image.at(48, 24, c) = 1.0F;
    }
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    for (const std::size_t k : {std::size_t{3}, std::size_t{4}, std::size_t{8}}) {
        CAPTURE(k);
        const ViewArea area{0.0, 0.0, 1.0 / static_cast<double>(k), 160 / k, 120 / k};
        session->show_view_area(area);
        const std::size_t before = recorder.results.size();
        const ParameterSet parameters = curve(0.3 + 0.01 * static_cast<double>(k));
        session->show_preview(&owner, curves(), parameters, cpu);
        REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
        const auto quick = session->quick_preview();
        REQUIRE(quick);
        REQUIRE(quick->grid.stride == k);
        CHECK(identical(*quick->result, quick_expected(*session, parameters, *quick)));
        const Image exact = exact_preview(*session, parameters);
        const std::vector<std::uint32_t> shown = converted(*quick, area);
        const std::vector<std::uint32_t> expected = displayed(exact, area);
        const std::size_t at = (24 / k) * area.width + 48 / k;
        for (std::size_t c = 0; c < 3; ++c) {
            // Far from full brightness, and the exact picture's level within a few: the curve
            // acts on the mean rather than on each sample.
            CHECK(channel_of(shown[at], c) < 128);
            CHECK(std::abs(static_cast<int>(channel_of(shown[at], c)) -
                           static_cast<int>(channel_of(expected[at], c))) <= 4);
        }
        // The readout gives the step's value of the pixel, not its block's.
        CHECK(session->shown_samples(QRect(48, 24, 1, 1)).at(0, 0, 1) == exact.at(48, 24, 1));
        CHECK(session->shown_samples(QRect(48, 24, 1, 1)).at(0, 0, 1) > 0.9F);
    }
    session->end_preview(&owner);
}

TEST_CASE("quick preview: the view shows the quick result as the exact one at three zooms and "
          "after a pan, and the blocks' means at 1:4",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    const Image image = test_image(400, 300, 3, false);
    auto owned = environment.session(image);
    ImageSession& session = *owned;
    ImageView view(session);
    view.resize(200, 150);
    QuickRecorder recorder(session);
    QObject owner;
    session.hold_exact_preview(true);
    session.set_exact_preview_delay(std::chrono::milliseconds(0));
    double middle = 0.4;
    bool reduced = false;

    struct Zoom {
        const char* name;
        std::function<void()> set;
    };
    const std::vector<Zoom> zooms{
        {"fit", [&] { view.zoom_to_fit(); }},
        {"1:1", [&] { view.set_scale_at_centre(1.0); }},
        {"400 %", [&] { view.set_scale_at_centre(4.0); }},
        {"1:4", [&] { view.set_scale_at_centre(0.25); }},
        {"pan at 1:1",
         [&] {
             view.set_scale_at_centre(1.0);
             view.center_on(QPointF(330.5, 240.25));
         }},
    };
    for (const Zoom& zoom : zooms) {
        CAPTURE(zoom.name);
        zoom.set();
        (void)view.converted();
        middle += 0.05;
        const std::size_t before = recorder.results.size();
        session.show_preview(&owner, curves(), curve(middle), cpu);
        REQUIRE(wait_until([&] {
            (void)view.converted();
            return recorder.results.size() > before;
        }));
        const QImage quick = view.converted();
        CHECK(session.shown().quick);
        const auto shown_quick = session.quick_preview();
        REQUIRE(shown_quick);
        const ParameterSet parameters = curve(middle);
        session.hold_exact_preview(false);
        wait_for_exact(session);
        const QImage exact = view.converted();
        session.hold_exact_preview(true);
        REQUIRE(quick.size() == exact.size());
        if (view.scale() >= 0.5) {
            CHECK(quick == exact);
        } else {
            reduced = true;
            CHECK(shown_quick->grid.stride == 4);
            // Curves on the blocks' means, drawn by the route: converted over the view's own
            // picture it writes every pixel on the image and changes none.
            CHECK(
                identical(*shown_quick->result, quick_expected(session, parameters, *shown_quick)));
            const ViewArea area{view.origin().x(), view.origin().y(), view.scale(),
                                static_cast<std::size_t>(quick.width()),
                                static_cast<std::size_t>(quick.height())};
            std::vector<std::uint32_t> pixels(area.width * area.height);
            for (std::size_t j = 0; j < area.height; ++j) {
                for (std::size_t i = 0; i < area.width; ++i) {
                    pixels[j * area.width + i] =
                        quick.pixel(static_cast<int>(i), static_cast<int>(j));
                }
            }
            const std::vector<std::uint32_t> drawn = pixels;
            CHECK(starbench::app::convert_quick(*shown_quick, area, pixels, area.width) == 0);
            CHECK(pixels == drawn);
        }
    }
    CHECK(reduced);

    // A pan beyond the grid during the quick pass asks for a quick result of the new area.
    view.set_scale_at_centre(1.0);
    view.center_on(QPointF(50.0, 40.0));
    (void)view.converted();
    session.show_preview(&owner, curves(), curve(0.9), cpu);
    REQUIRE(wait_until([&] {
        (void)view.converted();
        return session.quick_preview() != nullptr;
    }));
    view.center_on(QPointF(340.0, 250.0));
    (void)view.converted();
    const ViewArea panned{view.origin().x(), view.origin().y(), 1.0, 200, 150};
    REQUIRE(wait_until([&] {
        (void)view.converted();
        const auto quick = session.quick_preview();
        return quick && starbench::app::grid_serves(quick->grid, panned, 400, 300);
    }));
    const QImage quick = view.converted();
    session.hold_exact_preview(false);
    wait_for_exact(session);
    CHECK(view.converted() == quick);
}

TEST_CASE("quick preview: with the display stretch on, the quick picture is the exact one",
          "[app][quick_preview][display]") {
    SessionEnvironment environment;
    // A dim linear image, which the display stretch brightens.
    auto owned = environment.session(starbench::app::test::linear_image(400, 300, 3, 4));
    ImageSession& session = *owned;
    ImageView view(session);
    view.resize(200, 150);
    view.set_display_stretch(true);
    const std::vector<starbench::DisplayTransfer> before = view.shown_display_stretch().transfers;
    REQUIRE_FALSE(before.empty());
    QuickRecorder recorder(session);
    QObject owner;
    session.hold_exact_preview(true);
    session.set_exact_preview_delay(std::chrono::milliseconds(0));
    double middle = 0.4;
    for (const double scale : {1.0, 4.0}) {
        CAPTURE(scale);
        view.set_scale_at_centre(scale);
        (void)view.converted();
        middle += 0.1;
        const std::size_t results = recorder.results.size();
        session.show_preview(&owner, curves(), curve(middle), cpu);
        REQUIRE(wait_until([&] {
            (void)view.converted();
            return recorder.results.size() > results;
        }));
        REQUIRE(session.shown().quick);
        // The transfers of the state the preview starts from, known before any result.
        CHECK(view.shown_display_stretch().transfers == before);
        const QImage quick = view.converted();
        session.hold_exact_preview(false);
        wait_for_exact(session);
        CHECK(view.shown_display_stretch().transfers == before);
        const QImage exact = view.converted();
        session.hold_exact_preview(true);
        REQUIRE(quick.size() == exact.size());
        CHECK(quick == exact);
    }
    session.end_preview(&owner);
}

TEST_CASE("quick preview: pending settings leave the displayed readout alone",
          "[app][quick_preview]") {
    SessionEnvironment environment;
    environment.pool.setMaxThreadCount(1);
    Image image(400, 320, 3);
    std::ranges::fill(image.samples(), 0.3F);
    auto session = environment.session(image);
    bool adjustment = false;
    SECTION("pixel layer") {}
    SECTION("two means per adjustment block") {
        adjustment = true;
        run(*session, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, curves(), curve(0.5));
        });
    }
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(ViewArea{0.0, 0.0, 0.25, 100, 80});
    const auto request = [&](double middle) {
        if (adjustment) {
            session->show_adjustment_preview(&owner, session->document().active_layer(),
                                             curve(middle), cpu);
        } else {
            session->show_preview(&owner, curves(), curve(middle), cpu);
        }
    };
    request(0.4);
    REQUIRE(wait_until([&] { return recorder.results.size() == 1; }));
    const auto read = [&] { return session->shown_samples(QRect(2, 1, 1, 1)).at(0, 0, 0); };
    const float first = read();
    REQUIRE(first < 0.5F);
    auto gate = std::make_shared<QSemaphore>();
    environment.pool.start([gate] { gate->acquire(); });
    request(0.8);
    const float pending = read();
    gate->release();
    CHECK(pending == first);
    REQUIRE(wait_until([&] { return recorder.results.size() == 2; }));
    CHECK(read() > 0.7F);
    session->end_preview(&owner);
}

TEST_CASE("quick preview: missing samples never enter integer conversion", "[app][quick_preview]") {
    Image image(4, 4, 1);
    std::ranges::fill(image.samples(), std::numeric_limits<float>::quiet_NaN());
    const auto check_missing = [](const QuickPreview& quick) {
        std::feclearexcept(FE_INVALID);
        const auto pixels = converted(quick, ViewArea{0, 0, 1.0, 4, 4});
        const int invalid = std::fetestexcept(FE_INVALID);
        std::feclearexcept(FE_INVALID);
        CHECK(invalid == 0);
        CHECK(pixels == std::vector<std::uint32_t>(16, starbench::display_no_value_colour));
    };
    check_missing(quick_from(image, ViewArea{0, 0, 1, 4, 4}));
    auto quick = quick_from(image, ViewArea{0, 0, 0.25, 4, 4});
    check_missing(quick);
    Image guide(4, 4, 1);
    guide.at(0, 0, 0) = 1;
    std::vector<float> fractions;
    auto split = starbench::app::split_adjustment_blocks(
        Document(image), quick.grid, starbench::HistoryStorage::shared(), guide, fractions);
    quick.result = std::make_shared<const Image>(
        starbench::app::combine_adjustment_blocks(*split.render(), fractions));
    check_missing(quick);
}

TEST_CASE("quick preview: hand calculated blocks and rounding margin", "[app][quick_preview]") {
    CHECK(starbench::app::quick_stride(1 / (4 - 0.5e-6)) == 4);
    CHECK(starbench::app::quick_stride(1 / (4 - 2e-6)) == 3);
    Image image(3, 2, 1);
    std::ranges::fill(image.samples(), std::numeric_limits<float>::quiet_NaN());
    image.at(0, 0, 0) = 1;
    image.at(2, 0, 0) = 0;
    image.at(2, 1, 0) = 0.5F;
    const auto quick = quick_from(image, ViewArea{0, 0, 0.4, 2, 1});
    CHECK(quick.result->at(0, 0, 0) == 1);
    CHECK(quick.result->at(1, 0, 0) == 0.25F);
    CHECK(converted(quick, ViewArea{1, 0, 1, 2, 1}) ==
          std::vector<std::uint32_t>{0xffffffffU, 0xff404040U});
}
