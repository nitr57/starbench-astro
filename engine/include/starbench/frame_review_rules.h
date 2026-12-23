// SPDX-License-Identifier: GPL-3.0-or-later

// The rules of Frame Review, for every program: the measures of a frame that the rules know, the
// robust statistics of a measure over the frames (or over the frames of each filter), and the
// rules that reject frames by a limit on a measure. The Frame Review window of the graphical
// program and the run of preprocessing (starbench/preprocessing_run.h) apply the same rules.
//
// Measures. Of the stars: FWHM, eccentricity, stars, background, noise and the weight relative to
// the best frame. From the header, where it has them (header_measures): the PSF signal weight and
// the PSF signal to noise ratio by which Integration weighs frames, the airmass and the focuser's
// temperature.
//
// Statistics. Over the frames that have a finite value of the measure: their median and the
// robust sigma, 1.4826 times the median absolute deviation from the median (the standard
// deviation of normally distributed values, little changed by the outliers the rules are for).
// Per filter, each filter's frames have their own (frames without a filter form a group of their
// own); else every frame is in one group.
//
// Rules. A rule rejects the frames whose value of its measure lies above (or below) its limit:
// - value: the limit itself, in the measure's units (FWHM above 3.5 px);
// - factor: a factor of the median of the frame's group (stars below 0.6 of the median);
// - sigmas: k robust sigmas from the median (noise above the median + 2 sigma; below, the median
//   - k sigma);
// - worst: the worst n % of the group: n % of its frames rounded down (a product within 1e-9 of a
//   whole number counts as that number), with the highest (above) or
//   lowest (below) values, frames equal to the last of them included only where they all fit.
// A frame whose value is not finite (not measured, or not in its header) is never rejected by a
// rule. Rules add up: a frame is rejected by the rules if any rule that is on rejects it. For each
// rule the outcome counts the frames it rejects alone and those only it rejects, and the total.
//
// Marks by hand stand above the rules: a frame rejected by hand stays rejected whatever the rules
// say, and a frame kept by hand stays kept although a rule rejects it (combined_rejection).
//
// Kept as text. A rule is kept as "measure side kind amount on|off" (for example "fwhm above value
// 3.5 on"), numbers in the C locale; unknown words make no rule. A list of rules is kept as their
// texts joined by "; " (rules_text).

#pragma once

#include <starbench/image.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::review {

/// What can be measured of a frame (see the top of this file).
enum class Measure {
    fwhm,
    eccentricity,
    stars,
    background,
    noise,
    weight,
    psf_weight,
    psf_snr,
    airmass,
    focus_temperature,
};
inline constexpr int measure_count = 10;

/// Every measure, in the order of the enumeration.
[[nodiscard]] std::array<Measure, measure_count> all_measures() noexcept;
/// The key of the settings ("fwhm", "psf_weight" ...), and back.
[[nodiscard]] std::string_view measure_identifier(Measure measure) noexcept;
[[nodiscard]] std::optional<Measure> measure_from_identifier(std::string_view key);
/// Whether the measure comes from the header rather than from measuring the stars.
[[nodiscard]] bool from_header(Measure measure) noexcept;

/// The values of each measure, per frame (indices of the set); NaN where there is none.
using MeasureTable = std::array<std::vector<double>, measure_count>;

/// The airmass of the header: AIRMASS, else from the altitude in degrees (CENTALT, else
/// OBJCTALT) by the formula of K. A. Pickering, "The Southern Limits of the Ancient Star
/// Catalog and the Commentary of Hipparchos", DIO 12 (2002), 3-27; NaN without either. The formula
/// holds for the apparent altitude, with refraction, and the header does not say which altitude it
/// gives: from a true altitude the airmass comes out too large, by 0.2 % at 20 degrees, 0.8 % at 10
/// and 2.7 % at 5.
[[nodiscard]] double airmass_of(const ImageMetadata& metadata);

/// The exposure in seconds that a weight formula takes, as Integration does: the one the data of
/// the file stand for, TEXPTIME, else EXPTIME, else EXPOSURE (for a stack the total of its
/// frames); NaN without any.
[[nodiscard]] double formula_exposure(const ImageMetadata& metadata);

