// SPDX-License-Identifier: GPL-3.0-or-later

// Small widgets drawn by Starbench itself: a busy indicator, the header and the folded strip of
// the side panels, and the console panel.

#pragma once

#include "icons.h"
#include "log.h"
#include "steady_text.h"

#include <QAbstractButton>
#include <QEvent>
#include <QLabel>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

#include <optional>
#include <vector>

class QMouseEvent;
class QTextEdit;

namespace starbench::app {

/// A text button of a target of an editor that edits several (the curves of Curves, the
/// stretches of the channels of Histogram Stretch and Generalised Hyperbolic Stretch): underlined
/// while the target's setting is changed, which its property target_changed_property says.
class TargetButton : public QToolButton {
  public:
    using QToolButton::QToolButton;

    /// The property that says whether the target's setting is changed.
    static constexpr const char* target_changed_property = "target_changed";
    void set_changed(bool changed);

  protected:
    void paintEvent(QPaintEvent* event) override;
};

/// A small rotating arc while something is computed; empty (but keeping its place) otherwise.
class BusyIndicator : public QWidget {
    Q_OBJECT

  public:
    explicit BusyIndicator(QWidget* parent = nullptr);

    [[nodiscard]] bool busy() const noexcept { return busy_; }
    void set_busy(bool busy);

    [[nodiscard]] QSize sizeHint() const override { return {16, 16}; }

  protected:
    void paintEvent(QPaintEvent* event) override;

  private:
    QTimer timer_;
    int angle_ = 0;
    bool busy_ = false;
};

/// A label of one line whose text, when it does not fit, is drawn cut at its end with an
/// ellipsis; text() stays whole, and is the tooltip where its owner gives none. It may become as
/// narrow as its layout wants.
class ElidedLabel : public QLabel {
    Q_OBJECT

  public:
    explicit ElidedLabel(QWidget* parent = nullptr);

    [[nodiscard]] QSize minimumSizeHint() const override;

  protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
};

/// The line an empty side panel shows in place of its list: what it will show, in one muted line
/// in its middle, cut with an ellipsis where the panel is narrow and whole in its tooltip.
[[nodiscard]] ElidedLabel* empty_panel_line(const QString& text, QWidget* parent);

/// The header of a side panel and of the console, one kind for all: on the bar colour, the fold
/// chevron at the left (pointing where the panel goes when it folds), an optional symbol, the
/// panel's title in the title weight (title_weight) and after it, in the secondary text colour,
/// what the panel shows (the name of the image), cut with an ellipsis when the panel is narrow,
/// whole in its tooltip;
/// at the right, small buttons of its owner where it has given some. A click on the chevron or
/// the title folds the panel.
///
/// As the title bar of a dock widget (panel_dock.h) the header is also what the panel is dragged
/// by: a press anywhere on it starts the dock widget's drag as well, and once the pointer has
/// moved by the distance of a drag the click is given up and the drag goes on. A dock widget that
/// may not move (the arrangement is locked) is not dragged: the header shows no grip and says
/// once per press that it refused the drag.
class PanelHeader : public QAbstractButton {
    Q_OBJECT

  public:
    PanelHeader(const QString& title, Icon fold, QWidget* parent = nullptr);

    /// The chevron, pointing where the panel goes when the header is clicked.
    void set_fold_icon(Icon icon);
    [[nodiscard]] Icon fold_icon() const noexcept { return fold_; }
    /// A symbol between the chevron and the title, or none.
    void set_symbol(std::optional<Icon> symbol);
    /// The label after the title. Its owner sets its text and its tooltip, which should hold
    /// the whole text.
    [[nodiscard]] ElidedLabel* subject() const noexcept { return subject_; }
    /// Adds a quiet button with the symbol at the right end, after those added before; text is
    /// its name and tooltip. The header makes room for the buttons that are visible.
    QAbstractButton* add_button(Icon symbol, const QString& text, const QString& name);
    /// Adds a switch with the short text at the right end, after the buttons added before: a
    /// checkable button as wide as its text, checked while what it names is on; tip is its
    /// tooltip.
    QAbstractButton* add_switch(const QString& text, const QString& tip, const QString& name);
    /// Shows or hides the buttons that were added with add_button; the switches stay.
    void set_buttons_visible(bool visible);
    /// The grip at the right of the header, before the buttons: shown while the header is the
    /// title bar of a dock widget that may move, where dragging the header moves the panel.
    /// Empty otherwise; the header keeps its room in the title bar of a dock widget all the same.
    [[nodiscard]] QRect grip_rect() const;

