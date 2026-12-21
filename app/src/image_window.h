// SPDX-License-Identifier: GPL-3.0-or-later

// An image window: the view of one image, and in the title bar of the floating window it lies in
// what goes on in it (title_bar_contents.h). At the left of the bar the readout of the pixel
// under the pointer and its sample values, which takes the room there is and is cut with an
// ellipsis at its end; at the right, divided by lines, the zoom, the image size (a preview that
// changes the size says so), the colour model, the display stretch, the selection (on, inverted
// or off), for an image with more than one layer the number of layers and the layer processes
// act on, and what is going on. Numbers keep their room when they change, so that nothing jumps;
// in a narrow window whole cells give way (title_cells): first the colour model, then the size,
// the display stretch, the layers, the zoom and the running step. The selection status stays
// visible as a symbol when its words no longer fit. Left-click toggles Use Selection and
// right-click opens the Selection menu for this image.
// Each cell has a tooltip. A click on the cell of the display stretch switches the
// display stretch of the window on or off, as View > Display Stretch does, and the right button
// on it opens the window Display Stretch for this image; the cell says what brightens ("auto",
// "set by hand", "from file", with ", per channel" where the channels are apart); the rest of the
// bar behaves as the bar of any floating window. The window's title stays the image's name: the bar
// shows it while the window is minimised or shaded, and the lists of windows read it. When the
// image has a selection its title says so, and the readout gives the selection's weight under the
// pointer. An image with an astrometric solution in its header keywords (Plate Solve,
// plate_solve.h) shows the right ascension and declination of the pixel after its position, and
// a cell "plate solved" whose tooltip summarises the solution; that cell gives way first. It
// owns the session of its image.
//
// Along its left edge runs the strip (image_window_strip.h): the name tab and the buttons of the
// four view commands, which the View menu offers for the active image window too:
// - Fit Window to Image: the zoom stays; the window (the QMdiSubWindow it floats in) is resized
//   so that its view is as large as the whole image at that zoom, at most as large as the
//   workspace allows (the view then scrolls), and moved as far as needed to lie inside it.
//   The sizes here are those of the room of the view: the view with its scroll bars, which show
//   while the image at its zoom is larger than the view (image_view_layout.h).
// - Zoom to Fit: the largest zoom at which the whole image fits into the visible workspace; the
//   window is resized and, if needed, moved so that it hugs the image and lies inside the
//   workspace. The view goes on fitting the image when the window is resized
//   (ImageView::Fit::whole), until the user zooms or pans.
// - Zoom to Whole-Ratio Fit: as Zoom to Fit, at the largest of 1:1, 1:2, 1:3 ... at which the
//   whole image fits (never above 1:1); the view goes on fitting by that rule
//   (ImageView::Fit::whole_ratio).
// - Actual Pixels (1:1): one image pixel per screen pixel around the centre of the view; the
//   window keeps its size.
// A maximised or minimised window cannot be resized: there Zoom to Fit and Zoom to Whole-Ratio
// Fit fit the image into the view as it is, and Fit Window to Image says why nothing happened
// (message). Outside a workspace (a window of its own, as in tests) the commands behave as in a
// maximised window. A newly opened image starts whole at a whole ratio in a window fitted to it
// (open_whole).
//
// Names. The tab shows the session's name (ImageSession::name). Renaming (start_rename, also by a
// double-click on the tab) shows a text field next to the tab with the name selected: Enter
// takes the name if rename accepts it, otherwise the reason shows next to the field and it stays
// open, said in words beside a warning symbol; Escape or leaving the field gives up. Pressing the
// tab and dragging it starts a drag of the window (mime_type); the main window makes a copy of the
// image where it is dropped on the empty workspace (MainWindow::duplicate_image), dropped on
// another image window it becomes a layer of that image or sets its view (image_drops.h), and
// dropped on a layer in the layers panel it becomes that layer's mask (layers_panel.h).
//
// Minimised. A minimised image window shows below its bar a picture of the image as its view
// shows it (image_thumbnail.h), and stays where the user drags it (minimised_windows.h); its bar
// gives the name, cut where it is too long, the buttons to restore, maximise and close it, and
// the one that switches the picture off and on.

#pragma once

#include "image_window_strip.h"
#include "minimised_windows.h"
#include "title_bar_contents.h"

#include <starbench/world_coordinates.h>

#include <QLabel>
#include <QLineEdit>
#include <QPoint>
#include <QPointer>
#include <QWidget>

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

class QDrag;
class QMdiSubWindow;
class QMimeData;

namespace starbench::app {

class ImageSession;
class ImageThumbnail;
class ImageView;
class ImageViewLayout;

class ImageWindow : public QWidget, public TitleBarSource, public MinimisedFace {
    Q_OBJECT
    Q_INTERFACES(starbench::app::TitleBarSource starbench::app::MinimisedFace)

