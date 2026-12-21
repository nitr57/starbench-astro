// SPDX-License-Identifier: GPL-3.0-or-later

#include "histogram_plot.h"

#include "background.h"
#include "numbers.h"
#include "section_title.h"
#include "style.h"

#include <QFocusEvent>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QThreadPool>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <exception>
#include <limits>
#include <utility>

namespace starbench::app {

namespace {

/// Margin around the plot area, in pixels.
constexpr double margin = 6.0;
/// Height of the strip of the handles below the plot area.
constexpr double strip_height = 16.0;
/// Half the width and the height of a handle's triangle.
constexpr double handle_half_width = 6.0;
constexpr double handle_height = 12.0;
/// Distance in pixels within which a press takes a handle: in the strip, and along its line
/// through the plot area.
constexpr double strip_reach = 9.0;
constexpr double line_reach = 4.0;
/// Fraction of the range shown that the arrow keys move a handle by, without and with Shift.
constexpr double coarse_fraction = 0.01;
constexpr double fine_fraction = 0.001;
/// Zoom of one notch of the wheel, and of the + and - keys.
constexpr double wheel_zoom = 1.25;
constexpr double key_zoom = 2.0;

/// Opacity of the fills and outlines of a histogram: faint behind a curve that is edited, and
/// stronger where the histogram is what is looked at.
constexpr int faint_fill_alpha = 16;
constexpr int faint_line_alpha = 140;
/// The areas of the channels of the small plot of a result (the Histogram panel): 22 % of their
/// colour, so that the plot beside the image stays quiet, and its outlines nearly whole.
constexpr int compact_fill_alpha = 56;
constexpr int compact_line_alpha = 230;

/// The values below the small plot: their font, a pixel smaller than the plot's.
QFont axis_font(const QFont& font) { return small_text_font(font); }

/// The height of the line of the values below the small plot.
double axis_height(const QFont& font) { return QFontMetricsF(axis_font(font)).height() + 2.0; }

} // namespace

// --- Counting ---------------------------------------------------------------------------------

SampleHistogram sample_histogram(const Image& image, std::size_t bins, double low, double high) {
    SampleHistogram histogram;
    histogram.counts.assign(image.channels(), std::vector<std::uint64_t>(bins, 0));
    histogram.below.assign(image.channels(), 0);
    histogram.above.assign(image.channels(), 0);
    histogram.at_low.assign(image.channels(), 0);
    histogram.at_high.assign(image.channels(), 0);
    histogram.edges.resize(bins + 1);
    for (std::size_t k = 0; k < bins; ++k) {
        histogram.edges[k] =
            low + (high - low) * static_cast<double>(k) / static_cast<double>(bins);
    }
    histogram.edges[bins] = high;
    const double scale = static_cast<double>(bins) / (high - low);
    for (std::size_t c = 0; c < image.channels(); ++c) {
        std::vector<std::uint64_t>& counts = histogram.counts[c];
        std::uint64_t below = 0;
        std::uint64_t above = 0;
        std::uint64_t at_low = 0;
        std::uint64_t at_high = 0;
        for (const float sample : image.plane(c)) {
            const auto value = static_cast<double>(sample);
            if (!(value >= low && value <= high)) {
                below += value < low && std::isfinite(value) ? 1U : 0U;
                above += value > high && std::isfinite(value) ? 1U : 0U;
                continue;
            }
            at_low += value == low ? 1U : 0U;
            at_high += value == high ? 1U : 0U;
            const auto bin = static_cast<std::size_t>((value - low) * scale);
            ++counts[std::min(bin, bins - 1)];
        }
        histogram.below[c] = below;
        histogram.above[c] = above;
        histogram.at_low[c] = at_low;
        histogram.at_high[c] = at_high;
    }
    return histogram;
}

std::size_t FloatBins::bin(float sample) {
    if (!(sample >= std::ldexp(1.0F, -octaves))) {
        return 0;
    }
    if (sample >= 1.0F) {
        return count - 1;
    }
    // The exponent (from -24 to -1) and the leading bits of the significand.
    const auto bits = std::bit_cast<std::uint32_t>(sample);
    const std::size_t exponent = static_cast<std::size_t>(bits >> 23U) - std::size_t{127 - octaves};
    const std::size_t significand = (bits >> (23U - mantissa_bits)) & ((1U << mantissa_bits) - 1U);
    return 1 + (exponent << mantissa_bits) + significand;
}

double FloatBins::edge(std::size_t k) {
    if (k == 0) {
        return 0.0;
    }
    if (k >= count) {
        return 1.0;
    }
    const std::size_t index = k - 1;
    const auto octave = static_cast<int>(index >> mantissa_bits);
    const auto significand = static_cast<double>(index & ((std::size_t{1} << mantissa_bits) - 1));
    return std::ldexp(1.0 + significand / static_cast<double>(1U << mantissa_bits),
                      octave - octaves);
}

SampleHistogram fine_sample_histogram(const Image& image) {
    SampleHistogram histogram;
    const std::size_t channels = image.channels();
    histogram.counts.assign(channels, std::vector<std::uint64_t>(FloatBins::count, 0));
    histogram.below.assign(channels, 0);
    histogram.above.assign(channels, 0);
    histogram.at_low.assign(channels, 0);
    histogram.at_high.assign(channels, 0);
    histogram.edges.resize(FloatBins::count + 1);
    for (std::size_t k = 0; k <= FloatBins::count; ++k) {
        histogram.edges[k] = FloatBins::edge(k);
    }
    // Whether every sample from 0 to 1 lies on a level of 8 or of 16 bits: a float holds such a
    // level to well within a hundredth of a 16 bit step.
    bool on_8_bits = true;
    bool on_16_bits = true;
    const auto on_level = [](float sample, float levels) {
        const float scaled = sample * levels;
        return std::abs(scaled - std::round(scaled)) < 0.01F;
    };
    for (std::size_t c = 0; c < channels; ++c) {
        std::vector<std::uint64_t>& counts = histogram.counts[c];
        std::uint64_t below = 0;
        std::uint64_t above = 0;
        std::uint64_t at_low = 0;
        std::uint64_t at_high = 0;
        for (const float sample : image.plane(c)) {
            if (!(sample >= 0.0F && sample <= 1.0F)) {
                below += sample < 0.0F && std::isfinite(sample) ? 1U : 0U;
                above += sample > 1.0F && std::isfinite(sample) ? 1U : 0U;
                continue;
            }
            if (on_16_bits) {
                on_16_bits = on_level(sample, 65535.0F);
                on_8_bits = on_8_bits && on_level(sample, 255.0F);
            }
            at_low += sample == 0.0F ? 1U : 0U;
            at_high += sample == 1.0F ? 1U : 0U;
            ++counts[FloatBins::bin(sample)];
        }
        histogram.below[c] = below;
        histogram.above[c] = above;
        histogram.at_low[c] = at_low;
        histogram.at_high[c] = at_high;
    }
    if (on_16_bits) {
        // Each bin from half a step below its first level to half a step above its last.
        const double levels = on_8_bits ? 255.0 : 65535.0;
        histogram.level_step = 1.0 / levels;
        for (double& edge : histogram.edges) {
            edge = std::clamp((std::ceil(edge * levels) - 0.5) / levels, 0.0, 1.0);
        }
        // The last bin holds the highest level, up to 1.
        histogram.edges.back() = 1.0;
        return histogram;
    }
    // Values apart from each other, as the levels of an integer image are after a stretch: each
    // bin with samples reaches halfway to the next one with samples.
    std::vector<std::size_t> filled;
    for (std::size_t k = 0; k < FloatBins::count; ++k) {
        for (std::size_t c = 0; c < channels; ++c) {
            if (histogram.counts[c][k] != 0) {
                filled.push_back(k);
                break;
            }
        }
    }
    // The value at a place between the edges of the float format, in bins.
    const auto value_at = [](double place) {
        const double whole = std::floor(place);
        const auto k = static_cast<std::size_t>(whole);
        const double low = FloatBins::edge(k);
        return low + (place - whole) * (FloatBins::edge(k + 1) - low);
    };
    for (std::size_t i = 0; i + 1 < filled.size(); ++i) {
        const std::size_t gap = filled[i + 1] - filled[i];
        if (gap == 1) {
            continue;
        }
        // No further than the gaps beside this one: a bin at the end of a run of values next to
        // each other does not reach into the empty range beyond it.
        // At either end of the values the gap on the far side stands for the missing one.
        const bool first = i == 0;
        const bool last = i + 2 >= filled.size();
        const std::size_t gap_before = first ? gap : filled[i] - filled[i - 1];
        const std::size_t gap_after = last ? gap : filled[i + 2] - filled[i + 1];
        const std::size_t before = first ? gap_after : gap_before;
        const std::size_t after = last ? gap_before : gap_after;
        const double half = static_cast<double>(gap) / 2.0;
        const double up = std::max(0.5, std::min(half, static_cast<double>(before)));
        const double down = std::max(0.5, std::min(half, static_cast<double>(after)));
        const double upper = value_at(static_cast<double>(filled[i]) + 0.5 + up);
        const double lower = value_at(static_cast<double>(filled[i + 1]) + 0.5 - down);
        // The empty bins between them have no width, but for the last, which has what is left.
        for (std::size_t k = filled[i] + 1; k < filled[i + 1]; ++k) {
            histogram.edges[k] = upper;
        }
        histogram.edges[filled[i + 1]] = lower;
    }
    return histogram;
}

std::vector<std::vector<double>>
transferred_histogram(const SampleHistogram& histogram,
                      const std::vector<std::vector<double>>& channel_edges, std::size_t out_bins,
                      double low, double high) {
    std::vector<std::vector<double>> result(histogram.counts.size(),
                                            std::vector<double>(out_bins, 0.0));
    if (out_bins == 0) {
        return result;
    }
    const auto out = static_cast<double>(out_bins);
    const double scale = out / (high - low);
    for (std::size_t c = 0; c < histogram.counts.size() && c < channel_edges.size(); ++c) {
        const auto& counts = histogram.counts[c];
        const std::vector<double>& bin_edges = channel_edges[c];
        std::vector<double>& bins = result[c];
        if (bin_edges.empty()) {
            continue;
        }
        const std::size_t inputs = std::min(counts.size(), bin_edges.size() - 1);
        for (std::size_t k = 0; k < inputs; ++k) {
            if (counts[k] == 0) {
                continue;
            }
            const auto count = static_cast<double>(counts[k]);
            // A curve that falls over the bin spreads its samples over the same values.
            const double p0 = (std::min(bin_edges[k], bin_edges[k + 1]) - low) * scale;
            const double p1 = (std::max(bin_edges[k], bin_edges[k + 1]) - low) * scale;
            if (!std::isfinite(p0) || !std::isfinite(p1)) {
                continue;
            }
            const double width = p1 - p0;
            if (width <= 1e-9) {
                const double at = std::clamp(std::floor(p0), 0.0, out - 1.0);
                bins[static_cast<std::size_t>(at)] += count;
                continue;
            }
            // What lies beyond either end goes into the first or last bin.
            if (p0 < 0.0) {
                bins.front() += count * (std::min(p1, 0.0) - p0) / width;
            }
            if (p1 > out) {
                bins.back() += count * (p1 - std::max(p0, out)) / width;
            }
            const double from = std::max(p0, 0.0);
            const double to = std::min(p1, out);
            if (!(to > from)) {
                continue;
            }
            const auto first = static_cast<std::size_t>(std::floor(from));
            const auto last = std::min(out_bins - 1, static_cast<std::size_t>(std::ceil(to)) - 1);
            for (std::size_t j = first; j <= last; ++j) {
                const auto edge = static_cast<double>(j);
                const double overlap = std::min(to, edge + 1.0) - std::max(from, edge);
                if (overlap > 0.0) {
                    bins[j] += count * overlap / width;
                }
            }
        }
    }
    return result;
}

std::vector<std::vector<double>> transferred_histogram(const SampleHistogram& histogram,
                                                       std::span<const double> bin_edges,
                                                       std::size_t out_bins, double low,
                                                       double high) {
    return transferred_histogram(
        histogram,
        std::vector<std::vector<double>>(histogram.counts.size(),
                                         std::vector<double>(bin_edges.begin(), bin_edges.end())),
        out_bins, low, high);
}

std::size_t chain_step(std::size_t pixels) {
    std::size_t step = 1;
    while (pixels / (step * step) > chain_pixels) {
        ++step;
    }
    return step;
}

Image every_step(const Image& image, std::size_t step) {
    const std::size_t width = (image.width() + step - 1) / step;
    const std::size_t height = (image.height() + step - 1) / step;
    Image taken = Image::uninitialized(width, height, image.channels());
    taken.metadata() = image.metadata();
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                taken.at(x, y, c) = image.at(x * step, y * step, c);
            }
        }
    }
    return taken;
}

