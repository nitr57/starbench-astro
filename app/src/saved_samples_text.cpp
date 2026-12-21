// SPDX-License-Identifier: GPL-3.0-or-later

#include "saved_samples_text.h"

#include <QCoreApplication>
#include <QStringList>

#include <cstddef>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::SavedSamples)
};

} // namespace

QString saved_samples_message(const SampleRangeCount& count) {
    if (count.empty()) {
        return {};
    }
    const auto figure = [](double value) { return QString::number(value, 'g', 4); };
    // A count as Qt's numerus takes it: the count itself where an int holds it, otherwise one
    // with the same last six digits, which choose the form in every language; the count shows
    // in full as %1.
    const auto form = [](std::size_t n) {
        constexpr std::size_t largest = 2'000'000'000;
        return static_cast<int>(n <= largest ? n : 1'000'000 + n % 1'000'000);
    };
    const auto number = [](std::size_t n) { return QString::number(static_cast<qulonglong>(n)); };
    QStringList parts;
    if (count.above > 0) {
        parts << Texts::tr("%1 sample(s) above 1 (the highest %2) became 1", nullptr,
                           form(count.above))
                     .arg(number(count.above), figure(count.highest));
    }
    if (count.below > 0) {
        parts << Texts::tr("%1 sample(s) below 0 (the lowest %2) became 0", nullptr,
                           form(count.below))
                     .arg(number(count.below), figure(count.lowest));
    }
    if (count.infinite > 0) {
        parts << Texts::tr("%1 infinite sample(s) became 1 or 0", nullptr, form(count.infinite))
                     .arg(number(count.infinite));
    }
    if (count.without_value > 0) {
        parts << Texts::tr("%1 sample(s) without a value became 0", nullptr,
                           form(count.without_value))
                     .arg(number(count.without_value));
    }
    return Texts::tr("The file holds integer samples, which hold 0 to 1 only, so they were "
                     "limited: %1. A floating-point format (32-bit float) keeps such samples.")
        .arg(parts.join(QStringLiteral("; ")));
}

} // namespace starbench::app
