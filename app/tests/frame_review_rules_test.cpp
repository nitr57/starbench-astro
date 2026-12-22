// SPDX-License-Identifier: GPL-3.0-or-later

// The rules and plots of Frame Review: each kind of limit with its statistics and the amount a
// dragged limit gives; rules that add up with the frames each rejects alone and only; frames
// without a value left alone; statistics per filter; marks by hand against the rules both ways
// and dropped; the reasons in the list; Leave Out, Add Kept and Move Rejected Files on marks by
// hand and by rule together, on what arrived just before, on marks and a subfolder changed
// before the answer, and after a move; weight rules on the weights the list shows; a limit line
// dragged and a point clicked in the plots, what the pointer reads, and the menu while the plots
// change; the plots by time with the pause between nights; the numbers of the header; the
// numbers kept on disk between runs, damaged, merged with another run's and measured anew;
// several frames measured at once, those in view first, a frame of unknown size alone and the
// memory of a run stopped; the choices in the settings; 3000 frames within a bound of time; the
// window on a small screen; German.

#include "app_test_support.h"
#include "file_targets.h"
#include "frame_review_frames.h"
#include "frame_review_plot.h"
#include "frame_review_rules.h"
#include "frame_review_rules_panel.h"
#include "frame_review_window.h"
#include "log.h"
#include "steady_text.h"

#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLockFile>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QSplitter>
#include <QThread>
#include <QTimer>
#include <QTranslator>
#include <QTreeView>
#include <QTreeWidget>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using starbench::Image;
using starbench::app::FrameReviewWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
namespace review = starbench::app::review;
using review::LimitKind;
using review::Measure;
using review::Rule;
using review::Side;

namespace {

const double nan_value = std::numeric_limits<double>::quiet_NaN();

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

int number_of(const QString& path) {
    const QString stem = QFileInfo(path).completeBaseName();
    return stem.mid(stem.lastIndexOf(QLatin1Char('_')) + 1).toInt();
}

/// Frames frame_0.fits ... of a level, filters L and Ha in turn, taken a minute apart on the night
/// given and a night later from night_break on.
QStringList write_frames(const std::filesystem::path& folder, int count, int night_break = -1) {
    std::filesystem::create_directories(folder);
    QStringList paths;
    for (int k = 0; k < count; ++k) {
        Image image(32, 24, 1);
        for (std::size_t y = 0; y < 24; ++y) {
            for (std::size_t x = 0; x < 32; ++x) {
                image.at(x, y) = 0.1F + 0.001F * static_cast<float>((x * 7 + y * 3) % 5);
            }
        }
        image.metadata().keywords.push_back({"EXPTIME", 60.0, ""});
        image.metadata().keywords.push_back({"FILTER", std::string(k % 2 == 0 ? "L" : "Ha"), ""});
        const bool second_night = night_break >= 0 && k >= night_break;
        const int minute = k % 50;
        image.metadata().keywords.push_back(
            {"DATE-OBS",
             std::string(second_night ? "2026-09-15T" : "2026-09-14T") +
                 (minute < 10 ? "21:0" : "21:") + std::to_string(minute) + ":00",
             ""});
        const auto path = folder / ("frame_" + std::to_string(k) + ".fits");
        starbench::save_image(image, path);
        paths << text_of(path);
    }
    return paths;
}

/// Numbers by the frame's number: FWHM 2 + k / 10 except frames 3 and 7 (6 px), weight 1.
FrameReviewWindow::Measurement fake_measurement(std::shared_ptr<std::atomic<int>> calls = {}) {
    return [calls](const QString& path, const std::atomic<bool>&) {
        if (calls) {
            ++*calls;
        }
        const int k = number_of(path);
        review::FrameNumbers numbers;
        numbers.stars = static_cast<std::size_t>(200 - k);
        numbers.used = numbers.stars;
        numbers.fwhm = k == 3 || k == 7 ? 6.0 : 2.0 + 0.1 * k;
        numbers.eccentricity = 0.3 + 0.01 * k;
        numbers.background = 0.1;
        numbers.noise = 0.01;
        numbers.weight = 1.0;
        const QFileInfo file(path);
        numbers.size = file.size();
        numbers.modified = file.lastModified().toMSecsSinceEpoch();
        return numbers;
    };
}

/// Whether the headers of every frame are read.
bool headers_read(const FrameReviewWindow& window) {
    for (int k = 0; k < window.count(); ++k) {
        if (!window.frame(k).facts) {
            return false;
        }
    }
    return true;
}

void fresh_session() {
    review::forget_marks();
    review::forget_numbers();
}

/// Opens the frames and measures them with the fake measurement.
void open_measured(FrameReviewWindow& window, const QStringList& paths) {
    window.set_measurement(fake_measurement());
    window.set_frames(paths);
    REQUIRE(wait_until(
        [&] { return window.frame(static_cast<int>(paths.size()) - 1).facts.has_value(); }));
    window.measure();
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    window.flush();
}

Rule rule_of(Measure measure, Side side, LimitKind kind, double amount) {
    Rule rule;
    rule.measure = measure;
    rule.side = side;
    rule.kind = kind;
    rule.amount = amount;
    return rule;
}

void mouse(QWidget* widget, QEvent::Type type, QPointF place, Qt::MouseButton button,
           Qt::MouseButtons buttons) {
    QMouseEvent event(type, place, widget->mapToGlobal(place), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &event);
}

} // namespace

TEST_CASE("Frame Review rules: each kind of limit, its statistics and dragging",
          "[frame_review][frame_review_rules]") {
    const std::vector<double> values{1.0, 2.0, 3.0, 4.0, 100.0, nan_value};
    const review::Statistics statistics = review::statistics_of(values);
    CHECK(statistics.count == 5);
    CHECK(statistics.median == 3.0);
    // The deviations 2, 1, 0, 1, 97: their median 1.
    CHECK(statistics.sigma == Catch::Approx(1.4826));
    std::vector<double> sorted{1.0, 2.0, 3.0, 4.0, 100.0};

    const Rule value = rule_of(Measure::fwhm, Side::above, LimitKind::value, 3.5);
    CHECK(review::limit_of(value, statistics, sorted) == 3.5);
    CHECK(review::beyond(value, 4.0, 3.5));
    CHECK_FALSE(review::beyond(value, 3.5, 3.5));
    CHECK_FALSE(review::beyond(value, nan_value, 3.5));
    const Rule factor = rule_of(Measure::stars, Side::below, LimitKind::factor, 0.6);
    CHECK(review::limit_of(factor, statistics, sorted) == Catch::Approx(1.8));
    CHECK(review::beyond(factor, 1.0, 1.8));
    const Rule sigmas = rule_of(Measure::noise, Side::above, LimitKind::sigmas, 2.0);
    CHECK(review::limit_of(sigmas, statistics, sorted) == Catch::Approx(3.0 + 2.0 * 1.4826));
    const Rule sigmas_below = rule_of(Measure::noise, Side::below, LimitKind::sigmas, 1.0);
    CHECK(review::limit_of(sigmas_below, statistics, sorted) == Catch::Approx(3.0 - 1.4826));
    // The worst 40 % of five: two frames, those above 3 (or below 3).
    const Rule worst = rule_of(Measure::fwhm, Side::above, LimitKind::worst, 40.0);
    CHECK(review::limit_of(worst, statistics, sorted) == 3.0);
    const Rule worst_below = rule_of(Measure::weight, Side::below, LimitKind::worst, 40.0);
    CHECK(review::limit_of(worst_below, statistics, sorted) == 3.0);
    // Below one frame's share nothing is rejected.
    const double none = review::limit_of(
        rule_of(Measure::fwhm, Side::above, LimitKind::worst, 10.0), statistics, sorted);
    CHECK_FALSE(review::beyond(worst, 100.0, none));
    // No values: no limit, nothing rejected.
    CHECK(std::isnan(review::limit_of(factor, review::statistics_of({}), {})));

    // The amount whose limit lies at a value: what dragging a line gives.
    CHECK(review::amount_at(value, 4.2, statistics, sorted) == 4.2);
    CHECK(review::amount_at(factor, 1.5, statistics, sorted) == Catch::Approx(0.5));
    CHECK(review::amount_at(sigmas, 3.0 + 1.4826 * 3.0, statistics, sorted) == Catch::Approx(3.0));
    CHECK(review::amount_at(sigmas_below, 3.0 - 1.4826 * 0.5, statistics, sorted) ==
          Catch::Approx(0.5));
    CHECK(review::amount_at(worst, 3.5, statistics, sorted) == Catch::Approx(40.0));
    CHECK(review::amount_at(worst_below, 2.5, statistics, sorted) == Catch::Approx(40.0));
    // Within the kind's range.
    CHECK(review::amount_at(sigmas, 1e9, statistics, sorted) == 10.0);
    // The worst share dragged between two values keeps the frames beyond, whatever the count:
    // a share of 100 / n per cent and back is one frame.
    for (const std::size_t n :
         {std::size_t{3}, std::size_t{49}, std::size_t{97}, std::size_t{998}}) {
        CAPTURE(n);
        std::vector<double> ranks(n);
        for (std::size_t k = 0; k < n; ++k) {
            ranks[k] = static_cast<double>(k + 1);
        }
        const review::Statistics spread = review::statistics_of(ranks);
        const auto top = static_cast<double>(n);
        for (const std::size_t frames : {std::size_t{1}, std::size_t{2}}) {
            CAPTURE(frames);
            Rule high = rule_of(Measure::fwhm, Side::above, LimitKind::worst, 0.0);
            high.amount =
                review::amount_at(high, top - static_cast<double>(frames) + 0.5, spread, ranks);
            const double above = review::limit_of(high, spread, ranks);
            CHECK(review::beyond(high, top - static_cast<double>(frames) + 1.0, above));
            CHECK_FALSE(review::beyond(high, top - static_cast<double>(frames), above));
            Rule low = rule_of(Measure::weight, Side::below, LimitKind::worst, 0.0);
            low.amount = review::amount_at(low, static_cast<double>(frames) + 0.5, spread, ranks);
            const double below = review::limit_of(low, spread, ranks);
            CHECK(review::beyond(low, static_cast<double>(frames), below));
            CHECK_FALSE(review::beyond(low, static_cast<double>(frames) + 1.0, below));
        }
    }

    // Kept as text and back; text that is no rule makes none.
    for (const Rule& rule : {value, factor, sigmas, sigmas_below, worst, worst_below}) {
        CAPTURE(review::rule_key(rule).toStdString());
        const auto back = review::rule_of_key(review::rule_key(rule));
        REQUIRE(back);
        CHECK(*back == rule);
    }
    Rule off = value;
    off.on = false;
    CHECK(review::rule_key(off) == QStringLiteral("fwhm above value 3.5 off"));
    CHECK(*review::rule_of_key(review::rule_key(off)) == off);
    for (const char* bad :
         {"", "fwhm above value", "size above value 3 on", "fwhm over value 3 on",
          "fwhm above some 3 on", "fwhm above value x on", "fwhm above value 3 maybe"}) {
        CAPTURE(bad);
        CHECK_FALSE(review::rule_of_key(QString::fromLatin1(bad)));
    }
    CHECK(review::rule_text(value) == QStringLiteral("FWHM above 3.5 px"));
    CHECK(review::rule_text(factor) == QStringLiteral("Stars below 0.6 × the median"));
    CHECK(review::rule_text(sigmas) == QStringLiteral("Noise above the median + 2 σ"));
}