/// Header measures (from_header) include PSF signal weight and SNR. These use Integration's
/// calculation from the PSF signal keywords (read_psf_signal of
/// starbench/psf_signal.h) and the noise keywords NOISE00, NOISE01, ... (the means over the
/// channels; NaN where a channel lacks either, but for a single channel without a CFA pattern
/// whose noise is given as measured_noise), the airmass (airmass_of) and the focuser's
/// temperature (FOCTEMP, else FOCUSTEM).
struct HeaderMeasures {
    double psf_weight = 0.0;
    double psf_snr = 0.0;
    double airmass = 0.0;
    double focus_temperature = 0.0;
};
[[nodiscard]] HeaderMeasures header_measures(const ImageMetadata& metadata, std::size_t channels,
                                             bool cfa_pattern = false, double measured_noise = 0.0);

/// The median and the robust sigma of the finite values of a group (see the top of this file).
struct Statistics {
    std::size_t count = 0;
    double median = 0.0;
    double sigma = 0.0;
};

/// The statistics of the finite values.
[[nodiscard]] Statistics statistics_of(std::vector<double> values);

/// Which group each frame is in (per filter, or all in group 0), and the name of each group.
struct Grouping {
    std::vector<int> group_of;
    std::vector<std::string> names;

    [[nodiscard]] int count() const noexcept { return static_cast<int>(names.size()); }
};

/// The frames in groups by their filter names (frames without one form a group named "") or all
/// in one group.
[[nodiscard]] Grouping group_frames(const std::vector<std::string>& filters, bool per_filter);

/// The statistics of each group of values (per frame).
[[nodiscard]] std::vector<Statistics> group_statistics(const std::vector<double>& values,
                                                       const Grouping& grouping);

enum class Side { above, below };
enum class LimitKind { value, factor, sigmas, worst };

struct Rule {
    Measure measure = Measure::fwhm;
    Side side = Side::above;
    LimitKind kind = LimitKind::value;
    /// The limit (value), the factor of the median (factor), k (sigmas) or n in % (worst).
    double amount = 0.0;
    bool on = true;

    friend bool operator==(const Rule&, const Rule&) = default;
};

/// The most rules a review holds.
inline constexpr std::size_t most_rules = 32;

/// What a new rule of a measure starts with: above or below as worse frames lie, k = 2 sigmas.
[[nodiscard]] Rule default_rule(Measure measure);
/// The rule as text, and back (none for text that is no rule).
[[nodiscard]] std::string rule_identifier(const Rule& rule);
[[nodiscard]] std::optional<Rule> rule_from_identifier(std::string_view key);
/// Rules as one text, each rule_identifier, joined by "; "; and back: the parts that are no rule
/// are left out, as are rules beyond most_rules.
[[nodiscard]] std::string rules_text(const std::vector<Rule>& rules);
[[nodiscard]] std::vector<Rule> rules_of_text(std::string_view text);
/// The amounts a rule of a kind may take.
[[nodiscard]] double least_amount(LimitKind kind) noexcept;
[[nodiscard]] double most_amount(LimitKind kind) noexcept;

/// The limit of a rule in a group of these statistics and these finite values sorted ascending;
/// NaN where the group has no value (or a factor of a median that is not finite).
[[nodiscard]] double limit_of(const Rule& rule, const Statistics& statistics,
                              const std::vector<double>& sorted);
/// Whether a value lies beyond the limit on the rule's side (never for values that are not
/// finite).
[[nodiscard]] bool beyond(const Rule& rule, double value, double limit) noexcept;
/// The amount for which the rule's limit lies at value in that group, within the kind's range
/// (for dragging the line of a limit).
[[nodiscard]] double amount_at(const Rule& rule, double value, const Statistics& statistics,
                               const std::vector<double>& sorted);

/// What the rules do to the frames.
struct RuleOutcome {
    /// Per frame, the rules (bit k for rule k) that reject it.
    std::vector<std::uint32_t> rejecting;
    /// Per rule, the frames it rejects, and those it alone rejects.
    std::vector<int> rejects;
    std::vector<int> only;
    /// The frames rejected by any rule.
    int total = 0;
    /// Per rule and group, the limit (NaN where there is none).
    std::vector<std::vector<double>> limits;
};

/// Applies the rules (those that are off reject nothing but get their limits) to the frames.
[[nodiscard]] RuleOutcome apply_rules(const std::vector<Rule>& rules, const MeasureTable& values,
                                      const Grouping& grouping);

/// How a frame is marked by hand.
enum class HandMark { none, kept, rejected };

/// Whether a frame is rejected: by hand, or by a rule where the hand does not keep it.
[[nodiscard]] constexpr bool combined_rejection(HandMark hand, std::uint32_t rules) noexcept {
    return hand == HandMark::rejected || (hand == HandMark::none && rules != 0);
}

} // namespace starbench::review
