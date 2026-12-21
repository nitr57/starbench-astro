// SPDX-License-Identifier: GPL-3.0-or-later

#include "step_feedback.h"

#include "plate_solve.h"

#include <QCoreApplication>
#include <QMdiSubWindow>
#include <QPainter>
#include <QPen>
#include <QRectF>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::StepFeedback)
};

/// How often a mark that moves is drawn again.
constexpr std::chrono::milliseconds tick_interval{40};
/// From when on what is left is told: after this many seconds and this share done.
constexpr double least_seconds = 2.0;
constexpr double least_fraction = 0.02;
/// A turn of the ring, in milliseconds, and a pass of the moving segment.
constexpr double turn_ms = 960.0;
constexpr double sweep_ms = 1400.0;

} // namespace

std::optional<double> remaining_seconds(double elapsed, std::optional<double> fraction) {
    if (!fraction || !std::isfinite(*fraction) || *fraction < least_fraction || *fraction >= 1.0 ||
        !std::isfinite(elapsed) || elapsed < least_seconds) {
        return std::nullopt;
    }
    const double left = elapsed * (1.0 - *fraction) / *fraction;
    // Steps that do not flicker: rounded up, so that "about 0 s" never shows before the end.
    const double step = left < 20.0 ? 1.0 : left < 120.0 ? 5.0 : 10.0;
    return std::max(1.0, std::ceil(left / step) * step);
}

QString step_time_text(double elapsed, std::optional<double> fraction) {
    const QString ran = elapsed_text(static_cast<std::int64_t>(std::max(0.0, elapsed)));
    const std::optional<double> left = remaining_seconds(elapsed, fraction);
    if (!left) {
        return ran;
    }
    return Texts::tr("%1 · about %2 left").arg(ran, elapsed_text(static_cast<std::int64_t>(*left)));
}

void paint_progress_ring(QPainter& painter, const QRectF& box, std::optional<double> fraction,
                         double angle, const QColor& ink, const QColor& track, double width) {
    const double side = std::min(box.width(), box.height()) - width;
    if (side <= 0.0) {
        return;
    }
    const QRectF circle(box.center().x() - side / 2.0, box.center().y() - side / 2.0, side, side);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(track, width, Qt::SolidLine, Qt::FlatCap));
    painter.drawEllipse(circle);
    painter.setPen(QPen(ink, width, Qt::SolidLine, Qt::FlatCap));
    // QPainter counts angles in sixteenths of a degree, anticlockwise from three o'clock.
    if (fraction) {
        const double share = std::clamp(*fraction, 0.0, 1.0);
        if (share > 0.0) {
            painter.drawArc(circle, 90 * 16, -static_cast<int>(std::lround(share * 360.0 * 16.0)));
        }
    } else {
        painter.drawArc(circle, static_cast<int>(std::lround((90.0 - angle) * 16.0)), -90 * 16);
    }
    painter.restore();
}

double progress_angle(double elapsed) { return std::fmod(elapsed * 1000.0 / turn_ms, 1.0) * 360.0; }

std::optional<TitleProgress> title_progress_of(const QWidget* window) {
    if (window == nullptr) {
        return std::nullopt;
    }
    QVariant value = window->property(title_progress_property);
    if (!value.isValid()) {
        if (const auto* sub = qobject_cast<const QMdiSubWindow*>(window);
            sub != nullptr && sub->widget() != nullptr) {
            value = sub->widget()->property(title_progress_property);
        }
    }
    if (!value.isValid()) {
        return std::nullopt;
    }
    return value.value<TitleProgress>();
}

// --- StepMark -------------------------------------------------------------------------------

StepMark::StepMark(ImageSession& session, QObject* parent) : QObject(parent), session_(&session) {
    show_timer_.setSingleShot(true);
    connect(&show_timer_, &QTimer::timeout, this, &StepMark::show_running);
    tick_.setInterval(tick_interval);
    connect(&tick_, &QTimer::timeout, this, &StepMark::tick);
    connect(&session, &ImageSession::step_started, this, &StepMark::started);
    connect(&session, &ImageSession::step_text_changed, this,
            [this](QObject* /*owner*/, const QString& text) {
                if (running_) {
                    text_ = text;
                    if (state_ == State::running) {
                        emit changed();
                    }
                }
            });
    connect(&session, &ImageSession::step_progress, this,
            [this](QObject* /*owner*/, double fraction) {
                if (running_ && std::isfinite(fraction)) {
                    fraction_ = std::clamp(fraction, 0.0, 1.0);
                }
            });
    connect(&session, &ImageSession::step_finished, this,
            [this](QObject* /*owner*/, const StepResult& result) { finished(result); });
}

