// SPDX-License-Identifier: GPL-3.0-or-later

// The histogram panel: its place below the history and its View entry, the histogram of the
// active image as its view shows it, following another image becoming active, a step, undo, the
// preview of a process window and closing; colour and mono images and the line below the plot;
// the logarithmic scale kept in the settings; nothing counted while the panel is hidden or
// folded; an arrangement stored before there was a histogram panel; and results that come too
// late, which never replace a newer one. Where the order of computations matters, the test
// decides when each one ends instead of relying on timing.

#include "app_test_support.h"
#include "clipping.h"
#include "curve_editor.h"
#include "floating_process_window.h"
#include "histogram_panel.h"
#include "histogram_plot.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "live_histogram.h"
#include "main_window.h"
#include "numbers.h"
#include "panel_dock.h"
#include "parameter_form.h"
#include "process_window.h"
#include "small_widgets.h"
#include "style.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPointer>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::app::HistogramPanel;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::PanelArrangement;
using starbench::app::PanelDock;
using starbench::app::PanelPlace;
using starbench::app::SampleHistogram;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

ParameterSet midtone(double value) {
    ParameterSet parameters = starbench::app::test::process("midtone_stretch").default_parameters();
    parameters.set("midtone", value);
    return parameters;
}

/// Applies midtone_stretch with the value and waits until the step has ended.
void apply(ImageSession& session, double value) {
    QObject owner;
    const std::size_t steps = session.document().history_position();
    REQUIRE(session.apply(&owner, starbench::app::test::process("midtone_stretch"), midtone(value),
                          cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history_position() == steps + 1);
}

/// A colour image one.fits and a grey image two.fits in a fresh folder.
struct Files {
    explicit Files(const char* folder)
        : directory(starbench::test::fresh_directory(folder)), one(directory / "one.fits"),
          two(directory / "two.fits") {
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3, 1), one);
        starbench::save_image(starbench::app::test::linear_image(64, 48, 1, 2), two);
    }

    std::filesystem::path directory;
    std::filesystem::path one;
    std::filesystem::path two;
};

