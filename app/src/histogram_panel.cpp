// SPDX-License-Identifier: GPL-3.0-or-later

#include "histogram_panel.h"

#include "background.h"
#include "icons.h"
#include "image_session.h"
#include "live_histogram.h"
#include "numbers.h"
#include "small_widgets.h"
#include "spacing.h"
#include "style.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QStackedWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

/// Width of the panel when it is unfolded at first.
constexpr int unfolded_width = 240;

/// The least size of the plot: narrower than the panel at its narrowest, 200 pixels.
constexpr int least_plot_width = 120;
constexpr int least_plot_height = 60;

/// How long the panel waits after a change for more that come with it, in ms.
constexpr int coalesce_interval = 30;

/// The lines below the plot begin and end under the edges of its area, which the plot draws 6
/// pixels in from its sides (histogram_plot.cpp): a measure of the plot, not a step of
/// spacing.h.
constexpr int plot_area_inset = 6;

/// A sample value as the readout gives it.
QString value_text(double value) { return number_locale().toString(value, 'f', 4); }

/// How the readout names a channel: its letter for RGB, its number for other images of more
/// than one channel, nothing for one channel.
QString channel_name(std::size_t channel, std::size_t channels) {
    const ChannelLook look = channel_look(channel, channels);
    if (channels == 1) {
        return {};
    }
    const QString letter = QString::fromLatin1(look.letter);
    return letter.isEmpty() ? QString::number(channel + 1) : letter;
}

/// A part of a line of the panel, with the mark of a channel's colour before it or none.
struct LinePart {
    QString text;
    std::optional<QColor> mark;
};

/// The values of the channels after their names, apart; those of a colour image after a mark of
/// their channel's colour.
std::vector<LinePart> per_channel(const std::vector<QString>& values) {
    std::vector<LinePart> parts;
    for (std::size_t c = 0; c < values.size(); ++c) {
        const QString name = channel_name(c, values.size());
        if (c > 0) {
            parts.push_back({QStringLiteral("  "), std::nullopt});
        }
        const ChannelLook look = channel_look(c, values.size());
        parts.push_back({name.isEmpty() ? values[c] : name + QLatin1Char(' ') + values[c],
                         values.size() == 3 ? std::optional(look.colour) : std::nullopt});
    }
    return parts;
}

/// A line of the panel whose channels carry a short bar of their colour before their letter, so
/// that the colours of the plot are told by their letters. Its text is the line without the
/// marks; where the line with them does not fit, it is shown as its text, cut at its end.
class ChannelLine final : public ElidedLabel {
  public:
    using ElidedLabel::ElidedLabel;

    void set_parts(std::vector<LinePart> parts) {
        QString text;
        for (const LinePart& part : parts) {
            text += part.text;
        }
        parts_ = std::move(parts);
        setText(text);
        update();
    }

  protected:
    void paintEvent(QPaintEvent* event) override {
        const QRect area = contentsRect();
        const QFontMetrics metrics = fontMetrics();
        int width = 0;
        for (const LinePart& part : parts_) {
            width += (part.mark ? mark_width + mark_gap : 0) + metrics.horizontalAdvance(part.text);
        }
        if (parts_.empty() || width > area.width()) {
            ElidedLabel::paintEvent(event);
            return;
        }
        QPainter painter(this);
        painter.setPen(
            palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, foregroundRole()));
        const int mark_height = std::max(4, metrics.ascent() * 3 / 4);
        const int baseline = area.top() + (area.height() - metrics.height()) / 2 + metrics.ascent();
        int x = area.left();
        for (const LinePart& part : parts_) {
            if (part.mark) {
                painter.fillRect(QRect(x, baseline - mark_height, mark_width, mark_height),
                                 *part.mark);
                x += mark_width + mark_gap;
            }
            painter.drawText(QPoint(x, baseline), part.text);
            x += metrics.horizontalAdvance(part.text);
        }
    }

  private:
    static constexpr int mark_width = 3;
    static constexpr int mark_gap = 3;
    std::vector<LinePart> parts_;
};

/// A share of the samples in percent, as the lines give it.
QString percent(double share) { return number_locale().toString(100.0 * share, 'f', 2); }

} // namespace

const char* const HistogramPanel::logarithmic_key = "histogram_panel/logarithmic";

