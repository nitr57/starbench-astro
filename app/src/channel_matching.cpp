// SPDX-License-Identifier: GPL-3.0-or-later

#include "channel_matching.h"

#include "background.h"
#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "image_window.h"
#include "numbers.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/channel_matching.h>

#include <QComboBox>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <utility>

namespace starbench::app {

namespace {

struct Source {
    std::shared_ptr<const Image> image;
    ImageMetadata header;
    QString name;

    MatchingSource input() const { return {*image, name.toStdString(), &header}; }
};

Source snapshot(const ImageWindow& window) {
    const auto& session = window.session();
    return {session.image(), session.document().metadata(), session.name()};
}

struct Output {
    std::shared_ptr<Image> image;
    QString report;
};

QString widths(const std::array<double, 3>& values) {
    QStringList text;
    for (const auto value : values)
        text << number_locale().toString(value, 'f', 2);
    return text.join(QStringLiteral(" / "));
}

} // namespace

ChannelMatching::ChannelMatching(bool hdr, QThreadPool& pool,
                                 std::function<void(std::shared_ptr<Image>, QString)> publish)
    : hdr_(hdr), pool_(pool), publish_(std::move(publish)) {
    setObjectName(hdr ? QStringLiteral("hdr_composition") : QStringLiteral("psf_matching"));
    setWindowTitle(hdr ? tr("HDR Composition") : tr("PSF Matching"));
    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    auto* description = new QLabel(
        hdr ? tr("Use two registered linear exposures. The long exposure is fitted to the short "
                 "one. The brightest channel controls the transition for all channels together.")
            : tr("Match star sizes across RGB channels by blurring the sharper channels to the "
                 "broadest median FWHM. Each channel needs at least three clean, unsaturated "
                 "stars."),
        this);
    description->setWordWrap(true);
    description->setMinimumWidth(340);
    layout->addWidget(description);
    layout->addSpacing(spacing::related);
    auto* form = new QFormLayout;
    form_layout::set_form(*form);
    layout->addLayout(form);
    const auto selector = [&](const QString& name, const QString& text) {
        auto* box = new QComboBox(this);
        box->setObjectName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(16);
        form->addRow(text, box);
        connect(box, &QComboBox::currentIndexChanged, this, &ChannelMatching::update_state);
        return box;
    };
    source_ = selector(QStringLiteral("source_image"), hdr ? tr("Long exposure") : tr("RGB image"));
    if (hdr) {
        shorter_ = selector(QStringLiteral("short_image"), tr("Short exposure"));
        const auto level = [&](const QString& name, const QString& text, double value,
                               const QString& tip) {
            auto* box = new DecimalSpinBox(this);
            box->setObjectName(name);
            box->setDecimals(3);
            box->setRange(0.001, 1.0);
            box->setSingleStep(0.01);
            box->setValue(value);
            box->setToolTip(tip);
            form->addRow(text, box);
            connect(box, &QDoubleSpinBox::valueChanged, this, &ChannelMatching::update_state);
            return box;
        };
        start_ =
            level(QStringLiteral("blend_start"), tr("Start blending"), 0.75,
                  tr("Use positive samples below this level in both images to fit each channel."));
        end_ = level(QStringLiteral("blend_end"), tr("Use short exposure only"), 0.95,
                     tr("Set this level at or below saturation in the long exposure."));
    }
    layout->addSpacing(spacing::related);
    message_ = new SteadyText(this);
    message_->setTextFormat(Qt::PlainText);
    message_->set_least_lines(3);
    layout->addWidget(message_);
    layout->addStretch();
    auto* actions = new QHBoxLayout;
    form_layout::set_row(*actions);
    progress_ = new QProgressBar(this);
    progress_->setRange(0, progress_steps);
    progress_->setTextVisible(false);
    actions->addWidget(progress_, 1);
    stop_ = new QPushButton(tr("Cancel"), this);
    make_ = new QPushButton(tr("Create Image"), this);
    make_->setObjectName(QStringLiteral("create_image"));
    set_button_look(*make_, ButtonLook::primary);
    actions->addWidget(stop_);
    actions->addWidget(make_);
    connect(make_, &QPushButton::clicked, this, &ChannelMatching::apply);
    connect(stop_, &QPushButton::clicked, this, [this] {
        if (cancel_) {
            cancel_->store(true);
            stop_->setEnabled(false);
        }
    });
    layout->addLayout(actions);
    update_state();
}

ChannelMatching::~ChannelMatching() {
    if (cancel_)
        cancel_->store(true);
}

ImageWindow* ChannelMatching::selected(const QComboBox& box) const {
    const auto n = box.currentData().toUInt();
    if (n == 0 || n > windows_.size())
        return nullptr;
    return windows_[n - 1].data();
}

void ChannelMatching::set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active) {
    const auto fill = [&](QComboBox& box, ImageWindow* choice) {
        const QSignalBlocker blocker(box);
        box.clear();
        box.addItem(tr("Choose image"));
        for (std::size_t i = 0; i < windows.size(); ++i) {
            const auto& session = windows[i]->session();
            const auto& image = session.image();
            if (!image || !(image->channels() == 3 || (hdr_ && image->channels() == 1)))
                continue;
            box.addItem(session.name(), static_cast<unsigned>(i + 1));
            if (windows[i] == choice)
                box.setCurrentIndex(box.count() - 1);
        }
    };
    auto* first = selected(*source_);
    auto* second = shorter_ ? selected(*shorter_) : nullptr;
    fill(*source_, source_->count() == 0 ? active : first);
    if (shorter_)
        fill(*shorter_, second);
    windows_.assign(windows.begin(), windows.end());
    for (auto* window : windows) {
        connect(&window->session(), &ImageSession::name_changed, this, &ChannelMatching::refresh,
                Qt::UniqueConnection);
        connect(&window->session(), &ImageSession::history_changed, this, &ChannelMatching::refresh,
                Qt::UniqueConnection);
        // A QWidget can still be visible through QPointer while destroyed is emitted.
        // Rebuild only once every guard of the departing window has cleared.
        connect(window, &QObject::destroyed, this, &ChannelMatching::refresh,
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
    }
    if (!cancel_ && (first != selected(*source_) || (shorter_ && second != selected(*shorter_)) ||
                     !problem().isEmpty() || !make_->isEnabled()))
        update_state();
}

void ChannelMatching::refresh() {
    std::vector<ImageWindow*> open;
    for (const auto& window : windows_)
        if (window)
            open.push_back(window.data());
    set_windows(open, nullptr);
    if (!cancel_)
        update_state();
}

QString ChannelMatching::problem() const {
    auto* first = selected(*source_);
    if (!first)
        return hdr_ ? tr("Choose a long exposure.") : tr("Choose an RGB image.");
    if (!hdr_)
        return {};
    auto* second = selected(*shorter_);
    if (!second || first == second)
        return tr("Choose a different image for the short exposure.");
    const auto& a = *first->session().image();
    const auto& b = *second->session().image();
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels())
        return tr("Both images must have the same size and number of channels.");
    if (start_->value() >= end_->value())
        return tr("Start blending below the level for the short exposure alone.");
    return {};
}

