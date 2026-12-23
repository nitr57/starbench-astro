// SPDX-License-Identifier: GPL-3.0-or-later

// Star Measurement: a window that measures the stars of an image (starbench/star_field.h) and
// shows their figures: the stars found, used and left out by reason; the median, mean and
// spread of FWHM, of FWHM along the longest axis, of the half flux diameter, of the
// eccentricity, of the axis ratio and of the Moffat exponent. It changes nothing in the image
// (star_field_window.h for the image followed and the threads).
//
// Widths (FWHM, its longest axis, the half flux diameter) are shown in the unit chosen in the
// box Widths, pixels (the default) or arcseconds, kept in the settings. Arcseconds need the
// image's scale from its header (a plate solution, or the focal length and pixel size); where
// it is unknown the widths stay in pixels, their labels say so and the line of the scale says
// why. Every label says the unit shown. The last column of the figures gives the median in the
// other unit, and the table of frames FWHM in both, the chosen one first: so the layout is the
// same for either choice and nothing moves when it changes. Copy and the CSV files give pixels
// and arcseconds in columns of their own whatever the choice.
//
// Its pages:
// - Map: FWHM or eccentricity over the field, each place the median of the nearest stars used,
//   in bands between contour lines at round values (field_contours.h) in the colours of
//   map_scale_colour, each line with its value; a title with the median and the deviation of the
//   stars, and a legend that says how far apart the lines are or that the map is flat within the
//   scatter of its values; the star picked in the table is marked.
// - Stars: every star measured, sortable by each column, with why it is left out if it is.
//   Picking a row marks the star on the map, shows its profile (the pixels around it by their
//   distance from its centre, and the fitted profile), and asks the image window to show it
//   (star_picked). Copy and Save as CSV take every row.
// - Frames: image files measured one after the other with the window's profile: per file the
//   stars, median FWHM (and in arcseconds), eccentricity, background, noise and a weight
//   (frame_star_weight) relative to the best file; Save as CSV.
//
// Every cell of the figures has the width of the widest value it can show, so nothing moves when
// the values change; the pages keep their size, their tables scroll.

#pragma once

#include "field_contours.h"
#include "running_work.h"
#include "star_field_window.h"

#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QPushButton;
class QTabWidget;
class QTableWidget;

namespace starbench::app {

class StarMapView;
class StarProfileView;
class SteadyText;

/// The rows of the figures, in their order.
enum class StarFigure { fwhm, fwhm_major, hfd, eccentricity, axis_ratio, beta };
inline constexpr std::size_t star_figure_count = 6;

/// The columns of the figures; other_unit is the median in arcseconds while the widths are shown
/// in pixels, and in pixels while they are shown in arcseconds.
enum class StarFigureColumn { median, mean, deviation, minimum, maximum, other_unit };
inline constexpr std::size_t star_figure_column_count = 6;

/// The unit of the widths shown.
enum class StarWidthUnit { pixels, arcseconds };

/// The counts, in their order.
enum class StarCount { found, used, saturated, faint, crowded, edge, poor_fit, rejected };
inline constexpr std::size_t star_count_count = 8;

/// One file of the Frames page.
struct StarFrameRow {
    QString file;
    /// Empty when measured; else why not.
    QString problem;
    std::size_t stars = 0;
    std::size_t used = 0;
    double fwhm = 0.0;
    double arcsec = 0.0;
    double eccentricity = 0.0;
    double background = 0.0;
    double noise = 0.0;
    double weight = 0.0;
};

class StarMeasurementWindow : public StarFieldWindow, public RunningWork {
    Q_OBJECT

  public:
    /// Measures one file for the Frames page; called on a thread of the pool. The default loads
    /// the file and measures it; tests replace it.
    using FrameMeasurement = std::function<StarFrameRow(
        const QString& file, const StarDetectionOptions& options, const std::atomic<bool>& cancel)>;

    StarMeasurementWindow(std::function<std::vector<ImageSession*>()> open_sessions,
                          QSettings& store, QWidget* parent = nullptr);
    ~StarMeasurementWindow() override;

    StarMeasurementWindow(const StarMeasurementWindow&) = delete;
    StarMeasurementWindow& operator=(const StarMeasurementWindow&) = delete;
    StarMeasurementWindow(StarMeasurementWindow&&) = delete;
    StarMeasurementWindow& operator=(StarMeasurementWindow&&) = delete;

    /// The figure's value as shown, its row's label and the column's title.
    [[nodiscard]] QString figure_text(StarFigure figure, StarFigureColumn column) const;
    [[nodiscard]] QString figure_label(StarFigure figure) const;
    [[nodiscard]] QString column_title(StarFigureColumn column) const;
    [[nodiscard]] QString count_text(StarCount count) const;
    [[nodiscard]] QString scale_text() const;

    /// The unit chosen for the widths, and whether the widths of the image shown are in
    /// arcseconds: chosen, and its scale known.
    void set_width_unit(StarWidthUnit unit);
    [[nodiscard]] StarWidthUnit width_unit() const noexcept { return unit_; }
    [[nodiscard]] bool widths_in_arcseconds() const;

