// SPDX-License-Identifier: GPL-3.0-or-later

// Downloading the star catalogue in the program (catalogue_download.h): the texts of the plan and
// of the progress, the region of an image, the window (its plan before anything is sent, Start,
// the progress, Cancel and Resume, also in a new window after a restart, Remove with its
// question, and what it does under each setting of the online queries), the window opened from
// Edit > Settings, closing the program while a download runs, and the plate solver and the colour
// calibration on a downloaded region with online queries off. The archive is the fake one of the
// engine tests (catalogue_test_support.h); the pauses between requests are the test's own, which
// do not wait, or wait for the test to let them go.

// Before any header of Qt, whose keyword signals would break a function of that name that these
// headers reach.
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/spectral_curves.h>

#include "app_test_support.h"
#include "catalogue_download.h"
#include "catalogue_settings.h"
#include "catalogue_settings_panel.h"
#include "catalogue_test_support.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "plate_solve.h"
#include "plate_test_support.h"
#include "process_window.h"
#include "settings_dialog.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/plate_solver.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

using starbench::CatalogueDownloadRequest;
using starbench::SkyPosition;
using starbench::app::CatalogueChoice;
using starbench::app::CatalogueDownloader;
using starbench::app::CatalogueDownloadWindow;
using starbench::app::OnlineCatalogueAccess;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::FakeArchive;

namespace {

constexpr SkyPosition orion{83.8, -5.4};

QString text_of(const std::filesystem::path& path) {
    const std::u8string bytes = path.generic_u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(bytes.data()),
                             static_cast<qsizetype>(bytes.size()));
}

template <typename Widget> Widget* child(const QObject& parent, const QString& name) {
    auto* widget = parent.findChild<Widget*>(name);
    REQUIRE(widget != nullptr);
    return widget;
}

/// Stars all over the sky and a dense patch around Orion.
std::shared_ptr<FakeArchive> archive() {
    auto sky = starbench::test::random_sky(2000, 41);
    const auto patch = starbench::test::random_cone(orion, 2.5, 3000, 42, 1'000'000);
    sky.insert(sky.end(), patch.begin(), patch.end());
    return std::make_shared<FakeArchive>(sky);
}

CatalogueDownloadRequest orion_region(double limit) {
    CatalogueDownloadRequest request;
    request.centre = orion;
    request.radius = 1.0;
    request.magnitude_limit = limit;
    return request;
}

/// Near the galactic centre, where the sky is densest.
constexpr SkyPosition galactic_centre{266.4, -28.9};

/// A region near the galactic centre down to G = 16: many requests of a few sky tiles each.
CatalogueDownloadRequest dense_region() {
    CatalogueDownloadRequest request;
    request.centre = galactic_centre;
    request.radius = 3.0;
    request.magnitude_limit = 16.0;
    return request;
}

/// Clicks the button of the given name in the next message box of the given name.
class Answerer {
  public:
    Answerer(QString box_name, QString button, std::function<void()> before = {})
        : box_(std::move(box_name)), button_(std::move(button)), before_(std::move(before)) {
        timer_.setInterval(5);
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (box == nullptr || box->objectName() != box_) {
                return;
            }
            text = box->text();
            if (before_) {
                before_();
            }
            timer_.stop();
            child<QPushButton>(*box, button_)->click();
        });
        timer_.start();
    }

    QString text;

  private:
    QString box_;
    QString button_;
    std::function<void()> before_;
    QTimer timer_;
};

/// A download window over a downloader with the fake archive, a local folder and a cache of the
/// test, and the given setting of the online queries.
struct WindowFixture {
    explicit WindowFixture(const char* name,
                           OnlineCatalogueAccess online = OnlineCatalogueAccess::allowed)
        : directory(starbench::test::fresh_directory(std::string("app_download_") + name)),
          settings(QStringLiteral("download-") + QString::fromLatin1(name)), fake(archive()) {
        choice.online = online;
        choice.local_folder = text_of(directory / "downloaded");
        starbench::app::store_catalogue_choice(settings.store, choice);
        make_window();
    }

