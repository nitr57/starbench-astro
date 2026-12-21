// SPDX-License-Identifier: GPL-3.0-or-later

// Numbers in fields: a point as decimal separator and no group separators in the parameter forms
// and the settings dialog, whatever the locale; a typed comma is read as a point.

#include "app_test_support.h"
#include "numbers.h"
#include "parameter_form.h"
#include "settings_dialog.h"

#include <catch2/catch_test_macros.hpp>

#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTest>

namespace {

/// Makes German, which writes "0,25" and "12.345", the default locale while it lives.
struct GermanLocale {
    GermanLocale() : before(QLocale()) {
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    }
    ~GermanLocale() { QLocale::setDefault(before); }
    GermanLocale(const GermanLocale&) = delete;
    GermanLocale& operator=(const GermanLocale&) = delete;
    GermanLocale(GermanLocale&&) = delete;
    GermanLocale& operator=(GermanLocale&&) = delete;
    QLocale before;
};

/// Replaces the text of the spin box by typing, and ends the editing with Return.
void type_into(QAbstractSpinBox& spin, const QString& text) {
    spin.setFocus();
    QLineEdit* editor = spin.findChild<QLineEdit*>();
    REQUIRE(editor != nullptr);
    editor->selectAll();
    QTest::keyClicks(editor, text);
    QTest::keyClick(editor, Qt::Key_Return);
}

} // namespace

TEST_CASE("numbers: the C locale without group separators, and a comma read as a point",
          "[app][numbers]") {
    const GermanLocale german;
    REQUIRE(QLocale().toString(0.25) == QStringLiteral("0,25"));
    using starbench::app::number_locale;
    using starbench::app::typed_number;
    CHECK(number_locale().toString(0.25, 'f', 2) == QStringLiteral("0.25"));
    CHECK(number_locale().toString(12345.5, 'f', 1) == QStringLiteral("12345.5"));
    CHECK(typed_number(QStringLiteral("0,25")) == QStringLiteral("0.25"));

    starbench::app::WholeSpinBox whole;
    whole.setRange(0, 100000);
    whole.setValue(12345);
    CHECK(whole.text() == QStringLiteral("12345"));
    starbench::app::DecimalSpinBox decimal;
    decimal.setDecimals(3);
    decimal.setRange(0.0, 100000.0);
    decimal.setValue(12345.25);
    CHECK(decimal.text() == QStringLiteral("12345.250"));
}

TEST_CASE("numbers: parameter forms show and take numbers with a point", "[app][numbers]") {
    const GermanLocale german;
    const auto& process = starbench::app::test::process("midtone_stretch");
    starbench::app::ParameterForm form(process.declaration());
    form.show();
    REQUIRE(QTest::qWaitForWindowExposed(&form));
    auto* spin = form.findChild<QDoubleSpinBox*>(QStringLiteral("midtone"));
    REQUIRE(spin != nullptr);
    CHECK(spin->text() == QStringLiteral("0.500000"));

    // A comma typed as decimal separator is taken, and shows as a point.
    type_into(*spin, QStringLiteral("0,25"));
    CHECK(spin->value() == 0.25);
    CHECK(spin->text() == QStringLiteral("0.250000"));
    CHECK(form.parameters().real("midtone") == 0.25);
    CHECK(form.problems().isEmpty());
    type_into(*spin, QStringLiteral("0.125"));
    CHECK(spin->value() == 0.125);

    // A number outside the range, typed with a comma, gets the engine's reason, which writes
    // numbers with a point as well.
    spin->setFocus();
    QLineEdit* editor = spin->findChild<QLineEdit*>();
    editor->selectAll();
    QTest::keyClicks(editor, QStringLiteral("1,5"));
    REQUIRE(form.problems().size() == 1);
    CHECK(form.problems().front().startsWith(QStringLiteral("Midtone: ")));
    CHECK(form.problems().front().contains(QStringLiteral("0.9999")));
    CHECK_FALSE(form.problems().front().contains(QStringLiteral("0,9999")));
    form.reset();
    CHECK(form.problems().isEmpty());
}

TEST_CASE("numbers: the settings dialog shows and takes numbers with a point", "[app][numbers]") {
    const GermanLocale german;
    starbench::app::test::TestSettings test(QStringLiteral("numbers"));
    starbench::app::HistoryChoice choice = test.settings.history();
    choice.memory_budget = std::size_t{3} << 29U; // 1.5 GiB
    test.settings.set_history(choice);
    starbench::app::SettingsDialog dialog(test.settings);
    dialog.show();
    REQUIRE(QTest::qWaitForWindowExposed(&dialog));
    auto* memory = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("history_memory_budget"));
    REQUIRE(memory != nullptr);
    CHECK(memory->text() == QStringLiteral("1.5 GiB"));
    type_into(*memory, QStringLiteral("2,5"));
    CHECK(memory->value() == 2.5);
    CHECK(memory->text() == QStringLiteral("2.5 GiB"));
    // The sentences of the dialog write their numbers alike.
    bool point = false;
    for (const QLabel* label : dialog.findChildren<QLabel*>()) {
        CHECK_FALSE(label->text().contains(QRegularExpression(QStringLiteral("\\d,\\d"))));
        point = point || label->text().contains(QRegularExpression(QStringLiteral("\\d\\.\\d")));
    }
    CHECK(point);
}
