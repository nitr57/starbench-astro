// SPDX-License-Identifier: GPL-3.0-or-later

// A text shown whole in front of its window, for a place that is too small for it: a message in a
// window of a fixed size.

#pragma once

#include <QFrame>
#include <QString>

class QPlainTextEdit;
class QPushButton;

namespace starbench::app {

/// A text in a frame in front of the window, to read, select and copy. It opens over the place
/// the text is cut in, at least as wide, wraps at words, is as high as the text needs and scrolls
/// where that is more than half the screen. A click beside it or Escape closes it; the window
/// below keeps its size.
class TextPopup : public QFrame {
    Q_OBJECT

  public:
    /// Opens the text over `place`, whose window it belongs to; deleted when it closes.
    static TextPopup* open(const QString& text, QWidget& place);

    [[nodiscard]] const QString& text() const noexcept { return text_; }
    [[nodiscard]] QPlainTextEdit* view() const noexcept { return view_; }
    [[nodiscard]] QPushButton* copy_button() const noexcept { return copy_; }

  private:
    TextPopup(const QString& text, QWidget& place);

    /// Its size for the text and its place, on the screen of `place`.
    void place_over(const QWidget& place);

    /// The text as given: the view would turn its no-break spaces into spaces.
    QString text_;
    QPlainTextEdit* view_;
    QPushButton* copy_;
};

} // namespace starbench::app
