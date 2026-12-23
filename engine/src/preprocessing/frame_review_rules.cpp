// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/frame_review_rules.h>

#include <starbench/psf_signal.h>

#include "frames/acquisition.h"
#include "text/number_text.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <variant>

namespace starbench::review {

namespace {

/// 1.4826 times the median absolute deviation is the standard deviation of normal values.
constexpr double mad_to_sigma = 1.4826;

double nan() { return std::numeric_limits<double>::quiet_NaN(); }

/// The median of sorted values.
double median_of_sorted(const std::vector<double>& sorted) {
    const std::size_t n = sorted.size();
    if (n == 0) {
        return nan();
    }
    return n % 2 == 1 ? sorted[n / 2] : 0.5 * (sorted[n / 2 - 1] + sorted[n / 2]);
}

const char* side_key(Side side) { return side == Side::above ? "above" : "below"; }

const char* kind_key(LimitKind kind) {
    switch (kind) {
    case LimitKind::value:
        return "value";
    case LimitKind::factor:
        return "factor";
    case LimitKind::sigmas:
        return "sigmas";
    case LimitKind::worst:
        return "worst";
    }
    return "value";
}

bool same_letters(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto lower = [](char c) {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        };
        if (lower(a[i]) != lower(b[i])) {
            return false;
        }
    }
    return true;
}

/// A number from text in the C locale, white space around it allowed; nothing for other text.
std::optional<double> number_of(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);
    }
    // parse_real, not std::from_chars: its floating-point overloads are missing from some
    // standard libraries (libc++).
    return detail::parse_real(text);
}

/// The first keyword of that name (letter case ignored) as a number; NaN where there is none.
double keyword_number(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (!same_letters(keyword.name, name)) {
            continue;
        }
        if (const auto* number = std::get_if<double>(&keyword.value)) {
            return *number;
        }
        if (const auto* whole = std::get_if<std::int64_t>(&keyword.value)) {
            return static_cast<double>(*whole);
        }
        if (const auto* text = std::get_if<std::string>(&keyword.value)) {
            return number_of(*text).value_or(nan());
        }
        return nan();
    }
    return nan();
}

/// The words of text between spaces.
std::vector<std::string_view> words_of(std::string_view text) {
    std::vector<std::string_view> words;
    std::size_t start = 0;
    while (start < text.size()) {
        while (start < text.size() && text[start] == ' ') {
            ++start;
        }
        std::size_t end = start;
        while (end < text.size() && text[end] != ' ') {
            ++end;
        }
        if (end > start) {
            words.push_back(text.substr(start, end - start));
        }
        start = end;
    }
    return words;
}

/// The finite values of each group, sorted ascending.
std::vector<std::vector<double>> sorted_groups(const std::vector<double>& values,
                                               const Grouping& grouping) {
    std::vector<std::vector<double>> groups(static_cast<std::size_t>(grouping.count()));
    for (std::size_t frame = 0; frame < values.size() && frame < grouping.group_of.size();
         ++frame) {
        if (std::isfinite(values[frame])) {
            groups[static_cast<std::size_t>(grouping.group_of[frame])].push_back(values[frame]);
        }
    }
    for (auto& group : groups) {
        std::sort(group.begin(), group.end());
    }
    return groups;
}

} // namespace

std::array<Measure, measure_count> all_measures() noexcept {
    return {Measure::fwhm,    Measure::eccentricity,     Measure::stars,      Measure::background,
            Measure::noise,   Measure::weight,           Measure::psf_weight, Measure::psf_snr,
            Measure::airmass, Measure::focus_temperature};
}

std::string_view measure_identifier(Measure measure) noexcept {
    switch (measure) {
    case Measure::fwhm:
        return "fwhm";
    case Measure::eccentricity:
        return "eccentricity";
    case Measure::stars:
        return "stars";
    case Measure::background:
        return "background";
    case Measure::noise:
        return "noise";
    case Measure::weight:
        return "weight";
    case Measure::psf_weight:
        return "psf_weight";
    case Measure::psf_snr:
        return "psf_snr";
    case Measure::airmass:
        return "airmass";
    case Measure::focus_temperature:
        return "focus_temperature";
    }
    return {};
}

