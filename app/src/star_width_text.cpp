// SPDX-License-Identifier: GPL-3.0-or-later

#include "star_width_text.h"

#include <QCoreApplication>

#include <cmath>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::StarWidthText)
};

QString width_text(double value) { return QString::number(value, 'g', 4); }

} // namespace

QString star_width_message(const StarWidth& width) {
    const QString fwhm = width_text(width.fwhm);
    switch (width.source) {
    case StarWidthSource::none:
        return {};
    case StarWidthSource::given:
        return std::isfinite(width.measured)
                   ? Texts::tr("%1 px, set by hand; the stars measure %2 px")
                         .arg(fwhm, width_text(width.measured))
                   : Texts::tr("%1 px, set by hand").arg(fwhm);
    case StarWidthSource::measured:
        return Texts::tr("%1 px, %2 × the %3 px measured on %n star(s)", nullptr,
                         static_cast<int>(width.stars))
            .arg(fwhm, width_text(automatic_star_width_factor), width_text(width.measured));
    case StarWidthSource::too_few_stars:
        return Texts::tr("%1 px: too few stars to measure (%n found)", nullptr,
                         static_cast<int>(width.stars))
            .arg(fwhm);
    case StarWidthSource::raw_colour:
        return Texts::tr("%1 px for raw colour frames, not measured").arg(fwhm);
    }
    return fwhm;
}

QString star_width_warning(const StarWidth& width) {
    if (width.warning.empty()) {
        return {};
    }
    return Texts::tr("The sharpest stars to keep, %1 px, are wider than the stars measure "
                     "(%2 px): the cores of sharp stars may be taken for defects.")
        .arg(width_text(width.fwhm), width_text(width.measured));
}

QString star_fwhm_problem(double fwhm) {
    if (fwhm == automatic_star_fwhm || (std::isfinite(fwhm) && fwhm >= 0.5)) {
        return {};
    }
    return Texts::tr("Sharpest stars: Automatic (0) or a FWHM of 0.5 px or more.");
}

} // namespace starbench::app
