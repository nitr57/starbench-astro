// SPDX-License-Identifier: GPL-3.0-or-later

// Histograms of images for the editors of process windows: counting the samples of an image on a
// worker thread, drawing the counts and the marker of the samples under the pointer (shared by
// the curve editor and the stretch editor), and HistogramPlot, the plot of the stretch editor.
//
// HistogramPlot shows the histogram of an image over a range of brightness that can be zoomed
// into, with a linear or a logarithmic count axis, a curve over it (the transfer curve of a
// stretch: input brightness across, output brightness up), handles on its lower edge that stand
// for parameters and are dragged or moved with the keys, and the marker of the samples under the
// pointer in the image window.
//
// The counts are kept as cumulative sums per channel. What a column of the plot shows is the
// difference of the cumulative sums at its two edges, read between the bins by linear
// interpolation, that is, as if the samples of a bin were spread evenly over its width. The bins
// of the stretch editor (FloatBins) are a 4096th of their brightness wide, so that the narrow
// peak of the sky background of a linear image spreads over dozens of bins.
//
// Interaction:
// - the wheel zooms the range of brightness about the pointer (Ctrl not needed); with Shift, or a
//   sideways wheel, it moves the range; a drag on the plot where there is no handle moves it too;
// - a click on the plot where there is no handle, a press and release that moves no more than
//   click_distance pixels in between, reports the brightness under the pointer (clicked), which
//   the stretch editor may take for a parameter; a drag starts only beyond that distance;
// - a handle is taken within a few pixels of its triangle or of its line through the plot and
//   dragged; Escape during a drag puts it back. Where handles lie on top of each other, the first
//   movement decides: the handle that can move that way, the one of highest priority among them;
// - with the keyboard (Tab to the plot): Ctrl+Left and Ctrl+Right choose a handle, Left and Right
//   move it by a hundredth of the range shown, with Shift by a thousandth; + and - zoom about it.

#pragma once

#include <starbench/image.h>

#include <QColor>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class QPainter;

namespace starbench::app {

/// A histogram of the samples of each channel of an image: counts[c][b] is the number of samples
/// of channel c in bin b, which reaches from edges[b] to edges[b + 1] (the last bin includes its
/// upper edge). Samples outside the edges and samples without a finite value are not counted in
/// the bins; below[c] and above[c] count the finite samples beyond either end, at_low[c] and
/// at_high[c] the samples exactly at either end (which the first and the last bin count too).
struct SampleHistogram {
    std::vector<std::vector<std::uint64_t>> counts;
    std::vector<double> edges;
    std::vector<std::uint64_t> below;
    std::vector<std::uint64_t> above;
    std::vector<std::uint64_t> at_low;
    std::vector<std::uint64_t> at_high;
    /// The distance between the levels of the samples if all of them lie on the levels of 8 or
    /// 16 bit integers (1/255 or 1/65535), as in an image read from an integer file and not yet
    /// changed; 0 otherwise.
    double level_step = 0.0;
};

/// The histogram of the image in bins bins of equal width from low to high (low < high,
/// bins >= 1); on the calling thread.
[[nodiscard]] SampleHistogram sample_histogram(const Image& image, std::size_t bins, double low,
                                               double high);

/// The bins of the histogram of the stretch editor over 0 to 1, which follow the float format:
/// bin 0 holds 0 to 2^-24, and each octave from 2^-24 to 1 is cut into 4096 bins of equal width.
/// A bin is thus 1/4096 of its brightness wide (2.4e-4 relative): about 2.6e-7 at a sky
/// background of 0.001, where bins of equal width would need four million to be as fine, and
/// 1.2e-4 at 0.5. The bin of a sample is read from the bits of the float, without a logarithm.
struct FloatBins {
    static constexpr int mantissa_bits = 12;
    static constexpr int octaves = 24;
    static constexpr std::size_t count = 1 + (std::size_t{octaves} << mantissa_bits);
    /// The bin of a sample from 0 to 1.
    [[nodiscard]] static std::size_t bin(float sample);
    /// The lower edge of bin k; edge(count) is 1.
    [[nodiscard]] static double edge(std::size_t k);
};

/// The histogram of the image in FloatBins over 0 to 1; on the calling thread.
///
/// Samples on integer levels (SampleHistogram::level_step) fall into the bins unevenly, since a
/// bin is not a whole number of levels wide: one bin holds two levels and its neighbour one, or
/// none, and the histogram would show a comb that is not in the data, also after a curve has
/// pulled the levels apart. The edges are then moved so that each bin reaches over the levels it
/// holds and no further, from half a step below its first level to half a step above its last:
/// each level counts as a range of one step, the bins still follow each other without gaps, and
/// a bin without a level has no width.
///
/// Other samples may lie apart as well, most of all the levels of an integer image after a
/// stretch, which are no longer on integer levels but as few as before: bins with samples then
/// stand alone among empty ones, and a bin of the plot holds one of them or none. Each bin with
/// samples that has empty bins beside it then reaches halfway to the next bin with samples, but
/// no further than the gap on its other side, so that the end of a range of values that lie
/// next to each other stays where it is.
[[nodiscard]] SampleHistogram fine_sample_histogram(const Image& image);

/// The colour of a channel of an RGB image in the histogram and the marker of the plot (red,
/// green, blue); at least 3:1 against field_colour(), on which the plots draw them.
[[nodiscard]] QColor curve_channel_colour(std::size_t channel);

/// How the plots draw a channel: in its colour (RGB) or grey (other numbers of channels), with a
/// line pattern that tells the channels apart without their colours, and its letter (RGB only).
struct ChannelLook {
    QColor colour;
    Qt::PenStyle pattern;
    const char* letter;
};
[[nodiscard]] ChannelLook channel_look(std::size_t channel, std::size_t channels);

/// Draws counts (per channel, columns of equal width across the area) as filled steps behind
/// what else a plot shows: heights relative to the largest count of all channels, on a
/// logarithmic scale (log(1 + count)) or a linear one. A channel without columns is not drawn.
void draw_histogram_columns(QPainter& painter, const QRectF& area,
                            const std::vector<std::vector<double>>& counts, bool logarithmic);

/// One line of the marker of the samples under the pointer: the x of the sample in widget
/// coordinates (not drawn if it is not finite), and where it meets a curve, if it does.
struct MarkerLine {
    double x;
    std::optional<double> y;
};
/// Draws the marker: a line per channel through the area in the channel's look, a dot where it
/// meets the curve and, for RGB, the channel's letter at the top.
void draw_pointer_marker(QPainter& painter, const QRectF& area,
                         const std::vector<MarkerLine>& lines);

/// Computes the histogram of an image on a worker thread of the global pool whenever another
/// image is given; the last one asked for wins.
class HistogramWorker : public QObject {
    Q_OBJECT

