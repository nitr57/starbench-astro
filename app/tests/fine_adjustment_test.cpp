// SPDX-License-Identifier: GPL-3.0-or-later

// The fine adjustment of the form of generalised_hyperbolic_stretch: a change relative to the
// value where a drag started, kept in range and between the neighbouring handles, the slider
// that springs back, the throw, the arrow keys, and the parameters that the curve does not use.

#include "app_test_support.h"
#include "file_io.h"
#include "fine_adjustment.h"
#include "parameter_form.h"

#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <QAbstractButton>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QListView>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTest>

#include <cmath>
#include <string>

using Catch::Matchers::WithinAbs;
using starbench::app::FineAdjustment;
using starbench::app::ParameterForm;
using starbench::app::test::process;

namespace {

/// The form of the hyperbolic stretch, shown, with its fine adjustment and the section of the
/// points that holds it unfolded.
struct FineForm {
    FineForm() : form(process("generalised_hyperbolic_stretch").declaration()) {
        form.fold_section(QStringLiteral("Points"), false);
        form.resize(460, 620);
        form.show();
        REQUIRE(QTest::qWaitForWindowExposed(&form));
        fine = form.fine_adjustment();
        REQUIRE(fine != nullptr);
    }

    [[nodiscard]] QDoubleSpinBox* box(const char* identifier) const {
        auto* spin = form.findChild<QDoubleSpinBox*>(QString::fromLatin1(identifier));
        REQUIRE(spin != nullptr);
        return spin;
    }

    [[nodiscard]] double value(const char* identifier) const {
        return form.parameters().real(identifier);
    }

    /// Holds the slider at the position (of -1000 to 1000) as a drag does.
    void hold(int position) const {
        if (!fine->slider()->isSliderDown()) {
            fine->slider()->setSliderDown(true);
        }
        fine->slider()->setValue(position);
    }

    void let_go() const { fine->slider()->setSliderDown(false); }

    ParameterForm form;
    FineAdjustment* fine = nullptr;
};

} // namespace

TEST_CASE("fine adjustment: only the hyperbolic stretch has one, for every real parameter",
          "[app][fine_adjustment]") {
    CHECK(ParameterForm(process("midtone_stretch").declaration()).fine_adjustment() == nullptr);
    CHECK(ParameterForm(process("arcsinh_stretch").declaration()).fine_adjustment() == nullptr);
    FineForm fixture;
    const auto& declaration = fixture.form.declaration();
    // Those of all channels are listed; those of the single channels' own stretches follow the
    // target of the stretch editor.
    auto* list = qobject_cast<QListView*>(fixture.fine->parameter_box()->view());
    REQUIRE(list != nullptr);
    int real = 0;
    int listed = 0;
    for (const auto& parameter : declaration.parameters) {
        if (std::holds_alternative<starbench::RealParameter>(parameter.kind)) {
            REQUIRE(real < fixture.fine->parameter_box()->count());
            const bool own = parameter.identifier.ends_with("_red") ||
                             parameter.identifier.ends_with("_green") ||
                             parameter.identifier.ends_with("_blue");
            CHECK(list->isRowHidden(real) == own);
            if (!own) {
                CHECK(fixture.fine->parameter_box()->itemText(real) ==
                      starbench::app::to_qstring(parameter.label));
                ++listed;
            }
            ++real;
        }
    }
    CHECK(fixture.fine->parameter_box()->count() == real);
    CHECK(listed == 6);
    // The throws in decades; it starts on the symmetry point with ±0.01 %.
    QStringList throws;
    for (int i = 0; i < fixture.fine->throw_box()->count(); ++i) {
        throws << fixture.fine->throw_box()->itemText(i);
    }
    CHECK(throws == QStringList{QStringLiteral("±10 %"), QStringLiteral("±1 %"),
                                QStringLiteral("±0.1 %"), QStringLiteral("±0.01 %"),
                                QStringLiteral("±0.001 %")});
    CHECK(fixture.fine->throw_index() == 3U);
    CHECK(fixture.fine->parameter() == "symmetry_point");
    // The fine adjustment is the last row of the section of the points, which folds it away with
    // the points and starts folded.
    CHECK(ParameterForm(process("generalised_hyperbolic_stretch").declaration())
              .section_folded(QStringLiteral("Points")));
    CHECK(fixture.fine->isVisible());
    auto* grid = fixture.form.findChild<QGridLayout*>(QStringLiteral("rows"));
    REQUIRE(grid != nullptr);
    const auto row_of = [&](QWidget* widget) {
        int row = 0;
        int column = 0;
        int rows = 0;
        int columns = 0;
        grid->getItemPosition(grid->indexOf(widget), &row, &column, &rows, &columns);
        return row;
    };
    const int fine_row = row_of(fixture.fine);
    // After the black points of all channels and of the single channels, of which one is shown.
    CHECK(fine_row ==
          row_of(fixture.form.findChild<QWidget*>(QStringLiteral("black_point_blue"))) + 1);
    CHECK(fine_row + 1 ==
          row_of(fixture.form.section_header(QStringLiteral("Colour and inverse"))));
    fixture.form.fold_section(QStringLiteral("Points"), true);
    CHECK_FALSE(fixture.fine->isVisible());
    fixture.form.fold_section(QStringLiteral("Points"), false);
    CHECK(fixture.fine->isVisible());
}