std::optional<Measure> measure_from_identifier(std::string_view key) {
    for (const Measure measure : all_measures()) {
        if (measure_identifier(measure) == key) {
            return measure;
        }
    }
    return std::nullopt;
}

bool from_header(Measure measure) noexcept {
    return measure == Measure::psf_weight || measure == Measure::psf_snr ||
           measure == Measure::airmass || measure == Measure::focus_temperature;
}

double airmass_of(const ImageMetadata& metadata) {
    const double given = keyword_number(metadata, "AIRMASS");
    if (std::isfinite(given) && given >= 1.0) {
        return given;
    }
    double altitude = keyword_number(metadata, "CENTALT");
    if (!std::isfinite(altitude)) {
        altitude = keyword_number(metadata, "OBJCTALT");
    }
    if (!(altitude > 0.0 && altitude <= 90.0)) {
        return nan();
    }
    const double degrees = altitude + 244.0 / (165.0 + 47.0 * std::pow(altitude, 1.1));
    return 1.0 / std::sin(degrees * std::numbers::pi / 180.0);
}

double formula_exposure(const ImageMetadata& metadata) {
    return detail::total_exposure(metadata).value_or(nan());
}

HeaderMeasures header_measures(const ImageMetadata& metadata, std::size_t channels,
                               bool cfa_pattern, double measured_noise) {
    HeaderMeasures measures;
    measures.psf_weight = nan();
    measures.psf_snr = nan();
    measures.airmass = airmass_of(metadata);
    measures.focus_temperature = keyword_number(metadata, "FOCTEMP");
    if (!std::isfinite(measures.focus_temperature)) {
        measures.focus_temperature = keyword_number(metadata, "FOCUSTEM");
    }
    const auto signal = read_psf_signal(metadata, channels);
    if (!signal || signal->channels.empty()) {
        return measures;
    }
    double weight = 0.0;
    double snr = 0.0;
    const std::size_t count = signal->channels.size();
    for (std::size_t channel = 0; channel < count; ++channel) {
        const std::string name = (channel < 10 ? "NOISE0" : "NOISE") + std::to_string(channel);
        double noise = keyword_number(metadata, name);
        if (!(noise > 0.0) && count == 1 && !cfa_pattern) {
            noise = measured_noise;
        }
        if (!(noise > 0.0) || !std::isfinite(noise)) {
            return measures;
        }
        weight += psf_signal_weight(signal->channels[channel], noise);
        snr += psf_snr(signal->channels[channel], noise);
    }
    measures.psf_weight = weight / static_cast<double>(count);
    measures.psf_snr = snr / static_cast<double>(count);
    return measures;
}

Statistics statistics_of(std::vector<double> values) {
    std::erase_if(values, [](double value) { return !std::isfinite(value); });
    Statistics statistics;
    statistics.count = values.size();
    if (values.empty()) {
        statistics.median = nan();
        statistics.sigma = nan();
        return statistics;
    }
    std::sort(values.begin(), values.end());
    statistics.median = median_of_sorted(values);
    for (double& value : values) {
        value = std::abs(value - statistics.median);
    }
    std::sort(values.begin(), values.end());
    statistics.sigma = mad_to_sigma * median_of_sorted(values);
    return statistics;
}

Grouping group_frames(const std::vector<std::string>& filters, bool per_filter) {
    Grouping grouping;
    grouping.group_of.assign(filters.size(), 0);
    if (!per_filter) {
        grouping.names.emplace_back();
        return grouping;
    }
    std::map<std::string, int> index;
    for (std::size_t frame = 0; frame < filters.size(); ++frame) {
        const std::string& name = filters[frame];
        auto found = index.find(name);
        if (found == index.end()) {
            found = index.emplace(name, static_cast<int>(grouping.names.size())).first;
            grouping.names.push_back(name);
        }
        grouping.group_of[frame] = found->second;
    }
    if (grouping.names.empty()) {
        grouping.names.emplace_back();
    }
    return grouping;
}