// --- Drawing ----------------------------------------------------------------------------------

QColor curve_channel_colour(std::size_t channel) {
    // Red, green and blue of the theme, with 3:1 against the field they are drawn on.
    return channel_colour(channel);
}

ChannelLook channel_look(std::size_t channel, std::size_t channels) {
    static const std::array<Qt::PenStyle, 3> patterns{Qt::SolidLine, Qt::DashLine, Qt::DotLine};
    const Qt::PenStyle pattern = patterns[channel % patterns.size()];
    if (channels == 3) {
        static const std::array<const char*, 3> letters{"R", "G", "B"};
        return ChannelLook{curve_channel_colour(channel), pattern, letters[channel]};
    }
    return ChannelLook{secondary_text_colour(), pattern, ""};
}

namespace {

/// Draws the columns as draw_histogram_columns does, the areas of the channels with fill_mode
/// (additive where they overlap, for the small plot of a result).
void draw_columns(QPainter& painter, const QRectF& area,
                  const std::vector<std::vector<double>>& counts, bool logarithmic, int fill_alpha,
                  int line_alpha,
                  QPainter::CompositionMode fill_mode = QPainter::CompositionMode_SourceOver,
                  std::optional<std::size_t> emphasis = std::nullopt) {
    if (counts.empty()) {
        return;
    }
    double most = 0.0;
    for (const auto& channel : counts) {
        for (const double count : channel) {
            most = std::max(most, count);
        }
    }
    if (!(most > 0.0)) {
        return;
    }
    const double top = logarithmic ? std::log1p(most) : most;
    const std::size_t channels = counts.size();
    for (std::size_t c = 0; c < channels; ++c) {
        const auto& columns = counts[c];
        if (columns.empty()) {
            // A channel not shown, such as the others beside a single colour channel.
            continue;
        }
        const auto total = static_cast<double>(columns.size());
        QPainterPath path(QPointF(area.left(), area.bottom()));
        for (std::size_t b = 0; b < columns.size(); ++b) {
            const double value = logarithmic ? std::log1p(columns[b]) : columns[b];
            const double height = value / top * area.height();
            const double left = area.left() + static_cast<double>(b) / total * area.width();
            const double right = area.left() + static_cast<double>(b + 1) / total * area.width();
            path.lineTo(left, area.bottom() - height);
            path.lineTo(right, area.bottom() - height);
        }
        path.lineTo(area.right(), area.bottom());
        path.closeSubpath();
        const ChannelLook look = channel_look(c, channels);
        // A channel behind the one emphasised: a third as strong.
        const int faint = emphasis && *emphasis != c ? 3 : 1;
        QColor fill = look.colour;
        fill.setAlpha(fill_alpha / faint);
        painter.setCompositionMode(fill_mode);
        painter.fillPath(path, fill);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        QColor line = look.colour;
        line.setAlpha(line_alpha / faint);
        painter.setPen(QPen(line, 1.0, look.pattern));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
    }
}

} // namespace

