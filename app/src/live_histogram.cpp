// SPDX-License-Identifier: GPL-3.0-or-later

#include "live_histogram.h"

#include "background.h"
#include "image_session.h"
#include "numbers.h"
#include "quick_preview.h"
#include "spacing.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QImage>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QToolButton>

#include <numeric>
#include <utility>
#include <variant>

namespace starbench::app {

std::vector<ClipCount> clipping_counts(const SampleHistogram& histogram) {
    std::vector<ClipCount> counts(histogram.counts.size());
    for (std::size_t c = 0; c < counts.size(); ++c) {
        const auto& bins = histogram.counts[c];
        counts[c] = {histogram.below[c] + histogram.at_low[c],
                     histogram.above[c] + histogram.at_high[c],
                     std::accumulate(bins.begin(), bins.end(),
                                     histogram.below[c] + histogram.above[c])};
    }
    return counts;
}

namespace {

struct Measurement {
    std::shared_ptr<const Image> displayed;
    std::shared_ptr<const QuickPreview> quick;
    ImageSession::SamplePreview sample;
    std::shared_ptr<const Image> before;
    bool preview;
    bool mark;
    std::optional<std::size_t> channel;
    ImageSession::ComparePreview compare;

    LiveResult run() const {
        LiveResult result;
        result.approximate = quick != nullptr;
        // The histogram covers the whole field even when the quick grid covers a small crop.
        // For a scaled process the grid already covers the field. Its blocks are the samples.
        if (sample) {
            const auto x = histogram_axis(quick->width);
            const auto y = histogram_axis(quick->height);
            result.image = sample(x, y);
            if (before) {
                const Image original = pick_pixels(*before, x, y);
                result.counts = measure_clipping(*result.image, &original, false).channels;
            }
        } else if (preview) {
            result.image = displayed;
        }
        if (result.image) {
            result.histogram =
                std::make_shared<const SampleHistogram>(fine_sample_histogram(*result.image));
            if (!before) {
                result.counts = clipping_counts(*result.histogram);
            }
        }
        // The overlay, unlike the histogram, follows the displayed pixels. Compare like-sized
        // blocks in a reduced view and never spread a sampled histogram across the image.
        if (mark || (before && !sample)) {
            const Image* original = before.get();
            if (before && quick) {
                // A change of resolution can retire the reduction before its replacement
                // arrives. Never compare the old view with a different reduction.
                if (!compare) {
                    return result;
                }
                result.comparison = compare();
                original = result.comparison->blocks.get();
            }
            auto clips = measure_clipping(*displayed, original, mark, channel);
            result.mask = std::move(clips.mask);
            if (before && !sample) {
                result.counts = std::move(clips.channels);
            }
        }
        return result;
    }
};

} // namespace

LiveHistogram& LiveHistogram::of(ImageSession& session) {
    auto* existing = session.findChild<LiveHistogram*>(QString(), Qt::FindDirectChildrenOnly);
    return existing ? *existing : *new LiveHistogram(session);
}

LiveHistogram::LiveHistogram(ImageSession& session) : QObject(&session), session_(session) {
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &LiveHistogram::start);
    connect(&session_, &ImageSession::quick_preview_changed, this, &LiveHistogram::schedule);
    connect(&session_, &ImageSession::shown_changed, this, [this] {
        schedule();
        if (!session_.preview_owner()) {
            emit changed();
        }
    });
    connect(&session_, &ImageSession::preview_owner_changed, this, &LiveHistogram::reset);
}

void LiveHistogram::watch() {
    if (++watchers_ == 1) {
        schedule();
    }
}

void LiveHistogram::unwatch(const ClippingBar& bar) {
    const bool clear = low_ == &bar || high_ == &bar;
    if (low_ == &bar) {
        low_ = nullptr;
    }
    if (high_ == &bar) {
        high_ = nullptr;
    }
    if (--watchers_ == 0) {
        // The last bar may disappear during destruction of the session itself.
        ++epoch_;
        pending_ = false;
        timer_.stop();
        result_ = {};
        mask_image_.reset();
        if (clear) {
            emit overlay_changed();
        }
    } else if (clear) {
        reset();
    }
}

bool LiveHistogram::comparing() const {
    const auto shown = session_.shown();
    return (shown.quick || shown.preview_result) && same_shape(*shown.image, *session_.image());
}

std::optional<std::size_t> LiveHistogram::channel() const {
    if (channel_ > 0 && session_.shown().image->channels() == 3) {
        return static_cast<std::size_t>(channel_ - 1);
    }
    return std::nullopt;
}

void LiveHistogram::reset() {
    ++epoch_;
    result_ = {};
    mask_image_.reset();
    emit changed();
    emit overlay_changed();
    schedule();
}