std::vector<Statistics> group_statistics(const std::vector<double>& values,
                                         const Grouping& grouping) {
    std::vector<Statistics> result;
    for (std::vector<double>& group : sorted_groups(values, grouping)) {
        result.push_back(statistics_of(std::move(group)));
    }
    return result;
}

Rule default_rule(Measure measure) {
    Rule rule;
    rule.measure = measure;
    rule.kind = LimitKind::sigmas;
    rule.amount = 2.0;
    switch (measure) {
    case Measure::stars:
    case Measure::weight:
    case Measure::psf_weight:
    case Measure::psf_snr:
        rule.side = Side::below;
        break;
    default:
        rule.side = Side::above;
        break;
    }
    return rule;
}

std::string rule_identifier(const Rule& rule) {
    // Seventeen significant digits read back as the same double; in the C locale.
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                            rule.amount, std::chars_format::general, 17);
    const std::string amount =
        error == std::errc() ? std::string(buffer.data(), end) : std::string("0");
    return std::string(measure_identifier(rule.measure)) + ' ' + side_key(rule.side) + ' ' +
           kind_key(rule.kind) + ' ' + amount + ' ' + (rule.on ? "on" : "off");
}

std::optional<Rule> rule_from_identifier(std::string_view key) {
    const std::vector<std::string_view> words = words_of(key);
    if (words.size() != 5) {
        return std::nullopt;
    }
    Rule rule;
    const auto measure = measure_from_identifier(words[0]);
    if (!measure) {
        return std::nullopt;
    }
    rule.measure = *measure;
    if (words[1] == "above") {
        rule.side = Side::above;
    } else if (words[1] == "below") {
        rule.side = Side::below;
    } else {
        return std::nullopt;
    }
    bool kind_found = false;
    for (const LimitKind kind :
         {LimitKind::value, LimitKind::factor, LimitKind::sigmas, LimitKind::worst}) {
        if (words[2] == kind_key(kind)) {
            rule.kind = kind;
            kind_found = true;
        }
    }
    if (!kind_found) {
        return std::nullopt;
    }
    const auto amount = number_of(words[3]);
    if (!amount || !std::isfinite(*amount)) {
        return std::nullopt;
    }
    rule.amount = std::clamp(*amount, least_amount(rule.kind), most_amount(rule.kind));
    if (words[4] == "on") {
        rule.on = true;
    } else if (words[4] == "off") {
        rule.on = false;
    } else {
        return std::nullopt;
    }
    return rule;
}

std::string rules_text(const std::vector<Rule>& rules) {
    std::string text;
    for (std::size_t k = 0; k < rules.size() && k < most_rules; ++k) {
        if (k > 0) {
            text += "; ";
        }
        text += rule_identifier(rules[k]);
    }
    return text;
}

std::vector<Rule> rules_of_text(std::string_view text) {
    std::vector<Rule> rules;
    while (!text.empty() && rules.size() < most_rules) {
        const std::size_t end = text.find(';');
        if (const auto rule = rule_from_identifier(text.substr(0, end))) {
            rules.push_back(*rule);
        }
        if (end == std::string_view::npos) {
            break;
        }
        text.remove_prefix(end + 1);
    }
    return rules;
}

double least_amount(LimitKind kind) noexcept {
    switch (kind) {
    case LimitKind::value:
        return -1e12;
    case LimitKind::factor:
        return 0.0;
    case LimitKind::sigmas:
        return -10.0;
    case LimitKind::worst:
        return 0.0;
    }
    return 0.0;
}

double most_amount(LimitKind kind) noexcept {
    switch (kind) {
    case LimitKind::value:
        return 1e12;
    case LimitKind::factor:
        return 100.0;
    case LimitKind::sigmas:
        return 10.0;
    case LimitKind::worst:
        return 99.0;
    }
    return 0.0;
}

