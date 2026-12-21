// SPDX-License-Identifier: GPL-3.0-or-later

// The preview resolution and the reduced preview (preview_resolution.h, quick_preview.h,
// ImageSession): the whole document is reduced, layers, masks and adjustment layers included, and
// a pointwise preview is exact at the pixels it has at stride 1 and of the blocks' means at a
// larger one; a chosen resolution reduces at least that far; a process that scales is previewed on
// block means with its lengths scaled, no coarser than its lengths allow, and shows its real
// effect there; the full preview waits for a request where it is costly;
// Apply computes the full step; the title bar, the view and the process window say what is shown;
// the choice is remembered. The passes are driven by holding the exact pass back and by the budget,
// never by waiting for a time.

#include "app_test_support.h"
#include "compute_devices.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "preview_resolution.h"
#include "process_window.h"
#include "quick_preview.h"
#include "settings.h"
#include "steady_text.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QGuiApplication>
#include <QObject>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QWidget>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ReducedPreview;
using starbench::app::ComputeChoice;
using starbench::app::ComputeDevices;
using starbench::app::ImageSession;
using starbench::app::PreviewResolution;
using starbench::app::ProcessWindow;
using starbench::app::QuickPreview;
using starbench::app::StepResult;
using starbench::app::ViewArea;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

const Process& curves() { return starbench::app::test::process("curves"); }
const Process& blur() { return starbench::app::test::process("gaussian_blur"); }

ParameterSet curve(double middle) {
    ParameterSet parameters = curves().default_parameters();
    parameters.set("points", starbench::PointList{{0.0, 0.0}, {0.3, middle}, {1.0, 1.0}});
    return parameters;
}

const ComputeChoice cpu{std::nullopt, QStringLiteral("CPU")};

/// A smooth colour image with values from 0 to 1.
Image test_image(std::size_t width, std::size_t height) {
    Image image(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = static_cast<float>(
                    0.1 + 0.8 * static_cast<double>((x * (c + 3) + y * 7) % 97) / 96.0);
            }
        }
    }
    return image;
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

/// What the quick pass gives for a change of the document: at stride 1 the change on the whole
/// document at the grid's pixels, at a larger stride the change on the means of the grid's
/// blocks, rendered.
Image quick_expected(const Document& document, const std::function<void(Document&)>& change,
                     const QuickPreview& quick) {
    if (quick.grid.stride == 1) {
        Document copy = document;
        change(copy);
        return on_grid(*copy.render(), quick);
    }
    Document reduced = starbench::app::test::reduced_to_blocks(document, quick.grid);
    change(reduced);
    return *reduced.render();
}

/// Curves with the curve of middle, as a change of a document.
std::function<void(Document&)> curves_change(double middle) {
    return [middle](Document& document) { document.apply(curves(), curve(middle)); };
}

/// Waits for a new quick result and returns it.
std::shared_ptr<const QuickPreview> next_quick(QuickRecorder& recorder, std::size_t before) {
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    return recorder.results.back();
}

const ViewArea fitted{0.0, 0.0, 0.3, 60, 45};
const ViewArea one_to_one{10.0, 5.0, 1.0, 100, 80};

const Process& sharpen() { return starbench::app::test::process("unsharp_mask"); }

/// A colour image of faint sky with a slow nebula, stars of a sigma of 1.7 pixels and noise of
/// 0.01, the same on every machine.
Image star_field(std::size_t size) {
    Image image(size, size, 3);
    std::uint32_t state = 12345;
    const auto next = [&state] {
        state = state * 1664525U + 1013904223U;
        return static_cast<double>(state >> 8) / static_cast<double>(1U << 24);
    };
    std::vector<double> plane(size * size);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            const auto fx = static_cast<double>(x);
            const auto fy = static_cast<double>(y);
            plane[y * size + x] =
                0.2 + 0.1 * std::sin(fx / 9.0 + std::sin(fy / 23.0) * 3.0) * std::cos(fy / 13.0);
        }
    }
    for (std::size_t star = 0; star < size * size / 2300; ++star) {
        const double cx = next() * static_cast<double>(size);
        const double cy = next() * static_cast<double>(size);
        const double peak = std::pow(10.0, -2.0 + 1.8 * next());
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                const double dx = static_cast<double>(x) - cx;
                const double dy = static_cast<double>(y) - cy;
                plane[y * size + x] += peak * std::exp(-(dx * dx + dy * dy) / (2.0 * 1.7 * 1.7));
            }
        }
    }
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                // About normal noise: the sum of four uniform numbers.
                const double noise =
                    (next() + next() + next() + next() - 2.0) * 0.01 * std::sqrt(3.0);
                image.at(x, y, c) = static_cast<float>(
                    plane[y * size + x] * (1.0 - 0.1 * static_cast<double>(c)) + noise);
            }
        }
    }
    return image;
}

