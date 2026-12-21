// SPDX-License-Identifier: GPL-3.0-or-later

// The matrix editor of Convolution and the view of its kernel: the grid and its size around the
// centre, templates, pasted tables, the text kept word for word, the round trip from the grid
// through the text to the engine, mistakes shown as text, the keyboard, the sum; the view showing
// the kernel the computation uses, as written, and staying small and cheap for a large shape.

#include "app_test_support.h"
#include "compute_devices.h"
#include "expression_editor.h"
#include "kernel_view.h"
#include "matrix_editor.h"
#include "parameter_form.h"
#include "process_window.h"
#include "steady_text.h"

#include <starbench/convolution_kernel.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>

#include <memory>
#include <string>
#include <variant>
#include <vector>

using starbench::app::ExpressionEditor;
using starbench::app::KernelView;
using starbench::app::MatrixEditor;
using starbench::app::ParameterForm;
using starbench::app::ProcessWindow;

namespace {

const starbench::Process& convolution() { return starbench::app::test::process("convolution"); }

/// A form of Convolution with Kernel Matrix, shown, with its matrix editor.
struct MatrixForm {
    MatrixForm() : form(convolution().declaration()) {
        starbench::ParameterSet parameters = form.parameters();
        parameters.set("kernel", std::string("matrix"));
        form.set_parameters(parameters);
        form.show();
        REQUIRE(QTest::qWaitForWindowExposed(&form));
        editor = form.findChild<MatrixEditor*>(QStringLiteral("matrix"));
        REQUIRE(editor != nullptr);
    }

    /// Sets the matrix text as a preset or a process icon does.
    void set_matrix(const std::string& text) {
        starbench::ParameterSet parameters = form.parameters();
        parameters.set("matrix", text);
        form.set_parameters(parameters);
    }

    [[nodiscard]] std::string matrix() const { return form.parameters().text("matrix"); }

    /// Replaces a field's text by typing, as the user does; leaves the change pending.
    void type(std::size_t row, std::size_t column, const QString& text) const {
        QLineEdit* field = editor->cell(row, column);
        REQUIRE(field != nullptr);
        REQUIRE(field->isVisible());
        field->setFocus();
        field->selectAll();
        QTest::keyClick(field, Qt::Key_Delete);
        QTest::keyClicks(field, text);
    }

    [[nodiscard]] QStringList shown_fields() const {
        QStringList texts;
        for (std::size_t r = 0; r < editor->rows(); ++r) {
            for (std::size_t c = 0; c < editor->columns(); ++c) {
                texts << editor->cell(r, c)->text();
            }
        }
        return texts;
    }

    ParameterForm form;
    MatrixEditor* editor = nullptr;
};

QStringList fields_of(const char* text) {
    return QString::fromLatin1(text).split(QLatin1Char(' '));
}

} // namespace

TEST_CASE("matrix editor: the grid shows the matrix, its centre marked, and the sum",
          "[app][matrix_editor]") {
    MatrixForm form;
    MatrixEditor& editor = *form.editor;
    CHECK(editor.rows() == 3);
    CHECK(editor.columns() == 3);
    CHECK_FALSE(editor.text_shown());
    CHECK(form.shown_fields() == fields_of("1 2 1 2 4 2 1 2 1"));
    CHECK(editor.rows_box()->currentText() == QStringLiteral("3"));
    CHECK(editor.columns_box()->currentText() == QStringLiteral("3"));
    // Odd sizes only, up to 15.
    QStringList sizes;
    for (int i = 0; i < editor.rows_box()->count(); ++i) {
        sizes << editor.rows_box()->itemText(i);
    }
    CHECK(sizes == fields_of("1 3 5 7 9 11 13 15"));
    // The centre in bold, the others not; fields beyond the size hidden.
    CHECK(editor.cell(1, 1)->font().bold());
    CHECK(editor.cell(1, 1)->accessibleName().contains(QStringLiteral("centre")));
    CHECK_FALSE(editor.cell(0, 1)->font().bold());
    CHECK_FALSE(editor.cell(0, 3)->isVisible());
    CHECK_FALSE(editor.cell(3, 0)->isVisible());
    CHECK(editor.cell(15, 0) == nullptr);
    CHECK(editor.sum_label()->text() == QStringLiteral("Sum of the weights: 16"));

    form.set_matrix("0 1 0\n1 -4 1\n0 1 0");
    CHECK(editor.sum_label()->text() == QStringLiteral("Sum of the weights: 0"));
    form.set_matrix("0.1 0.2 0.3");
    CHECK(editor.rows() == 1);
    CHECK(editor.columns() == 3);
    CHECK(editor.cell(0, 1)->font().bold());
    CHECK(editor.sum_label()->text() == QStringLiteral("Sum of the weights: 0.6"));
}

