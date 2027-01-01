// SPDX-License-Identifier: GPL-3.0-or-later

// The editor of point list parameters: the rules of the declaration, the curve it draws against
// the process, the mouse and the keys, exact numbers, presets, the histogram of the target and
// the marker of the samples under the pointer; for Curves the row of target buttons, the curves
// each target keeps, the resets, grey images, the preview of several curves and the range of
// tones on the horizontal axis.

#include "app_test_support.h"
#include "compute_devices.h"
#include "curve_editor.h"
#include "image_session.h"
#include "image_view.h"
#include "parameter_form.h"
#include "process_icon_file.h"
#include "process_window.h"
#include "style.h"

#include <starbench/document.h>
#include <starbench/mask_brush.h>
#include <starbench/point_curve.h>
#include <starbench/process.h>
#include <starbench/tone_range.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTest>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using starbench::Point;
using starbench::PointList;
using starbench::PointListParameter;
using starbench::app::CurveEditor;
using starbench::app::CurvePlot;
using starbench::app::ParameterForm;
using starbench::app::PointListEditing;
using starbench::app::test::wait_until;

namespace {

const PointListParameter& curves_points() {
    return std::get<PointListParameter>(
        starbench::app::test::process("curves").declaration().find_parameter("points")->kind);
}

QPoint at(const CurvePlot& plot, Point point) { return plot.to_widget(point).toPoint(); }

/// A form of the curves process, shown, with its curve editor.
struct CurvesForm {
    CurvesForm() : form(starbench::app::test::process("curves").declaration()) {
        form.resize(420, 520);
        form.show();
        REQUIRE(QTest::qWaitForWindowExposed(&form));
        editor = form.findChild<CurveEditor*>(QStringLiteral("points"));
        REQUIRE(editor != nullptr);
        plot = editor->plot();
    }

    [[nodiscard]] const std::vector<Point>& points() const { return editor->editing().points(); }

    ParameterForm form;
    CurveEditor* editor = nullptr;
    CurvePlot* plot = nullptr;
};

/// The index of the target of a point list in the editor of the targets.
std::size_t target_index(const CurveEditor& editor, const char* list) {
    for (std::size_t i = 0; i < editor.target_count(); ++i) {
        if (editor.target_parameter(i).identifier == list) {
            return i;
        }
    }
    FAIL("no target " << list);
    return 0;
}

void type_number(QDoubleSpinBox& box, const QString& text) {
    box.setFocus();
    QLineEdit* line = box.findChild<QLineEdit*>();
    line->selectAll();
    QTest::keyClicks(line, text);
    QTest::keyClick(line, Qt::Key_Return);
}

} // namespace

TEST_CASE("curve editor: points stay within the rules of the declaration", "[app][curve_editor]") {
    PointListEditing editing(curves_points());
    CHECK(editing.value() == curves_points().default_value);
    CHECK(editing.resolution() == 1e-4);
    CHECK_FALSE(editing.can_remove());
    CHECK_FALSE(editing.remove(0));

    // Added where asked, rounded to the decimals, and selected.
    REQUIRE(editing.add(Point{0.500004, 0.700006}) == 1U);
    CHECK(editing.points()[1] == Point{0.5, 0.7});
    CHECK(editing.selected() == 1U);
    // A point where one is already goes beside it: x stays strictly increasing.
    REQUIRE(editing.add(Point{0.50004, 0.2}) == 2U);
    CHECK(editing.points()[2] == Point{0.5001, 0.2});
    // Moving stops one step before a neighbour, and y stays within its range.
    CHECK(editing.move(1, Point{0.9, 1.7}));
    CHECK(editing.points()[1] == Point{0.5, 1.0});
    CHECK(editing.move(2, Point{-3.0, -1.0}));
    CHECK(editing.points()[2] == Point{0.5001, 0.0});
    CHECK(editing.x_range(1) == std::pair{0.0001, 0.5});
    CHECK_FALSE(editing.move(1, Point{0.5, 1.0}));

    // No more points than allowed, none fewer.
    while (editing.can_add()) {
        const std::size_t before = editing.points().size();
        REQUIRE(editing.add(Point{0.6 + 0.02 * static_cast<double>(before), 0.5}));
    }
    CHECK(editing.points().size() == curves_points().maximum_count);
    CHECK_FALSE(editing.add(Point{0.3, 0.3}));
    while (editing.can_remove()) {
        REQUIRE(editing.remove(editing.points().size() - 1));
    }
    CHECK(editing.points().size() == curves_points().minimum_count);
    for (std::size_t i = 1; i < editing.points().size(); ++i) {
        CHECK(editing.points()[i - 1].x < editing.points()[i].x);
    }

    // Values from outside are kept exactly; neighbours closer than a step leave x where it is.
    const PointList exact{{0.10001, 0.5}, {0.10002, 0.6}, {0.10003, 0.7}};
    editing.set(exact);
    CHECK(editing.value() == exact);
    CHECK_FALSE(editing.selected());
    CHECK_FALSE(editing.x_range(1));
    CHECK(editing.move(1, Point{0.9, 0.25}));
    CHECK(editing.points()[1] == Point{0.10002, 0.25});
    CHECK(editing.x_range(0) == std::pair{0.0, 0.1});
    // No room for a point between them either.
    CHECK_FALSE(editing.add(Point{0.100015, 0.5}));
}

TEST_CASE("curve editor: the curve drawn is the curve the process applies", "[app][curve_editor]") {
    const starbench::Process& curves = starbench::app::test::process("curves");
    std::vector<PointList> lists = curves_points().examples;
    lists.push_back(curves_points().default_value);
    lists.push_back({{0.0, 0.9}, {0.123456789, 0.1}, {0.5, 0.55}, {0.51, 0.5}, {1.0, 0.02}});
    lists.push_back({{0.0, 0.0}, {0.3, 0.6}, {0.5, 1.0}, {0.6, 0.95}, {1.0, 0.3}});
    for (const auto& [interpolation, kind] :
         {std::pair{"monotone", starbench::PointCurve::monotone_cubic},
          std::pair{"akima", starbench::PointCurve::akima_cubic},
          std::pair{"spline", starbench::PointCurve::natural_cubic},
          std::pair{"linear", starbench::PointCurve::straight}}) {
        INFO(interpolation);
        for (const PointList& points : lists) {
            INFO(starbench::parameter_value_text(points));
            PointListEditing editing(curves_points());
            editing.set(points);
            editing.set_curve(kind);
            CurvePlot plot(editing);
            // 256 pixels of plot: every column at a multiple of 1/256, which a float holds
            // exactly.
            plot.resize(268, 160);
            REQUIRE(plot.plot_rect().width() == 256.0);
            const std::vector<Point> samples = plot.curve_samples();
            REQUIRE(samples.size() == 257U);
            starbench::Image ramp(samples.size(), 1, 1);
            for (std::size_t i = 0; i < samples.size(); ++i) {
                REQUIRE(samples[i].x == static_cast<double>(i) / 256.0);
                ramp.at(i, 0, 0) = static_cast<float>(samples[i].x);
            }
            starbench::ParameterSet parameters = curves.default_parameters();
            parameters.set("points", points);
            parameters.set("interpolation", std::string(interpolation));
            curves.apply(ramp, parameters);
            for (std::size_t i = 0; i < samples.size(); ++i) {
                INFO("x = " << samples[i].x);
                CHECK(static_cast<float>(samples[i].y) == ramp.at(i, 0, 0));
            }
        }
    }

    // A declaration that joins its points with straight lines is drawn so.
    PointListParameter straight = curves_points();
    straight.curve = starbench::PointCurve::straight;
    PointListEditing editing(straight);
    editing.set(PointList{{0.0, 0.0}, {0.5, 1.0}, {1.0, 0.0}});
    CurvePlot plot(editing);
    plot.resize(268, 160);
    const std::vector<Point> samples = plot.curve_samples();
    CHECK(samples[64].y == 0.5);
    CHECK(samples[128].y == 1.0);
    CHECK(samples[192].y == 0.5);
}