/// The share of the change from before to after that a view at ratio 1:view from origin (the
/// same on both axes) shows when it draws change, the change on the blocks of quick
/// (QuickPreview::grid, the means of the image's blocks), and the view draws each output pixel
/// as the mean of the blocks that start in its span: (change . expected) / (expected .
/// expected), expected the change on the means of the view's spans. A quick preview that shows
/// the real effect has a share of 1; by channel.
std::vector<double> shown_share(const Image& before, const Image& after, const QuickPreview& quick,
                                std::size_t view, std::size_t origin = 0) {
    const Image blocks =
        starbench::app::block_means(before, quick.grid.columns, quick.grid.rows, quick.grid.stride);
    const std::size_t count = (before.width() - origin) / view;
    const auto starts = [&](const std::vector<std::size_t>& grid, std::size_t i) {
        std::vector<std::size_t> indices;
        for (std::size_t j = 0; j < grid.size(); ++j) {
            if (grid[j] >= origin + i * view && grid[j] < origin + (i + 1) * view) {
                indices.push_back(j);
            }
        }
        return indices;
    };
    std::vector<double> shares;
    for (std::size_t c = 0; c < before.channels(); ++c) {
        double product = 0.0;
        double norm = 0.0;
        for (std::size_t y = 0; y < count; ++y) {
            const auto rows = starts(quick.grid.rows, y);
            for (std::size_t x = 0; x < count; ++x) {
                const auto columns = starts(quick.grid.columns, x);
                double shown = 0.0;
                for (const std::size_t row : rows) {
                    for (const std::size_t column : columns) {
                        shown += static_cast<double>(quick.result->at(column, row, c)) -
                                 static_cast<double>(blocks.at(column, row, c));
                    }
                }
                shown /= static_cast<double>(rows.size() * columns.size());
                double expected = 0.0;
                for (std::size_t v = origin + y * view; v < origin + (y + 1) * view; ++v) {
                    for (std::size_t u = origin + x * view; u < origin + (x + 1) * view; ++u) {
                        expected += static_cast<double>(after.at(u, v, c)) -
                                    static_cast<double>(before.at(u, v, c));
                    }
                }
                expected /= static_cast<double>(view * view);
                product += shown * expected;
                norm += expected * expected;
            }
        }
        shares.push_back(product / norm);
    }
    return shares;
}

} // namespace

TEST_CASE("preview resolution: layers, masks and adjustment layers are reduced with the document",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    const Image image = test_image(150, 110);
    struct Case {
        const char* name;
        std::function<void(ImageSession&)> prepare;
        /// What the preview changes, on a copy of the document.
        std::function<void(Document&)> change;
        std::function<void(ImageSession&, QObject&)> preview;
    };
    const auto curves_preview = [](ImageSession& session, QObject& owner) {
        session.show_preview(&owner, curves(), curve(0.6), cpu);
    };
    const auto bottom_active = [](ImageSession& session) {
        REQUIRE(session.set_active_layer(nullptr, session.document().layer_ids().front()));
    };
    const std::vector<Case> cases{
        {"a pixel layer above the target at half opacity",
         [&](ImageSession& session) {
             run(session, [&](QObject* owner) { return session.add_pixel_layer(owner, true); });
             const auto top = session.document().active_layer();
             run(session,
                 [&](QObject* owner) { return session.set_layer_opacity(owner, top, 0.5); });
             bottom_active(session);
         },
         curves_change(0.6), curves_preview},
        {"a pointwise adjustment layer above the target",
         [&](ImageSession& session) {
             run(session, [&](QObject* owner) {
                 return session.add_adjustment_layer(owner, curves(), curve(0.4));
             });
             bottom_active(session);
         },
         curves_change(0.6), curves_preview},
        {"a mask on the target",
         [](ImageSession& session) {
             run(session, [&](QObject* owner) {
                 return session.add_layer_mask(owner, session.document().active_layer(), false);
             });
         },
         curves_change(0.6), curves_preview},
        {"the settings of an adjustment layer",
         [&](ImageSession& session) {
             run(session, [&](QObject* owner) {
                 return session.add_adjustment_layer(owner, curves(), curve(0.4));
             });
         },
         [](Document& document) {
             document.set_adjustment_parameters(document.active_layer(), curve(0.7));
         },
         [](ImageSession& session, QObject& owner) {
             session.show_adjustment_preview(&owner, session.document().active_layer(), curve(0.7),
                                             cpu);
         }},
    };
    for (const Case& test : cases) {
        CAPTURE(test.name);
        for (const ViewArea& area : {fitted, one_to_one}) {
            CAPTURE(area.scale);
            auto session = environment.session(image);
            test.prepare(*session);
            QuickRecorder recorder(*session);
            QObject owner;
            session->hold_exact_preview(true);
            session->set_exact_preview_delay(std::chrono::milliseconds(0));
            session->show_view_area(area);
            test.preview(*session, owner);
            const auto quick = next_quick(recorder, 0);
            CHECK(quick->kind == ReducedPreview::exact);
            CHECK(session->shown().quick);
            CHECK(quick->exact_on_screen() == (quick->grid.stride == 1));
            // At a larger stride the two halves of an adjustment block are rendered
            // separately before their results are combined.
            if (session->shown().layer_preview && quick->grid.stride > 1) {
                std::vector<float> fractions;
                Document reduced = starbench::app::split_adjustment_blocks(
                    session->document(), quick->grid, starbench::HistoryStorage::shared(),
                    *session->image(), fractions);
                test.change(reduced);
                CHECK(identical(*quick->result, starbench::app::combine_adjustment_blocks(
                                                    *reduced.render(), fractions)));
            } else {
                CHECK(identical(*quick->result,
                                quick_expected(session->document(), test.change, *quick)));
            }
            Document copy = session->document();
            test.change(copy);
            const Image exact = *copy.render();

            session->hold_exact_preview(false);
            wait_for_exact(*session);
            CHECK(identical(*session->shown().image, exact));
        }
    }
}

