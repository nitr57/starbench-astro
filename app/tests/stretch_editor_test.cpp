// SPDX-License-Identifier: GPL-3.0-or-later

// The histogram plot and the stretch editor: counting, the columns of a zoomed plot, the
// histogram of the result against that of the really stretched image, the handles bound both
// ways to the parameters of midtone_stretch and generalised_hyperbolic_stretch, their order, the
// keys, the clipping counts and the peak; a click that sets the symmetry point, the handles and
// rows of the kinds of curve, and the seven decimals of the points. The editor of Range
// Selection: the histogram of its values, measured again for another source, its limits as
// handles, Link limits and the value under the pointer. The black point of arcsinh_stretch and
// the settings it finds from the image. The targets of Histogram Stretch and the hyperbolic
// stretch: the rows, handles, pale curves, histogram and marker of the target edited, the resets,
// a grey image, Each channel by itself, the fine adjustment and the German texts.

#include "app_test_support.h"
#include "fine_adjustment.h"
#include "histogram_plot.h"
#include "parameter_form.h"
#include "steady_text.h"
#include "stretch_editor.h"
#include "test_support.h"

#include <starbench/balanced_stretch.h>
#include <starbench/process.h>
#include <starbench/selection_curve.h>
#include <starbench/stretch_curve.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QList>
#include <QMenu>
#include <QSlider>
#include <QTest>
#include <QToolButton>
#include <QTranslator>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using starbench::Image;
using starbench::ParameterSet;
using starbench::StretchTarget;
using starbench::app::HistogramPlot;
using starbench::app::ParameterForm;
using starbench::app::SampleHistogram;
using starbench::app::StretchEditor;
using starbench::app::test::process;
using starbench::app::test::wait_until;

namespace {

/// A linear image without random distributions: a background near 0.002 to 0.0034 (rising per
/// channel), a faint gradient of signal and a few saturated stars, computed from the position.
Image linear_test_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const std::uint64_t hash = ((x * 2654435761U) ^ (y * 40503U) ^ (c * 977U)) % 1000U;
                const double noise = (static_cast<double>(hash) / 1000.0 - 0.5) * 0.0008;
                const double signal =
                    0.004 * static_cast<double>(x * y) / static_cast<double>(width * height);
                image.at(x, y, c) =
                    static_cast<float>(0.002 + 0.0007 * static_cast<double>(c) + noise + signal);
            }
        }
    }
    for (std::size_t star = 0; star < width * height / 500; ++star) {
        const std::size_t x = (star * 7919U) % width;
        const std::size_t y = (star * 104729U) % height;
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(x, y, c) = 1.0F;
        }
    }
    return image;
}

/// A form of the process, shown, with its stretch editor and the histogram of the image.
struct StretchForm {
    StretchForm(const char* identifier, std::shared_ptr<const Image> image)
        : form(process(identifier).declaration()) {
        form.resize(460, 620);
        form.show();
        REQUIRE(QTest::qWaitForWindowExposed(&form));
        editor = form.stretch_editor();
        REQUIRE(editor != nullptr);
        plot = editor->plot();
        if (image) {
            form.set_target_image(std::move(image));
            REQUIRE(wait_until([&] { return editor->histogram() != nullptr; }));
        }
    }

    [[nodiscard]] QDoubleSpinBox* box(const char* identifier) const {
        auto* spin = form.findChild<QDoubleSpinBox*>(QString::fromLatin1(identifier));
        REQUIRE(spin != nullptr);
        return spin;
    }

    [[nodiscard]] QPoint handle(std::size_t index) const {
        return plot->handle_point(index).toPoint() + QPoint(0, 8);
    }

    ParameterForm form;
    StretchEditor* editor = nullptr;
    HistogramPlot* plot = nullptr;
};

void key(QWidget& widget, Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QTest::keyClick(&widget, key, modifiers);
}

} // namespace

TEST_CASE("histogram plot: counts, columns and zoom", "[app][stretch_editor]") {
    // The counts of the samples, with those beyond and exactly at the ends.
    Image small(8, 1, 1);
    const std::vector<float> values{0.0F, 0.0F, 0.1F,  0.6F,
                                    1.0F, 1.5F, -0.2F, std::numeric_limits<float>::quiet_NaN()};
    for (std::size_t i = 0; i < values.size(); ++i) {
        small.at(i, 0) = values[i];
    }
    const SampleHistogram histogram = starbench::app::sample_histogram(small, 4, 0.0, 1.0);
    CHECK(histogram.counts[0] == std::vector<std::uint64_t>{3, 0, 1, 1});
    CHECK(histogram.below[0] == 1U);
    CHECK(histogram.above[0] == 1U);
    CHECK(histogram.at_low[0] == 2U);
    CHECK(histogram.at_high[0] == 1U);

    // The bins that follow the float format: every sample lies in its bin, the bins rise, and
    // each is at most a 4096th of its brightness wide.
    using starbench::app::FloatBins;
    CHECK(FloatBins::bin(0.0F) == 0U);
    CHECK(FloatBins::bin(1e-9F) == 0U);
    CHECK(FloatBins::bin(1.0F) == FloatBins::count - 1);
    CHECK(FloatBins::edge(0) == 0.0);
    CHECK(FloatBins::edge(1) == std::ldexp(1.0, -24));
    CHECK(FloatBins::edge(FloatBins::count) == 1.0);
    for (const float sample : {6e-8F, 1e-6F, 0.001F, 0.00105F, 0.0010501F, 0.2F, 0.5F, 0.999F,
                               std::nextafter(1.0F, 0.0F)}) {
        CAPTURE(sample);
        const std::size_t bin = FloatBins::bin(sample);
        CHECK(FloatBins::edge(bin) <= sample);
        CHECK(sample < FloatBins::edge(bin + 1));
        CHECK(FloatBins::edge(bin + 1) - FloatBins::edge(bin) <= sample / 4096.0 + 1e-300);
    }
    for (std::size_t k = 0; k < FloatBins::count; ++k) {
        if (!(FloatBins::edge(k) < FloatBins::edge(k + 1))) {
            FAIL("the edges do not rise at bin " << k);
        }
    }
    const Image fine_image = small;
    const SampleHistogram fine = starbench::app::fine_sample_histogram(fine_image);
    CHECK(fine.counts[0][0] == 2U);
    CHECK(fine.counts[0][FloatBins::bin(0.1F)] == 1U);
    CHECK(fine.counts[0][FloatBins::count - 1] == 1U);
    CHECK(fine.at_low[0] == 2U);
    CHECK(fine.above[0] == 1U);

    // A plot of 100 bins of 10 samples each over 0 to 1.
    HistogramPlot plot;
    plot.resize(412, 200); // a plot area 400 wide
    plot.set_counts({std::vector<double>(100, 10.0)});
    CHECK(plot.bins() == 100U);
    CHECK(plot.total() == 1000.0);
    // Between the bins by linear interpolation.
    CHECK_THAT(plot.count_between(0, 0.0, 0.5), WithinAbs(500.0, 1e-9));
    CHECK_THAT(plot.count_between(0, 0.105, 0.11), WithinAbs(5.0, 1e-9));
    auto columns = plot.column_counts();
    REQUIRE(columns.size() == 1U);
    CHECK(columns[0].size() == static_cast<std::size_t>(plot.plot_rect().width()));
    CHECK_THAT(std::accumulate(columns[0].begin(), columns[0].end(), 0.0), WithinAbs(1000.0, 1e-6));

    // Zoomed into a hundredth: the columns cover only that, 10 samples over 400 columns.
    plot.set_view(0.2, 0.21);
    CHECK_FALSE(plot.whole_shown());
    columns = plot.column_counts();
    CHECK_THAT(std::accumulate(columns[0].begin(), columns[0].end(), 0.0), WithinAbs(10.0, 1e-9));
    CHECK_THAT(plot.from_x(plot.to_x(0.205)), WithinAbs(0.205, 1e-12));
    // Zooming keeps the brightness under the pointer in place.
    const double x = plot.to_x(0.207);
    plot.zoom(2.0, 0.207);
    CHECK_THAT(plot.to_x(0.207), WithinAbs(x, 1e-9));
    CHECK_THAT(plot.view_high() - plot.view_low(), WithinAbs(0.005, 1e-12));
    // Not narrower than the narrowest view, never beyond 0 to 1.
    const double left = plot.view_low();
    plot.zoom(1e6, left);
    CHECK_THAT(plot.view_high() - plot.view_low(), WithinAbs(HistogramPlot::narrowest_view, 1e-15));
    CHECK(plot.view_low() == left);
    plot.set_view(-0.5, -0.4);
    CHECK(plot.view_low() == 0.0);
    plot.set_view(0.9, 1.4);
    CHECK(plot.view_high() == 1.0);
    // The wheel zooms about the pointer.
    plot.show_whole();
    CHECK(plot.whole_shown());
    const QPointF at(plot.to_x(0.25), plot.plot_rect().center().y());
    QWheelEvent wheel(at, plot.mapToGlobal(at), QPoint(), QPoint(0, 240), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&plot, &wheel);
    CHECK_THAT(plot.view_high() - plot.view_low(), WithinAbs(1.0 / (1.25 * 1.25), 1e-12));
    CHECK_THAT(plot.to_x(0.25), WithinAbs(at.x(), 1e-9));
    CHECK_FALSE(plot.grab().isNull());
}

