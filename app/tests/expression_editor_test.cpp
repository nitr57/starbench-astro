// SPDX-License-Identifier: GPL-3.0-or-later

// The editor of text parameters: typing with the check after a pause, the mistake marked where
// the engine says it is, examples, the reference, the keyboard, and exact texts.

#include "app_test_support.h"
#include "compute_devices.h"
#include "expression_editor.h"
#include "image_session.h"
#include "parameter_form.h"
#include "process_window.h"

#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTextBlock>
#include <QToolButton>
#include <QTreeWidget>

#include <string>

using starbench::app::ExpressionEditor;
using starbench::app::ParameterForm;
using starbench::app::ProcessWindow;
using starbench::app::test::wait_until;

namespace {

const starbench::TextParameter& expression_kind() {
    return std::get<starbench::TextParameter>(starbench::app::test::process("pixel_math")
                                                  .declaration()
                                                  .find_parameter("expression")
                                                  ->kind);
}

/// A pixel math window on an image, shown, with its expression editor.
struct PixelMathWindow {
    PixelMathWindow()
        : session(environment.session(starbench::app::test::linear_image(16, 12, 3, 2))),
          window(starbench::app::test::process("pixel_math"), devices) {
        window.resize(420, 600);
        window.set_active_session(session.get());
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        editor = window.findChild<ExpressionEditor*>(QStringLiteral("expression"));
        REQUIRE(editor != nullptr);
    }

    /// Replaces the text by typing it, and waits until the editor has reported it.
    void type(const QString& text) {
        QPlainTextEdit* edit = editor->text_edit();
        edit->setFocus();
        edit->selectAll();
        QTest::keyClick(edit, Qt::Key_Delete);
        for (const QChar c : text) {
            if (c == QLatin1Char('\n')) {
                QTest::keyClick(edit, Qt::Key_Return);
            } else if (c.unicode() < 128) {
                QTest::keyClick(edit, c.toLatin1());
            } else {
                // Characters beyond ASCII have no key of their own; they arrive as text.
                QTest::sendKeyEvent(QTest::Click, edit, Qt::Key_unknown, QString(c),
                                    Qt::NoModifier);
            }
        }
        REQUIRE(wait_until([&] { return !editor->change_pending(); }));
    }

    [[nodiscard]] QString problem() const {
        return window.problem_label()->isHidden() ? QString() : window.problem_label()->text();
    }

    starbench::app::test::SessionEnvironment environment;
    std::unique_ptr<starbench::app::ImageSession> session;
    starbench::app::ComputeDevices devices;
    ProcessWindow window;
    ExpressionEditor* editor = nullptr;
};

} // namespace

TEST_CASE("expression editor: the text is reported when typing pauses",
          "[app][expression_editor]") {
    ParameterForm form(starbench::app::test::process("pixel_math").declaration());
    form.show();
    REQUIRE(QTest::qWaitForWindowExposed(&form));
    auto* editor = form.findChild<ExpressionEditor*>(QStringLiteral("expression"));
    REQUIRE(editor != nullptr);
    QSignalSpy changed(&form, &ParameterForm::changed);
    QPlainTextEdit* edit = editor->text_edit();
    edit->setFocus();
    edit->selectAll();
    QTest::keyClicks(edit, QStringLiteral("v * 2"));
    // Nothing is reported while typing goes on; the value is the text as it is shown.
    CHECK(changed.isEmpty());
    CHECK(editor->change_pending());
    CHECK(form.parameters().text("expression") == "v * 2");
    REQUIRE(wait_until([&] { return !changed.isEmpty(); }));
    CHECK(changed.count() == 1);
    CHECK_FALSE(editor->change_pending());
    // Typing back to the reported text reports nothing new.
    QTest::keyClick(edit, Qt::Key_Backspace);
    QTest::keyClicks(edit, QStringLiteral("2"));
    REQUIRE(wait_until([&] { return !editor->change_pending(); }));
    CHECK(changed.count() == 1);
    // Leaving the field reports at once.
    QTest::keyClicks(edit, QStringLiteral("0"));
    CHECK(editor->change_pending());
    QTest::keyClick(edit, Qt::Key_Tab);
    CHECK_FALSE(edit->hasFocus());
    CHECK(edit->toPlainText() == QStringLiteral("v * 20"));
    CHECK(changed.count() == 2);
    CHECK(form.parameters().text("expression") == "v * 20");

    // Lines and tabs are kept; a text the parameter refuses is reported with the engine's words.
    edit->setPlainText(QStringLiteral("v\n* 2"));
    form.flush_pending_changes();
    CHECK(form.parameters().text("expression") == "v\n* 2");
    edit->setPlainText(
        QString(static_cast<qsizetype>(expression_kind().maximum_length) + 1, QLatin1Char('v')));
    form.flush_pending_changes();
    REQUIRE(form.problems().size() == 1);
    CHECK(form.problems().front().startsWith(QStringLiteral("Expression: ")));
    CHECK(form.problems().front().contains(QStringLiteral("4000")));
    // The last text the parameter accepted stays its value.
    CHECK(form.parameters().text("expression") == "v\n* 2");
    form.reset();
    CHECK(form.problems().isEmpty());
    CHECK(form.parameters().text("expression") == "v");
}