TEST_CASE("matrix editor: growing adds zeros all around, shrinking cuts all around",
          "[app][matrix_editor]") {
    MatrixForm form;
    MatrixEditor& editor = *form.editor;
    QSignalSpy changed(&form.form, &ParameterForm::changed);
    editor.resize_grid(5, 5);
    CHECK(changed.count() == 1);
    CHECK(form.matrix() == "0 0 0 0 0\n0 1 2 1 0\n0 2 4 2 0\n0 1 2 1 0\n0 0 0 0 0");
    CHECK(editor.cell(2, 2)->font().bold());
    CHECK_FALSE(editor.cell(1, 1)->font().bold());
    // Fewer columns cut as many left as right; the centre stays the centre.
    editor.resize_grid(5, 1);
    CHECK(form.matrix() == "0\n2\n4\n2\n0");
    editor.resize_grid(3, 3);
    CHECK(form.matrix() == "0 2 0\n0 4 0\n0 2 0");
    CHECK(changed.count() == 3);

    // By the keyboard, as the user chooses: Down in the box of the rows.
    form.set_matrix("1 2 1\n2 4 2\n1 2 1");
    editor.rows_box()->setFocus();
    QTest::keyClick(editor.rows_box(), Qt::Key_Down);
    CHECK(editor.rows() == 5);
    CHECK(form.matrix() == "0 0 0\n1 2 1\n2 4 2\n1 2 1\n0 0 0");
    QTest::keyClick(editor.columns_box(), Qt::Key_Up);
    CHECK(editor.columns() == 1);
    CHECK(form.matrix() == "0\n2\n4\n2\n0");
}

TEST_CASE("matrix editor: templates and texts set from outside stay word for word",
          "[app][matrix_editor]") {
    MatrixForm form;
    MatrixEditor& editor = *form.editor;
    const auto& kind = std::get<starbench::TextParameter>(
        convolution().declaration().find_parameter("matrix")->kind);
    REQUIRE(kind.holds_matrix);
    QMenu* menu = editor.templates_button()->menu();
    REQUIRE(menu != nullptr);
    REQUIRE(menu->actions().size() == static_cast<qsizetype>(kind.examples.size()));
    QSignalSpy changed(&form.form, &ParameterForm::changed);
    for (std::size_t i = 0; i < kind.examples.size(); ++i) {
        INFO("template " << i);
        menu->actions()[static_cast<qsizetype>(i)]->trigger();
        CHECK(form.matrix() == kind.examples[i]);
        CHECK(changed.count() == static_cast<int>(i + 1));
        CHECK_FALSE(editor.text_shown());
    }
    CHECK(menu->actions()[3]->text() == QStringLiteral("Sharpen, four neighbours"));

    // A text as a preset, a process icon or a script sets it: kept exactly, though the grid
    // would write it otherwise, until a field changes.
    const std::string preset = "1  2.50 1 ;2 4 2;\t1 2 1\n";
    form.set_matrix(preset);
    CHECK(form.matrix() == preset);
    CHECK(form.shown_fields() == fields_of("1 2.5 1 2 4 2 1 2 1"));
    CHECK_FALSE(editor.text_shown());
    CHECK(editor.text_editor()->text() == preset);
    // Choosing the text and the grid again changes nothing.
    editor.text_switch()->click();
    CHECK(editor.text_shown());
    editor.text_switch()->click();
    CHECK_FALSE(editor.text_shown());
    form.form.flush_pending_changes();
    CHECK(form.matrix() == preset);

    form.type(0, 0, QStringLiteral("3"));
    CHECK(editor.change_pending());
    form.form.flush_pending_changes();
    CHECK_FALSE(editor.change_pending());
    CHECK(form.matrix() == "3 2.5 1\n2 4 2\n1 2 1");
}