  public:
    /// A worker for histograms of bins of equal width from low to high, or (bins 0) of
    /// FloatBins.
    HistogramWorker(std::size_t bins, double low, double high, QObject* parent = nullptr);

    /// The image whose histogram is wanted, or null for none. Computes nothing if it is the
    /// image of the histogram there is (or being computed).
    void set_image(std::shared_ptr<const Image> image);
    /// Whether a computation is running.
    [[nodiscard]] bool pending() const noexcept { return pending_; }
    /// The histogram of the image, or null (none yet, no image, or the computation failed).
    [[nodiscard]] const std::shared_ptr<const SampleHistogram>& histogram() const noexcept {
        return histogram_;
    }

  signals:
    /// histogram() changed.
    void ready();

  private:
    std::size_t bins_;
    double low_;
    double high_;
    std::weak_ptr<const Image> image_;
    bool has_image_ = false;
    std::uint64_t generation_ = 0;
    bool pending_ = false;
    std::shared_ptr<const SampleHistogram> histogram_;
};

/// Counts per channel through a transfer curve: the histogram the samples would have after a
/// curve f, without computing it from the image. bin_edges[k] is f at the
/// lower edge of input bin k (one more value than bins, the last at the upper end); the samples
/// of an input bin are taken as spread evenly over its width, so that they fill f(lower) to
/// f(upper) evenly in the output (f(upper) to f(lower) where the curve falls, as the weights of
/// a selection do above its upper limit). Output bins out_bins of equal width from low to high;
/// samples on the curve at or beyond high go into the last bin, those at or below low into the
/// first. The approximation: within one input bin the curve is taken as a straight line and the
/// samples as evenly spread.
[[nodiscard]] std::vector<std::vector<double>>
transferred_histogram(const SampleHistogram& histogram, std::span<const double> bin_edges,
                      std::size_t out_bins, double low, double high);
/// The same through a curve of each channel: channel_edges[c] are the values of channel c's curve
/// at the edges (one list per channel of the histogram).
[[nodiscard]] std::vector<std::vector<double>>
transferred_histogram(const SampleHistogram& histogram,
                      const std::vector<std::vector<double>>& channel_edges, std::size_t out_bins,
                      double low, double high);

/// Most pixels that the earlier curves of a chain (the curves of Curves before the one being
/// edited, the stretches before the target of a stretch) are applied to for a histogram: a larger
/// image is taken at every k-th pixel in each direction (chain_step), which a pointwise process
/// gives exactly at those pixels.
inline constexpr std::size_t chain_pixels = std::size_t{1} << 22U;
/// The k for an image of the given pixels: the smallest that leaves at most chain_pixels.
[[nodiscard]] std::size_t chain_step(std::size_t pixels);
/// Every step-th pixel of the image in each direction, from the first.
[[nodiscard]] Image every_step(const Image& image, std::size_t step);

/// The plot of the stretch editor.
class HistogramPlot : public QWidget {
    Q_OBJECT