HistogramPanel::HistogramPanel(QSettings& store, QWidget* parent) : QWidget(parent), store_(store) {
    setObjectName(QStringLiteral("histogram_panel"));
    computation_ = [this](std::shared_ptr<const Image> image,
                          std::function<void(std::shared_ptr<const SampleHistogram>)> done) {
        run_in_background<std::shared_ptr<const SampleHistogram>>(
            *QThreadPool::globalInstance(), this,
            [image](const std::function<void(double)>& /*progress*/) {
                return std::make_shared<const SampleHistogram>(fine_sample_histogram(*image));
            },
            [done = std::move(done)](Outcome<std::shared_ptr<const SampleHistogram>> outcome) {
                auto* histogram = std::get_if<0>(&outcome);
                done(histogram != nullptr ? std::move(*histogram) : nullptr);
            });
    };
    update_timer_.setSingleShot(true);
    update_timer_.setInterval(coalesce_interval);
    connect(&update_timer_, &QTimer::timeout, this, &HistogramPanel::update_histogram);

    content_ = new QWidget(this);
    header_ = new PanelHeader(tr("Histogram"), Icon::chevron_right, content_);
    header_->setObjectName(QStringLiteral("histogram_header"));
    header_->setToolTip(tr("Folds the histogram away."));
    QLabel* title = header_->subject();
    title->setObjectName(QStringLiteral("histogram_title"));
    // The image's name at the right of the header, quiet.
    title->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    QPalette name_colours = title->palette();
    name_colours.setColor(QPalette::WindowText, muted_text_colour());
    title->setPalette(name_colours);

    plot_ = new HistogramPlot(content_);
    plot_->setObjectName(QStringLiteral("histogram_plot"));
    plot_->set_compact(true);
    plot_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    plot_->setMinimumSize(least_plot_width, least_plot_height);
    plot_->setStatusTip(tr("How many samples of the active image have each value from 0 to 1, as "
                           "its view shows it (with the preview of a process window), before the "
                           "display stretch; the channels of a colour image in their colours."));

    // In one muted line, as the other panels say what they will show.
    empty_label_ = empty_panel_line(tr("No image"), content_);
    empty_label_->setObjectName(QStringLiteral("histogram_empty"));

    pages_ = new QStackedWidget(content_);
    pages_->addWidget(empty_label_);
    pages_->addWidget(plot_);

    readout_ = new ChannelLine(content_);
    readout_->setObjectName(QStringLiteral("histogram_readout"));
    readout_->setStatusTip(tr("For the value under the pointer: the value and each channel's "
                              "share of its samples there; otherwise the median of each "
                              "channel."));
    QPalette readout_colours = readout_->palette();
    readout_colours.setColor(QPalette::WindowText, secondary_text_colour());
    readout_->setPalette(readout_colours);
    // The line takes what room is left; it is cut rather than widen the panel.
    readout_->setMinimumWidth(0);
    readout_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    // Log is a switch in the header, so that the lines below the plot have its whole width.
    logarithmic_ = qobject_cast<QToolButton*>(header_->add_switch(
        tr("Log"), tr("Counts on a logarithmic scale."), QStringLiteral("histogram_logarithmic")));
    logarithmic_->setStatusTip(tr("Log: counts on a logarithmic scale, so that the few samples of "
                                  "faint nebulae and stars show beside the peak of the "
                                  "background."));
    const bool logarithmic = store_.value(QString::fromLatin1(logarithmic_key), false).toBool();
    logarithmic_->setChecked(logarithmic);
    plot_->set_logarithmic(logarithmic);

    clipping_ = new ElidedLabel(content_);
    clipping_->setObjectName(QStringLiteral("histogram_clipping"));
    clipping_->setStatusTip(tr("Share of samples at or below 0 and at or above 1. "
                               "≈ indicates an estimate of the whole image."));
    clipping_->setPalette(readout_colours);
    clipping_->setMinimumWidth(0);

    auto* lines = new QVBoxLayout;
    lines->setContentsMargins(plot_area_inset, 0, plot_area_inset, spacing::tight);
    lines->setSpacing(0);
    lines->addWidget(clipping_);
    lines->addWidget(readout_);

    auto* content_layout = new QVBoxLayout(content_);
    content_layout->setContentsMargins(0, 0, 0, 0);
    content_layout->setSpacing(spacing::tight);
    content_layout->addWidget(header_);
    warnings_ = new ClippingBar(content_);
    content_layout->addWidget(warnings_);
    content_layout->addWidget(pages_, 1);
    connect(warnings_, &ClippingBar::changed, this, [this] {
        if (session_ && (session_->shown().quick || session_->shown().preview_result)) {
            update_histogram();
        }
        update_clipping();
    });
    content_layout->addLayout(lines);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(content_, 1);
    setMinimumWidth(200);
    resize(unfolded_width, height());

    connect(header_, &QAbstractButton::clicked, this, [this] { set_expanded(!expanded_); });
    connect(logarithmic_, &QToolButton::toggled, this, &HistogramPanel::set_logarithmic);
    // The value under the pointer, once the parts the readout uses are there.
    plot_->installEventFilter(this);
    set_session(nullptr);
}