TEST_CASE("curve editor: the curve shape of the process chooses the curve drawn",
          "[app][curve_editor]") {
    CurvesForm fixture;
    auto* shape = fixture.form.findChild<QComboBox*>(QStringLiteral("interpolation"));
    REQUIRE(shape != nullptr);
    REQUIRE(shape->count() == 4);
    CHECK(shape->itemText(0) == QStringLiteral("Monotone"));
    CHECK(shape->itemText(1) == QStringLiteral("Akima"));
    CHECK(shape->itemText(2) == QStringLiteral("Cubic spline"));
    CHECK(shape->itemText(3) == QStringLiteral("Linear"));
    // Level points between a rise and a rise: the monotone curve stays level between them, the
    // rounded one swings above and below them.
    const PointList points{{0.0, 0.0}, {0.25, 0.5}, {0.75, 0.5}, {1.0, 1.0}};
    // A new form joins the points as Akima does, the default.
    CHECK(fixture.form.parameters().choice("interpolation") == "akima");
    CHECK(fixture.editor->curve() == starbench::PointCurve::akima_cubic);
    CHECK(shape->currentText() == QStringLiteral("Akima"));
    starbench::ParameterSet values = fixture.form.parameters();
    values.set("points", points);
    values.set("interpolation", std::string("monotone"));
    fixture.form.set_parameters(values);
    CHECK(fixture.editor->curve() == starbench::PointCurve::monotone_cubic);

    const auto drawn = [&] {
        const std::vector<Point> samples = fixture.plot->curve_samples();
        std::vector<double> xs;
        std::vector<double> ys;
        for (const Point& sample : samples) {
            xs.push_back(sample.x);
            ys.push_back(sample.y);
        }
        return std::pair{xs, ys};
    };
    const auto [xs, monotone] = drawn();
    REQUIRE(xs.size() > 100U);
    CHECK(monotone ==
          starbench::point_curve_values(starbench::PointCurve::monotone_cubic, points, xs));

    // Choosing Akima draws the Akima curve at once and changes the parameters.
    QSignalSpy changed(&fixture.form, &ParameterForm::changed);
    shape->setCurrentIndex(1);
    CHECK(changed.count() == 1);
    CHECK(fixture.form.parameters().choice("interpolation") == "akima");
    CHECK(fixture.form.parameters().points("points") == points);
    CHECK(fixture.editor->curve() == starbench::PointCurve::akima_cubic);
    const auto [same_xs, smooth] = drawn();
    REQUIRE(same_xs == xs);
    CHECK(smooth == starbench::point_curve_values(starbench::PointCurve::akima_cubic, points, xs));
    CHECK(*std::max_element(smooth.begin(),
                            smooth.end() - static_cast<std::ptrdiff_t>(xs.size() / 4)) > 0.54);
    CHECK(smooth != monotone);

    // The cubic spline and the straight lines, the same way.
    shape->setCurrentIndex(2);
    CHECK(fixture.form.parameters().choice("interpolation") == "spline");
    CHECK(fixture.editor->curve() == starbench::PointCurve::natural_cubic);
    CHECK(drawn().second ==
          starbench::point_curve_values(starbench::PointCurve::natural_cubic, points, xs));
    shape->setCurrentIndex(3);
    CHECK(fixture.form.parameters().choice("interpolation") == "linear");
    CHECK(fixture.editor->curve() == starbench::PointCurve::straight);
    const auto [linear_xs, linear] = drawn();
    CHECK(linear == starbench::point_curve_values(starbench::PointCurve::straight, points, xs));
    // Level between the two level points, straight on either side.
    CHECK(linear[xs.size() / 2] == 0.5);
    CHECK(*std::max_element(linear.begin(), linear.end()) == 1.0);

    // Parameters set from outside, and Reset, choose the curve as well.
    values.set("interpolation", std::string("monotone"));
    fixture.form.set_parameters(values);
    CHECK(fixture.editor->curve() == starbench::PointCurve::monotone_cubic);
    CHECK(drawn().second == monotone);
    values.set("interpolation", std::string("akima"));
    fixture.form.set_parameters(values);
    CHECK(fixture.editor->curve() == starbench::PointCurve::akima_cubic);
    // Restore Defaults: Akima, the second of the list.
    fixture.form.reset();
    CHECK(fixture.editor->curve() == starbench::PointCurve::akima_cubic);
    CHECK(shape->currentIndex() == 1);
}

TEST_CASE("curve editor: the preview follows the curve shape", "[app][curve_editor]") {
    // A ramp from 0 to 1, so that the two curves differ in many pixels.
    starbench::Image ramp(64, 32, 1);
    for (std::size_t i = 0; i < ramp.plane_size(); ++i) {
        ramp.samples()[i] = static_cast<float>(i) / static_cast<float>(ramp.plane_size() - 1);
    }
    starbench::app::test::SessionEnvironment environment;
    const auto session = environment.session(ramp, QStringLiteral("ramp"));
    starbench::app::ComputeDevices devices;
    const starbench::Process& curves = starbench::app::test::process("curves");
    starbench::app::ProcessWindow window(curves, devices);
    window.show();
    window.set_active_session(session.get());

    starbench::ParameterSet values = curves.default_parameters();
    values.set("points", PointList{{0.0, 0.0}, {0.25, 0.5}, {0.75, 0.5}, {1.0, 1.0}});
    values.set("interpolation", std::string("monotone"));
    window.form().set_parameters(values);
    window.set_preview(true);
    REQUIRE(window.preview_on());

    // What the preview shows with these parameters, by the CPU; a fast preview on a GPU device
    // differs from it by at most the declared tolerance.
    const auto expected = [&](const char* interpolation) {
        starbench::ParameterSet set = values;
        set.set("interpolation", std::string(interpolation));
        starbench::Document copy = session->document();
        copy.apply(curves, set);
        return *copy.render();
    };
    const double tolerance = curves.declaration().fast_gpu->tolerance;
    const auto shows = [&](const starbench::Image& image) {
        const auto& shown = session->shown();
        if (!shown.preview_result || shown.quick || session->preview_busy() ||
            shown.image == nullptr || shown.image->sample_count() != image.sample_count()) {
            return false;
        }
        for (std::size_t i = 0; i < image.sample_count(); ++i) {
            if (!(std::abs(shown.image->samples()[i] - image.samples()[i]) <= tolerance)) {
                return false;
            }
        }
        return true;
    };
    const starbench::Image monotone = expected("monotone");
    const starbench::Image smooth = expected("akima");
    double apart = 0.0;
    for (std::size_t i = 0; i < smooth.sample_count(); ++i) {
        apart = std::max(apart, std::abs(static_cast<double>(smooth.samples()[i]) -
                                         static_cast<double>(monotone.samples()[i])));
    }
    REQUIRE(apart > 100.0 * tolerance);
    REQUIRE(wait_until([&] { return shows(monotone); }));

    auto* shape = window.findChild<QComboBox*>(QStringLiteral("interpolation"));
    REQUIRE(shape != nullptr);
    shape->setCurrentIndex(shape->findData(QStringLiteral("akima")));
    CHECK(window.form().parameters().choice("interpolation") == "akima");
    REQUIRE(wait_until([&] { return shows(smooth); }));
    CHECK_FALSE(shows(monotone));
    window.set_preview(false);
}

TEST_CASE("curve editor: the mouse adds, drags and removes points", "[app][curve_editor]") {
    CurvesForm fixture;
    QSignalSpy changed(&fixture.form, &ParameterForm::changed);
    QSignalSpy help(&fixture.form, &ParameterForm::help_requested);
    CurvePlot& plot = *fixture.plot;

    // A click adds a point under the pointer.
    QTest::mousePress(&plot, Qt::LeftButton, {}, at(plot, Point{0.25, 0.5}));
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, at(plot, Point{0.25, 0.5}));
    REQUIRE(fixture.points().size() == 3U);
    const double pixel = 1.0 / plot.plot_rect().width();
    CHECK(std::abs(fixture.points()[1].x - 0.25) <= pixel);
    CHECK(std::abs(fixture.points()[1].y - 0.5) <= pixel * 2.0);
    CHECK(fixture.editor->editing().selected() == 1U);
    CHECK(changed.count() == 1);
    CHECK(fixture.form.parameters().points("points") == fixture.editor->value());
    CHECK(plot.hasFocus());

    // A drag moves it; while it goes on, changes are reported at most every interval.
    changed.clear();
    QElapsedTimer clock;
    clock.start();
    QTest::mousePress(&plot, Qt::LeftButton, {}, at(plot, fixture.points()[1]));
    constexpr int moves = 40;
    for (int i = 1; i <= moves; ++i) {
        const double t = static_cast<double>(i) / moves;
        QTest::mouseMove(&plot, at(plot, Point{0.25 + 0.4 * t, 0.5 + 0.3 * t}));
    }
    const auto during = changed.count();
    const auto elapsed = clock.elapsed();
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, at(plot, Point{0.65, 0.8}));
    INFO("changes during the drag: " << during << " in " << elapsed << " ms");
    CHECK(during >= 1);
    CHECK(during <= 2 + elapsed / CurveEditor::drag_report_interval.count());
    CHECK(during < moves);
    // The end of the drag reports the last position.
    CHECK(changed.count() >= during);
    CHECK(std::abs(fixture.points()[1].x - 0.65) <= pixel);
    CHECK(std::abs(fixture.points()[1].y - 0.8) <= pixel * 2.0);
    CHECK(fixture.form.parameters().points("points") == fixture.editor->value());

    // x stays strictly between the neighbours, however far the pointer goes.
    QTest::mousePress(&plot, Qt::LeftButton, {}, at(plot, fixture.points()[1]));
    QTest::mouseMove(&plot, at(plot, Point{1.2, 0.5}));
    CHECK(fixture.points()[1].x == 0.9999);
    QTest::mouseMove(&plot, at(plot, Point{-0.3, 0.5}));
    CHECK(fixture.points()[1].x == 0.0001);
    // Escape puts the point back where the drag started.
    QTest::keyClick(&plot, Qt::Key_Escape);
    CHECK(std::abs(fixture.points()[1].x - 0.65) <= pixel);
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, at(plot, Point{-0.3, 0.5}));
    CHECK(fixture.form.parameters().points("points") == fixture.editor->value());

    // A double click removes a point, but not below the fewest.
    changed.clear();
    QTest::mouseDClick(&plot, Qt::LeftButton, {}, at(plot, fixture.points()[1]));
    CHECK(fixture.points().size() == 2U);
    CHECK(fixture.form.parameters().points("points") == curves_points().default_value);
    CHECK(changed.count() >= 1);
    help.clear();
    QTest::mouseDClick(&plot, Qt::LeftButton, {}, at(plot, fixture.points()[0]));
    CHECK(fixture.points().size() == 2U);
    REQUIRE_FALSE(help.isEmpty());
    CHECK(help.back().front().toString() ==
          QStringLiteral("RGB, every channel alike: At least 2 points must stay."));

    // At the most points, a click adds none and says why.
    for (int i = 0; fixture.points().size() < curves_points().maximum_count && i < 40; ++i) {
        const Point where{0.05 + 0.06 * i, 0.5};
        QTest::mouseClick(&plot, Qt::LeftButton, {}, at(plot, where));
    }
    help.clear();
    QTest::mouseClick(&plot, Qt::LeftButton, {}, at(plot, Point{0.98, 0.1}));
    CHECK(fixture.points().size() == curves_points().maximum_count);
    REQUIRE_FALSE(help.isEmpty());
    CHECK(help.back().front().toString().contains(QStringLiteral("At most 16 points")));
}