  public:
    /// Takes ownership of the session (it becomes a child of the window).
    explicit ImageWindow(ImageSession* session, QWidget* parent = nullptr);
    ~ImageWindow() override;

    ImageWindow(const ImageWindow&) = delete;
    ImageWindow& operator=(const ImageWindow&) = delete;
    ImageWindow(ImageWindow&&) = delete;
    ImageWindow& operator=(ImageWindow&&) = delete;

    [[nodiscard]] ImageSession& session() const noexcept { return *session_; }
    [[nodiscard]] ImageView& view() const noexcept { return *view_; }
    [[nodiscard]] ImageWindowStrip& strip() const noexcept { return *strip_; }
    /// The view with its scroll bars (image_view_layout.h).
    [[nodiscard]] ImageViewLayout& view_layout() const noexcept { return *view_layout_; }

    // --- View commands ---------------------------------------------------------------------------

    /// Runs one of the four commands (see the top of this file).
    void run(ViewCommand command);
    void fit_window_to_image();
    void zoom_to_fit();
    void zoom_to_whole_ratio_fit();
    void zoom_actual_pixels();
    /// The QMdiSubWindow the window floats in, or null.
    [[nodiscard]] QMdiSubWindow* sub_window() const;

    /// Shows a newly opened image whole, in a window as large as the image needs at that zoom:
    /// the zoom is the largest of 1:1, 1:2, 1:3 ... at which the whole image fits into the room
    /// of the workspace from corner (a point of the workspace's viewport) to its far edges less
    /// new_window_air, as Zoom to Whole-Ratio Fit chooses it; the window is placed at corner and
    /// hugs the image, as far as its least size allows. The view goes on fitting the image by
    /// that rule as after Zoom to Whole-Ratio Fit, until the user zooms or pans. While the
    /// workspace is not shown yet this happens when it is shown, with the size it has then.
    void open_whole(QPoint corner);
    /// The room a newly opened window leaves to the right and bottom edges of the workspace.
    static constexpr int new_window_air = 8;

    // --- Names -----------------------------------------------------------------------------------

    /// The longest name, in characters.
    static constexpr int longest_name = 200;
    /// Checks a name for the image (already trimmed, not empty): returns why it cannot be used,
    /// or nothing. The main window refuses names that other open images have.
    using NameCheck = std::function<QString(const QString& name)>;
    void set_name_check(NameCheck check) { name_check_ = std::move(check); }
    /// Renames the image: the name is trimmed, must not be empty, must have at most
    /// longest_name characters and no line breaks or other control characters, and must pass
    /// the name check. Returns why it was refused, or nothing when the image has the name now.
    /// A name equal to the one the image has from its file counts as given by the program
    /// (ImageSession::default_name, ImageSession::name_chosen).
    QString rename(const QString& name);
    /// Shows the field to rename the image next to the name tab, with the name selected.
    void start_rename();
    /// The field while the image is renamed, or null; and the words next to it that say why a
    /// name was refused (hidden while there is nothing to say).
    [[nodiscard]] QLineEdit* rename_field() const noexcept { return rename_field_; }
    [[nodiscard]] QLabel* rename_problem() const noexcept { return rename_problem_; }

    // --- Comparing -------------------------------------------------------------------------------

    /// Whether the image is compared with others (image_comparison.h); set by the comparison.
    /// The tab's tool tip and its context menu say so.
    [[nodiscard]] bool compared() const noexcept { return compared_; }
    void set_compared(bool compared);

    // --- Dragging the name tab ------------------------------------------------------------------

    /// The type of the data of a drag of the name tab, which names the window.
    static constexpr const char* mime_type = "application/x-starbench-image-window";
    /// The data of a drag of this window: its number in this run of this program.
    [[nodiscard]] QMimeData* mime_data() const;
    /// The window among windows that the data of a drag names; null if it names none, or comes
    /// from another program.
    [[nodiscard]] static ImageWindow* dragged(const QMimeData& data,
                                              const std::vector<ImageWindow*>& windows);
    /// Runs a drag and returns the action it ended with; QDrag::exec unless set otherwise. Tests
    /// set their own, which deliver the drop as Qt would and return.
    using DragRunner = std::function<Qt::DropAction(QDrag& drag)>;
    static void set_drag_runner(DragRunner runner);
    /// Starts the drag of the name tab, pressed at the point of the tab, as dragging it does.
    void start_drag(QPoint at);

    // --- The title bar ---------------------------------------------------------------------------

    /// The texts of the title bar: the readout, and the texts of all cells right of it joined by
    /// " | ", whether shown or not.
    [[nodiscard]] QString pointer_text() const;
    [[nodiscard]] QString info_text() const;
    /// The texts of the cells the title bar shows at the window's width now, from left to right;
    /// none when the bar shows the title or there is no bar.
    [[nodiscard]] QStringList title_cells() const;
    /// The room of the contents in the title bar, in the coordinates of the floating window;
    /// empty when the bar shows the title or there is no bar.
    [[nodiscard]] QRect title_label() const;
    /// The cell shown in the title bar at a point of the floating window, as an index of
    /// title_bar_contents().cells, or nothing.
    [[nodiscard]] std::optional<std::size_t> title_cell_at(QPoint point) const;
    /// The index of the cell of the display stretch in title_bar_contents().cells.
    [[nodiscard]] std::size_t stretch_cell() const noexcept { return stretch_cell_; }

