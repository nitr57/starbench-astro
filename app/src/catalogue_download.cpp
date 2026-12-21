// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue_download.h"

#include "background.h"
#include "catalogue_transport.h"
#include "file_io.h"
#include "form_layout.h"
#include "numbers.h"

#include <starbench/world_coordinates.h>

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <utility>

namespace starbench::app {

namespace {

const QString whole_sky_key = QStringLiteral("catalogue/download/whole_sky");
const QString ra_key = QStringLiteral("catalogue/download/ra");
const QString dec_key = QStringLiteral("catalogue/download/dec");
const QString radius_key = QStringLiteral("catalogue/download/radius");
const QString limit_key = QStringLiteral("catalogue/download/limit");
const QString spectra_key = QStringLiteral("catalogue/download/spectra");

/// A region where nothing is stored: 3 degrees, as a field and the plate solver's search need.
constexpr double default_radius = 3.0;
constexpr double default_limit = 12.0;

QString number(double value, int decimals) { return QLocale::c().toString(value, 'f', decimals); }

/// A magnitude with as many decimals as it needs: "12", "14.4".
QString magnitude(double value) {
    return QLocale::c().toString(std::round(value * 10.0) / 10.0, 'g', 4);
}

QString count(std::size_t value) { return QLocale::c().toString(static_cast<qulonglong>(value)); }

/// A time for the user: "12 s", "3 min 05 s", "13 h 39 min".
QString duration_text(double seconds) {
    const auto whole = static_cast<std::int64_t>(std::llround(std::max(0.0, seconds)));
    if (whole < 3600) {
        return elapsed_text(whole);
    }
    const std::int64_t minutes = (whole + 30) / 60;
    return CatalogueDownloadWindow::tr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

/// A sentence of the window that changes as it is used: it keeps its room (steady_text.h), at
/// least the lines given and as many as the longest of the texts it can show needs.
SteadyText* sentence(QWidget* parent, const QString& name, int lines = 1,
                     const QStringList& texts = {}) {
    auto* label = new SteadyText(parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->set_least_lines(lines);
    label->set_possible_texts(texts);
    return label;
}

QString consent_text(OnlineCatalogueAccess access) {
    if (access == OnlineCatalogueAccess::never) {
        return CatalogueDownloadWindow::tr(
            "Online queries are set to Never (Edit > Settings > Star Catalogue), so "
            "Starbench sends nothing to the online services and cannot download. Choose Ask "
            "the first time or Allowed there to download.");
    }
    const QString notice = CatalogueDownloadWindow::tr(
        "Starbench sends one request at a time. It first tries ESA's Gaia archive "
        "(gea.esac.esa.int) for stars and Gaia DR3 files (cdn.gea.esac.esa.int) for spectra. "
        "If either service fails, Starbench can try the other, then VizieR at the CDS or its "
        "mirrors. Requests can include sky tiles, the magnitude limit or regional file names. "
        "For spectra, Starbench may send individual Gaia source IDs to the archive, VizieR or "
        "its mirrors. Services see your IP address and the Starbench version. Images and local "
        "file names stay on your computer.");
    if (access == OnlineCatalogueAccess::ask) {
        return CatalogueDownloadWindow::tr(
                   "Start gives permission for this download only. The setting Ask the first "
                   "time stays unchanged.") +
               QLatin1Char(' ') + notice;
    }
    return notice;
}

} // namespace

CatalogueDownloadRequest stored_download_request(const QSettings& store) {
    CatalogueDownloadRequest request;
    request.whole_sky = store.value(whole_sky_key, false).toBool();
    request.centre.ra = store.value(ra_key, 0.0).toDouble();
    request.centre.dec = std::clamp(store.value(dec_key, 0.0).toDouble(), -90.0, 90.0);
    request.radius = store.value(radius_key, default_radius).toDouble();
    if (!(request.radius > 0.0 && request.radius <= 90.0)) {
        request.radius = default_radius;
    }
    request.magnitude_limit = store.value(limit_key, default_limit).toDouble();
    if (!std::isfinite(request.magnitude_limit)) {
        request.magnitude_limit = default_limit;
    }
    request.spectra = store.value(spectra_key, false).toBool() && !request.whole_sky;
    return request;
}

void store_download_request(QSettings& store, const CatalogueDownloadRequest& request) {
    store.setValue(whole_sky_key, request.whole_sky);
    store.setValue(ra_key, request.centre.ra);
    store.setValue(dec_key, request.centre.dec);
    store.setValue(radius_key, request.radius);
    store.setValue(limit_key, request.magnitude_limit);
    store.setValue(spectra_key, request.spectra);
}

QString rough_count_text(double value) {
    if (!(value >= 1000.0)) {
        return count(static_cast<std::size_t>(std::llround(std::max(0.0, value))));
    }
    if (value < 1e6) {
        const double step = std::pow(10.0, std::floor(std::log10(value)) - 1.0);
        return count(static_cast<std::size_t>(std::llround(std::round(value / step) * step)));
    }
    return CatalogueDownloadWindow::tr("%1 million").arg(number(value / 1e6, value < 1e7 ? 1 : 0));
}

QString download_plan_text(const CatalogueDownloadRequest& request,
                           const CatalogueDownloadPlan& plan) {
    const QString where =
        request.whole_sky
            ? CatalogueDownloadWindow::tr("the whole sky")
            : CatalogueDownloadWindow::tr("a region of radius %1° around RA %2, Dec %3")
                  .arg(magnitude(request.radius), right_ascension_text(request.centre.ra, 0),
                       declination_text(request.centre.dec, 0));
    QStringList sentences;
    sentences << CatalogueDownloadWindow::tr("About %1 stars down to G = %2 in %3 (%4 sky tiles).")
                     .arg(rough_count_text(plan.region_stars), magnitude(request.magnitude_limit),
                          where, count(plan.tiles));
    if (plan.missing_tiles == 0 && plan.cached_tiles == 0) {
        sentences << CatalogueDownloadWindow::tr("All of them are stored already.");
    } else {
        QString fetch;
        if (plan.missing_tiles > 0) {
            fetch = CatalogueDownloadWindow::tr("%n sky tile(s) to fetch", nullptr,
                                                static_cast<int>(plan.missing_tiles)) +
                    CatalogueDownloadWindow::tr(" in at least %n request(s)", nullptr,
                                                static_cast<int>(plan.requests)) +
                    CatalogueDownloadWindow::tr(", about %1 stars, about %2")
                        .arg(rough_count_text(plan.missing_stars), byte_text(plan.missing_bytes));
        }
        QStringList stored;
        if (plan.stored_tiles > 0) {
            stored << CatalogueDownloadWindow::tr("%n sky tile(s) are stored already", nullptr,
                                                  static_cast<int>(plan.stored_tiles));
        }
        if (plan.cached_tiles > 0) {
            stored << CatalogueDownloadWindow::tr("%n are copied from the cache", nullptr,
                                                  static_cast<int>(plan.cached_tiles));
        }
        QString text = fetch;
        if (!stored.isEmpty()) {
            text += (text.isEmpty() ? QString() : QStringLiteral("; ")) +
                    stored.join(QStringLiteral(", "));
        }
        if (!text.isEmpty()) {
            text[0] = text[0].toUpper();
        }
        sentences << text + QLatin1Char('.');
    }
    if (request.spectra) {
        if (plan.spectra == 0) {
            sentences << CatalogueDownloadWindow::tr(
                             "No star of the region has a spectrum down to G = %1.")
                             .arg(magnitude(plan.spectra_through));
        } else {
            sentences << (plan.spectra_estimated
                              ? CatalogueDownloadWindow::tr("Spectra: about %1 stars down to G "
                                                            "= %2 (counted once the stars are "
                                                            "stored)")
                              : CatalogueDownloadWindow::tr("Spectra: %1 stars down to G = %2"))
                                 .arg(count(plan.spectra), magnitude(plan.spectra_through)) +
                             (plan.missing_spectra == 0
                                  ? CatalogueDownloadWindow::tr(", all stored already.")
                                  : CatalogueDownloadWindow::tr(
                                        ", %n to fetch", nullptr,
                                        static_cast<int>(plan.missing_spectra)) +
                                        CatalogueDownloadWindow::tr(
                                            " in %n request(s)", nullptr,
                                            static_cast<int>(plan.spectrum_requests)) +
                                        CatalogueDownloadWindow::tr(", about %1.")
                                            .arg(byte_text(plan.spectra_bytes)));
            if (plan.spectrum_files > 0) {
                sentences << CatalogueDownloadWindow::tr(
                                 "They come first from about %n file(s) of Gaia DR3 for bulk "
                                 "download, about %1 in all, which hold every spectrum of their "
                                 "region; the archive is asked only if those cannot be read.",
                                 nullptr, static_cast<int>(plan.spectrum_files))
                                 .arg(byte_text(plan.spectrum_file_bytes));
            }
        }
    }
    if (plan.pause_seconds > 0.0) {
        sentences << CatalogueDownloadWindow::tr(
                         "The pauses of a second between the requests take %1; the time the "
                         "archive takes to answer adds to that.")
                         .arg(duration_text(plan.pause_seconds));
    }
    return sentences.join(QLatin1Char(' '));
}

QString download_progress_text(const CatalogueProgress& figures) {
    using Step = CatalogueProgress::Step;
    QString text;
    if (figures.bulk_files > 0 && (figures.step == Step::stars || figures.step == Step::spectra)) {
        text = (figures.step == Step::spectra
                    ? CatalogueDownloadWindow::tr("Downloading Gaia's spectra for this region "
                                                  "of the sky, %1, once")
                    : CatalogueDownloadWindow::tr("Downloading Gaia's stars for this region of "
                                                  "the sky, %1, once"))
                   .arg(megabytes_text(figures.bulk_bytes));
        if (figures.bulk_file_number > 0) {
            text += CatalogueDownloadWindow::tr(": file %1 of %2")
                        .arg(count(figures.bulk_file_number), count(figures.bulk_files));
            if (figures.answer.total && *figures.answer.total > 0) {
                text +=
                    CatalogueDownloadWindow::tr(", %1 of %2")
                        .arg(byte_text(figures.answer.received), byte_text(*figures.answer.total));
            }
        }
        text += CatalogueDownloadWindow::tr("; %1 so far").arg(duration_text(figures.elapsed));
        return text + QLatin1Char('.');
    }
    switch (figures.step) {
    case Step::stored:
        text = CatalogueDownloadWindow::tr("Looking at what is stored already");
        break;
    case Step::stars:
        text = CatalogueDownloadWindow::tr(
                   "Sky tiles %1 of %2 (request %3 of %4), %5 stars, %6 received")
                   .arg(count(figures.tiles_fetched), count(figures.tiles_to_fetch),
                        count(figures.request), count(figures.requests), count(figures.sources),
                        byte_text(figures.bytes));
        break;
    case Step::spectra:
        text = CatalogueDownloadWindow::tr("Spectra %1 of %2 (request %3 of %4), %5 received")
                   .arg(count(figures.spectra_fetched), count(figures.spectra_to_fetch),
                        count(figures.request), count(figures.requests), byte_text(figures.bytes));
        break;
    case Step::answered:
        text = CatalogueDownloadWindow::tr("%1 requests, %2 received")
                   .arg(count(figures.requests_sent), byte_text(figures.bytes));
        break;
    }
    text += CatalogueDownloadWindow::tr("; %1 so far").arg(duration_text(figures.elapsed));
    if (figures.remaining) {
        text +=
            CatalogueDownloadWindow::tr(", about %1 left").arg(duration_text(*figures.remaining));
    }
    return text + QLatin1Char('.');
}

ProgressPosition download_progress_position(const CatalogueProgress& figures) {
    using Step = CatalogueProgress::Step;
    if (figures.bulk_files > 0 && figures.bulk_file_number > 0 && figures.answer.total &&
        *figures.answer.total > 0) {
        // In thousandths of the files: those read and the share of the one under way.
        constexpr int steps = 1000;
        const double done = (static_cast<double>(figures.bulk_file_number - 1) +
                             static_cast<double>(figures.answer.received) /
                                 static_cast<double>(*figures.answer.total)) /
                            static_cast<double>(figures.bulk_files);
        return {static_cast<int>(std::lround(std::clamp(done, 0.0, 1.0) * steps)), steps};
    }
    const auto position = [](std::size_t value, std::size_t maximum) {
        // A progress bar counts in int; a download has at most 49152 tiles or 20000 spectra.
        return ProgressPosition{static_cast<int>(std::min(value, maximum)),
                                static_cast<int>(maximum)};
    };
    if (figures.step == Step::stars && figures.tiles_to_fetch > 0) {
        return position(figures.tiles_fetched, figures.tiles_to_fetch);
    }
    if (figures.step == Step::spectra && figures.spectra_to_fetch > 0) {
        return position(figures.spectra_fetched, figures.spectra_to_fetch);
    }
    if (figures.step == Step::answered) {
        return {1, 1};
    }
    return {};
}

std::optional<ImageRegion> image_region(const ImageMetadata& metadata, std::size_t width,
                                        std::size_t height, const QString& name) {
    const auto tenths_up = [](double degrees) { return std::ceil(degrees * 10.0) / 10.0; };
    if (const auto solution = read_world_coordinates(metadata).solution) {
        return ImageRegion{solution->field_centre(width, height),
                           tenths_up(solution->field_radius(width, height) + 0.25),
                           CatalogueDownloadWindow::tr("the solution of %1").arg(name)};
    }
    const ApproximatePointing pointing = approximate_pointing(metadata);
    if (!pointing.centre) {
        return std::nullopt;
    }
    double field = 1.0;
    if (pointing.pixel_scale) {
        field = 0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height)) *
                *pointing.pixel_scale / 3600.0;
    }
    // The plate solver searches 2 degrees around the header's centre.
    return ImageRegion{*pointing.centre, std::min(90.0, tenths_up(field + 2.0)),
                       CatalogueDownloadWindow::tr("the header of %1 (%2)")
                           .arg(name, to_qstring(pointing.centre_keywords))};
}

// --- The download -------------------------------------------------------------------------------

CatalogueDownloader::CatalogueDownloader(QString cache_folder, TransportMaker make_transport,
                                         QObject* parent)
    : QObject(parent), cache_folder_(std::move(cache_folder)),
      make_transport_(std::move(make_transport)) {}

CatalogueDownloader::~CatalogueDownloader() {
    if (thread_ != nullptr) {
        cancel_ = true;
        thread_->wait();
        delete thread_;
    }
}

void CatalogueDownloader::set_transport_maker(TransportMaker make_transport) {
    make_transport_ = std::move(make_transport);
}

CatalogueProgress CatalogueDownloader::figures() const {
    const std::lock_guard lock(shared_->mutex);
    return shared_->figures;
}

QString CatalogueDownloader::message() const {
    const std::lock_guard lock(shared_->mutex);
    return shared_->message;
}

void CatalogueDownloader::post(CatalogueDownloader* self, const std::shared_ptr<Shared>& shared) {
    {
        const std::lock_guard lock(shared->mutex);
        if (shared->delivery_waiting) {
            return;
        }
        shared->delivery_waiting = true;
    }
    QMetaObject::invokeMethod(
        self,
        [self, shared] {
            {
                const std::lock_guard lock(shared->mutex);
                shared->delivery_waiting = false;
            }
            emit self->progress();
        },
        Qt::QueuedConnection);
}

bool CatalogueDownloader::start(const QString& folder, const CatalogueDownloadRequest& request) {
    if (running()) {
        return false;
    }
    folder_ = folder;
    request_ = request;
    shared_ = std::make_shared<Shared>();
    cancel_ = false;
    std::shared_ptr<HttpTransport> transport =
        make_transport_ ? make_transport_() : catalogue_transport();
    const std::shared_ptr<Shared> shared = shared_;
    CatalogueDownloadControl control;
    control.cancel = &cancel_;
    control.progress = [this, shared](std::string_view message) {
        {
            const std::lock_guard lock(shared->mutex);
            shared->message = to_qstring(message);
        }
        post(this, shared);
    };
    control.figures = [this, shared](const CatalogueProgress& figures) {
        {
            const std::lock_guard lock(shared->mutex);
            shared->figures = figures;
        }
        post(this, shared);
    };
    control.wait = wait_;
    control.bulk_files.ask_above = bulk_ask_above_;
    const std::filesystem::path target = to_path(folder);
    const std::filesystem::path cache = to_path(cache_folder_);
    const std::uint64_t run = ++run_;
    thread_ = QThread::create([this, shared, transport, control, target, cache, request, run] {
        bool complete = false;
        bool cancelled = false;
        QString outcome;
        try {
            const CatalogueDownloadReport report =
                download_catalogue(target, request, *transport, cache, control);
            complete = true;
            outcome = tr("The download is complete: %n sky tile(s) down to G = %1", nullptr,
                         static_cast<int>(report.tiles))
                          .arg(magnitude(report.complete_through)) +
                      tr(" (%1 fetched, %2 copied from the cache, %3 stored before)")
                          .arg(count(report.fetched_tiles), count(report.copied_tiles),
                               count(report.stored_tiles));
            if (request.spectra) {
                outcome += tr(", and %n spectra", nullptr, static_cast<int>(report.spectra));
            }
            outcome += QLatin1Char('.');
        } catch (const CatalogueCancelled&) {
            cancelled = true;
            outcome = tr("The download was stopped. What arrived is stored; Resume asks only "
                         "for the rest.");
        } catch (const std::exception& error) {
            outcome = to_qstring(error.what());
        }
        {
            const std::lock_guard lock(shared->mutex);
            shared->complete = complete;
            shared->cancelled = cancelled;
            shared->outcome = outcome;
        }
        QMetaObject::invokeMethod(
            this,
            [this, run] {
                // After stop() ended this download, or once another began, there is nothing
                // to end.
                if (run == run_) {
                    end();
                }
            },
            Qt::QueuedConnection);
    });
    thread_->setObjectName(QStringLiteral("catalogue download"));
    thread_->start();
    emit running_changed(true);
    return true;
}

void CatalogueDownloader::cancel() { cancel_ = true; }

void CatalogueDownloader::stop() {
    cancel();
    end();
}

void CatalogueDownloader::end() {
    // The thread's queued call, or stop() before it: the first one ends the download.
    if (thread_ == nullptr) {
        return;
    }
    thread_->wait();
    delete thread_;
    thread_ = nullptr;
    bool complete = false;
    bool cancelled = false;
    QString outcome;
    {
        const std::lock_guard lock(shared_->mutex);
        complete = shared_->complete;
        cancelled = shared_->cancelled;
        outcome = shared_->outcome;
    }
    emit progress();
    emit running_changed(false);
    emit finished(complete, cancelled, outcome);
}

namespace {

QString stars_note_text() {
    return CatalogueDownloadWindow::tr(
               "The whole sky goes down to G = %1 at most and without spectra. Spectra are "
               "fetched for a region: those of its stars down to G = 15 or the limit, at most %2 "
               "of them, the brightest.")
        .arg(magnitude(whole_sky_faintest_limit), count(catalogue_download_most_spectra));
}

QString no_image_region_text() {
    return CatalogueDownloadWindow::tr(
        "The active image has neither a solution nor a position in its header.");
}

QString no_centre_text() {
    return CatalogueDownloadWindow::tr("Type the centre of the region: the right ascension in "
                                       "hours (05:35:17) or degrees, the declination in degrees.");
}

/// Where the catalogue is stored, with how much it takes there once that is known.
QString storage_text(const QString& where, const QString& bytes = QString()) {
    return bytes.isEmpty() ? CatalogueDownloadWindow::tr("Stored in %1.").arg(where)
                           : CatalogueDownloadWindow::tr(
                                 "Stored in %1: %2. The Gaia data stay on this computer for "
                                 "your own use and are not passed on (CC BY-NC 3.0 IGO).")
                                 .arg(where, bytes);
}

/// The plans of a download at their longest: a large region with everything to say, and the
/// whole sky.
QStringList longest_plan_texts() {
    CatalogueDownloadRequest region;
    region.centre = SkyPosition{359.99, -89.99};
    region.radius = 90.0;
    region.magnitude_limit = 21.0;
    region.spectra = true;
    CatalogueDownloadPlan plan;
    plan.tiles = 49152;
    plan.stored_tiles = 49151;
    plan.cached_tiles = 49151;
    plan.missing_tiles = 49151;
    plan.requests = 99999;
    plan.missing_stars = 1.8e9;
    plan.region_stars = 1.8e9;
    plan.missing_bytes = 999999999999;
    plan.spectra_through = 17.65;
    plan.spectra = catalogue_download_most_spectra;
    plan.missing_spectra = catalogue_download_most_spectra;
    plan.spectrum_requests = 9999;
    plan.spectra_bytes = 999999999;
    plan.spectra_estimated = true;
    plan.pause_seconds = 99.0 * 3600.0;
    CatalogueDownloadRequest sky = region;
    sky.whole_sky = true;
    sky.spectra = false;
    return {download_plan_text(region, plan), download_plan_text(sky, plan)};
}

/// The figures of a download at their longest, one of each step.
QStringList longest_progress_texts() {
    CatalogueProgress figures;
    figures.tiles_fetched = 49152;
    figures.tiles_to_fetch = 49152;
    figures.spectra_fetched = 99999;
    figures.spectra_to_fetch = 99999;
    figures.request = 99999;
    figures.requests = 99999;
    figures.requests_sent = 99999;
    figures.sources = 1999999999;
    figures.bytes = 999999999999;
    figures.elapsed = 99.0 * 3600.0;
    figures.remaining = 99.0 * 3600.0;
    QStringList texts;
    for (const auto step : {CatalogueProgress::Step::stored, CatalogueProgress::Step::stars,
                            CatalogueProgress::Step::spectra, CatalogueProgress::Step::answered}) {
        figures.step = step;
        texts << download_progress_text(figures);
    }
    return texts;
}

} // namespace

// --- The window ---------------------------------------------------------------------------------

CatalogueDownloadWindow::CatalogueDownloadWindow(CatalogueDownloader& downloader, QSettings& store,
                                                 QThreadPool& pool, Context context,
                                                 QWidget* parent)
    : QDialog(parent), downloader_(downloader), store_(store), pool_(pool),
      context_(std::move(context)) {
    setObjectName(QStringLiteral("catalogue_download_window"));
    setWindowTitle(tr("Download the Star Catalogue"));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->setSpacing(form_layout::section_spacing);

    auto* sky_box = new QGroupBox(tr("Sky"), this);
    whole_sky_ = new QRadioButton(tr("Whole sky"), sky_box);
    whole_sky_->setObjectName(QStringLiteral("catalogue_download_whole_sky"));
    region_ = new QRadioButton(tr("Region"), sky_box);
    region_->setObjectName(QStringLiteral("catalogue_download_region"));
    auto* choice = new QButtonGroup(this);
    choice->addButton(whole_sky_);
    choice->addButton(region_);
    ra_ = new QLineEdit(sky_box);
    ra_->setObjectName(QStringLiteral("catalogue_download_ra"));
    ra_->setToolTip(tr("Hours, minutes and seconds (05:35:17), or degrees (83.82)"));
    dec_ = new QLineEdit(sky_box);
    dec_->setObjectName(QStringLiteral("catalogue_download_dec"));
    dec_->setToolTip(tr("Degrees, minutes and seconds (-05:23:28), or degrees (-5.39)"));
    radius_ = new DecimalSpinBox(sky_box);
    radius_->setObjectName(QStringLiteral("catalogue_download_radius"));
    radius_->setDecimals(1);
    radius_->setRange(0.1, 90.0);
    radius_->setSingleStep(0.5);
    radius_->setSuffix(QStringLiteral("°"));
    from_image_ = new QPushButton(tr("From Image"), sky_box);
    from_image_->setObjectName(QStringLiteral("catalogue_download_from_image"));
    connect(from_image_, &QPushButton::clicked, this, &CatalogueDownloadWindow::use_image);
    image_source_ = sentence(
        sky_box, QStringLiteral("catalogue_download_image_source"), 1,
        {no_image_region_text(),
         tr("The region of %1.")
             .arg(tr("the header of %1 (%2)")
                      .arg(QString(24, QLatin1Char('x')), QStringLiteral("OBJCTRA/OBJCTDEC")))});
    auto* centre_row = new QHBoxLayout;
    form_layout::set_row(*centre_row);
    centre_row->addWidget(new QLabel(tr("RA"), sky_box));
    centre_row->addWidget(ra_, 1);
    centre_row->addWidget(new QLabel(tr("Dec"), sky_box));
    centre_row->addWidget(dec_, 1);
    centre_row->addWidget(from_image_);
    auto* sky_layout = new QFormLayout(sky_box);
    form_layout::set_form(*sky_layout);
    sky_layout->addRow(whole_sky_);
    sky_layout->addRow(region_);
    sky_layout->addRow(tr("Centre:"), centre_row);
    sky_layout->addRow(tr("Radius:"), radius_);
    sky_layout->addRow(image_source_);
    layout->addWidget(sky_box);

    auto* stars_box = new QGroupBox(tr("Stars"), this);
    limit_ = new DecimalSpinBox(stars_box);
    limit_->setObjectName(QStringLiteral("catalogue_download_limit"));
    limit_->setDecimals(1);
    limit_->setRange(3.0, 21.0);
    limit_->setSingleStep(0.5);
    limit_->setPrefix(QStringLiteral("G = "));
    spectra_ = new QCheckBox(tr("With spectra (for the colour calibration)"), stars_box);
    spectra_->setObjectName(QStringLiteral("catalogue_download_spectra"));
    auto* stars_layout = new QFormLayout(stars_box);
    form_layout::set_form(*stars_layout);
    stars_layout->addRow(tr("Down to:"), limit_);
    stars_layout->addRow(spectra_);
    auto* stars_note = sentence(stars_box, QStringLiteral("catalogue_download_note"));
    stars_note->setText(stars_note_text());
    stars_note->set_possible_texts({stars_note->text()});
    stars_layout->addRow(stars_note);
    layout->addWidget(stars_box);

    plan_label_ = sentence(this, QStringLiteral("catalogue_download_plan"), 2,
                           longest_plan_texts() << no_centre_text());
    layout->addWidget(plan_label_);
    consent_label_ = sentence(this, QStringLiteral("catalogue_download_consent"), 2,
                              {consent_text(OnlineCatalogueAccess::never),
                               consent_text(OnlineCatalogueAccess::ask),
                               consent_text(OnlineCatalogueAccess::allowed)});
    layout->addWidget(consent_label_);

    auto* storage_row = new QHBoxLayout;
    form_layout::set_row(*storage_row);
    storage_label_ =
        sentence(this, QStringLiteral("catalogue_download_storage"), 2,
                 {storage_text(QDir::toNativeSeparators(folder()), byte_text(999999999999))});
    remove_ = new QPushButton(tr("Remove..."), this);
    remove_->setObjectName(QStringLiteral("catalogue_download_remove"));
    connect(remove_, &QPushButton::clicked, this, &CatalogueDownloadWindow::remove_downloaded);
    storage_row->addWidget(storage_label_, 1);
    storage_row->addWidget(remove_, 0, Qt::AlignTop);
    layout->addLayout(storage_row);

    bar_ = new QProgressBar(this);
    bar_->setObjectName(QStringLiteral("catalogue_download_progress"));
    bar_->setTextVisible(false);
    layout->addWidget(bar_);
    progress_label_ =
        sentence(this, QStringLiteral("catalogue_download_figures"), 1, longest_progress_texts());
    layout->addWidget(progress_label_);
    outcome_label_ = sentence(this, QStringLiteral("catalogue_download_outcome"), 2);
    layout->addWidget(outcome_label_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    start_ = buttons->addButton(tr("Start"), QDialogButtonBox::ActionRole);
    start_->setObjectName(QStringLiteral("catalogue_download_start"));
    cancel_ = buttons->addButton(tr("Cancel Download"), QDialogButtonBox::ActionRole);
    cancel_->setObjectName(QStringLiteral("catalogue_download_cancel"));
    connect(start_, &QPushButton::clicked, this, &CatalogueDownloadWindow::start);
    connect(cancel_, &QPushButton::clicked, &downloader_, &CatalogueDownloader::cancel);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    // Wide enough for the sentences to stay a few lines each.
    setMinimumWidth(fontMetrics().averageCharWidth() * 76);

    plan_timer_ = new QTimer(this);
    plan_timer_->setSingleShot(true);
    plan_timer_->setInterval(150);
    connect(plan_timer_, &QTimer::timeout, this, &CatalogueDownloadWindow::make_plan);

    if (downloader_.running()) {
        show_request(downloader_.request());
    } else if (store_.contains(limit_key)) {
        show_request(stored_download_request(store_));
    } else {
        CatalogueDownloadRequest first;
        first.radius = default_radius;
        first.magnitude_limit = default_limit;
        show_request(first);
        if (context_.image_region && context_.image_region()) {
            use_image();
        }
    }

    connect(whole_sky_, &QRadioButton::toggled, this, &CatalogueDownloadWindow::schedule_plan);
    connect(ra_, &QLineEdit::textEdited, this, &CatalogueDownloadWindow::schedule_plan);
    connect(dec_, &QLineEdit::textEdited, this, &CatalogueDownloadWindow::schedule_plan);
    connect(radius_, &QDoubleSpinBox::valueChanged, this, &CatalogueDownloadWindow::schedule_plan);
    connect(limit_, &QDoubleSpinBox::valueChanged, this, &CatalogueDownloadWindow::schedule_plan);
    connect(spectra_, &QCheckBox::toggled, this, &CatalogueDownloadWindow::schedule_plan);
    connect(&downloader_, &CatalogueDownloader::progress, this,
            &CatalogueDownloadWindow::show_progress);
    connect(&downloader_, &CatalogueDownloader::running_changed, this,
            &CatalogueDownloadWindow::update_state);
    connect(&downloader_, &CatalogueDownloader::finished, this,
            &CatalogueDownloadWindow::downloaded);
    show_progress();
    make_plan();
}

bool CatalogueDownloadWindow::event(QEvent* event) {
    const bool handled = QDialog::event(event);
    if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show ||
        event->type() == QEvent::Resize) {
        // The sentences wrap, so the height the rows need depends on the width; a dialog does
        // not follow that by itself and would squeeze the rows into each other.
        const int needed = layout()->totalHeightForWidth(width());
        if (needed > height()) {
            resize(width(), needed);
        }
    }
    return handled;
}

std::optional<CatalogueDownloadRequest> CatalogueDownloadWindow::request() const {
    CatalogueDownloadRequest request;
    request.whole_sky = whole_sky_->isChecked();
    request.magnitude_limit = limit_->value();
    if (!request.whole_sky) {
        const auto centre = parse_sky_position(ra_->text(), dec_->text());
        if (!centre) {
            return std::nullopt;
        }
        request.centre = *centre;
        request.radius = radius_->value();
        request.spectra = spectra_->isChecked();
    } else {
        request.magnitude_limit = std::min(request.magnitude_limit, whole_sky_faintest_limit);
    }
    return request;
}

void CatalogueDownloadWindow::show_request(const CatalogueDownloadRequest& request) {
    const QSignalBlocker block_whole(whole_sky_);
    const QSignalBlocker block_limit(limit_);
    const QSignalBlocker block_radius(radius_);
    const QSignalBlocker block_spectra(spectra_);
    (request.whole_sky ? whole_sky_ : region_)->setChecked(true);
    ra_->setText(right_ascension_text(request.centre.ra, 1));
    dec_->setText(declination_text(request.centre.dec, 0));
    radius_->setValue(request.radius);
    limit_->setMaximum(request.whole_sky ? whole_sky_faintest_limit : 21.0);
    limit_->setValue(request.magnitude_limit);
    spectra_->setChecked(request.spectra);
    schedule_plan();
}

void CatalogueDownloadWindow::use_image() {
    const std::optional<ImageRegion> found =
        context_.image_region ? context_.image_region() : std::nullopt;
    if (!found) {
        image_source_->setText(no_image_region_text());
        return;
    }
    CatalogueDownloadRequest request = this->request().value_or(CatalogueDownloadRequest{});
    request.whole_sky = false;
    request.centre = found->centre;
    request.radius = found->radius;
    request.magnitude_limit = limit_->value();
    request.spectra = spectra_->isChecked();
    show_request(request);
    image_source_->setText(tr("The region of %1.").arg(found->source));
}

QString CatalogueDownloadWindow::folder() const {
    if (downloader_.running()) {
        return downloader_.folder();
    }
    return effective_local_folder(context_.choice ? context_.choice() : CatalogueChoice{});
}

void CatalogueDownloadWindow::refresh() {
    const bool image = context_.image_region && context_.image_region().has_value();
    from_image_->setEnabled(image && !downloader_.running());
    schedule_plan();
}

void CatalogueDownloadWindow::schedule_plan() {
    plan_ready_ = false;
    ++plan_generation_;
    plan_timer_->start();
    update_state();
}

void CatalogueDownloadWindow::make_plan() {
    plan_timer_->stop();
    plan_ready_ = false;
    const std::uint64_t generation = ++plan_generation_;
    const std::optional<CatalogueDownloadRequest> request = this->request();
    if (!request) {
        plan_.reset();
        plan_ready_ = true;
        plan_label_->setText(no_centre_text());
        update_state();
        return;
    }
    const std::filesystem::path folder = to_path(this->folder());
    const std::filesystem::path cache = to_path(downloader_.cache_folder());
    run_in_background<CatalogueDownloadPlan>(
        pool_, this,
        [folder, cache, wanted = *request](const std::function<void(double)>& /*progress*/) {
            return plan_catalogue_download(folder, wanted, cache);
        },
        [this, generation, wanted = *request](Outcome<CatalogueDownloadPlan> outcome) {
            if (generation != plan_generation_) {
                return;
            }
            plan_ready_ = true;
            if (const auto* plan = std::get_if<CatalogueDownloadPlan>(&outcome)) {
                plan_ = *plan;
                plan_label_->setText(download_plan_text(wanted, *plan));
            } else {
                plan_.reset();
                plan_label_->setText(std::get<Failure>(outcome).message);
            }
            update_state();
        });
    update_state();
}

void CatalogueDownloadWindow::update_state() {
    const bool running = downloader_.running();
    const CatalogueChoice choice = context_.choice ? context_.choice() : CatalogueChoice{};
    const bool region = region_->isChecked();
    for (QWidget* widget : std::initializer_list<QWidget*>{whole_sky_, region_, limit_}) {
        widget->setEnabled(!running);
    }
    for (QWidget* widget : std::initializer_list<QWidget*>{ra_, dec_, radius_}) {
        widget->setEnabled(!running && region);
    }
    from_image_->setEnabled(!running && region && context_.image_region &&
                            context_.image_region().has_value());
    spectra_->setEnabled(!running && region);
    {
        const QSignalBlocker block(limit_);
        limit_->setMaximum(region ? 21.0 : whole_sky_faintest_limit);
    }

    consent_label_->setText(consent_text(choice.online));

    const QString where = QDir::toNativeSeparators(folder());
    std::uint64_t bytes = 0;
    if (plan_ready_ && plan_) {
        bytes = plan_->folder_bytes;
        storage_label_->setText(storage_text(where, byte_text(bytes)));
    } else if (storage_label_->text().isEmpty()) {
        storage_label_->setText(storage_text(where));
    }
    remove_->setEnabled(!running && plan_ready_ && plan_ && bytes > 0);

    const bool to_do = plan_ready_ && plan_ &&
                       (plan_->missing_tiles > 0 || plan_->cached_tiles > 0 ||
                        plan_->missing_spectra > 0 || plan_->spectra_estimated);
    const bool partly = plan_ && (plan_->stored_tiles > 0 || plan_->stored_spectra > 0);
    start_->setText(to_do && partly ? tr("Resume") : tr("Start"));
    start_->setEnabled(!running && to_do && choice.online != OnlineCatalogueAccess::never);
    cancel_->setEnabled(running);
}

void CatalogueDownloadWindow::show_progress() {
    if (!downloader_.running()) {
        return;
    }
    const CatalogueProgress figures = downloader_.figures();
    const ProgressPosition position = download_progress_position(figures);
    bar_->setRange(0, position.maximum);
    bar_->setValue(position.value);
    progress_label_->setText(download_progress_text(figures));
    const QString message = downloader_.message();
    if (!message.isEmpty()) {
        outcome_label_->setText(message);
    }
}

void CatalogueDownloadWindow::downloaded(bool complete, bool cancelled, const QString& message) {
    const CatalogueProgress figures = downloader_.figures();
    if (complete) {
        bar_->setRange(0, 1);
        bar_->setValue(1);
    } else {
        const ProgressPosition position = download_progress_position(figures);
        bar_->setRange(0, std::max(1, position.maximum));
        bar_->setValue(position.value);
    }
    progress_label_->setText(download_progress_text(figures));
    outcome_label_->setText(message);
    static_cast<void>(cancelled);
    schedule_plan();
}

void CatalogueDownloadWindow::start() {
    const std::optional<CatalogueDownloadRequest> wanted = request();
    const CatalogueChoice choice = context_.choice ? context_.choice() : CatalogueChoice{};
    if (!wanted || choice.online == OnlineCatalogueAccess::never || downloader_.running()) {
        return;
    }
    store_download_request(store_, *wanted);
    outcome_label_->clear();
    progress_label_->clear();
    bar_->setRange(0, 0);
    downloader_.set_bulk_ask_above(choice.bulk_ask_above);
    if (downloader_.start(effective_local_folder(choice), *wanted)) {
        update_state();
    }
}

void CatalogueDownloadWindow::remove_downloaded() {
    if (downloader_.running()) {
        return;
    }
    const QString target = folder();
    const std::uint64_t bytes = plan_ ? plan_->folder_bytes : 0;
    QMessageBox box(this);
    box.setObjectName(QStringLiteral("catalogue_download_remove_question"));
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Remove the Downloaded Catalogue?"));
    box.setText(tr("Delete the stars and spectra stored in %1 (%2)? Plate solving and colour "
                   "calibration then need the online services for them again, and a download "
                   "fetches them anew.")
                    .arg(QDir::toNativeSeparators(target), byte_text(bytes)));
    QPushButton* remove = box.addButton(tr("Remove"), QMessageBox::DestructiveRole);
    remove->setObjectName(QStringLiteral("catalogue_download_remove_confirm"));
    QPushButton* keep = box.addButton(QMessageBox::Cancel);
    keep->setObjectName(QStringLiteral("catalogue_download_remove_cancel"));
    box.setDefaultButton(keep);
    box.exec();
    if (box.clickedButton() != remove) {
        return;
    }
    try {
        clear_catalogue(to_path(target));
        outcome_label_->setText(tr("The downloaded catalogue was removed."));
    } catch (const std::exception& error) {
        outcome_label_->setText(
            tr("The catalogue could not be removed: %1").arg(to_qstring(error.what())));
    }
    progress_label_->clear();
    bar_->reset();
    schedule_plan();
}

} // namespace starbench::app