TEST_CASE("matrix editor: from the grid through the text to the engine", "[app][matrix_editor]") {
    MatrixForm form;
    MatrixEditor& editor = *form.editor;
    QSignalSpy changed(&form.form, &ParameterForm::changed);
    form.type(0, 0, QStringLiteral("0.25"));
    // A comma is a decimal point, as in every number field; an empty field is 0.
    form.type(0, 2, QStringLiteral("-1,5"));
    form.type(1, 1, QStringLiteral("1e-3"));
    form.type(2, 1, QString());
    // Leaving a field reports at once.
    QTest::keyClick(editor.cell(2, 1), Qt::Key_Tab);
    CHECK_FALSE(editor.change_pending());
    CHECK(changed.count() >= 1);
    const std::string text = form.matrix();
    CHECK(text == "0.25 2 -1.5\n2 0.001 2\n1 0 1");
    // The text the engine reads is the grid's numbers.
    const auto read = starbench::read_convolution_matrix(text);
    REQUIRE(std::holds_alternative<starbench::ConvolutionMatrix>(read));
    CHECK(std::get<starbench::ConvolutionMatrix>(read).weights ==
          std::vector<double>{0.25, 2, -1.5, 2, 0.001, 2, 1, 0, 1});
    CHECK_FALSE(convolution().check(form.form.parameters()));
    // The text shows the same, and a text typed there shows in the grid.
    editor.show_text(true);
    CHECK(editor.text_editor()->text_edit()->toPlainText() == QString::fromStdString(text));
    QPlainTextEdit* edit = editor.text_editor()->text_edit();
    edit->setFocus();
    edit->selectAll();
    QTest::keyClicks(edit, QStringLiteral("1 1 1 1 1"));
    form.form.flush_pending_changes();
    CHECK(form.matrix() == "1 1 1 1 1");
    editor.show_text(false);
    CHECK(editor.rows() == 1);
    CHECK(editor.columns() == 5);
    CHECK(form.shown_fields() == fields_of("1 1 1 1 1"));
    // Numbers are written as the shortest text that reads back as them.
    form.set_matrix("0.1000000000000000055511151231257827 1e2 -0");
    form.type(0, 2, QStringLiteral("5"));
    form.form.flush_pending_changes();
    CHECK(form.matrix() == "0.1 100 5");
}

TEST_CASE("matrix editor: a text the grid cannot show is shown as text, unchanged",
          "[app][matrix_editor]") {
    starbench::app::test::SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(16, 12, 3, 2));
    starbench::app::ComputeDevices devices;
    ProcessWindow window(convolution(), devices);
    window.set_active_session(session.get());
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("kernel", std::string("matrix"));
    window.form().set_parameters(parameters);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* editor = window.findChild<MatrixEditor*>(QStringLiteral("matrix"));
    REQUIRE(editor != nullptr);
    const auto problem = [&] {
        return window.problem_label()->isHidden() ? QString() : window.problem_label()->text();
    };

    for (const std::string even : {"1 2\n3 4", "1 2 1\n2 4 2", "1 2 1\n2 x 2\n1 2 1"}) {
        INFO(even);
        parameters.set("matrix", even);
        window.form().set_parameters(parameters);
        QApplication::processEvents();
        CHECK(window.form().parameters().text("matrix") == even);
        CHECK(editor->text_shown());
        CHECK_FALSE(editor->grid_available());
        CHECK(editor->text_editor()->text() == even);
        CHECK_FALSE(editor->text_switch()->isEnabled());
        CHECK(editor->text_switch()->isChecked());
        CHECK_FALSE(editor->rows_box()->isEnabled());
        // The engine's message, and its place marked in the text.
        const auto read = starbench::read_convolution_matrix(even);
        REQUIRE(std::holds_alternative<starbench::ConvolutionMatrixMistake>(read));
        REQUIRE(starbench::app::test::wait_until([&] {
            return problem().contains(QString::fromStdString(
                std::get<starbench::ConvolutionMatrixMistake>(read).message));
        }));
        CHECK(editor->text_editor()->marked_position().has_value());
    }
    // A matrix again: the grid is back, the window's choice of the grid kept.
    parameters.set("matrix", std::string("1 1 1"));
    window.form().set_parameters(parameters);
    CHECK_FALSE(editor->text_shown());
    CHECK(editor->text_switch()->isEnabled());

    // A field that holds no number: the grid stays, the field is marked, the text keeps it.
    editor->cell(0, 1)->setFocus();
    editor->cell(0, 1)->selectAll();
    QTest::keyClicks(editor->cell(0, 1), QStringLiteral("1e"));
    window.form().flush_pending_changes();
    CHECK(window.form().parameters().text("matrix") == "1 1e 1");
    CHECK_FALSE(editor->text_shown());
    window.form().mark_problem(convolution().check_problem(window.form().parameters()));
    CHECK(editor->marked_cell() == std::pair<std::size_t, std::size_t>{0, 1});
    // A mistake of the whole marks no field.
    window.form().mark_problem(std::nullopt);
    CHECK_FALSE(editor->marked_cell());
    parameters.set("matrix", std::string("1 1 1"));
    window.form().set_parameters(parameters);
    for (std::size_t c = 0; c < 3; ++c) {
        editor->cell(0, c)->setFocus();
        editor->cell(0, c)->selectAll();
        QTest::keyClicks(editor->cell(0, c), QStringLiteral("0"));
    }
    window.form().flush_pending_changes();
    CHECK(window.form().parameters().text("matrix") == "0 0 0");
    window.form().mark_problem(convolution().check_problem(window.form().parameters()));
    CHECK_FALSE(editor->marked_cell());
}

