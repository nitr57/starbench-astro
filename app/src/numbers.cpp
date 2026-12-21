// SPDX-License-Identifier: GPL-3.0-or-later

#include "numbers.h"

namespace starbench::app {

QLocale number_locale() {
    QLocale locale = QLocale::c();
    locale.setNumberOptions(QLocale::OmitGroupSeparator | QLocale::RejectGroupSeparator);
    return locale;
}

QString typed_number(QString text) { return text.replace(QLatin1Char(','), QLatin1Char('.')); }

DecimalSpinBox::DecimalSpinBox(QWidget* parent) : QDoubleSpinBox(parent) {
    setLocale(number_locale());
}

QValidator::State DecimalSpinBox::validate(QString& text, int& position) const {
    // The editor takes the text as changed here, so a typed comma shows as a point at once.
    text = typed_number(text);
    return QDoubleSpinBox::validate(text, position);
}

double DecimalSpinBox::valueFromText(const QString& text) const {
    return QDoubleSpinBox::valueFromText(typed_number(text));
}

WholeSpinBox::WholeSpinBox(QWidget* parent) : QSpinBox(parent) { setLocale(number_locale()); }

} // namespace starbench::app