void draw_histogram_columns(QPainter& painter, const QRectF& area,
                            const std::vector<std::vector<double>>& counts, bool logarithmic) {
    draw_columns(painter, area, counts, logarithmic, faint_fill_alpha, faint_line_alpha);
}

void draw_pointer_marker(QPainter& painter, const QRectF& area,
                         const std::vector<MarkerLine>& lines) {
    QFont font = painter.font();
    font.setPointSizeF(font.pointSizeF() * 0.85);
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const std::size_t channels = lines.size();
    for (std::size_t c = 0; c < channels; ++c) {
        const double x = lines[c].x;
        if (!std::isfinite(x)) {
            continue;
        }
        const ChannelLook look = channel_look(c, channels);
        const QColor colour = look.colour;
        painter.setPen(QPen(colour, 1.5, look.pattern));
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        if (lines[c].y) {
            const double y = std::clamp(*lines[c].y, area.top(), area.bottom());
            painter.setPen(QPen(text_colour(), 1.0));
            painter.setBrush(colour);
            painter.drawEllipse(QPointF(x, y), 3.5, 3.5);
        }
        // The channel's letter at the top, so that the lines are told apart without colour; one
        // line below the other, so that the letters of lines close together stay apart.
        const QString letter = QString::fromLatin1(look.letter);
        if (!letter.isEmpty()) {
            const double width = metrics.horizontalAdvance(letter);
            const QRectF box(x + 2.0, area.top() + 1.0 + static_cast<double>(c) * metrics.height(),
                             width + 2.0, metrics.height());
            painter.setPen(colour);
            painter.drawText(box, Qt::AlignLeft | Qt::AlignTop, letter);
        }
    }
}