TEST_CASE("preview resolution: a chosen resolution reduces at least that far",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    const Image image = test_image(160, 120);
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(one_to_one);
    const auto exact_of = [&](double middle) {
        Document copy = session->document();
        copy.apply(curves(), curve(middle));
        return *copy.render();
    };

    // Automatic at 1:1: every pixel in view.
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    auto quick = next_quick(recorder, 0);
    CHECK(quick->grid.stride == 1);

    // 1/4: the means of blocks of 4 by 4 pixels, and every pixel of the view written.
    session->set_preview_resolution(PreviewResolution::quarter);
    quick = next_quick(recorder, recorder.results.size());
    CHECK(quick->grid.stride == 4);
    CHECK(
        identical(*quick->result, quick_expected(session->document(), curves_change(0.6), *quick)));
    std::vector<std::uint32_t> pixels(one_to_one.width * one_to_one.height, 0);
    CHECK(starbench::app::convert_quick(*quick, one_to_one, pixels, one_to_one.width) == 0);

    // At a view that shows fewer pixels than 1/4 has, the view's stride.
    session->show_view_area(ViewArea{0.0, 0.0, 0.1, 16, 12});
    quick = next_quick(recorder, recorder.results.size());
    CHECK(quick->grid.stride == starbench::app::quick_stride(0.1));

    // Latest wins: of three requests, only the last one's result is shown.
    for (const double middle : {0.3, 0.4, 0.7}) {
        session->show_preview(&owner, curves(), curve(middle), cpu);
    }
    REQUIRE(wait_until([&] {
        const auto shown = session->quick_preview();
        return shown && shown->generation == session->preview_generation();
    }));
    CHECK(identical(
        *session->quick_preview()->result,
        quick_expected(session->document(), curves_change(0.7), *session->quick_preview())));

    // Full: no quick pass, the exact preview of the whole image.
    session->set_preview_resolution(PreviewResolution::full);
    wait_for_exact(*session);
    CHECK_FALSE(session->quick_preview());
    CHECK(identical(*session->shown().image, exact_of(0.7)));
    session->end_preview(&owner);
}

TEST_CASE("preview resolution: a picker across the last scaled blocks",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    const Image image = test_image(1601, 120);
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(ViewArea{0, 0, 0.25, 100, 25});
    auto parameters = blur().default_parameters();
    parameters.set("radius", 6.0);
    session->show_preview(&owner, blur(), parameters, cpu);
    const auto quick = next_quick(recorder, 0);
    REQUIRE(quick->kind == ReducedPreview::scaled);
    REQUIRE(quick->grid.right == image.width());
    const auto edge = quick->grid.columns.back();
    const auto pair = session->shown_samples(QRect(static_cast<int>(edge) - 1, 0, 2, 1));
    CHECK(pair.at(0, 0) == quick->result->at(quick->grid.columns.size() - 2, 0));
    CHECK(pair.at(1, 0) == quick->result->at(quick->grid.columns.size() - 1, 0));
}

TEST_CASE("preview resolution: a process that scales is previewed on block means",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    const Image image = test_image(150, 120);
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(fitted);
    ParameterSet parameters = blur().default_parameters();
    parameters.set("radius", 6.0);
    session->show_preview(&owner, blur(), parameters, cpu);
    const auto quick = next_quick(recorder, 0);
    CHECK(quick->kind == ReducedPreview::scaled);
    const std::size_t stride = starbench::app::quick_stride(fitted.scale);
    CHECK(quick->grid.stride == stride);
    CHECK_FALSE(quick->exact_on_screen());
    // The means of the blocks of the image, blurred with the radius scaled alike.
    Document reduced(
        starbench::app::block_means(image, quick->grid.columns, quick->grid.rows, stride));
    reduced.apply(blur(), starbench::reduced_parameters(parameters, static_cast<double>(stride)));
    CHECK(identical(*quick->result, *reduced.render()));
    // The readout gives the sample of the block a pixel lies in.
    const Image sample = session->shown_samples(QRect(static_cast<int>(stride) + 1, 0, 1, 1));
    CHECK(sample.at(0, 0, 1) == quick->result->at(1, 0, 1));

    // At 1:1 Automatic does not reduce it: the exact preview alone.
    session->end_preview(&owner);
    session->show_view_area(one_to_one);
    session->show_preview(&owner, blur(), parameters, cpu);
    wait_for_exact(*session);
    CHECK_FALSE(session->quick_preview());

    // A process that would mislead on a reduced copy is previewed at full size at any
    // resolution.
    const Process& noise = starbench::app::test::process("wavelet_noise_reduction");
    session->set_preview_resolution(PreviewResolution::eighth);
    session->show_view_area(fitted);
    const std::size_t before = recorder.results.size();
    session->show_preview(&owner, noise, noise.default_parameters(), cpu);
    wait_for_exact(*session);
    CHECK(recorder.results.size() == before);
    session->end_preview(&owner);
}