TEST_CASE("matrix editor: a pasted table replaces the matrix", "[app][matrix_editor]") {
    MatrixForm form;
    MatrixEditor& editor = *form.editor;
    QClipboard* clipboard = QApplication::clipboard();
    const auto paste = [&](const QString& table) {
        clipboard->setText(table);
        QLineEdit* field = editor.cell(0, 0);
        field->setFocus();
        QTest::keyClick(field, Qt::Key_V, Qt::ControlModifier);
    };
    QSignalSpy changed(&form.form, &ParameterForm::changed);
    // As a spreadsheet copies it: tabs and line ends.
    paste(QStringLiteral("1\t2\t3\t2\t1\r\n2\t4\t6\t4\t2\r\n1\t2\t3\t2\t1\r\n"));
    CHECK(changed.count() == 1);
    CHECK(editor.rows() == 3);
    CHECK(editor.columns() == 5);
    CHECK(form.matrix() == "1 2 3 2 1\n2 4 6 4 2\n1 2 3 2 1");
    // Semicolons between numbers and decimal commas, as some spreadsheets write them: a text the
    // process refuses.
    paste(QStringLiteral("0,5;1;0,5\n1;2;1\n0,5;1;0,5"));
    CHECK(form.matrix() == "0.5 1 0.5\n1 2 1\n0.5 1 0.5");
    // Spaces, and semicolons between rows, as the text of the process.
    paste(QStringLiteral("1 1 1; 1 1 1; 1 1 1"));
    CHECK(form.matrix() == "1 1 1\n1 1 1\n1 1 1");
    CHECK_FALSE(editor.text_shown());
    // A text that the process reads as a matrix keeps the process's meaning: semicolons end
    // rows, also with tabs between the numbers, and in a single line.
    paste(QStringLiteral("1\t2\t3;4\t5\t6;7\t8\t9"));
    CHECK(editor.rows() == 3);
    CHECK(editor.columns() == 3);
    CHECK(form.matrix() == "1 2 3\n4 5 6\n7 8 9");
    paste(QStringLiteral("1;2;3"));
    CHECK(editor.rows() == 3);
    CHECK(editor.columns() == 1);
    CHECK(form.matrix() == "1\n2\n3");
    // Lines of fields that semicolons separate are a table of separated values, also without a
    // decimal comma; a semicolon at the end of each line only ends the row.
    paste(QStringLiteral("1;2;1\n2;4;2\n1;2;1"));
    CHECK(editor.rows() == 3);
    CHECK(editor.columns() == 3);
    CHECK(form.matrix() == "1 2 1\n2 4 2\n1 2 1");
    paste(QStringLiteral("1 0 -1;\n2 0 -2;\n1 0 -1;"));
    CHECK(editor.rows() == 3);
    CHECK(editor.columns() == 3);
    CHECK(form.matrix() == "1 0 -1\n2 0 -2\n1 0 -1");
    // A table the grid cannot show: as text, unchanged.
    paste(QStringLiteral("1 2\n3 4"));
    CHECK(form.matrix() == "1 2\n3 4");
    CHECK(editor.text_shown());
    // One number goes into the field as it is.
    form.set_matrix("1 1 1");
    clipboard->setText(QStringLiteral("7"));
    editor.cell(0, 0)->setFocus();
    editor.cell(0, 0)->selectAll();
    QTest::keyClick(editor.cell(0, 0), Qt::Key_V, Qt::ControlModifier);
    form.form.flush_pending_changes();
    CHECK(form.matrix() == "7 1 1");
}

