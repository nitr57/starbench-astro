// SPDX-License-Identifier: GPL-3.0-or-later

// The parts of the process window of Colour Ranges (process_window.h) besides its settings, above
// them: the hue strip, the choice of the range edited, Pick on Image and the resets.
//
// The hue strip shows the colour circle from 0 to 360 degrees from left to right, as Colour
// Ranges measures hues (starbench/colour_ranges.h): at the top the weight of the range edited at
// each hue (1 where the range takes the hue fully, fading to 0 over its softness), filled in the
// accent; below it the hues as they are, and below them the hues as the settings change them (the
// hue turned, the colour stronger or weaker towards grey, brighter or darker), so that a change
// shows where it acts. A short line marks each border between two of the eight fixed ranges, and
// a dot over the hue band marks the centre of each range whose settings differ from their
// defaults (for the free range the middle of Start to End). A click on the strip edits the range
// that takes the hue clicked most; its tooltip says the hue under the pointer and the ranges that
// take it.
//
// The range edited is chosen with the row of buttons below the strip, one per range: Red to
// Magenta and Free. The settings show the section of that range only; the sections of the others
// are hidden and keep their values. A button whose range differs from its defaults is underlined,
// as the targets of Curves are. Reset Range sets the settings of the range edited back to their
// defaults (for the free range its Start, End and Softness too), Reset All Ranges those of every
// range; the protection and the result stay. With Result: Weight of a range the weight of the
// range edited is shown: the window sets Range shown, which has no row of its own, to it, and a
// set of settings with that result (an icon, a step of the history) opens with its range shown
// edited.
//
// Pick on Image is a state the user switches on, as that of Halo Removal (halo_panel.h): while it
// is on, a click with the left button on the target's image reads the mean colour of the 3 x 3
// pixels about the point in the image as the document shows it without a preview (for an
// adjustment layer: with the layer's stored settings), and edits the range that takes that hue
// most; with the free range edited it moves Start and End so that the range is centred on the
// hue, keeping its length. A pixel without a hue (grey, or without a value) chooses nothing, and
// the status line of the main window says so; picking stays on. Esc, over the image or in the
// window, or the button again end it; the wheel, the middle button and the left button with Space
// held still zoom and pan, and one window picks on an image at a time. While another window's
// preview is shown on the target, Pick on Image does not switch on.

#pragma once

#include <starbench/process.h>

#include <QMetaObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

class QPushButton;
class QShortcut;
class QToolButton;

namespace starbench::app {

class ColourRangesOverlay;
class ImageSession;
class ImageView;
class ParameterForm;
class ProcessWindow;

/// The hue strip (see the top of this file).
class ColourRangeStrip : public QWidget {
    Q_OBJECT

  public:
    explicit ColourRangeStrip(QWidget* parent = nullptr);

    /// The settings shown and the range edited (0 to 8, colour_ranges()).
    void show_settings(const ParameterSet& parameters, std::size_t edited);
    [[nodiscard]] std::size_t edited() const noexcept { return edited_; }

    /// The room of the bands in widget coordinates, the hue at a point across it (0 to 360, none
    /// outside the strip) and where a hue lies across it.
    [[nodiscard]] QRectF area() const;
    [[nodiscard]] std::optional<double> hue_at(QPointF point) const;
    [[nodiscard]] double x_of(double hue) const;
    /// The hues marked as changed: the centres of the ranges whose settings differ from their
    /// defaults, by range.
    [[nodiscard]] std::vector<std::pair<std::size_t, double>> marks() const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  signals:
    /// A click chose the range that takes the hue clicked most.
    void range_clicked(std::size_t range);
    /// The hue under the pointer, or none once it left.
    void hue_hovered(std::optional<double> hue);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

  private:
    std::optional<ParameterSet> parameters_;
    std::size_t edited_ = 0;
};

class ColourRangesPanel : public QWidget {
    Q_OBJECT

  public:
    /// The panel of window, whose form is form; hides every range's section but the first's and
    /// the row of Range shown.
    ColourRangesPanel(ParameterForm& form, ProcessWindow& window);
    ~ColourRangesPanel() override;

