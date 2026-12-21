// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_rules.h"

#include <QCoreApplication>

#include <cmath>
#include <string>

namespace starbench::app::review {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(FrameReviewRules)
};

namespace engine = ::starbench::review;

QString number_text(double value) { return QString::number(value, 'g', 4); }

engine::Grouping engine_grouping(const Grouping& grouping) {
    engine::Grouping converted;
    converted.group_of = grouping.group_of;
    for (const QString& name : grouping.names) {
        converted.names.push_back(name.toStdString());
    }
    return converted;
}

} // namespace

QString measure_key(Measure measure) {
    const std::string_view key = engine::measure_identifier(measure);
    return QString::fromLatin1(key.data(), static_cast<qsizetype>(key.size()));
}

std::optional<Measure> measure_of_key(const QString& key) {
    return engine::measure_from_identifier(key.toStdString());
}

QString measure_name(Measure measure) {
    switch (measure) {
    case Measure::fwhm:
        return Texts::tr("FWHM");
    case Measure::eccentricity:
        return Texts::tr("Eccentricity");
    case Measure::stars:
        return Texts::tr("Stars");
    case Measure::background:
        return Texts::tr("Background");
    case Measure::noise:
        return Texts::tr("Noise");
    case Measure::weight:
        return Texts::tr("Weight");
    case Measure::psf_weight:
        return Texts::tr("PSF Weight");
    case Measure::psf_snr:
        return Texts::tr("PSF SNR");
    case Measure::airmass:
        return Texts::tr("Airmass");
    case Measure::focus_temperature:
        return Texts::tr("Focuser Temp.");
    }
    return {};
}

QString measure_title(Measure measure) {
    switch (measure) {
    case Measure::fwhm:
        return Texts::tr("FWHM (pixels)");
    case Measure::focus_temperature:
        return Texts::tr("Focuser temperature (°C)");
    default:
        return measure_name(measure);
    }
}

QString measure_unit(Measure measure) {
    switch (measure) {
    case Measure::fwhm:
        return Texts::tr(" px");
    case Measure::focus_temperature:
        return Texts::tr(" °C");
    default:
        return {};
    }
}

QString measure_value_text(Measure measure, double value) {
    if (!std::isfinite(value)) {
        return {};
    }
    switch (measure) {
    case Measure::fwhm:
    case Measure::eccentricity:
    case Measure::weight:
    case Measure::airmass:
        return QString::number(value, 'f', 2);
    case Measure::stars:
        return QString::number(std::llround(value));
    case Measure::focus_temperature:
        return QString::number(value, 'f', 1);
    default:
        return number_text(value);
    }
}

Grouping group_frames(const QStringList& filters, bool per_filter) {
    std::vector<std::string> names;
    for (const QString& filter : filters) {
        names.push_back(filter.toStdString());
    }
    const engine::Grouping found = engine::group_frames(names, per_filter);
    Grouping grouping;
    grouping.group_of = found.group_of;
    for (const std::string& name : found.names) {
        grouping.names << QString::fromStdString(name);
    }
    return grouping;
}

std::vector<Statistics> group_statistics(const std::vector<double>& values,
                                         const Grouping& grouping) {
    return engine::group_statistics(values, engine_grouping(grouping));
}

QString rule_text(const Rule& rule) {
    const QString name = measure_name(rule.measure);
    const QString amount = number_text(rule.amount);
    const bool above = rule.side == Side::above;
    switch (rule.kind) {
    case LimitKind::value:
        return (above ? Texts::tr("%1 above %2%3") : Texts::tr("%1 below %2%3"))
            .arg(name, amount, measure_unit(rule.measure));
    case LimitKind::factor:
        return (above ? Texts::tr("%1 above %2 × the median")
                      : Texts::tr("%1 below %2 × the median"))
            .arg(name, amount);
    case LimitKind::sigmas:
        return (above ? Texts::tr("%1 above the median + %2 σ")
                      : Texts::tr("%1 below the median − %2 σ"))
            .arg(name, amount);
    case LimitKind::worst:
        return (above ? Texts::tr("%1: the worst %2 % above")
                      : Texts::tr("%1: the worst %2 % below"))
            .arg(name, amount);
    }
    return name;
}

QString rule_key(const Rule& rule) { return QString::fromStdString(engine::rule_identifier(rule)); }

std::optional<Rule> rule_of_key(const QString& key) {
    return engine::rule_from_identifier(key.toStdString());
}

RuleOutcome apply_rules(const std::vector<Rule>& rules, const MeasureTable& values,
                        const Grouping& grouping) {
    return engine::apply_rules(rules, values, engine_grouping(grouping));
}

} // namespace starbench::app::review
