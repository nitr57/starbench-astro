// SPDX-License-Identifier: GPL-3.0-or-later

// How the program writes and reads numbers in its fields: as the engine, the command line and the
// help texts do, with a point as decimal separator and without group separators, whatever the
// system's locale is. A comma typed as decimal separator is read as a point.

#pragma once

#include <QDoubleSpinBox>
#include <QLocale>
#include <QSpinBox>
#include <QString>

namespace starbench::app {

/// The locale of numbers in fields: the C locale, without group separators, which it also
/// refuses when reading.
[[nodiscard]] QLocale number_locale();

/// Text typed into a number field, as number_locale reads it: every comma becomes a point.
[[nodiscard]] QString typed_number(QString text);

/// A spin box for real numbers in number_locale that takes a comma as decimal separator.
class DecimalSpinBox : public QDoubleSpinBox {
  public:
    explicit DecimalSpinBox(QWidget* parent = nullptr);

    [[nodiscard]] QValidator::State validate(QString& text, int& position) const override;
    [[nodiscard]] double valueFromText(const QString& text) const override;
};

/// A spin box for whole numbers in number_locale.
class WholeSpinBox : public QSpinBox {
  public:
    explicit WholeSpinBox(QWidget* parent = nullptr);
};

} // namespace starbench::app
