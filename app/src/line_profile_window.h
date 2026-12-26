// SPDX-License-Identifier: GPL-3.0-or-later

// Line Profile: a window that shows the values of an image along a line drawn on it, a curve for
// each channel: how wide a filament is, how a gradient runs, where a seam lies. It is an
// information tool like Statistics (statistics_window.h): it changes nothing in the image and
// makes no step of the history, and it is a command, not a process (process_catalogue.cpp). The
// computation is the engine's (starbench/line_profile.h), one sample a pixel along the line.
//
// What is measured. The document's render, its visible layers flattened (ImageSession::image),
// never a preview or the display stretch. While that image is missing or has another size than the
// document (it is shown reduced), nothing is measured; the window says so and measures once the
// full image is there. The window follows the active image or one pinned in its image box.
//
// The line. Draw on Image is a state the user switches on: one drag with the left button then
// draws the line and ends the state; a click draws nothing. Later a press near an end or near the
// line (profile_grip_at, profile_line.h) drags that end or the whole line, whichever tool is
// chosen; every other press is the image's and its tool's. Escape takes back a drag in progress,
// otherwise it ends the drawing, unless the image has the focus and a press that went on to it is
// in progress (the change of the brush with Alt). A shape of a tool in progress (a polygon lasso)
// keeps all presses. The wheel, the middle button and the left button with Space held zoom and pan
// as always. Four number fields show and set the same line. One window draws or picks on an image
// at a time (image_picking.h); the drawing ends when another image is measured, and when another
// window's pick comes to the image.
//
// A line belongs to its image, and to the size the image had: as the view keeps its zoom per size
// (image_view.h), a line drawn before a crop is put away after it and comes back with undo. The
// lines live as long as the window and their images, and are written nowhere. The line shows only
// on the image measured, and only while the window is shown.
//
// Previews. While the view shows the image in other coordinates (a preview of a process that
// changes the size, or Free Transform), the line and the drawing wait. During other previews the
// line stays, and the window says that it measures the image and not the preview.
//
// Computing. On the global pool, one computation at a time: a request that comes meanwhile waits,
// a newer one takes its place, and a result is shown only if it is of the line, the width and the
// image as they are then. The old curve stays until then and is dimmed only when the computation
// takes noticeably long, so that a drag does not flicker. Copy and Save as CSV therefore look
// themselves whether the curve is of what is wanted now, and otherwise only say that it is not.
//
// The distance is in pixels or, for an image with an astrometric solution, in arcseconds: one
// scale for the whole image (WorldCoordinates::pixel_scale), an approximation. Copy and Save as
// CSV write both (profile_line.h).

#pragma once

#include "profile_line.h"

#include <starbench/image.h>
#include <starbench/line_profile.h>

#include <QPointer>
#include <QRegion>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QComboBox;
class QPainter;
class QPushButton;
class QSettings;
class QShortcut;

namespace starbench::app {

class BusyIndicator;
class DecimalSpinBox;
class ImageSession;
class ImageView;
class LineProfileOverlay;
class LineProfilePlot;
class SteadyText;

class LineProfileWindow : public QWidget {
    Q_OBJECT

  public:
    /// The key in the settings under which the window keeps its options.
    static const char* const settings_group;

    /// What one computation measures.
    struct Request {
        std::shared_ptr<const Image> image;
        ProfileLine line;
        double width = 1.0;

        friend bool operator==(const Request&, const Request&) = default;
    };
    using Result = std::shared_ptr<const LineProfile>;
    /// Measures and calls done afterwards on the GUI thread with the profile, or with null and
    /// why. The window's default computes on the global pool; tests replace it to decide when
    /// each one ends.
    using Computation =
        std::function<void(Request request, std::function<void(Result, QString problem)> done)>;

    /// open_sessions gives the sessions of the open images, for the image box; store keeps the
    /// options.
    LineProfileWindow(std::function<std::vector<ImageSession*>()> open_sessions, QSettings& store,
                      QWidget* parent = nullptr);
    ~LineProfileWindow() override;

    LineProfileWindow(const LineProfileWindow&) = delete;
    LineProfileWindow& operator=(const LineProfileWindow&) = delete;
    LineProfileWindow(LineProfileWindow&&) = delete;
    LineProfileWindow& operator=(LineProfileWindow&&) = delete;

