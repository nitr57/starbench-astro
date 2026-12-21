// SPDX-License-Identifier: GPL-3.0-or-later

// Plate Solve: finds the astrometric solution of an image with the engine's plate solver
// (starbench/plate_solver.h) and writes it into the image's header keywords as a step of its
// history, which undo takes back. The pixels do not change.
//
// It is a command, not a process of the engine: it asks the star catalogue, which may need the
// network and the user's consent, and it changes the metadata, which no process does. The tool
// panel and the Process menu list it in the group Astrometry (process_catalogue.h); its entry
// opens its window (plate_solve_window.h) as a process window, which takes the hint, the search
// radius and the distortion order, runs the solver and shows the result or why there is none.
// The MCP tool plate_solve runs it on an image too, through solve(). The window keeps its
// settings as a process icon (command_icons.h); such an icon applied to an image solves it through
// the window as Run does (apply_icon).
//
// The catalogue is opened through CatalogueAccess (catalogue_settings.h): with the stored local
// catalogue, the cache, and the archive only as the settings and the user's answer allow. The
// solver runs on a thread of the pool; its figures (PlateSolveProgress, with the catalogue's
// CatalogueProgress) reach the window through a copy that the GUI thread reads ten times a second
// while it runs, and the console gets one line per stage (the stars found, each catalogue query
// with where its stars came from and what was fetched). Cancel stops it before its next trial
// field, between the requests of a catalogue query or while an answer arrives. One solve runs at
// a time.
//
// The solution is made for the image as it was when the solve started. If the image changed
// meanwhile (a step, undo or redo), the result is not written and the message says why.

#pragma once

#include <starbench/plate_solver.h>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

class QSettings;
class QThreadPool;
class QTimer;

namespace starbench::app {

class CatalogueAccess;
class ImageSession;
class MainWindow;
class PlateSolveWindow;
struct ProcessIcon;

/// What one solve is asked to do.
struct PlateSolveJob {
    PlateSolveHint hint;
    /// Degrees around the hint's centre.
    double search_radius = 2.0;
    /// 0 for none, else 2 to 5.
    int distortion_order = 2;
    /// When Skyshot looks for the position from the stars alone (PlateSolveLimits::blind).
    BlindSolveMode blind = BlindSolveMode::when_needed;
};

/// How a solve ended.
struct PlateSolveOutcome {
    /// Whether the solution was written into the image's header keywords.
    bool applied = false;
    /// What the solver found or why there is no solution; empty if the solver did not run.
    std::optional<PlateSolveResult> result;
    /// For the user: the result in a sentence, or why there is none.
    QString message;
    /// For the user, with a solution written: what it says (solution_summary), the stars
    /// matched, how deep the catalogue stars of the last fit went and where they came from, and
    /// how far the hint was off (or which blind solver gave the position), one line each.
    QString summary;
};

/// The sky position as text: the right ascension in hours, minutes and seconds with the decimals
/// of the seconds, "10:00:00.00"; the declination in degrees, minutes and seconds with a sign,
/// "+30:00:00.0".
[[nodiscard]] QString right_ascension_text(double degrees, int decimals = 2);
[[nodiscard]] QString declination_text(double degrees, int decimals = 1);

/// The sky position of a right ascension and a declination as text: each a number of degrees,
/// or sexagesimal text ("10 00 00", "10:00:00", "-05:23:28"), where the right ascension is in
/// hours. Nothing if either is not one, or out of range.
[[nodiscard]] std::optional<SkyPosition> parse_sky_position(const QString& right_ascension,
                                                            const QString& declination);

/// What a solution says, for the user: the centre, the scale, the field, the rotation and the
/// distortion, one line each.
[[nodiscard]] QString solution_summary(const WorldCoordinates& solution, std::size_t width,
                                       std::size_t height);

/// What a run does now, with its figures, for the progress line of the window: "Asking the Gaia
/// archive for the stars down to G = 11.3: sky tiles 12 of 45 (request 5 of 18), 1840 stars
/// received, 230 kB of this answer." What comes from the local catalogue or the cache is said
/// as such.
[[nodiscard]] QString plate_solve_progress_text(const PlateSolveProgress& figures);

/// The progress texts at their longest, one of each kind, with the largest figures a run can
/// have: what the progress line keeps room for.
[[nodiscard]] QStringList longest_plate_solve_progress_texts();

/// The texts that say where the hint came from at their longest, one of each kind.
[[nodiscard]] QStringList longest_hint_source_texts();

/// Where a progress bar stands: value of maximum, or a bar that only shows that something
/// happens (maximum 0).
struct ProgressPosition {
    int value = 0;
    int maximum = 0;
};

/// The bar for the figures: the sky tiles of a catalogue query (with the share of the answer
/// under way where its length is known), the spectra, the trial fields; otherwise none.
[[nodiscard]] ProgressPosition plate_solve_progress_position(const PlateSolveProgress& figures);

/// A line for the console about a catalogue query that has its answer: the stars, the limit,
/// where the tiles came from and what was fetched.
[[nodiscard]] QString catalogue_summary_text(const CatalogueProgress& figures);

/// A number of bytes: "830 bytes", "12.3 kB", "4.56 MB" (decimal units).
[[nodiscard]] QString byte_text(std::uint64_t bytes);

/// A time in whole seconds: "12 s", "3 min 05 s".
[[nodiscard]] QString elapsed_text(std::int64_t seconds);

/// Where the hint of the window came from: the keywords of the header that gave the centre and
/// the scale ("From the header: OBJCTRA, OBJCTDEC, FOCALLEN, XPIXSZ."), the image's own solution,
/// and what the header did not give.
[[nodiscard]] QString hint_source_text(const ApproximatePointing& pointing, bool from_solution);

class PlateSolveCommand : public QObject {
    Q_OBJECT

