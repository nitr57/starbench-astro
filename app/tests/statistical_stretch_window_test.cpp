// SPDX-License-Identifier: GPL-3.0-or-later

// The window of Statistical Stretch in a real main window: the row "Clipped to black" below
// Shadow clipping (black_point_line.h), which shows what the black points clip before Apply,
// measured as the process measures; it follows the settings the black points depend on and the
// image (another target, a step), on a mono and on a colour image, says when there is no image or
// the process would refuse it, and drops a measurement that a newer state superseded, whose
// cancellation flag it sets. Each figure is a count with its share, in a place of one height for
// the longest figures. A window bound to an adjustment layer measures what the layer receives,
// follows a change below it, a move and undo, and measures nothing again for the layer's own
// other settings or its visibility.

#include "app_test_support.h"
#include "background.h"
#include "black_point_line.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "style.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QGridLayout>
#include <QPalette>
#include <QTest>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using starbench::BlackPointClip;
using starbench::BlackPointClipping;
using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterSet;
using starbench::app::BlackPointLine;
using starbench::app::Failure;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::Outcome;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

const starbench::Process& stretch() { return starbench::app::test::process("statistical_stretch"); }

/// A main window with a colour image and a mono image open, the colour one active, and the
/// window of Statistical Stretch open on it.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(
              starbench::test::fresh_directory(std::string("app_statistical_stretch_") + name)),
          settings(QStringLiteral("statistical-stretch-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(starbench::app::test::linear_image(160, 120, 1, 3),
                              directory / "mono.fits");
        starbench::save_image(starbench::app::test::linear_image(200, 150, 3, 4),
                              directory / "colour.fits");
        window.open_files({QString::fromStdString((directory / "mono.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        window.open_files({QString::fromStdString((directory / "colour.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 2);
        mono = window.image_windows()[0];
        colour = window.image_windows()[1];
        window.activate(colour);
        processes = window.open_process_window(stretch());
        REQUIRE(processes != nullptr);
        REQUIRE(wait_until([&] { return processes->isVisible(); }));
        line = processes->black_point_line();
        REQUIRE(line != nullptr);
        REQUIRE(processes->target() == &colour->session());
        settle();
    }

    [[nodiscard]] ParameterSet parameters() const { return processes->form().parameters(); }
    void set(const std::string& parameter, const starbench::ParameterValue& value) const {
        ParameterSet changed = parameters();
        changed.set(parameter, value);
        processes->form().set_parameters(changed);
        QApplication::processEvents();
    }
    /// Waits until the line shows the figures of the state of now.
    void settle() const {
        REQUIRE(wait_until([&] { return !line->measuring() && line->clipping().has_value(); }));
    }
    /// What the engine finds for the target's image with the window's settings.
    [[nodiscard]] BlackPointClipping expected() const {
        return starbench::statistical_stretch_clipping(*processes->target()->image(), parameters());
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* mono = nullptr;
    ImageWindow* colour = nullptr;
    ProcessWindow* processes = nullptr;
    BlackPointLine* line = nullptr;
};

void check_same(const BlackPointClipping& shown, const BlackPointClipping& expected) {
    REQUIRE(shown.black_points.size() == expected.black_points.size());
    for (std::size_t i = 0; i < expected.black_points.size(); ++i) {
        CHECK(shown.black_points[i].subject == expected.black_points[i].subject);
        CHECK(shown.black_points[i].black_point == expected.black_points[i].black_point);
        CHECK(shown.black_points[i].clipped == expected.black_points[i].clipped);
        CHECK(shown.black_points[i].counted == expected.black_points[i].counted);
    }
}

/// A measurement asked of a replaced computation, waiting to be answered.
struct Asked {
    ParameterSet parameters;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::function<void(Outcome<BlackPointClipping>)> done;
};

BlackPointClipping one_point(std::uint64_t clipped, std::uint64_t counted) {
    return BlackPointClipping{{BlackPointClip{
        .subject = "image", .black_point = 0.001, .clipped = clipped, .counted = counted}}};
}

} // namespace

TEST_CASE("Statistical Stretch shows below Shadow clipping what its black points clip",
          "[app][statistical_stretch_window]") {
    Fixture fixture("shows");
    BlackPointLine& line = *fixture.line;

    // Its place: the row directly below Shadow clipping, with its label, in the font of figures.
    auto* grid = fixture.processes->form().findChild<QGridLayout*>(QStringLiteral("rows"));
    REQUIRE(grid != nullptr);
    const auto row_of = [&](QWidget* widget) {
        int row = 0;
        int column = 0;
        int rows = 0;
        int columns = 0;
        grid->getItemPosition(grid->indexOf(widget), &row, &column, &rows, &columns);
        return row;
    };
    QWidget* clipping =
        fixture.processes->form().findChild<QWidget*>(QStringLiteral("shadow_clipping"));
    REQUIRE(clipping != nullptr);
    while (grid->indexOf(clipping) < 0) {
        clipping = clipping->parentWidget();
    }
    CHECK(row_of(&line) == row_of(clipping) + 1);
    CHECK(line.font().family() == starbench::app::fixed_width_font(line.font()).family());
    CHECK(line.toolTip() == BlackPointLine::help_text());
    CHECK(line.toolTip().contains(QStringLiteral("lost")));

    // The colour image, each channel on its own: a share per channel, as the engine measures.
    check_same(*line.clipping(), fixture.expected());
    CHECK(line.clipping()->black_points.size() == 3);
    CHECK(line.text() == BlackPointLine::figures(*line.clipping()));
    CHECK(line.text().startsWith(QStringLiteral("R: ")));
    CHECK(line.text().contains(QStringLiteral(" \u00b7 G: ")));
    CHECK(line.palette().color(QPalette::WindowText) == starbench::app::text_colour());

    // It follows Shadow clipping: closer to the sky, more is clipped.
    const std::uint64_t at_default = line.clipping()->black_points[0].clipped;
    fixture.set("shadow_clipping", 0.5);
    fixture.settle();
    check_same(*line.clipping(), fixture.expected());
    CHECK(line.clipping()->black_points[0].clipped > at_default);

    // And Channels: one share for linked channels, two in the luminance mode.
    fixture.set("channels", std::string("linked"));
    fixture.settle();
    check_same(*line.clipping(), fixture.expected());
    CHECK(line.clipping()->black_points.size() == 1);
    CHECK_FALSE(line.text().contains(QLatin1Char(':')));
    fixture.set("channels", std::string("luminance"));
    fixture.settle();
    check_same(*line.clipping(), fixture.expected());
    CHECK(line.text().startsWith(QStringLiteral("linked: ")));
    CHECK(line.text().contains(QStringLiteral(" \u00b7 luminance: ")));

    // Settings the black points do not depend on measure nothing again.
    fixture.set("background_target", 0.3);
    CHECK_FALSE(line.measuring());
    fixture.set("colour_keeping", 0.2);
    CHECK_FALSE(line.measuring());

    // Another target, the mono image: one share, whatever the mode.
    fixture.window.activate(fixture.mono);
    REQUIRE(fixture.processes->target() == &fixture.mono->session());
    fixture.settle();
    check_same(*line.clipping(), fixture.expected());
    CHECK(line.clipping()->black_points.front().subject == "image");

    // A step changes the image: the stretched image is measured again.
    fixture.window.activate(fixture.colour);
    fixture.set("channels", std::string("each"));
    fixture.settle();
    const std::shared_ptr<const Image> before = fixture.processes->target()->image();
    REQUIRE(fixture.processes->apply());
    REQUIRE(wait_until([&] {
        return !fixture.processes->step_running() && fixture.processes->target()->image() != before;
    }));
    fixture.settle();
    check_same(*line.clipping(), fixture.expected());
}

TEST_CASE("Statistical Stretch's clipped figures drop a measurement that was superseded",
          "[app][statistical_stretch_window]") {
    Fixture fixture("superseded");
    BlackPointLine& line = *fixture.line;
    std::vector<Asked> asked;
    // Answering one asks the next, which must not move the one being answered.
    asked.reserve(16);
    line.set_computation([&](std::shared_ptr<const Image> /*image*/, ParameterSet parameters,
                             std::shared_ptr<std::atomic<bool>> cancel,
                             std::function<void(Outcome<BlackPointClipping>)> done) {
        asked.push_back(Asked{std::move(parameters), std::move(cancel), std::move(done)});
    });
    const QString shown = line.text();

    // A change: measured, the figures of before dimmed meanwhile.
    fixture.set("shadow_clipping", 2.0);
    REQUIRE(asked.size() == 1);
    CHECK(line.measuring());
    CHECK(line.text() == shown);
    CHECK(line.palette().color(QPalette::WindowText) == starbench::app::muted_text_colour());

    // Another change while it runs: its flag is set, and nothing else starts yet.
    fixture.set("shadow_clipping", 3.0);
    CHECK(asked.size() == 1);
    CHECK(asked[0].cancel->load());
    // Its answer is not shown; the state of now is measured instead.
    asked[0].done(one_point(5, 100));
    REQUIRE(asked.size() == 2);
    CHECK(asked[1].parameters.real("shadow_clipping") == 3.0);
    CHECK_FALSE(asked[1].cancel->load());
    CHECK(line.text() == shown);
    asked[1].done(one_point(0, 100));
    CHECK_FALSE(line.measuring());
    CHECK(line.text() == BlackPointLine::tr("nothing"));
    CHECK(line.palette().color(QPalette::WindowText) == starbench::app::text_colour());

    // A share above 0 never reads as 0.
    fixture.set("shadow_clipping", 4.0);
    REQUIRE(asked.size() == 3);
    asked[2].done(one_point(3, 10'000'000));
    CHECK(line.text() == QStringLiteral("3 (0.000030 %)"));
    CHECK(BlackPointLine::percent(3e-7).contains(QStringLiteral("0.000030")));
    CHECK(BlackPointLine::percent(0.25).contains(QStringLiteral("25.00")));

    // The process would refuse the image: a dash, with its words in the tooltip.
    fixture.set("shadow_clipping", 4.5);
    REQUIRE(asked.size() == 4);
    asked[3].done(Failure{Failure::Kind::failed, QStringLiteral("Statistical Stretch: no sky.")});
    CHECK(line.text() == QStringLiteral("\u2013"));
    CHECK(line.toolTip() == QStringLiteral("Statistical Stretch: no sky."));
    CHECK_FALSE(line.clipping().has_value());

    // Without a target: "no image", and a measurement that runs is cancelled.
    fixture.set("shadow_clipping", 5.0);
    REQUIRE(asked.size() == 5);
    fixture.processes->set_active_session(nullptr);
    REQUIRE(fixture.processes->target() == nullptr);
    CHECK(asked[4].cancel->load());
    CHECK(line.text() == BlackPointLine::tr("no image"));
    asked[4].done(one_point(1, 1));
    CHECK(asked.size() == 5);
    CHECK(line.text() == BlackPointLine::tr("no image"));
}

TEST_CASE("Statistical Stretch measures the real image of its target off the interface thread",
          "[app][statistical_stretch_window]") {
    Fixture fixture("real");
    // The default computation on a refused image: a dash and the process's words.
    Image empty(40, 30, 1);
    const std::filesystem::path path = fixture.directory / "empty.fits";
    starbench::save_image(empty, path);
    fixture.window.open_files({QString::fromStdString(path.string())});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    fixture.window.activate(fixture.window.image_windows().back());
    REQUIRE(wait_until([&] {
        return !fixture.line->measuring() && fixture.line->text() == QStringLiteral("\u2013");
    }));
    CHECK(fixture.line->toolTip().contains(QStringLiteral("no sample above 0")));
    // Back to an image with a sky.
    fixture.window.activate(fixture.colour);
    fixture.settle();
    check_same(*fixture.line->clipping(), fixture.expected());
}

TEST_CASE("Statistical Stretch's clipped figures give the count beside each share",
          "[app][statistical_stretch_window]") {
    // As the clipping line of the stretch editors: the count, then the share; "nothing" for 0.
    const BlackPointClip some{
        .subject = "red", .black_point = 0.001, .clipped = 1234, .counted = 4'000'000};
    CHECK(BlackPointLine::clip_text(some) == QStringLiteral("1234 (0.031 %)"));
    BlackPointClip none = some;
    none.clipped = 0;
    CHECK(BlackPointLine::clip_text(none) == BlackPointLine::tr("nothing"));
    BlackPointClip green = some;
    green.subject = "green";
    green.clipped = 25;
    green.counted = 100;
    BlackPointClip blue = none;
    blue.subject = "blue";
    CHECK(BlackPointLine::figures(BlackPointClipping{{some, green, blue}}) ==
          QStringLiteral("R: 1234 (0.031 %) · G: 25 (25.00 %) · B: nothing"));
    // The luminance counts pixels, the linked stretch samples; the help says so.
    BlackPointClip linked = some;
    linked.subject = "linked";
    BlackPointClip luminance = green;
    luminance.subject = "luminance";
    CHECK(BlackPointLine::figures(BlackPointClipping{{linked, luminance}}) ==
          QStringLiteral("linked: 1234 (0.031 %) · luminance: 25 (25.00 %)"));
    CHECK(BlackPointLine::help_text().contains(QStringLiteral("for the luminance of pixels")));

    // The place keeps one height whatever it shows, the longest figures whole, on the lines
    // they need at the width the window gives it: more where it is narrower.
    Fixture fixture("counts");
    BlackPointLine& line = *fixture.line;
    std::vector<Asked> asked;
    asked.reserve(8);
    line.set_computation([&](std::shared_ptr<const Image> /*image*/, ParameterSet parameters,
                             std::shared_ptr<std::atomic<bool>> cancel,
                             std::function<void(Outcome<BlackPointClipping>)> done) {
        asked.push_back(Asked{std::move(parameters), std::move(cancel), std::move(done)});
    });
    const QSize window = fixture.processes->size();
    const int height = line.height();
    constexpr std::uint64_t most = 999'999'999;
    BlackPointClip longest{
        .subject = "red", .black_point = 0.001, .clipped = most, .counted = most * 100'000'000};
    BlackPointClipping longest_colour{{longest, longest, longest}};
    longest_colour.black_points[1].subject = "green";
    longest_colour.black_points[2].subject = "blue";
    fixture.set("shadow_clipping", 2.0);
    REQUIRE(asked.size() == 1);
    asked[0].done(longest_colour);
    CHECK(line.text() == BlackPointLine::figures(longest_colour));
    CHECK_FALSE(line.cut());
    CHECK(line.height() == height);
    fixture.set("shadow_clipping", 2.5);
    REQUIRE(asked.size() == 2);
    asked[1].done(one_point(0, 100));
    CHECK(line.text() == BlackPointLine::tr("nothing"));
    QApplication::processEvents();
    CHECK(line.height() == height);
    CHECK(fixture.processes->size() == window);
    CHECK(line.reserved_height(160) > line.reserved_height(4000));
    CHECK(line.reserved_height(line.width()) == height);
}

TEST_CASE("Statistical Stretch bound to an adjustment layer measures what the layer receives",
          "[app][statistical_stretch_window]") {
    Fixture fixture("layer");
    ImageSession& session = fixture.colour->session();
    const LayerId image_layer = session.document().active_layer();
    QObject owner;
    const auto run = [&](const std::function<bool()>& change) {
        REQUIRE(change());
        REQUIRE(wait_until([&] { return !session.busy(); }));
    };
    run([&] {
        return session.add_adjustment_layer(&owner, stretch(), stretch().default_parameters());
    });
    const LayerId layer = session.document().active_layer();
    REQUIRE(session.document().layer(layer).kind() == LayerKind::adjustment);
    ProcessWindow* bound = fixture.window.open_adjustment_window(session, layer);
    REQUIRE(bound != nullptr);
    REQUIRE(bound->adjustment_layer() == layer);
    bound->set_settle_delay(10);
    BlackPointLine& line = *bound->black_point_line();
    const auto input = [&] {
        Document copy = session.document().copy_of_current_state();
        return copy.adjustment_input(layer);
    };
    const auto expected = [&] {
        return starbench::statistical_stretch_clipping(*input(), bound->form().parameters());
    };
    const auto settled = [&] {
        return wait_until([&] {
            return !bound->change_pending() && !session.busy() && !line.measuring() &&
                   *session.document().layer(layer).parameters() == bound->form().parameters();
        });
    };

    // What the layer receives, here the image layer's samples, not the image, which holds the
    // layer's own stretch.
    REQUIRE(wait_until([&] { return !line.measuring() && line.clipping().has_value(); }));
    CHECK(input() == session.document().layer(image_layer).pixels());
    check_same(*line.clipping(), expected());
    CHECK(line.text() == BlackPointLine::figures(*line.clipping()));
    CHECK(line.toolTip() == BlackPointLine::help_text());
    CHECK(session.image() != input());

    // Every measurement from now on, answered as the default computation answers.
    std::vector<std::shared_ptr<const Image>> measured;
    line.set_computation([&](std::shared_ptr<const Image> image, ParameterSet parameters,
                             std::shared_ptr<std::atomic<bool>> /*cancel*/,
                             std::function<void(Outcome<BlackPointClipping>)> done) {
        measured.push_back(image);
        QTimer::singleShot(0, &line, [image, parameters, done] {
            done(starbench::statistical_stretch_clipping(*image, parameters));
        });
    });

    // The layer's own other settings, stored as steps, and its visibility: nothing again.
    const std::size_t steps = session.document().history().size();
    ParameterSet own = bound->form().parameters();
    own.set("background_target", 0.3);
    bound->form().set_parameters(own);
    REQUIRE(settled());
    CHECK(session.document().history().size() > steps);
    run([&] { return session.set_layer_visible(&owner, layer, false); });
    QApplication::processEvents();
    CHECK(measured.empty());
    CHECK_FALSE(line.measuring());
    check_same(*line.clipping(), expected());
    run([&] { return session.set_layer_visible(&owner, layer, true); });

    // Shadow clipping measures the same input again.
    own = bound->form().parameters();
    own.set("shadow_clipping", 1.5);
    bound->form().set_parameters(own);
    REQUIRE(settled());
    REQUIRE(measured.size() == 1);
    CHECK(measured[0] == input());
    check_same(*line.clipping(), expected());

    // A change below: the new input.
    run([&] { return session.set_layer_opacity(&owner, image_layer, 0.5); });
    REQUIRE(wait_until([&] { return measured.size() == 2 && !line.measuring(); }));
    CHECK(measured[1] == input());
    CHECK(measured[1] != session.document().layer(image_layer).pixels());
    check_same(*line.clipping(), expected());
    run([&] { return session.undo(&owner); });
    REQUIRE(wait_until([&] { return measured.size() == 3 && !line.measuring(); }));
    CHECK(measured[2] == session.document().layer(image_layer).pixels());
    check_same(*line.clipping(), expected());

    // Moved to the bottom, it receives nothing: a dash, and why in the tooltip.
    run([&] { return session.move_layer(&owner, layer, LayerId{}, 0); });
    REQUIRE(wait_until([&] { return line.text() == QStringLiteral("–"); }));
    CHECK(input() == nullptr);
    CHECK_FALSE(line.clipping().has_value());
    CHECK(line.toolTip().contains(QStringLiteral("No layer below the adjustment layer")));
    CHECK(measured.size() == 3);
    run([&] { return session.undo(&owner); });
    REQUIRE(wait_until([&] { return measured.size() == 4 && !line.measuring(); }));
    check_same(*line.clipping(), expected());
    CHECK(line.toolTip() == BlackPointLine::help_text());
}

TEST_CASE("Statistical Stretch says why a layer leaves a sky at white as it is",
          "[app][statistical_stretch_window]") {
    Fixture fixture("sky_at_white");
    BlackPointLine& line = *fixture.line;
    auto bright = std::make_shared<Image>(17, 3, 1);
    for (float& sample : bright->samples()) {
        sample = 1.5F;
    }
    const auto settled = [&] {
        return wait_until([&] { return !line.measuring() && line.text() == QStringLiteral("–"); });
    };

    // The process refuses the image: its words.
    line.set_image(bright);
    REQUIRE(settled());
    CHECK_FALSE(line.clipping().has_value());
    const QString refusal = line.toolTip();
    CHECK(refusal.contains(QStringLiteral("Statistical Stretch")));

    // As what a layer receives it stays as it is.
    line.set_image(bright, true);
    REQUIRE(settled());
    CHECK_FALSE(line.clipping().has_value());
    CHECK(line.toolTip() ==
          QStringLiteral("The sky is at or above white, so the image stays as it is."));

    // The window of a layer passes on that its input is one.
    ImageSession& session = fixture.colour->session();
    QObject owner;
    const auto run = [&](const std::function<bool()>& change) {
        REQUIRE(change());
        REQUIRE(wait_until([&] { return !session.busy(); }));
    };
    auto above = std::make_shared<Image>(session.image()->width(), session.image()->height(),
                                         session.image()->channels());
    for (float& sample : above->samples()) {
        sample = 1.5F;
    }
    run([&] {
        return session.add_layer_from_image(&owner, above, starbench::ImageMetadata{},
                                            QStringLiteral("above"));
    });
    run([&] {
        return session.add_adjustment_layer(&owner, stretch(), stretch().default_parameters());
    });
    ProcessWindow* bound =
        fixture.window.open_adjustment_window(session, session.document().active_layer());
    REQUIRE(bound != nullptr);
    const BlackPointLine& own = *bound->black_point_line();
    REQUIRE(wait_until([&] { return !own.measuring() && own.text() == QStringLiteral("–"); }));
    CHECK(own.toolTip() ==
          QStringLiteral("The sky is at or above white, so the image stays as it is."));
}
