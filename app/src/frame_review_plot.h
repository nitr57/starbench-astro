// SPDX-License-Identifier: GPL-3.0-or-later

// The plots of Frame Review (frame_review_window.h): one to three measures of the frames, each in
// a strip of its own, the strips one above the other on a shared horizontal axis, each with a
// small histogram of its values at its right that shares its vertical axis.
//
// The horizontal axis is the order of the list (a frame per step) or the time the exposures
// began; by time, a pause of more than two hours (the nights apart, or a long interruption) is
// drawn as a narrow gap with a dashed line, and the date of the night after it stands below the
// strips. Frames without a time are left out of the plots by time.
//
// In each strip: the median of the measure as a line and a band of plus and minus k robust sigmas
// around it (frame_review_rules.h; k is that of the first sigma rule of the measure, else 2),
// both per group where the statistics are per filter, drawn over the frames of each group; and
// each rule of the measure as its limit, a dashed line in the problem colour (solid for the rule
// chosen in the list of rules), also per group. A frame is a dot: in the text colour where kept,
// in the problem colour where a rule rejects it, a cross in the problem colour where it is
// rejected by hand and a ring where it is kept by hand against a rule. The frame shown has a
// vertical line in the accent colour through every strip and a ring around its dots.
//
// The pointer: hovering over a strip says which frame lies nearest and its value (the tooltip and
// hover_text; away from the frames the tooltip says what the marks mean); a click shows that frame
// (point_clicked); a press on a rule's limit line and a drag moves the limit (limit_dragged, the
// value under the pointer in the measure's units, for the rule and the group of the line), which
// the window turns into the rule's amount. The menu of the right button adds a rule above or below
// the value clicked, or rejects the frames beyond it by hand.
//
// Thousands of frames: the window gives the plots new data at most a few times a second while
// frames are measured, and the lines of groups are drawn as runs over the frames of one group, so
// that painting stays quick.

#pragma once

#include "frame_review_rules.h"

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <cstddef>
#include <optional>
#include <vector>

namespace starbench::app {

/// How a frame is marked, as the plots draw it.
enum class PlotMark { kept, rule, hand, kept_by_hand };

/// One strip of the plots.
struct PlotStrip {
    review::Measure measure = review::Measure::fwhm;
    QString title;
    /// Per point of PlotData.
    std::vector<double> values;
    /// Per group: the statistics, and the k of the band.
    std::vector<review::Statistics> statistics;
    double band = 2.0;
    /// The limits of the rules of this measure.
    struct Limit {
        int rule = -1;
        std::vector<double> per_group;
        bool chosen = false;
    };
    std::vector<Limit> limits;
};

/// What the plots show.
struct PlotData {
    /// Per point, in the order of the horizontal axis: the row of the list, the place on the
    /// axis, the group, the mark, the frame's name and the reason of a rejection.
    std::vector<int> rows;
    std::vector<double> places;
    std::vector<int> groups;
    std::vector<PlotMark> marks;
    QStringList names;
    QStringList reasons;
    /// The point of the frame shown, -1 where it is not plotted.
    int current = -1;
    /// The range of the axis, and by time the places of the gaps and the dates after them.
    double low = 0.0;
    double high = 1.0;
    bool by_time = false;
    std::vector<double> gaps;
    QStringList gap_dates;
    QString first_date;
    /// The names of the groups, where there is more than one.
    QStringList group_names;
    std::vector<PlotStrip> strips;
    /// Frames left out of a plot by time for want of a time.
    int without_time = 0;
};

class FrameReviewPlot : public QWidget {
    Q_OBJECT

  public:
    explicit FrameReviewPlot(QWidget* parent = nullptr);

    void set_data(PlotData data);
    [[nodiscard]] const PlotData& data() const noexcept { return data_; }
    /// Only the frame shown changed: its point, -1 for none.
    void set_current(int point);

    /// The strip at a point of the widget, -1 for none; the point nearest to it (by the axis),
    /// -1 for none; the value of a strip at a height.
    [[nodiscard]] int strip_at(QPointF point) const;
    [[nodiscard]] int point_at(QPointF point) const;
    [[nodiscard]] double value_at(int strip, double y) const;
    /// Where a point of a strip is drawn (its centre), and the height of a value in a strip.
    [[nodiscard]] QPointF place_of(int strip, int point) const;
    [[nodiscard]] double height_of(int strip, double value) const;
    /// The area of a strip's plot and of its histogram.
    [[nodiscard]] QRectF strip_area(int strip) const;
    [[nodiscard]] QRectF histogram_area(int strip) const;
    /// What the pointer reads where it was last moved over the plots (empty off the points).
    [[nodiscard]] const QString& hover_text() const noexcept { return hover_text_; }
    /// The limit being dragged: its rule, or -1.
    [[nodiscard]] int dragged_rule() const noexcept { return drag_ ? drag_->rule : -1; }

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;
    /// What the marks and lines of the plots mean (the tooltip away from the frames).
    [[nodiscard]] static QString legend();

  signals:
    void point_clicked(int row);
    /// The limit of a rule's line for a group was dragged to value (live, while dragging).
    void limit_dragged(int rule, int group, double value);
    /// The menu: add a rule on a measure above or below a value; reject beyond it by hand.
    void add_rule(review::Measure measure, review::Side side, double value);
    void reject_beyond(review::Measure measure, double value, bool above);

  protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

  private:
    struct Range {
        double low = 0.0;
        double high = 1.0;
    };
    struct Drag {
        int strip = 0;
        int rule = -1;
        int group = 0;
    };

    void find_ranges();
    [[nodiscard]] double label_width() const;
    [[nodiscard]] double axis_height() const;
    [[nodiscard]] double x_of(double place) const;
    /// The limit line under a point of a strip, within a few pixels.
    [[nodiscard]] std::optional<Drag> limit_at(QPointF point) const;
    void paint_strip(QPainter& painter, int strip) const;
    void paint_axis(QPainter& painter) const;
    void hover(QPointF point);

    PlotData data_;
    std::vector<Range> ranges_;
    std::optional<Drag> drag_;
    QString hover_text_;
};

} // namespace starbench::app