  public:
    /// The store holds the settings of the star catalogue; the cache is in cache_folder (by
    /// default catalogue_cache_folder()). Questions to the user appear over the main window.
    PlateSolveCommand(MainWindow& window, QThreadPool& pool, QSettings& store,
                      const QString& cache_folder = {});
    /// Stops a solve that runs; its result is dropped.
    ~PlateSolveCommand() override;

    PlateSolveCommand(const PlateSolveCommand&) = delete;
    PlateSolveCommand& operator=(const PlateSolveCommand&) = delete;
    PlateSolveCommand(PlateSolveCommand&&) = delete;
    PlateSolveCommand& operator=(PlateSolveCommand&&) = delete;

    /// Opens the window for the active image, or activates the open one; null, with a message in
    /// the status line, if there is no image.
    PlateSolveWindow* open_window();
    [[nodiscard]] PlateSolveWindow* window() const;

    /// Solves the image of the session with the job on a thread of the pool, and writes the
    /// solution as a step of its history. done is called on the GUI thread when it has ended,
    /// also when it could not start (another solve runs, the image is busy); not if the command
    /// is destroyed first. Returns whether it started.
    bool solve(ImageSession& session, const PlateSolveJob& job,
               std::function<void(const PlateSolveOutcome&)> done);
    /// Applies a process icon of Plate Solve (command_icons.h) to the image of the session, as
    /// if the user had activated it, given the window the icon's settings and clicked Run: the
    /// image window becomes the active one, the window opens (or comes to the front) with the
    /// icon's settings, what the icon leaves to the image taken from this image, and shows the
    /// progress, Cancel and the result; the solution is written as Run writes it. done is called
    /// as solve calls it, also when the run cannot start (a solve runs already, the fields give
    /// no job: then the window shows why as Run does). Returns whether it started.
    bool apply_icon(ImageSession& session, const ProcessIcon& icon,
                    std::function<void(const PlateSolveOutcome&)> done);
    /// Asks the running solve to stop.
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// What the solver does while it runs, as the window's progress line says it.
    [[nodiscard]] QString progress_text() const;

    /// The access to the catalogue, whose question tests replace.
    [[nodiscard]] CatalogueAccess& access() const noexcept { return *access_; }

  signals:
    /// A solve started or ended.
    void running_changed(bool running);
    /// The solver's figures changed: what it does now, as the window's progress line says it.
    void progress(const QString& text);
    void finished(const starbench::app::PlateSolveOutcome& outcome);

  private:
    /// Runs the window's request on the window's image.
    void run_from_window();
    void update_window_target();
    /// The end of a solve, with its step if it wrote one.
    void end(const PlateSolveOutcome& outcome,
             const std::function<void(const PlateSolveOutcome&)>& done);
    void poll_progress();

    MainWindow& main_window_;
    QThreadPool& pool_;
    CatalogueAccess* access_;
    QPointer<PlateSolveWindow> window_;
    bool running_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    /// The solver's latest figures, written by its thread, and the figures at the ends of the
    /// stages that the console records (the stars found, each catalogue query answered).
    struct Messages {
        std::mutex mutex;
        PlateSolveProgress latest;
        bool fresh = false;
        bool stars_recorded = false;
        std::vector<PlateSolveProgress> stage_ends;
    };
    /// The name of the image being solved, for the console.
    QString solving_;
    std::shared_ptr<Messages> messages_;
    QTimer* poll_ = nullptr;
};

} // namespace starbench::app