TEST_CASE("curve editor: the keyboard selects and moves points", "[app][curve_editor]") {
    CurvesForm fixture;
    QSignalSpy changed(&fixture.form, &ParameterForm::changed);
    CurvePlot& plot = *fixture.plot;

    // Tab reaches the plot and leaves it again.
    fixture.form.activateWindow();
    QWidget* first = fixture.form.nextInFocusChain();
    first->setFocus(Qt::TabFocusReason);
    int presses = 0;
    while (!plot.hasFocus() && presses < 20) {
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        ++presses;
    }
    REQUIRE(plot.hasFocus());
    QTest::keyClick(&plot, Qt::Key_Tab);
    CHECK_FALSE(plot.hasFocus());
    plot.setFocus(Qt::TabFocusReason);

    // The first arrow selects the first point; then the arrows move it, Shift in fine steps.
    QTest::keyClick(&plot, Qt::Key_Right);
    CHECK(fixture.editor->editing().selected() == 0U);
    CHECK(changed.isEmpty());
    QTest::keyClick(&plot, Qt::Key_Right);
    CHECK(fixture.points()[0] == Point{0.01, 0.0});
    QTest::keyClick(&plot, Qt::Key_Right, Qt::ShiftModifier);
    CHECK(fixture.points()[0] == Point{0.0101, 0.0});
    QTest::keyClick(&plot, Qt::Key_Up);
    CHECK(fixture.points()[0] == Point{0.0101, 0.01});
    QTest::keyClick(&plot, Qt::Key_Down, Qt::ShiftModifier);
    CHECK(fixture.points()[0] == Point{0.0101, 0.0099});
    CHECK(changed.count() == 4);
    CHECK(fixture.form.parameters().points("points") == fixture.editor->value());

    // Ctrl+Right selects the next point, End the last, Home the first.
    QTest::keyClick(&plot, Qt::Key_Right, Qt::ControlModifier);
    CHECK(fixture.editor->editing().selected() == 1U);
    QTest::keyClick(&plot, Qt::Key_Left);
    CHECK(fixture.points()[1] == Point{0.99, 1.0});
    QTest::keyClick(&plot, Qt::Key_Home);
    CHECK(fixture.editor->editing().selected() == 0U);
    QTest::keyClick(&plot, Qt::Key_End);
    CHECK(fixture.editor->editing().selected() == 1U);

    // Insert adds a point on the curve halfway to the next one; Delete removes the selected
    // point.
    QTest::keyClick(&plot, Qt::Key_Home);
    QTest::keyClick(&plot, Qt::Key_Insert);
    REQUIRE(fixture.points().size() == 3U);
    CHECK(fixture.editor->editing().selected() == 1U);
    CHECK(std::abs(fixture.points()[1].x - 0.50005) <= 1e-4);
    // Two points join in a straight line, from (0.0101, 0.0099) to (0.99, 1).
    const double on_line =
        0.0099 + (fixture.points()[1].x - 0.0101) * (1.0 - 0.0099) / (0.99 - 0.0101);
    CHECK(std::abs(fixture.points()[1].y - on_line) <= 1e-4);
    QTest::keyClick(&plot, Qt::Key_Delete);
    CHECK(fixture.points().size() == 2U);
    CHECK(fixture.form.parameters().points("points") == fixture.editor->value());
}

TEST_CASE("curve editor: exact numbers, examples and the default", "[app][curve_editor]") {
    CurvesForm fixture;
    CurvePlot& plot = *fixture.plot;
    CHECK_FALSE(fixture.editor->x_box()->isEnabled());

    QTest::mouseClick(&plot, Qt::LeftButton, {}, at(plot, Point{0.4, 0.4}));
    REQUIRE(fixture.points().size() == 3U);
    REQUIRE(fixture.editor->x_box()->isEnabled());
    // The x field takes no x beyond the neighbours.
    CHECK(fixture.editor->x_box()->minimum() == 0.0001);
    CHECK(fixture.editor->x_box()->maximum() == 0.9999);
    // Typed numbers, with a point or a comma, are taken exactly.
    type_number(*fixture.editor->x_box(), QStringLiteral("0.3333"));
    type_number(*fixture.editor->y_box(), QStringLiteral("0,6667"));
    CHECK(fixture.points()[1] == Point{0.3333, 0.6667});
    CHECK(fixture.form.parameters().points("points") ==
          PointList{{0.0, 0.0}, {0.3333, 0.6667}, {1.0, 1.0}});

    // The examples, and the default.
    QMenu* menu = fixture.editor->examples_button()->menu();
    REQUIRE(menu->actions().size() == static_cast<qsizetype>(curves_points().examples.size()));
    for (qsizetype i = 0; i < menu->actions().size(); ++i) {
        CHECK_FALSE(menu->actions()[i]->icon().isNull());
        menu->actions()[i]->trigger();
        CHECK(fixture.form.parameters().points("points") ==
              curves_points().examples[static_cast<std::size_t>(i)]);
    }
    fixture.editor->reset_button()->click();
    CHECK(fixture.form.parameters().points("points") == curves_points().default_value);

    // Set from outside: kept exactly, although the fields show fewer decimals.
    starbench::ParameterSet set = starbench::app::test::process("curves").default_parameters();
    const PointList exact{{0.0123456789, 0.1}, {0.333333333333, 0.987654321}, {1.0, 1.0}};
    set.set("points", exact);
    fixture.form.set_parameters(set);
    CHECK(fixture.form.parameters() == set);
    QTest::mouseClick(&plot, Qt::LeftButton, {}, at(plot, exact[1]));
    CHECK(fixture.editor->editing().selected() == 1U);
    CHECK(fixture.form.parameters() == set);
    CHECK(fixture.editor->x_box()->value() == 0.3333);
}

TEST_CASE("curve editor: the histogram of the target and the samples under the pointer",
          "[app][curve_editor]") {
    // The histogram counts samples within the range, the last bin with its upper end.
    starbench::Image small(6, 1, 1);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::vector<float> values{0.0F, 0.5F, 1.0F, 1.5F, nan, -0.1F};
    for (std::size_t i = 0; i < values.size(); ++i) {
        small.at(i, 0, 0) = values[i];
    }
    const auto histogram = starbench::app::sample_histogram(small, 4, 0.0, 1.0);
    REQUIRE(histogram.counts.size() == 1U);
    CHECK(histogram.counts[0] == std::vector<std::uint64_t>{1, 0, 1, 1});

    starbench::app::test::SessionEnvironment environment;
    const auto session =
        environment.session(starbench::app::test::linear_image(40, 30, 3, 4), QStringLiteral("a"));
    const auto other =
        environment.session(starbench::app::test::linear_image(20, 10, 1, 5), QStringLiteral("b"));
    starbench::app::ComputeDevices devices;
    starbench::app::ProcessWindow window(starbench::app::test::process("curves"), devices);
    window.show();
    auto* editor = window.findChild<CurveEditor*>(QStringLiteral("points"));
    REQUIRE(editor != nullptr);
    CHECK_FALSE(editor->plot()->histogram());

    // The target's histogram, computed on a worker thread, one curve per channel.
    window.set_active_session(session.get());
    REQUIRE(wait_until([&] { return editor->plot()->histogram() != nullptr; }));
    const auto& counts = editor->plot()->histogram()->counts;
    REQUIRE(counts.size() == 3U);
    const starbench::Image& image = *session->image();
    for (std::size_t c = 0; c < 3; ++c) {
        std::uint64_t inside = 0;
        for (const float sample : image.plane(c)) {
            inside += sample >= 0.0F && sample <= 1.0F ? 1 : 0;
        }
        std::uint64_t counted = 0;
        for (const std::uint64_t count : counts[c]) {
            counted += count;
        }
        CHECK(counted == inside);
        const auto& columns = editor->plot()->columns();
        REQUIRE(columns.size() == 3U);
        CHECK(columns[c].size() == starbench::app::CurvePlot::histogram_columns);
        double drawn = 0.0;
        for (const double column : columns[c]) {
            drawn += column;
        }
        CHECK(std::abs(drawn - static_cast<double>(inside)) < 1e-6 * static_cast<double>(inside));
    }
    // The same image again computes nothing.
    window.set_active_session(session.get());
    CHECK_FALSE(editor->histogram_pending());
    // Another target, and none.
    window.set_active_session(other.get());
    REQUIRE(wait_until([&] {
        return editor->plot()->histogram() != nullptr &&
               editor->plot()->histogram()->counts.size() == 1U;
    }));
    // The counts are linear, as in the stretch windows, until Log is on; the picture differs.
    CHECK_FALSE(editor->plot()->logarithmic());
    CHECK_FALSE(editor->logarithmic_button()->isChecked());
    const QImage linear = editor->plot()->grab().toImage();
    editor->logarithmic_button()->click();
    CHECK(editor->plot()->logarithmic());
    CHECK(editor->plot()->grab().toImage() != linear);
    editor->logarithmic_button()->click();
    CHECK(editor->plot()->grab().toImage() == linear);
    window.set_active_session(nullptr);
    CHECK_FALSE(editor->plot()->histogram());

    // The samples under the pointer in the target's image window, while "Pointer" is on.
    window.set_active_session(session.get());
    window.show_pointer(session.get(), QPoint(3, 2));
    CHECK_FALSE(editor->plot()->marker());
    editor->marker_button()->click();
    REQUIRE(editor->marker_on());
    REQUIRE(editor->plot()->marker());
    CHECK(*editor->plot()->marker() ==
          std::vector<float>{image.at(3, 2, 0), image.at(3, 2, 1), image.at(3, 2, 2)});
    // Pixels of another image, and pixels outside, do not count.
    window.show_pointer(other.get(), QPoint(1, 1));
    CHECK(*editor->plot()->marker() ==
          std::vector<float>{image.at(3, 2, 0), image.at(3, 2, 1), image.at(3, 2, 2)});
    window.show_pointer(session.get(), QPoint(40, 2));
    CHECK_FALSE(editor->plot()->marker());
    window.show_pointer(session.get(), QPoint(0, 0));
    REQUIRE(editor->plot()->marker());
    window.show_pointer(session.get(), std::nullopt);
    CHECK_FALSE(editor->plot()->marker());
    window.show_pointer(session.get(), QPoint(0, 0));
    editor->marker_button()->click();
    CHECK_FALSE(editor->plot()->marker());
    // The plot is drawn with all of it.
    editor->marker_button()->click();
    CHECK_FALSE(editor->plot()->grab().isNull());
    QApplication::processEvents();
}