void LiveHistogram::schedule() {
    const auto shown = session_.shown();
    const bool preview = shown.quick || shown.preview_result;
    if (!preview && result_.image) {
        ++epoch_;
        result_ = {};
        emit changed();
    }
    if ((!preview || !watchers_) && !low_ && !high_) {
        ++epoch_;
        pending_ = false;
        timer_.stop();
        result_ = {};
        mask_image_.reset();
        return;
    }
    pending_ = true;
    // Throttle, don't debounce: continuous dragging must still produce updates.
    if (!running_ && !timer_.isActive()) {
        timer_.start(shown.quick && (low_ || high_) ? 0 : 25);
    }
}

void LiveHistogram::start() {
    pending_ = false;
    const auto shown = session_.shown();
    const auto quick = shown.quick ? session_.quick_preview() : nullptr;
    const auto displayed = quick ? quick->result : shown.image;
    const bool preview = quick || shown.preview_result;
    const auto before = only_new_ && comparing() ? session_.image() : nullptr;
    auto sample = quick ? session_.sample_preview() : nullptr;
    const bool mark = low_ || high_;
    auto compare = before && quick && (mark || !sample)
                       ? session_.compare_preview(result_.comparison)
                       : nullptr;
    Measurement work{displayed, quick, std::move(sample), before,
                     preview,   mark,  channel(),         std::move(compare)};
    running_ = true;
    run_in_background<LiveResult>(
        *QThreadPool::globalInstance(), this,
        [work = std::move(work)](const std::function<void(double)>&) { return work.run(); },
        [this, epoch = epoch_, displayed, quick, document = session_.image(),
         owner = session_.preview_owner()](Outcome<LiveResult> outcome) {
            running_ = false;
            const auto now = session_.shown();
            // An intermediate quick pass may keep the plot moving during a drag, but can
            // never displace an exact result or a different document/owner.
            if (epoch == epoch_ && owner == session_.preview_owner() &&
                document == session_.image() &&
                (quick ? now.quick : (!now.quick && now.image == displayed))) {
                if (auto* measured = std::get_if<0>(&outcome)) {
                    result_ = std::move(*measured);
                    mask_image_ = displayed;
                    emit changed();
                    if (low_ || high_) {
                        emit overlay_changed();
                    }
                }
            }
            if (pending_ && !timer_.isActive()) {
                schedule();
            }
        });
}

void LiveHistogram::draw(QImage& frame, const ViewArea& area) const {
    if (frame.isNull() || (!low_ && !high_) || result_.mask.empty()) {
        return;
    }
    const auto shown = session_.shown();
    const auto quick = shown.quick ? session_.quick_preview() : nullptr;
    const auto image = quick ? quick->result : shown.image;
    if (mask_image_.lock() != image) {
        return;
    }
    auto xs = view_spans(area.width, area.left, area.scale, shown.image->width());
    auto ys = view_spans(area.height, area.top, area.scale, shown.image->height());
    if (quick) {
        const auto& grid = quick->grid;
        xs = quick_spans(xs, grid.columns, grid.left, grid.right);
        ys = quick_spans(ys, grid.rows, grid.top, grid.bottom);
    }
    const int enabled = (low_ ? shadow_clip : 0) | (high_ ? highlight_clip : 0);
    for (std::size_t y = 0; y < ys.size(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(frame.scanLine(static_cast<int>(y)));
        for (std::size_t x = 0; x < xs.size(); ++x) {
            int flags = 0;
            for (auto j = ys[y].begin; j < ys[y].end && flags != enabled; ++j) {
                const auto offset = j * image->width();
                for (auto i = xs[x].begin; i < xs[x].end; ++i) {
                    flags |= result_.mask[offset + i] & enabled;
                }
            }
            if (flags) {
                line[x] = flags == shadow_clip      ? qRgb(30, 110, 255)
                          : flags == highlight_clip ? qRgb(255, 45, 40)
                                                    : qRgb(255, 50, 230);
            }
        }
    }
}

ClippingBar::ClippingBar(QWidget* parent) : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(spacing::tight);
    const auto button = [this](const QString& name, const QString& text, const QString& tip) {
        auto* part = new QToolButton(this);
        part->setObjectName(name);
        part->setText(text);
        part->setToolTip(tip);
        part->setAccessibleName(tip);
        part->setCheckable(true);
        return part;
    };
    low_ = button(QStringLiteral("clip_low"), QStringLiteral("◀"),
                  tr("Show shadows at or below 0 in blue. Magenta marks both limits."));
    high_ = button(QStringLiteral("clip_high"), QStringLiteral("▶"),
                   tr("Show highlights at or above 1 in red. Magenta marks both limits."));
    only_new_ = button(QStringLiteral("clip_new"), tr("New only"),
                       tr("Compare each channel with the image before the preview. Only count "
                          "and mark values that have reached a limit in the preview."));
    channel_ = new QComboBox(this);
    channel_->setObjectName(QStringLiteral("clip_channel"));
    channel_->addItems({QStringLiteral("RGB"), QStringLiteral("R"), QStringLiteral("G"),
                        QStringLiteral("B")});
    channel_->setToolTip(tr("Channel for clipping percentages and warnings in the image."));
    layout->addWidget(low_);
    layout->addStretch();
    layout->addWidget(channel_);
    layout->addWidget(only_new_);
    layout->addStretch();
    layout->addWidget(high_);
    const auto change = [this] {
        if (!live_ || !watching_) {
            return;
        }
        if (low_->isChecked() != (live_->low_ != nullptr)) {
            live_->low_ = low_->isChecked() ? this : nullptr;
        }
        if (high_->isChecked() != (live_->high_ != nullptr)) {
            live_->high_ = high_->isChecked() ? this : nullptr;
        }
        live_->only_new_ = only_new_->isEnabled() ? only_new_->isChecked() : live_->only_new_;
        live_->channel_ = channel_->currentIndex();
        live_->reset();
    };
    connect(low_, &QToolButton::clicked, this, change);
    connect(high_, &QToolButton::clicked, this, change);
    connect(only_new_, &QToolButton::clicked, this, change);
    connect(channel_, &QComboBox::currentIndexChanged, this, change);
    refresh();
}

