// SPDX-License-Identifier: GPL-3.0-or-later

// Texts that change without moving anything: the problem and message lines, states and progress
// texts of the windows. Each keeps one place of a size that does not depend
// on the text it shows, so that neither its window nor the controls around it move when the text
// changes.

#pragma once

#include "icons.h"

#include <QColor>
#include <QCursor>
#include <QFont>
#include <QFontMetrics>
#include <QLabel>
#include <QStringList>
#include <QTextLayout>
#include <QWidget>

#include <optional>
#include <vector>

namespace starbench::app {

class TextPopup;

/// The room a changing text keeps: at least a number of lines and, where the texts it can show
/// are known up front, the lines the tallest of them takes, counted at the width of the place,
/// though no more than the most lines where a most is set. The lines are counted as `SteadyText`
/// wraps them, at words and within a word longer than a line, and are each the font's line
/// spacing high.
struct TextReserve {
    int least_lines = 1;
    /// 0 for no most.
    int most_lines = 0;
    QStringList possible_texts;

    /// The height of the text's lines for a width of the text.
    [[nodiscard]] int height(const QFont& font, int width) const;
};

/// The lines a text takes wrapped to a width, as `SteadyText` wraps it.
[[nodiscard]] int wrapped_line_count(const QString& text, const QFont& font, int width);

/// A text wrapped to a width and cut after a number of lines, as `SteadyText` shows it, also for
/// what paints its words itself (the marks over an image). The last line of a cut text ends with
/// an ellipsis, and with "Show All" after it where a click opens the text.
class CutText {
  public:
    CutText(const QString& text, const QFont& font, int width, int most_lines);

    /// Whether the lines do not show the whole text.
    [[nodiscard]] bool cut() const noexcept { return cut_; }
    /// The size the shown lines take, at most the width given.
    [[nodiscard]] QSize size() const;
    /// Where "Show All" stands in a cut text, from the top left of the text; empty for one that
    /// is whole, and where the line is too short for the words beside it.
    [[nodiscard]] QRect show_all_rect() const;
    /// Paints the lines with their top left at a point; "Show All" in the colour of the link, none
    /// without one.
    void paint(QPainter& painter, const QPoint& at, const QColor& ink,
               const std::optional<QColor>& link) const;

  private:
    /// What the last line shows of a text that needs more lines: all from its start, in one line.
    [[nodiscard]] QString rest() const;

    QString shown_;
    QFont font_;
    QFontMetrics metrics_;
    int width_;
    int spacing_;
    QTextLayout layout_;
    /// The lines shown, of those the layout has.
    int lines_ = 0;
    bool cut_ = false;
};

/// A text that changes without moving anything. It keeps its place once: it takes the width its
/// layout gives it and is as high as its `TextReserve` at that width, measured again when the
/// width, the font or the style changes and never when the text does, so that its size hints
/// do not depend on the text. The text wraps at words, and within a word longer than a line
/// (a path); a text that needs more room than the place keeps is cut at the end of the last line
/// that fits, with an ellipsis, and is whole in the tooltip. "Show All" stands after the ellipsis,
/// and a click anywhere on the cut text opens it whole in front of the window (text_popup.h), to
/// read and copy: a window of a fixed size cannot be made larger for it. A text that fits stays
/// selectable where its owner made it so. The text is plain text, shown with its markup, unless
/// the owner sets another format.
class SteadyText : public QLabel {
    Q_OBJECT

  public:
    explicit SteadyText(QWidget* parent = nullptr);
    SteadyText(const QString& text, QWidget* parent);

    /// The least number of lines kept, 1 by default.
    void set_least_lines(int lines);
    [[nodiscard]] int least_lines() const noexcept { return reserve_.least_lines; }
    /// The most lines kept for the possible texts, 0 (the default) for as many as the tallest
    /// takes; a taller text is cut.
    void set_most_lines(int lines);
    [[nodiscard]] int most_lines() const noexcept { return reserve_.most_lines; }
    /// All texts it can show where they are known up front: the place is as high as the tallest
    /// of them at its width. Texts beyond them are cut where they need more.
    void set_possible_texts(const QStringList& texts);
    [[nodiscard]] const QStringList& possible_texts() const noexcept {
        return reserve_.possible_texts;
    }

    /// The height the place keeps at a width of the whole widget, whatever it shows.
    [[nodiscard]] int reserved_height(int width) const;