TEST_CASE("Frame Review rules add up, leave frames without values alone and go per filter",
          "[frame_review][frame_review_rules]") {
    // Six frames, filters L and Ha in turn; frame 5 not measured.
    review::MeasureTable table;
    for (auto& values : table) {
        values.assign(6, nan_value);
    }
    table[static_cast<std::size_t>(Measure::fwhm)] = {2.0, 2.2, 5.0, 2.1, 2.0, nan_value};
    table[static_cast<std::size_t>(Measure::stars)] = {100, 40, 90, 95, 30, nan_value};
    const QStringList filters{QStringLiteral("L"),  QStringLiteral("Ha"), QStringLiteral("L"),
                              QStringLiteral("Ha"), QStringLiteral("L"),  QStringLiteral("Ha")};
    const review::Grouping all = review::group_frames(filters, false);
    CHECK(all.count() == 1);
    const std::vector<Rule> rules{rule_of(Measure::fwhm, Side::above, LimitKind::value, 3.0),
                                  rule_of(Measure::stars, Side::below, LimitKind::value, 50.0)};
    const review::RuleOutcome outcome = review::apply_rules(rules, table, all);
    CHECK(outcome.rejecting == std::vector<std::uint32_t>{0, 2, 1, 0, 2, 0});
    CHECK(outcome.rejects == std::vector<int>{1, 2});
    CHECK(outcome.only == std::vector<int>{1, 2});
    CHECK(outcome.total == 3);
    // Two rules on one frame: each counts it, neither alone.
    const std::vector<Rule> both{rules[1],
                                 rule_of(Measure::stars, Side::below, LimitKind::value, 45.0)};
    const review::RuleOutcome overlap = review::apply_rules(both, table, all);
    CHECK(overlap.rejects == std::vector<int>{2, 2});
    CHECK(overlap.only == std::vector<int>{0, 0});
    CHECK(overlap.total == 2);
    // A rule that is off rejects nothing, but has its limit.
    std::vector<Rule> switched = rules;
    switched[0].on = false;
    const review::RuleOutcome off = review::apply_rules(switched, table, all);
    CHECK(off.rejects[0] == 0);
    CHECK(off.limits[0] == std::vector<double>{3.0});
    CHECK(off.total == 2);

    // Per filter: stars below 0.6 of the median of each filter. Over all, the median is 90 and
    // the limit 54 (frames 1 and 4); per filter L (100, 90, 30: median 90, limit 54) rejects
    // frame 4, Ha (40, 95: median 67.5, limit 40.5) frame 1.
    const Rule share = rule_of(Measure::stars, Side::below, LimitKind::factor, 0.6);
    const review::RuleOutcome whole = review::apply_rules({share}, table, all);
    CHECK(whole.limits[0][0] == Catch::Approx(54.0));
    CHECK(whole.total == 2);
    const review::Grouping per_filter = review::group_frames(filters, true);
    REQUIRE(per_filter.count() == 2);
    CHECK(per_filter.names == QStringList{QStringLiteral("L"), QStringLiteral("Ha")});
    CHECK(per_filter.group_of == std::vector<int>{0, 1, 0, 1, 0, 1});
    const review::RuleOutcome grouped = review::apply_rules({share}, table, per_filter);
    CHECK(grouped.limits[0][0] == Catch::Approx(54.0));
    CHECK(grouped.limits[0][1] == Catch::Approx(40.5));
    CHECK(grouped.rejecting == std::vector<std::uint32_t>{0, 1, 0, 0, 1, 0});
    const auto statistics =
        review::group_statistics(table[static_cast<std::size_t>(Measure::stars)], per_filter);
    REQUIRE(statistics.size() == 2);
    CHECK(statistics[0].median == 90.0);
    CHECK(statistics[1].median == 67.5);
    CHECK(statistics[1].count == 2);
    // Combined with the hand.
    CHECK(review::combined_rejection(review::HandMark::none, 1));
    CHECK_FALSE(review::combined_rejection(review::HandMark::kept, 1));
    CHECK(review::combined_rejection(review::HandMark::rejected, 0));
    CHECK_FALSE(review::combined_rejection(review::HandMark::none, 0));
}

TEST_CASE("Frame Review: marks by hand and by rule, their reasons, and what acts on them",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_rule_marks"));
    const QStringList paths = write_frames(settings.directory, 8);
    FrameReviewWindow window(&settings.store);
    // Rules before anything is measured reject nothing, and say what is not measured.
    window.set_measurement(fake_measurement());
    window.set_frames(paths);
    window.set_rules({rule_of(Measure::fwhm, Side::above, LimitKind::value, 3.0)});
    CHECK(window.kept_count() == 8);
    CHECK(window.unmeasured_count() == 8);
    CHECK(
        window.rules_panel()->total_line()->text().contains(QStringLiteral("8 not measured yet")));
    REQUIRE(wait_until([&] { return window.frame(7).facts.has_value(); }));
    window.measure();
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    window.flush();
    CHECK(window.unmeasured_count() == 0);
    // Frames 3 and 7 have FWHM 6.
    CHECK(window.kept_count() == 6);
    CHECK(window.frame(3).rejected);
    CHECK(window.frame(3).hand == review::HandMark::none);
    CHECK(window.frame(3).rules == 1U);
    CHECK(window.count_label()->text() == QStringLiteral("6 of 8 kept"));
    CHECK(window.rules_panel()->total_line()->text().startsWith(
        QStringLiteral("The rules reject 2 of 8 frame(s).")));
    CHECK(window.rules_panel()->list()->topLevelItem(0)->text(1) == QStringLiteral("2"));
    // The reason in the list and its tip.
    auto& model = window.model();
    CHECK(model.data(model.index(3, review::kept_column), Qt::DisplayRole).toString() ==
          QStringLiteral("FWHM 6.00 > 3"));
    CHECK(model.data(model.index(3, review::kept_column), Qt::ToolTipRole)
              .toString()
              .contains(QStringLiteral("FWHM above 3 px: 6.00, the limit 3")));
    CHECK(model.data(model.index(3, review::kept_column), Qt::CheckStateRole).toInt() ==
          Qt::Unchecked);
    CHECK(model.data(model.index(2, review::kept_column), Qt::DisplayRole).toString().isEmpty());

    // Kept by hand against the rule: it stays kept when the rules change.
    window.model().setData(window.model().index(3, review::kept_column), Qt::Checked,
                           Qt::CheckStateRole);
    CHECK_FALSE(window.frame(3).rejected);
    CHECK(window.frame(3).hand == review::HandMark::kept);
    CHECK(model.data(model.index(3, review::kept_column), Qt::DisplayRole).toString() ==
          QStringLiteral("kept by hand"));
    window.set_rules({rule_of(Measure::fwhm, Side::above, LimitKind::value, 2.5)});
    CHECK_FALSE(window.frame(3).rejected);
    CHECK(window.frame(7).rejected);
    // Rejected by hand: it stays rejected without any rule.
    window.set_rejected(0, true);
    CHECK(window.frame(0).hand == review::HandMark::rejected);
    CHECK(model.data(model.index(0, review::kept_column), Qt::DisplayRole).toString() ==
          QStringLiteral("by hand"));
    window.set_rules({});
    CHECK(window.frame(0).rejected);
    CHECK_FALSE(window.frame(7).rejected);
    CHECK(window.kept_count() == 7);
    // A frame kept that no rule rejects has no mark by hand.
    window.set_rules({rule_of(Measure::fwhm, Side::above, LimitKind::value, 3.0)});
    window.set_rejected(5, true);
    window.set_rejected(5, false);
    CHECK(window.frame(5).hand == review::HandMark::none);

    // What acts on marks takes both: frame 0 by hand, frame 7 by the rule (3 is kept by hand).
    CHECK(window.rejected_files() == QStringList{paths[0], paths[7]});
    QStringList kept = paths;
    kept.removeAt(7);
    kept.removeAt(0);
    CHECK(window.kept_files() == kept);
    // Add Kept into a window of frames.
    QStringList added;
    const QString identifier = QStringLiteral("frame_review_rules_target");
    {
        QWidget target;
        starbench::app::FileTargets::instance().add_target(
            &target, identifier, QStringLiteral("Target"),
            [&added](const QStringList& files) { added = files; });
        CHECK(window.add_kept_to(identifier) == 6);
        CHECK(added == kept);
    }
    // Move Rejected Files asks for the two.
    REQUIRE(window.ask_move());
    CHECK(window.message()->text().startsWith(QStringLiteral("Move 2 rejected file(s)")));
    window.cancel_move();
    // Marks by hand are kept for the session with the files; rule marks come from the rules.
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return window.frame(7).numbers.has_value(); }));
    window.flush();
    CHECK(window.frame(0).hand == review::HandMark::rejected);
    CHECK(window.frame(3).hand == review::HandMark::kept);
    CHECK(window.rejected_files() == QStringList{paths[0], paths[7]});

    // Drop Hand Marks: the rules alone.
    window.rules_panel()->drop_button()->click();
    CHECK(window.frame(0).hand == review::HandMark::none);
    CHECK_FALSE(window.frame(0).rejected);
    CHECK(window.frame(3).rejected);
    CHECK(window.rejected_files() == QStringList{paths[3], paths[7]});
    CHECK(review::hand_mark(paths[0]) == review::HandMark::none);
    // The plots' menu rejects by hand every frame beyond, also those the rule rejects (3 and 7),
    // so that they stay rejected without the rule; X keeps by hand a frame the rules reject.
    CHECK(window.reject_beyond(review::fwhm_column, 2.45, true) == 4);
    for (const int k : {3, 5, 6, 7}) {
        CAPTURE(k);
        CHECK(window.frame(k).hand == review::HandMark::rejected);
    }
    window.show_frame(3);
    window.toggle_mark();
    CHECK(window.frame(3).hand == review::HandMark::kept);
    CHECK_FALSE(window.frame(3).rejected);
    window.set_rules({});
    CHECK(window.rejected_files() == QStringList{paths[5], paths[6], paths[7]});
}

TEST_CASE("Frame Review: the rules panel edits, adds and removes rules",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_rules_panel"));
    const QStringList paths = write_frames(settings.directory, 8);
    FrameReviewWindow window(&settings.store);
    open_measured(window, paths);
    starbench::app::FrameReviewRulesPanel& panel = *window.rules_panel();
    // A new rule as the editor shows it: FWHM above the median + 2 sigma.
    CHECK(panel.measure_box()->currentText() == QStringLiteral("FWHM"));
    CHECK(panel.kind_box()->currentIndex() == 2);
    panel.add_button()->click();
    REQUIRE(window.rules().size() == 1);
    CHECK(window.rules()[0] == review::default_rule(Measure::fwhm));
    CHECK(panel.chosen() == 0);
    // The FWHM of the eight: 2.0 2.1 2.2 6 2.4 2.5 2.6 6: median 2.45, sigma 0.2224.
    CHECK(window.kept_count() == 6);
    // Edited in place: the amount, then the kind with the limit kept where it was.
    panel.amount_box()->setValue(8.0);
    CHECK(window.rules()[0].amount == 8.0);
    CHECK(window.kept_count() == 8);
    panel.amount_box()->setValue(2.0);
    const double limit = window.rule_outcome().limits[0][0];
    panel.kind_box()->setCurrentIndex(0);
    CHECK(window.rules()[0].kind == LimitKind::value);
    CHECK(window.rules()[0].amount == Catch::Approx(limit).margin(1e-3));
    CHECK(window.kept_count() == 6);
    // To a kind of a narrower range: the limit is converted before the range is narrowed.
    // Stars 200 - k: their median 196.5, a factor 1 of it.
    window.set_rules({rule_of(Measure::stars, Side::below, LimitKind::value, 196.5)});
    panel.choose(0);
    REQUIRE(panel.amount_box()->value() == 196.5);
    panel.kind_box()->setCurrentIndex(1);
    REQUIRE(window.rules().size() == 1);
    CHECK(window.rules()[0].kind == LimitKind::factor);
    CHECK(window.rules()[0].amount == Catch::Approx(1.0));
    CHECK(window.rule_outcome().limits[0][0] == Catch::Approx(196.5));
    CHECK(panel.amount_box()->value() == Catch::Approx(1.0));
    window.set_rules({review::default_rule(Measure::fwhm)});
    panel.choose(0);
    panel.amount_box()->setValue(2.0);
    panel.kind_box()->setCurrentIndex(0);
    // Switched off by its box.
    panel.list()->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
    CHECK_FALSE(window.rules()[0].on);
    CHECK(window.kept_count() == 8);
    CHECK(panel.list()->topLevelItem(0)->text(1).isEmpty());
    panel.list()->topLevelItem(0)->setCheckState(0, Qt::Checked);
    // A second rule, then Remove and Clear Rules.
    panel.measure_box()->setCurrentIndex(
        panel.measure_box()->findData(static_cast<int>(Measure::eccentricity)));
    CHECK(window.rules()[0].measure == Measure::eccentricity);
    panel.measure_box()->setCurrentIndex(
        panel.measure_box()->findData(static_cast<int>(Measure::fwhm)));
    panel.choose(-1);
    panel.measure_box()->setCurrentIndex(
        panel.measure_box()->findData(static_cast<int>(Measure::stars)));
    panel.side_box()->setCurrentIndex(1);
    panel.kind_box()->setCurrentIndex(0);
    panel.amount_box()->setValue(194.5);
    CHECK(window.rules().size() == 1);
    panel.add_button()->click();
    REQUIRE(window.rules().size() == 2);
    // Stars 200 - k: frames 6 and 7 have fewer than 194.5.
    CHECK(window.rule_outcome().rejects[1] == 2);
    CHECK(window.rule_outcome().only[1] == 1);
    CHECK(window.rule_outcome().total == 3);
    panel.remove_button()->click();
    CHECK(window.rules().size() == 1);
    panel.clear_button()->click();
    CHECK(window.rules().empty());
    CHECK(window.kept_count() == 8);
    CHECK(panel.total_line()->text().startsWith(QStringLiteral("No rule")));
}