TEST_CASE("histogram plot: the result's histogram matches that of the stretched image",
          "[app][stretch_editor]") {
    // The histogram computed from the bins through the curve, against the histogram of the image
    // the process really gives. The bound, at every edge of the output bins: the cumulative
    // counts differ by at most the samples of the input bins whose curve values reach across
    // that edge (within those the samples are taken as spread evenly), widened by 1e-6 for the
    // rounding of the process's result to a float.
    const Image image = linear_test_image(160, 120, 3);
    constexpr std::size_t out_bins = StretchEditor::result_bins;
    const SampleHistogram before = starbench::app::fine_sample_histogram(image);
    const std::size_t bins = before.counts[0].size();
    REQUIRE(bins == starbench::app::FloatBins::count);
    const std::vector<double>& edges = before.edges;

    struct Case {
        const char* process;
        std::vector<std::pair<const char*, double>> values;
    };
    const std::vector<Case> cases{
        {"midtone_stretch", {{"black_point", 0.0015}, {"midtone", 0.004}, {"white_point", 1.0}}},
        {"generalised_hyperbolic_stretch",
         {{"stretch_factor", 7.0},
          {"local_intensity", 2.0},
          {"symmetry_point", 0.0025},
          {"highlight_protection", 0.6}}},
    };
    for (const Case& c : cases) {
        CAPTURE(c.process);
        ParameterSet parameters = process(c.process).default_parameters();
        for (const auto& [name, value] : c.values) {
            parameters.set(name, value);
        }
        const std::vector<double> curve =
            std::string(c.process) == "midtone_stretch"
                ? starbench::midtone_stretch_values(parameters, edges)
                : starbench::hyperbolic_stretch_values(parameters, edges);
        const auto estimated =
            starbench::app::transferred_histogram(before, curve, out_bins, 0.0, 1.0);
        Image stretched = image;
        process(c.process).apply(stretched, parameters);
        const SampleHistogram after =
            starbench::app::sample_histogram(stretched, out_bins, 0.0, 1.0);
        for (std::size_t channel = 0; channel < 3; ++channel) {
            CAPTURE(channel);
            // Cumulative counts of the input bins, for the bound.
            std::vector<double> below(bins + 1, 0.0);
            for (std::size_t k = 0; k < bins; ++k) {
                below[k + 1] = below[k] + static_cast<double>(before.counts[channel][k]);
            }
            double real = 0.0;
            double guess = 0.0;
            double worst = 0.0;
            double widest = 0.0;
            double largest = 0.0;
            for (std::size_t j = 0; j < out_bins; ++j) {
                real += static_cast<double>(after.counts[channel][j]);
                guess += estimated[channel][j];
                const double edge = static_cast<double>(j + 1) / out_bins;
                // The input bins k with curve[k] < edge + 1e-6 and curve[k + 1] > edge - 1e-6;
                // the curve rises, so they follow each other.
                const auto first = static_cast<std::size_t>(
                    std::upper_bound(curve.begin() + 1, curve.end(), edge - 1e-6) -
                    (curve.begin() + 1));
                const auto end = static_cast<std::size_t>(
                    std::lower_bound(curve.begin(), curve.end() - 1, edge + 1e-6) - curve.begin());
                const double bound = end > first ? below[end] - below[first] : 0.0;
                worst = std::max(worst, std::abs(real - guess) - bound);
                widest = std::max(widest, bound);
                largest = std::max(largest, std::abs(real - guess));
            }
            INFO("largest difference " << largest << " samples, largest bound " << widest << " of "
                                       << real);
            CHECK(worst <= 1e-6);
            CHECK_THAT(guess, WithinAbs(real, 1e-6));
        }
    }
}

TEST_CASE("stretch editor: the handles of midtone_stretch are bound both ways",
          "[app][stretch_editor]") {
    auto image = std::make_shared<const Image>(linear_test_image(120, 90, 3));
    StretchForm fixture("midtone_stretch", image);
    HistogramPlot& plot = *fixture.plot;
    // The first view of a linear image is fitted to where its samples are.
    CHECK_FALSE(plot.whole_shown());
    CHECK(plot.view_high() < 0.05);
    CHECK_FALSE(fixture.editor->whole_button()->isChecked());

    // From the rows to the handles: the midtone sits between black and white.
    fixture.box("black_point")->setValue(0.001);
    fixture.box("midtone")->setValue(0.25);
    REQUIRE(plot.handles().size() == 3U);
    CHECK(plot.handles()[0].value == 0.001);
    CHECK_THAT(plot.handles()[1].value, WithinAbs(0.001 + 0.25 * (1.0 - 0.001), 1e-12));
    CHECK(plot.handles()[2].value == 1.0);
    // The white handle lies beyond the range shown; the midtone handle too.
    CHECK(plot.handle_point(2).x() == plot.plot_rect().right());

    // From the handles to the rows: a drag of the black point.
    fixture.box("midtone")->setValue(0.004);
    const QPoint from = fixture.handle(0);
    const QPoint to = from + QPoint(40, 0);
    QTest::mousePress(&plot, Qt::LeftButton, {}, from);
    QTest::mouseMove(&plot, from + QPoint(20, 0));
    QTest::mouseMove(&plot, to);
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, to);
    const double black = fixture.form.parameters().real("black_point");
    CHECK_THAT(black, WithinAbs(plot.from_x(to.x()) - (plot.from_x(from.x()) - 0.001), 2e-5));
    CHECK(black > 0.001);
    CHECK(plot.handles()[0].value == black);
    // The midtone stays, and its handle moved with the black point.
    CHECK(fixture.form.parameters().real("midtone") == 0.004);
    CHECK_THAT(plot.handles()[1].value, WithinAbs(black + 0.004 * (1.0 - black), 1e-12));

    // A drag of the midtone handle sets the midtone relative to black and white.
    const QPoint middle = fixture.handle(1);
    QTest::mousePress(&plot, Qt::LeftButton, {}, middle);
    QTest::mouseMove(&plot, middle + QPoint(30, 0));
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, middle + QPoint(30, 0));
    const ParameterSet set = fixture.form.parameters();
    const double position =
        plot.from_x(middle.x() + 30) - (plot.from_x(middle.x()) - (black + 0.004 * (1.0 - black)));
    CHECK_THAT(set.real("midtone"), WithinAbs((position - black) / (1.0 - black), 2e-6));
    CHECK(set.real("black_point") == black);

    // The black point cannot pass the white point.
    fixture.box("white_point")->setValue(0.0045);
    fixture.box("black_point")->setValue(0.003);
    plot.set_view(0.0, 0.01);
    const QPoint black_handle = fixture.handle(0);
    QTest::mousePress(&plot, Qt::LeftButton, {}, black_handle);
    QTest::mouseMove(&plot, QPoint(static_cast<int>(plot.to_x(0.009)), black_handle.y()));
    QTest::mouseRelease(&plot, Qt::LeftButton, {},
                        QPoint(static_cast<int>(plot.to_x(0.009)), black_handle.y()));
    CHECK(fixture.form.parameters().real("black_point") < 0.0045);
    CHECK(fixture.form.problems().isEmpty());
    CHECK_FALSE(process("midtone_stretch").check(fixture.form.parameters()));
}

TEST_CASE("stretch editor: the keyboard moves the handles", "[app][stretch_editor]") {
    StretchForm fixture("midtone_stretch", nullptr);
    HistogramPlot& plot = *fixture.plot;
    plot.set_view(0.0, 0.1);
    fixture.box("black_point")->setValue(0.01);
    plot.setFocus();
    // The first key chooses the midtone, the handle of highest priority.
    key(plot, Qt::Key_Right);
    REQUIRE(plot.current_handle() == 1U);
    CHECK(fixture.form.parameters().real("midtone") == 0.5);
    // Ctrl+Left chooses the black point; Right moves it by a hundredth of the range shown,
    // Shift+Right by a thousandth.
    key(plot, Qt::Key_Left, Qt::ControlModifier);
    REQUIRE(plot.current_handle() == 0U);
    key(plot, Qt::Key_Right);
    CHECK_THAT(fixture.form.parameters().real("black_point"), WithinAbs(0.011, 1e-12));
    key(plot, Qt::Key_Right, Qt::ShiftModifier);
    CHECK_THAT(fixture.form.parameters().real("black_point"), WithinAbs(0.0111, 1e-12));
    key(plot, Qt::Key_Left);
    CHECK_THAT(fixture.form.parameters().real("black_point"), WithinAbs(0.0101, 1e-12));
    CHECK(fixture.box("black_point")->value() == 0.0101);
    // + and - zoom about the chosen handle.
    key(plot, Qt::Key_Plus);
    CHECK_THAT(plot.view_high() - plot.view_low(), WithinAbs(0.05, 1e-12));
    key(plot, Qt::Key_Minus);
    CHECK_THAT(plot.view_high() - plot.view_low(), WithinAbs(0.1, 1e-12));
    // A step smaller than the decimals of the parameter (seven) still moves it by one of them.
    plot.set_view(0.0, HistogramPlot::narrowest_view);
    key(plot, Qt::Key_Right, Qt::ShiftModifier);
    CHECK_THAT(fixture.form.parameters().real("black_point"), WithinAbs(0.0101001, 1e-12));
}

