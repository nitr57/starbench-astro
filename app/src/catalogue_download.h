// SPDX-License-Identifier: GPL-3.0-or-later

// Downloading the star catalogue in the program (download_catalogue of
// starbench/star_catalogue.h): the stars of the whole sky down to a magnitude, or of a region
// (around the active image or typed coordinates) with their spectra if wanted, into the local
// catalogue (by default the downloaded catalogue, catalogue_settings.h), for use without a
// network.
//
// CatalogueDownloader runs one download at a time on a thread of its own, so that it goes on
// while the user works and while the window is closed; the program owns it. Its figures and
// messages reach the thread of the user interface through queued calls, at most one waiting at
// a time. Cancel stops it between two requests, during the pause between them or while an
// answer arrives; what has arrived stays stored, and the same download started again asks only
// for the rest, also after a restart.
//
// CatalogueDownloadWindow, opened with Download... in Edit > Settings > Star Catalogue, takes the
// region, the limiting magnitude and whether to fetch spectra, and shows what that takes before
// anything is sent (plan_catalogue_download, computed on a thread of the pool): the stars, the
// requests, the bytes and what is stored already. Start (Resume when part is stored) begins; the
// progress bar and a line of figures follow it; Cancel stops it. Under "Ask the first time",
// Start is the user's permission for this download, and the setting stays as it is; under
// "Never", nothing is sent and the window says how to change that. The window shows where the
// data are stored and their size, with Remove, which asks first. The last download asked for is
// kept in the settings, so that the window shows it again after a restart.

#pragma once

#include "catalogue_settings.h"
#include "plate_solve.h"
#include "steady_text.h"

#include <starbench/image.h>
#include <starbench/star_catalogue.h>

#include <QDialog>
#include <QObject>
#include <QString>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSettings;
class QThread;
class QThreadPool;
class QTimer;

namespace starbench::app {

/// The download last asked for, as stored under "catalogue/download/"; a region of 3 degrees
/// around RA 0, Dec 0 down to G = 12 where nothing is stored.
[[nodiscard]] CatalogueDownloadRequest stored_download_request(const QSettings& store);
void store_download_request(QSettings& store, const CatalogueDownloadRequest& request);

/// A rough count for the user: "610", "33000", "2.5 million".
[[nodiscard]] QString rough_count_text(double count);

/// What a download takes, as the window says it: "About 2.5 million stars down to G = 12:
/// 49152 sky tiles to fetch in at least 63 requests, about 134 MB. 212 sky tiles are stored
/// already."
[[nodiscard]] QString download_plan_text(const CatalogueDownloadRequest& request,
                                         const CatalogueDownloadPlan& plan);

/// The figures of a running download: "Sky tiles 9360 of 49152 (request 12 of 63), 480000
/// stars, 71.5 MB received; 2 min 15 s so far, about 10 min left." The time left only once the
/// download can tell it.
[[nodiscard]] QString download_progress_text(const CatalogueProgress& figures);

/// The bar for the figures: the sky tiles fetched, then the spectra.
[[nodiscard]] ProgressPosition download_progress_position(const CatalogueProgress& figures);

/// Where a region around an image comes from.
struct ImageRegion {
    SkyPosition centre;
    /// Degrees: the field and a margin around it.
    double radius = 0.0;
    /// For the user: "the solution of M42.fits", "the header of M42.fits (OBJCTRA/OBJCTDEC)".
    QString source;
};

/// The region a download for the image should have: the field of its solution with a margin of
/// a quarter of a degree, else the centre of its header with the field (or 1 degree) and the 2
/// degrees the plate solver searches around it. None without either.
[[nodiscard]] std::optional<ImageRegion> image_region(const ImageMetadata& metadata,
                                                      std::size_t width, std::size_t height,
                                                      const QString& name);

class CatalogueDownloader : public QObject {
    Q_OBJECT

  public:
    using TransportMaker = std::function<std::shared_ptr<HttpTransport>()>;
    using Wait = std::function<void(std::chrono::milliseconds)>;

    /// Tiles of the cache in cache_folder are copied. The transport comes from make_transport,
    /// by default the program's (catalogue_transport.h).
    explicit CatalogueDownloader(QString cache_folder, TransportMaker make_transport = {},
                                 QObject* parent = nullptr);
    /// Stops a download that runs and waits for it.
    ~CatalogueDownloader() override;

    CatalogueDownloader(const CatalogueDownloader&) = delete;
    CatalogueDownloader& operator=(const CatalogueDownloader&) = delete;
    CatalogueDownloader(CatalogueDownloader&&) = delete;
    CatalogueDownloader& operator=(CatalogueDownloader&&) = delete;

    /// Starts the download into the folder; false if one runs already.
    bool start(const QString& folder, const CatalogueDownloadRequest& request);
    /// Asks the running download to stop; finished follows.
    void cancel();
    /// Stops the running download and waits until it has ended; finished is emitted before this
    /// returns.
    void stop();

    [[nodiscard]] bool running() const noexcept { return thread_ != nullptr; }
    /// The cache whose tiles are copied.
    [[nodiscard]] const QString& cache_folder() const noexcept { return cache_folder_; }
    /// The folder and the request of the running or the last download.
    [[nodiscard]] const QString& folder() const noexcept { return folder_; }
    [[nodiscard]] const CatalogueDownloadRequest& request() const noexcept { return request_; }
    /// The latest figures and message of the running or the last download.
    [[nodiscard]] CatalogueProgress figures() const;
    [[nodiscard]] QString message() const;

