// SPDX-License-Identifier: GPL-3.0-or-later

// The start picture: a small window with the lock-up of the program (branding.h), shown while
// the program starts, from the reading of the settings until the main window is up, with the
// step the start is at.
//
// Design. An opaque rectangle of the dark theme's workspace grey with a 1 px frame in the
// separator grey, in the greys of the dark theme whichever theme is chosen, since it is a picture
// of its own like the program's icon. On it: a field of faint stars drawn from a fixed seed, a soft
// glow of the logo's teal behind the mark, the lock-up with the mark glowing as the large
// application icon shows it, the version under the lock-up, and at the bottom the step of the start
// and the licence line. Everything is drawn by the program at the screen's pixel ratio, the texts
// in the program's font.
//
// Honesty. The picture shows the real steps of the start (report_start_step), and goes when the
// main window is up. Most of a start is the search for graphics devices; on a computer that has
// started the program before, the whole start is over too quickly to see a picture at all, and
// a picture that flashes up and is gone reads as a fault. So in a start by hand the picture
// stays at least start_picture_least_time in all, which a click on it or a key ends at once; a
// slower start (a first start, a slow graphics driver) shows it as long as it takes. Starts that a
// program or the user's file manager makes (files on the command line, --mcp) and --self-test do
// not wait; the tests and the tour never show it. Edit › Settings › Appearance switches it off, and
// so does the environment variable STARBENCH_NO_START_PICTURE for one run. To look at the picture
// and its steps at leisure, STARBENCH_START_PICTURE_STEP_TIME holds every step for that many
// milliseconds in one run; a click or a key ends the holding.
//
// Platforms. The window is a plain QSplashScreen: frameless, not kept above other programs'
// windows, opaque (no shaped or translucent window, which not every system composes), centred on
// the screen where the main window will appear. On Wayland the compositor places it and the
// main window itself.

#pragma once

#include <QPixmap>
#include <QSize>
#include <QSplashScreen>
#include <QString>

#include <chrono>
#include <functional>

class QScreen;
class QSettings;

namespace starbench::app {

/// The environment variable that switches the start picture off for a run: any value but empty
/// or 0.
inline constexpr char start_picture_variable[] = "STARBENCH_NO_START_PICTURE";

/// The environment variable that holds every step of the start for a time, in milliseconds, for
/// a run in which the picture is to be looked at.
inline constexpr char start_picture_step_time_variable[] = "STARBENCH_START_PICTURE_STEP_TIME";

/// The longest time a step is held.
inline constexpr std::chrono::milliseconds start_picture_longest_step_time{60000};

/// How long the picture stays at least in a start by hand, from when it appears.
inline constexpr std::chrono::milliseconds start_picture_least_time{600};

/// The size of the picture in logical pixels.
inline constexpr QSize start_picture_size{600, 340};

/// Whether a start shows the picture, and whether it keeps it for the least time.
struct StartPictureUse {
    bool shown = false;
    bool least_time = false;
};

/// What a start does with the picture: shown when the setting is on, the environment does not
/// switch it off and the platform has a display (not "offscreen" or "minimal"); kept for the
/// least time unless files were given or --mcp, which programs and file managers start with.
[[nodiscard]] StartPictureUse start_picture_use(bool setting, bool switched_off_by_environment,
                                                bool files_given, bool mcp,
                                                const QString& platform);

/// Whether the environment variable switches the picture off.
[[nodiscard]] bool start_picture_switched_off_by_environment();

/// The time the environment variable holds every step for: 0 without it or with a value that is
/// no whole number of milliseconds, at most start_picture_longest_step_time.
[[nodiscard]] std::chrono::milliseconds start_picture_step_time_from_environment();

/// The licence line of the picture, as the repository states it.
[[nodiscard]] QString start_picture_licence_line();

/// The picture without the step line, at the size in logical pixels and the pixel ratio.
[[nodiscard]] QPixmap start_picture_artwork(QSize size, qreal ratio);

/// The screen where the main window will appear: the one of its stored place in the settings,
/// or the primary screen.
[[nodiscard]] QScreen* start_screen(const QSettings& store);

class StartPicture : public QSplashScreen {
    Q_OBJECT

  public:
    /// The picture for the screen, centred on it, not yet shown.
    explicit StartPicture(QScreen* screen);

    /// Shows the step and paints it at once (the start does not return to the event loop
    /// before the main window is up).
    void show_step(const QString& step);
    [[nodiscard]] const QString& step() const noexcept { return step_; }

  signals:
    /// A click on the picture or a key: the user does not want to wait for it.
    void skipped();
    /// A step was shown.
    void step_changed(const QString& step);

  protected:
    void drawContents(QPainter* painter) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

  private:
    QString step_;
};

/// Shows a step of the start on the picture of the start that runs; nothing without one (as in
/// the tests, which make main windows without a start).
void report_start_step(const QString& step);

/// A start with the picture: makes it the picture that report_start_step reaches while it
/// lives, shows the steps, and closes the picture when the main window is up. The clock and the
/// waiting are given, so that a test can run a start without time passing.
class StartRun {
  public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;
    /// Waits for the time or until the picture is skipped.
    using Wait = std::function<void(std::chrono::milliseconds, StartPicture&)>;

    /// A start with the picture (none: a start without), which keeps it for the least time if
    /// least_time. Shows the picture.
    StartRun(StartPicture* picture, bool least_time, Clock clock = std::chrono::steady_clock::now,
             Wait wait = wait_or_skip);
    ~StartRun();

    StartRun(const StartRun&) = delete;
    StartRun& operator=(const StartRun&) = delete;
    StartRun(StartRun&&) = delete;
    StartRun& operator=(StartRun&&) = delete;

    /// Holds the picture for the time when it appears and at every step from now on (0: not at
    /// all), until the picture is skipped.
    void set_step_time(std::chrono::milliseconds time);
    /// Shows the step.
    void step(const QString& text);
    /// Before the main window is shown: waits out the rest of the least time, if any.
    void before_show();
    /// Once the main window is shown: closes the picture as soon as the window is on the
    /// screen; the start is over and steps reach no picture any more.
    void done(QWidget& window);

    /// How long before_show waited.
    [[nodiscard]] std::chrono::milliseconds waited() const noexcept { return waited_; }

    /// The waiting of a real start: an event loop that ends after the time or when the picture
    /// is skipped.
    static void wait_or_skip(std::chrono::milliseconds time, StartPicture& picture);

  private:
    /// Waits for the step time, if one is set and the picture was not skipped.
    void hold();

    StartPicture* picture_;
    bool least_time_;
    Clock clock_;
    Wait wait_;
    std::chrono::steady_clock::time_point shown_at_;
    bool skipped_ = false;
    QMetaObject::Connection skip_;
    std::chrono::milliseconds waited_{0};
    std::chrono::milliseconds step_time_{0};
};

} // namespace starbench::app