// --- HistogramWorker --------------------------------------------------------------------------

HistogramWorker::HistogramWorker(std::size_t bins, double low, double high, QObject* parent)
    : QObject(parent), bins_(bins), low_(low), high_(high) {}

void HistogramWorker::set_image(std::shared_ptr<const Image> image) {
    if (has_image_ == (image != nullptr) && !image_.expired() && image_.lock() == image) {
        return;
    }
    ++generation_;
    image_ = image;
    has_image_ = image != nullptr;
    if (!image) {
        pending_ = false;
        histogram_.reset();
        emit ready();
        return;
    }
    pending_ = true;
    const std::uint64_t generation = generation_;
    const std::size_t bins = bins_;
    const double low = low_;
    const double high = high_;
    run_in_background<std::shared_ptr<const SampleHistogram>>(
        *QThreadPool::globalInstance(), this,
        [image, bins, low, high](const std::function<void(double)>& /*progress*/) {
            return std::make_shared<const SampleHistogram>(
                bins == 0 ? fine_sample_histogram(*image)
                          : sample_histogram(*image, bins, low, high));
        },
        [this, generation](Outcome<std::shared_ptr<const SampleHistogram>> outcome) {
            if (generation != generation_) {
                return;
            }
            pending_ = false;
            if (auto* histogram = std::get_if<0>(&outcome)) {
                histogram_ = std::move(*histogram);
            } else {
                histogram_.reset();
            }
            emit ready();
        });
}

// --- HistogramPlot ----------------------------------------------------------------------------