    /// Keep the display stretch switch in reach while a tutorial points to it.
    void set_stretch_guide(TitleButtonGuide guide);

    [[nodiscard]] const TitleBarContents& title_bar_contents() const override { return title_; }

    // --- Minimised -------------------------------------------------------------------------------

    /// The picture of the image shown below the bar while the window is minimised
    /// (image_thumbnail.h); a child of the floating window, null while there is none.
    [[nodiscard]] ImageThumbnail* thumbnail() const;
    [[nodiscard]] QWidget* minimised_face() const override;

  signals:
    /// Words for the status bar, such as why a command did nothing.
    void message(const QString& text);
    /// The tab's context menu asks for a copy of the image (MainWindow::duplicate_image).
    void duplicate_requested();
    /// The tab's context menu asks for a copy of the image with its history
    /// (MainWindow::duplicate_image).
    void duplicate_with_history_requested();
    /// The tab's context menu asks to compare the image with others, or to stop
    /// (ImageComparison::set_compared).
    void compare_requested(bool on);
    /// Previous (-1) or Next (1) Compared Image in the strip was clicked
    /// (MainWindow::step_image from this image).
    void step_requested(int step);
    /// A drag of the name tab starts (start_drag), before it runs.
    void drag_started();
    /// The drag of the name tab has ended with the action, Qt::IgnoreAction where nothing took
    /// it (also when Escape cancelled it).
    void drag_ended(Qt::DropAction action);
    /// The right button on the cell of the display stretch asks for the window Display Stretch
    /// (MainWindow::open_display_stretch_window); the window is the active one by then.
    void display_stretch_window_requested();
    /// The selection status in the title bar uses the same actions as the Selection menu.
    void selection_toggle_requested();
    void selection_menu_requested(QPoint global_position);

  protected:
    bool event(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void update_title();
    void update_info();
    void update_name();
    void show_pointer(std::optional<QPoint> pixel);
    /// Repaints the title bar of the floating window.
    void update_title_bar();
    /// Watches the floating window the window lies in for the pointer over its title bar.
    void watch_sub_window();
    /// Handles an event of the floating window over the title bar (tooltips, the cell under
    /// the pointer, clicks on a cell); true if it is taken.
    bool title_bar_event(QEvent* event);
    void set_hovered_cell(int index);
    /// Sizes and places a newly opened window at new_corner_ (open_whole).
    void fit_new_window();
    /// Zooms to fit and fits the window around the image: at a whole ratio, or at the largest
    /// zoom (Zoom to Whole-Ratio Fit, Zoom to Fit).
    void zoom_and_fit_window(bool whole_ratio);
    /// The size of the view the workspace has room for, with the frame, the title bar and the
    /// strip around it; nothing if the window cannot be resized.
    [[nodiscard]] std::optional<QSize> room_for_view() const;
    /// Resizes the window so that its view has the size (in widget pixels), at most what the
    /// workspace has room for and at least the window's least size, and moves it as far as
    /// needed to lie inside the workspace.
    void resize_view_to(QSize size);
    void finish_rename();
    void place_rename_field();
    void show_menu(QPoint global);

    ImageSession* session_;
    ImageWindowStrip* strip_;
    ImageView* view_;
    ImageViewLayout* view_layout_;
    TitleBarContents title_;
    std::size_t stretch_cell_ = 0;
    /// Cell indices can change between press and release as the status changes.
    enum class PressedCell { none, stretch, selection };
    PressedCell pressed_cell_ = PressedCell::none;
    /// Repaints the name tab when the floating window becomes active or inactive.
    QMetaObject::Connection activation_;
    /// The floating window whose title bar is watched.
    QPointer<QMdiSubWindow> watched_;
    /// The corner of a newly opened window while its workspace is not shown, and the
    /// workspace's viewport waited for.
    std::optional<QPoint> new_corner_;
    QPointer<QWidget> waited_area_;
    std::optional<QPoint> pointer_;
    /// The astrometric solution of the document's header keywords, read when what is shown
    /// changes.
    std::optional<WorldCoordinates> solution_;
    NameCheck name_check_;
    QPointer<QLineEdit> rename_field_;
    QPointer<QLabel> rename_problem_;
    /// The picture for the minimised window, a child of the floating window.
    QPointer<ImageThumbnail> thumbnail_;
    /// The window's number in this run, for the data of drags.
    quint64 serial_;
    bool compared_ = false;
};

} // namespace starbench::app
