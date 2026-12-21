// SPDX-License-Identifier: GPL-3.0-or-later

// The window of Plate Solve (plate_solve.h), floating above the main window as a process window
// does (floating_process_window.h): the image it solves, the hint, the search and the result.
//
// The hint is the centre as text (the right ascension in hours or degrees, the declination in
// degrees, as the header writes them: "10 00 00", "+30 00 00") and the scale, as arcseconds per
// pixel, as the focal length with the pixel size, or unknown (scales from 0.3 to 30 arcseconds
// per pixel are tried). Both are filled from the header keywords whenever the window is given
// another image (hint_from_metadata); a quiet line below the fields says which keywords gave them,
// or that the header gave none. A scale from the header that a binning keyword may have left
// unbinned is also tried times the binning, as long as the scale fields keep the values the
// header gave. The search radius and the distortion order keep what the user set.
//
// Blind solve says when Skyshot (starbench/blind_solver.h), a blind plate solver run as a separate
// program, looks for the position from the stars alone: when needed (no centre given, or nothing
// found around it; the default), always, or off. With it on, the centre may be left empty.
//
// Keep as Icon, at the left of the row of Run, keeps the settings as a process icon of the command
// Plate Solve (command_icons.h, plate_solve_declaration): the search radius, the distortion
// order and the blind solve always; the centre only where the fields hold another one than the
// image gave (typed by the user), and the scale likewise, as a pixel scale, as the optics, or
// unknown. What the image gave stays "from the image", so that the icon, applied to another image,
// takes that image's centre and scale as a new window would. Such an icon loaded into the window
// (load_icon) fills the fields: what it keeps from the image again from the image the window has.
//
// Run starts the solve, Cancel stops it. Below the buttons lies one place for what a run says,
// as high as the summary of a solution from the start, so that neither the buttons nor the window
// move when a run starts or ends: while it runs, a line that wraps rather than being cut says what
// the solver does with its figures (plate_solve_progress_text), with a progress bar (determinate
// where the total is known: the sky tiles of a catalogue query, the trial fields) and the time
// since Run; afterwards the summary of the solution, or why there is none in the colour of a
// problem. A text longer than the place makes the window taller: the window emits
// size_hint_changed whenever what it shows changes its height, and the window that holds it
// follows. Rows are never squeezed below their height. The window runs nothing itself: its owner
// connects run_requested and cancel_requested.

#pragma once

#include "command_icons.h"
#include "plate_solve.h"
#include "steady_text.h"

#include <starbench/world_coordinates.h>

#include <QElapsedTimer>
#include <QSize>
#include <QString>
#include <QWidget>

#include <optional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QStackedLayout;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTimer;

namespace starbench::app {

class BusyIndicator;
class HelpTip;

/// The settings of Plate Solve that a process icon keeps: the scale (from the image, a pixel
/// scale, the optics or unknown) with its numbers, the search radius and the distortion order.
/// The centre is a pair of fields of the icon (command_icons.cpp), empty for the image's.
[[nodiscard]] const ProcessDeclaration& plate_solve_declaration();
/// What an icon of Plate Solve takes from the image it is applied to, in a sentence: the centre,
/// the scale, both or nothing (empty).
[[nodiscard]] QString plate_solve_image_note(const ProcessIcon& icon);
/// The longest text of a centre field that an icon keeps.
inline constexpr qsizetype plate_solve_max_centre_length = 100;

class PlateSolveWindow : public QWidget, public CommandIconWindow {
    Q_OBJECT

  public:
    /// How the scale is given.
    enum class ScaleMode { pixel_scale, optics, unknown };

    explicit PlateSolveWindow(QWidget* parent = nullptr);

    /// The image solved: its name, and the hint its header gives with what the header says of
    /// the optics; an empty name when there is no image, and then Run is off. A new name fills
    /// the hint's fields (fill_hint). from_solution: the hint is the image's own solution.
    void set_target(const QString& name, const PlateSolveHint& hint,
                    const ApproximatePointing& pointing, bool from_solution = false);
    [[nodiscard]] const QString& target() const noexcept { return target_; }
    /// Fills the hint's fields: the centre (empty fields without one) and the scale, from the
    /// focal length and the pixel size where the header gives them, and says where they came
    /// from.
    void fill_hint(const PlateSolveHint& hint, const ApproximatePointing& pointing,
                   bool from_solution = false);

    /// The job as the fields stand, or nothing with problem set to what is wrong.
    [[nodiscard]] std::optional<PlateSolveJob> job(QString* problem = nullptr) const;

    void set_running(bool running);
    [[nodiscard]] bool running() const noexcept { return running_; }
    /// Where the run is: the progress line and the bar.
    void show_progress(const PlateSolveProgress& figures);
    /// The result: a summary, or why there is none (failed).
    void show_result(const QString& text, bool failed);