TEST_CASE("curve editor: the histogram, marker and names follow the target",
          "[app][curve_editor]") {
    using starbench::PointInput;
    starbench::app::test::SessionEnvironment environment;
    const auto session = environment.session(starbench::app::test::linear_image(40, 30, 3, 6),
                                             QStringLiteral("colour"));
    const auto grey = environment.session(starbench::app::test::linear_image(20, 10, 1, 7),
                                          QStringLiteral("grey"));
    starbench::app::ComputeDevices devices;
    const starbench::Process& curves = starbench::app::test::process("curves");
    starbench::app::ProcessWindow window(curves, devices);
    window.show();
    auto* editor = window.findChild<CurveEditor*>(QStringLiteral("points"));
    REQUIRE(editor != nullptr);
    // The buttons take the place of the choice of acts_on, which has no control.
    CHECK(window.findChild<QComboBox*>(QStringLiteral("acts_on")) == nullptr);
    REQUIRE(editor->target_count() == 12U);
    CHECK(editor->target() == 0U);
    CHECK(editor->input() == PointInput::samples);
    window.set_active_session(session.get());
    const starbench::Image& image = *session->image();
    editor->marker_button()->click();
    REQUIRE(editor->marker_on());
    window.show_pointer(session.get(), QPoint(3, 2));
    const std::array<float, 3> pixel{image.at(3, 2, 0), image.at(3, 2, 1), image.at(3, 2, 2)};

    // Counts of the values from 0 to 1 of an image, per channel.
    const auto inside = [](const starbench::Image& values, std::size_t channel) {
        std::uint64_t count = 0;
        for (const float value : values.plane(channel)) {
            count += value >= 0.0F && value <= 1.0F ? 1 : 0;
        }
        return count;
    };
    const auto counted = [&](std::size_t channel) {
        std::uint64_t count = 0;
        for (const std::uint64_t bin : editor->plot()->histogram()->counts[channel]) {
            count += bin;
        }
        return count;
    };
    const auto choose = [&](const char* list) {
        editor->target_button(target_index(*editor, list))->click();
        REQUIRE(editor->target() == target_index(*editor, list));
        REQUIRE(wait_until([&] {
            return !editor->histogram_pending() && editor->plot()->histogram() != nullptr;
        }));
    };

    for (const auto& [list, input, channel] : {std::tuple{"points_red", PointInput::red, 0},
                                               std::tuple{"points_green", PointInput::green, 1},
                                               std::tuple{"points_blue", PointInput::blue, 2}}) {
        CAPTURE(list);
        choose(list);
        CHECK(editor->input() == input);
        // The one channel, in its place and colour; the others are not drawn.
        REQUIRE(editor->plot()->histogram()->counts.size() == 1U);
        const auto c = static_cast<std::size_t>(channel);
        CHECK(counted(0) == inside(image, c));
        const auto& columns = editor->plot()->columns();
        REQUIRE(columns.size() == 3U);
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(columns[k].empty() == (k != c));
        }
        // The marker: that channel's sample alone.
        REQUIRE(editor->plot()->marker());
        const auto& marker = *editor->plot()->marker();
        REQUIRE(marker.size() == 3U);
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK((k == c ? marker[k] == pixel[k] : std::isnan(marker[k])));
        }
        CHECK_FALSE(editor->plot()->axis_name().isEmpty());
    }

    for (const auto& [list, input] :
         {std::pair{"points_lightness", PointInput::lightness},
          std::pair{"points_chroma", PointInput::chroma},
          std::pair{"points_relative_chroma", PointInput::relative_chroma},
          std::pair{"points_lab_a", PointInput::lab_a},
          std::pair{"points_lab_b", PointInput::lab_b}, std::pair{"points_hue", PointInput::hue},
          std::pair{"points_saturation", PointInput::saturation},
          std::pair{"points_luminance", PointInput::luminance}}) {
        CAPTURE(list);
        choose(list);
        CHECK(editor->input() == input);
        // A strip of colours along the axes for the hue, a* and b*; the grey of a* and b*
        // marked in the middle.
        const bool strip =
            input == PointInput::hue || input == PointInput::lab_a || input == PointInput::lab_b;
        CHECK(editor->plot()->axis_strip().size() == (strip ? CurvePlot::strip_steps : 0U));
        CHECK(editor->plot()->neutral_middle() ==
              (input == PointInput::lab_a || input == PointInput::lab_b));
        // The quantity as the engine computes it from the target, with no other curve changed.
        const starbench::Image values = starbench::point_input_image(input, image);
        REQUIRE(editor->plot()->histogram()->counts.size() == 1U);
        CHECK(counted(0) == inside(values, 0));
        CHECK(editor->plot()->columns().size() == 1U);
        REQUIRE(editor->plot()->marker());
        const double marked = starbench::point_inputs(input, pixel).front();
        if (std::isnan(marked)) {
            CHECK(std::isnan(editor->plot()->marker()->front()));
        } else {
            CHECK(*editor->plot()->marker() == std::vector<float>{static_cast<float>(marked)});
        }
        // The axis, the fields and the points name it.
        const QString name = editor->plot()->axis_name();
        CHECK_FALSE(name.isEmpty());
        CHECK(editor->x_box()->toolTip().contains(name));
        const Point first = editor->editing().points().front();
        CHECK(editor->plot()->point_tooltip(editor->plot()->to_widget(first)).contains(name));
        CHECK_FALSE(editor->plot()->grab().isNull());
    }
    CHECK(editor->plot()->axis_name().contains(QStringLiteral("Luminance")));

    // Back to RGB: the samples, unnamed, without a strip.
    choose("points");
    CHECK(editor->plot()->histogram()->counts.size() == 3U);
    CHECK(editor->plot()->axis_name().isEmpty());
    CHECK(editor->plot()->axis_strip().empty());
    CHECK_FALSE(editor->plot()->neutral_middle());
    CHECK(*editor->plot()->marker() == std::vector<float>(pixel.begin(), pixel.end()));
    CHECK(editor->plot()->point_tooltip(QPointF(-100.0, -100.0)).isEmpty());

    // A grey image: its lightness is that of its greys; the targets of colour and the single
    // channels are not for it.
    choose("points_lightness");
    window.set_active_session(grey.get());
    REQUIRE(wait_until([&] {
        return !editor->histogram_pending() && editor->plot()->histogram() != nullptr &&
               editor->plot()->histogram()->counts.size() == 1U;
    }));
    const starbench::Image grey_values =
        starbench::point_input_image(PointInput::lightness, *grey->image());
    CHECK(counted(0) == inside(grey_values, 0));
    for (const char* list :
         {"points_red", "points_green", "points_blue", "points_lab_a", "points_lab_b",
          "points_chroma", "points_relative_chroma", "points_hue", "points_saturation"}) {
        CAPTURE(list);
        QToolButton* button = editor->target_button(target_index(*editor, list));
        CHECK_FALSE(button->isEnabled());
        CHECK(button->toolTip().contains(QStringLiteral("grey image")));
    }
    for (const char* list : {"points", "points_luminance", "points_lightness"}) {
        CHECK(editor->target_button(target_index(*editor, list))->isEnabled());
    }
    window.set_active_session(nullptr);
}

TEST_CASE("curve editor: stored settings with each_channel and akima open as RGB and Akima",
          "[app][curve_editor]") {
    const starbench::Process& curves = starbench::app::test::process("curves");
    auto icon = starbench::app::ProcessIcon::with_defaults(curves);
    icon.parameters.set_from_text("points", "0,0; 0.3,0.4; 1,1");
    icon.parameters.set_from_text("acts_on", "each_channel");
    icon.parameters.set_from_text("interpolation", "akima");
    icon.name = QStringLiteral("Stored curve");
    const QByteArray text = starbench::app::write_process_icons(std::span(&icon, 1));
    // The file holds the identifiers, not the labels.
    CHECK(text.contains("each_channel"));
    CHECK(text.contains("akima"));
    const auto reading = starbench::app::read_process_icons(text);
    REQUIRE(reading.error.isEmpty());
    REQUIRE(reading.icons.size() == 1U);
    starbench::app::ComputeDevices devices;
    starbench::app::ProcessWindow window(curves, devices);
    window.form().set_parameters(reading.icons.front().parameters);
    auto* shape = window.findChild<QComboBox*>(QStringLiteral("interpolation"));
    REQUIRE(shape != nullptr);
    CHECK(shape->currentText() == QStringLiteral("Akima"));
    auto* editor = window.findChild<CurveEditor*>(QStringLiteral("points"));
    REQUIRE(editor != nullptr);
    CHECK(editor->curve() == starbench::PointCurve::akima_cubic);
    CHECK(editor->input() == starbench::PointInput::samples);
    CHECK(editor->target() == 0U);
    CHECK(editor->target_button(0)->isChecked());
    CHECK(window.form().parameters() == reading.icons.front().parameters);
}

