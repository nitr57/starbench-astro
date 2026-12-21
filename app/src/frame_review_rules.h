// SPDX-License-Identifier: GPL-3.0-or-later

// The rules of Frame Review (frame_review_window.h) in the words of the window: the measures, the
// statistics and the rules are the engine's (starbench/frame_review_rules.h, which gives them),
// so that the run of preprocessing applies the same rules; this file adds their names, units and
// texts for the user, and their keys as the window's settings keep them.

#pragma once

#include <starbench/frame_review_rules.h>

#include <QString>
#include <QStringList>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace starbench::app::review {

using ::starbench::review::all_measures;
using ::starbench::review::amount_at;
using ::starbench::review::beyond;
using ::starbench::review::combined_rejection;
using ::starbench::review::default_rule;
using ::starbench::review::from_header;
using ::starbench::review::HandMark;
using ::starbench::review::least_amount;
using ::starbench::review::limit_of;
using ::starbench::review::LimitKind;
using ::starbench::review::Measure;
using ::starbench::review::measure_count;
using ::starbench::review::MeasureTable;
using ::starbench::review::most_amount;
using ::starbench::review::most_rules;
using ::starbench::review::Rule;
using ::starbench::review::RuleOutcome;
using ::starbench::review::Side;
using ::starbench::review::Statistics;
using ::starbench::review::statistics_of;

/// The key of the settings ("fwhm", "psf_weight" ...), and back.
[[nodiscard]] QString measure_key(Measure measure);
[[nodiscard]] std::optional<Measure> measure_of_key(const QString& key);
/// The name shown ("FWHM"), with its unit where it has one ("FWHM (pixels)"), and the unit after
/// a number (" px", " °C"; empty without a unit).
[[nodiscard]] QString measure_name(Measure measure);
[[nodiscard]] QString measure_title(Measure measure);
[[nodiscard]] QString measure_unit(Measure measure);
/// A value as the list and the rules show it.
[[nodiscard]] QString measure_value_text(Measure measure, double value);

/// Which group each frame is in (per filter, or all in group 0), and the name of each group.
struct Grouping {
    std::vector<int> group_of;
    QStringList names;

    [[nodiscard]] int count() const noexcept { return static_cast<int>(names.size()); }
};

/// The frames in groups by their filter names (frames without one form a group named "") or all
/// in one group.
[[nodiscard]] Grouping group_frames(const QStringList& filters, bool per_filter);

/// The statistics of each group of values (per frame).
[[nodiscard]] std::vector<Statistics> group_statistics(const std::vector<double>& values,
                                                       const Grouping& grouping);

/// The rule in words: "FWHM above 3.5 px", "Stars below 0.6 × the median", "Noise above the
/// median + 2 σ", "Weight: the worst 5 % below".
[[nodiscard]] QString rule_text(const Rule& rule);
/// The rule as the settings keep it, and back (none for text that is no rule).
[[nodiscard]] QString rule_key(const Rule& rule);
[[nodiscard]] std::optional<Rule> rule_of_key(const QString& key);

/// Applies the rules (those that are off reject nothing but get their limits) to the frames.
[[nodiscard]] RuleOutcome apply_rules(const std::vector<Rule>& rules, const MeasureTable& values,
                                      const Grouping& grouping);

} // namespace starbench::app::review
