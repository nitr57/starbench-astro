// SPDX-License-Identifier: GPL-3.0-or-later

// The status line of the main window: one line at the bottom that holds the hints and
// explanations of the main window, so that no row or box of its own takes room from the
// workspace and the panels. It shows one text, the first there is of:
//
// 1. a message: the result of an action or a problem, for its time (QStatusBar::showMessage, as
//    the program has always shown them; a problem says so in its words);
// 2. an explanation of what is under the pointer or has the keyboard focus: the status tips of
//    menus, of the buttons of the tool strip and of controls (each QStatusTipEvent that reaches
//    the window), what letting go of an entry dragged from the tool panel does, and what the
//    process icons say about themselves (set_explanation). An explanation goes away when the
//    pointer leaves what it explains; it never wipes out a message;
// 3. at rest, the hint of the active tool (SelectionTools::hint), or what the Free Transform
//    window puts in its place.
//
// A text that does not fit the width of the line is cut at its end with an ellipsis; the whole
// text is then the line's tooltip. A message is in the text colour, explanations and hints in the
// secondary text colour. Permanent widgets, such as the device the steps run on, stay at the
// right as quiet cells (cells): in the secondary text colour, each after a divider line. The
// windows and the side panels explain what is under the pointer in its tooltip (help_tip.h).

#pragma once

#include <QStatusBar>
#include <QString>

#include <utility>
#include <vector>

class QLabel;
class QMainWindow;

namespace starbench::app {

class StatusLine : public QStatusBar {
    Q_OBJECT

  public:
    /// Where the text shown comes from.
    enum class Shown { nothing, message, explanation, hint };

    /// Becomes the status bar of window, and takes the status tips that reach the window as
    /// explanations. The window owns the line.
    explicit StatusLine(QMainWindow& window);

    /// The hint of the active tool, shown at rest.
    void set_hint(const QString& text);
    [[nodiscard]] const QString& hint() const noexcept { return hint_; }

    /// What source says about what is under the pointer or has the focus in it; empty takes its
    /// explanation back. The explanation given last is shown; when it is taken back, the one
    /// before it comes back. A source's explanation goes when the source is destroyed.
    void set_explanation(QObject* source, const QString& text);
    /// The explanation shown when there is no message, or empty.
    [[nodiscard]] QString explanation() const;

    /// The whole text the line shows now, and where it comes from.
    [[nodiscard]] QString text() const;
    [[nodiscard]] Shown shown() const;
    /// The label of the line: the text as it fits, and the whole text as its tooltip when it
    /// does not.
    [[nodiscard]] QLabel* line() const noexcept;
    /// Whether the text shown is cut to fit the width.
    [[nodiscard]] bool elided() const;

    /// The cells right of the line (permanent widgets such as the device), shown or not.
    [[nodiscard]] std::vector<QWidget*> cells() const;

  protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

  private:
    void update_line();

    class Line;
    Line* line_;
    QString hint_;
    /// The explanations given, the one given last at the back.
    std::vector<std::pair<QObject*, QString>> explanations_;
    /// The sources whose destruction is watched.
    std::vector<QObject*> watched_;
};

} // namespace starbench::app