/// A main window of a small screen, shown, with the histogram panel.
struct Shown {
    explicit Shown(const char* name)
        : settings(QStringLiteral("histogram-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    [[nodiscard]] HistogramPanel& panel() const { return window.histogram_panel(); }
    [[nodiscard]] PanelDock& dock(const char* name) const {
        PanelDock* found = window.arrangement().dock(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return *found;
    }
    [[nodiscard]] QAction* action() const {
        auto* found = window.findChild<QAction*>(QStringLiteral("show_histogram"));
        REQUIRE(found != nullptr);
        return found;
    }

    /// Opens the file and returns its window, the active one.
    ImageWindow* open(const std::filesystem::path& file) {
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        return opened;
    }

    void close(ImageWindow* image) {
        const QPointer<ImageWindow> open(image);
        window.close_image_window(image);
        REQUIRE(wait_until([&] { return open.isNull(); }));
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// Whether the panel shows the histogram of what the session shows now, nothing computing.
bool shows(const HistogramPanel& panel, const ImageSession& session) {
    return panel.session() == &session && !panel.computing() && panel.histogram() != nullptr &&
           panel.histogram_image() == session.shown().image;
}

/// Waits until the panel shows the histogram of what the session shows, and checks the counts:
/// those of the whole image in the bins of the process windows.
void check_follows(const HistogramPanel& panel, const ImageSession& session) {
    REQUIRE(wait_until([&] { return shows(panel, session); }));
    const SampleHistogram expected = starbench::app::fine_sample_histogram(*session.shown().image);
    CHECK(panel.histogram()->counts == expected.counts);
    CHECK(panel.histogram()->edges == expected.edges);
    CHECK(panel.plot()->has_counts());
}

/// A computation that ends only when the test says so.
struct HeldComputations {
    struct Held {
        std::shared_ptr<const Image> image;
        std::function<void(std::shared_ptr<const SampleHistogram>)> done;
    };

    explicit HeldComputations(HistogramPanel& panel) {
        panel.set_computation(
            [this](std::shared_ptr<const Image> image,
                   std::function<void(std::shared_ptr<const SampleHistogram>)> done) {
                held.push_back({std::move(image), std::move(done)});
            });
    }

    /// Ends the computation of the index, with the true histogram of its image.
    void end(std::size_t index) {
        REQUIRE(index < held.size());
        Held computation = std::move(held[index]);
        held.erase(held.begin() + static_cast<std::ptrdiff_t>(index));
        computation.done(std::make_shared<const SampleHistogram>(
            starbench::app::fine_sample_histogram(*computation.image)));
    }

    std::vector<Held> held;
};

void send_move(QWidget& widget, QPointF at) {
    QMouseEvent move(QEvent::MouseMove, at, widget.mapToGlobal(at), Qt::NoButton, Qt::NoButton,
                     Qt::NoModifier);
    QApplication::sendEvent(&widget, &move);
}

void send_leave(QWidget& widget) {
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&widget, &leave);
}

} // namespace

TEST_CASE("histogram panel: below the history at the right, with an entry in the View menu",
          "[app][histogram_panel]") {
    Shown shown("place");
    PanelDock& histogram = shown.dock("histogram_dock");
    PanelDock& history = shown.dock("history_dock");
    HistogramPanel& panel = shown.panel();
    CHECK(&histogram.panel() == &panel);
    CHECK(histogram.place() == PanelPlace::right);
    CHECK(histogram.isVisible());
    CHECK_FALSE(histogram.folded());
    CHECK(history.geometry().bottom() < histogram.geometry().top());
    CHECK(histogram.geometry().left() == history.geometry().left());
    CHECK(histogram.width() == history.width());
    CHECK(panel.width() >= 200);
    CHECK(histogram.strip().toolTip() ==
          QStringLiteral("Shows the histogram of the active image."));

    // The View menu lists it with the other panels and shows and hides it.
    QAction* action = shown.action();
    CHECK(action->text() == QStringLiteral("Histo&gram"));
    CHECK(action->isChecked());
    bool listed = false;
    for (QAction* menu : shown.window.menuBar()->actions()) {
        if (menu->menu() != nullptr && menu->text() == QStringLiteral("&View")) {
            listed = menu->menu()->actions().contains(action);
        }
    }
    CHECK(listed);
    action->trigger();
    QApplication::processEvents();
    CHECK(histogram.isHidden());
    CHECK_FALSE(action->isChecked());
    action->trigger();
    QApplication::processEvents();
    CHECK(histogram.isVisible());
    CHECK(action->isChecked());

    // Default Arrangement puts it back below the history.
    shown.window.arrangement().move_to(histogram, Qt::LeftDockWidgetArea);
    QApplication::processEvents();
    REQUIRE(histogram.place() == PanelPlace::left);
    shown.window.arrangement().default_action()->trigger();
    QApplication::processEvents();
    CHECK(histogram.place() == PanelPlace::right);
    CHECK(history.geometry().bottom() < histogram.geometry().top());

    // Without an image it says so, in place of the plot.
    CHECK(panel.session() == nullptr);
    CHECK(panel.empty_label()->isVisible());
    CHECK(panel.empty_label()->text() == QStringLiteral("No image"));
    CHECK_FALSE(panel.plot()->isVisible());
    CHECK(panel.readout()->text().isEmpty());
}

TEST_CASE("histogram panel: follows the active image, a step, undo, a preview and closing",
          "[app][histogram_panel]") {
    const Files files("app_histogram_panel_follow");
    Shown shown("follow");
    HistogramPanel& panel = shown.panel();

    ImageWindow* first = shown.open(files.one);
    ImageSession& one = first->session();
    check_follows(panel, one);
    CHECK(panel.histogram()->counts.size() == 3);
    CHECK(panel.title_label()->text() == QStringLiteral("one"));
    CHECK(panel.plot()->isVisible());
    CHECK_FALSE(panel.empty_label()->isVisible());

    ImageWindow* second = shown.open(files.two);
    ImageSession& two = second->session();
    check_follows(panel, two);
    CHECK(panel.histogram()->counts.size() == 1);
    CHECK(panel.title_label()->text() == QStringLiteral("two"));

    shown.window.activate(first);
    check_follows(panel, one);
    const std::shared_ptr<const Image> opened = one.shown().image;

    // A step, and undo.
    apply(one, 0.2);
    check_follows(panel, one);
    CHECK(panel.histogram_image() != opened);
    shown.window.undo_action()->trigger();
    REQUIRE(wait_until([&] { return !one.busy() && one.document().history_position() == 0; }));
    check_follows(panel, one);
    CHECK(panel.histogram()->counts == starbench::app::fine_sample_histogram(*opened).counts);

    // The preview of a process window: the histogram of its result, of the whole image.
    starbench::app::ProcessWindow* window =
        shown.window.open_process_window(starbench::app::test::process("midtone_stretch"));
    REQUIRE(window != nullptr);
    window->form().set_parameters(midtone(0.1));
    window->set_preview(true);
    REQUIRE(wait_until([&] {
        const ImageSession::Shown seen = one.shown();
        return seen.preview_result && !seen.quick && !one.preview_busy();
    }));
    check_follows(panel, one);
    CHECK(panel.histogram_image() != one.image());
    const SampleHistogram previewed = *panel.histogram();
    CHECK(previewed.counts != starbench::app::fine_sample_histogram(*opened).counts);
    // The end of the preview: the document's render again.
    window->set_preview(false);
    REQUIRE(wait_until([&] { return one.preview_owner() == nullptr; }));
    check_follows(panel, one);
    CHECK(panel.histogram_image() == one.image());

    // The display stretch only changes how the image is shown.
    first->view().set_display_stretch(!first->view().display_stretch());
    QApplication::processEvents();
    CHECK(shows(panel, one));
    CHECK(panel.histogram()->counts == starbench::app::fine_sample_histogram(*opened).counts);

    // Closing: the next image, then none.
    window->close();
    shown.close(first);
    REQUIRE(wait_until([&] { return panel.session() == &two; }));
    check_follows(panel, two);
    shown.close(second);
    REQUIRE(wait_until([&] { return panel.session() == nullptr; }));
    CHECK(panel.histogram() == nullptr);
    CHECK_FALSE(panel.plot()->has_counts());
    CHECK(panel.empty_label()->isVisible());
    CHECK(panel.title_label()->text().isEmpty());
}

TEST_CASE("histogram panel: showing and hiding a layer back and forth counts each picture once",
          "[app][histogram_panel]") {
    const Files files("app_histogram_panel_visibility");
    Shown shown("visibility");
    HistogramPanel& panel = shown.panel();
    ImageSession& session = shown.open(files.one)->session();
    QObject owner;
    REQUIRE(session.add_adjustment_layer(&owner, starbench::app::test::process("midtone_stretch"),
                                         midtone(0.2)));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    check_follows(panel, session);
    const starbench::LayerId layer = session.document().layer_at(1).id();
    const auto toggle = [&](bool visible) {
        REQUIRE(session.set_layer_visible(&owner, layer, visible));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        check_follows(panel, session);
    };
    const std::size_t counted = panel.computations_started();
    toggle(false);
    CHECK(panel.computations_started() == counted + 1);
    // Back and forth: the render cache gives the same pictures, whose histograms are known.
    toggle(true);
    toggle(false);
    toggle(true);
    CHECK(panel.computations_started() == counted + 1);
    CHECK(session.document().last_render_statistics().computed_layers == 0);
}

TEST_CASE("histogram panel: colour and grey images, and the line below the plot",
          "[app][histogram_panel]") {
    const Files files("app_histogram_panel_channels");
    Shown shown("channels");
    HistogramPanel& panel = shown.panel();
    const auto value = [](double number) {
        return starbench::app::number_locale().toString(number, 'f', 4);
    };

    ImageWindow* colour = shown.open(files.one);
    check_follows(panel, colour->session());
    // Without the pointer: the median of each channel, after its letter.
    const auto& statistics = *colour->session().shown().statistics;
    REQUIRE(statistics.size() == 3);
    CHECK(panel.readout()->text() == QStringLiteral("Median R %1  G %2  B %3")
                                         .arg(value(statistics[0].median),
                                              value(statistics[1].median),
                                              value(statistics[2].median)));
    // Under the pointer: the value of the column there and each channel's share of its samples.
    starbench::app::HistogramPlot& plot = *panel.plot();
    const QRectF area = plot.plot_rect();
    const double x = plot.to_x(statistics[1].median);
    REQUIRE(area.left() <= x);
    REQUIRE(x < area.right());
    send_move(plot, QPointF(x, area.center().y()));
    const double column = std::floor(x - area.left());
    const double middle =
        (plot.from_x(area.left() + column) + plot.from_x(area.left() + column + 1.0)) / 2.0;
    const QString text = panel.readout()->text();
    CAPTURE(text);
    CHECK(text.startsWith(value(middle) + QStringLiteral(": R ")));
    CHECK(text.contains(QStringLiteral("  G ")));
    CHECK(text.contains(QStringLiteral("  B ")));
    CHECK(text.count(QStringLiteral(" %")) == 3);
    // The column of the green median holds some of the green samples.
    CHECK_FALSE(text.contains(QStringLiteral("G 0.00 %")));
    send_leave(plot);
    CHECK(panel.readout()->text().startsWith(QStringLiteral("Median R ")));

    ImageWindow* grey = shown.open(files.two);
    check_follows(panel, grey->session());
    const auto& grey_statistics = *grey->session().shown().statistics;
    REQUIRE(grey_statistics.size() == 1);
    CHECK(panel.readout()->text() ==
          QStringLiteral("Median %1").arg(value(grey_statistics[0].median)));
    send_move(plot, QPointF(plot.to_x(grey_statistics[0].median), area.center().y()));
    CHECK(panel.readout()->text().count(QStringLiteral(" %")) == 1);
    CHECK_FALSE(panel.readout()->text().contains(QStringLiteral("R ")));
    send_leave(plot);
}

TEST_CASE("histogram panel: the logarithmic scale is kept in the settings",
          "[app][histogram_panel]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("histogram-logarithmic"));
    {
        MainWindow first(pool, settings.settings);
        HistogramPanel& panel = first.histogram_panel();
        CHECK_FALSE(panel.logarithmic());
        CHECK_FALSE(panel.plot()->logarithmic());
        QToolButton& button = *panel.logarithmic_button();
        CHECK(button.text() == QStringLiteral("Log"));
        button.click();
        CHECK(panel.logarithmic());
        CHECK(panel.plot()->logarithmic());
        CHECK(settings.store.value(QString::fromLatin1(HistogramPanel::logarithmic_key)).toBool());
    }
    MainWindow second(pool, settings.settings);
    CHECK(second.histogram_panel().logarithmic());
    CHECK(second.histogram_panel().logarithmic_button()->isChecked());
    second.histogram_panel().set_logarithmic(false);
    CHECK_FALSE(second.histogram_panel().logarithmic_button()->isChecked());
    CHECK_FALSE(
        settings.store.value(QString::fromLatin1(HistogramPanel::logarithmic_key)).toBool());
}

TEST_CASE("histogram panel: nothing is counted while it is hidden or folded",
          "[app][histogram_panel]") {
    const Files files("app_histogram_panel_hidden");
    Shown shown("hidden");
    HistogramPanel& panel = shown.panel();
    ImageWindow* first = shown.open(files.one);
    ImageSession& one = first->session();
    check_follows(panel, one);
    const std::size_t counted = panel.computations_started();

    // Hidden from the View menu: a step, another image, all without counting.
    shown.action()->trigger();
    QApplication::processEvents();
    REQUIRE_FALSE(panel.isVisible());
    apply(one, 0.3);
    ImageWindow* second = shown.open(files.two);
    shown.window.activate(first);
    panel.update_now();
    QTest::qWait(100);
    CHECK(panel.computations_started() == counted);
    CHECK_FALSE(panel.computing());

    // Shown again, it catches up with what is shown now.
    shown.action()->trigger();
    check_follows(panel, one);
    CHECK(panel.computations_started() == counted + 1);

    // Folded likewise.
    panel.set_expanded(false);
    QApplication::processEvents();
    apply(one, 0.4);
    panel.update_now();
    QTest::qWait(100);
    CHECK(panel.computations_started() == counted + 1);
    panel.set_expanded(true);
    check_follows(panel, one);
    CHECK(panel.computations_started() == counted + 2);
    shown.close(second);
}

TEST_CASE("histogram panel: an arrangement stored before there was one gets it at its place",
          "[app][histogram_panel]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("histogram-old-arrangement"));
    const bool fold_right = GENERATE(false, true);
    CAPTURE(fold_right);
    {
        // The arrangement of a user, stored by a program without the histogram panel: the tool
        // panel moved to the bottom, the console hidden, the right column perhaps folded.
        MainWindow first(pool, settings.settings);
        first.set_confirm_discard(false);
        first.resize(1366, 768);
        first.show();
        REQUIRE(QTest::qWaitForWindowExposed(&first));
        PanelArrangement& arrangement = first.arrangement();
        arrangement.move_to(*arrangement.dock(QStringLiteral("tool_panel_dock")),
                            Qt::BottomDockWidgetArea);
        arrangement.dock(QStringLiteral("console_dock"))->hide();
        // Out of the arrangement under another name: the main window keeps the place of a
        // panel taken out under its name, which a program without the panel never stored.
        PanelDock& histogram = *arrangement.dock(QStringLiteral("histogram_dock"));
        histogram.setObjectName(QStringLiteral("no_such_dock"));
        first.removeDockWidget(&histogram);
        if (fold_right) {
            arrangement.dock(QStringLiteral("history_dock"))->set_folded(true);
        }
        QApplication::processEvents();
        REQUIRE(first.dockWidgetArea(&histogram) == Qt::NoDockWidgetArea);
        first.close();
    }
    REQUIRE_FALSE(settings.store.value(QString::fromLatin1(PanelArrangement::state_key))
                      .toByteArray()
                      .isEmpty());
    MainWindow second(pool, settings.settings);
    second.set_confirm_discard(false);
    second.resize(1366, 768);
    // The stored arrangement is used, not the default one.
    REQUIRE(second.restore_arrangement());
    second.show();
    REQUIRE(QTest::qWaitForWindowExposed(&second));
    QApplication::processEvents();
    const PanelArrangement& arrangement = second.arrangement();
    PanelDock& histogram = *arrangement.dock(QStringLiteral("histogram_dock"));
    PanelDock& history = *arrangement.dock(QStringLiteral("history_dock"));
    PanelDock& layers = *arrangement.dock(QStringLiteral("layers_dock"));
    CHECK(arrangement.dock(QStringLiteral("tool_panel_dock"))->place() == PanelPlace::bottom);
    CHECK_FALSE(arrangement.dock(QStringLiteral("console_dock"))->isVisible());
    // The new panel at its default place, below the history, shown; folded with its edge.
    CHECK(histogram.place() == PanelPlace::right);
    CHECK(histogram.isVisible());
    CHECK(second.findChild<QAction*>(QStringLiteral("show_histogram"))->isChecked() != fold_right);
    CHECK(histogram.folded() == fold_right);
    CHECK(history.folded() == fold_right);
    CHECK(layers.folded() == fold_right);
    if (!fold_right) {
        CHECK(history.geometry().bottom() < histogram.geometry().top());
        CHECK(histogram.geometry().left() == history.geometry().left());
        CHECK(histogram.height() >= 100);
        CHECK(layers.geometry().bottom() < history.geometry().top());
    } else {
        history.set_folded(false);
        QApplication::processEvents();
        CHECK_FALSE(histogram.folded());
        CHECK(history.geometry().bottom() < histogram.geometry().top());
    }

    // Stored again, it is named and comes back as it was left.
    second.arrangement().dock(QStringLiteral("histogram_dock"))->float_out();
    QApplication::processEvents();
    second.close();
    MainWindow third(pool, settings.settings);
    REQUIRE(third.restore_arrangement());
    third.show();
    QApplication::processEvents();
    CHECK(third.arrangement().dock(QStringLiteral("histogram_dock"))->place() ==
          PanelPlace::floating);
}

TEST_CASE("histogram panel: a result that comes too late never replaces a newer one",
          "[app][histogram_panel]") {
    const Files files("app_histogram_panel_stale");
    Shown shown("stale");
    HistogramPanel& panel = shown.panel();
    HeldComputations computations(panel);

    // Another image becomes active while the first one's histogram is being counted: the
    // first result, coming last, is not shown.
    ImageWindow* first = shown.open(files.one);
    ImageSession& one = first->session();
    panel.update_now();
    REQUIRE(computations.held.size() == 1);
    CHECK(computations.held[0].image == one.shown().image);
    ImageWindow* second = shown.open(files.two);
    ImageSession& two = second->session();
    panel.update_now();
    REQUIRE(computations.held.size() == 2);
    CHECK(computations.held[1].image == two.shown().image);
    computations.end(1);
    CHECK(shows(panel, two));
    computations.end(0);
    CHECK(shows(panel, two));
    CHECK(panel.histogram()->counts.size() == 1);

    // Changes while one is counted: they are coalesced into one more computation, of the state
    // shown when the first ends.
    shown.window.activate(first);
    panel.update_now();
    REQUIRE(computations.held.size() == 1);
    const std::shared_ptr<const Image> opened = one.shown().image;
    CHECK(computations.held[0].image == opened);
    apply(one, 0.2);
    panel.update_now();
    apply(one, 0.3);
    panel.update_now();
    apply(one, 0.4);
    panel.update_now();
    CHECK(computations.held.size() == 1);
    const std::size_t started = panel.computations_started();
    computations.end(0);
    // The result of the opened state is newer than what was shown (nothing of this image).
    CHECK(panel.histogram_image() == opened);
    REQUIRE(computations.held.size() == 1);
    CHECK(panel.computations_started() == started + 1);
    CHECK(computations.held[0].image == one.shown().image);
    computations.end(0);
    CHECK(shows(panel, one));
    CHECK(computations.held.empty());

    // The image closes while its histogram is counted: the panel stays empty.
    apply(one, 0.5);
    panel.update_now();
    REQUIRE(computations.held.size() == 1);
    shown.close(second);
    shown.window.activate(first);
    const std::size_t held = computations.held.size();
    shown.close(first);
    REQUIRE(wait_until([&] { return panel.session() == nullptr; }));
    for (std::size_t i = held; i > 0; --i) {
        computations.end(i - 1);
    }
    CHECK(panel.histogram() == nullptr);
    CHECK_FALSE(panel.plot()->has_counts());
    CHECK(panel.empty_label()->isVisible());
}

TEST_CASE("histogram panel: Log in the header, the values below the plot and the clipped samples",
          "[app][histogram_panel]") {
    const std::filesystem::path folder =
        starbench::test::fresh_directory("app_histogram_panel_clipped");
    // 100 samples: 20 at 0, 5 at 1, the rest in between.
    Image image(10, 10, 1);
    std::size_t index = 0;
    for (float& sample : image.plane(0)) {
        sample = index < 20 ? 0.0F : index < 25 ? 1.0F : 0.5F;
        ++index;
    }
    const std::filesystem::path file = folder / "clipped.fits";
    starbench::save_image(image, file);
    Shown shown("clipped");
    HistogramPanel& panel = shown.panel();

    // Log is a switch in the panel's header, not a button below the plot.
    QToolButton& log = *panel.logarithmic_button();
    CHECK(log.parentWidget() == panel.header());
    CHECK(log.isVisible());
    CHECK(log.isCheckable());
    CHECK(panel.header()->rect().contains(log.geometry()));

    // Without an image the panel says so in one muted line in its middle.
    QLabel& empty = *panel.empty_label();
    CHECK((empty.alignment() & Qt::AlignHCenter) != 0);
    CHECK(empty.palette().color(QPalette::WindowText) == starbench::app::muted_text_colour());
    CHECK(panel.clipping()->text().isEmpty());

    shown.open(file);
    REQUIRE(wait_until([&] { return panel.histogram() != nullptr && !panel.computing(); }));
    const QString clipped = panel.clipping()->text();
    CAPTURE(clipped);
    CHECK(clipped == QStringLiteral("Clipped 20.00 % at 0 · 5.00 % at 1"));
    CHECK(panel.clipping()->isVisible());
    // The lines below the plot are as wide as each other: no button beside them.
    CHECK(panel.readout()->width() == panel.clipping()->width());
    CHECK(panel.readout()->width() >= panel.width() - 16);

    // The plot keeps a line below its area for the values 0 to 1.
    const starbench::app::HistogramPlot& plot = *panel.plot();
    CHECK(plot.plot_rect().bottom() + plot.fontMetrics().height() * 0.8 <= plot.height());
    CHECK(plot.from_x(plot.plot_rect().left()) == 0.0);
    CHECK(std::abs(plot.from_x(plot.plot_rect().right()) - 1.0) < 1e-9);
}

TEST_CASE("clipping compares the same pixel, channel and limit", "[app][histogram_panel]") {
    using namespace starbench::app;
    Image before(4, 1, 3);
    std::ranges::fill(before.samples(), 0.5F);
    before.at(0, 0, 0) = 0.0F;
    before.at(1, 0, 1) = 1.0F;
    Image after = before;
    after.at(0, 0, 1) = -0.5F;
    after.at(0, 0, 2) = 1.5F;
    after.at(1, 0, 0) = 1.0F;
    after.at(2, 0, 0) = std::numeric_limits<float>::quiet_NaN();
    after.at(3, 0, 0) = 0.0F;

    const auto both = measure_clipping(after, &before, true);
    CHECK(both.mask == std::vector<std::uint8_t>{3, 2, 0, 1});
    CHECK(both.channels[0].total == 3);
    CHECK(both.channels[0].low == 1);
    CHECK(both.channels[0].high == 1);
    CHECK(both.channels[1].high == 0);
    CHECK(both.channels[2].high == 1);
    CHECK(measure_clipping(after, &before, true, 0).mask ==
          std::vector<std::uint8_t>{0, 2, 0, 1});
    CHECK(measure_clipping(after, nullptr, false).channels[0].low == 2);
    CHECK(measure_clipping(after, nullptr, false).mask.empty());
    const Image wrong(1, 1, 1);
    CHECK(measure_clipping(after, &wrong, true).mask.empty());
    CHECK(histogram_axis(3) == std::vector<std::size_t>{0, 1, 2});
    const auto axis = histogram_axis(6000);
    CHECK(axis.size() == 384);
    CHECK(axis.front() < 16);
    CHECK(axis.back() >= 5984);
}

TEST_CASE("Curves and the dock share a quick histogram and clipping switches",
          "[app][histogram_panel][curve_editor]") {
    const Files files("app_live_clipping");
    Shown shown("live_clipping");
    HistogramPanel& panel = shown.panel();
    ImageSession& session = shown.open(files.one)->session();
    check_follows(panel, session);
    const auto& curves = starbench::app::test::process("curves");
    auto* window = shown.window.open_process_window(curves);
    REQUIRE(window);
    auto* editor = window->form().target_editor();
    REQUIRE(editor);
    auto parameters = curves.default_parameters();
    parameters.set("points", starbench::PointList{{0.0, 1.0}, {1.0, 1.0}});
    window->form().set_parameters(parameters);
    session.hold_exact_preview(true);
    session.show_view_area({0.0, 0.0, 2.0, 16, 16});
    window->set_preview(true);
    auto& live = starbench::app::LiveHistogram::of(session);
    REQUIRE(wait_until([&] {
        return session.shown().quick && live.result().approximate &&
               live.result().histogram == panel.histogram() && editor->plot()->has_output();
    }));
    CHECK(panel.clipping()->text().startsWith(QStringLiteral("≈")));
    REQUIRE(live.result().image);
    CHECK(live.result().image->width() == session.image()->width());
    CHECK(live.result().image->height() == session.image()->height());
    auto* high = editor->findChild<QToolButton*>(QStringLiteral("clip_high"));
    auto* other = panel.findChild<QToolButton*>(QStringLiteral("clip_high"));
    auto* fresh = panel.findChild<QToolButton*>(QStringLiteral("clip_new"));
    auto* peer = editor->findChild<QToolButton*>(QStringLiteral("clip_new"));
    auto* channel = panel.findChild<QComboBox*>(QStringLiteral("clip_channel"));
    REQUIRE(high);
    REQUIRE(other);
    REQUIRE(fresh);
    REQUIRE(peer);
    REQUIRE(channel);
    high->click();
    CHECK(other->isChecked());
    fresh->click();
    CHECK(peer->isChecked());
    channel->setCurrentIndex(1);
    REQUIRE(wait_until([&] { return !live.result().mask.empty(); }));
    CHECK(live.result().counts.front().high > 0);
    session.hold_exact_preview(false);
    REQUIRE(wait_until([&] {
        return !session.shown().quick && session.shown().preview_result &&
               live.result().image == session.shown().image && shows(panel, session);
    }));
    CHECK_FALSE(panel.clipping()->text().startsWith(QStringLiteral("≈")));
    REQUIRE(live.result().mask.size() == session.image()->plane_size());
    QImage frame(64, 48, QImage::Format_RGB32);
    frame.fill(Qt::black);
    live.draw(frame, {0.0, 0.0, 1.0, 64, 48});
    for (int y = 0; y < frame.height(); ++y) {
        for (int x = 0; x < frame.width(); ++x) {
            const auto i = static_cast<std::size_t>(y * frame.width() + x);
            const auto expected = live.result().mask[i] & starbench::app::highlight_clip
                                      ? qRgb(255, 45, 40)
                                      : qRgb(0, 0, 0);
            REQUIRE(frame.pixel(x, y) == expected);
        }
    }
    CHECK(panel.histogram()->counts ==
          starbench::app::fine_sample_histogram(*session.shown().image).counts);
    other->click();
    CHECK_FALSE(high->isChecked());
    window->set_preview(false);
    check_follows(panel, session);
    CHECK_FALSE(editor->plot()->has_output());
    CHECK_FALSE(fresh->isEnabled());
}

TEST_CASE("closing Curves clears only the clipping warnings switched on there",
          "[app][histogram_panel][curve_editor]") {
    const bool mark_highlights_in_panel = GENERATE(false, true);
    const auto folder = starbench::test::fresh_directory("app_close_clipping");
    Image image(2, 1, 1);
    image.at(0, 0, 0) = 0.0F;
    image.at(1, 0, 0) = 1.0F;
    const auto file = folder / "limits.fits";
    starbench::save_image(image, file);
    Shown shown("close_clipping");
    auto& session = shown.open(file)->session();
    auto& live = starbench::app::LiveHistogram::of(session);
    auto& panel = shown.panel();
    check_follows(panel, session);
    auto* window = shown.window.open_process_window(starbench::app::test::process("curves"));
    REQUIRE(window);
    auto* low = window->findChild<QToolButton*>(QStringLiteral("clip_low"));
    auto* peer = panel.findChild<QToolButton*>(QStringLiteral("clip_low"));
    auto* high = panel.findChild<QToolButton*>(QStringLiteral("clip_high"));
    REQUIRE(low);
    REQUIRE(peer);
    REQUIRE(high);
    if (mark_highlights_in_panel) {
        high->click();
    }
    low->click();
    REQUIRE(peer->isChecked());
    REQUIRE(wait_until([&] { return !live.result().mask.empty(); }));
    QImage frame(2, 1, QImage::Format_RGB32);
    frame.fill(Qt::black);
    live.draw(frame, {0.0, 0.0, 1.0, 2, 1});
    REQUIRE(frame.pixel(0, 0) == qRgb(30, 110, 255));

    const QPointer<starbench::app::ProcessWindow> watched(window);
    auto* floating = shown.window.floating_window_of(window);
    REQUIRE(floating);
    floating->close();
    REQUIRE(wait_until([&] { return watched.isNull(); }));
    CHECK_FALSE(peer->isChecked());
    CHECK(high->isChecked() == mark_highlights_in_panel);
    if (mark_highlights_in_panel) {
        REQUIRE(wait_until([&] { return !live.result().mask.empty(); }));
    } else {
        CHECK(live.result().mask.empty());
    }
    frame.fill(Qt::black);
    live.draw(frame, {0.0, 0.0, 1.0, 2, 1});
    CHECK(frame.pixel(0, 0) == qRgb(0, 0, 0));
    CHECK(frame.pixel(1, 0) == (mark_highlights_in_panel ? qRgb(255, 45, 40) : qRgb(0, 0, 0)));

    if (mark_highlights_in_panel) {
        panel.set_expanded(false);
        CHECK(live.result().mask.empty());
        panel.set_expanded(true);
        CHECK_FALSE(high->isChecked());
    }
}
