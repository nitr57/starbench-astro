// SPDX-License-Identifier: GPL-3.0-or-later

// Statistics: a window that shows exact statistics of an image's data, a column for each channel
// and, for a colour image, one for its luminance (0.2126 R + 0.7152 G + 0.0722 B, ITU-R BT.709,
// as Extract Luminance makes it). It is an information tool: it changes nothing in the image and
// makes no step of the history. The tool panel and the Process menu list it in the group
// Information (process_catalogue.cpp); it is a command, not a process, and cannot be kept as an
// icon (docs/developer/ui-principles.md, "Commands among the processes").
//
// What is measured. "The image" is what every process works on: the document's render, its
// visible layers flattened with the adjustment layers applied (ImageSession::image), not a
// process window's preview and not what the display stretch makes of it for the screen. The
// values are of the samples as stored, nominally 0 to 1. The region is the whole image or the
// pixels the image's selection chooses (weight above 0, or below 1 when it is inverted; the
// weights choose pixels and do not weigh them); a range can leave out the samples at or below
// a low limit and at or above a high one, such as the black edges of a registered stack and
// saturated stars. Non-finite samples never count; both kinds of excluded samples are counted.
//
// The rows (StatisticsRow), each switched on and off in the Options menu: the samples measured,
// the non-finite ones and those outside the range; mean and median; the surface brightness of the
// median in mag/arcsec^2 where Flux Calibration recorded the image's zero points (the sky's
// brightness while the background is still there; starbench/flux_scale.h,
// surface_brightness); minimum and maximum with the
// first pixel, row by row from the top left, that has them and the number of pixels that have
// them (one pixel at the maximum is a hot pixel or a star's core, thousands a clipped image);
// standard deviation; average absolute
// deviation from the median; MAD; biweight midvariance; variance; and the multiscale noise
// estimate (the engine's estimator from the multiresolution support). With "Normalise scale
// estimators" (on by default) the MAD, the average deviation and the biweight midvariance are
// shown as estimates of the standard deviation of normally distributed data, and their labels say
// how: "MAD × 1.4826", "Average deviation × 1.2533", "√ Biweight midvariance ÷ 1.009179". The
// definitions and their sources are in docs/architecture.md, "Image statistics".
//
// Numbers. Values are written as the C locale writes them, whatever the system's locale is: real
// numbers from 0 to 1 with six decimals, on the scale of an 8- to 16-bit integer image (the value
// times 2^n - 1, the variance times its square) with three decimals, or in scientific notation.
// Counts are whole numbers and positions "x, y". A value that is not there (no samples) is a dash.
//
// Which image. The window follows the active image; its image box pins another open image
// instead. When a pinned image is closed, the window follows the active image again and says so.
//
// Threads. The statistics are computed on a thread of the global pool, never on the GUI thread:
// first all but the noise, then the noise, which takes longest, as a second computation whose
// result fills its row. A change of the image (a step, undo, redo, a layer shown or hidden), of
// its selection while the region is the selection, of the options or of the image followed
// starts a new computation after a short pause and cancels the one running; a result not of
// the newest request is never shown. While it computes, the values shown are dimmed and a small
// indicator turns; nothing changes size or place, since every column has the width of the widest
// value any format can write. Nothing is computed while the window is hidden.
//
// Copy puts the table as shown on the clipboard as text separated by tabs; Save as CSV writes it
// as comma-separated values after lines starting with "#" that name the image (its name and file
// name, no folder), the region, the range, the number format and the scaling.

#pragma once

#include <starbench/image.h>
#include <starbench/statistics.h>

#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QActionGroup;
class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QMenu;
class QPushButton;
class QSettings;
class QToolButton;

namespace starbench {
// Declared only: its header reaches a function named signals, which Qt's keyword of that name
// breaks where Qt's headers come first (starbench/flux_scale.h).
struct FluxScale;
} // namespace starbench