    /// The session of the active image, or null; followed unless another is pinned.
    void set_active_session(ImageSession* session);
    /// Pins the session (null: follows the active image again).
    void pin(ImageSession* session);
    /// The open images changed: the image box lists them again.
    void refresh_images();
    /// The session measured: the pinned one, or the active one.
    [[nodiscard]] ImageSession* session() const;
    [[nodiscard]] ImageSession* pinned() const { return pinned_.data(); }

    /// The line of the image measured at the size it has now, if there is one.
    [[nodiscard]] std::optional<ProfileLine> line() const;
    /// Gives the image measured the line, its ends as profile_line_point holds them.
    void set_line(const ProfileLine& line);
    /// The width across the line, in pixels.
    [[nodiscard]] double line_width() const;
    void set_line_width(double width);
    /// Whether the distance shows in arcseconds: chosen, and the image has a solution.
    [[nodiscard]] bool arcseconds() const;
    void set_arcseconds(bool arcseconds);
    /// Arcseconds per pixel, for an image with an astrometric solution.
    [[nodiscard]] std::optional<double> pixel_scale() const noexcept { return pixel_scale_; }

    /// Draw on Image.
    [[nodiscard]] bool drawing() const noexcept { return drawing_; }
    void set_drawing(bool drawing);
    /// Whether an end or the line is being dragged, or a line drawn.
    [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }
    /// Whether the view shows the image in other coordinates, so that line and drawing wait.
    [[nodiscard]] bool waiting() const;

    /// Replaces how the profile is computed (for tests).
    void set_computation(Computation computation);
    /// Looks at once at the image, instead of a moment after it changed (for tests).
    void update_now();

    /// The profile shown, or null.
    [[nodiscard]] Result profile() const;
    /// What Copy puts on the clipboard, and the CSV file; empty without a profile.
    [[nodiscard]] QString tab_separated_text() const;
    [[nodiscard]] QByteArray csv_text() const;
    /// Writes csv_text() into the file; false, and the window says why, if it could not.
    bool save_csv(const QString& file_path);

    // The parts and the state of the window, for tests.
    [[nodiscard]] bool computing() const noexcept { return running_.has_value(); }
    [[nodiscard]] std::size_t computations_started() const noexcept { return started_; }
    [[nodiscard]] QComboBox* image_box() const noexcept { return image_box_; }
    [[nodiscard]] QPushButton* draw_button() const noexcept { return draw_; }
    /// Start x, Start y, End x, End y.
    [[nodiscard]] const std::array<DecimalSpinBox*, 4>& fields() const noexcept { return fields_; }
    [[nodiscard]] DecimalSpinBox* width_field() const noexcept { return width_; }
    [[nodiscard]] QComboBox* unit_box() const noexcept { return unit_; }
    [[nodiscard]] LineProfilePlot* plot() const noexcept { return plot_; }
    [[nodiscard]] SteadyText* readout() const noexcept { return readout_; }
    [[nodiscard]] SteadyText* status_text() const noexcept { return status_; }
    [[nodiscard]] QPushButton* copy_button() const noexcept { return copy_; }
    [[nodiscard]] QPushButton* save_button() const noexcept { return save_; }
    /// The overlay on the view of the image measured, or null.
    [[nodiscard]] QWidget* overlay() const;

  signals:
    /// What a drag on the image does, or what is in the way, or empty: for the status line of
    /// the main window, since the pointer is over the image then.
    void hint_changed(const QString& text);

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    friend class LineProfileOverlay;

    /// A drag on the image in progress: of the line there is, or of a new one.
    struct Drag {
        bool draws = false;
        ProfileDrag drag;
        /// The press in widget coordinates, and whether the pointer has left it since.
        QPointF press;
        bool moved = false;
        /// The image, its size, and the line it had.
        const ImageSession* session = nullptr;
        QSize size;
        std::optional<ProfileLine> before;
    };
    /// The profile shown, and of what.
    struct Measured {
        Request request;
        Result result;
    };

