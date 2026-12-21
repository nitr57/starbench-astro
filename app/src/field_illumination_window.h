// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination: a window that shows how evenly an image is illuminated (the falloff towards
// the corners, where it is centred, a slope across the image, dust shadows) and, for a
// flat-corrected image with its master flat, whether the flat corrected too much or too little
// (starbench/illumination.h). It is an information tool like Statistics and Star Measurement: it
// changes nothing in the image and makes no step of the history.
//
// Which image. The window follows the active image; its image box pins another open image
// instead, and when a pinned image is closed it follows the active image again and says so. What
// is measured is the document's render (ImageSession::image), with the header of the document.
//
// What the image is. The situation box reads it from the header (IMAGETYP, the calibration
// HISTORY, the keywords of a stack: read_illumination_header) or takes it as chosen: a light
// frame, a flat, a flat-corrected image, a stack. The bias or dark box names an open master
// subtracted from a light first (not offered for a stack); the flat box an open master flat, a
// file among those the search found to choose from, or the search itself: the flat the HISTORY
// names, else the only master flat that fits, looked for beside the image's file, in the folder
// above and in their folders for masters (find_illumination_flat, on the measuring thread, the
// file loaded with the measurement as the program opens files). Of several that fit none is
// taken; the box then lists them, and the verdict and the status line say so. The status line
// says where the flat came from.
//
// What it shows. The Map page: the smooth background as per cent of its value at the image
// centre, in bands between contour lines with their values (FieldMap and field_contours, as Star
// Measurement draws its maps), the centre of the falloff with an ellipse of two standard errors
// when it is known, and the dust shadows found as rings. The Profiles page: the radial profile
// and the profiles along both diagonals, per cent of the centre over the distance from it in half
// diagonals. Beside them the figures in a fixed-width font, the medians of 3 x 3 tiles, and the
// verdict in words, made here from the engine's findings with the program's translations. New
// Background and New Flattened open the smooth background and the image divided by it as new
// images.
//
// Threads. The measurement runs on a thread of the global pool, never on the GUI thread; a change
// of the image, the choices or the image followed starts a new one after a short pause and
// cancels the one running, and a result not of the newest request is never shown. While it
// measures, what is shown is dimmed and a small indicator turns. Nothing is measured while the
// window is hidden.

#pragma once

#include <starbench/illumination.h>

#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSettings;
class QTabWidget;

namespace starbench::app {

class BusyIndicator;
class ImageSession;
class IlluminationMapView;
class IlluminationProfileView;

/// A master read as the program opens image files: floating-point samples stored as data numbers
/// are divided by 65535 (starbench/data_numbers.h).
[[nodiscard]] Image open_flat_file(const std::filesystem::path& path);

/// The choices of the situation box.
enum class IlluminationChoice { header, light, flat, corrected, stack };

/// Where the master flat came from, in the program's language ("named by the image's HISTORY,
/// found beside the image", ...); path is the flat file's, for the name of its folder.
[[nodiscard]] QString illumination_flat_source_text(const IlluminationFlatSource& source,
                                                    const std::filesystem::path& path = {});

/// The figures beside the map, in their order.
enum class IlluminationFigure { falloff, corners, centre, slope, colours, dust, correction };
inline constexpr std::size_t illumination_figure_count = 7;

class FieldIlluminationWindow : public QWidget {
    Q_OBJECT

  public:
    /// What one measurement measures.
    struct Request {
        std::shared_ptr<const Image> image;
        /// The header of the document (the render does not carry it).
        ImageMetadata header;
        IlluminationOptions options;
        /// The masters chosen among the open images (renders), or none; the name of the flat.
        std::shared_ptr<const Image> flat;
        QString flat_name;
        std::shared_ptr<const Image> offset;
        /// A flat file chosen among those the search found, read with the measurement, and
        /// where it lies; none for none.
        std::optional<std::filesystem::path> flat_file;
        std::optional<IlluminationFlatPlace> flat_place;
        /// The image's file, and whether to look for its master flat (find_illumination_flat)
        /// with the measurement.
        std::filesystem::path image_file;
        bool search = false;
    };
    struct Result {
        IlluminationReport report;
        /// The flat file read, if one was.
        std::filesystem::path flat_path;
        QString flat_file;
    };
    /// Measures and calls done afterwards on the GUI thread with the result, or with none and why
    /// (none and an empty text when cancelled). Tests replace the default, which measures on the
    /// global pool.
    using Computation =
        std::function<void(Request request, std::shared_ptr<std::atomic<bool>> cancel,
                           std::function<void(std::optional<Result>, QString problem)> done)>;

    FieldIlluminationWindow(std::function<std::vector<ImageSession*>()> open_sessions,
                            QSettings& store, QWidget* parent = nullptr);
    ~FieldIlluminationWindow() override;