namespace starbench::app {

class BusyIndicator;
class DecimalSpinBox;
class ImageSession;

/// The rows of the Statistics window, in their order.
enum class StatisticsRow {
    samples,
    non_finite,
    out_of_range,
    mean,
    median,
    surface_brightness,
    minimum,
    minimum_position,
    minimum_count,
    maximum,
    maximum_position,
    maximum_count,
    standard_deviation,
    average_deviation,
    mad,
    biweight_midvariance,
    variance,
    noise,
};
inline constexpr std::size_t statistics_row_count = 18;

/// How the window writes values.
enum class StatisticsNumberFormat {
    real,
    bits8,
    bits10,
    bits12,
    bits14,
    bits16,
    scientific,
};

/// A value as the window writes it: power is 1 for values in the units of the samples and 2 for
/// variances, which the integer scales multiply by the square of their largest value. NaN is a
/// dash.
[[nodiscard]] QString statistics_value_text(double value, StatisticsNumberFormat format,
                                            int power = 1);

class StatisticsWindow : public QWidget {
    Q_OBJECT

  public:
    /// The key in the settings under which the window keeps its options.
    static const char* const settings_group;

    /// What one computation measures: the image, the weights of the selection that choose the
    /// pixels (null for the whole image), the statistics and the range.
    struct Request {
        std::shared_ptr<const Image> image;
        std::shared_ptr<const Image> mask;
        bool mask_inverted = false;
        StatisticsSet compute;
        std::optional<StatisticsRange> range;
        /// Whether the luminance is measured too (colour images).
        bool luminance = false;

        friend bool operator==(const Request&, const Request&) = default;
    };
    struct Result {
        std::vector<ChannelStatistics> channels;
        std::optional<ChannelStatistics> luminance;
    };
    /// Measures and calls done afterwards on the GUI thread with the result, or with none and why
    /// (none and an empty text when cancelled). cancel asks it to stop. The window's default
    /// computes on the global pool; tests replace it to decide when each one ends.
    using Computation =
        std::function<void(Request request, std::shared_ptr<std::atomic<bool>> cancel,
                           std::function<void(std::optional<Result>, QString problem)> done)>;

    /// open_sessions gives the sessions of the open images, for the image box; store keeps the
    /// options.
    StatisticsWindow(std::function<std::vector<ImageSession*>()> open_sessions, QSettings& store,
                     QWidget* parent = nullptr);
    ~StatisticsWindow() override;

    StatisticsWindow(const StatisticsWindow&) = delete;
    StatisticsWindow& operator=(const StatisticsWindow&) = delete;
    StatisticsWindow(StatisticsWindow&&) = delete;
    StatisticsWindow& operator=(StatisticsWindow&&) = delete;

    /// The session of the active image, or null; followed unless another is pinned.
    void set_active_session(ImageSession* session);
    /// Pins the session (null: follows the active image again).
    void pin(ImageSession* session);
    /// The open images changed: the image box lists them again.
    void refresh_images();
    /// The session measured: the pinned one, or the active one.
    [[nodiscard]] ImageSession* session() const;
    [[nodiscard]] ImageSession* pinned() const { return pinned_.data(); }

    void set_row_shown(StatisticsRow row, bool shown);
    [[nodiscard]] bool row_shown(StatisticsRow row) const;
    void set_number_format(StatisticsNumberFormat format);
    [[nodiscard]] StatisticsNumberFormat number_format() const noexcept { return format_; }
    void set_normalised(bool normalised);
    [[nodiscard]] bool normalised() const noexcept { return normalised_; }
    /// The range of values that count, or none for every finite sample.
    void set_range(std::optional<StatisticsRange> range);
    [[nodiscard]] std::optional<StatisticsRange> range() const;
    /// Whether only the pixels of the image's selection count.
    void set_selection_region(bool selection);
    [[nodiscard]] bool selection_region() const;

    /// Replaces how the statistics are computed (for tests).
    void set_computation(Computation computation);
    /// Looks at once whether to compute, instead of a moment after a change (for tests).
    void update_now();

    /// The row's label, its value in a column (as shown) and the columns' titles.
    [[nodiscard]] QString row_label(StatisticsRow row) const;
    [[nodiscard]] QString value_text(StatisticsRow row, std::size_t column) const;
    [[nodiscard]] QStringList column_titles() const;
    /// The table as shown, its rows separated by tabs (what Copy puts on the clipboard), and as
    /// CSV with its header lines.
    [[nodiscard]] QString tab_separated_text() const;
    [[nodiscard]] QString csv_text() const;
    /// Writes csv_text() into the file; false, and the window says why, if it could not.
    bool save_csv(const QString& file_path);