TEST_CASE("Frame Review: the plots, a limit dragged and a frame clicked",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_plots"));
    const QStringList paths = write_frames(settings.directory, 8, 5);
    FrameReviewWindow window(&settings.store);
    window.resize(1300, 900);
    window.show();
    open_measured(window, paths);
    window.set_rules({rule_of(Measure::fwhm, Side::above, LimitKind::value, 4.0)});
    window.set_plotted_measures({Measure::fwhm, Measure::stars});
    // Room for the plots.
    window.numbers_split()->setSizes({300, 500});
    QApplication::processEvents();
    starbench::app::FrameReviewPlot& plot = *window.plot();
    const starbench::app::PlotData& data = plot.data();
    REQUIRE(data.strips.size() == 2);
    CHECK(data.strips[1].measure == Measure::stars);
    REQUIRE(data.strips[0].limits.size() == 1);
    CHECK(data.strips[0].limits[0].per_group == std::vector<double>{4.0});
    CHECK(data.strips[0].statistics[0].median == Catch::Approx(2.45));
    CHECK(data.strips[1].limits.empty());
    CHECK(data.marks[3] == starbench::app::PlotMark::rule);
    CHECK(data.marks[0] == starbench::app::PlotMark::kept);
    CHECK(data.reasons[3] == QStringLiteral("FWHM 6.00 > 4"));

    // A click on a point shows that frame.
    const QPointF fifth = plot.place_of(1, 5);
    mouse(&plot, QEvent::MouseButtonPress, fifth, Qt::LeftButton, Qt::LeftButton);
    mouse(&plot, QEvent::MouseButtonRelease, fifth, Qt::LeftButton, Qt::NoButton);
    CHECK(window.current() == 5);
    CHECK(plot.data().current == 5);
    // The pointer reads the frame and its value.
    const QPointF third = plot.place_of(0, 3);
    mouse(&plot, QEvent::MouseMove, third, Qt::NoButton, Qt::NoButton);
    CHECK(plot.hover_text().startsWith(QStringLiteral("frame_3.fits · FWHM 6.00 px")));
    CHECK(plot.hover_text().contains(QStringLiteral("FWHM 6.00 > 4")));

    // The limit dragged from 4 down to about 2.35: the rule follows and rejects more frames.
    const double from = plot.height_of(0, 4.0);
    const double x = plot.place_of(0, 1).x();
    mouse(&plot, QEvent::MouseButtonPress, QPointF(x, from), Qt::LeftButton, Qt::LeftButton);
    CHECK(plot.dragged_rule() == 0);
    const double to = plot.height_of(0, 2.35);
    mouse(&plot, QEvent::MouseMove, QPointF(x, to), Qt::NoButton, Qt::LeftButton);
    mouse(&plot, QEvent::MouseButtonRelease, QPointF(x, to), Qt::LeftButton, Qt::NoButton);
    CHECK(plot.dragged_rule() == -1);
    CHECK(window.rules()[0].amount == Catch::Approx(2.35).margin(0.05));
    // FWHM 2.4 2.5 2.6 and the two of 6 lie above.
    CHECK(window.kept_count() == 3);
    CHECK(window.rules_panel()->chosen() == 0);
    CHECK(plot.data().strips[0].limits[0].chosen);
    // The frame shown stays where it was; a click elsewhere did not move it.
    CHECK(window.current() == 5);

    // By time: the second night apart, its date below the strips.
    window.set_plot_by_time(true);
    const starbench::app::PlotData& timed = plot.data();
    CHECK(timed.by_time);
    REQUIRE(timed.gaps.size() == 1);
    CHECK(timed.gap_dates == QStringList{QStringLiteral("2026-09-15")});
    CHECK(timed.first_date == QStringLiteral("2026-09-14"));
    CHECK(timed.places[4] < timed.gaps[0]);
    CHECK(timed.places[5] > timed.gaps[0]);
    // A minute between frames, the gap a fortieth of the time without pauses.
    CHECK(timed.places[1] - timed.places[0] == Catch::Approx(1.0 / 60.0));
    // Per filter: groups in the plots and the limits per group.
    window.set_rules({rule_of(Measure::stars, Side::below, LimitKind::factor, 0.99)});
    window.set_per_filter(true);
    CHECK(window.grouping().count() == 2);
    CHECK(plot.data().group_names == QStringList{QStringLiteral("L"), QStringLiteral("Ha")});
    CHECK(plot.data().strips[0].statistics.size() == 2);
    // L: stars 200 198 196 194 (median 197), Ha: 199 197 195 193 (median 196).
    CHECK(window.rule_outcome().limits[0][0] == Catch::Approx(0.99 * 197.0));
    CHECK(window.rule_outcome().limits[0][1] == Catch::Approx(0.99 * 196.0));
    // The picture paints without trouble.
    CHECK_FALSE(plot.grab().isNull());
    window.set_plot_by_time(false);
    window.set_per_filter(false);
}

TEST_CASE("Frame Review: the numbers of the header", "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_header_numbers"));
    Image image(32, 24, 1);
    image.metadata().keywords.push_back({"CENTALT", 30.0, ""});
    image.metadata().keywords.push_back({"FOCTEMP", 4.5, ""});
    starbench::PsfSignal signal;
    starbench::PsfSignalChannel channel;
    channel.flux = 2000.0;
    channel.mean_flux = 40.0;
    channel.background = 0.001;
    channel.stars = 300;
    signal.channels.push_back(channel);
    for (const auto& keyword : starbench::psf_signal_keywords(signal)) {
        image.metadata().keywords.push_back(keyword);
    }
    image.metadata().keywords.push_back({"NOISE00", 0.002, ""});
    const auto path = settings.directory / "calibrated_1.fits";
    std::filesystem::create_directories(settings.directory);
    starbench::save_image(image, path);
    const review::FrameFacts facts = review::read_facts(text_of(path));
    // Pickering's airmass at 30 degrees.
    CHECK(facts.airmass == Catch::Approx(1.9927).epsilon(1e-3));
    CHECK(facts.focus_temperature == 4.5);
    REQUIRE(facts.psf_signal.size() == 1);
    const auto [weight, snr] = review::psf_figures(facts, nullptr);
    CHECK(weight == Catch::Approx(starbench::psf_signal_weight(channel, 0.002)));
    CHECK(snr == Catch::Approx(starbench::psf_snr(channel, 0.002)));
    // Without NOISE00 the noise measured stands in for a frame of one channel.
    review::FrameFacts without = facts;
    without.noise = {nan_value};
    review::FrameNumbers numbers;
    numbers.noise = 0.004;
    CHECK(std::isnan(review::psf_figures(without, nullptr).first));
    CHECK(review::psf_figures(without, &numbers).first ==
          Catch::Approx(starbench::psf_signal_weight(channel, 0.004)));
    // AIRMASS where the header has it; none without.
    Image plain(32, 24, 1);
    plain.metadata().keywords.push_back({"AIRMASS", 1.25, ""});
    starbench::save_image(plain, settings.directory / "plain_2.fits");
    const review::FrameFacts given =
        review::read_facts(text_of(settings.directory / "plain_2.fits"));
    CHECK(given.airmass == 1.25);
    CHECK(std::isnan(given.focus_temperature));
    CHECK(given.psf_signal.empty());
    // In the list and for the rules.
    FrameReviewWindow window(nullptr);
    window.set_frames({text_of(path), text_of(settings.directory / "plain_2.fits")});
    REQUIRE(wait_until([&] { return window.frame(1).facts.has_value(); }));
    window.flush();
    CHECK(window.model().value(0, Measure::airmass) == Catch::Approx(1.9927).epsilon(1e-3));
    CHECK(window.model().value(0, Measure::psf_weight) == Catch::Approx(weight));
    CHECK(std::isnan(window.model().value(1, Measure::psf_weight)));
    window.set_rules({rule_of(Measure::airmass, Side::above, LimitKind::value, 1.5)});
    CHECK(window.frame(0).rejected);
    CHECK_FALSE(window.frame(1).rejected);
    CHECK(window.model()
              .headerData(review::psf_weight_column, Qt::Horizontal, Qt::DisplayRole)
              .toString() == QStringLiteral("PSF Weight"));
}

TEST_CASE("Frame Review keeps the numbers on disk between runs and measures anew",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_numbers_disk"));
    const QStringList paths = write_frames(settings.directory / "frames", 4);
    const QString file = text_of(settings.directory / "cache" / "numbers.json");
    review::set_numbers_file(file);
    auto calls = std::make_shared<std::atomic<int>>(0);
    {
        FrameReviewWindow window(nullptr);
        window.set_measurement(fake_measurement(calls));
        window.set_frames(paths);
        window.measure();
        REQUIRE(wait_until([&] { return !window.measuring(); }));
        CHECK(calls->load() == 4);
    }
    // The window wrote them; a new run reads them back.
    REQUIRE(QFileInfo::exists(file));
    review::set_numbers_file(file);
    {
        FrameReviewWindow window(nullptr);
        window.set_measurement(fake_measurement(calls));
        window.set_frames(paths);
        REQUIRE(wait_until([&] { return window.frame(2).numbers.has_value(); }));
        CHECK(window.frame(2).numbers->fwhm == Catch::Approx(2.2));
        window.measure();
        REQUIRE(wait_until([&] { return !window.measuring(); }));
        CHECK(calls->load() == 4);
        // Measure Anew measures every frame again.
        window.measure_anew_button()->click();
        REQUIRE(wait_until([&] { return !window.measuring(); }));
        CHECK(calls->load() == 8);
    }
    // A file changed is measured again; numbers of another version are not read.
    {
        QFile changed(paths[0]);
        REQUIRE(changed.open(QIODevice::Append));
        changed.write("        ");
    }
    review::set_numbers_file(file);
    const QFileInfo first(paths[0]);
    CHECK_FALSE(
        review::kept_numbers(paths[0], first.size(), first.lastModified().toMSecsSinceEpoch()));
    const QFileInfo second(paths[1]);
    CHECK(review::kept_numbers(paths[1], second.size(), second.lastModified().toMSecsSinceEpoch()));
    {
        QFile json(file);
        REQUIRE(json.open(QIODevice::ReadOnly));
        QByteArray text = json.readAll();
        json.close();
        text.replace("\"version\":" + QByteArray::number(review::numbers_version),
                     "\"version\":" + QByteArray::number(review::numbers_version - 1));
        REQUIRE(json.open(QIODevice::WriteOnly | QIODevice::Truncate));
        json.write(text);
    }
    review::set_numbers_file(file);
    CHECK_FALSE(
        review::kept_numbers(paths[1], second.size(), second.lastModified().toMSecsSinceEpoch()));
    // At most most_numbers_kept files, those used last.
    review::set_numbers_file(file);
    review::FrameNumbers numbers;
    for (std::size_t k = 0; k <= review::most_numbers_kept; ++k) {
        numbers.size = static_cast<std::int64_t>(k);
        review::keep_numbers(QStringLiteral("/kept/%1.fits").arg(k), numbers);
    }
    REQUIRE(review::save_numbers());
    review::set_numbers_file(file);
    CHECK_FALSE(review::kept_numbers(QStringLiteral("/kept/0.fits"), 0, 0));
    CHECK(review::kept_numbers(QStringLiteral("/kept/1.fits"), 1, 0));
    CHECK(review::kept_numbers(QStringLiteral("/kept/%1.fits").arg(review::most_numbers_kept),
                               static_cast<std::int64_t>(review::most_numbers_kept), 0));
    review::forget_numbers();
    CHECK(review::numbers_file().isEmpty());
}

