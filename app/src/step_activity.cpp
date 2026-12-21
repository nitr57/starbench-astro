// SPDX-License-Identifier: GPL-3.0-or-later

#include "step_activity.h"

#include "icons.h"
#include "image_session.h"
#include "settings.h"
#include "small_widgets.h"
#include "spacing.h"
#include "status_line.h"
#include "step_feedback.h"
#include "style.h"

#include <QApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QPainter>
#include <QStringList>
#include <QSystemTrayIcon>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>

namespace starbench::app {

namespace {

/// How often the cell is drawn again while a step runs.
constexpr std::chrono::milliseconds cell_tick{80};
/// The side of the ring, the width of its lines, and the widest the words of the cell become.
constexpr int ring_side = 14;
constexpr double ring_line = 2.0;
constexpr int widest_words = 380;
/// How long the notification and the tray icon that carries it show.
constexpr std::chrono::milliseconds notification_shown{8000};
constexpr std::chrono::milliseconds tray_kept{10000};

/// The ring of the cell, which paints the progress of the step its owner shows.
class Ring : public QWidget {
  public:
    using Progress = std::function<std::pair<std::optional<double>, double>()>;

    Ring(Progress progress, QWidget* parent) : QWidget(parent), progress_(std::move(progress)) {
        setFixedSize(ring_side, ring_side);
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        const auto [fraction, angle] = progress_();
        paint_progress_ring(painter, QRectF(rect()), fraction, angle, accent_colour(),
                            separator_colour(), ring_line);
    }

  private:
    Progress progress_;
};

} // namespace

StepActivity::StepActivity(QMainWindow& window, StatusLine& line, Settings& settings)
    : QObject(&window), window_(window), settings_(settings),
      active_([] { return QGuiApplication::applicationState() == Qt::ApplicationActive; }) {
    cell_ = new QWidget(&line);
    cell_->setObjectName(QStringLiteral("step_status"));
    ring_ = new Ring(
        [this]() -> std::pair<std::optional<double>, double> {
            ImageSession* session = shown_session();
            const Watched* watched = find(session);
            if (session == nullptr || watched == nullptr) {
                return {std::nullopt, 0.0};
            }
            const std::optional<RunningStep> step = session->running_step();
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - watched->started)
                    .count();
            return {step ? step->progress : std::nullopt, std::fmod(seconds, 1.0) * 360.0};
        },
        cell_);
    text_ = new ElidedLabel(cell_);
    text_->setObjectName(QStringLiteral("step_status_text"));
    // As wide as its words, up to the widest; cut with an ellipsis where the line is crowded.
    text_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    text_->setMaximumWidth(widest_words);
    cancel_ = new QToolButton(cell_);
    cancel_->setObjectName(QStringLiteral("step_status_cancel"));
    cancel_->setIcon(line_icon(Icon::close));
    cancel_->setAutoRaise(true);
    cancel_->setText(tr("Cancel"));
    cancel_->setAccessibleName(tr("Cancel the step"));
    cancel_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    // A different step can take over the cell between pressing and releasing Cancel.
    connect(cancel_, &QToolButton::pressed, this, [this] {
        const Watched* watched = find(shown_session());
        pressed_order_ = watched != nullptr ? watched->order : 0;
    });
    connect(cancel_, &QToolButton::clicked, this, [this] {
        const Watched* watched = find(shown_session());
        if (watched != nullptr && watched->order == pressed_order_) {
            watched->session->cancel_step();
        }
    });
    auto* layout = new QHBoxLayout(cell_);
    layout->setContentsMargins(spacing::related, 0, 0, 0);
    layout->setSpacing(spacing::tight);
    layout->addWidget(ring_);
    layout->addWidget(text_, 1);
    layout->addWidget(cancel_);
    const int height = line.line()->sizeHint().height();
    cancel_->setFixedSize(height, height);
    cell_->hide();
    line.addPermanentWidget(cell_);

    tick_.setInterval(cell_tick);
    connect(&tick_, &QTimer::timeout, this, &StepActivity::update_cell);
    tray_timer_.setSingleShot(true);
    connect(&tray_timer_, &QTimer::timeout, this, [this] {
        if (tray_ != nullptr) {
            tray_->hide();
        }
    });
}

StepActivity::~StepActivity() = default;

StepActivity::Watched* StepActivity::find(const ImageSession* session) {
    if (session == nullptr) {
        return nullptr;
    }
    const auto found = std::find_if(watched_.begin(), watched_.end(), [&](const Watched& watched) {
        return watched.session.data() == session;
    });
    return found != watched_.end() ? &*found : nullptr;
}