    ColourRangesPanel(const ColourRangesPanel&) = delete;
    ColourRangesPanel& operator=(const ColourRangesPanel&) = delete;
    ColourRangesPanel(ColourRangesPanel&&) = delete;
    ColourRangesPanel& operator=(ColourRangesPanel&&) = delete;

    /// The range edited, and choosing it: its section shown, the others hidden.
    [[nodiscard]] std::size_t edited() const noexcept { return edited_; }
    void set_edited(std::size_t range);

    /// Brings the strip, the marks and the pick state up to date for the target and settings.
    void update_state();

    [[nodiscard]] ColourRangeStrip* strip() const noexcept { return strip_; }
    /// The button of a range (0 to 8), and whether it is marked as changed.
    [[nodiscard]] QToolButton* range_button(std::size_t range) const { return buttons_.at(range); }
    [[nodiscard]] static bool marked(const QToolButton& button);
    [[nodiscard]] QPushButton* reset_range_button() const noexcept { return reset_range_; }
    [[nodiscard]] QPushButton* reset_all_button() const noexcept { return reset_all_; }

    /// Pick on Image, and its state.
    [[nodiscard]] QPushButton* pick_button() const noexcept { return pick_; }
    [[nodiscard]] bool picking() const noexcept { return picking_; }
    void set_picking(bool picking);
    /// Picks at a point of the view picked on (widget coordinates), as a click while picking
    /// does: true where the point lies on the image and has a hue, which ends picking; otherwise
    /// false, changing nothing, and for a point without a hue the image hint says why.
    bool pick_at(QPointF widget_point);
    /// The hue of the image as the document shows it, the mean of the 3 x 3 pixels about an
    /// image pixel; none for grey, no colour image, or no values.
    [[nodiscard]] std::optional<double> hue_at_pixel(QPointF image_point) const;
    /// The view picked on; null for none.
    [[nodiscard]] ImageView* pick_view() const;
    /// Whether another window's preview is shown on the target, so that picking waits.
    [[nodiscard]] bool suspended() const;

    [[nodiscard]] std::vector<std::pair<QWidget*, QString>> helped_parts() const;

  signals:
    /// What a click on the image does while picking, or empty: for the
    /// status line of the main window (ProcessWindow::image_hint).
    void hint_changed(const QString& text);
    /// The outcome of a pick, for the message line of the process window.
    void pick_message(const QString& text);
    /// The hue of the strip under the pointer and the ranges that take it, or empty: for the
    /// strip's tooltip.
    void strip_hint_changed(const QString& text);

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    friend class ColourRangesOverlay;

    [[nodiscard]] ImageSession* session() const;
    /// The settings changed in the form: the strip, the marks, and Range shown.
    void settings_changed();
    /// Settings were set as a whole (an icon, a step, Reset): with Result: Weight of a range, the
    /// range shown is edited.
    void settings_set();
    /// Sets the settings of the ranges to their defaults.
    void reset_ranges(const std::vector<std::size_t>& ranges);
    /// Sets Range shown to the range edited where the result shows a weight.
    void follow_shown_range();
    void update_marks();
    void update_overlay();
    void set_watching_keys(bool watching);
    void hover(bool over);
    [[nodiscard]] QString range_name(std::size_t range) const;
    [[nodiscard]] QString hue_text(double hue) const;
    [[nodiscard]] QString pick_hint() const;

    ParameterForm& form_;
    ProcessWindow& window_;
    ColourRangeStrip* strip_ = nullptr;
    std::array<QToolButton*, 9> buttons_{};
    QPushButton* pick_ = nullptr;
    QPushButton* reset_range_ = nullptr;
    QPushButton* reset_all_ = nullptr;
    QShortcut* escape_ = nullptr;
    std::size_t edited_ = 0;
    bool picking_ = false;
    bool space_ = false;
    bool watching_keys_ = false;
    /// Whether the panel sets settings itself, which it then does not take as set from outside.
    bool setting_ = false;
    QPointer<ColourRangesOverlay> overlay_;
    QPointer<ImageView> filtered_;
};

} // namespace starbench::app