TEST_CASE("stretch editor: the protections of the hyperbolic stretch stay in order",
          "[app][stretch_editor]") {
    auto image = std::make_shared<const Image>(linear_test_image(120, 90, 1));
    StretchForm fixture("generalised_hyperbolic_stretch", image);
    HistogramPlot& plot = *fixture.plot;
    REQUIRE(plot.handles().size() == 3U);
    fixture.box("stretch_factor")->setValue(5.0);
    fixture.box("highlight_protection")->setValue(0.004);
    fixture.box("symmetry_point")->setValue(0.0025);
    fixture.box("shadow_protection")->setValue(0.001);
    plot.set_view(0.0, 0.006);
    CHECK(plot.handles()[0].value == 0.001);
    CHECK(plot.handles()[1].value == 0.0025);
    CHECK(plot.handles()[2].value == 0.004);

    // The symmetry point dragged far beyond the highlight protection stops there.
    const QPoint symmetry = fixture.handle(1);
    const QPoint far(static_cast<int>(plot.to_x(0.0058)), symmetry.y());
    QTest::mousePress(&plot, Qt::LeftButton, {}, symmetry);
    QTest::mouseMove(&plot, far);
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, far);
    ParameterSet set = fixture.form.parameters();
    CHECK(set.real("symmetry_point") == 0.004);
    CHECK(set.real("highlight_protection") == 0.004);
    // The shadow protection cannot pass the symmetry point either.
    const QPoint low = fixture.handle(0);
    QTest::mousePress(&plot, Qt::LeftButton, {}, low);
    QTest::mouseMove(&plot, far);
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, far);
    set = fixture.form.parameters();
    CHECK(set.real("shadow_protection") <= set.real("symmetry_point"));
    CHECK(set.real("symmetry_point") <= set.real("highlight_protection"));
    CHECK_FALSE(process("generalised_hyperbolic_stretch").check(set));

    // Where handles lie on top of each other, the first movement chooses: left takes the shadow
    // protection, right the highlight protection (the symmetry point has no room either way).
    const QPoint together = fixture.handle(1);
    QTest::mousePress(&plot, Qt::LeftButton, {}, together);
    QTest::mouseMove(&plot, together + QPoint(25, 0));
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, together + QPoint(25, 0));
    set = fixture.form.parameters();
    CHECK(set.real("highlight_protection") > 0.004);
    CHECK(set.real("symmetry_point") == 0.004);
    CHECK(set.real("shadow_protection") == 0.004);
    QTest::mousePress(&plot, Qt::LeftButton, {}, together);
    QTest::mouseMove(&plot, together - QPoint(25, 0));
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, together - QPoint(25, 0));
    set = fixture.form.parameters();
    CHECK(set.real("shadow_protection") < 0.004);
    CHECK(set.real("symmetry_point") == 0.004);

    // Peak: the symmetry point at the peak of the background, near 0.002 here.
    REQUIRE(fixture.editor->peak_button() != nullptr);
    REQUIRE(fixture.editor->peak_button()->isEnabled());
    const auto peak = fixture.editor->peak();
    REQUIRE(peak);
    CHECK(*peak > 0.0015);
    CHECK(*peak < 0.0026);
    fixture.editor->peak_button()->click();
    set = fixture.form.parameters();
    CHECK_THAT(set.real("symmetry_point"), WithinAbs(*peak, 1e-5));
    CHECK(set.real("shadow_protection") <= set.real("symmetry_point"));
    CHECK_FALSE(process("generalised_hyperbolic_stretch").check(set));

    // The curve drawn is the process's curve; the result's histogram follows the parameters.
    const auto samples = plot.curve_samples();
    REQUIRE_FALSE(samples.empty());
    std::vector<double> xs;
    for (const auto& sample : samples) {
        xs.push_back(sample.first);
    }
    const auto values = starbench::hyperbolic_stretch_values(set, xs);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        CHECK(samples[i].second == values[i]);
    }
    CHECK(fixture.editor->result_plot()->has_counts());
    CHECK_FALSE(fixture.editor->clipping_label()->isVisible());
}

namespace {

/// Whether the value has at most seven decimals.
bool seven_decimals(double value) {
    const double scaled = value * 1e7;
    return std::abs(scaled - std::round(scaled)) < 1e-6;
}

void choose_curve(const StretchForm& fixture, const char* curve) {
    auto* box = fixture.form.findChild<QComboBox*>(QStringLiteral("curve"));
    REQUIRE(box != nullptr);
    const int index = box->findData(QString::fromLatin1(curve));
    REQUIRE(index >= 0);
    box->setCurrentIndex(index);
}

void press_move_release(HistogramPlot& plot, QPoint from, QPoint to) {
    QTest::mousePress(&plot, Qt::LeftButton, {}, from);
    QTest::mouseMove(&plot, to);
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, to);
}

} // namespace

TEST_CASE("stretch editor: a click on the histogram sets the symmetry point, a drag does not",
          "[app][stretch_editor]") {
    auto image = std::make_shared<const Image>(linear_test_image(120, 90, 1));
    StretchForm fixture("generalised_hyperbolic_stretch", image);
    HistogramPlot& plot = *fixture.plot;
    fixture.box("stretch_factor")->setValue(5.0);
    fixture.box("shadow_protection")->setValue(0.001);
    plot.set_view(0.0, 0.006);
    const int y = static_cast<int>(plot.plot_rect().center().y());
    const auto at = [&](double value) { return QPoint(static_cast<int>(plot.to_x(value)), y); };
    CHECK(plot.toolTip().contains(QStringLiteral("click"), Qt::CaseInsensitive));

    // A click, and a press and release a pixel apart: the symmetry point under the pointer, with
    // seven decimals.
    QTest::mouseClick(&plot, Qt::LeftButton, {}, at(0.003));
    ParameterSet set = fixture.form.parameters();
    CHECK_THAT(set.real("symmetry_point"), WithinAbs(plot.from_x(at(0.003).x()), 1e-7));
    CHECK(seven_decimals(set.real("symmetry_point")));
    CHECK(fixture.box("symmetry_point")->value() == set.real("symmetry_point"));
    CHECK(plot.handles()[1].value == set.real("symmetry_point"));
    CHECK(plot.view_low() == 0.0);
    press_move_release(plot, at(0.004), at(0.004) + QPoint(1, 1));
    CHECK_THAT(fixture.form.parameters().real("symmetry_point"),
               WithinAbs(plot.from_x(at(0.004).x()), 1e-7));
    // Below the shadow protection: that moves along, the order stays.
    QTest::mouseClick(&plot, Qt::LeftButton, {}, at(0.0005));
    set = fixture.form.parameters();
    CHECK_THAT(set.real("symmetry_point"), WithinAbs(plot.from_x(at(0.0005).x()), 1e-7));
    CHECK(set.real("shadow_protection") <= set.real("symmetry_point"));
    CHECK_FALSE(process("generalised_hyperbolic_stretch").check(set));

    // A drag moves the range shown and leaves the parameters as they were.
    const double low = plot.view_low();
    press_move_release(plot, at(0.004), at(0.004) + QPoint(-40, 0));
    CHECK(fixture.form.parameters() == set);
    CHECK(plot.view_low() > low);
    // So does a drag of a handle, which moves only the handle's own parameter.
    const double high = plot.view_high() - plot.view_low();
    plot.set_view(0.0, high);
    const QPoint shadow = fixture.handle(0);
    press_move_release(plot, shadow, shadow + QPoint(-10, 0));
    const ParameterSet dragged = fixture.form.parameters();
    CHECK(dragged.real("symmetry_point") == set.real("symmetry_point"));
    CHECK(dragged.real("shadow_protection") < set.real("shadow_protection"));
    CHECK(seven_decimals(dragged.real("shadow_protection")));

    // Peak: the symmetry point at the peak, kept to seven decimals.
    fixture.editor->peak_button()->click();
    const auto peak = fixture.editor->peak();
    REQUIRE(peak);
    CHECK_THAT(fixture.form.parameters().real("symmetry_point"), WithinAbs(*peak, 0.5e-7));
    CHECK(seven_decimals(fixture.form.parameters().real("symmetry_point")));
    CHECK(fixture.box("symmetry_point")
              ->text()
              .contains(QString::number(fixture.form.parameters().real("symmetry_point"), 'f', 7)));
}