TEST_CASE("fine adjustment: a drag changes the value from where it started and springs back",
          "[app][fine_adjustment]") {
    FineForm fixture;
    QSignalSpy changed(&fixture.form, &ParameterForm::changed);
    fixture.box("stretch_factor")->setValue(5.0);
    fixture.fine->set_parameter("stretch_factor");
    fixture.fine->set_parameter("stretch_factor");
    fixture.fine->set_throw_index(1);
    REQUIRE(fixture.fine->parameter() == "stretch_factor");
    // ±1 % of 0 to 20.
    CHECK_THAT(fixture.fine->throw_amount(), WithinAbs(0.2, 1e-15));
    CHECK(fixture.fine->slider()->toolTip().contains(QStringLiteral("±0.2")));

    fixture.hold(500);
    CHECK_THAT(fixture.value("stretch_factor"), WithinAbs(5.1, 1e-12));
    // The field follows while the slider is held.
    CHECK_THAT(fixture.box("stretch_factor")->value(), WithinAbs(5.1, 1e-12));
    // Relative to the start of the drag, not to the value it set a moment ago.
    fixture.hold(-1000);
    CHECK_THAT(fixture.value("stretch_factor"), WithinAbs(4.8, 1e-12));
    fixture.hold(1000);
    CHECK_THAT(fixture.value("stretch_factor"), WithinAbs(5.2, 1e-12));
    fixture.let_go();
    // The value stays, the slider is back in its centre.
    CHECK(fixture.fine->slider()->value() == 0);
    CHECK_THAT(fixture.value("stretch_factor"), WithinAbs(5.2, 1e-12));
    CHECK(changed.count() >= 4);
    // The next drag starts from there.
    fixture.hold(250);
    CHECK_THAT(fixture.value("stretch_factor"), WithinAbs(5.25, 1e-12));
    fixture.let_go();

    // A finer throw: ±0.001 % of 0 to 20 is ±0.0002, finer than the field's three decimals,
    // and kept.
    fixture.fine->set_throw_index(4);
    CHECK_THAT(fixture.fine->throw_amount(), WithinAbs(0.0002, 1e-15));
    fixture.hold(500);
    CHECK_THAT(fixture.value("stretch_factor"), WithinAbs(5.2501, 1e-12));
    fixture.let_go();

    // The value stays within the range of the parameter.
    fixture.box("stretch_factor")->setValue(19.9);
    fixture.fine->set_throw_index(0);
    fixture.hold(1000);
    CHECK(fixture.value("stretch_factor") == 20.0);
    fixture.let_go();
    fixture.box("stretch_factor")->setValue(0.1);
    fixture.hold(-1000);
    CHECK(fixture.value("stretch_factor") == 0.0);
    fixture.let_go();
}