HistogramPlot::HistogramPlot(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QSize HistogramPlot::sizeHint() const {
    return compact_ ? QSize{380, 50 + static_cast<int>(axis_height(font()))} : QSize{380, 165};
}

QSize HistogramPlot::minimumSizeHint() const { return compact_ ? QSize{220, 30} : QSize{220, 52}; }

void HistogramPlot::set_compact(bool compact) {
    compact_ = compact;
    setFocusPolicy(compact ? Qt::NoFocus : Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding,
                  compact ? QSizePolicy::Preferred : QSizePolicy::Expanding);
    updateGeometry();
    update();
}

void HistogramPlot::set_counts(std::vector<std::vector<double>> counts) {
    std::vector<double> edges;
    if (!counts.empty()) {
        const std::size_t bins = counts.front().size();
        for (std::size_t k = 0; k <= bins; ++k) {
            edges.push_back(k == bins ? 1.0 : static_cast<double>(k) / static_cast<double>(bins));
        }
    }
    set_counts(std::move(counts), std::move(edges));
}

void HistogramPlot::set_counts(std::vector<std::vector<double>> counts, std::vector<double> edges) {
    cumulative_.clear();
    edges_ = std::move(edges);
    for (const auto& channel : counts) {
        std::vector<double> sums(channel.size() + 1, 0.0);
        for (std::size_t k = 0; k < channel.size(); ++k) {
            sums[k + 1] = sums[k] + channel[k];
        }
        cumulative_.push_back(std::move(sums));
    }
    if (!cumulative_.empty() && edges_.size() != cumulative_.front().size()) {
        cumulative_.clear();
        edges_.clear();
    }
    update();
}

void HistogramPlot::set_histogram(const std::shared_ptr<const SampleHistogram>& histogram) {
    std::vector<std::vector<double>> counts;
    std::vector<double> edges;
    if (histogram) {
        for (const auto& channel : histogram->counts) {
            counts.emplace_back(channel.begin(), channel.end());
        }
        edges = histogram->edges;
    }
    set_counts(std::move(counts), std::move(edges));
}

double HistogramPlot::cumulative(std::size_t channel, double value) const {
    const std::vector<double>& sums = cumulative_[channel];
    if (!(value > edges_.front())) {
        return 0.0;
    }
    if (value >= edges_.back()) {
        return sums.back();
    }
    // Between the edges of a bin by linear interpolation.
    const auto above = std::upper_bound(edges_.begin(), edges_.end(), value);
    const auto k = static_cast<std::size_t>(above - edges_.begin()) - 1;
    const double width = edges_[k + 1] - edges_[k];
    const double fraction = width > 0.0 ? (value - edges_[k]) / width : 1.0;
    return sums[k] + fraction * (sums[k + 1] - sums[k]);
}

double HistogramPlot::count_between(std::size_t channel, double low, double high) const {
    if (channel >= cumulative_.size()) {
        return 0.0;
    }
    return std::max(0.0, cumulative(channel, high) - cumulative(channel, low));
}

double HistogramPlot::total() const {
    double sum = 0.0;
    for (const auto& sums : cumulative_) {
        sum += sums.back();
    }
    return sum;
}

std::vector<std::vector<double>> HistogramPlot::column_counts() const {
    const QRectF area = plot_rect();
    const auto columns =
        static_cast<std::size_t>(std::max(1.0, std::round(std::max(area.width(), 1.0))));
    std::vector<std::vector<double>> counts;
    const double width = view_high_ - view_low_;
    for (std::size_t c = 0; c < cumulative_.size(); ++c) {
        std::vector<double> channel(columns, 0.0);
        for (std::size_t j = 0; j < columns; ++j) {
            const double low =
                view_low_ + width * static_cast<double>(j) / static_cast<double>(columns);
            const double high = j + 1 == columns ? view_high_
                                                 : view_low_ + width * static_cast<double>(j + 1) /
                                                                   static_cast<double>(columns);
            channel[j] = count_between(c, low, high);
        }
        counts.push_back(std::move(channel));
    }
    return counts;
}

void HistogramPlot::set_view(double low, double high) {
    const double width = std::clamp(high - low, narrowest_view, 1.0);
    const double start = std::clamp(low, 0.0, 1.0 - width);
    // The whole range exactly, so that whole_shown() can tell.
    const double end = width >= 1.0 ? 1.0 : start + width;
    if (start == view_low_ && end == view_high_) {
        return;
    }
    view_low_ = width >= 1.0 ? 0.0 : start;
    view_high_ = end;
    update();
    emit view_changed();
}

void HistogramPlot::zoom(double factor, double at) {
    const double width = view_high_ - view_low_;
    const double narrower = std::clamp(width / factor, narrowest_view, 1.0);
    const double fraction = width > 0.0 ? (at - view_low_) / width : 0.5;
    const double low = at - fraction * narrower;
    set_view(low, low + narrower);
}

void HistogramPlot::show_whole() { set_view(0.0, 1.0); }

void HistogramPlot::set_logarithmic(bool logarithmic) {
    if (logarithmic != logarithmic_) {
        logarithmic_ = logarithmic;
        update();
        emit view_changed();
    }
}

void HistogramPlot::set_curve(std::function<std::vector<double>(std::span<const double>)> curve) {
    curve_ = std::move(curve);
    update();
}

void HistogramPlot::set_other_curves(std::vector<OtherCurve> curves) {
    others_ = std::move(curves);
    update();
}

void HistogramPlot::set_emphasis(std::optional<std::size_t> channel) {
    if (channel != emphasis_) {
        emphasis_ = channel;
        update();
    }
}

QColor HistogramPlot::other_curve_colour(std::optional<std::size_t> channel) {
    // Pale, as the curves of the other targets of Curves: well behind the curve of the target
    // edited, which is drawn in the text colour.
    const QColor ink = channel && *channel < 3 ? curve_channel_colour(*channel) : text_colour();
    return mix(ink, field_colour(), 0.45);
}

std::vector<std::pair<double, double>> HistogramPlot::curve_samples() const {
    if (!curve_) {
        return {};
    }
    const QRectF area = plot_rect();
    const int columns = std::max(2, static_cast<int>(std::ceil(area.width())) + 1);
    std::vector<double> xs;
    xs.reserve(static_cast<std::size_t>(columns));
    for (int i = 0; i < columns; ++i) {
        xs.push_back(i + 1 == columns ? view_high_
                                      : view_low_ + (view_high_ - view_low_) * i / (columns - 1));
    }
    std::vector<std::pair<double, double>> samples;
    try {
        const std::vector<double> values = curve_(xs);
        for (std::size_t i = 0; i < xs.size() && i < values.size(); ++i) {
            samples.emplace_back(xs[i], values[i]);
        }
    } catch (const std::exception&) {
        // Parameters that are no valid combination have no curve.
        samples.clear();
    }
    return samples;
}

void HistogramPlot::set_handles(std::vector<Handle> handles) {
    handles_ = std::move(handles);
    if (current_ && *current_ >= handles_.size()) {
        current_.reset();
    }
    update();
}

void HistogramPlot::set_current_handle(std::optional<std::size_t> index) {
    current_ = index && *index < handles_.size() ? index : std::nullopt;
    update();
}

void HistogramPlot::set_marker(std::optional<std::vector<float>> samples) {
    if (samples != marker_) {
        marker_ = std::move(samples);
        update();
    }
}

QRectF HistogramPlot::plot_rect() const {
    // The small plot has the line of its values below the area, the large one its handles.
    const double strip = compact_ ? axis_height(font()) : strip_height;
    return QRectF(rect()).adjusted(margin, margin, -margin, -(margin + strip));
}

QRectF HistogramPlot::handle_strip() const {
    const QRectF area = plot_rect();
    return {area.left(), area.bottom(), area.width(), compact_ ? 0.0 : strip_height};
}

double HistogramPlot::to_x(double value) const {
    const QRectF area = plot_rect();
    return area.left() + (value - view_low_) / (view_high_ - view_low_) * area.width();
}

double HistogramPlot::from_x(double x) const {
    const QRectF area = plot_rect();
    const double fraction = area.width() > 0.0 ? (x - area.left()) / area.width() : 0.0;
    return view_low_ + fraction * (view_high_ - view_low_);
}

QPointF HistogramPlot::handle_point(std::size_t index) const {
    const QRectF area = plot_rect();
    return {std::clamp(to_x(handles_[index].value), area.left(), area.right()), area.bottom()};
}

std::vector<std::size_t> HistogramPlot::handles_at(QPointF position) const {
    const QRectF area = plot_rect();
    const QRectF strip = handle_strip();
    const bool in_strip = position.y() >= strip.top() - 2.0 && position.y() <= strip.bottom() + 4.0;
    const bool in_area = position.y() >= area.top() && position.y() < strip.top() - 2.0;
    std::vector<std::pair<double, std::size_t>> hits;
    for (std::size_t i = 0; i < handles_.size(); ++i) {
        const double value = handles_[i].value;
        if (value < view_low_ || value > view_high_) {
            continue;
        }
        const double distance = std::abs(to_x(value) - position.x());
        if ((in_strip && distance <= strip_reach) || (in_area && distance <= line_reach)) {
            hits.emplace_back(distance, i);
        }
    }
    std::sort(hits.begin(), hits.end());
    std::vector<std::size_t> found;
    for (const auto& [distance, index] : hits) {
        if (distance <= hits.front().first + 1.0) {
            found.push_back(index);
        }
    }
    return found;
}

void HistogramPlot::draw_handles(QPainter& painter, const QRectF& area) const {
    // Their lines through the plot, quiet, so that it is clear where in the histogram they lie.
    for (std::size_t i = 0; i < handles_.size(); ++i) {
        const double value = handles_[i].value;
        if (value < view_low_ || value > view_high_) {
            continue;
        }
        const double x = to_x(value);
        painter.setPen(QPen(secondary_text_colour(), 1.0, Qt::DashLine));
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    }
    // The triangles, the current one last, so that it lies on top.
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < handles_.size(); ++i) {
        if (i != current_) {
            order.push_back(i);
        }
    }
    if (current_) {
        order.push_back(*current_);
    }
    for (const std::size_t i : order) {
        const Handle& handle = handles_[i];
        QColor fill;
        switch (handle.shade) {
        case Shade::dark:
            fill = level_swatch_colour(0.0);
            break;
        case Shade::middle:
            fill = level_swatch_colour(0.5);
            break;
        case Shade::light:
            fill = level_swatch_colour(1.0);
            break;
        }
        const bool focused = hasFocus() && current_ == i;
        const bool hot = hovered_ == i || (drag_ && drag_->index == i);
        const QPen outline(focused ? focus_colour()
                                   : (hot ? text_colour() : secondary_text_colour()),
                           focused ? 2.0 : 1.0);
        const double tip = area.bottom() + 1.0;
        QPolygonF shape;
        if (handle.value < view_low_ || handle.value > view_high_) {
            // Outside the range shown: a small triangle at the edge that points to where it is.
            const bool left = handle.value < view_low_;
            const double x = left ? area.left() : area.right();
            const double direction = left ? -1.0 : 1.0;
            const double middle = tip + handle_height / 2.0;
            shape << QPointF(x + direction * handle_half_width, middle)
                  << QPointF(x, middle - handle_half_width * 0.8)
                  << QPointF(x, middle + handle_half_width * 0.8);
        } else {
            const double x = to_x(handle.value);
            shape << QPointF(x, tip) << QPointF(x - handle_half_width, tip + handle_height)
                  << QPointF(x + handle_half_width, tip + handle_height);
        }
        painter.setPen(outline);
        painter.setBrush(fill);
        painter.drawPolygon(shape);
    }
}