    FieldIlluminationWindow(const FieldIlluminationWindow&) = delete;
    FieldIlluminationWindow& operator=(const FieldIlluminationWindow&) = delete;
    FieldIlluminationWindow(FieldIlluminationWindow&&) = delete;
    FieldIlluminationWindow& operator=(FieldIlluminationWindow&&) = delete;

    /// The session of the active image, or null; followed unless another is pinned.
    void set_active_session(ImageSession* session);
    /// Pins the session (null: follows the active image again).
    void pin(ImageSession* session);
    /// The open images changed: the boxes list them again.
    void refresh_images();
    /// The session measured: the pinned one, or the active one.
    [[nodiscard]] ImageSession* session() const;
    [[nodiscard]] ImageSession* pinned() const { return pinned_.data(); }

    void set_situation(IlluminationChoice choice);
    [[nodiscard]] IlluminationChoice situation() const;
    /// Chooses an open image as the flat or the bias or dark (null: none; for the flat, the
    /// search).
    void set_flat(ImageSession* flat);
    /// The flat files the last search found to choose from, as the flat box lists them; chooses
    /// one of them (none: the search).
    [[nodiscard]] const std::vector<IlluminationFlatCandidate>& flat_files() const {
        return flat_files_;
    }
    void set_flat_file(std::optional<std::size_t> candidate);
    void set_offset(ImageSession* offset);

    /// Replaces how the illumination is measured (for tests).
    void set_computation(Computation computation);
    /// Looks at once whether to measure, instead of a moment after a change (for tests).
    void update_now();
    /// Measures again after a short pause if anything changed.
    void schedule();

    /// The result shown, or null.
    [[nodiscard]] const Result* result() const { return shown_ ? &shown_->result : nullptr; }
    /// Whether a newer measurement is running, so that what is shown is dimmed.
    [[nodiscard]] bool computing() const noexcept { return running_; }
    [[nodiscard]] std::size_t computations_started() const noexcept { return started_; }

    /// The verdict, a figure and a tile as shown.
    [[nodiscard]] QString verdict_text() const;
    [[nodiscard]] QString figure_text(IlluminationFigure figure) const;
    [[nodiscard]] QString tile_text(std::size_t tile) const;
    /// The text of the status line.
    [[nodiscard]] QString status_text() const;

    // The parts, for tests.
    [[nodiscard]] QComboBox* image_box() const noexcept { return image_box_; }
    [[nodiscard]] QComboBox* situation_box() const noexcept { return situation_box_; }
    [[nodiscard]] QComboBox* flat_box() const noexcept { return flat_box_; }
    [[nodiscard]] QComboBox* offset_box() const noexcept { return offset_box_; }
    [[nodiscard]] QTabWidget* pages() const noexcept { return pages_; }
    [[nodiscard]] QPushButton* background_button() const noexcept { return background_button_; }
    [[nodiscard]] QPushButton* flattened_button() const noexcept { return flattened_button_; }
    [[nodiscard]] QWidget* map_view() const;
    [[nodiscard]] QWidget* profile_view() const;

  signals:
    /// The user asked for an image made from the measurement, named after the image measured.
    void new_image_requested(const Image& image, const QString& name, const QString& english);
    void caution(const QString& text);

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    struct Shown {
        Request request;
        Result result;
    };

    void connect_session();
    void refresh_masters();
    [[nodiscard]] std::optional<Request> current_request() const;
    void start(Request request);
    void finished(std::uint64_t sequence, std::optional<Result> result, const QString& problem);
    void cancel_running();
    void forget();
    void shown_changed();
    void update_status();
    void set_status(const QString& text, bool problem = false);
    void make_image(bool flattened);
    [[nodiscard]] QString verdict() const;

    std::function<std::vector<ImageSession*>()> open_sessions_;
    QSettings& store_;
    QPointer<ImageSession> active_;
    QPointer<ImageSession> pinned_;
    bool pinning_ = false;
    QString note_;
    QPointer<ImageSession> watched_;
    std::vector<QMetaObject::Connection> connections_;
    std::vector<QPointer<ImageSession>> listed_;
    std::vector<QPointer<ImageSession>> masters_;
    QPointer<ImageSession> flat_;
    QPointer<ImageSession> offset_;
    std::vector<IlluminationFlatCandidate> flat_files_;
    std::optional<std::size_t> flat_file_;
    Computation computation_;
    QTimer update_timer_;

    QComboBox* image_box_;
    QComboBox* situation_box_;
    QComboBox* flat_box_;
    QComboBox* offset_box_;
    QTabWidget* pages_;
    IlluminationMapView* map_;
    IlluminationProfileView* profiles_;
    std::array<QLabel*, illumination_figure_count> figures_{};
    std::array<QLabel*, 9> tiles_{};
    QPlainTextEdit* verdict_;
    BusyIndicator* busy_;
    QLabel* status_;
    QPushButton* background_button_;
    QPushButton* flattened_button_;

    std::optional<Shown> shown_;
    std::optional<Request> requested_;
    std::uint64_t sequence_ = 0;
    bool running_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::size_t started_ = 0;
};

} // namespace starbench::app