  public:
    /// How a handle looks: a dark, a middle grey or a light triangle.
    enum class Shade { dark, middle, light };

    /// A handle on the lower edge, at a value of the input brightness, which it may take from low
    /// to high.
    struct Handle {
        double value = 0.0;
        double low = 0.0;
        double high = 1.0;
        Shade shade = Shade::middle;
        /// Higher priorities win where handles lie on top of each other.
        int priority = 0;
        /// What the handle stands for, for the plot's tooltip.
        QString help;
    };

    /// The narrowest range of brightness shown, as a fraction of the whole.
    static constexpr double narrowest_view = 1.0 / 65536.0;
    /// The farthest, in pixels in either direction, that the pointer may move between press and
    /// release for a click.
    static constexpr double click_distance = 4.0;

    explicit HistogramPlot(QWidget* parent = nullptr);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

    /// Whether the plot is the small one of a result: lower, no handles, no zoom, no strip; the
    /// channels as areas added up where they overlap, a solid quiet grid, and the values of its
    /// edges and quarters below it.
    void set_compact(bool compact);

    /// The channel drawn strongly, the others faintly behind it (the single channel whose stretch
    /// is edited), or nothing for all alike; all alike at first.
    void set_emphasis(std::optional<std::size_t> channel);
    [[nodiscard]] const std::optional<std::size_t>& emphasis() const noexcept { return emphasis_; }

    /// The counts, per channel, in bins of equal width over the whole range (0 to 1), or none.
    void set_counts(std::vector<std::vector<double>> counts);
    /// The counts in bins with the given edges (one more than bins, from 0 to 1).
    void set_counts(std::vector<std::vector<double>> counts, std::vector<double> edges);
    /// The edges of the bins.
    [[nodiscard]] const std::vector<double>& edges() const noexcept { return edges_; }
    /// The counts of a histogram of samples, in its bins (which should cover 0 to 1).
    void set_histogram(const std::shared_ptr<const SampleHistogram>& histogram);
    [[nodiscard]] bool has_counts() const noexcept { return !cumulative_.empty(); }
    [[nodiscard]] std::size_t bins() const noexcept {
        return cumulative_.empty() ? 0 : cumulative_.front().size() - 1;
    }

    /// The counts in the columns shown: per channel, one value per column of the plot area, each
    /// the number of samples whose brightness lies within the column.
    [[nodiscard]] std::vector<std::vector<double>> column_counts() const;
    /// The samples of channel c with a brightness from low to high, from the counts.
    [[nodiscard]] double count_between(std::size_t channel, double low, double high) const;
    /// All samples in the bins, over all channels.
    [[nodiscard]] double total() const;

    /// The range of brightness shown.
    [[nodiscard]] double view_low() const noexcept { return view_low_; }
    [[nodiscard]] double view_high() const noexcept { return view_high_; }
    /// Shows low to high, kept within 0 to 1 and at least narrowest_view wide.
    void set_view(double low, double high);
    /// Zooms by the factor (above 1 shows a narrower range) about the brightness at.
    void zoom(double factor, double at);
    void show_whole();
    [[nodiscard]] bool whole_shown() const noexcept {
        return view_low_ == 0.0 && view_high_ == 1.0;
    }

    void set_logarithmic(bool logarithmic);
    [[nodiscard]] bool logarithmic() const noexcept { return logarithmic_; }