    // The parts and the state of the window, for tests.
    [[nodiscard]] bool computing() const noexcept { return main_running_ || noise_running_; }
    [[nodiscard]] std::size_t computations_started() const noexcept { return started_; }
    [[nodiscard]] QComboBox* image_box() const noexcept { return image_box_; }
    [[nodiscard]] QToolButton* options_button() const noexcept { return options_; }
    [[nodiscard]] QLabel* status_label() const noexcept { return status_; }
    [[nodiscard]] BusyIndicator* busy_indicator() const noexcept { return busy_; }
    [[nodiscard]] QLabel* cell(StatisticsRow row, std::size_t column) const;

  signals:
    /// The size the window needs changed: rows were shown or hidden, or the columns changed.
    void size_hint_changed();

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    struct Measured {
        Request request;
        Result result;
        /// Whether the noise of the result is there yet.
        bool noise = false;
        /// The region measured, for the user.
        QString region;
        /// The zero points the image's header held when it was measured; null for none.
        std::shared_ptr<const FluxScale> flux;
    };

    void connect_session();
    void schedule();
    /// The request for the session as the options are now, and the region for the user.
    [[nodiscard]] std::optional<Request> current_request(QString& region) const;
    void start(Request request, QString region);
    void start_noise();
    void main_finished(std::uint64_t sequence, std::optional<Result> result,
                       const QString& problem);
    void noise_finished(std::uint64_t sequence, std::optional<Result> result,
                        const QString& problem);
    void cancel_running();
    void forget();
    void rebuild_columns(std::size_t columns, const QStringList& titles);
    void update_labels();
    void update_values();
    void update_rows();
    void update_busy();
    void store_options() const;
    void choose_csv_file();
    void copy_table() const;
    /// The columns' texts of a row, as shown.
    [[nodiscard]] QStringList row_values(StatisticsRow row) const;
    [[nodiscard]] QString header_text() const;
    void set_status(const QString& text, bool problem = false);

    std::function<std::vector<ImageSession*>()> open_sessions_;
    QSettings& store_;
    QPointer<ImageSession> active_;
    QPointer<ImageSession> pinned_;
    /// Whether an image is pinned; pinned_ is null once it is closed.
    bool pinning_ = false;
    /// Said in place of the state until the image followed changes: that the pinned image was
    /// closed.
    QString note_;
    /// The session whose signals the window listens to.
    QPointer<ImageSession> watched_;
    std::vector<QMetaObject::Connection> connections_;
    /// The sessions in the image box, after "Active image".
    std::vector<QPointer<ImageSession>> listed_;
    Computation computation_;
    QTimer update_timer_;

    QComboBox* image_box_;
    QComboBox* region_box_;
    QCheckBox* range_box_;
    DecimalSpinBox* low_;
    DecimalSpinBox* high_;
    QToolButton* options_;
    QMenu* options_menu_;
    std::array<QAction*, statistics_row_count> row_actions_{};
    QAction* normalised_action_;
    QActionGroup* format_group_;
    QGridLayout* grid_;
    std::array<QLabel*, statistics_row_count> labels_{};
    std::vector<QLabel*> titles_;
    /// The cells, row by row.
    std::array<std::vector<QLabel*>, statistics_row_count> cells_{};
    BusyIndicator* busy_;
    QLabel* status_;
    QPushButton* copy_;
    QPushButton* save_;

    StatisticsNumberFormat format_ = StatisticsNumberFormat::real;
    bool normalised_ = true;
    /// The width of every cell.
    int cell_width_ = 0;

    /// What is shown, and of which request.
    std::optional<Measured> shown_;
    /// The newest request and its region, and its sequence number.
    std::optional<Request> requested_;
    QString requested_region_;
    std::shared_ptr<const FluxScale> requested_flux_;
    std::uint64_t sequence_ = 0;
    bool main_running_ = false;
    bool noise_running_ = false;
    std::shared_ptr<std::atomic<bool>> main_cancel_;
    std::shared_ptr<std::atomic<bool>> noise_cancel_;
    std::size_t started_ = 0;
};

} // namespace starbench::app