TEST_CASE("matrix editor: everything is reached by the keyboard", "[app][matrix_editor]") {
    MatrixForm form;
    MatrixEditor& editor = *form.editor;
    form.form.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&form.form));
    // Tab from the size through the templates and the switch to the fields, row by row.
    editor.rows_box()->setFocus(Qt::TabFocusReason);
    REQUIRE(editor.rows_box()->hasFocus());
    std::vector<QWidget*> expected{editor.columns_box(), editor.templates_button(),
                                   editor.text_switch()};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            expected.push_back(editor.cell(r, c));
        }
    }
    for (QWidget* next : expected) {
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        CHECK(QApplication::focusWidget() == next);
    }
    // The arrow keys move up and down, and left and right from the ends of a field.
    editor.cell(0, 1)->setFocus();
    QTest::keyClick(editor.cell(0, 1), Qt::Key_Down);
    CHECK(editor.cell(1, 1)->hasFocus());
    editor.cell(1, 1)->end(false);
    editor.cell(1, 1)->deselect();
    QTest::keyClick(editor.cell(1, 1), Qt::Key_Right);
    CHECK(editor.cell(1, 2)->hasFocus());
    editor.cell(1, 2)->setCursorPosition(0);
    editor.cell(1, 2)->deselect();
    QTest::keyClick(editor.cell(1, 2), Qt::Key_Left);
    CHECK(editor.cell(1, 1)->hasFocus());
    QTest::keyClick(editor.cell(1, 1), Qt::Key_Up);
    QTest::keyClick(editor.cell(0, 1), Qt::Key_Up);
    CHECK(editor.cell(0, 1)->hasFocus());
    // The switch by Space; the text field then follows it.
    editor.text_switch()->setFocus(Qt::TabFocusReason);
    QTest::keyClick(editor.text_switch(), Qt::Key_Space);
    CHECK(editor.text_shown());
    QTest::keyClick(editor.text_switch(), Qt::Key_Tab);
    CHECK(QApplication::focusWidget() == editor.text_editor()->text_edit());
}

TEST_CASE("matrix editor: a large grid scrolls inside and keeps the form's size",
          "[app][matrix_editor]") {
    MatrixForm form;
    MatrixEditor& editor = *form.editor;
    form.form.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&form.form));
    const QSize form_hint = form.form.sizeHint();
    const QSize editor_hint = editor.sizeHint();
    editor.resize_grid(15, 15);
    QApplication::processEvents();
    CHECK(editor.sizeHint() == editor_hint);
    CHECK(form.form.sizeHint() == form_hint);
    CHECK(editor.grid_area()->horizontalScrollBar()->maximum() > 0);
    CHECK(editor.grid_area()->verticalScrollBar()->maximum() > 0);
    // The field in focus is scrolled into view.
    QLineEdit* corner = editor.cell(14, 14);
    corner->setFocus();
    QApplication::processEvents();
    const QRect place(corner->mapTo(editor.grid_area()->viewport(), QPoint(0, 0)), corner->size());
    CHECK(editor.grid_area()->viewport()->rect().contains(place));
    editor.resize_grid(1, 1);
    QApplication::processEvents();
    CHECK(editor.sizeHint() == editor_hint);
    CHECK(form.matrix() == "4");
}