void HistogramPlot::draw_curve(QPainter& painter, const QRectF& area) const {
    const std::vector<std::pair<double, double>> samples = curve_samples();
    if (samples.empty()) {
        return;
    }
    QPolygonF line;
    line.reserve(static_cast<qsizetype>(samples.size()));
    for (const auto& [x, y] : samples) {
        line << QPointF(to_x(x), area.bottom() - y * area.height());
    }
    painter.save();
    painter.setClipRect(area.adjusted(-1.0, -1.0, 1.0, 1.0));
    painter.setPen(QPen(text_colour(), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(line);
    painter.restore();
}

void HistogramPlot::draw_other_curves(QPainter& painter, const QRectF& area) const {
    if (others_.empty()) {
        return;
    }
    const std::vector<std::pair<double, double>> samples = curve_samples();
    std::vector<double> xs;
    if (samples.empty()) {
        // No curve of its own: the columns as curve_samples takes them.
        const int columns = std::max(2, static_cast<int>(std::ceil(area.width())) + 1);
        for (int i = 0; i < columns; ++i) {
            xs.push_back(i + 1 == columns
                             ? view_high_
                             : view_low_ + (view_high_ - view_low_) * i / (columns - 1));
        }
    } else {
        for (const auto& sample : samples) {
            xs.push_back(sample.first);
        }
    }
    painter.save();
    painter.setClipRect(area.adjusted(-1.0, -1.0, 1.0, 1.0));
    for (const OtherCurve& other : others_) {
        std::vector<double> ys;
        try {
            ys = other.curve(xs);
        } catch (const std::exception&) {
            continue;
        }
        QPolygonF line;
        for (std::size_t i = 0; i < xs.size() && i < ys.size(); ++i) {
            line << QPointF(to_x(xs[i]), area.bottom() - ys[i] * area.height());
        }
        painter.setPen(QPen(other_curve_colour(other.channel), 1.5, Qt::SolidLine, Qt::RoundCap,
                            Qt::RoundJoin));
        painter.drawPolyline(line);
    }
    painter.restore();
}

void HistogramPlot::draw_marker(QPainter& painter, const QRectF& area) const {
    if (!marker_ || marker_->empty()) {
        return;
    }
    std::vector<double> xs;
    for (const float sample : *marker_) {
        xs.push_back(static_cast<double>(sample));
    }
    std::vector<double> ys;
    if (curve_) {
        try {
            ys = curve_(xs);
        } catch (const std::exception&) {
            ys.clear();
        }
    }
    std::vector<MarkerLine> lines;
    for (std::size_t c = 0; c < xs.size(); ++c) {
        const double value = xs[c];
        MarkerLine line{std::numeric_limits<double>::quiet_NaN(), std::nullopt};
        if (std::isfinite(value) && value >= view_low_ && value <= view_high_) {
            line.x = to_x(value);
            if (c < ys.size() && std::isfinite(ys[c])) {
                line.y = area.bottom() - ys[c] * area.height();
            }
        }
        lines.push_back(line);
    }
    draw_pointer_marker(painter, area, lines);
}

void HistogramPlot::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF area = plot_rect();
    painter.fillRect(rect(), palette().color(QPalette::Window));
    painter.fillRect(area, field_colour());

    if (!cumulative_.empty() && compact_) {
        // The small plot of a result: an area per channel, added up where they overlap, so that
        // where the channels agree it turns neutral (lighter on the dark theme's field, darker
        // on the light one's); 1 pixel outlines over them, in each channel's pattern.
        draw_columns(painter, area, column_counts(), logarithmic_, compact_fill_alpha,
                     compact_line_alpha,
                     theme() == Theme::dark ? QPainter::CompositionMode_Screen
                                            : QPainter::CompositionMode_Multiply,
                     emphasis_);
    } else if (!cumulative_.empty()) {
        // Stronger than behind a curve that is edited: here the histogram is what is read.
        draw_columns(painter, area, column_counts(), logarithmic_, 56, 230,
                     QPainter::CompositionMode_SourceOver, emphasis_);
    }

    // A quiet grid at the quarters: solid in the small plot, which has the values below it.
    painter.setPen(QPen(compact_ ? divider_colour() : quiet_border_colour(), 1.0,
                        compact_ ? Qt::SolidLine : Qt::DotLine));
    for (int i = 1; i < 4; ++i) {
        const double x = area.left() + area.width() * i / 4.0;
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        if (curve_) {
            const double y = area.top() + area.height() * i / 4.0;
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }
    }

    draw_other_curves(painter, area);
    draw_curve(painter, area);
    draw_marker(painter, area);

    painter.setPen(QPen(hasFocus() ? focus_colour() : quiet_border_colour(), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(area);

    if (!compact_) {
        draw_handles(painter, area);
    } else {
        draw_axis_values(painter, area);
    }
}

void HistogramPlot::draw_axis_values(QPainter& painter, const QRectF& area) const {
    // The values of the edges and the quarters, the outer ones flush with the area's edges.
    const QFont font = axis_font(this->font());
    const QFontMetricsF metrics(font);
    painter.setFont(font);
    painter.setPen(muted_text_colour());
    const QRectF line(area.left(), area.bottom() + 1.0, area.width(), axis_height(this->font()));
    for (int i = 0; i <= 4; ++i) {
        const double x = area.left() + area.width() * i / 4.0;
        const QString text = number_locale().toString(from_x(x), 'g', 3);
        const double width = metrics.horizontalAdvance(text);
        const double left = i == 0 ? line.left() : i == 4 ? line.right() - width : x - width / 2.0;
        painter.drawText(QRectF(left, line.top(), width + 1.0, line.height()),
                         Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text);
    }
}

void HistogramPlot::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || compact_) {
        QWidget::mousePressEvent(event);
        return;
    }
    setFocus(Qt::MouseFocusReason);
    const QPointF position = event->position();
    const std::vector<std::size_t> hits = handles_at(position);
    if (!hits.empty()) {
        Drag drag;
        drag.candidates = hits;
        drag.start_x = position.x();
        if (hits.size() == 1) {
            drag.index = hits.front();
            drag.start_value = handles_[hits.front()].value;
            drag.offset = from_x(position.x()) - drag.start_value;
            current_ = hits.front();
        }
        drag_ = std::move(drag);
        update();
        return;
    }
    if (plot_rect().contains(position)) {
        pan_ = Pan{position, view_low_, view_high_};
    }
}

void HistogramPlot::mouseMoveEvent(QMouseEvent* event) {
    const QPointF position = event->position();
    if (drag_) {
        if (!drag_->index) {
            const double dx = position.x() - drag_->start_x;
            if (std::abs(dx) < 1.0) {
                return;
            }
            // The handle that can move this way; of those, the one of highest priority.
            const auto can_move = [&](std::size_t i) {
                const Handle& handle = handles_[i];
                return dx > 0.0 ? handle.value < handle.high : handle.value > handle.low;
            };
            std::optional<std::size_t> chosen;
            for (const bool need_room : {true, false}) {
                for (const std::size_t i : drag_->candidates) {
                    if ((!need_room || can_move(i)) &&
                        (!chosen || handles_[i].priority > handles_[*chosen].priority)) {
                        chosen = i;
                    }
                }
                if (chosen) {
                    break;
                }
            }
            drag_->index = chosen;
            drag_->start_value = handles_[*chosen].value;
            drag_->offset = from_x(drag_->start_x) - drag_->start_value;
            current_ = chosen;
        }
        const Handle& handle = handles_[*drag_->index];
        const double value =
            std::clamp(from_x(position.x()) - drag_->offset, handle.low, handle.high);
        if (value != handle.value) {
            emit handle_moved(*drag_->index, value);
        }
        return;
    }
    if (pan_) {
        const QPointF moved = position - pan_->start;
        if (!pan_->moved && std::max(std::abs(moved.x()), std::abs(moved.y())) <= click_distance) {
            return;
        }
        pan_->moved = true;
        if (whole_shown() && pan_->low == 0.0 && pan_->high == 1.0) {
            // The whole range cannot move.
            return;
        }
        setCursor(Qt::ClosedHandCursor);
        const double width = pan_->high - pan_->low;
        const double shift =
            (pan_->start.x() - position.x()) / std::max(plot_rect().width(), 1.0) * width;
        set_view(pan_->low + shift, pan_->low + shift + width);
        return;
    }
    if (compact_) {
        return;
    }
    const std::vector<std::size_t> hits = handles_at(position);
    const std::optional<std::size_t> hovered =
        hits.empty() ? std::nullopt : std::optional<std::size_t>(hits.front());
    if (hovered != hovered_) {
        hovered_ = hovered;
        emit handle_hovered(hovered ? handles_[*hovered].help : QString());
        update();
    }
    if (hovered) {
        setCursor(Qt::SizeHorCursor);
    } else if (plot_rect().contains(position) && !whole_shown()) {
        setCursor(Qt::OpenHandCursor);
    } else {
        unsetCursor();
    }
}

void HistogramPlot::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && drag_) {
        drag_.reset();
        update();
        emit drag_finished();
        return;
    }
    if (event->button() == Qt::LeftButton && pan_) {
        const bool click = !pan_->moved;
        const double at = from_x(pan_->start.x());
        pan_.reset();
        if (whole_shown()) {
            unsetCursor();
        } else {
            setCursor(Qt::OpenHandCursor);
        }
        if (click) {
            emit clicked(std::clamp(at, view_low_, view_high_));
        }
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void HistogramPlot::wheelEvent(QWheelEvent* event) {
    if (compact_) {
        QWidget::wheelEvent(event);
        return;
    }
    const QPoint delta = event->angleDelta();
    const bool sideways = delta.x() != 0 || (event->modifiers() & Qt::ShiftModifier) != 0;
    const double steps = (delta.x() != 0 ? delta.x() : delta.y()) / 120.0;
    if (steps == 0.0) {
        event->ignore();
        return;
    }
    if (sideways) {
        const double width = view_high_ - view_low_;
        const double shift = -steps * 0.1 * width;
        set_view(view_low_ + shift, view_high_ + shift);
    } else {
        zoom(std::pow(wheel_zoom, steps), from_x(event->position().x()));
    }
    event->accept();
}

void HistogramPlot::move_current(double step) {
    if (!current_) {
        return;
    }
    const Handle& handle = handles_[*current_];
    const double value = std::clamp(handle.value + step, handle.low, handle.high);
    if (value != handle.value) {
        emit handle_moved(*current_, value);
    }
}

void HistogramPlot::keyPressEvent(QKeyEvent* event) {
    if (compact_ || handles_.empty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const int key = event->key();
    const bool fine = (event->modifiers() & Qt::ShiftModifier) != 0;
    const bool choose = (event->modifiers() & Qt::ControlModifier) != 0;
    if (key == Qt::Key_Escape && drag_) {
        if (drag_->index) {
            emit handle_moved(*drag_->index, drag_->start_value);
        }
        drag_.reset();
        update();
        emit drag_finished();
        return;
    }
    if (key == Qt::Key_Plus || key == Qt::Key_Equal || key == Qt::Key_Minus) {
        const double at = current_ ? std::clamp(handles_[*current_].value, view_low_, view_high_)
                                   : (view_low_ + view_high_) / 2.0;
        zoom(key == Qt::Key_Minus ? 1.0 / key_zoom : key_zoom, at);
        return;
    }
    if (key != Qt::Key_Left && key != Qt::Key_Right) {
        QWidget::keyPressEvent(event);
        return;
    }
    if (!current_) {
        // The first key chooses the handle of highest priority.
        std::size_t best = 0;
        for (std::size_t i = 1; i < handles_.size(); ++i) {
            best = handles_[i].priority > handles_[best].priority ? i : best;
        }
        set_current_handle(best);
        return;
    }
    if (choose) {
        const std::size_t index = *current_;
        set_current_handle(key == Qt::Key_Left ? (index > 0 ? index - 1 : 0)
                                               : std::min(index + 1, handles_.size() - 1));
        return;
    }
    const double step = (view_high_ - view_low_) * (fine ? fine_fraction : coarse_fraction);
    move_current(key == Qt::Key_Left ? -step : step);
}

void HistogramPlot::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    if (hovered_) {
        hovered_.reset();
        emit handle_hovered(QString());
        update();
    }
}

void HistogramPlot::focusInEvent(QFocusEvent* event) {
    QWidget::focusInEvent(event);
    update();
}

void HistogramPlot::focusOutEvent(QFocusEvent* event) {
    QWidget::focusOutEvent(event);
    update();
}

} // namespace starbench::app