TEST_CASE("preview resolution: the quick preview of a fine sharpening shows its real effect",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    const Image image = star_field(240);
    const ParameterSet parameters = sharpen().default_parameters();
    REQUIRE(parameters.real("radius") == 1.5);
    Document full(image);
    full.apply(sharpen(), parameters);
    const Image sharpened = *full.render();
    for (const std::size_t view : {std::size_t{4}, std::size_t{8}}) {
        CAPTURE(view);
        auto session = environment.session(image);
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        const std::size_t shown = image.width() / view;
        session->show_view_area(ViewArea{0.0, 0.0, 1.0 / static_cast<double>(view), shown, shown});
        session->show_preview(&owner, sharpen(), parameters, cpu);
        const auto quick = next_quick(recorder, 0);
        CHECK(quick->kind == ReducedPreview::scaled);
        for (const double share : shown_share(image, sharpened, *quick, view)) {
            CAPTURE(quick->grid.stride);
            CHECK(share > 0.95);
            CHECK(share < 1.05);
        }
        session->end_preview(&owner);
    }
}

TEST_CASE("preview resolution: the quick preview of a fine sharpening shows all of its effect "
          "only from an origin on the blocks' grid",
          "[app][preview_resolution]") {
    // Blocks of 2 at 1:4 and 1:8: from an origin on the blocks' grid (0, 2) each span holds whole
    // blocks and the view shows the real effect; from an odd origin each span shows the blocks
    // that start in it, shifted by one pixel, and only part of the effect (limited_stride).
    // Measured: 0.97 to 1.00 on the grid, 0.53 to 0.99 off it.
    SessionEnvironment environment;
    const Image image = star_field(240);
    const ParameterSet parameters = sharpen().default_parameters();
    Document full(image);
    full.apply(sharpen(), parameters);
    const Image sharpened = *full.render();
    for (const std::size_t view : {std::size_t{4}, std::size_t{8}}) {
        for (const std::size_t origin :
             {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{3}}) {
            CAPTURE(view, origin);
            auto session = environment.session(image);
            QuickRecorder recorder(*session);
            QObject owner;
            session->hold_exact_preview(true);
            const std::size_t shown = (image.width() - origin) / view;
            const auto at = static_cast<double>(origin);
            session->show_view_area(
                ViewArea{at, at, 1.0 / static_cast<double>(view), shown, shown});
            session->show_preview(&owner, sharpen(), parameters, cpu);
            const auto quick = next_quick(recorder, 0);
            REQUIRE(quick->grid.stride == 2);
            for (const double share : shown_share(image, sharpened, *quick, view, origin)) {
                if (origin % 2 == 0) {
                    CHECK(share > 0.95);
                } else {
                    CHECK(share > 0.4);
                }
                CHECK(share < 1.05);
            }
            session->end_preview(&owner);
        }
    }
}