    void connect_session();
    /// Ends Draw on Image without looking at the image.
    void end_drawing();
    /// The size of the image measured; empty without one.
    [[nodiscard]] QSize image_size() const;
    /// Keeps the line for an image at a size, or none.
    void keep_line(const ImageSession* session, QSize size, const std::optional<ProfileLine>& line);
    /// Whether the image has a line at another size only.
    [[nodiscard]] bool line_put_away() const;
    /// Whether the image is there as large as the document says.
    [[nodiscard]] bool full_image() const;
    void field_edited();
    void store_options() const;

    /// Brings everything up to date with the image, the line and the options.
    void refresh();
    void update_scale();
    void update_fields();
    void update_status();
    void update_readout();
    void update_hint();
    void update_overlay();
    /// What is to be measured now, if anything can be.
    [[nodiscard]] std::optional<Request> wanted() const;
    /// Starts the computation wanted, unless it runs, is shown or another one runs.
    void measure();
    void finished(const Request& request, Result result, const QString& problem);
    void set_dimmed(bool dimmed);
    void set_message(const QString& text, bool problem);
    /// Whether the profile shown is of the line, the width and the image as they are now, after a
    /// look at them; if not, the window says that nothing was copied or saved.
    bool may_export();

    // The line on the image, from the overlay (widget coordinates of the view).
    [[nodiscard]] ImageView* target_view() const;
    [[nodiscard]] ProfileGrip grip_at(QPointF position) const;
    bool press(QPointF position);
    void drag_to(QPointF position);
    void release(QPointF position);
    void hover(std::optional<QPointF> position);
    bool cancel_drag();
    /// Whether Escape over the image is the window's: while it drags, and while it draws unless a
    /// press that the overlay left to the image is in progress.
    [[nodiscard]] bool takes_escape() const;
    /// The cursor and the hint, after the image's tool has had its event.
    void look_again();
    /// The part of the view the overlay takes and draws on.
    [[nodiscard]] QRegion overlay_region() const;
    void paint_line(QPainter& painter) const;
    void set_watching_keys(bool watching);

    void copy_table();
    void choose_csv_file();

    std::function<std::vector<ImageSession*>()> open_sessions_;
    QSettings& store_;
    QPointer<ImageSession> active_;
    QPointer<ImageSession> pinned_;
    /// Whether an image is pinned; pinned_ is null once it is closed.
    bool pinning_ = false;
    /// The session whose signals the window listens to.
    QPointer<ImageSession> watched_;
    std::vector<QMetaObject::Connection> connections_;
    /// The sessions in the image box, after "Active image".
    std::vector<QPointer<ImageSession>> listed_;
    /// The lines of each image, one per size.
    std::map<const QObject*, std::vector<std::pair<QSize, ProfileLine>>> lines_;

    Computation computation_;
    QTimer update_timer_;
    QTimer dim_timer_;
    std::optional<Request> running_;
    /// A request that failed, and why: it is not tried again.
    std::optional<std::pair<Request, QString>> failed_;
    std::optional<Measured> shown_;
    std::size_t started_ = 0;

    std::optional<double> pixel_scale_;
    bool arcseconds_ = false;
    bool drawing_ = false;
    std::optional<Drag> drag_;
    /// What the pointer over the image would drag.
    ProfileGrip hovered_ = ProfileGrip::none;
    /// The pointer is over the image, or Draw on Image has just begun: the status line explains
    /// the drawing.
    bool explains_drawing_ = false;
    /// Space is held, wherever the focus is.
    bool space_ = false;
    bool watching_keys_ = false;
    QString hint_;
    /// Said in place of the state until something changes: what became of a file or of the
    /// pinned image.
    QString message_;
    bool message_problem_ = false;

    QComboBox* image_box_;
    QPushButton* draw_;
    std::array<DecimalSpinBox*, 4> fields_{};
    DecimalSpinBox* width_;
    QComboBox* unit_;
    LineProfilePlot* plot_;
    SteadyText* readout_;
    SteadyText* status_;
    BusyIndicator* busy_;
    QPushButton* copy_;
    QPushButton* save_;
    QShortcut* escape_;

    QPointer<LineProfileOverlay> overlay_;
    /// The view whose keys the window watches for Escape.
    QPointer<ImageView> filtered_;
};

} // namespace starbench::app