void StepActivity::watch(ImageSession& session) {
    if (find(&session) != nullptr) {
        return;
    }
    watched_.push_back(Watched{&session, {}, false, 0});
    connect(&session, &ImageSession::step_started, this,
            [this, s = &session](QObject* /*owner*/, const QString& /*text*/) { started(s); });
    connect(&session, &ImageSession::step_text_changed, this, &StepActivity::update_cell);
    connect(&session, &ImageSession::step_progress, this, &StepActivity::update_cell);
    connect(&session, &ImageSession::step_finished, this,
            [this, s = &session](QObject* /*owner*/, const StepResult& result) {
                finished(s, result);
            });
    connect(&session, &QObject::destroyed, this, [this] {
        // Its entry has a null session now.
        std::erase_if(watched_, [](const Watched& watched) { return watched.session == nullptr; });
        update_cell();
    });
}

void StepActivity::set_active(ImageSession* session) {
    active_session_ = session;
    update_cell();
}

ImageSession* StepActivity::shown_session() const {
    if (active_session_ != nullptr && active_session_->busy()) {
        const auto active = std::find_if(watched_.begin(), watched_.end(), [&](const Watched& w) {
            return w.session == active_session_ && w.running;
        });
        if (active != watched_.end()) {
            return active_session_;
        }
    }
    const Watched* latest = nullptr;
    for (const Watched& watched : watched_) {
        if (watched.running && watched.session != nullptr &&
            (latest == nullptr || watched.order > latest->order)) {
            latest = &watched;
        }
    }
    return latest != nullptr ? latest->session.data() : nullptr;
}

void StepActivity::started(ImageSession* session) {
    if (Watched* watched = find(session)) {
        watched->running = true;
        watched->started = std::chrono::steady_clock::now();
        watched->order = ++count_;
    }
    if (!tick_.isActive()) {
        tick_.start();
    }
    update_cell();
}

void StepActivity::finished(ImageSession* session, const StepResult& result) {
    Watched* watched = find(session);
    if (watched == nullptr || !watched->running) {
        update_cell();
        return;
    }
    watched->running = false;
    const auto ran = std::chrono::steady_clock::now() - watched->started;
    update_cell();
    const bool failed =
        result.kind == StepResult::Kind::failed || result.kind == StepResult::Kind::gpu_failed;
    if ((result.kind == StepResult::Kind::applied || failed) && ran >= notify_after_ &&
        settings_.notify_long_steps() && !active_()) {
        announce(session->name(), result.message, failed);
    }
}

void StepActivity::update_cell() {
    if (cell_ == nullptr) {
        tick_.stop();
        return;
    }
    ImageSession* session = shown_session();
    if (session == nullptr) {
        tick_.stop();
        cell_->hide();
        return;
    }
    const std::optional<RunningStep> step = session->running_step();
    const QString what = step ? step->text : session->busy_text();
    const QString share = step && step->progress
                              ? tr(" · %1 %").arg(static_cast<int>(*step->progress * 100.0))
                              : QString();
    text_->setText(tr("%1: %2").arg(session->name(), what) + share);
    // Every running step, with its time.
    QStringList lines;
    for (const Watched& watched : watched_) {
        if (!watched.running || watched.session == nullptr) {
            continue;
        }
        const std::optional<RunningStep> running = watched.session->running_step();
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - watched.started)
                .count();
        lines.push_back(
            tr("%1: %2 (%3)")
                .arg(watched.session->name(),
                     running ? running->text : watched.session->busy_text(),
                     step_time_text(seconds, running ? running->progress : std::nullopt)));
    }
    cell_->setToolTip(lines.join(QLatin1Char('\n')));
    cancel_->setEnabled(step && step->can_cancel);
    cancel_->setToolTip(tr("Cancel: %1").arg(what));
    cell_->show();
    ring_->update();
}

void StepActivity::announce(const QString& title, const QString& text, bool problem) {
    QApplication::alert(&window_);
    if (QSystemTrayIcon::isSystemTrayAvailable() && QSystemTrayIcon::supportsMessages()) {
        if (tray_ == nullptr) {
            tray_ = new QSystemTrayIcon(this);
            tray_->setToolTip(QApplication::applicationDisplayName());
            const auto bring_up = [this] {
                window_.showNormal();
                window_.raise();
                window_.activateWindow();
            };
            connect(tray_, &QSystemTrayIcon::messageClicked, this, bring_up);
            connect(tray_, &QSystemTrayIcon::activated, this, bring_up);
        }
        QIcon icon = window_.windowIcon();
        if (icon.isNull()) {
            icon = QApplication::windowIcon();
        }
        tray_->setIcon(icon);
        tray_->show();
        tray_->showMessage(title, text,
                           problem ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information,
                           static_cast<int>(notification_shown.count()));
        tray_timer_.start(tray_kept);
    }
    emit announced(title, text);
}

} // namespace starbench::app