TEST_CASE("preview resolution: a reduced copy keeps every radius at least 0.75 pixels",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    const Image image = test_image(240, 240);
    const ViewArea eighth{0.0, 0.0, 0.125, 30, 30};
    const auto with_radius = [](const Process& process, double radius) {
        ParameterSet parameters = process.default_parameters();
        parameters.set("radius", radius);
        return parameters;
    };

    SECTION("a fixed choice of 1/8 is at most that coarse") {
        auto session = environment.session(image);
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        session->set_preview_resolution(PreviewResolution::eighth);
        session->show_view_area(one_to_one);
        session->show_preview(&owner, sharpen(), with_radius(sharpen(), 3.0), cpu);
        CHECK(next_quick(recorder, 0)->grid.stride == 4);
        session->end_preview(&owner);
    }

    SECTION("a zoom keeps the grid where the radius decides it") {
        auto session = environment.session(image);
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        session->show_view_area(ViewArea{0.0, 0.0, 0.25, 60, 60});
        session->show_preview(&owner, blur(), with_radius(blur(), 1.5), cpu);
        const auto quick = next_quick(recorder, 0);
        CHECK(quick->grid.stride == 2);
        // At 1:8 the same blocks of 2 serve, also for the next change.
        session->show_view_area(eighth);
        CHECK(session->quick_preview() == quick);
        session->show_preview(&owner, blur(), with_radius(blur(), 1.6), cpu);
        const auto next = next_quick(recorder, recorder.results.size());
        CHECK(next->grid == quick->grid);
        session->end_preview(&owner);
    }

    SECTION("a radius across the grid's limit reduces anew, the old picture shown meanwhile") {
        auto session = environment.session(image);
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        session->show_view_area(eighth);
        session->show_preview(&owner, sharpen(), with_radius(sharpen(), 1.5), cpu);
        const auto first = next_quick(recorder, 0);
        CHECK(first->grid.stride == 2);
        session->show_preview(&owner, sharpen(), with_radius(sharpen(), 3.0), cpu);
        // Until the new copy is made and computed, the view keeps the last quick picture.
        CHECK(session->quick_preview() == first);
        CHECK(session->shown().quick);
        const auto second = next_quick(recorder, 1);
        CHECK(second->grid.stride == 4);
        CHECK(second->generation == session->preview_generation());
        // The process on the means of blocks of 4, with the radius scaled alike.
        Document reduced(starbench::app::block_means(image, second->grid.columns, second->grid.rows,
                                                     second->grid.stride));
        reduced.apply(sharpen(), starbench::reduced_parameters(with_radius(sharpen(), 3.0), 4.0));
        CHECK(identical(*second->result, *reduced.render()));
        session->end_preview(&owner);
    }

    SECTION("a radius that allows no reduction by 2 goes to the full preview at once") {
        for (const Process* process : {&sharpen(), &blur()}) {
            CAPTURE(process->declaration().identifier);
            auto session = environment.session(image);
            QuickRecorder recorder(*session);
            QObject owner;
            session->show_view_area(eighth);
            session->show_preview(&owner, *process, with_radius(*process, 1.0), cpu);
            wait_for_exact(*session);
            CHECK(recorder.results.empty());
            CHECK_FALSE(session->quick_preview());
            session->end_preview(&owner);
        }
    }

    SECTION("a view whose stride has no divisor in reach goes to the full preview") {
        auto session = environment.session(image);
        QuickRecorder recorder(*session);
        QObject owner;
        // 1:3: blocks of 2 would reach across its spans.
        session->show_view_area(ViewArea{0.0, 0.0, 1.0 / 3.0, 80, 80});
        session->show_preview(&owner, sharpen(), with_radius(sharpen(), 1.5), cpu);
        wait_for_exact(*session);
        CHECK(recorder.results.empty());
        session->end_preview(&owner);
    }

    SECTION("an adjustment layer that scales limits the stride of the whole stack") {
        for (const double radius : {3.0, 1.0}) {
            CAPTURE(radius);
            auto session = environment.session(image);
            run(*session, [&](QObject* step) {
                return session->add_adjustment_layer(step, blur(), with_radius(blur(), radius));
            });
            REQUIRE(session->set_active_layer(nullptr, session->document().layer_ids().front()));
            QuickRecorder recorder(*session);
            QObject owner;
            session->hold_exact_preview(true);
            session->show_view_area(eighth);
            session->show_preview(&owner, curves(), curve(0.6), cpu);
            if (radius == 3.0) {
                const auto quick = next_quick(recorder, 0);
                CHECK(quick->kind == ReducedPreview::scaled);
                CHECK(quick->grid.stride == 4);
            } else {
                session->hold_exact_preview(false);
                wait_for_exact(*session);
                CHECK(recorder.results.empty());
            }
            session->end_preview(&owner);
        }
    }
}

TEST_CASE("preview resolution: a zoom to a view the radius cannot serve stops the quick pass",
          "[app][preview_resolution]") {
    // At 1:4 radius 3 allows blocks of 4; at 1:5 no divisor of 5 within 4 does, and a request
    // made there goes to the full preview at once. A zoom there before the first quick result
    // does the same: no quick result of blocks of 2 (which reach across the spans of 1:5)
    // follows, and the exact pass starts although it is held. Driven by the order of calls:
    // the zoom comes before the event loop hands over any result.
    SessionEnvironment environment;
    const Image image = test_image(240, 240);
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(ViewArea{0.0, 0.0, 0.25, 60, 60});
    ParameterSet parameters = sharpen().default_parameters();
    parameters.set("radius", 3.0);
    session->show_preview(&owner, sharpen(), parameters, cpu);
    session->show_view_area(ViewArea{0.0, 0.0, 0.2, 48, 48});
    wait_for_exact(*session);
    CHECK(recorder.results.empty());
    CHECK_FALSE(session->quick_preview());
    // A request made at 1:5 goes to the full preview as well.
    parameters.set("amount", 0.6);
    session->show_preview(&owner, sharpen(), parameters, cpu);
    wait_for_exact(*session);
    CHECK(recorder.results.empty());
    session->end_preview(&owner);
}

TEST_CASE("preview resolution: new settings of an adjustment layer are reduced only where its "
          "settings before the edit can be",
          "[app][preview_resolution]") {
    // A mono image of 0.58 with four block-aligned columns of 0.88 at 1:4. The layer before the
    // edit (radius 4, threshold 0.01) needs the whole image, the new settings (threshold 0)
    // would allow blocks of 4: the comparison with the state before the edit, which the
    // histogram's New only draws on the same reduced copy, would run the old layer there
    // unscaled, so the preview stays full. Where the settings before the edit scale too, the
    // copy is reduced and serves both.
    SessionEnvironment environment;
    Image image(256, 256, 1);
    for (std::size_t y = 0; y < 256; ++y) {
        for (std::size_t x = 0; x < 256; ++x) {
            image.at(x, y, 0) = x >= 128 && x < 132 ? 0.88F : 0.58F;
        }
    }
    for (const double threshold : {0.01, 0.0}) {
        CAPTURE(threshold);
        auto session = environment.session(image);
        ParameterSet before = sharpen().default_parameters();
        before.set("radius", 4.0);
        before.set("amount", 0.5);
        before.set("threshold", threshold);
        run(*session,
            [&](QObject* step) { return session->add_adjustment_layer(step, sharpen(), before); });
        const LayerId layer = session->document().layer_ids().back();
        REQUIRE(session->document().layer(layer).kind() == starbench::LayerKind::adjustment);
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        session->show_view_area(ViewArea{0.0, 0.0, 0.25, 64, 64});
        ParameterSet after = before;
        after.set("amount", 1.0);
        after.set("threshold", 0.0);
        REQUIRE(starbench::reduced_preview_with(after) == ReducedPreview::scaled);
        session->show_adjustment_preview(&owner, layer, after, cpu);
        if (threshold > 0.0) {
            wait_for_exact(*session);
            CHECK(recorder.results.empty());
        } else {
            const auto quick = next_quick(recorder, 0);
            CHECK(quick->kind == ReducedPreview::scaled);
            CHECK(quick->grid.stride == 4);
        }
        session->end_preview(&owner);
    }
}

