// SPDX-License-Identifier: GPL-3.0-or-later

// The steps that run on the open images, for the main window.
//
// The status line. While a step runs on any open image, a cell at the right of the status line
// shows the progress ring (step_feedback.h), the image and what runs with the share done
// ("M31.fits: Gradient Removal is running on CPU · 42 %") and a button that cancels it. It shows
// the step of the active image when one runs there, else the step that started last; its tooltip
// lists every running step with how long it has run and about how long is left. A step that
// cannot be stopped (saving once it writes) has the button disabled. Nothing shows while no step
// runs; the message of a step's end goes to the status line as before.
//
// In the background. When a step that ran for notify_after or longer is applied or fails while
// the program is not the active application, the main window asks for attention
// (QApplication::alert: the taskbar entry flashes, the Dock icon bounces) and, where the system
// has a tray that shows messages, a notification gives the image's name and the message of the
// step's end; a click on it brings the main window to the front. The tray icon shows only while
// the notification does. A cancelled step is the user's own doing and is not announced. Edit ›
// Settings switches this off (Settings::notify_long_steps).

#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <chrono>
#include <functional>
#include <vector>

class QLabel;
class QMainWindow;
class QSystemTrayIcon;
class QToolButton;
class QWidget;

namespace starbench::app {

class ImageSession;
class Settings;
class StatusLine;
struct StepResult;

class StepActivity : public QObject {
    Q_OBJECT

  public:
    /// The cell goes into line; window asks for attention; settings say whether to.
    StepActivity(QMainWindow& window, StatusLine& line, Settings& settings);
    ~StepActivity() override;

    StepActivity(const StepActivity&) = delete;
    StepActivity& operator=(const StepActivity&) = delete;
    StepActivity(StepActivity&&) = delete;
    StepActivity& operator=(StepActivity&&) = delete;

    /// Follows the steps of the session, until it is destroyed.
    void watch(ImageSession& session);
    /// The session of the active image, or null.
    void set_active(ImageSession* session);

    /// The cell in the status line, its words and its button that cancels.
    [[nodiscard]] QWidget* cell() const noexcept { return cell_.data(); }
    [[nodiscard]] QLabel* cell_text() const noexcept { return text_; }
    [[nodiscard]] QToolButton* cancel_button() const noexcept { return cancel_; }
    /// The session whose step the cell shows, or null.
    [[nodiscard]] ImageSession* shown_session() const;

    /// How long a step must have run for its end to be announced in the background.
    static constexpr std::chrono::seconds notify_after{10};
    /// For tests: another time, and another answer to whether the program is the active
    /// application.
    void set_notify_after(std::chrono::milliseconds after) { notify_after_ = after; }
    void set_application_active(std::function<bool()> active) { active_ = std::move(active); }

  signals:
    /// A step's end was announced in the background, with the title and the words of the
    /// notification.
    void announced(const QString& title, const QString& text);

  private:
    struct Watched {
        QPointer<ImageSession> session;
        std::chrono::steady_clock::time_point started;
        bool running = false;
        /// Order of starting, so that the latest one can be found.
        unsigned long long order = 0;
    };

    void started(ImageSession* session);
    void finished(ImageSession* session, const StepResult& result);
    void update_cell();
    void announce(const QString& title, const QString& text, bool problem);
    [[nodiscard]] Watched* find(const ImageSession* session);

    QMainWindow& window_;
    Settings& settings_;
    std::vector<Watched> watched_;
    QPointer<ImageSession> active_session_;
    unsigned long long count_ = 0;
    /// Each start has a unique order, even when the image and the owner stay the same.
    unsigned long long pressed_order_ = 0;
    std::chrono::milliseconds notify_after_ = notify_after;
    std::function<bool()> active_;

    /// The cell and its parts belong to the status line, which may go before the sessions do.
    QPointer<QWidget> cell_;
    QWidget* ring_;
    QLabel* text_;
    QToolButton* cancel_;
    /// Turns the ring and brings the times up to date while a step runs.
    QTimer tick_;
    QSystemTrayIcon* tray_ = nullptr;
    QTimer tray_timer_;
};

} // namespace starbench::app