void ChannelMatching::update_state() {
    const bool running = cancel_ != nullptr;
    source_->setEnabled(!running);
    if (hdr_) {
        shorter_->setEnabled(!running);
        start_->setEnabled(!running);
        end_->setEnabled(!running);
    }
    stop_->setEnabled(running);
    const auto issue = problem();
    make_->setEnabled(!running && issue.isEmpty());
    progress_->setValue(0);
    message_->setText(running ? (hdr_ ? tr("Fitting exposures…") : tr("Measuring stars…")) : issue);
}

void ChannelMatching::apply() {
    if (cancel_ || !problem().isEmpty())
        return;
    const auto first = snapshot(*selected(*source_));
    const auto second = hdr_ ? snapshot(*selected(*shorter_)) : Source{};
    const double start = hdr_ ? start_->value() : 0.0;
    const double end = hdr_ ? end_->value() : 0.0;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    update_state();
    const auto name = first.name + (hdr_ ? QStringLiteral("_HDR") : QStringLiteral("_PSF"));
    run_in_background<Output>(
        pool_, this,
        [first, second, start, end, stop = cancel_](const auto& progress) {
            ExecutionContext context;
            context.progress = progress;
            context.cancel = stop.get();
            QStringList notes;
            context.messages = [&notes](std::string_view text) { notes << to_qstring(text); };
            Output output;
            if (second.image) {
                auto result = compose_hdr(first.input(), second.input(), start, end, context);
                output.image = std::make_shared<Image>(std::move(result.image));
                QStringList gains;
                for (const auto& channel : result.fit.channels)
                    gains << number_locale().toString(channel.scale, 'g', 5);
                notes.prepend(tr("Long to short exposure gain per channel: %1.")
                                  .arg(gains.join(QStringLiteral(" / "))));
            } else {
                auto result = match_channel_psfs(first.input(), context);
                output.image = std::make_shared<Image>(std::move(result.image));
                notes << tr("Median FWHM (RGB) %1 px. Gaussian blur (σ) %2 px.")
                             .arg(widths(result.fwhm), widths(result.sigma));
            }
            output.report = notes.join(QLatin1Char(' '));
            return output;
        },
        [this, name](Outcome<Output> outcome) {
            const bool cancelled = cancel_->load();
            cancel_.reset();
            update_state();
            if (cancelled) {
                message_->setText(tr("Cancelled."));
            } else if (const auto* failure = std::get_if<Failure>(&outcome)) {
                message_->setText(failure_message(*failure));
            } else {
                auto& output = std::get<Output>(outcome);
                progress_->setValue(progress_steps);
                message_->setText(output.report);
                publish_(std::move(output.image), name);
            }
        },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(fraction * progress_steps));
        });
}

} // namespace starbench::app