TEST_CASE("expression editor: a mistake is marked where the engine finds it",
          "[app][expression_editor]") {
    PixelMathWindow fixture;
    ExpressionEditor& editor = *fixture.editor;
    CHECK(fixture.problem().isEmpty());
    CHECK_FALSE(editor.marked_position());

    fixture.type(QStringLiteral("max(0, v - 0.01) * foo"));
    CHECK(fixture.problem().contains(QStringLiteral("at character 20")));
    CHECK_FALSE(fixture.window.apply_button()->isEnabled());
    REQUIRE(editor.marked_position() == 19);
    const QList<QTextEdit::ExtraSelection> marks = editor.text_edit()->extraSelections();
    REQUIRE(marks.size() == 1);
    CHECK(marks.front().cursor.selectionStart() == 19);
    CHECK(marks.front().cursor.selectedText() == QStringLiteral("foo"));
    CHECK(marks.front().format.underlineStyle() == QTextCharFormat::WaveUnderline);

    // Typing takes the mark away until the engine has checked again.
    QTest::keyClick(editor.text_edit(), Qt::Key_Backspace);
    CHECK_FALSE(editor.marked_position());
    REQUIRE(wait_until([&] { return !editor.change_pending(); }));
    CHECK(editor.marked_position() == 19);

    // Characters, not bytes: the minus sign U+2212 is the 11th character.
    fixture.type(QStringLiteral("max(1, 2) − v"));
    CHECK(fixture.problem().contains(QStringLiteral("at character 11")));
    CHECK(editor.marked_position() == 10);
    // A mistake at the end marks the last character, also over several lines.
    fixture.type(QStringLiteral("v +\n"));
    CHECK(fixture.problem().contains(QStringLiteral("at the end")));
    CHECK(editor.marked_position() == 2);

    // A valid expression: no mark, no problem, Apply enabled.
    fixture.type(QStringLiteral("clamp(v * 1.5,\n      0, 1)"));
    CHECK(fixture.problem().isEmpty());
    CHECK_FALSE(editor.marked_position());
    CHECK(editor.text_edit()->extraSelections().isEmpty());
    CHECK(fixture.window.apply_button()->isEnabled());

    // Problems that depend on the image have no place in the text: no mark.
    starbench::app::test::SessionEnvironment mono_environment;
    const auto mono = mono_environment.session(starbench::app::test::linear_image(8, 8, 1, 3));
    fixture.window.set_active_session(mono.get());
    fixture.type(QStringLiteral("r + 1"));
    CHECK_FALSE(editor.marked_position());
    fixture.window.set_active_session(fixture.session.get());
}