    void make_window() {
        window.reset();
        downloader = std::make_unique<CatalogueDownloader>(text_of(directory / "cache"),
                                                           [this] { return fake; });
        // The pauses from the third on wait until the test opens them.
        downloader->set_wait([this](std::chrono::milliseconds) {
            const int pause = ++pauses;
            while (pause >= 3 && !open) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        CatalogueDownloadWindow::Context context;
        context.choice = [this] { return starbench::app::stored_catalogue_choice(settings.store); };
        context.image_region = [this] { return image; };
        window = std::make_unique<CatalogueDownloadWindow>(*downloader, settings.store, pool,
                                                           std::move(context));
    }

    [[nodiscard]] std::filesystem::path folder() const { return directory / "downloaded"; }

    /// Waits for the plan of what the window shows.
    void planned() const {
        REQUIRE(wait_until([&] { return window->plan_ready(); }));
    }

    /// Shows a region around Orion down to the limit and waits for its plan.
    void show_orion(double limit) {
        window->show_request(orion_region(limit));
        window->make_plan();
        planned();
    }

    std::filesystem::path directory;
    TestSettings settings;
    QThreadPool pool;
    std::shared_ptr<FakeArchive> fake;
    CatalogueChoice choice;
    std::atomic<int> pauses{0};
    std::atomic<bool> open{true};
    std::optional<starbench::app::ImageRegion> image;
    std::unique_ptr<CatalogueDownloader> downloader;
    std::unique_ptr<CatalogueDownloadWindow> window;
};

} // namespace

TEST_CASE("catalogue download: the folder is where the command line and Python look",
          "[app][catalogue][download]") {
    const QString organisation = QCoreApplication::organizationName();
    const QString application = QCoreApplication::applicationName();
    // The names of the program (main.cpp).
    QCoreApplication::setOrganizationName(QStringLiteral("Starbench"));
    QCoreApplication::setApplicationName(QStringLiteral("Starbench"));
    const QString folder = starbench::app::catalogue_download_folder();
    const QString engine = text_of(starbench::standard_local_catalogue_folder());
    QCoreApplication::setOrganizationName(organisation);
    QCoreApplication::setApplicationName(application);
    CHECK(QDir::cleanPath(folder) == QDir::cleanPath(engine));
    CHECK(QDir::cleanPath(folder) != QDir::cleanPath(starbench::app::catalogue_cache_folder()));
    // Without a folder of its own, the local catalogue is the downloaded one.
    CHECK(starbench::app::effective_local_folder(CatalogueChoice{}) ==
          starbench::app::catalogue_download_folder());
    CatalogueChoice chosen;
    chosen.local_folder = QStringLiteral("/data/stars");
    CHECK(starbench::app::effective_local_folder(chosen) == QStringLiteral("/data/stars"));
}

TEST_CASE("catalogue download: the texts of the plan and of the progress",
          "[app][catalogue][download]") {
    using starbench::app::rough_count_text;
    CHECK(rough_count_text(612.4) == QStringLiteral("612"));
    CHECK(rough_count_text(33'456.0) == QStringLiteral("33000"));
    CHECK(rough_count_text(2'511'886.0) == QStringLiteral("2.5 million"));
    CHECK(rough_count_text(63'095'734.0) == QStringLiteral("63 million"));

    const auto folder = starbench::test::fresh_directory("app_download_texts");
    CatalogueDownloadRequest sky;
    sky.whole_sky = true;
    sky.magnitude_limit = 12.0;
    const auto plan = starbench::plan_catalogue_download(folder, sky);
    CHECK(starbench::app::download_plan_text(sky, plan) ==
          QStringLiteral("About 2.5 million stars down to G = 12 in the whole sky (49152 sky "
                         "tiles). 49152 sky tile(s) to fetch in at least 63 request(s), about "
                         "2.5 million stars, about 133.8 MB. The pauses of a second between the "
                         "requests take 1 min 02 s; the time the archive takes to answer adds to "
                         "that."));

    starbench::CatalogueProgress figures;
    figures.step = starbench::CatalogueProgress::Step::stars;
    figures.tiles_to_fetch = 49152;
    figures.tiles_fetched = 120;
    figures.request = 12;
    figures.requests = 3072;
    figures.sources = 45210;
    figures.bytes = 3'400'000;
    figures.elapsed = 12.2;
    CHECK(starbench::app::download_progress_text(figures) ==
          QStringLiteral("Sky tiles 120 of 49152 (request 12 of 3072), 45210 stars, 3.40 MB "
                         "received; 12 s so far."));
    figures.remaining = 3.0 * 3600.0 + 25.0 * 60.0;
    CHECK(starbench::app::download_progress_text(figures).endsWith(
        QStringLiteral("; 12 s so far, about 3 h 25 min left.")));
    const auto position = starbench::app::download_progress_position(figures);
    CHECK(position.value == 120);
    CHECK(position.maximum == 49152);
}

TEST_CASE("catalogue download: the region of an image", "[app][catalogue][download]") {
    starbench::ImageMetadata metadata;
    CHECK_FALSE(starbench::app::image_region(metadata, 640, 480, QStringLiteral("x")));
    // A position and a scale in the header: the field and the plate solver's 2 degrees.
    metadata.keywords = {{"OBJCTRA", std::string("10 00 20"), ""},
                         {"OBJCTDEC", std::string("+30 05 00"), ""},
                         {"FOCALLEN", 400.0, ""},
                         {"XPIXSZ", 4.0, ""}};
    const auto header = starbench::app::image_region(metadata, 640, 480, QStringLiteral("M"));
    REQUIRE(header);
    CHECK(header->centre.ra == Catch::Approx(150.0833).margin(1e-3));
    CHECK(header->centre.dec == Catch::Approx(30.0833).margin(1e-3));
    CHECK(header->radius == Catch::Approx(2.3));
    CHECK(header->source == QStringLiteral("the header of M (OBJCTRA/OBJCTDEC)"));
    // A solution: its field and a quarter of a degree.
    starbench::write_world_coordinates(metadata, starbench::WorldCoordinates::from_pointing(
                                                     {150.0, 30.0}, 640, 480, 2.0, 0.0, false));
    const auto solved = starbench::app::image_region(metadata, 640, 480, QStringLiteral("M"));
    REQUIRE(solved);
    CHECK(solved->centre.ra == Catch::Approx(150.0).margin(1e-6));
    CHECK(solved->radius == Catch::Approx(0.5));
    CHECK(solved->source == QStringLiteral("the solution of M"));
}

TEST_CASE("catalogue download: the window plans, downloads, stops and resumes",
          "[app][catalogue][download]") {
    WindowFixture fixture("window");
    CatalogueDownloadWindow& window = *fixture.window;
    // Near the galactic centre down to G = 16, a request covers a few sky tiles only.
    window.show_request(dense_region());
    window.make_plan();
    fixture.planned();
    REQUIRE(window.plan());
    const std::size_t total = window.plan()->tiles;
    const std::size_t requests = window.plan()->requests;
    REQUIRE(requests >= 8);
    REQUIRE(requests < total);
    CHECK(window.plan_label()->text().contains(
        QStringLiteral("%1 sky tile(s) to fetch in at least %2 request(s)")
            .arg(total)
            .arg(requests)));
    CHECK(window.storage_label()->text().startsWith(
        QStringLiteral("Stored in %1: 0 byte(s).")
            .arg(QDir::toNativeSeparators(text_of(fixture.folder())))));
    CHECK(window.storage_label()->text().contains(QStringLiteral("CC BY-NC 3.0 IGO")));
    CHECK_FALSE(window.remove_button()->isEnabled());
    CHECK(window.start_button()->text() == QStringLiteral("Start"));
    CHECK(window.start_button()->isEnabled());
    CHECK_FALSE(window.cancel_button()->isEnabled());
    CHECK(fixture.fake->requests() == 0);

    // Start; stopped during the pause after the third answer, which waits for the test.
    fixture.open = false;
    window.start_button()->click();
    REQUIRE(fixture.downloader->running());
    CHECK_FALSE(window.start_button()->isEnabled());
    CHECK(window.cancel_button()->isEnabled());
    REQUIRE(wait_until([&] { return fixture.pauses >= 3; }));
    // The tiles of the first three requests.
    const std::size_t first = fixture.fake->requested_tiles().size();
    REQUIRE(first > 3);
    REQUIRE(wait_until([&] { return window.progress_bar()->value() == static_cast<int>(first); }));
    CHECK(window.progress_bar()->maximum() == static_cast<int>(total));
    CHECK(window.progress_label()->text().startsWith(
        QStringLiteral("Sky tiles %1 of %2 (request 3 of %3)")
            .arg(first)
            .arg(total)
            .arg(requests)));
    window.cancel_button()->click();
    fixture.open = true;
    REQUIRE(wait_until([&] { return !fixture.downloader->running(); }));
    CHECK(child<QLabel>(window, QStringLiteral("catalogue_download_outcome"))
              ->text()
              .startsWith(QStringLiteral("The download was stopped.")));
    CHECK(starbench::describe_catalogue(fixture.folder()).tiles == first);
    CHECK(fixture.fake->requests() == 3);
    // The download asked for is kept.
    const CatalogueDownloadRequest stored =
        starbench::app::stored_download_request(fixture.settings.store);
    CHECK_FALSE(stored.whole_sky);
    CHECK(stored.centre.ra == Catch::Approx(galactic_centre.ra).margin(1e-3));
    CHECK(stored.magnitude_limit == 16.0);
    fixture.planned();
    CHECK(window.plan()->stored_tiles == first);
    CHECK(window.plan()->requests == requests - 3);
    CHECK(window.start_button()->text() == QStringLiteral("Resume"));

    // After a restart, a new window shows the same download, and Resume asks for the rest.
    fixture.make_window();
    CatalogueDownloadWindow& again = *fixture.window;
    fixture.planned();
    REQUIRE(again.request());
    CHECK(again.request()->centre.dec == Catch::Approx(galactic_centre.dec).margin(1e-3));
    CHECK(again.request()->magnitude_limit == 16.0);
    CHECK(again.start_button()->text() == QStringLiteral("Resume"));
    fixture.fake->reset_counts();
    again.start_button()->click();
    REQUIRE(wait_until([&] { return !fixture.downloader->running(); }));
    CHECK(fixture.fake->requests() == requests - 3);
    CHECK(child<QLabel>(again, QStringLiteral("catalogue_download_outcome"))
              ->text()
              .startsWith(QStringLiteral("The download is complete: %1 sky tile(s) down to G "
                                         "= "
                                         "16 (%2 fetched, 0 copied from the cache, %3 stored "
                                         "before).")
                              .arg(total)
                              .arg(total - first)
                              .arg(first)));
    CHECK(again.progress_bar()->value() == again.progress_bar()->maximum());
    fixture.planned();
    CHECK(again.plan_label()->text().contains(QStringLiteral("All of them are stored already.")));
    CHECK_FALSE(again.start_button()->isEnabled());

    // Remove asks first; Cancel keeps the stars, Remove deletes them.
    REQUIRE(again.remove_button()->isEnabled());
    const std::uint64_t size = starbench::catalogue_size(fixture.folder());
    REQUIRE(size > 0);
    {
        Answerer keep(QStringLiteral("catalogue_download_remove_question"),
                      QStringLiteral("catalogue_download_remove_cancel"));
        again.remove_button()->click();
        CHECK(keep.text.contains(QDir::toNativeSeparators(text_of(fixture.folder()))));
    }
    CHECK(starbench::catalogue_size(fixture.folder()) == size);
    {
        Answerer remove(QStringLiteral("catalogue_download_remove_question"),
                        QStringLiteral("catalogue_download_remove_confirm"));
        again.remove_button()->click();
    }
    CHECK(starbench::catalogue_size(fixture.folder()) == 0);
    fixture.planned();
    CHECK(again.start_button()->text() == QStringLiteral("Start"));
    CHECK_FALSE(again.remove_button()->isEnabled());
}

TEST_CASE("catalogue download: the window under each setting of the online queries",
          "[app][catalogue][download]") {
    const auto check_notice = [](const QString& text) {
        CHECK(text.contains(QStringLiteral("gea.esac.esa.int")));
        CHECK(text.contains(QStringLiteral("cdn.gea.esac.esa.int")));
        CHECK(text.contains(QStringLiteral("VizieR at the CDS or its mirrors")));
        CHECK(text.contains(QStringLiteral("individual Gaia source IDs")));
        CHECK(text.contains(QStringLiteral("IP address")));
        CHECK(text.contains(QStringLiteral("Images and local file names stay on your computer")));
    };
    SECTION("never: nothing is sent, and the window says why") {
        WindowFixture fixture("never", OnlineCatalogueAccess::never);
        fixture.show_orion(12.0);
        CHECK(fixture.window->plan()->missing_tiles > 0);
        CHECK_FALSE(fixture.window->start_button()->isEnabled());
        CHECK(fixture.window->consent_label()->text().contains(
            QStringLiteral("Online queries are set to Never")));
        fixture.window->start();
        CHECK_FALSE(fixture.downloader->running());
        CHECK(fixture.fake->requests() == 0);
    }
    SECTION("ask the first time: Start is the permission for this download") {
        WindowFixture fixture("ask", OnlineCatalogueAccess::ask);
        fixture.show_orion(12.0);
        const QString notice = fixture.window->consent_label()->text();
        check_notice(notice);
        CHECK(notice.contains(QStringLiteral("Start gives permission for this download only")));
        REQUIRE(fixture.window->start_button()->isEnabled());
        fixture.window->start_button()->click();
        REQUIRE(wait_until([&] { return !fixture.downloader->running(); }));
        CHECK(fixture.fake->requests() > 0);
        CHECK(starbench::describe_catalogue(fixture.folder()).faintest_common == 12.0);
        // The setting stays.
        CHECK(starbench::app::stored_catalogue_choice(fixture.settings.store).online ==
              OnlineCatalogueAccess::ask);
    }
    SECTION("allowed") {
        WindowFixture fixture("allowed", OnlineCatalogueAccess::allowed);
        fixture.show_orion(12.0);
        // The window is as high as its wrapped sentences need, also when made narrower.
        fixture.window->show();
        QCoreApplication::processEvents();
        CHECK(fixture.window->height() >=
              fixture.window->layout()->totalHeightForWidth(fixture.window->width()));
        fixture.window->resize(fixture.window->minimumWidth(), 100);
        QCoreApplication::processEvents();
        CHECK(fixture.window->height() >=
              fixture.window->layout()->totalHeightForWidth(fixture.window->width()));
        const QString notice = fixture.window->consent_label()->text();
        check_notice(notice);
        CHECK(notice.contains(QStringLiteral("one request at a time")));
        CHECK_FALSE(notice.contains(QStringLiteral("Start gives permission")));
        CHECK(fixture.window->start_button()->isEnabled());
    }
}

TEST_CASE("catalogue download: the whole sky without spectra; a region with them",
          "[app][catalogue][download]") {
    WindowFixture fixture("spectra");
    CatalogueDownloadWindow& window = *fixture.window;
    auto* whole_sky = child<QRadioButton>(window, QStringLiteral("catalogue_download_whole_sky"));
    auto* spectra = child<QCheckBox>(window, QStringLiteral("catalogue_download_spectra"));
    auto* limit = child<QDoubleSpinBox>(window, QStringLiteral("catalogue_download_limit"));
    auto* ra = child<QLineEdit>(window, QStringLiteral("catalogue_download_ra"));

    whole_sky->setChecked(true);
    window.make_plan();
    fixture.planned();
    CHECK_FALSE(spectra->isEnabled());
    CHECK_FALSE(ra->isEnabled());
    CHECK(limit->maximum() == starbench::whole_sky_faintest_limit);
    CHECK(window.plan_label()->text().contains(QStringLiteral("in the whole sky (49152 sky "
                                                              "tiles)")));

    // A region typed in, with spectra.
    child<QRadioButton>(window, QStringLiteral("catalogue_download_region"))->setChecked(true);
    ra->setText(QStringLiteral("05:35:12"));
    child<QLineEdit>(window, QStringLiteral("catalogue_download_dec"))
        ->setText(QStringLiteral("-05:24"));
    child<QDoubleSpinBox>(window, QStringLiteral("catalogue_download_radius"))->setValue(1.0);
    limit->setValue(14.0);
    CHECK(spectra->isEnabled());
    spectra->setChecked(true);
    window.make_plan();
    fixture.planned();
    CHECK(window.plan_label()->text().contains(QStringLiteral("Spectra: about ")));
    window.start_button()->click();
    REQUIRE(wait_until([&] { return !fixture.downloader->running(); }));
    CHECK(fixture.fake->spectrum_requests() > 0);
    const auto coverage = starbench::describe_catalogue(fixture.folder());
    CHECK(coverage.spectra > 0);
    fixture.planned();
    CHECK(window.plan_label()->text().contains(QStringLiteral(", all stored already.")));

    // Typed coordinates that are not a position: no plan, no Start.
    ra->setText(QStringLiteral("north"));
    window.make_plan();
    fixture.planned();
    CHECK(window.plan_label()->text().startsWith(QStringLiteral("Type the centre")));
    CHECK_FALSE(window.start_button()->isEnabled());
}

TEST_CASE("catalogue download: the region from the active image", "[app][catalogue][download]") {
    WindowFixture fixture("image");
    fixture.image = starbench::app::ImageRegion{{150.0, 30.0},
                                                2.4,
                                                QStringLiteral("the header "
                                                               "of M")};
    fixture.window->refresh();
    auto* from_image =
        child<QPushButton>(*fixture.window, QStringLiteral("catalogue_download_from_image"));
    REQUIRE(from_image->isEnabled());
    from_image->click();
    REQUIRE(fixture.window->request());
    CHECK(fixture.window->request()->centre.ra == Catch::Approx(150.0).margin(1e-3));
    CHECK(fixture.window->request()->radius == Catch::Approx(2.4));
    CHECK(
        child<QLabel>(*fixture.window, QStringLiteral("catalogue_download_image_source"))->text() ==
        QStringLiteral("The region of the header of M."));
    fixture.image.reset();
    fixture.window->refresh();
    CHECK_FALSE(from_image->isEnabled());
}

TEST_CASE("catalogue download: opened from Edit > Settings, and closing the program",
          "[app][catalogue][download]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("download-main-window"));
    const auto directory = starbench::test::fresh_directory("app_download_main_window");
    CatalogueChoice choice;
    choice.online = OnlineCatalogueAccess::allowed;
    choice.local_folder = text_of(directory / "downloaded");
    starbench::app::store_catalogue_choice(settings.store, choice);
    starbench::app::MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    const auto fake = archive();
    CatalogueDownloader& downloader = window.catalogue_downloader();
    downloader.set_transport_maker([fake] { return fake; });
    std::atomic<bool> open{false};
    downloader.set_wait([&open](std::chrono::milliseconds) {
        while (!open) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    // Download... in the settings opens the window over the dialog, which stays usable.
    QPointer<starbench::app::SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    child<QPushButton>(*dialog, QStringLiteral("catalogue_download"))->click();
    QPointer<CatalogueDownloadWindow> download =
        window.findChild<CatalogueDownloadWindow*>(QStringLiteral("catalogue_download_window"));
    REQUIRE(download != nullptr);
    CHECK(download->parentWidget() == dialog.data());
    CHECK(download->isVisible());
    // It follows the dialog's choice before it is stored.
    auto* online = child<QComboBox>(*dialog, QStringLiteral("catalogue_online"));
    online->setCurrentIndex(online->findData(static_cast<int>(OnlineCatalogueAccess::never)));
    CHECK(download->consent_label()->text().contains(QStringLiteral("set to Never")));
    online->setCurrentIndex(online->findData(static_cast<int>(OnlineCatalogueAccess::allowed)));
    CHECK_FALSE(download->consent_label()->text().contains(QStringLiteral("set to Never")));
    // The dialog closes; the download window stays, with the main window.
    dialog->reject();
    REQUIRE(wait_until([&] { return dialog == nullptr; }));
    REQUIRE(download != nullptr);
    CHECK(download->parentWidget() == &window);
    CHECK(download->isVisible());

    // Several requests: the download waits in the pause after the first answer.
    REQUIRE(downloader.start(choice.local_folder, dense_region()));
    REQUIRE(wait_until([&] { return fake->requests() >= 1; }));
    {
        // Keep Running: the program stays, and so does the download.
        Answerer keep(QStringLiteral("catalogue_download_running"),
                      QStringLiteral("catalogue_download_keep_running"));
        CHECK_FALSE(window.close());
        CHECK(keep.text.contains(QStringLiteral("Stop the download and quit?")));
    }
    CHECK(window.isVisible());
    CHECK(downloader.running());
    {
        // Stop and Quit: the download stops, what arrived stays, the program closes.
        Answerer stop(QStringLiteral("catalogue_download_running"),
                      QStringLiteral("catalogue_download_stop_and_quit"), [&open] { open = true; });
        CHECK(window.close());
    }
    CHECK_FALSE(downloader.running());
    CHECK(starbench::describe_catalogue(directory / "downloaded").tiles >= 1);
}

TEST_CASE("catalogue download: the plate solver uses a downloaded region offline",
          "[app][catalogue][download]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("download-solve"));
    const auto directory = starbench::test::fresh_directory("app_download_solve");
    starbench::test::FieldSpec spec;
    spec.seed = 9;
    starbench::test::SyntheticField field = starbench::test::make_field(spec);
    field.image.metadata().keywords = {{"OBJCTRA", std::string("10 00 00"), ""},
                                       {"OBJCTDEC", std::string("+30 00 00"), ""},
                                       {"FOCALLEN", 400.0, ""},
                                       {"XPIXSZ", 4.0, ""}};
    starbench::save_image(field.image, directory / "field.fits");
    FakeArchive fake(field.sky);
    CatalogueDownloadRequest request;
    request.centre = spec.centre;
    request.radius = 1.0;
    request.magnitude_limit = 20.0;
    starbench::CatalogueDownloadControl control;
    control.wait = [](std::chrono::milliseconds) {};
    (void)starbench::download_catalogue(directory / "downloaded", request, fake, {}, control);
    CatalogueChoice choice;
    choice.online = OnlineCatalogueAccess::never;
    choice.local_folder = text_of(directory / "downloaded");
    starbench::app::store_catalogue_choice(settings.store, choice);

    starbench::app::MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    window.open_files({text_of(directory / "field.fits")});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.active_image_window() != nullptr);
    starbench::app::ImageSession& session = window.active_image_window()->session();

    const auto solve = [&](const SkyPosition& centre) {
        starbench::app::PlateSolveJob job;
        job.hint = starbench::hint_from_metadata(session.document().metadata());
        job.hint.centre = centre;
        job.search_radius = 0.5;
        std::optional<starbench::app::PlateSolveOutcome> outcome;
        REQUIRE(window.plate_solve().solve(
            session, job,
            [&](const starbench::app::PlateSolveOutcome& ended) { outcome = ended; }));
        REQUIRE(wait_until([&] { return outcome.has_value(); }));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        return *outcome;
    };
    const auto inside = solve(spec.centre);
    INFO(inside.message.toStdString());
    CHECK(inside.applied);
    // Elsewhere, the message says how to get the stars.
    const auto outside = solve({spec.centre.ra + 30.0, spec.centre.dec});
    INFO(outside.message.toStdString());
    CHECK_FALSE(outside.applied);
    CHECK(outside.message.contains(QStringLiteral("Edit > Settings > Star Catalogue > Download")));
}

TEST_CASE("catalogue download: the colour calibration uses a downloaded region offline",
          "[app][catalogue][download]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("download-colour"));
    const auto directory = starbench::test::fresh_directory("app_download_colour");
    starbench::set_curve_folder(directory / "curves");
    const starbench::test::ColourFieldSpec spec;
    const starbench::test::ColourField field = starbench::test::make_colour_field(spec);
    starbench::save_image(field.image, directory / "colour.fits");
    FakeArchive fake(field.sky);
    fake.spectrum_of = [&](std::int64_t source_id) { return field.spectra.at(source_id); };
    starbench::CatalogueDownloadControl control;
    control.wait = [](std::chrono::milliseconds) {};
    CatalogueDownloadRequest request;
    request.radius = 1.0;
    request.magnitude_limit = 16.0;
    request.spectra = true;
    // One region elsewhere, one around the field.
    request.centre = {spec.centre.ra + 40.0, spec.centre.dec};
    (void)starbench::download_catalogue(directory / "elsewhere", request, fake, {}, control);
    request.centre = spec.centre;
    (void)starbench::download_catalogue(directory / "downloaded", request, fake, {}, control);

    starbench::app::MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    window.open_files({text_of(directory / "colour.fits")});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.active_image_window() != nullptr);
    starbench::app::ImageSession& session = window.active_image_window()->session();
    const starbench::Process& spcc =
        *starbench::find_process(starbench::colour_calibration_identifier);
    starbench::app::ProcessWindow* process_window = window.open_process_window(spcc);
    REQUIRE(process_window != nullptr);

    const auto apply = [&](const char* folder) {
        CatalogueChoice choice;
        choice.online = OnlineCatalogueAccess::never;
        choice.local_folder = text_of(directory / folder);
        starbench::app::store_catalogue_choice(settings.store, choice);
        const std::size_t steps = session.document().history().size();
        REQUIRE(process_window->apply_button()->isEnabled());
        process_window->apply_button()->click();
        REQUIRE(wait_until([&] { return !session.busy(); }));
        return session.document().history().size() > steps;
    };
    CHECK_FALSE(apply("elsewhere"));
    const QString message = process_window->message_label()->text();
    INFO(message.toStdString());
    CHECK(message.contains(QStringLiteral("Edit > Settings > Star Catalogue > Download")));
    CHECK(apply("downloaded"));
    starbench::set_curve_folder({});
}