TEST_CASE("preview resolution: the stride a length allows", "[app][quick_preview]") {
    using starbench::app::limited_stride;
    const double none = std::numeric_limits<double>::infinity();
    CHECK(limited_stride(8, none) == 8);
    CHECK(limited_stride(4, 4.0) == 4);
    // Radius 1.5 over 0.75, a rounding error above 2.
    CHECK(limited_stride(4, 2.000000002) == 2);
    CHECK(limited_stride(8, 2.000000002) == 2);
    // The largest divisor of the view's stride within reach.
    CHECK(limited_stride(8, 7.9) == 4);
    CHECK(limited_stride(6, 5.0) == 3);
    CHECK(limited_stride(12, 5.5) == 4);
    // Without one, at most a fifth of the view's stride, or none.
    CHECK(limited_stride(13, 6.0) == 2);
    CHECK(limited_stride(17, 4.0) == 3);
    CHECK(limited_stride(7, 6.0) < 2);
    CHECK(limited_stride(3, 2.5) < 2);
    CHECK(limited_stride(4, 1.9) < 2);
}

TEST_CASE("preview resolution: Dark Structure Enhancement is previewed on block means with its "
          "scales divided",
          "[app][preview_resolution]") {
    const Process& dark = starbench::app::test::process("dark_structure_enhancement");
    SessionEnvironment environment;
    const Image image = test_image(150, 120);
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(fitted);
    ParameterSet parameters = dark.default_parameters();
    parameters.set("largest_scale", std::int64_t{16});
    session->show_preview(&owner, dark, parameters, cpu);
    const auto quick = next_quick(recorder, 0);
    CHECK(quick->kind == ReducedPreview::scaled);
    const std::size_t stride = starbench::app::quick_stride(fitted.scale);
    CHECK(quick->grid.stride == stride);
    // The process on the means of the blocks, with its scales divided by the stride.
    Document reduced(
        starbench::app::block_means(image, quick->grid.columns, quick->grid.rows, stride));
    reduced.apply(dark, starbench::reduced_parameters(parameters, static_cast<double>(stride)));
    CHECK(identical(*quick->result, *reduced.render()));
    session->end_preview(&owner);

    // Scales of one or two pixels have no counterpart on the copy: the exact preview alone.
    parameters.set("smallest_scale", std::int64_t{2});
    const std::size_t before = recorder.results.size();
    session->show_preview(&owner, dark, parameters, cpu);
    wait_for_exact(*session);
    CHECK(recorder.results.size() == before);
    CHECK_FALSE(session->quick_preview());
    session->end_preview(&owner);
}

TEST_CASE("preview resolution: the full preview waits for a request where it is costly",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    auto session = environment.session(test_image(160, 120));
    QuickRecorder recorder(*session);
    QSignalSpy waits(session.get(), &ImageSession::full_preview_waits_changed);
    QObject owner;
    session->set_exact_preview_delay(std::chrono::milliseconds(0));
    // Every exact pass costs more than nothing.
    session->set_full_preview_budget(std::chrono::milliseconds(0));
    session->show_view_area(fitted);
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    REQUIRE(wait_until([&] { return session->full_preview_on_request(); }));
    CHECK(session->shown().quick);
    CHECK_FALSE(session->preview_busy());
    CHECK_FALSE(waits.isEmpty());
    // Asked for, it comes.
    session->compute_full_preview(&owner);
    wait_for_exact(*session);
    CHECK_FALSE(session->full_preview_on_request());

    // With a budget it keeps, it follows on its own.
    session->set_full_preview_budget(std::chrono::hours(1));
    session->show_preview(&owner, curves(), curve(0.4), cpu);
    wait_for_exact(*session);
    CHECK_FALSE(session->full_preview_on_request());
    session->end_preview(&owner);
}

TEST_CASE("preview resolution: the exact pass waits while a mouse button is held",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    auto session = environment.session(test_image(160, 120));
    QuickRecorder recorder(*session);
    QObject owner;
    session->set_exact_preview_delay(std::chrono::milliseconds(0));
    session->set_full_preview_budget(std::chrono::hours(1));
    session->show_view_area(fitted);
    // A slider or a curve point held: the quick passes follow it, the exact pass does not
    // start and take their time. Waiting cannot make this pass where the exact pass ignores the
    // button: it would have started at once.
    QWidget pad;
    pad.show();
    REQUIRE(QTest::qWaitForWindowExposed(&pad));
    QTest::mousePress(&pad, Qt::LeftButton);
    REQUIRE(QGuiApplication::mouseButtons() != Qt::NoButton);
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    next_quick(recorder, 0);
    QTest::qWait(200);
    CHECK(session->shown().quick);
    // Released, it follows.
    QTest::mouseRelease(&pad, Qt::LeftButton);
    wait_for_exact(*session);
    session->end_preview(&owner);
}