TEST_CASE("stretch editor: the handles and rows follow the kind of curve",
          "[app][stretch_editor]") {
    auto image = std::make_shared<const Image>(linear_test_image(120, 90, 1));
    StretchForm fixture("generalised_hyperbolic_stretch", image);
    HistogramPlot& plot = *fixture.plot;
    const auto enabled = [&](const char* parameter) {
        const bool box = fixture.box(parameter)->isEnabled();
        auto* slider = fixture.form.findChild<QWidget*>(QString::fromLatin1(parameter) +
                                                        QStringLiteral("_slider"));
        REQUIRE(slider != nullptr);
        CHECK(slider->isEnabled() == box);
        return box;
    };
    // The protections are rows of the section of the points, which starts folded for room; the
    // black point is there, disabled.
    REQUIRE(fixture.form.section_folded(QStringLiteral("Points")));
    fixture.form.fold_section(QStringLiteral("Points"), false);
    CHECK(fixture.box("shadow_protection")->isVisible());
    CHECK(fixture.box("highlight_protection")->isVisible());
    CHECK(fixture.box("black_point")->isVisible());
    CHECK_FALSE(enabled("black_point"));
    CHECK(enabled("local_intensity"));
    CHECK(plot.handles().size() == 3U);

    for (const char* curve : {"midtone_transfer", "arcsinh", "power_law"}) {
        CAPTURE(curve);
        choose_curve(fixture, curve);
        CHECK_FALSE(enabled("local_intensity"));
        CHECK(enabled("stretch_factor"));
        CHECK(enabled("symmetry_point"));
        CHECK(enabled("shadow_protection"));
        CHECK(enabled("highlight_protection"));
        CHECK_FALSE(enabled("black_point"));
        CHECK(plot.handles().size() == 3U);
        CHECK(fixture.editor->peak_button()->isEnabled());
        CHECK_FALSE(fixture.editor->clipping_label()->isVisible());
        // The plot draws the process's curve of this kind.
        fixture.box("stretch_factor")->setValue(4.0);
        const auto samples = plot.curve_samples();
        REQUIRE_FALSE(samples.empty());
        std::vector<double> xs;
        for (const auto& sample : samples) {
            xs.push_back(sample.first);
        }
        const auto values = starbench::hyperbolic_stretch_values(fixture.form.parameters(), xs);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            CHECK(samples[i].second == values[i]);
        }
    }

    // Linear: the black point alone, its handle, its clipping; a click sets it.
    choose_curve(fixture, "linear");
    for (const char* unused : {"stretch_factor", "local_intensity", "symmetry_point",
                               "shadow_protection", "highlight_protection"}) {
        CAPTURE(unused);
        CHECK_FALSE(enabled(unused));
    }
    CHECK(enabled("black_point"));
    REQUIRE(plot.handles().size() == 1U);
    CHECK_FALSE(fixture.editor->peak_button()->isEnabled());
    CHECK(fixture.editor->clipping_label()->isVisible());
    plot.set_view(0.0, 0.006);
    const QPoint at(static_cast<int>(plot.to_x(0.0021)),
                    static_cast<int>(plot.plot_rect().center().y()));
    QTest::mouseClick(&plot, Qt::LeftButton, {}, at);
    const ParameterSet set = fixture.form.parameters();
    CHECK_THAT(set.real("black_point"), WithinAbs(plot.from_x(at.x()), 1e-7));
    CHECK(seven_decimals(set.real("black_point")));
    CHECK(plot.handles()[0].value == set.real("black_point"));
    const auto clipping = fixture.editor->clipping();
    REQUIRE(clipping);
    CHECK(clipping->black > 0.0);
    CHECK(clipping->white == 0.0);
    CHECK_FALSE(clipping->white_point);
    CHECK(fixture.editor->clipping_label()->text().startsWith(QStringLiteral("Clipped to black")));
    CHECK_FALSE(fixture.editor->clipping_label()->text().contains(QStringLiteral("white")));
    // The values of the parameters that do not apply stay as they were.
    CHECK(set.real("stretch_factor") == 4.0);

    // Back to the generalised hyperbolic curve: its handles and rows again.
    choose_curve(fixture, "generalised_hyperbolic");
    CHECK(plot.handles().size() == 3U);
    CHECK(enabled("local_intensity"));
    CHECK_FALSE(enabled("black_point"));
    CHECK_FALSE(fixture.editor->clipping_label()->isVisible());
}

TEST_CASE("stretch editor: clipping counts and the pointer", "[app][stretch_editor]") {
    // 1000 samples: 50 at 0, 30 at 1, 20 above 1, the others evenly from 0.1 to 0.9.
    Image image(1000, 1, 1);
    for (std::size_t i = 0; i < 1000; ++i) {
        float value = 1.5F;
        if (i < 50) {
            value = 0.0F;
        } else if (i < 950) {
            value = 0.1F + 0.8F * static_cast<float>(i - 50) / 900.0F;
        } else if (i < 980) {
            value = 1.0F;
        }
        image.at(i, 0) = value;
    }
    StretchForm fixture("midtone_stretch", std::make_shared<const Image>(image));
    auto clipping = fixture.editor->clipping();
    REQUIRE(clipping);
    CHECK(clipping->total == 1000.0);
    CHECK(clipping->black == 50.0);
    CHECK(clipping->white == 50.0);
    CHECK(fixture.editor->clipping_label()->text().contains(QStringLiteral("5.00 %")));
    // Points inside the range: the samples up to them, to within the bin that holds them.
    fixture.box("black_point")->setValue(0.5);
    fixture.box("white_point")->setValue(0.7);
    clipping = fixture.editor->clipping();
    const auto samples_at_or_below = [&](double limit) {
        double count = 0.0;
        for (std::size_t i = 0; i < 1000; ++i) {
            count += image.at(i, 0) <= limit ? 1.0 : 0.0;
        }
        return count;
    };
    CHECK_THAT(clipping->black, WithinAbs(samples_at_or_below(0.5), 1.0));
    CHECK_THAT(clipping->white, WithinAbs(1000.0 - samples_at_or_below(0.7), 1.0));

    // The samples under the pointer, while "Pointer" is on.
    fixture.form.show_pointer_samples(std::vector<float>{0.3F});
    CHECK_FALSE(fixture.plot->marker());
    fixture.editor->marker_button()->click();
    REQUIRE(fixture.plot->marker());
    CHECK(*fixture.plot->marker() == std::vector<float>{0.3F});
    fixture.form.show_pointer_samples(std::nullopt);
    CHECK_FALSE(fixture.plot->marker());

    // Whole range and back.
    fixture.editor->whole_button()->click();
    CHECK(fixture.plot->whole_shown());
    fixture.plot->set_view(0.2, 0.4);
    CHECK_FALSE(fixture.editor->whole_button()->isChecked());
    fixture.editor->whole_button()->click();
    CHECK(fixture.plot->whole_shown());
    fixture.editor->whole_button()->click();
    CHECK(fixture.plot->view_low() == 0.2);
    CHECK_THAT(fixture.plot->view_high(), WithinAbs(0.4, 1e-12));
    // The count axis.
    fixture.editor->logarithmic_button()->click();
    CHECK(fixture.plot->logarithmic());
    CHECK(fixture.editor->result_plot()->logarithmic());
    CHECK_FALSE(fixture.form.grab().isNull());
}

TEST_CASE("stretch editor: only the stretches with one curve have one", "[app][stretch_editor]") {
    CHECK(StretchEditor::has_editor("midtone_stretch"));
    CHECK(StretchEditor::has_editor("generalised_hyperbolic_stretch"));
    CHECK(StretchEditor::has_editor("arcsinh_stretch"));
    CHECK_FALSE(StretchEditor::has_editor("curves"));
    const ParameterForm form(process("curves").declaration());
    CHECK(form.stretch_editor() == nullptr);
}