TEST_CASE("expression editor: examples and the reference", "[app][expression_editor]") {
    PixelMathWindow fixture;
    ExpressionEditor& editor = *fixture.editor;
    QSignalSpy changed(&fixture.window.form(), &ParameterForm::changed);

    // Examples replace the text and are reported at once.
    QMenu* menu = editor.examples_button()->menu();
    REQUIRE(menu->actions().size() == static_cast<qsizetype>(expression_kind().examples.size()));
    menu->actions()[1]->trigger();
    CHECK(changed.count() == 1);
    CHECK(fixture.window.form().parameters().text("expression") == expression_kind().examples[1]);

    // The reference: hidden at first, one row per entry of the declaration, under its group.
    REQUIRE(editor.reference_button() != nullptr);
    CHECK_FALSE(editor.reference_shown());
    QSignalSpy layout(&fixture.window, &ProcessWindow::size_hint_changed);
    editor.reference_button()->click();
    CHECK(editor.reference_shown());
    CHECK(editor.reference()->isVisible());
    CHECK(layout.count() >= 1);
    QTreeWidget* tree = editor.reference();
    int entries = 0;
    QTreeWidgetItem* clamp = nullptr;
    QTreeWidgetItem* operators = nullptr;
    for (int g = 0; g < tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = tree->topLevelItem(g);
        for (int i = 0; i < group->childCount(); ++i) {
            ++entries;
            if (group->child(i)->text(0) == QStringLiteral("clamp(a, low, high)")) {
                clamp = group->child(i);
            }
            if (group->text(0) == QStringLiteral("Operators") && operators == nullptr) {
                operators = group->child(i);
            }
        }
    }
    CHECK(entries == static_cast<int>(expression_kind().reference.size()));
    REQUIRE(clamp != nullptr);
    REQUIRE(operators != nullptr);

    // Activating a function writes it at the cursor with its arguments selected; an operator
    // list writes nothing.
    menu->actions()[0]->trigger();
    QTextCursor cursor = editor.text_edit()->textCursor();
    cursor.movePosition(QTextCursor::End);
    editor.text_edit()->setTextCursor(cursor);
    QTest::keyClicks(editor.text_edit(), QStringLiteral(" + "));
    emit tree->itemActivated(clamp, 0);
    CHECK(editor.text_edit()->toPlainText() ==
          QString::fromStdString(expression_kind().examples[0]) +
              QStringLiteral(" + clamp(a, low, high)"));
    CHECK(editor.text_edit()->textCursor().selectedText() == QStringLiteral("a, low, high"));
    QTest::keyClicks(editor.text_edit(), QStringLiteral("v, 0, 1"));
    const QString before = editor.text_edit()->toPlainText();
    emit tree->itemActivated(operators, 0);
    CHECK(editor.text_edit()->toPlainText() == before);
    REQUIRE(wait_until([&] { return !editor.change_pending(); }));
    CHECK(fixture.window.form().parameters().text("expression") ==
          expression_kind().examples[0] + " + clamp(v, 0, 1)");
    CHECK(fixture.problem().isEmpty());

    editor.reference_button()->click();
    CHECK_FALSE(editor.reference_shown());
}

TEST_CASE("expression editor: a text set from outside is kept exactly",
          "[app][expression_editor]") {
    ParameterForm form(starbench::app::test::process("pixel_math").declaration());
    auto* editor = form.findChild<ExpressionEditor*>(QStringLiteral("expression"));
    REQUIRE(editor != nullptr);
    // Carriage returns and no-break spaces, which a text field turns into line feeds and spaces.
    starbench::ParameterSet set = starbench::app::test::process("pixel_math").default_parameters();
    const std::string text = "v *\r\n2 +\xC2\xA0"
                             "0.5\t";
    set.set("expression", text);
    QSignalSpy changed(&form, &ParameterForm::changed);
    form.set_parameters(set);
    CHECK(changed.count() == 1);
    CHECK(form.parameters() == set);
    CHECK(editor->text() == text);
    CHECK_FALSE(editor->change_pending());
    // Once the user changes the text, it is the text as shown.
    QTest::keyClicks(editor->text_edit(), QStringLiteral("1"));
    CHECK(editor->text() != text);
    CHECK(form.parameters().text("expression") == editor->text_edit()->toPlainText().toStdString());
}