TEST_CASE("curve editor: settings of one curve on a target open on that target's curve",
          "[app][curve_editor]") {
    // An icon written before the targets had lists of their own: acts_on with points, and no
    // curve shape (Monotone then).
    const starbench::Process& curves = starbench::app::test::process("curves");
    const PointList points{{0.0, 0.0}, {0.3, 0.45}, {1.0, 1.0}};
    auto icon = starbench::app::ProcessIcon::with_defaults(curves);
    icon.parameters.set("points", points);
    icon.parameters.set_from_text("acts_on", "lightness");
    icon.name = QStringLiteral("Old curve");
    QJsonDocument document =
        QJsonDocument::fromJson(starbench::app::write_process_icons(std::span(&icon, 1)));
    REQUIRE(document.isObject());
    // Every list but points and the shape left out, as an icon of that version holds them.
    QJsonObject root = document.object();
    QJsonArray icons = root.value(QStringLiteral("icons")).toArray();
    REQUIRE(icons.size() == 1);
    QJsonObject stored = icons[0].toObject();
    QJsonObject parameters = stored.value(QStringLiteral("parameters")).toObject();
    REQUIRE(parameters.contains(QStringLiteral("interpolation")));
    for (const QString& key : parameters.keys()) {
        if (key != QStringLiteral("points") && key != QStringLiteral("acts_on")) {
            parameters.remove(key);
        }
    }
    stored.insert(QStringLiteral("parameters"), parameters);
    icons[0] = stored;
    root.insert(QStringLiteral("icons"), icons);
    const auto reading = starbench::app::read_process_icons(QJsonDocument(root).toJson());
    REQUIRE(reading.error.isEmpty());
    REQUIRE(reading.icons.size() == 1U);
    const starbench::ParameterSet old = reading.icons.front().parameters;
    CHECK(old.choice("interpolation") == "monotone");
    CHECK(old.choice("acts_on") == "lightness");

    starbench::app::ComputeDevices devices;
    starbench::app::ProcessWindow window(curves, devices);
    window.form().set_parameters(old);
    auto* editor = window.findChild<CurveEditor*>(QStringLiteral("points"));
    REQUIRE(editor != nullptr);
    // The points are the curve of L*, edited there; RGB keeps the straight line.
    const std::size_t lightness = target_index(*editor, "points_lightness");
    CHECK(editor->target() == lightness);
    CHECK(editor->value() == points);
    CHECK(editor->curve() == starbench::PointCurve::monotone_cubic);
    const starbench::ParameterSet written = window.form().parameters();
    CHECK(written.choice("acts_on") == "each_channel");
    CHECK(written.points("points") == PointList{{0.0, 0.0}, {1.0, 1.0}});
    CHECK(written.points("points_lightness") == points);
    CHECK(written.choice("interpolation") == "monotone");
    // The same result as the old set.
    const starbench::Image image = starbench::app::test::linear_image(16, 12, 3, 9);
    starbench::Image before = image;
    starbench::Image after = image;
    curves.apply(before, old);
    curves.apply(after, written);
    CHECK(std::equal(before.samples().begin(), before.samples().end(), after.samples().begin(),
                     [](float a, float b) { return std::isnan(a) ? std::isnan(b) : a == b; }));
}

TEST_CASE("curve editor: a row of target buttons in three groups below the plot",
          "[app][curve_editor]") {
    CurvesForm fixture;
    CurveEditor& editor = *fixture.editor;
    REQUIRE(editor.target_row() != nullptr);
    // Below the plot, within the width of the editor.
    CHECK(editor.target_row()->geometry().top() > fixture.plot->geometry().bottom());
    CHECK(editor.target_row()->geometry().right() <= editor.width());
    const auto& headings = editor.group_headings();
    REQUIRE(headings.size() == 3U);
    CHECK(headings[0]->text() == QStringLiteral("Channels"));
    CHECK(headings[1]->text() == QStringLiteral("Brightness"));
    CHECK(headings[2]->text() == QStringLiteral("Colour"));
    const std::array<std::pair<const char*, std::size_t>, 12> buttons{{{"RGB", 0},
                                                                       {"R", 0},
                                                                       {"G", 0},
                                                                       {"B", 0},
                                                                       {"Luminance", 1},
                                                                       {"L*", 1},
                                                                       {"a*", 2},
                                                                       {"b*", 2},
                                                                       {"c*", 2},
                                                                       {"c*%", 2},
                                                                       {"H", 2},
                                                                       {"S", 2}}};
    REQUIRE(editor.target_count() == buttons.size());
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        CAPTURE(i);
        QToolButton* button = editor.target_button(i);
        REQUIRE(button != nullptr);
        CHECK(button->text() == QString::fromUtf8(buttons[i].first));
        // Under the heading of its group, with the full name for the tooltip and the reader.
        CHECK(button->parentWidget() == headings[buttons[i].second]->parentWidget());
        const QString full = QString::fromStdString(editor.target_parameter(i).label);
        CHECK(button->accessibleName() == full);
        CHECK(button->toolTip().startsWith(full));
        CHECK(button->isChecked() == (i == 0));
        CHECK(button->isVisible());
    }
    CHECK(editor.target_button(5)->accessibleName() ==
          QStringLiteral("Lightness (CIE L*), keep colour"));
    CHECK(editor.target_button(9)->accessibleName() ==
          QStringLiteral("Relative chroma (CIE), keep lightness and hue"));

    // The row never makes the window wider than its widest group needs, and wraps the groups
    // that do not fit (with larger fonts or longer translations than here) to lines of their
    // own; at the narrowest the form allows, it stays within the editor.
    const int wide = editor.target_row()->height();
    const int one_line = editor.target_row()->sizeHint().width();
    CHECK(editor.target_row()->minimumSizeHint().width() < one_line);
    CHECK(editor.target_row()->hasHeightForWidth());
    CHECK(editor.target_row()->heightForWidth(one_line) == wide);
    CHECK(editor.target_row()->heightForWidth(editor.target_row()->minimumSizeHint().width()) >
          wide);
    fixture.form.resize(fixture.form.minimumSizeHint().width(), 600);
    QApplication::processEvents();
    CHECK(editor.target_row()->geometry().right() <= editor.width());
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        const QRect area = editor.target_button(i)->geometry();
        CHECK(editor.target_button(i)->parentWidget()->geometry().right() <= editor.width());
        CHECK(area.width() > 0);
    }
}

TEST_CASE("curve editor: every target keeps its curve, changed ones are marked and drawn pale",
          "[app][curve_editor]") {
    CurvesForm fixture;
    CurveEditor& editor = *fixture.editor;
    QSignalSpy changed(&fixture.form, &ParameterForm::changed);
    const auto underlined = [&](std::size_t target) {
        return editor.target_button(target)->property("target_changed").toBool();
    };
    const std::size_t lightness = target_index(editor, "points_lightness");
    const std::size_t hue = target_index(editor, "points_hue");
    for (std::size_t i = 0; i < editor.target_count(); ++i) {
        CHECK_FALSE(underlined(i));
    }
    CHECK(fixture.plot->other_curves().empty());

    // A point on RGB: RGB underlined, nothing pale behind it.
    QTest::mouseClick(fixture.plot, Qt::LeftButton, {}, at(*fixture.plot, Point{0.3, 0.5}));
    REQUIRE(fixture.points().size() == 3U);
    const PointList rgb = editor.value();
    CHECK(changed.count() >= 1);
    CHECK(underlined(0));
    CHECK_FALSE(underlined(lightness));
    CHECK(fixture.plot->other_curves().empty());
    const QImage alone = fixture.plot->grab().toImage();

    // On L*: its own straight line, with RGB pale behind it.
    editor.target_button(lightness)->click();
    CHECK(editor.target() == lightness);
    CHECK(editor.value() == PointList{{0.0, 0.0}, {1.0, 1.0}});
    REQUIRE(fixture.plot->other_curves().size() == 1U);
    CHECK(fixture.plot->other_curves().front().points == rgb);
    CHECK_FALSE(fixture.plot->other_curves().front().channel.has_value());
    QTest::mouseClick(fixture.plot, Qt::LeftButton, {}, at(*fixture.plot, Point{0.6, 0.4}));
    const PointList lifted = editor.value();
    CHECK(underlined(lightness));
    CHECK(underlined(0));
    // Both lists in the parameters, one step.
    starbench::ParameterSet values = fixture.form.parameters();
    CHECK(values.points("points") == rgb);
    CHECK(values.points("points_lightness") == lifted);
    CHECK(values.choice("acts_on") == "each_channel");

    // A channel's curve is drawn pale in its colour.
    editor.set_target_value(target_index(editor, "points_red"), PointList{{0.0, 0.1}, {1.0, 1.0}});
    editor.set_target(hue);
    REQUIRE(fixture.plot->other_curves().size() == 3U);
    std::size_t coloured = 0;
    for (const auto& other : fixture.plot->other_curves()) {
        coloured += other.channel == std::optional<std::size_t>(0) ? 1U : 0U;
    }
    CHECK(coloured == 1U);
    CHECK(fixture.plot->grab().toImage() != alone);

    // Back to RGB: its points as they were; the other two pale.
    editor.target_button(0)->click();
    CHECK(editor.value() == rgb);
    CHECK(fixture.plot->other_curves().size() == 2U);

    // Reset Curve sets back only the curve being edited.
    editor.reset_button()->click();
    CHECK(editor.value() == PointList{{0.0, 0.0}, {1.0, 1.0}});
    CHECK_FALSE(underlined(0));
    CHECK(underlined(lightness));
    CHECK(fixture.form.parameters().points("points_lightness") == lifted);
    // Reset All Curves sets back every curve, and not the shape.
    auto* shape = fixture.form.findChild<QComboBox*>(QStringLiteral("interpolation"));
    REQUIRE(shape != nullptr);
    shape->setCurrentIndex(shape->findData(QStringLiteral("spline")));
    changed.clear();
    editor.reset_all_button()->click();
    CHECK(changed.count() >= 1);
    for (std::size_t i = 0; i < editor.target_count(); ++i) {
        CHECK_FALSE(underlined(i));
    }
    CHECK(fixture.plot->other_curves().empty());
    values = fixture.form.parameters();
    for (const auto& parameter : starbench::app::test::process("curves").declaration().parameters) {
        if (std::holds_alternative<PointListParameter>(parameter.kind)) {
            CHECK(values.points(parameter.identifier) == PointList{{0.0, 0.0}, {1.0, 1.0}});
        }
    }
    CHECK(values.choice("interpolation") == "spline");
    CHECK(editor.reset_all_button()->text() == QStringLiteral("Reset All Curves"));
    CHECK(editor.reset_button()->text() == QStringLiteral("Reset Curve"));
}