HistogramPanel::~HistogramPanel() {
    // The parts of the panel are destroyed after its members; what they signal on the way must
    // not reach the panel any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

QLabel* HistogramPanel::title_label() const { return header_->subject(); }

void HistogramPanel::set_session(ImageSession* session) {
    if (session == session_ && session != nullptr) {
        return;
    }
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    session_ = session;
    forget();
    warnings_->follow(session);
    if (session != nullptr) {
        // What the view shows changed: a step, undo or redo, a layer, a preview.
        connections_.push_back(
            connect(session, &ImageSession::shown_changed, this, &HistogramPanel::schedule));
        connections_.push_back(connect(session, &ImageSession::quick_preview_changed, this,
                                       &HistogramPanel::schedule));
        connections_.push_back(
            connect(session, &ImageSession::name_changed, this, &HistogramPanel::update_title));
        connections_.push_back(connect(session, &ImageSession::file_path_changed, this,
                                       &HistogramPanel::update_title));
        connections_.push_back(connect(session, &QObject::destroyed, this, [this] {
            // The image was closed; the main window names the next active one.
            connections_.clear();
            forget();
            update_title();
            update_page();
        }));
    }
    update_title();
    update_page();
    schedule();
}

void HistogramPanel::forget() {
    ++epoch_;
    running_ = false;
    shown_image_.reset();
    failed_image_.reset();
    histogram_.reset();
    statistics_.reset();
    earlier_ = {};
    plot_->set_histogram(nullptr);
    update_readout();
    update_clipping();
}

void HistogramPanel::update_title() {
    QLabel* title = header_->subject();
    const ImageSession* current = session_.data();
    title->setText(current != nullptr ? current->name() : QString());
    title->setToolTip(current != nullptr ? subject_tooltip(current->name(), current->file_path())
                                         : QString());
}

void HistogramPanel::update_page() {
    warnings_->setVisible(session_ != nullptr);
    pages_->setCurrentWidget(session_ != nullptr ? static_cast<QWidget*>(plot_) : empty_label_);
}

void HistogramPanel::set_expanded(bool expanded) {
    if (expanded == expanded_) {
        return;
    }
    expanded_ = expanded;
    content_->setVisible(expanded);
    if (expanded) {
        schedule();
    }
    emit expanded_changed(expanded);
}

void HistogramPanel::set_logarithmic(bool logarithmic) {
    if (logarithmic_->isChecked() != logarithmic) {
        logarithmic_->setChecked(logarithmic); // comes back here through toggled
        return;
    }
    plot_->set_logarithmic(logarithmic);
    store_.setValue(QString::fromLatin1(logarithmic_key), logarithmic);
}

bool HistogramPanel::logarithmic() const { return plot_->logarithmic(); }

void HistogramPanel::set_computation(Computation computation) {
    computation_ = std::move(computation);
}

bool HistogramPanel::wanted() const { return expanded_ && plot_->isVisible(); }

void HistogramPanel::schedule() { update_timer_.start(); }

void HistogramPanel::update_now() {
    update_timer_.stop();
    update_histogram();
}

void HistogramPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    schedule();
}

void HistogramPanel::update_histogram() {
    if (session_ == nullptr || !wanted()) {
        return;
    }
    const ImageSession::Shown shown = session_->shown();
    if (shown.quick || shown.preview_result) {
        const auto* live = warnings_->live();
        if (!live || &live->session() != session_) {
            return;
        }
        const auto& result = live->result();
        if (result.histogram && histogram_ != result.histogram &&
            (shown.quick ? result.approximate : result.image == shown.image)) {
            // An outstanding count of the old document must not replace the live plot.
            ++epoch_;
            running_ = false;
            shown_image_ = result.image;
            histogram_ = result.histogram;
            statistics_ = result.approximate ? nullptr : shown.statistics;
            plot_->set_histogram(histogram_);
            update_readout();
            update_clipping();
        }
        return;
    }
    const std::shared_ptr<const Image>& image = shown.image;
    if (image == nullptr || image == shown_image_.lock() || image == failed_image_.lock()) {
        return;
    }
    if (image == earlier_.image.lock() && earlier_.histogram && !running_) {
        // Back to the image shown before, such as when a layer is shown and hidden again.
        std::swap(shown_image_, earlier_.image);
        std::swap(histogram_, earlier_.histogram);
        std::swap(statistics_, earlier_.statistics);
        plot_->set_histogram(histogram_);
        update_readout();
        update_clipping();
        return;
    }
    if (running_) {
        // Counted when the running computation ends, if it is still what is shown then.
        return;
    }
    start(image, shown.statistics);
}