TEST_CASE("stretch editor: samples on integer levels give a histogram without a comb",
          "[app][stretch_editor]") {
    using starbench::app::fine_sample_histogram;
    using starbench::app::FloatBins;
    using starbench::app::transferred_histogram;
    // Every 16 bit level from 3000 to 8999 the same number of times: an even histogram.
    const std::size_t first = 3000;
    const std::size_t levels = 6000;
    Image image(levels, 4, 1);
    for (std::size_t y = 0; y < 4; ++y) {
        for (std::size_t x = 0; x < levels; ++x) {
            image.samples()[y * levels + x] = static_cast<float>(first + x) / 65535.0F;
        }
    }
    const SampleHistogram histogram = fine_sample_histogram(image);
    CHECK(histogram.level_step == 1.0 / 65535.0);
    // The bins follow each other, and all the samples are in them.
    std::uint64_t counted = 0;
    for (std::size_t k = 0; k < FloatBins::count; ++k) {
        REQUIRE(histogram.edges[k] <= histogram.edges[k + 1]);
        counted += histogram.counts[0][k];
        // A bin with samples reaches over whole levels.
        if (histogram.counts[0][k] > 0) {
            const double width = (histogram.edges[k + 1] - histogram.edges[k]) * 65535.0;
            CHECK(std::abs(width - std::round(width)) < 1e-6);
            CHECK(static_cast<double>(histogram.counts[0][k]) == 4.0 * std::round(width));
        }
    }
    CHECK(counted == 4 * levels);
    CHECK(histogram.edges.front() == 0.0);
    CHECK(histogram.edges.back() == 1.0);
    // Shown in bins that are not a whole number of levels wide, well inside the range: even.
    const auto evenness = [&](const SampleHistogram& of, std::span<const double> edges) {
        const auto shown =
            transferred_histogram(of, edges, 4000, 3500.0 / 65535.0, 8500.0 / 65535.0);
        // The first and the last bin hold what lies beyond the ends as well.
        const auto [least, most] = std::minmax_element(shown[0].begin() + 1, shown[0].end() - 1);
        return *most / *least;
    };
    CHECK(evenness(histogram, histogram.edges) < 1.001);
    // The bins as the float format gives them would show a comb.
    std::vector<double> plain(FloatBins::count + 1);
    for (std::size_t k = 0; k <= FloatBins::count; ++k) {
        plain[k] = FloatBins::edge(k);
    }
    CHECK(evenness(histogram, plain) > 1.2);

    // Eight bits are told from sixteen, and the highest level is in the last bin.
    Image coarse(256, 1, 1);
    for (std::size_t x = 0; x < 256; ++x) {
        coarse.samples()[x] = static_cast<float>(x) / 255.0F;
    }
    const SampleHistogram eight = fine_sample_histogram(coarse);
    CHECK(eight.level_step == 1.0 / 255.0);
    CHECK(eight.counts[0][FloatBins::count - 1] == 1U);
    CHECK(eight.edges[FloatBins::count] - eight.edges[FloatBins::count - 1] > 0.0);

    // Samples that are on no levels keep the bins of the float format.
    Image smooth(1000, 1, 1);
    for (std::size_t x = 0; x < 1000; ++x) {
        smooth.samples()[x] = 0.1F + 0.0001237F * static_cast<float>(x);
    }
    const SampleHistogram free = fine_sample_histogram(smooth);
    CHECK(free.level_step == 0.0);

    // Levels pulled apart by a stretch: values in even steps that are no integer levels, each
    // the same number of times. The bins of the float format would show one spike per value.
    Image stretched(400, 6, 1);
    for (std::size_t y = 0; y < 6; ++y) {
        for (std::size_t x = 0; x < 400; ++x) {
            stretched.samples()[y * 400 + x] = 0.2F + 0.00101F * static_cast<float>(x);
        }
    }
    const SampleHistogram apart = fine_sample_histogram(stretched);
    CHECK(apart.level_step == 0.0);
    std::uint64_t held = 0;
    for (std::size_t k = 0; k < FloatBins::count; ++k) {
        REQUIRE(apart.edges[k] <= apart.edges[k + 1]);
        held += apart.counts[0][k];
    }
    CHECK(held == 2400U);
    const auto spread = [&](std::span<const double> edges) {
        const auto shown = transferred_histogram(apart, edges, 600, 0.25, 0.55);
        const auto [least, most] = std::minmax_element(shown[0].begin() + 1, shown[0].end() - 1);
        return std::pair{*least, *most};
    };
    const auto [least, most] = spread(apart.edges);
    CHECK(least > 0.0);
    CHECK(most / least < 1.2);
    CHECK(spread(plain).first == 0.0);
    // The ends of the values stay: nothing reaches far below the first or above the last.
    const auto below = transferred_histogram(apart, apart.edges, 10, 0.0, 0.19);
    const auto above = transferred_histogram(apart, apart.edges, 10, 0.61, 1.0);
    for (std::size_t k = 0; k + 1 < 10; ++k) {
        CHECK(below[0][k] == 0.0);
        CHECK(above[0][k + 1] == 0.0);
    }

    // Values next to each other with an empty range beside them: the range stays empty.
    Image dense(20000, 1, 1);
    for (std::size_t x = 0; x < 20000; ++x) {
        dense.samples()[x] = x < 19999 ? 0.3F + 0.000002F * static_cast<float>(x) : 0.9F;
    }
    const SampleHistogram gap = fine_sample_histogram(dense);
    const auto between = transferred_histogram(gap, gap.edges, 10, 0.36, 0.88);
    for (std::size_t k = 1; k + 1 < 10; ++k) {
        CHECK(between[0][k] == 0.0);
    }
}

TEST_CASE("stretch editor: Range Selection shows the histogram of its values and its limits",
          "[app][stretch_editor]") {
    auto image = std::make_shared<const Image>(starbench::test::varied_image(61, 47, 3, 3));
    StretchForm fixture("brightness_selection", image);
    ParameterForm& form = fixture.form;
    StretchEditor& editor = *fixture.editor;
    HistogramPlot& plot = *fixture.plot;

    // The histogram of the values the limits apply to, over the whole range, and the limits as
    // handles.
    const auto values_histogram = [&] {
        const Image values = starbench::range_selection_values(*image, form.parameters());
        return starbench::app::fine_sample_histogram(values);
    };
    REQUIRE(wait_until([&] { return !editor.histogram_pending() && editor.histogram(); }));
    CHECK(editor.histogram()->counts == values_histogram().counts);
    CHECK(plot.whole_shown());
    REQUIRE(plot.handles().size() == 2U);
    CHECK(plot.handles()[0].value == 0.5);
    CHECK(plot.handles()[1].value == 1.0);
    CHECK(editor.peak_button() == nullptr);
    CHECK(editor.clipping_label()->isHidden());
    CHECK(editor.result_plot()->has_counts());

    // The weights rise below the lower limit and fall above the upper: every pixel has its place
    // in the histogram of the weights, also where the curve falls.
    ParameterSet band = form.parameters();
    band.set("lower", 0.3);
    band.set("upper", 0.4);
    band.set("softness", 0.3);
    const auto& counted = *editor.histogram();
    const std::vector<double> weights = starbench::range_selection_weights(band, counted.edges);
    const auto through = starbench::app::transferred_histogram(counted, weights, 64, 0.0, 1.0);
    double inside = 0.0;
    double all = 0.0;
    for (std::size_t k = 0; k < counted.counts[0].size(); ++k) {
        all += static_cast<double>(counted.counts[0][k]);
    }
    for (const double count : through[0]) {
        inside += count;
    }
    CHECK_THAT(inside, WithinAbs(all, 1e-6 * all));

    // Another source: the values are measured again.
    const auto* before = editor.histogram().get();
    auto* source = form.findChild<QComboBox*>(QStringLiteral("source"));
    REQUIRE(source != nullptr);
    source->setCurrentIndex(source->findData(QStringLiteral("saturation")));
    REQUIRE(form.parameters().choice("source") == "saturation");
    REQUIRE(wait_until([&] {
        return !editor.histogram_pending() && editor.histogram() &&
               editor.histogram().get() != before;
    }));
    CHECK(editor.histogram()->counts == values_histogram().counts);

    // A handle sets its limit; the rows show it.
    emit plot.handle_moved(0, 0.3);
    CHECK(form.parameters().real("lower") == 0.3);
    CHECK(fixture.box("lower")->value() == 0.3);
    CHECK(plot.handles()[0].value == 0.3);

    // Linked limits keep the width of the range, by the rows and by the handles, and stop at
    // the end of the range.
    auto* link = form.findChild<QCheckBox*>(QStringLiteral("link_limits"));
    REQUIRE(link != nullptr);
    CHECK_FALSE(link->isChecked());
    link->setChecked(true);
    fixture.box("upper")->setValue(0.9);
    CHECK(form.parameters().real("lower") == 0.2);
    CHECK(form.parameters().real("upper") == 0.9);
    emit plot.handle_moved(0, 0.25);
    CHECK(form.parameters().real("lower") == 0.25);
    CHECK(form.parameters().real("upper") == 0.95);
    fixture.box("lower")->setValue(0.5);
    CHECK(form.parameters().real("lower") == 0.3);
    CHECK(form.parameters().real("upper") == 1.0);
    // Values set all at once are taken as they are.
    ParameterSet set = form.parameters();
    set.set("lower", 0.1);
    set.set("upper", 0.4);
    form.set_parameters(set);
    CHECK(form.parameters().real("lower") == 0.1);
    CHECK(form.parameters().real("upper") == 0.4);
    // Off, the limits move on their own.
    link->setChecked(false);
    fixture.box("lower")->setValue(0.2);
    CHECK(form.parameters().real("upper") == 0.4);

    // The pointer marks the value of the pixel under it.
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    editor.set_marker_on(true);
    form.show_pointer_samples(std::vector<float>{0.1F, 0.2F, 0.3F},
                              std::pair{std::size_t{7}, std::size_t{5}});
    const Image values = starbench::range_selection_values(*image, form.parameters());
    REQUIRE(plot.marker());
    CHECK(*plot.marker() == std::vector<float>{values.at(7, 5, 0)});
    form.show_pointer_samples(std::nullopt);
    CHECK_FALSE(plot.marker());
}