    [[nodiscard]] QLineEdit* right_ascension_field() const noexcept { return right_ascension_; }
    [[nodiscard]] QLineEdit* declination_field() const noexcept { return declination_; }
    [[nodiscard]] QComboBox* scale_mode_box() const noexcept { return scale_mode_; }
    void choose_scale_mode(ScaleMode mode);
    [[nodiscard]] ScaleMode scale_mode() const;
    [[nodiscard]] QDoubleSpinBox* scale_field() const noexcept { return scale_; }
    [[nodiscard]] QDoubleSpinBox* focal_length_field() const noexcept { return focal_length_; }
    [[nodiscard]] QDoubleSpinBox* pixel_size_field() const noexcept { return pixel_size_; }
    [[nodiscard]] QDoubleSpinBox* radius_field() const noexcept { return radius_; }
    [[nodiscard]] QComboBox* order_box() const noexcept { return order_; }
    /// When Skyshot looks for the position from the stars alone (BlindSolveMode).
    [[nodiscard]] QComboBox* blind_box() const noexcept { return blind_; }
    [[nodiscard]] QPushButton* run_button() const noexcept { return run_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] SteadyText* progress_label() const noexcept { return progress_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return bar_; }
    [[nodiscard]] QLabel* elapsed_label() const noexcept { return elapsed_; }
    [[nodiscard]] SteadyText* result_label() const noexcept { return result_; }
    /// What the label under the pointer explains, shown in its tooltip.
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }
    [[nodiscard]] SteadyText* source_label() const noexcept { return source_; }
    /// The grid of the settings: each row's label and field.
    [[nodiscard]] QGridLayout* settings_grid() const noexcept { return grid_; }
    [[nodiscard]] QString progress_text() const;
    [[nodiscard]] QString result_text() const;
    [[nodiscard]] QString source_text() const;
    [[nodiscard]] bool result_failed() const noexcept { return failed_; }

    // Process icons (command_icons.h): the settings, with what the image gave left to the image.
    [[nodiscard]] const IconCommand& icon_command() const override;
    [[nodiscard]] ProcessIcon icon() const override;
    bool load_icon(const ProcessIcon& icon, IconMissing& missing) override;
    [[nodiscard]] ProcessIconHandle* keep_button() const override { return keep_button_; }

  signals:
    void run_requested();
    void cancel_requested();
    /// What the window shows changed its height; the floating window that holds it follows.
    void size_hint_changed();
    /// Keep as Icon was clicked.
    void keep_as_icon_requested();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void update_controls();
    void update_elapsed();
    /// Shows in the place below the buttons what counts now: the progress of a run, else the
    /// result of the last run.
    void show_place();
    /// Has measure_height run once the layouts have taken in what changed now.
    void check_height();
    /// Emits size_hint_changed when the height the contents need at the window's width, or the
    /// least width they need, changed.
    void measure_height();
    /// The scale the fields give, if they give one.
    [[nodiscard]] std::optional<double> scale_given() const;
    /// Fills the centre's fields, or the scale's, from the hint as fill_hint does, and notes what
    /// they hold then as what the image gave.
    void fill_centre(const PlateSolveHint& hint);
    void fill_scale(const PlateSolveHint& hint, const ApproximatePointing& pointing);

    /// What the fields held when they were last filled from an image (or as a new window has
    /// them): a centre or a scale that the fields still hold is the image's.
    struct Filled {
        QString right_ascension;
        QString declination;
        ScaleMode mode = ScaleMode::pixel_scale;
        double scale = 0.0;
        double focal_length = 0.0;
        double pixel_size = 0.0;
    };

    QString target_;
    /// The hint of the target's image as it is now, which what an icon keeps from the image
    /// takes.
    PlateSolveHint hint_;
    ApproximatePointing pointing_;
    Filled filled_;
    bool running_ = false;
    bool failed_ = false;
    QSize last_size_;
    /// The scale and the factors the header gave, which hold while the fields keep that scale.
    std::optional<double> header_scale_;
    std::vector<double> header_factors_;
    QElapsedTimer since_run_;
    QTimer* tick_ = nullptr;
    QTimer* measure_ = nullptr;
    SteadyText* target_label_ = nullptr;
    QGridLayout* grid_ = nullptr;
    QLineEdit* right_ascension_ = nullptr;
    QLineEdit* declination_ = nullptr;
    QComboBox* scale_mode_ = nullptr;
    QLabel* scale_label_ = nullptr;
    QDoubleSpinBox* scale_ = nullptr;
    QLabel* focal_length_label_ = nullptr;
    QDoubleSpinBox* focal_length_ = nullptr;
    QLabel* pixel_size_label_ = nullptr;
    QDoubleSpinBox* pixel_size_ = nullptr;
    QDoubleSpinBox* radius_ = nullptr;
    QComboBox* order_ = nullptr;
    QComboBox* blind_ = nullptr;
    SteadyText* source_ = nullptr;
    BusyIndicator* busy_ = nullptr;
    QWidget* running_part_ = nullptr;
    /// The place below the buttons: the running part or the result.
    QStackedLayout* place_ = nullptr;
    HelpTip* explanation_ = nullptr;
    SteadyText* progress_ = nullptr;
    QProgressBar* bar_ = nullptr;
    QLabel* elapsed_ = nullptr;
    SteadyText* result_ = nullptr;
    ProcessIconHandle* keep_button_ = nullptr;
    QPushButton* run_button_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
};

} // namespace starbench::app