TEST_CASE("curve editor: the arrow keys switch between the target buttons", "[app][curve_editor]") {
    CurvesForm fixture;
    CurveEditor& editor = *fixture.editor;
    fixture.form.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&fixture.form));
    editor.target_button(0)->setFocus();
    REQUIRE(wait_until([&] { return editor.target_button(0)->hasFocus(); }));
    QTest::keyClick(editor.target_button(0), Qt::Key_Right);
    CHECK(editor.target() == 1U);
    CHECK(editor.target_button(1)->isChecked());
    CHECK(editor.target_button(1)->hasFocus());
    QTest::keyClick(editor.target_button(1), Qt::Key_Left);
    CHECK(editor.target() == 0U);
    // Tab leaves the row: one stop for the group, as in the other button rows.
    CHECK(editor.target_button(0)->focusPolicy() & Qt::TabFocus);
}

TEST_CASE("curve editor: a grey image keeps the curves of colour without applying them",
          "[app][curve_editor]") {
    starbench::app::test::SessionEnvironment environment;
    const auto colour = environment.session(starbench::app::test::linear_image(24, 16, 3, 11),
                                            QStringLiteral("colour"));
    const auto grey = environment.session(starbench::app::test::linear_image(24, 16, 1, 12),
                                          QStringLiteral("grey"));
    starbench::app::ComputeDevices devices;
    const starbench::Process& curves = starbench::app::test::process("curves");
    starbench::app::ProcessWindow window(curves, devices);
    window.show();
    auto* editor = window.findChild<CurveEditor*>(QStringLiteral("points"));
    REQUIRE(editor != nullptr);
    window.set_active_session(colour.get());
    const PointList boost{{0.0, 0.0}, {0.3, 0.45}, {1.0, 1.0}};
    starbench::ParameterSet values = curves.default_parameters();
    values.set("points_hue", boost);
    values.set("points_red", boost);
    values.set("points_lightness", boost);
    window.form().set_parameters(values);
    CHECK(window.form().parameters() == values);
    CHECK(editor->note()->text().isEmpty());

    QSignalSpy changed(&window.form(), &ParameterForm::changed);
    window.set_active_session(grey.get());
    // Kept, not applied: the parameters give the straight line for them, and say why.
    CHECK(changed.count() >= 1);
    const starbench::ParameterSet applied = window.form().parameters();
    CHECK(applied.points("points_hue") == PointList{{0.0, 0.0}, {1.0, 1.0}});
    CHECK(applied.points("points_red") == PointList{{0.0, 0.0}, {1.0, 1.0}});
    CHECK(applied.points("points_lightness") == boost);
    CHECK_FALSE(curves.check_for(applied, starbench::ImageSize{24, 16, 1}).has_value());
    CHECK(editor->target_value(target_index(*editor, "points_hue")) == boost);
    CHECK(editor->note()->text().contains(QStringLiteral("H")));
    CHECK(editor->note()->text().contains(QStringLiteral("R")));
    CHECK_FALSE(editor->target_button(target_index(*editor, "points_hue"))->isEnabled());
    // Back on the colour image they apply again.
    window.set_active_session(colour.get());
    CHECK(window.form().parameters() == values);
    CHECK(editor->note()->text().isEmpty());
    window.set_active_session(nullptr);
}

TEST_CASE("curve editor: the preview of several curves is what Apply gives",
          "[app][curve_editor]") {
    starbench::app::test::SessionEnvironment environment;
    const auto session = environment.session(starbench::app::test::linear_image(48, 32, 3, 13),
                                             QStringLiteral("image"));
    starbench::app::ComputeDevices devices;
    const starbench::Process& curves = starbench::app::test::process("curves");
    starbench::app::ProcessWindow window(curves, devices);
    window.show();
    window.set_active_session(session.get());
    starbench::ParameterSet values = curves.default_parameters();
    values.set("points", PointList{{0.0, 0.0}, {0.4, 0.55}, {1.0, 1.0}});
    values.set("points_lightness", PointList{{0.0, 0.0}, {0.5, 0.45}, {1.0, 1.0}});
    values.set("points_relative_chroma", PointList{{0.0, 0.0}, {0.2, 0.3}, {1.0, 1.0}});
    window.form().set_parameters(values);
    starbench::Document copy = session->document();
    copy.apply(curves, values);
    const starbench::Image expected = *copy.render();
    window.set_preview(true);
    // A curve of L*a*b* runs on the CPU, so that the preview gives the bits Apply gives.
    REQUIRE(wait_until([&] {
        const auto& shown = session->shown();
        return shown.preview_result && !shown.quick && !session->preview_busy() &&
               shown.image != nullptr && shown.image->sample_count() == expected.sample_count() &&
               std::equal(expected.samples().begin(), expected.samples().end(),
                          shown.image->samples().begin(),
                          [](float a, float b) { return std::isnan(a) ? std::isnan(b) : a == b; });
    }));
    window.set_preview(false);
}

TEST_CASE("curve editor: the histogram of a later target shows the image as the earlier curves "
          "leave it",
          "[app][curve_editor]") {
    starbench::app::test::SessionEnvironment environment;
    const auto session = environment.session(starbench::app::test::linear_image(40, 30, 3, 14),
                                             QStringLiteral("image"));
    starbench::app::ComputeDevices devices;
    const starbench::Process& curves = starbench::app::test::process("curves");
    starbench::app::ProcessWindow window(curves, devices);
    window.show();
    auto* editor = window.findChild<CurveEditor*>(QStringLiteral("points"));
    REQUIRE(editor != nullptr);
    window.set_active_session(session.get());
    // A curve of RGB that darkens every channel, before the luminance.
    const PointList darker{{0.0, 0.0}, {1.0, 0.5}};
    starbench::ParameterSet values = curves.default_parameters();
    values.set("points", darker);
    window.form().set_parameters(values);
    editor->set_target(target_index(*editor, "points_luminance"));
    starbench::ParameterSet earlier = curves.default_parameters();
    earlier.set("points", darker);
    starbench::Image darkened = *session->image();
    curves.apply(darkened, earlier);
    const starbench::Image expected =
        starbench::point_input_image(starbench::PointInput::luminance, darkened);
    const auto counts_of = [](const starbench::Image& image) {
        std::uint64_t count = 0;
        for (const float value : image.plane(0)) {
            count += value >= 0.0F && value <= 0.5F ? 1 : 0;
        }
        return count;
    };
    // The bins of the fine histogram run in octaves: those that start at 0.5 or below.
    const auto low_counts = [](const starbench::app::SampleHistogram& histogram) {
        std::uint64_t low = 0;
        const auto& bins = histogram.counts.front();
        for (std::size_t i = 0; i < bins.size(); ++i) {
            low += histogram.edges[i] <= 0.5 ? bins[i] : 0;
        }
        return low;
    };
    // The image itself has much luminance above 0.5, what the RGB curve leaves has none.
    CHECK(counts_of(starbench::point_input_image(starbench::PointInput::luminance,
                                                 *session->image())) < counts_of(expected));
    REQUIRE(wait_until([&] {
        return !editor->histogram_pending() && editor->plot()->histogram() != nullptr &&
               low_counts(*editor->plot()->histogram()) == counts_of(expected);
    }));
    // The marker, too.
    const starbench::Image& image = *session->image();
    editor->marker_button()->click();
    window.show_pointer(session.get(), QPoint(4, 3));
    REQUIRE(editor->plot()->marker());
    const std::array<float, 3> pixel{darkened.at(4, 3, 0), darkened.at(4, 3, 1),
                                     darkened.at(4, 3, 2)};
    CHECK(editor->plot()->marker()->front() ==
          static_cast<float>(
              starbench::point_inputs(starbench::PointInput::luminance, pixel).front()));
    CHECK(image.at(4, 3, 0) != darkened.at(4, 3, 0));
    window.set_active_session(nullptr);
}

TEST_CASE("curve editor: the colours of the channels stand out against the plot",
          "[app][curve_editor]") {
    // Lines and marks of the channels: at least 3:1 against the field the plot is drawn on.
    for (std::size_t channel = 0; channel < 3; ++channel) {
        INFO("channel " << channel);
        CHECK(starbench::app::contrast_ratio(starbench::app::curve_channel_colour(channel),
                                             starbench::app::field_colour()) >= 3.0);
    }
}

TEST_CASE("curve editor: the line of no change is dashed in a colour of its own",
          "[app][curve_editor]") {
    CurvesForm fixture;
    CurvePlot& plot = *fixture.plot;
    // The share of the diagonal between two values where the colour of the line shows. Its dashes
    // are thin and drawn smooth: a place counts where a pixel is far more yellow than any grey.
    const auto share = [&](double from, double to) {
        const QImage image = plot.grab().toImage();
        const double ratio = image.devicePixelRatio();
        int yellow = 0;
        constexpr int samples = 100;
        for (int i = 0; i < samples; ++i) {
            const double value = from + (to - from) * i / samples;
            const QPointF place = plot.to_widget(Point{value, value}) * ratio;
            const QColor colour =
                image.pixelColor(static_cast<int>(place.x()), static_cast<int>(place.y()));
            yellow += colour.red() - colour.blue() > 40 && colour.green() - colour.blue() > 30;
        }
        return static_cast<double>(yellow) / samples;
    };
    // The straight curve lies on it.
    CHECK(share(0.05, 0.95) < 0.05);
    starbench::ParameterSet lifted = fixture.form.parameters();
    lifted.set("points", PointList{{{0.0, 0.0}, {0.3, 0.7}, {1.0, 1.0}}});
    fixture.form.set_parameters(lifted);
    const double shown = share(0.05, 0.9);
    CHECK(shown > 0.3);
    // Dashed, not a whole line.
    CHECK(shown < 0.95);
}

// --- The range of tones ----------------------------------------------------------------------