TEST_CASE("Frame Review measures several frames at once, those in view first",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_parallel"));
    const QStringList paths = write_frames(settings.directory, 200);
    auto running = std::make_shared<std::atomic<int>>(0);
    auto most = std::make_shared<std::atomic<int>>(0);
    auto released = std::make_shared<std::atomic<bool>>(false);
    auto first = std::make_shared<std::atomic<int>>(-1);
    FrameReviewWindow window(nullptr);
    window.resize(1200, 800);
    window.show();
    window.set_measurement([=](const QString& path, const std::atomic<bool>& stop) {
        int expected = -1;
        first->compare_exchange_strong(expected, number_of(path));
        const int now = ++*running;
        int seen = most->load();
        while (now > seen && !most->compare_exchange_weak(seen, now)) {
        }
        while (!released->load() && !stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        --*running;
        review::FrameNumbers numbers;
        numbers.fwhm = 2.0;
        return numbers;
    });
    window.set_frames(paths);
    window.set_parallel_measurements(3);
    // Several at once only for frames whose size the header told.
    REQUIRE(wait_until([&] { return headers_read(window); }));
    // The rows in view at the end of the list.
    window.list()->scrollToBottom();
    QApplication::processEvents();
    // The viewport can end in blank space after the last row.
    const QRect visible = window.list()->viewport()->rect();
    const int first_in_view = window.list()->indexAt(QPoint(0, 1)).row();
    REQUIRE(first_in_view > 100);
    window.measure();
    REQUIRE(wait_until([&] { return running->load() == 3; }));
    CHECK(window.running_measurements() == 3);
    CHECK(first->load() >= first_in_view);
    const auto index = window.list()->model()->index(first->load(), 0);
    CHECK(visible.intersects(window.list()->visualRect(index)));
    released->store(true);
    REQUIRE(wait_until([&] { return !window.measuring(); }, std::chrono::seconds(60)));
    CHECK(most->load() == 3);
    CHECK(window.unmeasured_count() == 0);
}

TEST_CASE("Frame Review measures a frame of unknown size alone and holds the memory of a "
          "measurement until it has ended",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_memory"));
    auto running = std::make_shared<std::atomic<int>>(0);
    auto most = std::make_shared<std::atomic<int>>(0);
    auto released = std::make_shared<std::atomic<bool>>(false);
    // A measurement that ends only when released, whether stopped or not, as one inside a large
    // frame ends only some time after Stop.
    const FrameReviewWindow::Measurement slow = [=](const QString&, const std::atomic<bool>&) {
        const int now = ++*running;
        int seen = most->load();
        while (now > seen && !most->compare_exchange_weak(seen, now)) {
        }
        while (!released->load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        --*running;
        review::FrameNumbers numbers;
        numbers.fwhm = 2.0;
        return numbers;
    };
    {
        // Frames whose headers cannot tell their size: one at a time.
        QStringList paths;
        for (int k = 0; k < 6; ++k) {
            paths << QStringLiteral("/review/unknown/frame_%1.fits").arg(k);
        }
        FrameReviewWindow window(nullptr);
        window.set_measurement(slow);
        window.set_frames(paths);
        window.set_parallel_measurements(3);
        window.measure();
        CHECK(window.running_measurements() == 1);
        released->store(true);
        REQUIRE(wait_until([&] { return !window.measuring(); }));
        CHECK(most->load() == 1);
        CHECK(window.unmeasured_count() == 0);
    }
    // Measuring stopped and started again: the new run waits for the measurements of the run
    // stopped to end, so that no more than three measure at once.
    released->store(false);
    most->store(0);
    const QStringList paths = write_frames(settings.directory, 6);
    FrameReviewWindow window(nullptr);
    window.set_measurement(slow);
    window.set_frames(paths);
    window.set_parallel_measurements(3);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    REQUIRE(wait_until([&] { return running->load() == 3; }));
    window.stop_measuring();
    window.measure();
    CHECK(window.running_measurements() == 3);
    // Nothing more starts while the three stopped go on.
    CHECK_FALSE(wait_until([&] { return running->load() > 3; }, std::chrono::milliseconds(300)));
    released->store(true);
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    CHECK(most->load() == 3);
    CHECK(window.unmeasured_count() == 0);
}

TEST_CASE("Frame Review's weight rules take the weights relative to the best measured so far",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_weight_rule"));
    const QStringList paths = write_frames(settings.directory, 2);
    FrameReviewWindow window(&settings.store);
    window.set_rules({rule_of(Measure::weight, Side::below, LimitKind::value, 0.6)});
    window.set_parallel_measurements(1);
    // Frame 0 weighs 40, frame 1 100: frame 0 has 0.4 of the best.
    window.set_measurement([](const QString& path, const std::atomic<bool>&) {
        review::FrameNumbers numbers;
        numbers.stars = 100;
        numbers.used = 100;
        numbers.fwhm = 2.0;
        numbers.eccentricity = 0.3;
        numbers.background = 0.1;
        numbers.noise = 0.01;
        numbers.weight = number_of(path) == 0 ? 40.0 : 100.0;
        return numbers;
    });
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    window.flush();
    CHECK(window.model().relative_weight(0) == Catch::Approx(0.4));
    CHECK(window.frame(0).rejected);
    CHECK_FALSE(window.frame(1).rejected);
    REQUIRE(window.rule_outcome().rejects.size() == 1);
    CHECK(window.rule_outcome().rejects[0] == 1);
}

TEST_CASE("Frame Review's plot menu keeps the measure it was opened on when the plots change",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_plot_menu"));
    const QStringList paths = write_frames(settings.directory, 8);
    FrameReviewWindow window(&settings.store);
    window.resize(1300, 900);
    window.show();
    open_measured(window, paths);
    window.set_plotted_measures({Measure::fwhm, Measure::stars});
    window.numbers_split()->setSizes({300, 500});
    QApplication::processEvents();
    starbench::app::FrameReviewPlot& plot = *window.plot();
    std::vector<Measure> asked;
    QObject::connect(&plot, &starbench::app::FrameReviewPlot::reject_beyond, &plot,
                     [&asked](Measure measure, double, bool) { asked.push_back(measure); });
    // While the menu is open the plots get strips of other measures (numbers arrived, or the
    // measures plotted were changed), and the strips the menu was opened on are gone: memory of
    // their size is taken by others at once.
    std::vector<starbench::app::PlotStrip> others;
    bool answered = false;
    QTimer::singleShot(0, &plot, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            return;
        }
        window.set_plotted_measures({Measure::eccentricity, Measure::noise});
        starbench::app::PlotStrip other;
        other.measure = Measure::noise;
        others.assign(2, other);
        const QList<QAction*> actions = menu->actions();
        // Add Rule Above, Add Rule Below, the separator, Reject Frames Above by Hand.
        if (actions.size() < 4) {
            menu->close();
            return;
        }
        menu->setActiveAction(actions[3]);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(menu, &press);
        answered = true;
    });
    const QPoint place = plot.place_of(0, 3).toPoint();
    QContextMenuEvent event(QContextMenuEvent::Mouse, place, plot.mapToGlobal(place));
    QCoreApplication::sendEvent(&plot, &event);
    REQUIRE(answered);
    REQUIRE(asked.size() == 1);
    CHECK(asked[0] == Measure::fwhm);
}