double limit_of(const Rule& rule, const Statistics& statistics, const std::vector<double>& sorted) {
    const bool above = rule.side == Side::above;
    switch (rule.kind) {
    case LimitKind::value:
        return rule.amount;
    case LimitKind::factor:
        return statistics.count > 0 ? rule.amount * statistics.median : nan();
    case LimitKind::sigmas:
        if (statistics.count == 0) {
            return nan();
        }
        return above ? statistics.median + rule.amount * statistics.sigma
                     : statistics.median - rule.amount * statistics.sigma;
    case LimitKind::worst: {
        const std::size_t n = sorted.size();
        if (n == 0) {
            return nan();
        }
        // The frames of the share; a share that stands for a whole count of frames (as
        // amount_at gives it, 100 k / n) gives that count, though the product be a rounding
        // below it.
        const double share = static_cast<double>(n) * std::clamp(rule.amount, 0.0, 99.0) / 100.0;
        const double nearest = std::round(share);
        const auto worst = static_cast<std::size_t>(
            std::abs(share - nearest) <= 1e-9 * std::max(1.0, share) ? nearest : std::floor(share));
        if (worst == 0) {
            // Nothing is rejected: the limit lies at the worst value itself.
            return above ? sorted.back() : sorted.front();
        }
        return above ? sorted[n - worst - 1] : sorted[worst];
    }
    }
    return nan();
}

bool beyond(const Rule& rule, double value, double limit) noexcept {
    if (!std::isfinite(value) || std::isnan(limit)) {
        return false;
    }
    return rule.side == Side::above ? value > limit : value < limit;
}

double amount_at(const Rule& rule, double value, const Statistics& statistics,
                 const std::vector<double>& sorted) {
    double amount = rule.amount;
    switch (rule.kind) {
    case LimitKind::value:
        amount = value;
        break;
    case LimitKind::factor:
        if (statistics.count > 0 && statistics.median != 0.0 && std::isfinite(statistics.median)) {
            amount = value / statistics.median;
        }
        break;
    case LimitKind::sigmas:
        if (statistics.count > 0 && statistics.sigma > 0.0) {
            amount = rule.side == Side::above ? (value - statistics.median) / statistics.sigma
                                              : (statistics.median - value) / statistics.sigma;
        }
        break;
    case LimitKind::worst:
        if (!sorted.empty()) {
            const auto count =
                rule.side == Side::above
                    ? sorted.end() - std::upper_bound(sorted.begin(), sorted.end(), value)
                    : std::lower_bound(sorted.begin(), sorted.end(), value) - sorted.begin();
            amount = 100.0 * static_cast<double>(count) / static_cast<double>(sorted.size());
        }
        break;
    }
    if (!std::isfinite(amount)) {
        return rule.amount;
    }
    return std::clamp(amount, least_amount(rule.kind), most_amount(rule.kind));
}

RuleOutcome apply_rules(const std::vector<Rule>& rules, const MeasureTable& values,
                        const Grouping& grouping) {
    RuleOutcome outcome;
    const std::size_t frames = grouping.group_of.size();
    outcome.rejecting.assign(frames, 0U);
    outcome.rejects.assign(rules.size(), 0);
    outcome.only.assign(rules.size(), 0);
    outcome.limits.resize(rules.size());
    for (std::size_t k = 0; k < rules.size() && k < most_rules; ++k) {
        const Rule& rule = rules[k];
        const std::vector<double>& measured = values[static_cast<std::size_t>(rule.measure)];
        const std::vector<std::vector<double>> groups = sorted_groups(measured, grouping);
        std::vector<double>& limits = outcome.limits[k];
        for (const std::vector<double>& group : groups) {
            limits.push_back(limit_of(rule, statistics_of(group), group));
        }
        if (!rule.on) {
            continue;
        }
        for (std::size_t frame = 0; frame < frames && frame < measured.size(); ++frame) {
            const double limit = limits[static_cast<std::size_t>(grouping.group_of[frame])];
            if (beyond(rule, measured[frame], limit)) {
                outcome.rejecting[frame] |= 1U << k;
                ++outcome.rejects[k];
            }
        }
    }
    for (const std::uint32_t bits : outcome.rejecting) {
        if (bits == 0) {
            continue;
        }
        ++outcome.total;
        if ((bits & (bits - 1U)) == 0) {
            ++outcome.only[static_cast<std::size_t>(std::countr_zero(bits))];
        }
    }
    return outcome;
}

} // namespace starbench::review