void HistogramPanel::start(const std::shared_ptr<const Image>& image,
                           std::shared_ptr<const std::vector<ChannelStatistics>> statistics) {
    running_ = true;
    ++started_;
    const std::uint64_t epoch = epoch_;
    const std::uint64_t sequence = ++sequence_;
    std::weak_ptr<const Image> weak = image;
    computation_(image, [this, epoch, sequence, weak, statistics = std::move(statistics)](
                            std::shared_ptr<const SampleHistogram> histogram) mutable {
        finished(epoch, sequence, std::move(weak), std::move(statistics), std::move(histogram));
    });
}

void HistogramPanel::finished(std::uint64_t epoch, std::uint64_t sequence,
                              std::weak_ptr<const Image> image,
                              std::shared_ptr<const std::vector<ChannelStatistics>> statistics,
                              std::shared_ptr<const SampleHistogram> histogram) {
    if (epoch != epoch_) {
        // Of an image the panel no longer follows: what is computed for the current one is
        // not this computation, whose end changes nothing.
        return;
    }
    running_ = false;
    if (histogram == nullptr) {
        failed_image_ = image;
    } else if (sequence > shown_sequence_) {
        // Also the result of a state that a newer one replaced meanwhile, while a slider is
        // dragged: it is newer than the one shown, and the newest is counted next.
        shown_sequence_ = sequence;
        if (histogram_ && !shown_image_.expired()) {
            earlier_ =
                Earlier{std::move(shown_image_), std::move(histogram_), std::move(statistics_)};
        }
        shown_image_ = std::move(image);
        histogram_ = std::move(histogram);
        statistics_ = std::move(statistics);
        plot_->set_histogram(histogram_);
        update_readout();
        update_clipping();
    }
    // What changed meanwhile.
    update_histogram();
}

bool HistogramPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == plot_) {
        if (event->type() == QEvent::MouseMove) {
            pointer_x_ = static_cast<QMouseEvent*>(event)->position().x();
            update_readout();
        } else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide) {
            pointer_x_.reset();
            update_readout();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void HistogramPanel::update_readout() {
    std::vector<LinePart> parts;
    const QRectF area = plot_->plot_rect();
    const std::size_t channels = histogram_ ? histogram_->counts.size() : 0;
    if (histogram_ && pointer_x_ && *pointer_x_ >= area.left() && *pointer_x_ < area.right() &&
        area.width() >= 1.0) {
        // The column of the plot under the pointer, and its value in the middle.
        const double column = std::floor(*pointer_x_ - area.left());
        const double low = plot_->from_x(area.left() + column);
        const double high = plot_->from_x(area.left() + column + 1.0);
        std::vector<QString> shares;
        for (std::size_t c = 0; c < channels; ++c) {
            const double all = plot_->count_between(c, 0.0, 1.0);
            const double share = all > 0.0 ? plot_->count_between(c, low, high) / all : 0.0;
            shares.push_back(tr("%1 %").arg(percent(share)));
        }
        parts.push_back({tr("%1: ").arg(value_text((low + high) / 2.0)), std::nullopt});
        std::ranges::move(per_channel(shares), std::back_inserter(parts));
    } else if (histogram_ && statistics_ && statistics_->size() == channels) {
        std::vector<QString> medians;
        bool data_numbers = false;
        for (const ChannelStatistics& channel : *statistics_) {
            medians.push_back(value_text(channel.median));
            // More than half of the samples above 1: the plot of 0 to 1 shows almost nothing.
            data_numbers = data_numbers || channel.median > 1.0;
        }
        parts.push_back({tr("Median "), std::nullopt});
        std::ranges::move(per_channel(medians), std::back_inserter(parts));
        if (data_numbers) {
            parts.push_back({tr(": most samples lie above 1, as data numbers do; the image is not "
                                "scaled to 0 to 1."),
                             std::nullopt});
        }
    }
    auto* line = static_cast<ChannelLine*>(readout_);
    line->set_parts(std::move(parts));
    line->setToolTip(line->text());
}

void HistogramPanel::update_clipping() {
    const auto* live = warnings_->live();
    if (histogram_ && live && !live->result().histogram &&
        shown_image_.lock() == live->session().image()) {
        // While a comparison is pending, the document totals are not newly clipped samples.
        const auto shown = live->session().shown();
        if (!shown.quick && !shown.preview_result) {
            warnings_->set_counts(clipping_counts(*histogram_), false);
        }
    }
    const QString text = histogram_ ? warnings_->summary() : QString();
    clipping_->setText(text);
    clipping_->setToolTip(text);
}

} // namespace starbench::app