TEST_CASE("preview resolution: Apply after a reduced preview computes the full step",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    const Image image = test_image(160, 120);
    auto session = environment.session(image);
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->set_preview_resolution(PreviewResolution::eighth);
    session->show_view_area(one_to_one);
    session->show_preview(&owner, curves(), curve(0.65), cpu);
    REQUIRE(next_quick(recorder, 0)->grid.stride == 8);
    Document expected = session->document();
    expected.apply(curves(), curve(0.65));
    run(*session, [&](QObject* step) { return session->apply(step, curves(), curve(0.65), cpu); });
    CHECK(identical(*session->image(), *expected.render()));
    CHECK(session->document().width() == image.width());
    CHECK_FALSE(session->quick_preview());
    // Nothing reduced was kept: the reduced copy serves the preview only.
    CHECK(session->render_cache_memory() == session->document().render_cache_memory());
}

TEST_CASE("preview resolution: a change of the document abandons the reduced preview",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    auto session = environment.session(test_image(140, 100));
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->set_preview_resolution(PreviewResolution::half);
    session->show_view_area(one_to_one);
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    const auto first = next_quick(recorder, 0);
    // The reduced copy is counted while it serves.
    CHECK(session->render_cache_memory() > session->document().render_cache_memory());
    run(*session, [&](QObject* step) { return session->add_pixel_layer(step, true); });
    // The quick result of the earlier state is gone; the new one is of the new state.
    const auto second = next_quick(recorder, recorder.results.size());
    CHECK(second->generation == session->preview_generation());
    CHECK(second->generation != first->generation);
    CHECK(identical(*second->result,
                    quick_expected(session->document(), curves_change(0.6), *second)));
    session->end_preview(&owner);
}

TEST_CASE("preview resolution: the title bar and the process window say what is shown",
          "[app][preview_resolution]") {
    SessionEnvironment environment;
    auto owned = environment.session(test_image(160, 120));
    ImageSession* session = owned.get();
    starbench::app::ImageWindow window(owned.release());
    window.resize(400, 300);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ComputeDevices devices;
    ProcessWindow process_window(curves(), devices);
    process_window.show();
    process_window.set_active_session(session);
    REQUIRE(process_window.full_preview_button() != nullptr);
    session->hold_exact_preview(true);
    session->set_preview_resolution(PreviewResolution::quarter);
    process_window.set_preview(true);
    REQUIRE(wait_until([&] { return session->shown().quick; }));
    const auto quick = session->quick_preview();
    REQUIRE(quick);
    const QString fraction = QStringLiteral("1/%1").arg(quick->grid.stride);
    CHECK(window.info_text().contains(QStringLiteral("preview %1 of 160 × 120").arg(fraction)));
    CHECK(process_window.message_label()->text().contains(
        QStringLiteral("reduced to %1").arg(fraction)));
    // The means of blocks are exact at no pixel, and nothing says they are.
    CHECK_FALSE(process_window.message_label()->text().contains(QStringLiteral("exact")));
    CHECK(process_window.full_preview_button()->isHidden());

    session->hold_exact_preview(false);
    wait_for_exact(*session);
    CHECK_FALSE(window.info_text().contains(QStringLiteral("preview 1/")));
    CHECK(process_window.message_label()->text() ==
          QStringLiteral("Preview: the whole image, full resolution."));

    // Where the full preview would take too long it waits: the window says so and offers Full
    // Preview, which computes it.
    session->set_full_preview_budget(std::chrono::milliseconds(0));
    process_window.form().set_parameters(curve(0.6));
    REQUIRE(wait_until([&] { return session->full_preview_on_request(); }));
    CHECK_FALSE(process_window.full_preview_button()->isHidden());
    CHECK(process_window.message_label()->text().contains(QStringLiteral("reduced to")));
    CHECK_FALSE(process_window.message_label()->text().contains(QStringLiteral("follows")));
    process_window.full_preview_button()->click();
    wait_for_exact(*session);
    CHECK(process_window.full_preview_button()->isHidden());
    CHECK(process_window.message_label()->text() ==
          QStringLiteral("Preview: the whole image, full resolution."));

    // A process previewed at full size has no line about it.
    ProcessWindow noise(starbench::app::test::process("wavelet_noise_reduction"), devices);
    CHECK(noise.preview_note().isEmpty());
    CHECK(noise.full_preview_button() == nullptr);
    process_window.set_preview(false);
}

