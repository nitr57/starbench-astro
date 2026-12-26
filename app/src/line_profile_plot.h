// SPDX-License-Identifier: GPL-3.0-or-later

// The plot of Line Profile (line_profile_window.h): the values along a line (up) against the
// distance from its start (across), a curve for each channel in the channel's colour
// (channel_look, histogram_plot.h; other numbers of channels than one or three are told apart by
// their line pattern), with a legend above for an image of several channels.
//
// The curves of red, green and blue carry their letter at their end, so that they are told apart
// without the colours; their line has no pattern, whose breaks would look like missing values.
//
// Gaps. A sample without a value (outside the image, or where the image holds no numbers) breaks
// the curve: nothing is drawn there, neither a 0 nor a line across. A sample with a value between
// two gaps is a dot.
//
// Axes. The distance runs from 0 to the length of the line, in pixels or, with a scale, in
// arcseconds. The values span those there are, with a little air, not from 0: a slight slope is
// what the plot is looked at for. Where all are the same the axis reaches a tenth of the value
// above and below it.
//
// The marker is the sample read: the one under the pointer or, while the plot has the keyboard
// focus, the one chosen with a click, Left and Right (by one sample), Home and End.

#pragma once

#include <starbench/line_profile.h>

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace starbench::app {

class LineProfilePlot : public QWidget {
    Q_OBJECT

  public:
    explicit LineProfilePlot(QWidget* parent = nullptr);

    /// The profile shown, of an image with that many channels; null for none, with the note.
    void set_profile(std::shared_ptr<const LineProfile> profile, std::size_t channels);
    /// Arcseconds per pixel for an axis in arcseconds, none for one in pixels.
    void set_scale(std::optional<double> arcsec_per_pixel);
    /// What stands in the place of the plot while there is no profile.
    void set_note(const QString& note);
    [[nodiscard]] const QString& note() const noexcept { return note_; }
    /// Whether a newer profile is computing, for so long that the curves are shown dimmed.
    void set_dimmed(bool dimmed);
    [[nodiscard]] bool dimmed() const noexcept { return dimmed_; }

    /// The index of the sample read, if any.
    [[nodiscard]] std::optional<std::size_t> marker() const;

    /// The area of the curves, invalid without a profile.
    [[nodiscard]] QRectF area() const;
    /// The least and the greatest value of the axis.
    [[nodiscard]] std::pair<double, double> value_range() const noexcept { return range_; }
    /// The name of the distance's axis, with its unit.
    [[nodiscard]] QString distance_title() const;
    /// Where a distance (in pixels of the image) and a value lie, in widget coordinates.
    [[nodiscard]] double x_of(double distance) const;
    [[nodiscard]] double y_of(double value) const;
    /// The sample nearest to a point of the area.
    [[nodiscard]] std::optional<std::size_t> sample_at(QPointF point) const;
    /// The unbroken parts of a channel's curve: the first and the last sample of each.
    [[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> runs(std::size_t channel) const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

  signals:
    /// marker() changed, or the profile it reads.
    void marker_changed();

  protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

  private:
    [[nodiscard]] double value_at(std::size_t channel, std::size_t sample) const;
    void paint_axes(QPainter& painter, const QRectF& room) const;
    void paint_curves(QPainter& painter, const QRectF& room) const;
    void paint_letters(QPainter& painter, const QRectF& room) const;
    void marker_moved();

    std::shared_ptr<const LineProfile> profile_;
    std::size_t channels_ = 0;
    std::pair<double, double> range_{0.0, 1.0};
    std::optional<double> scale_;
    QString note_;
    bool dimmed_ = false;
    /// The pointer over the area, and the sample chosen with a click or the keys.
    std::optional<QPointF> pointer_;
    std::optional<std::size_t> chosen_;
};

} // namespace starbench::app