TEST_CASE("kernel view: it shows the kernel the computation uses, as written",
          "[app][matrix_editor][kernel_view]") {
    MatrixForm form;
    auto* view = form.form.findChild<KernelView*>(QStringLiteral("kernel_view"));
    REQUIRE(view != nullptr);
    CHECK(view == form.form.kernel_view());
    starbench::ParameterSet parameters = form.form.parameters();
    parameters.set("matrix", std::string("1 2 3\n4 5 6\n7 8 10"));
    parameters.set("keep_brightness", false);
    form.form.set_parameters(parameters);
    const starbench::ConvolutionKernel kernel = starbench::convolution_kernel(parameters);
    CHECK(view->columns() == 3);
    CHECK(view->rows() == 3);
    CHECK(view->stride() == 1);
    CHECK(view->samples() == kernel.weights);
    // Row 0 at the top, column 0 at the left.
    CHECK(view->samples().front() == 1.0);
    CHECK(view->samples()[2] == 3.0);
    CHECK(view->samples().back() == 10.0);
    CHECK(view->size_line()->text() == QStringLiteral("Kernel: 3 × 3 pixels."));
    // With Keep brightness, the divided weights.
    parameters.set("keep_brightness", true);
    form.form.set_parameters(parameters);
    CHECK(view->samples() == starbench::convolution_kernel(parameters).weights);

    // A shape: the weights of the computation, also of the Gaussian it computes in two passes.
    for (const double shape : {2.0, 0.9}) {
        parameters.set("kernel", std::string("shape"));
        parameters.set("radius", 3.0);
        parameters.set("shape", shape);
        parameters.set("aspect_ratio", 0.5);
        parameters.set("rotation", 30.0);
        form.form.set_parameters(parameters);
        const starbench::ConvolutionKernel computed = starbench::convolution_kernel(parameters);
        CHECK(view->stride() == 1);
        CHECK(view->columns() == computed.width);
        CHECK(view->rows() == computed.height);
        CHECK(view->samples() == computed.weights);
    }

    // No kernel where the settings give none; the view keeps its size.
    const QSize hint = view->sizeHint();
    parameters.set("kernel", std::string("matrix"));
    parameters.set("matrix", std::string("1 2"));
    form.form.set_parameters(parameters);
    CHECK(view->samples().empty());
    CHECK(view->size_line()->text() == QStringLiteral("No kernel: the settings have a problem."));
    CHECK(view->sizeHint() == hint);

    // A kernel image: its size, from the open image.
    parameters.set("kernel", std::string("image"));
    parameters.set("kernel_image", std::string("PSF"));
    form.form.set_parameters(parameters);
    CHECK(view->samples().empty());
    CHECK(view->size_line()->text() ==
          QStringLiteral("Kernel image: its size shows while it is open."));
    auto psf =
        std::make_shared<const starbench::Image>(starbench::app::test::linear_image(7, 5, 1));
    form.form.set_image_source(
        [psf](const QString& name) { return name == QStringLiteral("PSF") ? psf : nullptr; });
    CHECK(view->size_line()->text() == QStringLiteral("Kernel image: 7 × 5 pixels, one channel."));
    CHECK(view->sizeHint() == hint);
}

TEST_CASE("kernel view: a large shape keeps the form small and the view cheap",
          "[app][matrix_editor][kernel_view]") {
    MatrixForm form;
    KernelView* view = form.form.kernel_view();
    REQUIRE(view != nullptr);
    starbench::ParameterSet parameters = form.form.parameters();
    parameters.set("kernel", std::string("shape"));
    form.form.set_parameters(parameters);
    const QSize form_hint = form.form.sizeHint();
    const QSize view_hint = view->sizeHint();
    // The largest radius: 2001 x 2001 taps, drawn from a few thousand weights.
    parameters.set("radius", 250.0);
    form.form.set_parameters(parameters);
    CHECK(view->stride() > 1);
    CHECK(view->columns() <= static_cast<std::size_t>(KernelView::picture_side));
    CHECK(view->samples().size() <= static_cast<std::size_t>(KernelView::picture_side) *
                                        static_cast<std::size_t>(KernelView::picture_side));
    CHECK(view->samples() == starbench::convolution_kernel(
                                 parameters, static_cast<std::size_t>(KernelView::picture_side - 2))
                                 .weights);
    CHECK(view->size_line()->text().startsWith(QStringLiteral("Kernel: 2001 × 2001 pixels")));
    CHECK(view->picture()->size() == QSize(KernelView::picture_side, KernelView::picture_side));
    CHECK(view->sizeHint() == view_hint);
    CHECK(form.form.sizeHint() == form_hint);
    // Painting it costs no more than its samples.
    view->picture()->repaint();
    // Only Convolution has a view.
    ParameterForm blur(starbench::app::test::process("gaussian_blur").declaration());
    CHECK(blur.kernel_view() == nullptr);
    CHECK(blur.findChild<MatrixEditor*>() == nullptr);
}