    /// The symbol before the first line, in colour (the text's own colour where colour is
    /// invalid), or none. The text moves right by the symbol's room while it has one; the height
    /// kept does not change with it (a text that needs a line more is cut, whole in the tooltip).
    void set_symbol(std::optional<Icon> symbol, const QColor& colour = QColor());
    [[nodiscard]] std::optional<Icon> symbol() const noexcept { return symbol_; }
    /// The width of the room for a symbol with a font: the symbol, as high as a line of the font
    /// and at most 16 pixels, and the room after it.
    [[nodiscard]] static int symbol_room_width(const QFont& font);

    /// Whether a click on a cut text opens it whole, the default. Not where a click on the text
    /// has a meaning of its own, which leads to the whole text: the place then offers no
    /// "Show All" and leaves the click and the pointer to its owner.
    void set_opens_whole(bool opens);
    [[nodiscard]] bool opens_whole() const noexcept { return opens_whole_; }

    /// Whether the text shown is cut, so that the place does not show it whole.
    [[nodiscard]] bool cut() const;
    /// Where "Show All" stands at the end of a cut text; empty for a text a click does not open,
    /// and where the line is too short for the words beside it (a click opens it all the same).
    [[nodiscard]] QRect show_all_rect() const;
    /// Opens the whole text in front of the window, where a click does; else nothing.
    TextPopup* show_all();
    /// The text as plain text, also where it is rich text.
    [[nodiscard]] QString plain_text() const;

    /// Before a layout has given it a width, the least lines; afterwards the reserve at its
    /// width. The width is the least one for a readable line, so that a long text never makes
    /// the window wider.
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;
    [[nodiscard]] bool hasHeightForWidth() const override;
    [[nodiscard]] int heightForWidth(int width) const override;

  signals:
    /// The height kept changed, with the width, the font, the style or the reserve.
    void reserve_changed();

  protected:
    bool event(QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

  private:
    void remeasure();
    /// Whether a click opens the text now: it is cut, and the place enabled.
    [[nodiscard]] bool click_opens() const;
    /// The text cut to the lines the place has now.
    [[nodiscard]] CutText cut_text() const;
    /// The hand of a link over a text a click opens, else the pointer the place had before.
    void update_pointer();
    /// Whether QLabel draws the text whole in the place (else this widget draws it).
    [[nodiscard]] bool label_draws() const;
    [[nodiscard]] int frame_height() const;
    [[nodiscard]] int frame_width() const;
    /// Draws the symbol before the first line, where it has one.
    void paint_symbol(QPainter& painter) const;
    /// The left margin of the symbol's room, or none.
    void apply_symbol_room();

    TextReserve reserve_;
    /// The height kept at the widget's width, once a layout has given it one.
    int kept_ = -1;
    std::optional<Icon> symbol_;
    QColor symbol_colour_;
    bool opens_whole_ = true;
    /// Whether the pointer shows the hand, and the owner's pointer it stands for, if any.
    bool hand_ = false;
    std::optional<QCursor> owners_pointer_;
    /// Whether the left button went down on a text a click opens.
    bool pressed_ = false;
};

/// One place of a fixed height for several steady texts that come and go, such as a window's
/// problem line and its message line. The place keeps its room as a `SteadyText` does, whether
/// any of its texts shows or none; the texts shown lie one below the other in the order they
/// were added, each as high as its text needs, the last one shown taking the room left, where
/// it is cut if it needs more. Their owner shows and hides them; none of it moves the window.
class SteadyTextPlace : public QWidget {
    Q_OBJECT

  public:
    explicit SteadyTextPlace(QWidget* parent = nullptr);

    /// Adds a text, hidden until its owner shows it, in the colour given.
    SteadyText* add_text(const QString& name, const QColor& colour);
    [[nodiscard]] const std::vector<SteadyText*>& texts() const noexcept { return texts_; }

    /// As `SteadyText::set_least_lines`, at least one line for each text.
    void set_least_lines(int lines);
    /// As `SteadyText::set_possible_texts`.
    void set_possible_texts(const QStringList& texts);
    [[nodiscard]] int reserved_height(int width) const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;
    [[nodiscard]] bool hasHeightForWidth() const override;
    [[nodiscard]] int heightForWidth(int width) const override;

  signals:
    void reserve_changed();

  protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    void remeasure();
    /// Places the texts shown, one below the other.
    void place_texts();

    TextReserve reserve_;
    std::vector<SteadyText*> texts_;
    int kept_ = -1;
};

} // namespace starbench::app