TEST_CASE("stretch editor: the arcsinh stretch finds its black point and strength in the image",
          "[app][stretch_editor]") {
    const auto image = std::make_shared<const Image>(linear_test_image(160, 120, 3));
    StretchForm fixture("arcsinh_stretch", image);
    CHECK(fixture.box("strength")->value() == 1.0);
    StretchEditor& editor = *fixture.editor;
    const auto combo = [&](const char* identifier) {
        auto* box = fixture.form.findChild<QComboBox*>(QString::fromLatin1(identifier));
        REQUIRE(box != nullptr);
        return box;
    };
    const auto choose = [&](const char* identifier, const char* option) {
        QComboBox* box = combo(identifier);
        box->setCurrentIndex(box->findData(QString::fromLatin1(option)));
    };
    auto* strength = fixture.form.findChild<QSlider*>(QStringLiteral("strength_slider"));
    auto* target = fixture.form.findChild<QSlider*>(QStringLiteral("background_target_slider"));
    REQUIRE(strength != nullptr);
    REQUIRE(target != nullptr);
    const auto check_strength_controls = [&](bool automatic) {
        CHECK(strength->isVisible());
        CHECK(target->isVisible());
        CHECK(strength->isEnabled() == !automatic);
        CHECK(fixture.box("strength")->isEnabled() == !automatic);
        // The button "Strength" searches for the target with a given strength too.
        CHECK(target->isEnabled());
        CHECK(fixture.box("background_target")->isEnabled());
    };
    check_strength_controls(false);

    // The black point is the handle; the curve clips at it and at 1.
    REQUIRE(fixture.plot->handles().size() == 1U);
    fixture.box("black_point")->setValue(0.001);
    CHECK(fixture.plot->handles().front().value == 0.001);
    CHECK(editor.clipping_label()->isVisible());
    REQUIRE(editor.find_black_point_button() != nullptr);
    CHECK(qobject_cast<starbench::app::SteadyText*>(editor.found_label()) != nullptr);
    CHECK(editor.found_label()->text().isEmpty());
    CHECK_FALSE(editor.found().has_value());

    // "Black point" fills in the black point found in the sky and leaves it to be changed.
    choose("black_point_from", "sky");
    REQUIRE(wait_until([&] { return !editor.finding() && editor.found().has_value(); }));
    // While it is to be found, the handle is not shown and the line says what was found.
    CHECK(fixture.plot->handles().empty());
    CHECK(editor.found_label()->text().startsWith(QStringLiteral("Found in the image")));
    ParameterSet sky = fixture.form.parameters();
    const starbench::ArcsinhSettings expected = starbench::arcsinh_stretch_settings(*image, sky);
    CHECK(editor.found()->black_point == expected.black_point);
    choose("black_point_from", "given");
    CHECK_FALSE(editor.found().has_value());
    editor.find_black_point_button()->click();
    REQUIRE(wait_until([&] { return !editor.finding(); }));
    ParameterSet filled = fixture.form.parameters();
    CHECK(filled.choice("black_point_from") == "given");
    CHECK(filled.real("black_point") == expected.black_point);
    CHECK(fixture.plot->handles().size() == 1U);

    // The button uses the target shown, which can be changed, for a single calculation.
    fixture.box("background_target")->setValue(0.3);
    ParameterSet asked = filled;
    asked.set("strength_from", std::string("background"));
    asked.set("background_target", 0.3);
    editor.find_strength_button()->click();
    REQUIRE(wait_until([&] { return !editor.finding(); }));
    CHECK(fixture.form.parameters().real("strength") ==
          starbench::arcsinh_stretch_settings(*image, asked).strength);
    check_strength_controls(false);

    // The target drives the curve while the strength is automatic.
    choose("strength_from", "background");
    check_strength_controls(true);
    target->setValue(target->minimum());
    REQUIRE(wait_until([&] { return !editor.finding() && editor.found().has_value(); }));
    const double low_strength = editor.found()->strength;
    fixture.box("background_target")->setValue(0.2);
    REQUIRE(wait_until([&] { return !editor.finding() && editor.found().has_value(); }));
    const double found_strength = editor.found()->strength;
    CHECK(found_strength > low_strength);

    // "Strength" takes the result as a fixed value and keeps the target for the next search.
    editor.find_strength_button()->click();
    REQUIRE(wait_until([&] { return !editor.finding(); }));
    filled = fixture.form.parameters();
    CHECK(filled.choice("strength_from") == "given");
    check_strength_controls(false);
    CHECK(filled.real("strength") == found_strength);
    CHECK(filled.real("background_target") == 0.2);
    CHECK(starbench::pointwise_with(filled));
    CHECK_FALSE(editor.found().has_value());
    choose("strength_from", "background");
    check_strength_controls(true);
    target->setValue(target->maximum());
    REQUIRE(wait_until([&] { return !editor.finding() && editor.found().has_value(); }));
    CHECK(editor.found()->strength > filled.real("strength"));

    // A target that cannot be reached says why.
    fixture.box("black_point")->setValue(0.9);
    REQUIRE(wait_until([&] { return !editor.finding(); }));
    CHECK_FALSE(editor.found().has_value());
    CHECK(editor.found_label()->text().contains(QStringLiteral("black point")));
    CHECK_FALSE(fixture.form.grab().isNull());
}

namespace {

/// Whether the button of the target is underlined as changed.
bool underlined(const StretchEditor& editor, StretchTarget target) {
    return editor.target_button(target)->property("target_changed").toBool();
}

/// The pixel of the samples after the process with the parameters.
std::vector<float> applied_to(const char* identifier, const ParameterSet& parameters,
                              const std::vector<float>& samples) {
    Image pixel(1, 1, samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) {
        pixel.at(0, 0, c) = samples[c];
    }
    process(identifier).apply(pixel, parameters);
    std::vector<float> result(samples.size());
    for (std::size_t c = 0; c < samples.size(); ++c) {
        result[c] = pixel.at(0, 0, c);
    }
    return result;
}

} // namespace

TEST_CASE("stretch editor: the input of the stretch of all channels is that of the single "
          "channels' stretches alone",
          "[app][stretch_editor]") {
    // Green samples below 0 and above 1, and only the red midtone changed: the stretch of all
    // channels gets green as it is, not clipped by its own defaults, and the pointer's marker
    // follows it, also for a pixel above 1.
    Image samples = linear_test_image(120, 90, 3);
    std::size_t low = 0;
    std::size_t high = 0;
    for (std::size_t x = 0; x < samples.width(); x += 9) {
        samples.at(x, 10, 1) = -0.1F;
        samples.at(x, 20, 1) = 1.2F;
        ++low;
        ++high;
    }
    auto image = std::make_shared<const Image>(samples);
    StretchForm fixture("midtone_stretch", image);
    StretchEditor& editor = *fixture.editor;
    HistogramPlot& plot = *fixture.plot;
    editor.target_button(StretchTarget::red)->click();
    fixture.box("midtone_red")->setValue(0.3);
    fixture.form.show_pointer_samples(std::vector<float>{0.003F, 1.2F, -0.1F});
    editor.marker_button()->click();
    editor.target_button(StretchTarget::all)->click();
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    const auto histogram = editor.histogram();
    REQUIRE(histogram != nullptr);
    CHECK(histogram->below[1] == low);
    CHECK(histogram->above[1] == high);
    CHECK(histogram->below[0] == 0U);
    REQUIRE(plot.marker());
    const std::vector<float> marker = *plot.marker();
    REQUIRE(marker.size() == 3U);
    ParameterSet red_only = process("midtone_stretch").default_parameters();
    red_only.set("midtone_red", 0.3);
    const std::vector<double> red =
        starbench::midtone_stretch_values(red_only, std::vector<double>{0.003}, StretchTarget::red);
    CHECK(marker[0] == static_cast<float>(red[0]));
    CHECK(marker[0] != 0.003F);
    CHECK(marker[1] == 1.2F);
    CHECK(marker[2] == -0.1F);
}