TEST_CASE("preview resolution: the View menu chooses it for all images",
          "[app][preview_resolution]") {
    QThreadPool pool;
    starbench::app::test::TestSettings test(QStringLiteral("preview-resolution-menu"));
    starbench::app::MainWindow window(pool, test.settings);
    const auto entry = [&](PreviewResolution resolution) {
        return window.findChild<QAction*>(QStringLiteral("preview_resolution_") +
                                          QString::number(static_cast<int>(resolution)));
    };
    for (const PreviewResolution resolution : starbench::app::all_preview_resolutions) {
        INFO("resolution " << starbench::app::resolution_key(resolution).toStdString());
        REQUIRE(entry(resolution) != nullptr);
        CHECK(entry(resolution)->isChecked() == (resolution == PreviewResolution::automatic));
        CHECK_FALSE(entry(resolution)->statusTip().isEmpty());
    }
    entry(PreviewResolution::quarter)->trigger();
    CHECK(test.settings.preview_resolution() == PreviewResolution::quarter);
    CHECK(entry(PreviewResolution::quarter)->isChecked());
    CHECK_FALSE(entry(PreviewResolution::automatic)->isChecked());
    // Changed elsewhere, the menu follows.
    test.settings.set_preview_resolution(PreviewResolution::full);
    CHECK(entry(PreviewResolution::full)->isChecked());
    CHECK_FALSE(entry(PreviewResolution::quarter)->isChecked());
}

TEST_CASE("preview resolution: the choice is kept in the settings", "[app][preview_resolution]") {
    starbench::app::test::TestSettings test(QStringLiteral("preview-resolution"));
    CHECK(test.settings.preview_resolution() == PreviewResolution::automatic);
    QSignalSpy changed(&test.settings, &starbench::app::Settings::preview_resolution_changed);
    test.settings.set_preview_resolution(PreviewResolution::quarter);
    CHECK(changed.size() == 1);
    // Read again, as at the next start.
    starbench::app::Settings again(test.store, test.history_folder);
    CHECK(again.preview_resolution() == PreviewResolution::quarter);
    // Something unknown in the store is Automatic.
    test.store.setValue(QStringLiteral("preview/resolution"), QStringLiteral("1/3"));
    CHECK(again.preview_resolution() == PreviewResolution::automatic);
    for (const PreviewResolution resolution : starbench::app::all_preview_resolutions) {
        CHECK(starbench::app::resolution_of_key(starbench::app::resolution_key(resolution)) ==
              resolution);
    }
}

TEST_CASE("preview resolution: cancelled reductions return no partial document",
          "[app][quick_preview]") {
    using namespace starbench::app;
    Image image(512, 512, 3);
    auto document = std::make_shared<Document>(image);
    const auto storage = starbench::HistoryStorage::shared();
    std::atomic<bool> stop{true};
    starbench::ExecutionContext context;
    context.cancel = &stop;
    std::vector<float> fractions;
    for (auto stride : {1U, 4U}) {
        const auto grid = block_grid(512, 512, stride);
        CHECK_THROWS_AS(quick_document({document}, grid, storage, context),
                        starbench::ProcessCancelled);
        CHECK_THROWS_AS(
            split_adjustment_blocks(*document, grid, storage, image, fractions, context),
            starbench::ProcessCancelled);
    }
    stop = false;
    const auto grid = block_grid(512, 512, 4);
    CHECK(quick_document({document}, grid, storage, context)->width() == 128);
}

TEST_CASE("preview resolution: hand calculated weights and two means", "[app][quick_preview]") {
    Image image(2, 2, 1);
    image.at(0, 0, 0) = 1;
    auto document = std::make_shared<Document>(image);
    const auto layer = document->active_layer();
    document->set_layer_mask(layer, image);
    document->set_selection(image);
    document->invert_selection();
    const auto grid = starbench::app::quick_grid(ViewArea{0, 0, 0.25, 1, 1}, 2, 2);
    const auto storage = starbench::HistoryStorage::shared();
    const auto reduced = starbench::app::quick_document({document}, grid, storage);
    CHECK(reduced->layer(layer).mask()->at(0, 0, 0) == 0.25F);
    CHECK(reduced->selection()->weight(0, 0) == 0.75);

    std::vector<float> fractions;
    auto split =
        starbench::app::split_adjustment_blocks(Document(image), grid, storage, image, fractions);
    CHECK(fractions == std::vector<float>{0.25F});
    const auto pair = split.render();
    CHECK(pair->at(0, 0, 0) == 0);
    CHECK(pair->at(1, 0, 0) == 1);
    CHECK(starbench::app::combine_adjustment_blocks(*pair, fractions).at(0, 0, 0) == 0.25F);
}

TEST_CASE("preview resolution: missing samples have no weight", "[app][quick_preview]") {
    const auto grid = starbench::app::quick_grid(ViewArea{0, 0, 0.25, 1, 1}, 2, 2);
    const auto storage = starbench::HistoryStorage::shared();
    for (const auto channels : {1U, 3U}) {
        Image image(2, 2, channels);
        image.at(0, 0, 0) = 1;
        image.at(0, 1, 0) = image.at(1, 1, 0) = std::numeric_limits<float>::quiet_NaN();
        Image guide = image;
        SECTION("complete guide") { guide.at(0, 1, 0) = guide.at(1, 1, 0) = 0; }
        SECTION("same guide") {}
        std::vector<float> fractions;
        auto split = starbench::app::split_adjustment_blocks(Document(image), grid, storage, guide,
                                                             fractions);
        CHECK(starbench::app::combine_adjustment_blocks(*split.render(), fractions).at(0, 0, 0) ==
              0.5F);
    }
}