TEST_CASE("fine adjustment: the arrow keys nudge by a hundredth of the throw",
          "[app][fine_adjustment]") {
    FineForm fixture;
    fixture.fine->set_parameter("symmetry_point");
    fixture.box("symmetry_point")->setValue(0.5);
    // ±0.1 % of 0 to 1: a key moves it by 0.00001.
    fixture.fine->set_throw_index(2);
    fixture.fine->slider()->setFocus();
    QTest::keyClick(fixture.fine->slider(), Qt::Key_Right);
    CHECK_THAT(fixture.value("symmetry_point"), WithinAbs(0.50001, 1e-12));
    QTest::keyClick(fixture.fine->slider(), Qt::Key_Right);
    CHECK_THAT(fixture.value("symmetry_point"), WithinAbs(0.50002, 1e-12));
    QTest::keyClick(fixture.fine->slider(), Qt::Key_Left);
    CHECK_THAT(fixture.value("symmetry_point"), WithinAbs(0.50001, 1e-12));
    CHECK(fixture.fine->slider()->value() == 0);
    // Seven decimals: with ±0.001 % a key moves it by 0.0000001.
    fixture.fine->set_throw_index(4);
    QTest::keyClick(fixture.fine->slider(), Qt::Key_Right);
    CHECK_THAT(fixture.value("symmetry_point"), WithinAbs(0.5000101, 1e-12));
    CHECK(fixture.box("symmetry_point")->text().contains(QStringLiteral("0.5000101")));
    // Page and Home keys and the wheel leave it.
    QTest::keyClick(fixture.fine->slider(), Qt::Key_PageUp);
    QTest::keyClick(fixture.fine->slider(), Qt::Key_End);
    CHECK_THAT(fixture.value("symmetry_point"), WithinAbs(0.5000101, 1e-12));
    CHECK(fixture.fine->slider()->value() == 0);
}

TEST_CASE("fine adjustment: the points stay in order and unused parameters cannot be chosen",
          "[app][fine_adjustment]") {
    FineForm fixture;
    fixture.box("highlight_protection")->setValue(0.3);
    fixture.box("symmetry_point")->setValue(0.29);
    fixture.box("shadow_protection")->setValue(0.2);
    fixture.fine->set_parameter("symmetry_point");
    fixture.fine->set_throw_index(0);
    fixture.hold(1000);
    CHECK(fixture.value("symmetry_point") == 0.3);
    fixture.hold(-1000);
    CHECK(fixture.value("symmetry_point") == 0.2);
    fixture.let_go();
    CHECK_FALSE(process("generalised_hyperbolic_stretch").check(fixture.form.parameters()));

    // With the linear curve only the black point applies.
    auto* curve = fixture.form.findChild<QComboBox*>(QStringLiteral("curve"));
    REQUIRE(curve != nullptr);
    curve->setCurrentIndex(curve->findData(QStringLiteral("linear")));
    auto* model = qobject_cast<QStandardItemModel*>(fixture.fine->parameter_box()->model());
    REQUIRE(model != nullptr);
    for (int i = 0; i < model->rowCount(); ++i) {
        CAPTURE(i);
        CHECK(model->item(i)->isEnabled() ==
              (fixture.fine->parameter_box()->itemData(i).toString() ==
               QStringLiteral("black_point")));
    }
    CHECK_FALSE(fixture.fine->slider()->isEnabled());
    const double before = fixture.value("symmetry_point");
    QTest::keyClick(fixture.fine->slider(), Qt::Key_Right);
    CHECK(fixture.value("symmetry_point") == before);
    fixture.fine->set_parameter("black_point");
    CHECK(fixture.fine->slider()->isEnabled());
    fixture.fine->set_throw_index(3);
    fixture.hold(1000);
    CHECK_THAT(fixture.value("black_point"), WithinAbs(0.0001, 1e-12));
    fixture.let_go();
}