TEST_CASE("stretch editor: the targets of Histogram Stretch, as those of Curves",
          "[app][stretch_editor]") {
    auto image = std::make_shared<const Image>(linear_test_image(120, 90, 3));
    StretchForm fixture("midtone_stretch", image);
    StretchEditor& editor = *fixture.editor;
    HistogramPlot& plot = *fixture.plot;
    REQUIRE(editor.has_targets());
    CHECK(editor.target_button(StretchTarget::all)->text() == QStringLiteral("RGB"));
    CHECK(editor.target_button(StretchTarget::red)->text() == QStringLiteral("R"));
    CHECK(editor.target_button(StretchTarget::green)->text() == QStringLiteral("G"));
    CHECK(editor.target_button(StretchTarget::blue)->text() == QStringLiteral("B"));
    CHECK(editor.target() == StretchTarget::all);
    CHECK(editor.target_button(StretchTarget::all)->isChecked());
    // The rows of all channels; those of the single channels and the earlier switch hidden.
    CHECK(fixture.box("black_point")->isVisible());
    CHECK_FALSE(fixture.box("black_point_red")->isVisible());
    auto* apart = fixture.form.findChild<QCheckBox*>(QStringLiteral("channels_apart"));
    REQUIRE(apart != nullptr);
    CHECK_FALSE(apart->isVisible());
    // One button for the resets, beside the targets in the row of the view's buttons.
    CHECK(editor.reset_button()->text() == QStringLiteral("Reset"));
    CHECK(editor.reset_button()->accessibleName() == QStringLiteral("Reset Stretch"));
    REQUIRE(editor.reset_button()->menu() != nullptr);
    CHECK(editor.reset_button()->menu()->actions() ==
          QList<QAction*>{editor.reset_target_action(), editor.reset_all_action()});
    CHECK(editor.reset_target_action()->text() == QStringLiteral("Reset Stretch"));
    CHECK(editor.reset_all_action()->text() == QStringLiteral("Reset All Stretches"));
    CHECK_FALSE(editor.kept_note()->isVisible());

    fixture.box("black_point")->setValue(0.001);
    fixture.box("midtone")->setValue(0.25);
    CHECK(underlined(editor, StretchTarget::all));
    CHECK_FALSE(underlined(editor, StretchTarget::red));
    CHECK(plot.other_curves().empty());
    CHECK_FALSE(plot.emphasis().has_value());

    // Red: its rows and its points on the handles, all channels' stretch pale behind it, red
    // drawn strongly.
    editor.target_button(StretchTarget::red)->click();
    CHECK(editor.target() == StretchTarget::red);
    CHECK(fixture.box("black_point_red")->isVisible());
    CHECK(fixture.box("midtone_red")->isVisible());
    CHECK_FALSE(fixture.box("black_point")->isVisible());
    CHECK_FALSE(fixture.box("black_point_green")->isVisible());
    REQUIRE(plot.handles().size() == 3U);
    CHECK(plot.handles()[0].value == 0.0);
    CHECK(plot.handles()[1].value == 0.5);
    CHECK(plot.handles()[2].value == 1.0);
    REQUIRE(plot.other_curves().size() == 1U);
    CHECK_FALSE(plot.other_curves().front().channel.has_value());
    CHECK(plot.emphasis() == std::optional<std::size_t>(0));

    // A drag of the black handle sets the red channel's black point, not that of all channels.
    plot.set_view(0.0, 0.01);
    const QPoint from = fixture.handle(0);
    QTest::mousePress(&plot, Qt::LeftButton, {}, from);
    QTest::mouseMove(&plot, from + QPoint(20, 0));
    QTest::mouseMove(&plot, from + QPoint(40, 0));
    QTest::mouseRelease(&plot, Qt::LeftButton, {}, from + QPoint(40, 0));
    ParameterSet set = fixture.form.parameters();
    CHECK(set.real("black_point_red") > 0.0);
    CHECK(set.real("black_point") == 0.001);
    CHECK(plot.handles()[0].value == set.real("black_point_red"));
    CHECK(underlined(editor, StretchTarget::red));
    CHECK_FALSE(underlined(editor, StretchTarget::green));
    fixture.box("midtone_red")->setValue(0.3);
    set = fixture.form.parameters();
    CHECK(set.real("midtone_red") == 0.3);
    CHECK(set.real("midtone") == 0.25);
    CHECK_FALSE(process("midtone_stretch").check(set));

    // Back on all channels: the red stretch pale in red; the histogram and the pointer's marker
    // as the red stretch leaves the image.
    fixture.form.show_pointer_samples(std::vector<float>{0.003F, 0.003F, 0.003F});
    editor.marker_button()->click();
    REQUIRE(plot.marker());
    CHECK(*plot.marker() == std::vector<float>{0.003F, 0.003F, 0.003F});
    editor.target_button(StretchTarget::all)->click();
    CHECK(editor.target() == StretchTarget::all);
    CHECK(fixture.box("black_point")->isVisible());
    CHECK_FALSE(fixture.box("black_point_red")->isVisible());
    REQUIRE(plot.other_curves().size() == 1U);
    CHECK(plot.other_curves().front().channel == std::optional<std::size_t>(0));
    CHECK_FALSE(plot.emphasis().has_value());
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    ParameterSet red_only = set;
    red_only.set("black_point", 0.0);
    red_only.set("midtone", 0.5);
    red_only.set("white_point", 1.0);
    const std::vector<float> earlier =
        applied_to("midtone_stretch", red_only, {0.003F, 0.003F, 0.003F});
    REQUIRE(plot.marker());
    CHECK(*plot.marker() == earlier);
    CHECK(earlier[0] != 0.003F);
    CHECK(earlier[1] == 0.003F);
    // The histogram is that of the image after the red stretch: its red samples moved.
    const auto histogram = editor.histogram();
    REQUIRE(histogram != nullptr);
    Image derived = *image;
    process("midtone_stretch").apply(derived, red_only);
    double above = 0.0;
    double expected_above = 0.0;
    const double limit = histogram->edges[histogram->edges.size() / 2];
    for (std::size_t bin = 0; bin + 1 < histogram->edges.size(); ++bin) {
        if (histogram->edges[bin] >= limit) {
            above += static_cast<double>(histogram->counts[0][bin]);
        }
    }
    for (std::size_t y = 0; y < derived.height(); ++y) {
        for (std::size_t x = 0; x < derived.width(); ++x) {
            expected_above += derived.at(x, y, 0) >= limit ? 1.0 : 0.0;
        }
    }
    CHECK_THAT(above, WithinAbs(expected_above, 0.5));

    // Reset, as Reset Stretch, sets back the target being edited; Reset All Stretches every
    // target.
    editor.reset_button()->click();
    set = fixture.form.parameters();
    CHECK(set.real("black_point") == 0.0);
    CHECK(set.real("midtone") == 0.5);
    CHECK(set.real("midtone_red") == 0.3);
    CHECK_FALSE(underlined(editor, StretchTarget::all));
    CHECK(underlined(editor, StretchTarget::red));
    editor.target_button(StretchTarget::blue)->click();
    fixture.box("white_point_blue")->setValue(0.8);
    fixture.box("midtone")->setValue(0.2);
    editor.reset_all_action()->trigger();
    CHECK(fixture.form.parameters() == process("midtone_stretch").default_parameters());
    for (const StretchTarget target :
         {StretchTarget::all, StretchTarget::red, StretchTarget::green, StretchTarget::blue}) {
        CHECK_FALSE(underlined(editor, target));
    }
    CHECK(plot.other_curves().empty());
    CHECK(editor.target() == StretchTarget::blue);
    CHECK_FALSE(fixture.form.grab().isNull());
}

TEST_CASE("stretch editor: a grey image and Each channel by itself leave all channels alone",
          "[app][stretch_editor]") {
    auto grey = std::make_shared<const Image>(linear_test_image(60, 40, 1));
    auto colour = std::make_shared<const Image>(linear_test_image(60, 40, 3));
    StretchForm fixture("midtone_stretch", colour);
    StretchEditor& editor = *fixture.editor;
    ParameterSet values = process("midtone_stretch").default_parameters();
    values.set("midtone_red", 0.3);
    values.set("white_point_blue", 0.9);
    fixture.form.set_parameters(values);
    editor.target_button(StretchTarget::red)->click();
    CHECK(editor.target() == StretchTarget::red);
    CHECK_FALSE(editor.kept_note()->isVisible());

    // A grey image: the single channels' stretches kept, not applied, and said so; the rows of
    // all channels.
    fixture.form.set_target_image(grey);
    CHECK(editor.target() == StretchTarget::all);
    CHECK(fixture.box("midtone")->isVisible());
    CHECK_FALSE(fixture.box("midtone_red")->isVisible());
    CHECK_FALSE(editor.target_button(StretchTarget::red)->isEnabled());
    CHECK(
        editor.target_button(StretchTarget::red)->toolTip().contains(QStringLiteral("grey image")));
    CHECK(editor.target_button(StretchTarget::all)->isEnabled());
    CHECK(editor.kept_note()->isVisible());
    CHECK(editor.kept_note()->text().contains(QStringLiteral("R")));
    CHECK(editor.kept_note()->text().contains(QStringLiteral("B")));
    CHECK_FALSE(editor.kept_note()->text().contains(QStringLiteral("G")));
    CHECK(fixture.form.parameters() == values);
    // Back on the colour image they apply again.
    fixture.form.set_target_image(colour);
    CHECK(editor.target_button(StretchTarget::red)->isEnabled());
    CHECK_FALSE(editor.kept_note()->isVisible());

    // Each channel by itself, the earlier way: its rows shown, the single channels' targets not.
    fixture.form.fold_section(QStringLiteral("Fine tuning"), false);
    editor.target_button(StretchTarget::blue)->click();
    values.set("channels_apart", true);
    values.set("green_midtone", 0.2);
    fixture.form.set_parameters(values);
    CHECK(editor.target() == StretchTarget::all);
    auto* apart = fixture.form.findChild<QCheckBox*>(QStringLiteral("channels_apart"));
    REQUIRE(apart != nullptr);
    CHECK(apart->isVisible());
    CHECK(fixture.box("green_midtone")->isVisible());
    CHECK_FALSE(fixture.box("midtone_blue")->isVisible());
    CHECK_FALSE(editor.target_button(StretchTarget::blue)->isEnabled());
    CHECK(editor.target_button(StretchTarget::blue)
              ->toolTip()
              .contains(QStringLiteral("Each channel by itself")));
    CHECK_FALSE(underlined(editor, StretchTarget::red));
    // Switched off, the switch goes and the targets come back.
    apart->click();
    CHECK_FALSE(fixture.form.parameters().boolean("channels_apart"));
    CHECK_FALSE(apart->isVisible());
    CHECK(editor.target_button(StretchTarget::blue)->isEnabled());
    CHECK(underlined(editor, StretchTarget::red));
}

