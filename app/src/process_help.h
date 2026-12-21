// SPDX-License-Identifier: GPL-3.0-or-later

// What a window says about its process beyond its controls: the credit line and the help view.
//
// The credit line. A process or a command whose method or code comes from another free
// program, or which works with data of others (ProcessDeclaration::credits, starbench/credit.h;
// line_credits), shows that in a quiet line of its own above its settings: "Method: Star Stretch of
// Seti Astro Suite Pro, Franklin Marek", one line for each credit, in the secondary text colour. In
// a process window it stands at the top of the settings' scroll area (below a plot), so that where
// the window has too little room it scrolls away with them and the window gets no higher for it; a
// frame batch window has it at its top. It is always there and never changes, wraps at words and
// keeps at most two lines for each credit (a longer one is cut with an ellipsis and is whole in its
// tooltip), so the window does not grow wider for it. Its text can be selected with the mouse and,
// after Tab reaches it, with the keyboard, which also lets a screen reader read it. Its explanation
// (in its tooltip) adds the licence and the address. A credit for an idea or for
// defaults is not in the line: it stands in the help view, in the About window and in every other
// interface. A window whose process has no credit for the line has no such line and no room for
// one.
//
// The help view. A process window's "?" button (or F1) opens the help of its process below the
// controls: the summary, the description with its paragraphs, the credits, and then the help of
// each setting with its range and default, and of each option of a choice, as plain text that
// can be selected and copied. It takes the room of help_view_lines lines of text (fewer, down to
// least_help_view_lines, where the window has no room for them) and scrolls within it; the
// window grows by that while it is open and shrinks again when it closes, by the
// button, by Escape while the view or the button has the focus, or with the window. Nothing of it
// is kept: a window opens with the view closed, and the view opens at its top. The descriptions
// of scripts and bridges come from their declarations as well (a script's from its header, with
// the line that says which file it is), and are shown the same way.

#pragma once

#include "steady_text.h"

#include <starbench/process.h>

#include <QPlainTextEdit>
#include <QString>
#include <QStringList>

#include <vector>

class QWidget;

namespace starbench::app {

/// The credit in one line, as the credit line shows it (translated words around the names).
[[nodiscard]] QString credit_line_text(const Credit& credit);

/// The credits the credit line shows: those for a method, for ported code and for data. An idea
/// taken up and defaults followed are credited in the help view and in the About window.
[[nodiscard]] std::vector<Credit> line_credits(const std::vector<Credit>& credits);

/// The credits one per line.
[[nodiscard]] QString credit_lines_text(const std::vector<Credit>& credits);

/// What the tooltip of the credit line explains: each credit with its licence and
/// address, and for ported code where its notice is.
[[nodiscard]] QString credit_help_text(const std::vector<Credit>& credits);

/// The credit line of a window for those of these credits that it shows (line_credits), or null
/// for none (see the top of this file).
/// Its object name is "credits".
[[nodiscard]] SteadyText* make_credit_line(const std::vector<Credit>& credits, QWidget* parent);

/// The help of a process as the help view shows it, plain text with paragraphs separated by an
/// empty line: the summary, the description, the credits with their licences and addresses, and
/// under "Settings" the help of each setting (ParameterForm::help_text) and its offered options.
/// A window that serves more than one process (process_catalogue.h, WindowMethod) gives the help
/// of its choice Method, first under "Settings", and the identifiers of the settings that choice
/// stands for, which are left out.
[[nodiscard]] QString process_help_text(const ProcessDeclaration& declaration,
                                        const QString& method_help = {},
                                        const QStringList& left_out = {});

/// The help view of a process window: read-only plain text that can be selected and copied, as
/// high as help_view_lines lines of text, and no wider than a readable line asks for.
class ProcessHelpView : public QPlainTextEdit {
    Q_OBJECT

  public:
    /// The lines of text the view keeps room for.
    static constexpr int help_view_lines = 12;
    /// The lines it keeps at the least, where the room for the window is small.
    static constexpr int least_help_view_lines = 4;

    explicit ProcessHelpView(const ProcessDeclaration& declaration, QWidget* parent = nullptr);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  signals:
    /// Escape was pressed in the view.
    void close_requested();

  protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
};

} // namespace starbench::app
