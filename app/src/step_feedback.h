// SPDX-License-Identifier: GPL-3.0-or-later

// What a running step looks like outside the window that started it, and how its end shows.
//
// Time. While a step runs, the windows say how long it has run and, once that can be told, about
// how long is left ("12 s · about 20 s left"): from the share done, after two seconds and a share
// of at least 2 %, rounded to steps that do not flicker (whole seconds below 20 s, 5 s below
// 2 min, 10 s above). A step that reports no share says only how long it has run.
//
// The progress ring. A ring in a quiet track, the share done drawn from the top clockwise in the
// accent; a step that reports no share yet shows a quarter of the ring that turns. The title bar
// of a process window (floating or minimised) shows it in the place of its process's symbol while
// a step of the window runs (title_progress_property), and the status line's cell of a running
// step before its words (step_activity.h).
//
// The mark of a step on the image (StepMark, which ImageView draws). A step that runs longer than
// show_delay gets a mark at the top left of the view, below the preview's mark: the turning ring,
// what runs with the share done ("Gradient Removal is running on CPU · 42 %"), and below it the
// time; along the top edge of the view a line of the accent grows with the share done (a segment
// that moves while no share is known). Quicker steps show nothing while they run, so that nothing
// flickers. When the step ends:
// - applied: the mark says so with a check and the message of the step ("Gradient Removal on CPU
//   in 31.2 s."), the frame of the view lights up in the accent and fades within flash, and the
//   mark fades out after ending_shown;
// - failed: the mark says why with the warning symbol, in the colours of a problem, and stays
//   until the next step starts or the user clicks or turns the wheel in the view (dismiss);
// - cancelled: the mark says so quietly, without a check, and fades out as an applied one does.
// Even a quick step shows success or failure. A quick cancellation leaves no mark.
// A step whose owner has the property
// quiet_ending_property (the settings of an adjustment layer stored while they are edited) ends
// without an applied mark; so do the steps of the tools of the tool strip (selection_tools.h),
// which follow the hand one after the other.

#pragma once

#include "image_session.h"

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <chrono>
#include <optional>

class QPainter;
class QRectF;

namespace starbench::app {

/// About how many seconds are left of a step that has run elapsed seconds and done the share
/// fraction (0 to 1), rounded as the header says; nothing while that cannot be told yet.
[[nodiscard]] std::optional<double> remaining_seconds(double elapsed,
                                                      std::optional<double> fraction);

/// "12 s", or with what is left "12 s · about 20 s left".
[[nodiscard]] QString step_time_text(double elapsed, std::optional<double> fraction);

/// Paints the ring of a step's progress into the largest circle in box, with lines of the given
/// width: the track in track, the share done (0 to 1) in ink from the top clockwise, or without a
/// share a quarter of the ring starting at angle degrees.
void paint_progress_ring(QPainter& painter, const QRectF& box, std::optional<double> fraction,
                         double angle, const QColor& ink, const QColor& track, double width);

/// The title shows a moving arc until the first share is known. The floating window
/// copies this property to its own bar, including while minimised.
struct TitleProgress {
    std::optional<double> fraction;
    double angle = 0.0;

    bool operator==(const TitleProgress&) const = default;
};
inline constexpr const char* title_progress_property = "starbench_title_progress";

/// The progress the title bar of the window shows, read from the window or the widget of a
/// QMdiSubWindow. No property means no step is running.
[[nodiscard]] std::optional<TitleProgress> title_progress_of(const QWidget* window);

/// The angle of an indeterminate ring after elapsed seconds.
[[nodiscard]] double progress_angle(double elapsed);

class StepMark : public QObject {
    Q_OBJECT

  public:
    enum class State { hidden, running, applied, failed, cancelled };

    struct Timings {
        std::chrono::milliseconds show_delay{300};
        std::chrono::milliseconds ending_shown{2500};
        std::chrono::milliseconds fade{600};
        std::chrono::milliseconds flash{900};
    };

    /// The property of a step's owner that asks for no applied mark at the step's end.
    static constexpr const char* quiet_ending_property = "starbench_quiet_step_ending";

    explicit StepMark(ImageSession& session, QObject* parent = nullptr);

    /// For tests: other times than the default ones.
    void set_timings(const Timings& timings) { timings_ = timings; }

    /// What is shown: hidden, also while a step runs that has not run show_delay yet.
    [[nodiscard]] State state() const noexcept { return state_; }
    /// The words of the mark's first line: what runs and the share done, or the message of the
    /// step's end.
    [[nodiscard]] QString text() const;
    /// The words of the second line while a step runs (step_time_text); empty otherwise.
    [[nodiscard]] QString detail() const;
    /// The share done of the running step, if it reported one.
    [[nodiscard]] std::optional<double> fraction() const noexcept { return fraction_; }
    /// How much of the mark shows: 1, falling to 0 while it fades out.
    [[nodiscard]] double opacity() const;
    /// How strongly the frame of the view lights up after an applied step: 1 at the end of the
    /// step, falling to 0 within the flash time.
    [[nodiscard]] double flash() const;
    /// The angle of the turning ring and the place of the moving segment of the top line, from
    /// the time: degrees, and a share of the width from 0 to 1.
    [[nodiscard]] double angle() const;
    [[nodiscard]] double sweep() const;

    /// Show the same confirmation on a result made in a new image window.
    void show_created(const QString& message);

    /// The user did something in the view: a failure's mark goes.
    void dismiss();

  signals:
    /// Something the mark shows changed, or it moves (the ring turns, it fades).
    void changed();

  private:
    void started(QObject* owner, const QString& text);
    void finished(const StepResult& result);
    void show_running();
    void tick();
    void hide();
    [[nodiscard]] double since(std::chrono::steady_clock::time_point at) const;

    QPointer<ImageSession> session_;
    Timings timings_;
    State state_ = State::hidden;
    /// Whether a step runs, whether its mark shows yet.
    bool running_ = false;
    bool quiet_ = false;
    QString text_;
    QString message_;
    std::optional<double> fraction_;
    std::chrono::steady_clock::time_point started_;
    std::chrono::steady_clock::time_point ended_;
    QTimer show_timer_;
    QTimer tick_;
};

} // namespace starbench::app

Q_DECLARE_METATYPE(starbench::app::TitleProgress)