    /// The map shown: FWHM (false) or eccentricity (true).
    void set_map_eccentricity(bool eccentricity);
    [[nodiscard]] const FieldMap& map() const;
    /// The contour lines of the map shown (field_contours.h), its values in the unit shown;
    /// its title (the median and deviation of the stars used); the labels of its lines for a
    /// size of their boxes, where the map is drawn and the marked star, in the coordinates of the
    /// map's view.
    [[nodiscard]] const FieldContours& map_contours() const noexcept { return map_contours_; }
    [[nodiscard]] QString map_title() const;
    /// The note in the middle of the map's legend: how far apart the lines are, or that the map
    /// is flat within the scatter of its values.
    [[nodiscard]] QString map_note() const;
    [[nodiscard]] std::vector<ContourLabel>
    map_labels(const std::function<QSizeF(const QString&)>& size_of) const;
    [[nodiscard]] QRectF map_area() const;
    [[nodiscard]] std::optional<QPointF> map_mark() const;

    /// Picks a star of the table by its index in the measurement (brightest first); none for
    /// none.
    void pick_star(std::optional<std::size_t> index);
    [[nodiscard]] std::optional<std::size_t> picked_star() const noexcept { return picked_; }
    /// The stars table as text separated by tabs, and as CSV with header lines.
    [[nodiscard]] QString stars_tab_separated_text() const;
    [[nodiscard]] QString stars_csv_text() const;
    bool save_stars_csv(const QString& file_path);

    /// The Frames page.
    void set_frame_files(const QStringList& files);
    [[nodiscard]] const QStringList& frame_files() const noexcept { return frame_files_; }
    void measure_frames();
    void cancel_frames();
    void set_frame_measurement(FrameMeasurement measurement);
    [[nodiscard]] bool measuring_frames() const noexcept { return frame_cancel_ != nullptr; }
    /// The files of the Frames page being measured; the image followed is measured again with the
    /// next window (running_work.h).
    [[nodiscard]] bool closing_ends_work() const override { return measuring_frames(); }
    void end_work() override { cancel_frames(); }
    [[nodiscard]] const std::vector<StarFrameRow>& frame_rows() const noexcept {
        return frame_rows_;
    }
    /// The weights relative to the best file, as shown.
    [[nodiscard]] std::vector<double> relative_weights() const;
    [[nodiscard]] QString frames_csv_text() const;
    bool save_frames_csv(const QString& file_path);

    // The parts, for tests.
    [[nodiscard]] QTabWidget* pages() const noexcept { return pages_; }
    [[nodiscard]] QTableWidget* stars_table() const noexcept { return stars_; }
    [[nodiscard]] QTableWidget* frames_table() const noexcept { return frames_; }
    [[nodiscard]] QComboBox* width_unit_box() const noexcept { return widths_box_; }
    [[nodiscard]] QLabel* figure_cell(StarFigure figure, StarFigureColumn column) const;

  signals:
    /// The user picked a star of the image: its centre in pixels of the image.
    void star_picked(ImageSession* session, double x, double y);

  protected:
    void shown_changed() override;
    void closeEvent(QCloseEvent* event) override;

  private:
    void update_figures();
    void update_map();
    void fill_stars();
    /// The widths of the stars table and its titles, in the unit shown.
    void update_star_widths();
    void stars_selection_changed();
    void update_profile();
    void choose_frame_files();
    void measure_next_frame(std::size_t index, std::uint64_t run);
    void fill_frames();
    void copy_stars() const;
    void choose_stars_csv();
    void choose_frames_csv();
    [[nodiscard]] QString save_name(const QString& title, const QString& name);
    [[nodiscard]] StarDetectionOptions detection() const;

    QComboBox* widths_box_;
    QLabel* scale_;
    std::array<QLabel*, star_count_count> counts_{};
    std::array<QLabel*, star_figure_count> figure_labels_{};
    std::array<QLabel*, star_figure_column_count> column_titles_{};
    std::array<std::array<QLabel*, star_figure_column_count>, star_figure_count> figures_{};
    StarWidthUnit unit_ = StarWidthUnit::pixels;
    QTabWidget* pages_;
    QComboBox* map_box_;
    StarMapView* map_view_;
    QTableWidget* stars_;
    StarProfileView* profile_view_;
    QPushButton* copy_stars_;
    QPushButton* save_stars_;
    QTableWidget* frames_;
    QPushButton* add_frames_;
    QPushButton* measure_frames_;
    QPushButton* save_frames_;

    SteadyText* map_title_;
    FieldMap fwhm_map_;
    FieldMap eccentricity_map_;
    FieldContours map_contours_;
    QString map_note_;
    std::optional<std::size_t> picked_;
    /// The result the stars table and the maps are of (StarFieldWindow::result_number).
    std::uint64_t filled_ = 0;

    QStringList frame_files_;
    std::vector<StarFrameRow> frame_rows_;
    FrameMeasurement frame_measurement_;
    std::shared_ptr<std::atomic<bool>> frame_cancel_;
    std::uint64_t frame_run_ = 0;
};

} // namespace starbench::app