    /// The height of every panel header, also the width of a folded strip, and the box of the
    /// chevron in a header or a strip of that size.
    [[nodiscard]] static int height_for(const QFontMetrics& metrics);
    [[nodiscard]] static QRect fold_box(int extent);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  signals:
    /// The pointer pressed on the header moved by the distance of a drag, but the dock widget
    /// may not move; once per press.
    void drag_refused();

  protected:
    [[nodiscard]] bool hitButton(const QPoint& pos) const override;
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

  private:
    [[nodiscard]] QFont title_font() const;
    /// Where the title begins, and where it ends.
    [[nodiscard]] int title_left() const;
    [[nodiscard]] int title_right() const;
    /// The width the visible buttons take at the right, with the gap before them, and the width
    /// of one button.
    [[nodiscard]] int buttons_width() const;
    [[nodiscard]] int button_width(const QAbstractButton& button) const;
    void place_subject();
    /// Shows the pointer for the part it is over: an open hand where the header drags its
    /// panel, a closed one while it does.
    void update_pointer();
    /// The dock widget whose title bar the header is, or null.
    [[nodiscard]] QWidget* dock() const;
    /// Whether the header is the title bar of a dock widget that may move.
    [[nodiscard]] bool movable() const;
    /// Gives the mouse event to the dock widget, at the same place.
    void pass_to_dock(const QMouseEvent& event, QEvent::Type type, Qt::MouseButton button,
                      Qt::MouseButtons buttons, QPointF position);

    Icon fold_;
    std::optional<Icon> symbol_;
    ElidedLabel* subject_;
    std::vector<QAbstractButton*> buttons_;
    /// Whether the pointer is over the part a click acts on.
    bool hot_ = false;
    /// Whether the pointer is over the part that drags the panel.
    bool grip_hot_ = false;
    /// While the left button is down: where it went down, whether a click may follow, and
    /// whether the dock widget's drag has taken over.
    std::optional<QPointF> pressed_at_;
    bool clicking_ = false;
    bool dragging_ = false;
    /// Whether the press went to the dock widget too, and whether its drag was refused.
    bool passed_ = false;
    bool refused_ = false;
};

/// The tooltip of the subject of a panel header that shows an image: its whole name, and below
/// it its file if it has one.
[[nodiscard]] QString subject_tooltip(const QString& name, const QString& file_path);

/// A side panel folded away: a narrow strip on the bar colour with the chevron at the top, in the
/// place it has in the header, and the panel's name written downwards; a click unfolds it.
class FoldedPanelStrip : public QAbstractButton {
    Q_OBJECT

  public:
    /// unfold: the chevron, pointing where the panel goes when it unfolds.
    FoldedPanelStrip(const QString& title, Icon unfold, QWidget* parent = nullptr);

    void set_unfold_icon(Icon icon);
    [[nodiscard]] Icon unfold_icon() const noexcept { return unfold_; }

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent* event) override;

  private:
    Icon unfold_;
};

/// The console: the messages of the log, in a panel that collapses to its header. Each message
/// stands after its time; its further lines, wrapped or its own, start under its first. Unfolded,
/// it can be made as low as two lines of messages.
class ConsolePanel : public QWidget {
    Q_OBJECT

  public:
    explicit ConsolePanel(Log& log, QWidget* parent = nullptr);

    [[nodiscard]] bool expanded() const noexcept { return expanded_; }
    void set_expanded(bool expanded);
    /// The header, which the main window makes the title bar of the console's dock widget.
    [[nodiscard]] PanelHeader* header() const noexcept { return header_; }

    /// The messages shown, as plain text.
    [[nodiscard]] QString text() const;

  signals:
    void expanded_changed(bool expanded);

  private:
    void append(const LogEntry& entry);

    PanelHeader* header_;
    QTextEdit* text_;
    bool expanded_ = true;
    int errors_ = 0;
};

} // namespace starbench::app