TEST_CASE("stretch editor: the targets of the hyperbolic stretch, its click and fine adjustment",
          "[app][stretch_editor]") {
    auto image = std::make_shared<const Image>(linear_test_image(120, 90, 3));
    StretchForm fixture("generalised_hyperbolic_stretch", image);
    fixture.form.fold_section(QStringLiteral("Points"), false);
    StretchEditor& editor = *fixture.editor;
    HistogramPlot& plot = *fixture.plot;
    auto* fine = fixture.form.fine_adjustment();
    REQUIRE(fine != nullptr);
    CHECK(fine->parameter() == "symmetry_point");
    fixture.box("stretch_factor")->setValue(2.0);

    editor.target_button(StretchTarget::green)->click();
    CHECK(fine->parameter() == "symmetry_point_green");
    CHECK(fixture.box("stretch_factor_green")->isVisible());
    CHECK(fixture.box("symmetry_point_green")->isVisible());
    CHECK_FALSE(fixture.box("stretch_factor")->isVisible());
    CHECK_FALSE(fixture.box("stretch_factor_red")->isVisible());
    fixture.box("stretch_factor_green")->setValue(5.0);
    fixture.box("shadow_protection_green")->setValue(0.001);
    CHECK(underlined(editor, StretchTarget::green));
    CHECK(plot.emphasis() == std::optional<std::size_t>(1));

    // A click sets the green channel's symmetry point, keeping its order of points.
    plot.set_view(0.0, 0.006);
    const int y = static_cast<int>(plot.plot_rect().center().y());
    QTest::mouseClick(&plot, Qt::LeftButton, {}, QPoint(static_cast<int>(plot.to_x(0.0005)), y));
    ParameterSet set = fixture.form.parameters();
    CHECK_THAT(set.real("symmetry_point_green"), WithinAbs(0.0005, 2e-5));
    CHECK(set.real("shadow_protection_green") <= set.real("symmetry_point_green"));
    CHECK(set.real("symmetry_point") == 0.0);
    CHECK(set.real("shadow_protection") == 0.0);
    CHECK_FALSE(process("generalised_hyperbolic_stretch").check(set));
    // The fine adjustment moves the green channel's setting.
    fine->set_parameter("stretch_factor_green");
    fine->slider()->setSliderDown(true);
    fine->slider()->setValue(400);
    fine->slider()->setSliderDown(false);
    set = fixture.form.parameters();
    CHECK(set.real("stretch_factor_green") != 5.0);
    CHECK(set.real("stretch_factor") == 2.0);

    // The curve of a target follows its own kind of curve.
    auto* curve = fixture.form.findChild<QComboBox*>(QStringLiteral("curve_green"));
    REQUIRE(curve != nullptr);
    curve->setCurrentIndex(curve->findData(QStringLiteral("linear")));
    CHECK(fixture.box("black_point_green")->isEnabled());
    CHECK_FALSE(fixture.box("symmetry_point_green")->isEnabled());
    CHECK(plot.handles().size() == 1U);
    editor.target_button(StretchTarget::all)->click();
    CHECK(fine->parameter() == "stretch_factor");
    CHECK(fixture.box("symmetry_point")->isVisible());
    CHECK(plot.handles().size() > 1U);
    REQUIRE(plot.other_curves().size() == 1U);
    CHECK(plot.other_curves().front().channel == std::optional<std::size_t>(1));
}

#ifdef STARBENCH_WITH_TRANSLATIONS
TEST_CASE("stretch editor: the targets in German", "[app][stretch_editor][language]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    {
        StretchForm fixture("midtone_stretch", nullptr);
        StretchEditor& editor = *fixture.editor;
        CHECK(editor.target_button(StretchTarget::red)->accessibleName() ==
              QStringLiteral("Roter Kanal"));
        CHECK(editor.target_button(StretchTarget::all)->accessibleName() ==
              QStringLiteral("RGB, jeder Kanal gleich"));
        CHECK(editor.reset_button()->text() == QStringLiteral("Zurücksetzen"));
        CHECK(editor.reset_target_action()->text() == QStringLiteral("Stretch zurücksetzen"));
        CHECK(editor.reset_all_action()->text() == QStringLiteral("Alle Stretches zurücksetzen"));
    }
    CHECK(german.translate("starbench::app::processes::midtone_stretch",
                           "Black point (red channel)") ==
          QStringLiteral("Schwarzpunkt (roter Kanal)"));
    CHECK(german.translate("starbench::app::processes::generalised_hyperbolic_stretch",
                           "Stretch factor (blue channel)") ==
          QStringLiteral("Stretch-Faktor (blauer Kanal)"));
    QCoreApplication::removeTranslator(&german);
}
#endif

TEST_CASE("Balanced Stretch plots the measured curve and follows the current image",
          "[app][stretch_editor][balanced_stretch]") {
    auto image = std::make_shared<Image>(linear_test_image(257, 81, 3));
    for (float& sample : image->samples()) {
        sample *= 0.75F;
    }
    StretchForm fixture("balanced_stretch", image);
    StretchEditor& editor = *fixture.editor;
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    REQUIRE(editor.result_plot()->has_counts());
    REQUIRE(editor.clipping());
    CHECK(editor.clipping()->white ==
          static_cast<double>(std::count(image->samples().begin(), image->samples().end(), 0.75F)));
    fixture.box("strength")->setValue(0.9);
    REQUIRE(editor.clipping());
    CHECK(editor.clipping()->white == 0.0);
    CHECK_FALSE(editor.has_targets());
    CHECK(editor.plot()->handles().empty());
    const auto verify = [&] {
        const auto expected = starbench::balanced_stretch_curve(
            starbench::measure_balanced_stretch(*image), fixture.form.parameters());
        const auto samples = editor.plot()->curve_samples();
        REQUIRE_FALSE(samples.empty());
        const auto [x, y] = samples[samples.size() / 2];
        CHECK(y == expected.values(std::span(&x, 1)).front());
    };
    verify();
    fixture.box("target_median")->setValue(0.32);
    CHECK_FALSE(editor.histogram_pending());
    verify();
    auto empty = std::make_shared<Image>(17, 3, 1);
    fixture.form.set_target_image(empty);
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    CHECK_FALSE(editor.clipping());
    CHECK_FALSE(editor.result_plot()->has_counts());
    CHECK(editor.plot()->curve_samples().empty());
    // A sky at white: refused as an image, left as it is below an adjustment layer.
    auto bright = std::make_shared<Image>(17, 3, 1);
    std::ranges::fill(bright->samples(), 1.5F);
    const auto* label =
        fixture.form.findChild<starbench::app::SteadyText*>(QStringLiteral("clipping"));
    REQUIRE(label != nullptr);
    fixture.form.set_target_image(bright);
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    CHECK(label->plain_text() == QStringLiteral("Cannot measure the sky. Check the image range."));
    fixture.form.set_target_image(bright, true);
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    CHECK(label->plain_text() ==
          QStringLiteral("The sky is at or above white, so the image stays as it is."));
    CHECK_FALSE(editor.clipping());
    CHECK(editor.plot()->curve_samples().empty());
    fixture.form.set_target_image(image, true);
    REQUIRE(wait_until([&] { return !editor.histogram_pending(); }));
    CHECK(editor.clipping());
    verify();
    fixture.form.set_target_image(image);
    fixture.form.set_target_image(nullptr);
    CHECK_FALSE(editor.clipping());
    CHECK(editor.plot()->curve_samples().empty());
}