namespace {

/// A point a little below the tip of a handle, in the band that holds the handles.
QPoint on_handle(const CurvePlot& plot, CurvePlot::RangeHandle handle) {
    return (plot.handle_tip(handle) + QPointF(0.0, CurvePlot::handle_band / 2.0)).toPoint();
}

/// Drags a handle to the x of the value, with the modifiers held.
void drag_handle(CurvePlot& plot, CurvePlot::RangeHandle handle, double value,
                 Qt::KeyboardModifiers modifiers = {}) {
    const QPoint start = on_handle(plot, handle);
    const QPoint end(plot.to_widget(Point{value, 0.0}).toPoint().x(), start.y());
    QTest::mousePress(&plot, Qt::LeftButton, modifiers, start);
    QTest::mouseMove(&plot, (start + end) / 2);
    QTest::mouseMove(&plot, end);
    QTest::mouseRelease(&plot, Qt::LeftButton, modifiers, end);
}

} // namespace

TEST_CASE("curve editor: the handles of the range set its limits and its softness",
          "[app][curve_editor][range]") {
    CurvesForm fixture;
    CurvePlot& plot = *fixture.plot;
    CurveEditor& editor = *fixture.editor;
    QSignalSpy changed(&fixture.form, &ParameterForm::changed);
    REQUIRE(editor.has_range());
    REQUIRE(editor.reset_range_button() != nullptr);
    REQUIRE(editor.show_range_button() != nullptr);
    // At the defaults: the handles at the ends of the axis, nothing dimmed, no range buttons.
    REQUIRE(plot.range().has_value());
    CHECK(*plot.range() == starbench::ToneRange{});
    CHECK(plot.range_weights().empty());
    CHECK_FALSE(editor.reset_range_button()->isEnabled());
    CHECK_FALSE(editor.show_range_button()->isEnabled());
    CHECK(plot.handle_at(on_handle(plot, CurvePlot::RangeHandle::lower)) ==
          CurvePlot::RangeHandle::lower);
    CHECK(plot.handle_at(on_handle(plot, CurvePlot::RangeHandle::upper)) ==
          CurvePlot::RangeHandle::upper);
    // The handles lie below the plot area: a click at (0, 0) still finds the point there.
    CHECK(plot.handle_tip(CurvePlot::RangeHandle::lower).y() > plot.plot_rect().bottom());
    CHECK_FALSE(plot.handle_at(at(plot, Point{0.0, 0.0})).has_value());
    CHECK(plot.handle_tooltip(on_handle(plot, CurvePlot::RangeHandle::lower))
              .startsWith(QStringLiteral("Lower limit of the range: 0.000.")));
    const QSize editor_size = editor.sizeHint();
    const QSize form_size = fixture.form.sizeHint();

    // Dragging the lower handle sets the lower limit, to the decimals of the parameter.
    const double pixel = 1.0 / plot.plot_rect().width();
    drag_handle(plot, CurvePlot::RangeHandle::lower, 0.3);
    const double lower = fixture.form.parameters().real("range_lower");
    CHECK(std::abs(lower - 0.3) <= pixel + 0.0005);
    CHECK(lower == std::round(lower * 1000.0) / 1000.0);
    CHECK(changed.count() >= 1);
    CHECK(plot.range()->lower == lower);
    CHECK_FALSE(plot.dragging_range());
    CHECK(editor.reset_range_button()->isEnabled());
    CHECK(editor.show_range_button()->isEnabled());
    // The plot is dimmed below the range, not within it.
    const std::vector<double> weights = plot.range_weights();
    REQUIRE_FALSE(weights.empty());
    CHECK(weights.front() == 0.0);
    CHECK(weights.back() == 1.0);
    // The window keeps its size.
    CHECK(editor.sizeHint() == editor_size);
    CHECK(fixture.form.sizeHint() == form_size);

    // While a handle is dragged, the range is reported as points are: at most every interval.
    changed.clear();
    QElapsedTimer clock;
    clock.start();
    const QPoint from = on_handle(plot, CurvePlot::RangeHandle::lower);
    QTest::mousePress(&plot, Qt::LeftButton, {}, from);
    constexpr int moves = 40;
    for (int i = 1; i <= moves; ++i) {
        const double value = lower - 0.2 * static_cast<double>(i) / moves;
        QTest::mouseMove(&plot, QPoint(plot.to_widget(Point{value, 0.0}).toPoint().x(), from.y()));
        QTest::qWait(1);
    }
    const auto during = changed.count();
    const auto elapsed = clock.elapsed();
    INFO("changes during the drag: " << during << " in " << elapsed << " ms");
    CHECK(during >= 1);
    CHECK(during <= 2 + elapsed / CurveEditor::drag_report_interval.count());
    CHECK(fixture.form.parameters().real("range_lower") < lower);
    // Escape puts it back where the drag started.
    QTest::keyClick(&plot, Qt::Key_Escape);
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, from);
    CHECK(fixture.form.parameters().real("range_lower") == lower);

    // The upper handle; past the lower limit it stops there.
    drag_handle(plot, CurvePlot::RangeHandle::upper, 0.7);
    CHECK(std::abs(fixture.form.parameters().real("range_upper") - 0.7) <= pixel + 0.0005);
    drag_handle(plot, CurvePlot::RangeHandle::upper, 0.1);
    CHECK(fixture.form.parameters().real("range_upper") == lower);
    drag_handle(plot, CurvePlot::RangeHandle::upper, 0.6);

    // With Shift, a handle sets the softness by its distance from the limit.
    drag_handle(plot, CurvePlot::RangeHandle::lower, lower - 0.2, Qt::ShiftModifier);
    CHECK(fixture.form.parameters().real("range_lower") == lower);
    CHECK(std::abs(fixture.form.parameters().real("range_softness") - 0.2) <= pixel + 0.0005);
    drag_handle(plot, CurvePlot::RangeHandle::upper, 0.99, Qt::ShiftModifier);
    CHECK(fixture.form.parameters().real("range_softness") <= 0.5);

    // Escape during a drag puts the range back.
    const starbench::ToneRange before = *plot.range();
    const QPoint start = on_handle(plot, CurvePlot::RangeHandle::lower);
    QTest::mousePress(&plot, Qt::LeftButton, {}, start);
    QTest::mouseMove(&plot, QPoint(plot.to_widget(Point{0.05, 0.0}).toPoint().x(), start.y()));
    CHECK(plot.dragging_range());
    QTest::keyClick(&plot, Qt::Key_Escape);
    CHECK_FALSE(plot.dragging_range());
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, start);
    CHECK(*plot.range() == before);
    CHECK(fixture.form.parameters().real("range_lower") == before.lower);
}

TEST_CASE("curve editor: the number fields of the range and Reset Range",
          "[app][curve_editor][range]") {
    CurvesForm fixture;
    CurvePlot& plot = *fixture.plot;
    CurveEditor& editor = *fixture.editor;
    fixture.form.fold_all_sections(false);
    QApplication::processEvents();
    // Exact values in the rows move the handles.
    auto* upper = fixture.form.findChild<QDoubleSpinBox*>(QStringLiteral("range_upper"));
    auto* softness = fixture.form.findChild<QDoubleSpinBox*>(QStringLiteral("range_softness"));
    REQUIRE(upper != nullptr);
    REQUIRE(softness != nullptr);
    CHECK(upper->decimals() == 3);
    type_number(*upper, QStringLiteral("0.625"));
    CHECK(plot.range()->upper == 0.625);
    type_number(*softness, QStringLiteral("0.05"));
    CHECK(plot.range()->softness == 0.05);
    CHECK(editor.reset_range_button()->isEnabled());
    // The value the range reads is named on the plot once the range limits.
    CHECK(plot.range_source() == QStringLiteral("Luminance"));
    auto* source = fixture.form.findChild<QComboBox*>(QStringLiteral("range_source"));
    REQUIRE(source != nullptr);
    REQUIRE(source->findData(QStringLiteral("maximum")) >= 0);
    source->setCurrentIndex(source->findData(QStringLiteral("maximum")));
    CHECK(fixture.form.parameters().choice("range_source") == "maximum");
    CHECK(plot.range_source() == QStringLiteral("Brightest channel"));
    auto* invert = fixture.form.findChild<QCheckBox*>(QStringLiteral("range_invert"));
    REQUIRE(invert != nullptr);
    invert->setChecked(true);
    CHECK(plot.range()->invert);

    // Reset Range takes in every pixel again, keeping the softness and the value it reads.
    QSignalSpy changed(&fixture.form, &ParameterForm::changed);
    QTest::mouseClick(editor.reset_range_button(), Qt::LeftButton);
    const starbench::ParameterSet values = fixture.form.parameters();
    CHECK(values.real("range_lower") == 0.0);
    CHECK(values.real("range_upper") == 1.0);
    CHECK_FALSE(values.boolean("range_invert"));
    CHECK(values.real("range_softness") == 0.05);
    CHECK(values.choice("range_source") == "maximum");
    CHECK(changed.count() == 1);
    CHECK_FALSE(plot.range()->limits());
    CHECK_FALSE(editor.reset_range_button()->isEnabled());
    CHECK_FALSE(editor.show_range_button()->isEnabled());
    // Reset All Curves keeps the range: it resets the curves only.
    type_number(*upper, QStringLiteral("0.5"));
    editor.reset_all_button()->click();
    CHECK(fixture.form.parameters().real("range_upper") == 0.5);
}