    /// Replaces the transport, for tests.
    void set_transport_maker(TransportMaker make_transport);
    /// Replaces the pauses between requests (by default the thread sleeps), for tests.
    void set_wait(Wait wait) { wait_ = std::move(wait); }
    /// The most bytes of the files of Gaia DR3 for bulk download that one request of the
    /// download reads (the setting of the catalogue); a request that needs more leaves the files
    /// out and asks VizieR.
    void set_bulk_ask_above(std::uint64_t bytes) { bulk_ask_above_ = bytes; }

  signals:
    void running_changed(bool running);
    /// New figures or a new message.
    void progress();
    /// The download ended: complete (everything stored), cancelled, or failed with the message.
    void finished(bool complete, bool cancelled, const QString& message);

  private:
    struct Shared {
        std::mutex mutex;
        CatalogueProgress figures;
        QString message;
        bool delivery_waiting = false;
        bool complete = false;
        bool cancelled = false;
        QString outcome;
    };

    /// Posts a delivery of the figures to this thread unless one waits already.
    static void post(CatalogueDownloader* self, const std::shared_ptr<Shared>& shared);
    /// The end of the download on this thread: joins its thread and emits finished, once.
    void end();

    QString cache_folder_;
    TransportMaker make_transport_;
    Wait wait_;
    std::uint64_t bulk_ask_above_ = default_bulk_ask_above;
    QString folder_;
    CatalogueDownloadRequest request_;
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    std::atomic<bool> cancel_{false};
    QThread* thread_ = nullptr;
    /// Counts the downloads started: the end that a thread posts belongs to its own.
    std::uint64_t run_ = 0;
};

class CatalogueDownloadWindow : public QDialog {
    Q_OBJECT

  public:
    /// What the window reads from the program.
    struct Context {
        /// The settings of the catalogue as they stand (also unstored ones of an open settings
        /// dialog): the online queries and the folder.
        std::function<CatalogueChoice()> choice;
        /// The region around the active image, if there is one with a position.
        std::function<std::optional<ImageRegion>()> image_region;
    };

    /// The plan is computed on threads of pool; the last request comes from store.
    CatalogueDownloadWindow(CatalogueDownloader& downloader, QSettings& store, QThreadPool& pool,
                            Context context, QWidget* parent = nullptr);

    /// The download as the window shows it; none while the coordinates are not valid.
    [[nodiscard]] std::optional<CatalogueDownloadRequest> request() const;
    /// Shows a request.
    void show_request(const CatalogueDownloadRequest& request);
    /// Takes the region from the active image.
    void use_image();
    /// Reads the settings and the image again and plans anew.
    void refresh();
    /// Starts (or resumes) the download shown.
    void start();
    /// Asks whether to delete the downloaded stars, and does so on Remove.
    void remove_downloaded();
    /// Plans the download shown at once; after a change of the form the window waits a moment
    /// first, so that typing does not start a plan for every key.
    void make_plan();

    /// The local catalogue that the download goes into.
    [[nodiscard]] QString folder() const;
    /// Whether the plan shown is that of the request shown (not still being made).
    [[nodiscard]] bool plan_ready() const noexcept { return plan_ready_; }
    [[nodiscard]] const std::optional<CatalogueDownloadPlan>& plan() const noexcept {
        return plan_;
    }

    [[nodiscard]] SteadyText* plan_label() const noexcept { return plan_label_; }
    [[nodiscard]] SteadyText* consent_label() const noexcept { return consent_label_; }
    [[nodiscard]] SteadyText* storage_label() const noexcept { return storage_label_; }
    [[nodiscard]] SteadyText* progress_label() const noexcept { return progress_label_; }
    [[nodiscard]] QProgressBar* progress_bar() const noexcept { return bar_; }
    [[nodiscard]] QPushButton* start_button() const noexcept { return start_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_; }
    [[nodiscard]] QPushButton* remove_button() const noexcept { return remove_; }

  protected:
    /// Grows the window when a sentence needs more lines: it is never smaller than its
    /// rows need at its width.
    bool event(QEvent* event) override;

  private:
    void schedule_plan();
    void update_state();
    void show_progress();
    void downloaded(bool complete, bool cancelled, const QString& message);

    CatalogueDownloader& downloader_;
    QSettings& store_;
    QThreadPool& pool_;
    Context context_;
    QRadioButton* whole_sky_;
    QRadioButton* region_;
    QLineEdit* ra_;
    QLineEdit* dec_;
    QDoubleSpinBox* radius_;
    QPushButton* from_image_;
    SteadyText* image_source_;
    QDoubleSpinBox* limit_;
    QCheckBox* spectra_;
    SteadyText* plan_label_;
    SteadyText* consent_label_;
    SteadyText* storage_label_;
    QPushButton* remove_;
    QProgressBar* bar_;
    SteadyText* progress_label_;
    SteadyText* outcome_label_;
    QPushButton* start_;
    QPushButton* cancel_;
    QTimer* plan_timer_;
    std::optional<CatalogueDownloadPlan> plan_;
    bool plan_ready_ = false;
    /// Counts the plans asked for; a plan that arrives after a newer one was asked for is
    /// dropped.
    std::uint64_t plan_generation_ = 0;
};

} // namespace starbench::app