TEST_CASE("Frame Review's file actions take the marks as they are when they act",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_file_actions"));
    const QStringList paths = write_frames(settings.directory, 6);
    // The FWHM of each frame; the measurement of a frame ends when the frame is let go.
    const std::array<double, 6> widths{2.0, 4.0, 10.0, 20.0, 30.0, 3.0};
    auto gates = std::make_shared<std::array<std::atomic<bool>, 6>>();
    for (auto& gate : *gates) {
        gate.store(false);
    }
    FrameReviewWindow window(&settings.store);
    window.set_measurement([gates, widths](const QString& path, const std::atomic<bool>& stop) {
        const auto k = static_cast<std::size_t>(number_of(path));
        while (!(*gates)[k].load() && !stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        review::FrameNumbers numbers;
        numbers.stars = 100;
        numbers.used = 100;
        numbers.fwhm = widths[k];
        numbers.eccentricity = 0.3;
        numbers.background = 0.1;
        numbers.noise = 0.01;
        numbers.weight = 1.0;
        return numbers;
    });
    QStringList left_out;
    QWidget owner;
    starbench::app::FrameReviewButtons::Hooks hooks;
    hooks.name = QStringLiteral("Integration");
    hooks.frames = [&paths] { return paths; };
    hooks.leave_out = [&left_out](const QStringList& rejected) {
        left_out = rejected;
        return static_cast<int>(rejected.size());
    };
    hooks.state = [] { return QString(); };
    hooks.keep = [] { return std::function<void()>([] {}); };
    hooks.message = [](const QString&) {};
    auto* buttons = new starbench::app::FrameReviewButtons(hooks, &owner);
    window.set_frames(paths, buttons);
    // FWHM above the median.
    window.set_rules({rule_of(Measure::fwhm, Side::above, LimitKind::factor, 1.0)});
    window.set_parallel_measurements(6);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    const auto let_go = [&](int k) {
        (*gates)[static_cast<std::size_t>(k)].store(true);
        REQUIRE(wait_until([&] { return window.frame(k).numbers.has_value(); }));
    };
    let_go(0);
    let_go(1);
    window.flush();
    // FWHM 2 and 4: the median 3, frame 1 rejected.
    CHECK(window.rejected_files() == QStringList{paths[1]});

    // Frame 2 (FWHM 10) arrives: the median 4, frame 1 kept and frame 2 rejected. Leave Out
    // acts on that, not on the marks shown before the list has caught up.
    let_go(2);
    REQUIRE(window.frame(1).rejected);
    CHECK(window.leave_out_in_list() == 1);
    CHECK(left_out == QStringList{paths[2]});
    CHECK_FALSE(window.frame(1).rejected);

    // Frame 3 (20): the median 7, frames 2 and 3 rejected. Add Kept leaves frame 3 out.
    let_go(3);
    REQUIRE_FALSE(window.frame(3).rejected);
    QStringList added;
    const QString identifier = QStringLiteral("frame_review_file_actions_target");
    QWidget target;
    starbench::app::FileTargets::instance().add_target(
        &target, identifier, QStringLiteral("Target"),
        [&added](const QStringList& files) { added = files; });
    CHECK(window.add_kept_to(identifier) == 4);
    CHECK(added == QStringList{paths[0], paths[1], paths[4], paths[5]});

    // Move asks for frames 2 and 3. Frame 4 (30) arrives before the answer: the median 10,
    // frames 3 and 4 rejected and frame 2 kept. The answer asks again rather than move frame 2.
    REQUIRE(window.ask_move());
    CHECK(window.message()->text().startsWith(QStringLiteral("Move 2 rejected file(s)")));
    let_go(4);
    window.confirm_move();
    CHECK_FALSE(window.moving());
    CHECK(window.asking());
    CHECK(window.message()->text().contains(QStringLiteral("Move 2 rejected file(s)")));
    window.confirm_move();
    REQUIRE(wait_until([&] { return !window.moving(); }));
    const std::filesystem::path rejected = settings.directory / "rejected";
    CHECK(std::filesystem::exists(rejected / "frame_3.fits"));
    CHECK(std::filesystem::exists(rejected / "frame_4.fits"));
    CHECK(std::filesystem::exists(settings.directory / "frame_2.fits"));
    CHECK_FALSE(std::filesystem::exists(rejected / "frame_2.fits"));

    // A frame rejected by hand, and kept by hand again before the answer: nothing moves.
    window.set_rejected(0, true);
    REQUIRE(window.ask_move());
    window.set_rejected(0, false);
    window.confirm_move();
    CHECK_FALSE(window.moving());
    CHECK_FALSE(window.asking());
    CHECK(std::filesystem::exists(settings.directory / "frame_0.fits"));
    // The subfolder changed after the question: asked again, then moved there.
    window.set_rejected(0, true);
    REQUIRE(window.ask_move());
    window.subfolder_field()->setText(QStringLiteral("cloudy"));
    window.confirm_move();
    CHECK_FALSE(window.moving());
    REQUIRE(window.asking());
    CHECK(window.message()->text().contains(QStringLiteral("“cloudy”")));
    window.confirm_move();
    REQUIRE(wait_until([&] { return !window.moving(); }));
    CHECK(std::filesystem::exists(settings.directory / "cloudy" / "frame_0.fits"));
    CHECK_FALSE(std::filesystem::exists(settings.directory / "rejected" / "frame_0.fits"));

    // Without the rule and the mark the frames moved are kept: Add Kept sends where they are now.
    window.set_rules({});
    window.set_rejected(0, false);
    added.clear();
    CHECK(window.add_kept_to(identifier) == 6);
    REQUIRE(added.size() == 6);
    for (const QString& file : added) {
        CAPTURE(file.toStdString());
        CHECK(QFileInfo::exists(file));
    }
    CHECK_FALSE(added.contains(paths[0]));
    CHECK_FALSE(added.contains(paths[3]));
    CHECK_FALSE(added.contains(paths[4]));
    let_go(5);
    REQUIRE(wait_until([&] { return !window.measuring(); }));
}

TEST_CASE("Frame Review's file actions wait while files are moved or moved back",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_moving_waits"));
    const QStringList paths = write_frames(settings.directory, 4);
    QStringList left_out;
    QWidget owner;
    starbench::app::FrameReviewButtons::Hooks hooks;
    hooks.name = QStringLiteral("Integration");
    hooks.frames = [&paths] { return paths; };
    hooks.leave_out = [&left_out](const QStringList& rejected) {
        left_out = rejected;
        return static_cast<int>(rejected.size());
    };
    hooks.state = [] { return QString(); };
    hooks.keep = [] { return std::function<void()>([] {}); };
    hooks.message = [](const QString&) {};
    auto* buttons = new starbench::app::FrameReviewButtons(hooks, &owner);
    QStringList added;
    const QString identifier = QStringLiteral("frame_review_moving_waits_target");
    QWidget target;
    starbench::app::FileTargets::instance().add_target(
        &target, identifier, QStringLiteral("Target"),
        [&added](const QStringList& files) { added = files; });
    FrameReviewWindow window(&settings.store);
    window.set_measurement(fake_measurement());
    window.set_frames(paths, buttons);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    window.flush();

    // Frame 0 rejected and moved; kept by hand again, and frame 1 rejected, while it moves: the
    // file actions wait until the move's results are applied, since the frame's path is the old
    // one until then.
    window.set_rejected(0, true);
    REQUIRE(window.ask_move());
    window.confirm_move();
    REQUIRE(window.moving());
    window.set_rejected(0, false);
    window.set_rejected(1, true);
    for (QPushButton* button : {window.leave_out_button(), window.add_kept_button(),
                                window.move_button(), window.move_back_button()}) {
        CAPTURE(button->text().toStdString());
        CHECK_FALSE(button->isEnabled());
    }
    CHECK(window.add_kept_to(identifier) == 0);
    CHECK(added.isEmpty());
    CHECK(window.leave_out_in_list() == 0);
    CHECK(left_out.isEmpty());
    CHECK_FALSE(window.ask_move());
    REQUIRE(wait_until([&] { return !window.moving(); }));
    CHECK(window.add_kept_button()->isEnabled());
    CHECK(window.add_kept_to(identifier) == 3);
    CHECK(added.contains(text_of(settings.directory / "rejected" / "frame_0.fits")));
    CHECK_FALSE(added.contains(paths[0]));

    // Moved back: the same.
    window.move_back();
    REQUIRE(window.moving());
    added.clear();
    CHECK_FALSE(window.add_kept_button()->isEnabled());
    CHECK_FALSE(window.leave_out_button()->isEnabled());
    CHECK(window.add_kept_to(identifier) == 0);
    CHECK(added.isEmpty());
    CHECK(window.leave_out_in_list() == 0);
    REQUIRE(wait_until([&] { return !window.moving(); }));
    CHECK(window.add_kept_to(identifier) == 3);
    CHECK(added.contains(paths[0]));
    CHECK(window.leave_out_in_list() == 1);
    CHECK(left_out == QStringList{paths[1]});
}

TEST_CASE("Frame Review's question of moving stays shown while frames are measured",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_question_stays"));
    const QStringList paths = write_frames(settings.directory, 4);
    auto gates = std::make_shared<std::array<std::atomic<bool>, 4>>();
    for (auto& gate : *gates) {
        gate.store(false);
    }
    FrameReviewWindow window(&settings.store);
    window.set_measurement([gates](const QString& path, const std::atomic<bool>& stop) {
        const auto k = static_cast<std::size_t>(number_of(path));
        while (!(*gates)[k].load() && !stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        review::FrameNumbers numbers;
        numbers.fwhm = 2.0;
        return numbers;
    });
    window.set_frames(paths);
    window.set_parallel_measurements(4);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    const auto let_go = [&](int k) {
        (*gates)[static_cast<std::size_t>(k)].store(true);
        REQUIRE(wait_until([&] { return window.frame(k).numbers.has_value(); }));
    };
    window.set_rejected(0, true);
    window.set_rejected(1, true);
    REQUIRE(window.ask_move());
    const QString question = window.message()->text();
    REQUIRE(question.startsWith(QStringLiteral("Move 2 rejected file(s)")));
    // A frame measured, then the last: the count and the destination stay until the answer.
    let_go(2);
    CHECK(window.asking());
    CHECK(window.message()->text() == question);
    let_go(0);
    let_go(1);
    let_go(3);
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    CHECK(window.asking());
    CHECK(window.message()->text() == question);
    window.cancel_move();
    CHECK(window.message()->text() == QStringLiteral("Nothing was moved."));
}

TEST_CASE("Frame Review closed and opened again while it measures counts what still runs",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_reopened"));
    const QStringList paths = write_frames(settings.directory, 6);
    auto running = std::make_shared<std::atomic<int>>(0);
    auto most = std::make_shared<std::atomic<int>>(0);
    auto released = std::make_shared<std::atomic<bool>>(false);
    // A measurement that ends only when released, as one inside a large frame ends only some time
    // after the window has gone.
    const FrameReviewWindow::Measurement slow = [=](const QString&, const std::atomic<bool>&) {
        const int now = ++*running;
        int seen = most->load();
        while (now > seen && !most->compare_exchange_weak(seen, now)) {
        }
        while (!released->load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        --*running;
        review::FrameNumbers numbers;
        numbers.fwhm = 2.0;
        return numbers;
    };
    {
        FrameReviewWindow window(nullptr);
        window.set_measurement(slow);
        window.set_frames(paths);
        window.set_parallel_measurements(3);
        REQUIRE(wait_until([&] { return headers_read(window); }));
        window.measure();
        REQUIRE(wait_until([&] { return running->load() == 3; }));
        const starbench::app::test::QuestionAnswerer answers(QStringLiteral("Cancel Run"));
        CHECK(window.close());
        CHECK(answers.texts().size() == 1);
    }
    // The window opened anew waits for the three measurements of the one closed.
    FrameReviewWindow window(nullptr);
    window.set_measurement(slow);
    window.set_frames(paths);
    window.set_parallel_measurements(3);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    CHECK(window.running_measurements() == 3);
    CHECK_FALSE(wait_until([&] { return running->load() > 3; }, std::chrono::milliseconds(300)));
    released->store(true);
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    CHECK(most->load() == 3);
    CHECK(window.unmeasured_count() == 0);
    CHECK(window.running_measurements() == 0);
}

TEST_CASE("Frame Review closed while a frame of unknown size is measured measures nothing beside "
          "it, whatever the budget becomes",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_reopened_alone"));
    auto running = std::make_shared<std::atomic<int>>(0);
    auto most = std::make_shared<std::atomic<int>>(0);
    auto released = std::make_shared<std::atomic<bool>>(false);
    const FrameReviewWindow::Measurement slow = [=](const QString&, const std::atomic<bool>&) {
        const int now = ++*running;
        int seen = most->load();
        while (now > seen && !most->compare_exchange_weak(seen, now)) {
        }
        while (!released->load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        --*running;
        review::FrameNumbers numbers;
        numbers.fwhm = 2.0;
        return numbers;
    };
    {
        // A frame whose header cannot tell its size, measured with the least budget, 256 MB.
        FrameReviewWindow window(nullptr);
        window.set_memory_budget(0);
        window.set_measurement(slow);
        window.set_frames({QStringLiteral("/review/unknown/alone_0.fits")});
        window.set_parallel_measurements(3);
        window.measure();
        REQUIRE(window.running_measurements() == 1);
        REQUIRE(wait_until([&] { return running->load() == 1; }));
        const starbench::app::test::QuestionAnswerer answers(QStringLiteral("Cancel Run"));
        CHECK(window.close());
        CHECK(answers.texts().size() == 1);
    }
    // Opened anew with a budget of 1 GB, small frames whose size is known: none starts beside
    // the frame of unknown size.
    const QStringList paths = write_frames(settings.directory, 3);
    FrameReviewWindow window(nullptr);
    window.set_memory_budget(std::size_t{1} << 30U);
    window.set_measurement(slow);
    window.set_frames(paths);
    window.set_parallel_measurements(3);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    CHECK(window.running_measurements() == 1);
    CHECK_FALSE(wait_until([&] { return running->load() > 1; }, std::chrono::milliseconds(300)));
    CHECK(most->load() == 1);
    released->store(true);
    REQUIRE(wait_until([&] { return !window.measuring(); }));
    CHECK(window.unmeasured_count() == 0);
    CHECK(window.running_measurements() == 0);
}

TEST_CASE("Frame Review opened anew while files of the window closed are moved keeps its file "
          "actions off until the move has ended",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_reopened_moving"));
    const QStringList paths = write_frames(settings.directory, 3);
    QStringList added;
    const QString identifier = QStringLiteral("frame_review_reopened_moving_target");
    QWidget target;
    starbench::app::FileTargets::instance().add_target(
        &target, identifier, QStringLiteral("Target"),
        [&added](const QStringList& files) { added = files; });
    {
        FrameReviewWindow window(&settings.store);
        window.set_frames(paths);
        window.set_rejected(0, true);
        REQUIRE(window.ask_move());
        window.confirm_move();
        REQUIRE(window.moving());
        // Closed before the move's result is applied: the move goes on without the window.
    }
    // Until the move has been counted out on the thread of the windows, the window opened anew
    // offers none of the file actions.
    FrameReviewWindow window(&settings.store);
    window.set_frames(paths);
    CHECK(window.moving());
    for (QPushButton* button : {window.leave_out_button(), window.add_kept_button(),
                                window.move_button(), window.move_back_button()}) {
        CAPTURE(button->text().toStdString());
        CHECK_FALSE(button->isEnabled());
    }
    CHECK(window.add_kept_to(identifier) == 0);
    CHECK(added.isEmpty());
    CHECK_FALSE(window.ask_move());
    REQUIRE(wait_until([&] { return !window.moving(); }));
    CHECK(window.add_kept_button()->isEnabled());
    CHECK(std::filesystem::exists(settings.directory / "rejected" / "frame_0.fits"));
}

TEST_CASE("Frame Review measures and reads at its new place a frame moved while its measurement "
          "or its header failed",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_moved_retried"));
    const std::filesystem::path rejected = settings.directory / "rejected";
    SECTION("the measurement") {
        const QStringList paths = write_frames(settings.directory, 3);
        // Frame 0's first measurement fails; frame 1's waits until let go, so that measuring
        // goes on while frame 0 is moved.
        auto calls = std::make_shared<std::atomic<int>>(0);
        auto released = std::make_shared<std::atomic<bool>>(false);
        auto measured_at = std::make_shared<std::mutex>();
        auto last_path = std::make_shared<QString>();
        const auto fake = fake_measurement();
        FrameReviewWindow window(&settings.store);
        window.set_measurement([=](const QString& path, const std::atomic<bool>& stop) {
            const int k = number_of(path);
            if (k == 0) {
                {
                    const std::lock_guard<std::mutex> lock(*measured_at);
                    *last_path = path;
                }
                if (++*calls == 1) {
                    throw starbench::ImageIoError(path.toStdString(), "could not be read just now");
                }
            }
            while (k == 1 && !released->load() && !stop.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return fake(path, stop);
        });
        window.set_frames(paths);
        window.set_parallel_measurements(3);
        REQUIRE(wait_until([&] { return headers_read(window); }));
        window.set_rejected(0, true);
        window.measure();
        REQUIRE(wait_until([&] { return !window.frame(0).numbers_problem.isEmpty(); }));
        REQUIRE(window.ask_move());
        window.confirm_move();
        REQUIRE(wait_until([&] { return !window.moving(); }));
        const QString moved = text_of(rejected / "frame_0.fits");
        REQUIRE(window.frame(0).path == moved);
        // Measured again at the new place while measuring goes on.
        REQUIRE(wait_until([&] { return window.frame(0).numbers.has_value(); }));
        CHECK(window.frame(0).numbers_problem.isEmpty());
        {
            const std::lock_guard<std::mutex> lock(*measured_at);
            CHECK(*last_path == moved);
        }
        released->store(true);
        REQUIRE(wait_until([&] { return !window.measuring(); }));
        CHECK(window.unmeasured_count() == 0);
    }
    SECTION("the header") {
        // Frame 0 cannot be read when its header is read, and can be once it has been moved.
        const QStringList paths = write_frames(settings.directory / "good", 2);
        std::filesystem::create_directories(settings.directory);
        QStringList frames;
        for (int k = 0; k < 2; ++k) {
            frames << text_of(settings.directory / ("frame_" + std::to_string(k) + ".fits"));
        }
        {
            QFile garbage(frames[0]);
            REQUIRE(garbage.open(QIODevice::WriteOnly));
            garbage.write("no image");
        }
        std::filesystem::copy_file(paths[1].toStdString(), frames[1].toStdString());
        FrameReviewWindow window(&settings.store);
        window.set_frames(frames);
        REQUIRE(wait_until([&] {
            return !window.frame(0).facts_problem.isEmpty() && window.frame(1).facts.has_value();
        }));
        std::filesystem::copy_file(paths[0].toStdString(), frames[0].toStdString(),
                                   std::filesystem::copy_options::overwrite_existing);
        window.set_rejected(0, true);
        REQUIRE(window.ask_move());
        window.confirm_move();
        REQUIRE(wait_until([&] { return !window.moving(); }));
        REQUIRE(window.frame(0).path == text_of(rejected / "frame_0.fits"));
        REQUIRE(wait_until([&] { return window.frame(0).facts.has_value(); }));
        CHECK(window.frame(0).facts_problem.isEmpty());
    }
}

TEST_CASE("Frame Review's question of moving stays shown when measuring is stopped",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_question_stopped"));
    const QStringList paths = write_frames(settings.directory, 4);
    FrameReviewWindow window(&settings.store);
    window.set_measurement([](const QString&, const std::atomic<bool>& stop) {
        while (!stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return review::FrameNumbers{};
    });
    window.set_frames(paths);
    REQUIRE(wait_until([&] { return headers_read(window); }));
    window.measure();
    window.set_rejected(0, true);
    window.set_rejected(1, true);
    REQUIRE(window.ask_move());
    const QString question = window.message()->text();
    REQUIRE(question.startsWith(QStringLiteral("Move 2 rejected file(s)")));
    window.stop_measuring();
    CHECK(window.asking());
    CHECK(window.message()->text() == question);
    window.cancel_move();
    CHECK(window.message()->text() == QStringLiteral("Nothing was moved."));
}

TEST_CASE("Frame Review measures anew the numbers of the measurement before the last",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_numbers_version"));
    std::filesystem::create_directories(settings.directory);
    const QString file = text_of(settings.directory / "numbers.json");
    // A whole record of version 2, whose sampled figures the measurement of version 3 corrects.
    QJsonObject entry;
    entry.insert(QStringLiteral("path"), QStringLiteral("/version/frame.fits"));
    entry.insert(QStringLiteral("size"), 10);
    entry.insert(QStringLiteral("modified"), 20);
    entry.insert(QStringLiteral("measured"), 1);
    entry.insert(QStringLiteral("last_used"), 1);
    entry.insert(QStringLiteral("stars"), 150);
    entry.insert(QStringLiteral("used"), 120);
    entry.insert(QStringLiteral("fwhm"), 3.1);
    entry.insert(QStringLiteral("eccentricity"), 0.4);
    entry.insert(QStringLiteral("background"), 0.1);
    entry.insert(QStringLiteral("noise"), 0.01);
    entry.insert(QStringLiteral("weight"), 5.0);
    QJsonObject root;
    root.insert(QStringLiteral("version"), 2);
    root.insert(QStringLiteral("frames"), QJsonArray{entry});
    {
        QFile json(file);
        REQUIRE(json.open(QIODevice::WriteOnly));
        json.write(QJsonDocument(root).toJson());
    }
    review::set_numbers_file(file);
    CHECK_FALSE(review::kept_numbers(QStringLiteral("/version/frame.fits"), 10, 20));
    // The same record in the version of now is read.
    root.insert(QStringLiteral("version"), review::numbers_version);
    {
        QFile json(file);
        REQUIRE(json.open(QIODevice::WriteOnly | QIODevice::Truncate));
        json.write(QJsonDocument(root).toJson());
    }
    review::set_numbers_file(file);
    CHECK(review::kept_numbers(QStringLiteral("/version/frame.fits"), 10, 20));
    review::forget_numbers();
}

TEST_CASE("Frame Review measures anew a frame whose numbers on disk are damaged",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_numbers_damaged"));
    const QString file = text_of(settings.directory / "numbers.json");
    std::filesystem::create_directories(settings.directory);
    QJsonObject whole;
    whole.insert(QStringLiteral("path"), QStringLiteral("/kept/whole.fits"));
    whole.insert(QStringLiteral("size"), 10);
    whole.insert(QStringLiteral("modified"), 20);
    whole.insert(QStringLiteral("measured"), 1);
    whole.insert(QStringLiteral("last_used"), 1);
    whole.insert(QStringLiteral("stars"), 150);
    whole.insert(QStringLiteral("used"), 120);
    whole.insert(QStringLiteral("fwhm"), 2.5);
    whole.insert(QStringLiteral("eccentricity"), 0.4);
    whole.insert(QStringLiteral("background"), 0.1);
    whole.insert(QStringLiteral("noise"), 0.01);
    // A value that could not be measured is kept as null.
    whole.insert(QStringLiteral("weight"), QJsonValue());
    QJsonArray frames{whole, QStringLiteral("no record")};
    // Each damaged record: the field changed and its value (undefined: the field left out).
    const std::vector<std::pair<QString, QJsonValue>> damages{
        {QStringLiteral("stars"), QJsonValue(QJsonValue::Undefined)},
        {QStringLiteral("stars"), QStringLiteral("many")},
        {QStringLiteral("stars"), 2.5},
        {QStringLiteral("stars"), -3},
        {QStringLiteral("used"), QJsonValue()},
        {QStringLiteral("size"), 1e300},
        {QStringLiteral("size"), QStringLiteral("10")},
        {QStringLiteral("modified"), QJsonValue(QJsonValue::Undefined)},
        {QStringLiteral("last_used"), QJsonValue(true)},
        {QStringLiteral("measured"), QJsonValue(QJsonValue::Undefined)},
        {QStringLiteral("measured"), -1},
        {QStringLiteral("fwhm"), QJsonValue(QJsonValue::Undefined)},
        {QStringLiteral("fwhm"), QStringLiteral("2.5")},
        {QStringLiteral("noise"), QJsonArray{0.01}},
    };
    for (std::size_t k = 0; k < damages.size(); ++k) {
        QJsonObject damaged = whole;
        damaged.insert(QStringLiteral("path"), QStringLiteral("/kept/damaged_%1.fits").arg(k));
        if (damages[k].second.isUndefined()) {
            damaged.remove(damages[k].first);
        } else {
            damaged.insert(damages[k].first, damages[k].second);
        }
        frames.append(damaged);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), review::numbers_version);
    root.insert(QStringLiteral("frames"), frames);
    {
        QFile json(file);
        REQUIRE(json.open(QIODevice::WriteOnly));
        json.write(QJsonDocument(root).toJson());
    }
    review::set_numbers_file(file);
    const auto kept = review::kept_numbers(QStringLiteral("/kept/whole.fits"), 10, 20);
    REQUIRE(kept);
    CHECK(kept->stars == 150);
    CHECK(kept->used == 120);
    CHECK(kept->fwhm == 2.5);
    CHECK(std::isnan(kept->weight));
    for (std::size_t k = 0; k < damages.size(); ++k) {
        CAPTURE(k, damages[k].first.toStdString());
        CHECK_FALSE(review::kept_numbers(QStringLiteral("/kept/damaged_%1.fits").arg(k), 10, 20));
    }
    review::forget_numbers();
}

TEST_CASE("Frame Review's numbers file keeps what another run wrote and the order of use",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_numbers_runs"));
    std::filesystem::create_directories(settings.directory);
    const QString file = text_of(settings.directory / "numbers.json");
    review::FrameNumbers numbers;
    numbers.fwhm = 2.0;
    // This run reads the file (there is none yet) and measures b.
    review::set_numbers_file(file);
    CHECK_FALSE(review::kept_numbers(QStringLiteral("/runs/a.fits"), 1, 0));
    numbers.size = 2;
    review::keep_numbers(QStringLiteral("/runs/b.fits"), numbers);
    // Meanwhile another run measured a and c and wrote them.
    {
        QJsonArray frames;
        for (const auto& [name, size] : {std::pair{"a", 1}, std::pair{"c", 3}}) {
            QJsonObject entry;
            entry.insert(QStringLiteral("path"),
                         QStringLiteral("/runs/%1.fits").arg(QString::fromLatin1(name)));
            entry.insert(QStringLiteral("size"), size);
            entry.insert(QStringLiteral("modified"), 0);
            entry.insert(QStringLiteral("measured"), 5 + size);
            entry.insert(QStringLiteral("last_used"), 5 + size);
            entry.insert(QStringLiteral("stars"), 10);
            entry.insert(QStringLiteral("used"), 10);
            for (const char* field : {"fwhm", "eccentricity", "background", "noise", "weight"}) {
                entry.insert(QString::fromLatin1(field), 1.0);
            }
            frames.append(entry);
        }
        QJsonObject root;
        root.insert(QStringLiteral("version"), review::numbers_version);
        root.insert(QStringLiteral("frames"), frames);
        QFile json(file);
        REQUIRE(json.open(QIODevice::WriteOnly));
        json.write(QJsonDocument(root).toJson());
    }
    // This run measures c anew (forgets it) and saves: a stays, b is added, c stays forgotten.
    review::forget_numbers({QStringLiteral("/runs/c.fits")});
    REQUIRE(review::save_numbers());
    review::set_numbers_file(file);
    CHECK(review::kept_numbers(QStringLiteral("/runs/a.fits"), 1, 0));
    CHECK(review::kept_numbers(QStringLiteral("/runs/b.fits"), 2, 0));
    CHECK_FALSE(review::kept_numbers(QStringLiteral("/runs/c.fits"), 3, 0));

    // At the most kept: a run that only reads the oldest makes it the newest.
    const QString full = text_of(settings.directory / "full.json");
    review::set_numbers_file(full);
    for (std::size_t k = 0; k < review::most_numbers_kept; ++k) {
        numbers.size = static_cast<std::int64_t>(k);
        review::keep_numbers(QStringLiteral("/cap/%1.fits").arg(k), numbers);
    }
    REQUIRE(review::save_numbers());
    review::set_numbers_file(full);
    REQUIRE(review::kept_numbers(QStringLiteral("/cap/0.fits"), 0, 0));
    REQUIRE(review::save_numbers());
    // The next run adds one: the one used longest ago goes, now the second.
    review::set_numbers_file(full);
    numbers.size = -1;
    review::keep_numbers(QStringLiteral("/cap/new.fits"), numbers);
    REQUIRE(review::save_numbers());
    review::set_numbers_file(full);
    CHECK(review::kept_numbers(QStringLiteral("/cap/new.fits"), -1, 0));
    CHECK(review::kept_numbers(QStringLiteral("/cap/0.fits"), 0, 0));
    CHECK_FALSE(review::kept_numbers(QStringLiteral("/cap/1.fits"), 1, 0));
    CHECK(review::kept_numbers(QStringLiteral("/cap/2.fits"), 2, 0));
    review::forget_numbers();
}

TEST_CASE("Frame Review's numbers file takes the newer of two runs by the time measured",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_numbers_two_runs"));
    std::filesystem::create_directories(settings.directory);
    const QString file = text_of(settings.directory / "numbers.json");
    // Two runs of the program on one file, each with a clock of its own that the test sets.
    std::int64_t time_a = 0;
    std::int64_t time_b = 0;
    const auto run = [&](std::int64_t& time) {
        auto store = std::make_unique<review::NumbersStore>(file);
        store->set_clock([&time] { return time; });
        return store;
    };
    const auto numbers_of = [](double fwhm) {
        review::FrameNumbers numbers;
        numbers.size = 10;
        numbers.fwhm = fwhm;
        return numbers;
    };
    const QString x = QStringLiteral("/two/x.fits");
    const QString y = QStringLiteral("/two/y.fits");
    const auto fwhm_read = [&](const QString& path) {
        std::int64_t time = 1'000'000;
        const auto reader = run(time);
        const auto kept = reader->kept(path, 10, 0);
        return kept ? kept->fwhm : -1.0;
    };
    {
        // Both runs read x, measured at 100.
        auto first = run(time_a);
        time_a = 100;
        first->keep(x, numbers_of(2.0));
        REQUIRE(first->save());
    }
    SECTION("what Measure Anew forgot does not come back with the save of another run") {
        auto a = run(time_a);
        auto b = run(time_b);
        time_b = 150;
        REQUIRE(b->kept(x, 10, 0));
        time_a = 200;
        REQUIRE(a->kept(x, 10, 0));
        a->forget({x});
        REQUIRE(a->save());
        // b uses x after the mark and saves y.
        time_b = 300;
        REQUIRE(b->kept(x, 10, 0));
        b->keep(y, numbers_of(4.0));
        REQUIRE(b->save());
        CHECK(fwhm_read(x) == -1.0);
        CHECK(fwhm_read(y) == 4.0);
        // b has taken in the mark: x is measured anew there too.
        CHECK_FALSE(b->kept(x, 10, 0));
        // Numbers measured after the mark beat it.
        time_a = 400;
        a->keep(x, numbers_of(5.0));
        REQUIRE(a->save());
        CHECK(fwhm_read(x) == 5.0);
    }
    for (const bool uses_first : {true, false}) {
        DYNAMIC_SECTION("a newer measurement beats many later uses, saved "
                        << (uses_first ? "after" : "before") << " them") {
            auto a = run(time_a);
            auto b = run(time_b);
            // a uses x a hundred times, the last at 1100; b measures x anew at 500.
            for (int k = 1; k <= 100; ++k) {
                time_a = 1000 + k;
                REQUIRE(a->kept(x, 10, 0));
            }
            time_b = 500;
            b->keep(x, numbers_of(3.0));
            if (uses_first) {
                REQUIRE(a->save());
                REQUIRE(b->save());
            } else {
                REQUIRE(b->save());
                REQUIRE(a->save());
                // a has taken in the newer measurement.
                const auto kept = a->kept(x, 10, 0);
                REQUIRE(kept);
                CHECK(kept->fwhm == 3.0);
            }
            CHECK(fwhm_read(x) == 3.0);
        }
    }
    SECTION("a mark of Measure Anew is kept for 30 days") {
        auto a = run(time_a);
        time_a = 200;
        a->forget({x});
        REQUIRE(a->save());
        auto b = run(time_b);
        time_b = 200 + review::forgotten_kept_for - 10;
        b->keep(y, numbers_of(4.0));
        REQUIRE(b->save());
        QFile json(file);
        REQUIRE(json.open(QIODevice::ReadOnly));
        CHECK(json.readAll().contains("/two/x.fits"));
        json.close();
        auto c = run(time_b);
        time_b = 200 + review::forgotten_kept_for + 10;
        c->keep(y, numbers_of(4.5));
        REQUIRE(c->save());
        REQUIRE(json.open(QIODevice::ReadOnly));
        CHECK_FALSE(json.readAll().contains("/two/x.fits"));
    }
    SECTION("a save waits for the lock of another run, and leaves the file alone without it") {
        auto a = run(time_a);
        a->set_lock_wait(50);
        time_a = 200;
        a->keep(y, numbers_of(4.0));
        QFile json(file);
        REQUIRE(json.open(QIODevice::ReadOnly));
        const QByteArray before = json.readAll();
        json.close();
        {
            QLockFile other(a->lock_file());
            REQUIRE(other.tryLock(0));
            QString problem;
            CHECK_FALSE(a->save(&problem));
            CHECK(problem.contains(QDir::toNativeSeparators(a->lock_file())));
            REQUIRE(json.open(QIODevice::ReadOnly));
            CHECK(json.readAll() == before);
            json.close();
        }
        // The next save writes what waited.
        REQUIRE(a->save());
        CHECK(fwhm_read(y) == 4.0);
    }
    SECTION("numbers found many times do not move the time of a measurement on") {
        auto a = run(time_a);
        auto b = run(time_b);
        // a finds x ten thousand times within one millisecond, then measures y.
        time_a = 1000;
        for (int k = 0; k < 10000; ++k) {
            REQUIRE(a->kept(x, 10, 0));
        }
        a->keep(y, numbers_of(4.0));
        // b forgets y two seconds later and saves; a's save after it does not bring y back.
        time_b = 3000;
        b->forget({y});
        REQUIRE(b->save());
        REQUIRE(a->save());
        CHECK(fwhm_read(y) == -1.0);
        CHECK(fwhm_read(x) == 2.0);
    }
    SECTION("a mark of Measure Anew stays beside the numbers measured after it, also when they "
            "leave the file") {
        // a holds x as measured at 100.
        auto a = run(time_a);
        time_a = 150;
        REQUIRE(a->kept(x, 10, 0));
        // b forgets x, measures it again and saves; then measures as many other files as the
        // file keeps, so that x leaves the file.
        auto b = run(time_b);
        time_b = 200;
        b->forget({x});
        time_b = 300;
        b->keep(x, numbers_of(3.0));
        REQUIRE(b->save());
        CHECK(fwhm_read(x) == 3.0);
        time_b = 400;
        for (std::size_t k = 0; k < review::most_numbers_kept; ++k) {
            b->keep(QStringLiteral("/two/other_%1.fits").arg(k), numbers_of(1.0));
        }
        REQUIRE(b->save());
        CHECK(fwhm_read(x) == -1.0);
        // a uses its numbers of x, measured before the mark, and saves: they do not come back.
        time_a = 500;
        REQUIRE(a->kept(x, 10, 0));
        REQUIRE(a->save());
        CHECK(fwhm_read(x) == -1.0);
        CHECK_FALSE(a->kept(x, 10, 0));
    }
    // The permissions of a file or folder, given back at the end of the section.
    struct Permissions {
        QString path;
        QFileDevice::Permissions before;
        explicit Permissions(QString file)
            : path(std::move(file)), before(QFileInfo(path).permissions()) {}
        Permissions(const Permissions&) = delete;
        Permissions& operator=(const Permissions&) = delete;
        ~Permissions() { QFile::setPermissions(path, before); }
    };
    SECTION("a file that is there but cannot be read is left as it is, and the numbers wait") {
        auto a = run(time_a);
        time_a = 200;
        a->keep(y, numbers_of(4.0));
        // Another run writes z after a read the file.
        const QString z = QStringLiteral("/two/z.fits");
        {
            auto c = run(time_b);
            time_b = 250;
            c->keep(z, numbers_of(6.0));
            REQUIRE(c->save());
        }
        QString problem;
        {
            const Permissions restored(file);
            REQUIRE(QFile::setPermissions(file, QFileDevice::WriteOwner));
            QFile json(file);
            if (json.open(QIODevice::ReadOnly)) {
                SKIP("the file can be read without the permission (run as the administrator)");
            }
            CHECK_FALSE(a->save(&problem));
        }
        CHECK(problem.contains(QDir::toNativeSeparators(file)));
        CHECK(problem.contains(QStringLiteral("cannot be read")));
        CHECK(fwhm_read(z) == 6.0);
        CHECK(fwhm_read(y) == -1.0);
        // Readable again: the next save writes y beside what the file holds.
        REQUIRE(a->save());
        CHECK(fwhm_read(x) == 2.0);
        CHECK(fwhm_read(y) == 4.0);
        CHECK(fwhm_read(z) == 6.0);
    }
    SECTION("a save that writes nothing says why: the file cannot be written, or the lock file "
            "cannot be made") {
        auto a = run(time_a);
        time_a = 200;
        a->keep(y, numbers_of(4.0));
        QString problem;
        {
            const Permissions restored(file);
            REQUIRE(QFile::setPermissions(file, QFileDevice::ReadOwner));
            if (QFileInfo(file).isWritable()) {
                SKIP("the file can be written without the permission (run as the administrator)");
            }
            CHECK_FALSE(a->save(&problem));
        }
        CHECK(problem.contains(QDir::toNativeSeparators(file)));
        CHECK(problem.contains(QStringLiteral("cannot be written")));
        problem.clear();
        {
            const QString folder = QFileInfo(file).absolutePath();
            const Permissions restored(folder);
            REQUIRE(QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
            CHECK_FALSE(a->save(&problem));
        }
        CHECK(problem.contains(QDir::toNativeSeparators(a->lock_file())));
        CHECK(problem.contains(QStringLiteral("cannot be made")));
        CHECK_FALSE(problem.contains(QStringLiteral("another run")));
        REQUIRE(a->save());
        CHECK(fwhm_read(y) == 4.0);
    }
}

TEST_CASE("Frame Review says in the log that numbers Measure Anew forgot may come back when they "
          "cannot be saved",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_numbers_unsaved"));
    const QStringList paths = write_frames(settings.directory / "frames", 2);
    const QString file = text_of(settings.directory / "cache" / "numbers.json");
    review::set_numbers_file(file);
    starbench::app::Log log;
    {
        FrameReviewWindow window(nullptr);
        window.set_log(&log);
        window.set_measurement(fake_measurement());
        window.set_frames(paths);
        window.measure();
        REQUIRE(wait_until([&] { return !window.measuring(); }));
        REQUIRE(QFileInfo::exists(file));
        const QFileDevice::Permissions before = QFileInfo(file).permissions();
        REQUIRE(QFile::setPermissions(file, QFileDevice::ReadOwner));
        const bool writable = QFileInfo(file).isWritable();
        if (!writable) {
            window.measure_anew_button()->click();
            REQUIRE(wait_until([&] { return !window.measuring(); }));
        }
        QFile::setPermissions(file, before);
        if (writable) {
            SKIP("the file can be written without the permission (run as the administrator)");
        }
    }
    bool said = false;
    for (const starbench::app::LogEntry& entry : log.entries()) {
        said = said || (entry.text.contains(QStringLiteral("cannot be written")) &&
                        entry.text.contains(QStringLiteral("Measure Anew forgot may come back")));
    }
    CHECK(said);
    review::forget_numbers();
}

TEST_CASE("Frame Review keeps its rules and plots in the settings",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_rule_settings"));
    const std::vector<Rule> rules{rule_of(Measure::fwhm, Side::above, LimitKind::value, 3.5),
                                  rule_of(Measure::stars, Side::below, LimitKind::factor, 0.6),
                                  rule_of(Measure::noise, Side::above, LimitKind::sigmas, 2.0),
                                  rule_of(Measure::weight, Side::below, LimitKind::worst, 5.0)};
    {
        FrameReviewWindow window(&settings.store);
        CHECK(window.rules().empty());
        CHECK(window.plotted_measures() == std::vector<Measure>{Measure::fwhm});
        window.set_rules(rules);
        window.set_per_filter(true);
        window.set_plotted_measures({Measure::eccentricity, Measure::noise, Measure::weight});
        window.set_plot_by_time(true);
    }
    {
        FrameReviewWindow window(&settings.store);
        CHECK(window.rules() == rules);
        CHECK(window.per_filter());
        CHECK(window.rules_panel()->per_filter_box()->isChecked());
        CHECK(window.plotted_measures() ==
              std::vector<Measure>{Measure::eccentricity, Measure::noise, Measure::weight});
        CHECK(window.plot_box(2)->currentData().toInt() == static_cast<int>(Measure::weight));
        CHECK(window.plot_by_time());
        CHECK(window.axis_box()->currentIndex() == 1);
        // The second plot set to None leaves the third.
        window.plot_box(1)->setCurrentIndex(0);
        CHECK(window.plotted_measures() ==
              std::vector<Measure>{Measure::eccentricity, Measure::weight});
        // Clear Rules empties the list kept.
        window.rules_panel()->clear_button()->click();
    }
    FrameReviewWindow window(&settings.store);
    CHECK(window.rules().empty());
    CHECK(window.plotted_measures().size() == 2);
}

TEST_CASE("Frame Review stays quick with 3000 frames", "[frame_review][frame_review_rules]") {
    fresh_session();
    QStringList paths;
    for (int k = 0; k < 3000; ++k) {
        paths << QStringLiteral("/review/many/frame_%1.fits").arg(k);
    }
    FrameReviewWindow window(nullptr);
    window.resize(1366, 740);
    window.show();
    window.set_measurement([](const QString& path, const std::atomic<bool>&) {
        const int k = number_of(path);
        review::FrameNumbers numbers;
        numbers.stars = static_cast<std::size_t>(500 + (k * 37) % 300);
        numbers.fwhm = 2.0 + 0.001 * ((k * 53) % 1000);
        numbers.eccentricity = 0.3 + 0.0002 * ((k * 31) % 1000);
        numbers.noise = 0.01;
        numbers.background = 0.1;
        numbers.weight = 1.0 + 0.001 * k;
        return numbers;
    });
    window.set_rules({rule_of(Measure::fwhm, Side::above, LimitKind::sigmas, 1.5),
                      rule_of(Measure::stars, Side::below, LimitKind::factor, 0.8),
                      rule_of(Measure::eccentricity, Side::above, LimitKind::worst, 5.0)});
    window.set_plotted_measures({Measure::fwhm, Measure::stars, Measure::eccentricity});
    const auto start = std::chrono::steady_clock::now();
    window.set_frames(paths);
    window.measure();
    // The event loop as the program runs it, without the pauses of wait_until.
    while (window.measuring() &&
           std::chrono::steady_clock::now() - start < std::chrono::minutes(2)) {
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
    }
    REQUIRE_FALSE(window.measuring());
    window.flush();
    const double measuring =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(window.unmeasured_count() == 0);
    CHECK(window.rule_outcome().total > 0);
    // A rule changed, with its plots painted, twenty times.
    const auto changes = std::chrono::steady_clock::now();
    for (int k = 0; k < 20; ++k) {
        window.drag_limit(0, 0, 2.5 + 0.01 * k);
        (void)window.plot()->grab();
    }
    const double changing =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - changes).count() / 20.0;
    std::cout << "3000 frames: opened and measured (fake) in " << measuring
              << " s, a rule changed and painted in " << changing << " s\n";
    // The stated bounds, generous for a loaded machine: all in 20 s, a change within 1 s.
    CHECK(measuring < 20.0);
    CHECK(changing < 1.0);
}

// Not run with the others: measuring frames of a camera's size (6000 x 4000) with
// STARBENCH_REVIEW_STARS stars each (3000 unless set), written into the folder of
// STARBENCH_REVIEW_BENCH (which must exist), STARBENCH_REVIEW_BENCH_FRAMES of them (12 unless
// set). Reports the time per frame and for the lot: one frame after the other with every star
// fitted (as Frame Review measured before the sample, several at once and the numbers on disk),
// then as the window measures now, then again from the numbers kept on disk.
TEST_CASE("Frame Review measuring timing on large frames", "[.][frame_review_measure_benchmark]") {
    const char* place = std::getenv("STARBENCH_REVIEW_BENCH");
    if (place == nullptr) {
        SKIP("STARBENCH_REVIEW_BENCH is not set");
    }
    const std::filesystem::path folder(place);
    const char* stars_text = std::getenv("STARBENCH_REVIEW_STARS");
    const int stars = stars_text != nullptr ? std::atoi(stars_text) : 3000;
    const char* count_text = std::getenv("STARBENCH_REVIEW_BENCH_FRAMES");
    const int count = count_text != nullptr ? std::atoi(count_text) : 12;
    constexpr std::size_t width = 6000;
    constexpr std::size_t height = 4000;
    QStringList paths;
    for (int k = 0; k < count; ++k) {
        const auto path =
            folder / ("review_" + std::to_string(stars) + "_" + std::to_string(k) + ".fits");
        if (!std::filesystem::exists(path)) {
            Image image(width, height, 1);
            std::uint32_t state = 777U + static_cast<std::uint32_t>(k);
            const auto random = [&state] {
                state = state * 1664525U + 1013904223U;
                return static_cast<double>(state >> 8U) / static_cast<double>(1U << 24U);
            };
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    image.at(x, y) = static_cast<float>(0.1 + 0.004 * (random() - 0.5));
                }
            }
            const double sigma = (3.0 + 0.05 * k) / 2.3548;
            for (int star = 0; star < stars; ++star) {
                const double cx = 10.0 + random() * (width - 20.0);
                const double cy = 10.0 + random() * (height - 20.0);
                const double amplitude = 0.02 + 0.8 * std::pow(random(), 3.0);
                for (int dy = -8; dy <= 8; ++dy) {
                    for (int dx = -8; dx <= 8; ++dx) {
                        const auto x = static_cast<std::size_t>(static_cast<long>(cx) + dx);
                        const auto y = static_cast<std::size_t>(static_cast<long>(cy) + dy);
                        const double rx = static_cast<double>(x) + 0.5 - cx;
                        const double ry = static_cast<double>(y) + 0.5 - cy;
                        image.at(x, y) += static_cast<float>(
                            amplitude * std::exp(-(rx * rx + ry * ry) / (2.0 * sigma * sigma)));
                    }
                }
            }
            starbench::save_image(image, path);
        }
        paths << text_of(path);
    }
    const unsigned half = static_cast<unsigned>(std::max(1, QThread::idealThreadCount() / 2));
    // Before: one frame after the other on half the cores, every star fitted.
    std::vector<review::FrameNumbers> before;
    const std::atomic<bool> stop{false};
    const auto before_start = std::chrono::steady_clock::now();
    for (const QString& path : paths) {
        before.push_back(review::measure_frame(path, stop, half, 0));
    }
    const double before_time =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - before_start).count();
    // Now: as the window measures, then from the numbers on disk.
    review::forget_numbers();
    review::set_numbers_file(text_of(folder / "numbers.json"));
    review::forget_numbers(paths);
    double now_time = 0.0;
    double kept_time = 0.0;
    int parallel = 0;
    std::vector<review::FrameNumbers> now;
    for (int round = 0; round < 2; ++round) {
        FrameReviewWindow window(nullptr);
        window.set_memory_budget(std::size_t{4} << 30U);
        parallel = window.parallel_measurements();
        const auto start = std::chrono::steady_clock::now();
        window.set_frames(paths);
        window.measure();
        while (window.measuring()) {
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        }
        (round == 0 ? now_time : kept_time) =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        for (int k = 0; k < count; ++k) {
            REQUIRE(window.frame(k).numbers);
            if (round == 0) {
                now.push_back(*window.frame(k).numbers);
            }
        }
    }
    double fwhm = 0.0;
    double weight = 0.0;
    for (int k = 0; k < count; ++k) {
        const auto at = static_cast<std::size_t>(k);
        CHECK(now[at].stars == before[at].stars);
        fwhm = std::max(fwhm, std::abs(now[at].fwhm / before[at].fwhm - 1.0));
        weight = std::max(weight, std::abs(now[at].weight / before[at].weight - 1.0));
    }
    std::cout << count << " frames of 6000 x 4000, " << stars << " stars, " << before[0].stars
              << " found in the first\n"
              << "before: " << before_time / count << " s a frame, " << before_time / count * 300
              << " s for 300 (one at a time on " << half << " threads, every star fitted)\n"
              << "now: " << now_time / count << " s a frame, " << now_time / count * 300
              << " s for 300 (" << parallel << " at once, a sample of "
              << review::review_sample_stars << ")\n"
              << "again from the disk: " << kept_time / count << " s a frame\n"
              << "largest difference: FWHM " << fwhm * 100.0 << " %, weight " << weight * 100.0
              << " %\n";
}

TEST_CASE("Frame Review with its rules and three plots fits a small screen",
          "[frame_review][frame_review_rules]") {
    fresh_session();
    TestSettings settings(QStringLiteral("frame_review_small_screen"));
    FrameReviewWindow window(&settings.store);
    window.set_plotted_measures({Measure::fwhm, Measure::eccentricity, Measure::stars});
    window.set_rules({rule_of(Measure::fwhm, Side::above, LimitKind::value, 3.5)});
    window.resize(1366, 740);
    window.show();
    QApplication::processEvents();
    CHECK(window.minimumSizeHint().width() <= 1366);
    CHECK(window.minimumSizeHint().height() <= 740);
    // The picture keeps the larger part.
    const QList<int> sizes = window.numbers_split()->sizes();
    REQUIRE(sizes.size() == 2);
    CHECK(sizes[0] > sizes[1]);
    CHECK(window.plot()->height() >= window.plot()->minimumSizeHint().height());
}

#ifdef STARBENCH_WITH_TRANSLATIONS

TEST_CASE("Frame Review's rules and plots in German",
          "[frame_review][frame_review_rules][language]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    REQUIRE(QCoreApplication::installTranslator(&german));
    {
        fresh_session();
        FrameReviewWindow window(nullptr);
        CHECK(window.measure_anew_button()->text() == QStringLiteral("Neu vermessen"));
        CHECK(window.rules_panel()->clear_button()->text() == QStringLiteral("Regeln leeren"));
        CHECK(window.rules_panel()->per_filter_box()->text() == QStringLiteral("Je Filter"));
        CHECK(window.axis_box()->itemText(1) == QStringLiteral("Zeit"));
        CHECK(review::rule_text(rule_of(Measure::fwhm, Side::above, LimitKind::value, 3.5)) ==
              QStringLiteral("FWHM über 3.5 px"));
        CHECK(review::rule_text(rule_of(Measure::stars, Side::below, LimitKind::factor, 0.6)) ==
              QStringLiteral("Sterne unter 0.6 × dem Median"));
    }
    QCoreApplication::removeTranslator(&german);
}

#endif