TEST_CASE("curve editor: the handles of the range at the smallest size of the form",
          "[app][curve_editor][range]") {
    CurvesForm fixture;
    // The section of the range starts folded, to save room: the handles set the range as well.
    CHECK(fixture.form.sections().contains(QStringLiteral("Range")));
    CHECK(fixture.form.section_folded(QStringLiteral("Range")));
    CHECK(fixture.form.sections_folded_for_room().contains(QStringLiteral("Range")));
    fixture.form.fold_section(QStringLiteral("Range"), false);
    fixture.form.resize(fixture.form.minimumSizeHint());
    QApplication::processEvents();
    CurvePlot& plot = *fixture.plot;
    // Both handles stay in the plot and can be taken; the range buttons fit the form.
    for (const auto handle : {CurvePlot::RangeHandle::lower, CurvePlot::RangeHandle::upper}) {
        CHECK(plot.rect().contains(on_handle(plot, handle)));
        CHECK(plot.handle_at(on_handle(plot, handle)) == handle);
    }
    drag_handle(plot, CurvePlot::RangeHandle::upper, 0.5);
    CHECK(std::abs(fixture.form.parameters().real("range_upper") - 0.5) <=
          1.0 / plot.plot_rect().width() + 0.0005);
    QApplication::processEvents();
    for (QToolButton* button :
         {fixture.editor->reset_range_button(), fixture.editor->show_range_button()}) {
        CHECK(button->isVisible());
        CHECK(button->isEnabled());
        CHECK(button->mapTo(&fixture.form, QPoint(button->width(), 0)).x() <= fixture.form.width());
    }
}

TEST_CASE("curve editor: a limit dragged updates the preview, Show Range shows where it acts",
          "[app][curve_editor][range]") {
    starbench::app::test::SessionEnvironment environment;
    const auto session = environment.session(starbench::app::test::linear_image(48, 32, 3, 17),
                                             QStringLiteral("image"));
    starbench::app::ComputeDevices devices;
    const starbench::Process& curves = starbench::app::test::process("curves");
    starbench::app::ProcessWindow window(curves, devices);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.set_active_session(session.get());
    starbench::ParameterSet values = curves.default_parameters();
    values.set("points", PointList{{0.0, 0.0}, {0.4, 0.75}, {1.0, 1.0}});
    window.form().set_parameters(values);
    window.set_preview(true);
    CurveEditor* editor = window.form().target_editor();
    REQUIRE(editor != nullptr);
    CurvePlot& plot = *editor->plot();
    drag_handle(plot, CurvePlot::RangeHandle::upper, 0.2);
    const starbench::ParameterSet limited = window.form().parameters();
    REQUIRE(limited.real("range_upper") < 0.25);
    // The preview is what Apply gives with the range.
    const auto expected_of = [&](const starbench::ParameterSet& parameters) {
        starbench::Document copy = session->document();
        copy.apply(curves, parameters);
        return *copy.render();
    };
    const starbench::Image expected = expected_of(limited);
    const auto shows = [&](const starbench::Image& image) {
        const auto& shown = session->shown();
        return shown.preview_result && !shown.quick && !session->preview_busy() &&
               !shown.selection_preview && shown.image != nullptr &&
               shown.image->sample_count() == image.sample_count() &&
               std::equal(image.samples().begin(), image.samples().end(),
                          shown.image->samples().begin(),
                          [](float a, float b) { return std::isnan(a) ? std::isnan(b) : a == b; });
    };
    REQUIRE(wait_until([&] { return shows(expected); }));

    // Show Range: the preview shows where the range acts as a selection, with Range
    // Selection's weights for the same numbers.
    REQUIRE(editor->show_range_button()->isEnabled());
    editor->show_range_button()->click();
    CHECK(editor->range_shown());
    const starbench::Process& selection = starbench::app::test::process("brightness_selection");
    const auto& kind = std::get<PointListParameter>(curves.declaration().parameters[0].kind);
    starbench::Document copy = session->document();
    starbench::Image weights = *copy.render();
    selection.apply(weights, starbench::range_selection_of(*kind.range, limited));
    REQUIRE(wait_until([&] {
        const auto& shown = session->shown();
        return shown.selection_preview && !session->preview_busy() &&
               shown.selection.weights != nullptr &&
               shown.selection.weights->sample_count() == weights.sample_count() &&
               std::equal(weights.samples().begin(), weights.samples().end(),
                          shown.selection.weights->samples().begin());
    }));
    // Switched off, or by Reset Range, the preview shows the curves again.
    editor->show_range_button()->click();
    CHECK_FALSE(editor->range_shown());
    REQUIRE(wait_until([&] { return shows(expected); }));
    editor->show_range_button()->click();
    editor->reset_range_button()->click();
    CHECK_FALSE(editor->range_shown());
    CHECK_FALSE(editor->show_range_button()->isChecked());
    REQUIRE(wait_until([&] { return shows(expected_of(window.form().parameters())); }));
    window.set_preview(false);
}

TEST_CASE("curve editor: mask strokes belong to the target and have local undo",
          "[app][curve_editor][range]") {
    starbench::app::test::SessionEnvironment environment;
    const auto session = environment.session(starbench::app::test::linear_image(48, 32, 3, 17),
                                             QStringLiteral("image"));
    const auto other = environment.session(starbench::app::test::linear_image(48, 32, 3, 19),
                                           QStringLiteral("other"));
    starbench::app::ComputeDevices devices;
    const auto& curves = starbench::app::test::process("curves");
    starbench::app::ImageView view(*session);
    view.resize(480, 320);
    view.show();
    REQUIRE(QTest::qWaitForWindowExposed(&view));
    starbench::app::ProcessWindow window(curves, devices);
    window.set_active_session(session.get());
    window.form().fold_section(QStringLiteral("Range"), false);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* editor = window.form().target_editor();
    auto* toggle = window.findChild<QToolButton*>(QStringLiteral("mask_brush"));
    auto* mode = window.findChild<QComboBox*>(QStringLiteral("mask_mode"));
    auto* undo = window.findChild<QToolButton*>(QStringLiteral("mask_undo"));
    auto* redo = window.findChild<QToolButton*>(QStringLiteral("mask_redo"));
    auto* clear = window.findChild<QToolButton*>(QStringLiteral("mask_clear"));
    REQUIRE(editor != nullptr);
    REQUIRE(toggle != nullptr);
    REQUIRE(mode != nullptr);
    REQUIRE(undo != nullptr);
    REQUIRE(redo != nullptr);
    REQUIRE(clear != nullptr);
    const auto edits = [&] {
        return window.form().parameters().text(starbench::mask_strokes_key);
    };
    mode->setCurrentIndex(1);
    toggle->click();
    REQUIRE(editor->range_shown());
    REQUIRE(window.preview_on());
    const auto centre = view.widget_point_of({24.5, 16.5}).toPoint();
    // The mask brush owns the shortcuts and Alt+drag. Cancelling an adjustment paints nothing.
    auto* size = window.findChild<QSpinBox*>(QStringLiteral("mask_size"));
    auto* hardness = window.findChild<QSpinBox*>(QStringLiteral("mask_hardness"));
    REQUIRE(size != nullptr);
    REQUIRE(hardness != nullptr);
    size->setValue(100);
    hardness->setValue(50);
    QTest::keyClick(&view, Qt::Key_BracketRight);
    CHECK(size->value() == 125);
    QTest::keyClick(&view, Qt::Key_BracketLeft, Qt::ShiftModifier);
    CHECK(hardness->value() == 25);
    QTest::mousePress(&view, Qt::LeftButton, Qt::AltModifier, centre);
    const QPoint moved = centre + QPoint(0, 40);
    QMouseEvent move(QEvent::MouseMove, moved, view.mapToGlobal(moved), Qt::NoButton,
                     Qt::LeftButton, Qt::AltModifier);
    QApplication::sendEvent(&view, &move);
    CHECK(hardness->value() == 45);
    CHECK(size->value() == 125);
    QTest::keyClick(&view, Qt::Key_Escape);
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::AltModifier, moved);
    CHECK(hardness->value() == 25);
    CHECK(edits().empty());

    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, centre);
    const auto painted = edits();
    const auto strokes = starbench::read_mask_strokes(painted);
    REQUIRE(strokes.size() == 1);
    CHECK(strokes.front().action == starbench::MaskAction::remove);
    REQUIRE(wait_until([&] {
        const auto& shown = session->shown();
        return shown.selection_preview && !session->preview_busy() &&
               shown.selection.weights && shown.selection.weights->at(24, 16) == 0.0F;
    }));
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, centre);
    QTest::keyClick(&view, Qt::Key_Escape);
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, centre);
    CHECK(edits() == painted);
    undo->click();
    CHECK(edits().empty());
    redo->click();
    CHECK(edits() == painted);
    clear->click();
    CHECK(edits().empty());
    undo->click();
    CHECK(edits() == painted);
    window.set_active_session(other.get());
    CHECK_FALSE(toggle->isChecked());
    CHECK(edits().empty());
    window.set_active_session(session.get());
    CHECK(edits() == painted);
    window.set_preview(false);
}

TEST_CASE("curve editor: Show Range is not offered for an adjustment layer",
          "[app][curve_editor][range]") {
    starbench::app::test::SessionEnvironment environment;
    const auto session = environment.session(starbench::app::test::linear_image(40, 30, 3, 18),
                                             QStringLiteral("image"));
    const starbench::Process& curves = starbench::app::test::process("curves");
    starbench::ParameterSet values = curves.default_parameters();
    values.set("points", PointList{{0.0, 0.0}, {0.4, 0.75}, {1.0, 1.0}});
    values.set("range_upper", 0.4);
    QObject owner;
    bool finished = false;
    QObject::connect(
        session.get(), &starbench::app::ImageSession::step_finished, &owner,
        [&](QObject* from, const auto& /*result*/) { finished = finished || from == &owner; });
    REQUIRE(session->add_adjustment_layer(&owner, curves, values, QStringLiteral("Curves")));
    REQUIRE(wait_until([&] { return finished && !session->busy(); }));
    starbench::app::ComputeDevices devices;
    starbench::app::ProcessWindow window(curves, devices);
    window.show();
    window.set_active_session(session.get());
    window.bind_to_adjustment_layer(*session, session->document().active_layer());
    window.form().set_parameters(values);
    CurveEditor* editor = window.form().target_editor();
    REQUIRE(editor != nullptr);
    CHECK(editor->plot()->range()->upper == 0.4);
    CHECK(editor->reset_range_button()->isEnabled());
    CHECK(editor->show_range_button()->isHidden());
    CHECK_FALSE(window.form().range_selection().has_value());
}
