// SPDX-License-Identifier: GPL-3.0-or-later

// The editor of a text parameter (TextParameter), such as the expression of pixel math: a
// multi-line field in a fixed-width font, the declaration's examples as a menu, and, where the
// declaration has a reference (TextParameter::reference), a compact list of the names, functions
// and operators the text can use, shown on request; a double click on a name or function writes
// it into the text. A program can add entries of its own at the top of the list
// (set_inserted_entries), such as the open images an expression can name, which a double click
// writes into the text as they are.
//
// The editor reports a change of the text (changed) once typing pauses for check_delay, or when
// the field loses the focus, so that the engine checks the text as the user types without
// checking every keystroke. The place of a mistake the engine reports (ParameterProblem) is
// marked in the text with a wavy underline; the message itself is shown by the process window.
// Tab moves the focus on, as in other fields; a text set from outside is kept exactly while the
// user does not change it.

#pragma once

#include <starbench/process_declaration.h>

#include <QList>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>

class QPlainTextEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace starbench::app {

/// An entry of the list that the program adds: what a double click writes into the text and
/// what it means; nothing is written for an empty text.
struct InsertedEntry {
    QString text;
    QString help;
};

class ExpressionEditor : public QWidget {
    Q_OBJECT

  public:
    /// How long typing pauses before a change is reported.
    static constexpr std::chrono::milliseconds check_delay{300};

    /// An editor of the parameter; its object name is the parameter's identifier, that of the
    /// text field the identifier with "_text".
    ExpressionEditor(const ParameterDeclaration& parameter, QWidget* parent = nullptr);
    ~ExpressionEditor() override;

    ExpressionEditor(const ExpressionEditor&) = delete;
    ExpressionEditor& operator=(const ExpressionEditor&) = delete;
    ExpressionEditor(ExpressionEditor&&) = delete;
    ExpressionEditor& operator=(ExpressionEditor&&) = delete;

    /// The text in UTF-8: exactly the text set_text gave while the user has not changed it.
    [[nodiscard]] std::string text() const;
    /// Shows the text; reports no change.
    void set_text(const std::string& text);

    /// Marks the mistake at the byte offset of checked, the text the engine checked; nothing
    /// clears the mark. A text that is no longer the one shown is not marked. A name or number
    /// that starts there is marked whole, anything else as its one character.
    void mark(std::optional<std::size_t> offset, const std::string& checked);
    /// The character (as the field counts them) where the shown mark starts, or nothing.
    [[nodiscard]] std::optional<int> marked_position() const noexcept { return marked_; }

    /// Whether a change waits to be reported.
    [[nodiscard]] bool change_pending() const { return delay_.isActive(); }
    /// Reports a change that waits now.
    void flush();

    /// Shows the entries in a group with the title at the top of the list, in place of those
    /// shown before; no group for no title. Nothing for an editor without a list.
    void set_inserted_entries(const QString& title, const QList<InsertedEntry>& entries);

    [[nodiscard]] bool reference_shown() const;
    void show_reference(bool shown);

    // The parts, for tests and for their explanations.
    [[nodiscard]] QPlainTextEdit* text_edit() const noexcept { return edit_; }
    [[nodiscard]] QToolButton* examples_button() const noexcept { return examples_; }
    /// Null when the declaration has no reference.
    [[nodiscard]] QToolButton* reference_button() const noexcept { return reference_button_; }
    [[nodiscard]] QTreeWidget* reference() const noexcept { return reference_; }

  signals:
    /// The text changed by the user (after the pause).
    void changed();
    /// The editor wants another height: the reference was shown or hidden.
    void layout_changed();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void edited();
    void insert_entry(QTreeWidgetItem* item);
    void replace_text(const QString& text);

    QPlainTextEdit* edit_;
    QToolButton* examples_;
    QToolButton* reference_button_ = nullptr;
    QTreeWidget* reference_ = nullptr;
    /// The group of set_inserted_entries, if one is shown.
    QTreeWidgetItem* inserted_ = nullptr;
    /// The width the usages of the reference need.
    int usage_width_ = 0;
    QTimer delay_;
    /// The text set_text gave, exactly, and as the field shows it.
    std::string exact_;
    QString shown_;
    /// The text of the last report, so that a text typed back to it is not reported again.
    std::string reported_;
    std::optional<int> marked_;
};

} // namespace starbench::app
