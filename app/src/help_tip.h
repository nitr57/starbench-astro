// SPDX-License-Identifier: GPL-3.0-or-later

// The explanation of what is under the pointer, shown in its tooltip. A window or panel says
// what the control under the pointer does (set_text); when the pointer rests, the tooltip shows
// it after the control's own tooltip, which says what the control is or why it cannot act now
// ("There is no image to apply the process to."). The explanation takes no room in the window.

#pragma once

#include <QObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QString>

class QHelpEvent;
class QWidget;

namespace starbench::app {

/// Shows the explanation of what is under the pointer in the tooltip of the widgets of a scope
/// (a window, a panel). The owner keeps the text up to date as the pointer moves (on Enter and
/// Leave of its controls, or on the parts of a plot); the tooltip shows the text given last and
/// follows it while it is on screen. A widget with a tooltip of its own shows that first and the
/// explanation below it; the same text is shown once. Where the pointer rests on the scope
/// itself, or on a plain container of it, and nothing else is said, the fallback (what the
/// window does) is shown. Nothing is shown while the keyboard moves: the tooltip is the
/// pointer's.
///
/// Of nested scopes, the innermost explains its widgets.
class HelpTip : public QObject {
    Q_OBJECT

  public:
    /// Explains the widgets of `scope` and its children in the same window; owned by `scope`.
    explicit HelpTip(QWidget* scope);
    ~HelpTip() override;

    HelpTip(const HelpTip&) = delete;
    HelpTip& operator=(const HelpTip&) = delete;

    /// The explanation of what is under the pointer now, empty for none.
    void set_text(const QString& text);
    [[nodiscard]] const QString& text() const noexcept { return text_; }

    /// Shown where the pointer rests on the scope or a plain container in it and nothing else
    /// explains the place; empty for nothing.
    void set_fallback(const QString& text);
    [[nodiscard]] const QString& fallback() const noexcept { return fallback_; }

    [[nodiscard]] QWidget* scope() const noexcept { return scope_; }

    /// The tooltip of a widget whose own tooltip is `own` and whose explanation is `help`: the
    /// own text first and the explanation below it, the same text once; rich text that wraps
    /// at words. Empty when both are empty.
    [[nodiscard]] static QString compose(const QString& own, const QString& help);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// Whether `widget` is one this tip explains: in its scope, and no inner scope's.
    [[nodiscard]] bool explains(const QWidget* widget) const;
    /// Shows the tooltip for `widget` at the place of `event`; true when it is handled.
    bool show_for(QWidget* widget, const QHelpEvent& event);
    /// What `widget` says without the explanation: the tooltip Qt shows for it, or empty.
    [[nodiscard]] QString own_tooltip(QWidget* widget, const QHelpEvent& event);
    /// The tooltip on screen again for the current text, where it is still this tip's.
    void follow(bool changed = true);

    QWidget* scope_;
    QString text_;
    QString fallback_;
    /// Asking a widget for its own tooltip sends it the event again: no tip handles it then,
    /// so that what an outer scope would add is not taken for the widget's own.
    static bool asking_;
    /// The widget, item (for a view) and complete text of the tooltip on screen.
    QPointer<QWidget> shown_on_;
    QPersistentModelIndex shown_item_;
    QString shown_;
};

} // namespace starbench::app
