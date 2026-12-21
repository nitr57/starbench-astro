// SPDX-License-Identifier: GPL-3.0-or-later

// The target line of a process window: what the window acts on, in one line above its buttons.
// At the left the target symbol and the text ("Target: M31 › Stars", "Target: M31 · pinned"),
// after it a muted note ("follows the active image"), at the right end the pin. Where the line is
// too narrow, the note gives way first and is cut at its end; then the image's name is cut in its
// middle, so that the end of the text (the layer, "through the selection", "pinned") stays. The
// room the line asks for does not grow with a longer name, so that the name never makes the
// window wider. Its tooltip holds the whole text, the note and the image's file.
//
// The layer part of the text can be a chooser (chooser), a small choice in the line itself, such
// as the active layer or all layers of the image: the wording marks its place with
// chooser_marker, and the line places the chooser there, with the rest of the text after it.
// The chooser stays whole where the line is narrow; the name before it is cut. The line keeps the
// chooser's height whether it shows it or not, so that it does not change its height when the
// chooser comes or goes.

#pragma once

#include <QChar>
#include <QString>
#include <QWidget>

class QComboBox;
class QFontMetrics;
class QToolButton;

namespace starbench::app {

class TargetLine : public QWidget {
    Q_OBJECT

  public:
    /// Stands for the image's name in a wording until it is shown: a character of private use.
    static constexpr QChar name_marker{0xE000};
    /// Stands for the chooser in a wording: the next character of private use.
    static constexpr QChar chooser_marker{0xE001};

    explicit TargetLine(QWidget* parent = nullptr);

    /// Sets what the line says: wording with name_marker where the image's name goes (or without
    /// it), the name, and the muted note after it (or nothing). file is added to the tooltip.
    /// A wording with chooser_marker shows the chooser there, as its owner has filled it; one
    /// without hides it.
    void set_target(const QString& wording, const QString& name, const QString& note,
                    const QString& file = QString());

    /// The least the line asks room for, whatever it says: the wording with a name of the
    /// longest length it asks room for, and the note; so that the window keeps its width when
    /// the target changes, also when an image is opened.
    void set_least_asked(const QString& wording, const QString& note);

    /// The text, with the whole name and the chooser's current text in its place, and the note.
    [[nodiscard]] QString text() const;
    [[nodiscard]] QString note() const { return note_; }

    /// The pin at the right end of the line; its owner sets its icon, size and meaning. A hidden
    /// pin takes no room (its owner calls updateGeometry after showing or hiding it).
    [[nodiscard]] QToolButton* pin() const noexcept { return pin_; }

    /// The chooser in the line (see the top of this file); its owner fills it and decides what
    /// it means. Hidden unless the wording has chooser_marker.
    [[nodiscard]] QComboBox* chooser() const noexcept { return chooser_; }

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    /// Where the parts of the text go in the room for the text: the text before the chooser as
    /// shown (cut to fit; the whole text without a chooser), the left edge of the chooser and of
    /// the text after it, and where the text ends, all from the left edge of the text.
    struct Parts {
        QString before;
        int chooser_left = 0;
        QString after;
        int after_left = 0;
        int end = 0;
    };
    [[nodiscard]] Parts parts(int room, const QFontMetrics& metrics) const;
    [[nodiscard]] bool shows_chooser() const;
    [[nodiscard]] QSize chooser_size() const;
    /// The width of the room for the text and the note: what the symbol and the pin leave.
    [[nodiscard]] int text_room(int width) const;
    [[nodiscard]] int pin_room() const;
    void place_pin();
    void place_chooser();

    QString wording_;
    QString name_;
    QString note_;
    QString least_wording_;
    QString least_note_;
    QToolButton* pin_;
    QComboBox* chooser_;
};

} // namespace starbench::app