QString StepMark::text() const {
    switch (state_) {
    case State::running:
        return fraction_
                   ? Texts::tr("%1 · %2 %").arg(text_).arg(static_cast<int>(*fraction_ * 100.0))
                   : text_;
    case State::applied:
    case State::failed:
    case State::cancelled:
        return message_;
    case State::hidden:
        break;
    }
    return {};
}

QString StepMark::detail() const {
    return state_ == State::running ? step_time_text(since(started_), fraction_) : QString();
}

double StepMark::since(std::chrono::steady_clock::time_point at) const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - at).count();
}

double StepMark::opacity() const {
    if (state_ != State::applied && state_ != State::cancelled) {
        return state_ == State::hidden ? 0.0 : 1.0;
    }
    const double shown = std::chrono::duration<double>(timings_.ending_shown).count();
    const double fade = std::chrono::duration<double>(timings_.fade).count();
    const double t = since(ended_) - shown;
    if (t <= 0.0) {
        return 1.0;
    }
    return fade <= 0.0 ? 0.0 : std::clamp(1.0 - t / fade, 0.0, 1.0);
}

double StepMark::flash() const {
    if (state_ != State::applied) {
        return 0.0;
    }
    const double flash = std::chrono::duration<double>(timings_.flash).count();
    return flash <= 0.0 ? 0.0 : std::clamp(1.0 - since(ended_) / flash, 0.0, 1.0);
}

double StepMark::angle() const { return progress_angle(since(started_)); }

double StepMark::sweep() const { return std::fmod(since(started_) * 1000.0 / sweep_ms, 1.0); }

void StepMark::dismiss() {
    if (state_ == State::failed) {
        hide();
    }
}

void StepMark::started(QObject* owner, const QString& text) {
    tick_.stop();
    running_ = true;
    quiet_ = owner != nullptr && owner->property(quiet_ending_property).toBool();
    text_ = text;
    message_.clear();
    fraction_.reset();
    started_ = std::chrono::steady_clock::now();
    // A mark of the step before goes; the new one shows once the step has run show_delay.
    const bool was_shown = state_ != State::hidden;
    state_ = State::hidden;
    show_timer_.start(timings_.show_delay);
    if (was_shown) {
        emit changed();
    }
}

void StepMark::show_running() {
    if (!running_) {
        return;
    }
    state_ = State::running;
    tick_.start();
    emit changed();
}

void StepMark::finished(const StepResult& result) {
    if (!running_) {
        return;
    }
    const bool shown = state_ == State::running;
    running_ = false;
    show_timer_.stop();
    tick_.stop();
    ended_ = std::chrono::steady_clock::now();
    message_ = result.message;
    switch (result.kind) {
    case StepResult::Kind::failed:
    case StepResult::Kind::gpu_failed:
        // A failure always says so, and stays until it is seen.
        state_ = State::failed;
        break;
    case StepResult::Kind::applied:
        state_ = quiet_ ? State::hidden : State::applied;
        break;
    case StepResult::Kind::cancelled:
        state_ = shown ? State::cancelled : State::hidden;
        break;
    default:
        // Undo, redo, saving: the running mark, if it showed, goes.
        state_ = State::hidden;
        break;
    }
    if (state_ == State::applied || state_ == State::cancelled) {
        tick_.start();
    }
    if (shown || state_ != State::hidden) {
        emit changed();
    }
}

void StepMark::show_created(const QString& message) {
    // A new image has no preceding running step in its own session.
    if (running_) {
        return;
    }
    state_ = State::applied;
    message_ = message;
    ended_ = std::chrono::steady_clock::now();
    tick_.start();
    emit changed();
}

void StepMark::tick() {
    if ((state_ == State::applied || state_ == State::cancelled) && opacity() <= 0.0 &&
        flash() <= 0.0) {
        hide();
        return;
    }
    emit changed();
}

void StepMark::hide() {
    tick_.stop();
    if (state_ != State::hidden) {
        state_ = State::hidden;
        emit changed();
    }
}

} // namespace starbench::app