    /// The curve drawn over the plot: output brightness for input brightness; it may throw, and
    /// then no curve is drawn. An empty function draws none.
    void set_curve(std::function<std::vector<double>(std::span<const double>)> curve);
    /// The curve as drawn: the input brightness at every column edge of the plot area and the
    /// curve's value there; empty without a curve.
    [[nodiscard]] std::vector<std::pair<double, double>> curve_samples() const;

    /// A curve drawn pale behind the curve (the stretch of another target): its function, which
    /// may throw (then it is not drawn), and the channel whose colour it takes, if it is one.
    struct OtherCurve {
        std::function<std::vector<double>(std::span<const double>)> curve;
        std::optional<std::size_t> channel;
    };
    void set_other_curves(std::vector<OtherCurve> curves);
    [[nodiscard]] const std::vector<OtherCurve>& other_curves() const noexcept { return others_; }
    /// The colour a pale curve is drawn in.
    [[nodiscard]] static QColor other_curve_colour(std::optional<std::size_t> channel);

    void set_handles(std::vector<Handle> handles);
    [[nodiscard]] const std::vector<Handle>& handles() const noexcept { return handles_; }
    /// The handle with the keyboard focus (marked while the plot has the focus).
    [[nodiscard]] std::optional<std::size_t> current_handle() const noexcept { return current_; }
    void set_current_handle(std::optional<std::size_t> index);

    /// The samples (one per channel) to mark, or nothing.
    void set_marker(std::optional<std::vector<float>> samples);
    [[nodiscard]] const std::optional<std::vector<float>>& marker() const noexcept {
        return marker_;
    }

    /// The rectangle of the plot area, in widget coordinates, and the strip of the handles below
    /// it.
    [[nodiscard]] QRectF plot_rect() const;
    [[nodiscard]] QRectF handle_strip() const;
    /// A brightness as the x of the plot, and back.
    [[nodiscard]] double to_x(double value) const;
    [[nodiscard]] double from_x(double x) const;
    /// Where the handle is drawn: the tip of its triangle; for a handle outside the range shown,
    /// at the edge of the plot.
    [[nodiscard]] QPointF handle_point(std::size_t index) const;

    [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }

  signals:
    /// The user moved a handle to the value (not yet applied: set_handles follows).
    void handle_moved(std::size_t index, double value);
    /// A drag of a handle ended.
    void drag_finished();
    /// The range shown or the count axis changed.
    void view_changed();
    /// The pointer came onto a handle (its help) or left it (empty text).
    void handle_hovered(const QString& help);
    /// A click on the plot area away from the handles, at the brightness value.
    void clicked(double value);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

  private:
    struct Drag {
        /// The handles that were hit; the first movement chooses one of them.
        std::vector<std::size_t> candidates;
        std::optional<std::size_t> index;
        double start_value = 0.0;
        double start_x = 0.0;
        /// The value under the pointer minus the handle's value at the press.
        double offset = 0.0;
    };
    /// A press on the plot area away from the handles: a click until the pointer moves beyond
    /// click_distance, then a pan where the range can move.
    struct Pan {
        QPointF start;
        double low;
        double high;
        bool moved = false;
    };

    /// The samples of channel c below the brightness, from the counts.
    [[nodiscard]] double cumulative(std::size_t channel, double value) const;
    /// The handles within reach of the position, the nearest first, those as near as it after.
    [[nodiscard]] std::vector<std::size_t> handles_at(QPointF position) const;
    void move_current(double step);
    void draw_handles(QPainter& painter, const QRectF& area) const;
    void draw_curve(QPainter& painter, const QRectF& area) const;
    void draw_other_curves(QPainter& painter, const QRectF& area) const;
    void draw_marker(QPainter& painter, const QRectF& area) const;
    /// The values of the edges and the quarters below the area of the small plot.
    void draw_axis_values(QPainter& painter, const QRectF& area) const;

    bool compact_ = false;
    std::vector<std::vector<double>> cumulative_;
    std::vector<double> edges_;
    double view_low_ = 0.0;
    double view_high_ = 1.0;
    bool logarithmic_ = false;
    std::function<std::vector<double>(std::span<const double>)> curve_;
    std::vector<OtherCurve> others_;
    std::optional<std::size_t> emphasis_;
    std::vector<Handle> handles_;
    std::optional<std::size_t> current_;
    std::optional<std::size_t> hovered_;
    std::optional<std::vector<float>> marker_;
    std::optional<Drag> drag_;
    std::optional<Pan> pan_;
};

} // namespace starbench::app