ClippingBar::~ClippingBar() {
    if (watching_ && live_) {
        disconnect(live_, nullptr, this, nullptr);
        live_->unwatch(*this);
    }
}

void ClippingBar::follow(ImageSession* session) {
    if (live_) {
        disconnect(live_, nullptr, this, nullptr);
        if (watching_) {
            live_->unwatch(*this);
        }
    }
    live_ = session ? &LiveHistogram::of(*session) : nullptr;
    if (live_) {
        connect(live_, &LiveHistogram::changed, this, &ClippingBar::refresh);
        connect(live_, &QObject::destroyed, this, [this] {
            live_ = nullptr;
            refresh();
        });
        if (watching_) {
            live_->watch();
        }
    }
    refresh();
}

void ClippingBar::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!watching_ && live_) {
        live_->watch();
    }
    watching_ = true;
    refresh();
}

void ClippingBar::hideEvent(QHideEvent* event) {
    if (watching_ && live_) {
        live_->unwatch(*this);
    }
    watching_ = false;
    QWidget::hideEvent(event);
}

void ClippingBar::refresh() {
    setEnabled(live_ != nullptr);
    const QSignalBlocker blocker(channel_);
    channel_->setVisible(live_ && live_->session().shown().image->channels() == 3);
    channel_->setCurrentIndex(live_ ? live_->channel_ : 0);
    low_->setChecked(live_ && live_->low_);
    high_->setChecked(live_ && live_->high_);
    only_new_->setEnabled(live_ && live_->comparing());
    only_new_->setChecked(live_ && live_->comparing() && live_->only_new_);
    if (live_ && live_->result().histogram) {
        set_counts(live_->result().counts, live_->result().approximate);
    } else {
        set_counts({}, false);
    }
    emit changed();
}

void ClippingBar::set_counts(const std::vector<ClipCount>& counts, bool approximate) {
    const auto channel = live_ ? live_->channel() : std::nullopt;
    ClipCount sum;
    for (std::size_t c = 0; c < counts.size(); ++c) {
        if (!channel || c == *channel) {
            sum.low += counts[c].low;
            sum.high += counts[c].high;
            sum.total += counts[c].total;
        }
    }
    const auto percent = [&](std::uint64_t count) {
        const double part = static_cast<double>(count) / static_cast<double>(sum.total);
        return number_locale().toString(100.0 * part, 'f', 2);
    };
    summary_.clear();
    if (sum.total) {
        const auto format = only_new_->isChecked() ? tr("New %1 % at 0 · %2 % at 1")
                                                   : tr("Clipped %1 % at 0 · %2 % at 1");
        summary_ = format.arg(percent(sum.low), percent(sum.high));
        if (approximate) {
            summary_.prepend(QStringLiteral("≈ "));
        }
    }
    // A filled triangle also warns of rare clips that round to 0.00 percent.
    low_->setText(sum.low ? QStringLiteral("◀") : QStringLiteral("◁"));
    high_->setText(sum.high ? QStringLiteral("▶") : QStringLiteral("▷"));
}

} // namespace starbench::app
