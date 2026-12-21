// SPDX-License-Identifier: GPL-3.0-or-later

// The star catalogue in the program: the stored settings, the tab of Edit › Settings, the
// consent question before the first query to the online services, and the transport made with Qt
// Network, which talks to a small HTTP server of the test on this computer. Nothing goes to the
// network: the catalogue's own requests go to a stand-in that knows no stars.

#include "app_test_support.h"
#include "catalogue_settings.h"
#include "catalogue_settings_panel.h"
#include "catalogue_test_support.h"
#include "catalogue_transport.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "main_window.h"
#include "settings_dialog.h"

#include <starbench/star_catalogue.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <filesystem>
#include <future>
#include <string>

using Catch::Matchers::ContainsSubstring;
using starbench::app::CatalogueAccess;
using starbench::app::CatalogueChoice;
using starbench::app::CatalogueSettingsPanel;
using starbench::app::OnlineCatalogueAccess;
using starbench::app::OnlineConsent;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// An archive that knows no stars: every request for sources gets a table without rows, so that
/// every tile is stored, empty.
class EmptyArchive : public starbench::HttpTransport {
  public:
    starbench::HttpResponse post(const starbench::HttpRequest& request,
                                 const std::atomic<bool>* cancel) override {
        ++requests;
        return archive_.post(request, cancel);
    }
    std::atomic<int> requests{0};

  private:
    starbench::test::FakeArchive archive_{std::vector<starbench::CatalogueSource>{}};
};

starbench::ConeQuery cone(double ra, double dec) {
    starbench::ConeQuery query;
    query.centre = {ra, dec};
    query.radius = 0.5;
    query.magnitude_limit = 12.0;
    return query;
}

QString text(const std::filesystem::path& path) {
    const std::u8string bytes = path.generic_u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(bytes.data()),
                             static_cast<qsizetype>(bytes.size()));
}

template <typename Widget> Widget* child(const QWidget& parent, const QString& name) {
    auto* widget = parent.findChild<Widget*>(name);
    REQUIRE(widget != nullptr);
    return widget;
}

/// Puts the application's names back as the test found them.
struct ApplicationNames {
    ApplicationNames()
        : organisation(QCoreApplication::organizationName()),
          application(QCoreApplication::applicationName()) {}
    ~ApplicationNames() {
        QCoreApplication::setOrganizationName(organisation);
        QCoreApplication::setApplicationName(application);
    }
    ApplicationNames(const ApplicationNames&) = delete;
    ApplicationNames& operator=(const ApplicationNames&) = delete;
    ApplicationNames(ApplicationNames&&) = delete;
    ApplicationNames& operator=(ApplicationNames&&) = delete;

    QString organisation;
    QString application;
};

/// An HTTP server on this computer that answers every complete request with a fixed response,
/// or never when the response is empty; it keeps what it received.
class LocalServer {
  public:
    explicit LocalServer(QByteArray response) : response_(std::move(response)) {
        REQUIRE(server_.listen(QHostAddress::LocalHost));
        QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this] {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::readyRead, socket,
                                 [this, socket] { read(*socket); });
            }
        });
    }

    [[nodiscard]] std::string url() const {
        return "http://127.0.0.1:" + std::to_string(server_.serverPort()) + "/tap/sync";
    }

    QByteArray received;

  private:
    void read(QTcpSocket& socket) {
        received += socket.readAll();
        const qsizetype end = received.indexOf("\r\n\r\n");
        if (end < 0 || response_.isEmpty()) {
            return;
        }
        // The whole request: the header and the body of the length it announces.
        const QByteArray lower = received.toLower();
        const qsizetype at = lower.indexOf("content-length:");
        const qsizetype length =
            at < 0 ? 0 : lower.mid(at + 15, lower.indexOf('\r', at) - at - 15).trimmed().toLong();
        if (received.size() >= end + 4 + length) {
            socket.write(response_);
            socket.disconnectFromHost();
        }
    }

    QTcpServer server_;
    QByteArray response_;
};

QByteArray http_response(int status, const QByteArray& type, const QByteArray& body) {
    return "HTTP/1.1 " + QByteArray::number(status) + " Status\r\nContent-Type: " + type +
           "\r\nContent-Length: " + QByteArray::number(body.size()) +
           "\r\nConnection: close\r\n\r\n" + body;
}

} // namespace

TEST_CASE("catalogue: the stored choice", "[app][catalogue]") {
    TestSettings settings(QStringLiteral("catalogue-choice"));
    // Nothing stored: ask the first time, no local catalogue, the engine's cache size.
    const CatalogueChoice nothing = starbench::app::stored_catalogue_choice(settings.store);
    CHECK(nothing.online == OnlineCatalogueAccess::ask);
    CHECK(nothing.local_folder.isEmpty());
    CHECK(nothing.cache_budget == starbench::default_catalogue_cache_budget);
    CHECK(nothing.bulk_ask_above == starbench::default_bulk_ask_above);

    CatalogueChoice choice;
    choice.online = OnlineCatalogueAccess::never;
    choice.local_folder = QStringLiteral("  /data/gaia  ");
    choice.cache_budget = std::uint64_t{512} << 20U;
    choice.bulk_ask_above = 0;
    starbench::app::store_catalogue_choice(settings.store, choice);
    const CatalogueChoice stored = starbench::app::stored_catalogue_choice(settings.store);
    CHECK(stored.online == OnlineCatalogueAccess::never);
    CHECK(stored.local_folder == QStringLiteral("/data/gaia"));
    CHECK(stored.cache_budget == std::uint64_t{512} << 20U);
    CHECK(stored.bulk_ask_above == 0);

    // Values that make no sense give the defaults.
    settings.store.setValue(QStringLiteral("catalogue/online"), QStringLiteral("maybe"));
    settings.store.setValue(QStringLiteral("catalogue/cache_budget"), QStringLiteral("lots"));
    const CatalogueChoice odd = starbench::app::stored_catalogue_choice(settings.store);
    CHECK(odd.online == OnlineCatalogueAccess::ask);
    CHECK(odd.cache_budget == starbench::default_catalogue_cache_budget);
}

TEST_CASE("catalogue: the cache is beside the history, where the command line looks",
          "[app][catalogue]") {
    const ApplicationNames names;
    // The names of the program (main.cpp).
    QCoreApplication::setOrganizationName(QStringLiteral("Starbench"));
    QCoreApplication::setApplicationName(QStringLiteral("Starbench"));
    const QString cache = starbench::app::catalogue_cache_folder();
    CHECK(QFileInfo(cache).fileName() == QStringLiteral("catalogue"));
    CHECK(QFileInfo(cache).absolutePath() ==
          QFileInfo(starbench::app::Settings::standard_history_folder()).absolutePath());
    CHECK(QDir::cleanPath(cache) ==
          QDir::cleanPath(text(starbench::standard_catalogue_cache_folder())));
}

TEST_CASE("catalogue: the settings tab shows, stores and clears", "[app][catalogue][settings]") {
    TestSettings settings(QStringLiteral("catalogue-panel"));
    const auto cache = settings.directory / "catalogue-cache";
    const auto local = settings.directory / "catalogue-local";

    // A cache with some tiles (without stars), and a local catalogue.
    auto archive = std::make_shared<EmptyArchive>();
    starbench::CatalogueSettings engine;
    engine.cache_folder = cache;
    engine.transport = archive;
    (void)starbench::open_star_catalogue(engine)->query(cone(83.8, -5.4));
    REQUIRE(starbench::catalogue_size(cache) > 0);
    starbench::CatalogueBuildRequest build;
    build.centre = {10.0, 10.0};
    build.radius = 1.0;
    build.magnitude_limit = 11.0;
    const auto report = starbench::build_local_catalogue(local, build, *archive);

    CatalogueSettingsPanel panel(settings.store, text(cache));
    auto* online = child<QComboBox>(panel, QStringLiteral("catalogue_online"));
    auto* folder = child<QLineEdit>(panel, QStringLiteral("catalogue_local_folder"));
    auto* budget = child<QDoubleSpinBox>(panel, QStringLiteral("catalogue_cache_budget"));
    auto* cache_state = child<QLabel>(panel, QStringLiteral("catalogue_cache_state"));
    auto* folder_state = child<QLabel>(panel, QStringLiteral("catalogue_local_state"));
    auto* clear = child<QPushButton>(panel, QStringLiteral("catalogue_clear_cache"));
    CHECK(online->currentData().toInt() == static_cast<int>(OnlineCatalogueAccess::ask));
    CHECK(folder->text().isEmpty());
    CHECK(budget->value() == 2.0);
    // Without a folder, the downloaded catalogue, which the download window fills.
    CHECK(folder_state->text().startsWith(
        QStringLiteral("The downloaded catalogue (%1)")
            .arg(QDir::toNativeSeparators(starbench::app::catalogue_download_folder()))));
    CHECK(child<QPushButton>(panel, QStringLiteral("catalogue_download"))->isEnabled());
    CHECK(cache_state->text().startsWith(QStringLiteral("In use now: 0.0 MiB in ")));
    CHECK(clear->isEnabled());
    // What is sent, and the credit of the data.
    const QString all_text = [&] {
        QString joined;
        for (const QLabel* label : panel.findChildren<QLabel*>()) {
            joined += label->text() + QLatin1Char('\n');
        }
        return joined;
    }();
    CHECK(all_text.contains(QStringLiteral("gea.esac.esa.int")));
    CHECK(all_text.contains(QStringLiteral("(cdn.gea.esac.esa.int)")));
    CHECK(all_text.contains(QStringLiteral("hundreds of megabytes")));
    CHECK(all_text.contains(QStringLiteral("a position, a radius and the faintest magnitude")));
    CHECK(all_text.contains(QStringLiteral("H-alpha cutouts")));
    CHECK(all_text.contains(QStringLiteral("IP address")));
    auto* bulk = child<QSpinBox>(panel, QStringLiteral("catalogue_bulk_ask_above"));
    CHECK(bulk->value() == 500);
    CHECK(all_text.contains(QStringLiteral("ESA/Gaia/DPAC")));
    CHECK(all_text.contains(QStringLiteral("CC BY-NC 3.0 IGO")));

    // A local catalogue says what it holds.
    folder->setText(QDir::toNativeSeparators(text(local)));
    emit folder->editingFinished();
    CHECK(folder_state->text().startsWith(QStringLiteral("The folder has ") +
                                          QString::number(report.tiles) +
                                          QStringLiteral(" sky tile")));
    CHECK(folder_state->text().contains(QStringLiteral("complete through G = 11")));

    // Stored as shown.
    online->setCurrentIndex(online->findData(static_cast<int>(OnlineCatalogueAccess::never)));
    budget->setValue(0.5);
    bulk->setValue(1200);
    panel.store();
    const CatalogueChoice stored = starbench::app::stored_catalogue_choice(settings.store);
    CHECK(stored.online == OnlineCatalogueAccess::never);
    CHECK(stored.local_folder == text(local));
    CHECK(stored.cache_budget == std::uint64_t{512} << 20U);
    CHECK(stored.bulk_ask_above == 1'200'000'000);

    // Clear Cache empties the cache at once, and nothing else.
    clear->click();
    CHECK(starbench::catalogue_size(cache) == 0);
    CHECK_FALSE(clear->isEnabled());
    CHECK(starbench::describe_catalogue(local).tiles == report.tiles);

    // A new panel shows what was stored.
    const CatalogueSettingsPanel again(settings.store, text(cache));
    CHECK(child<QComboBox>(again, QStringLiteral("catalogue_online"))->currentData().toInt() ==
          static_cast<int>(OnlineCatalogueAccess::never));
    CHECK(child<QDoubleSpinBox>(again, QStringLiteral("catalogue_cache_budget"))->value() == 0.5);
    CHECK(child<QSpinBox>(again, QStringLiteral("catalogue_bulk_ask_above"))->value() == 1200);
}

TEST_CASE("catalogue: the tab of Edit > Settings", "[app][catalogue][settings]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("catalogue-dialog"));
    starbench::app::MainWindow window(pool, settings.settings);
    window.show();
    QPointer<starbench::app::SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    auto* tabs = dialog->findChild<QTabWidget*>();
    REQUIRE(tabs != nullptr);
    QStringList titles;
    for (int i = 0; i < tabs->count(); ++i) {
        titles << tabs->tabText(i);
    }
    CHECK(titles.contains(QStringLiteral("Star Catalogue")));
    auto* panel = dialog->findChild<CatalogueSettingsPanel*>();
    REQUIRE(panel != nullptr);
    auto* online = child<QComboBox>(*panel, QStringLiteral("catalogue_online"));
    online->setCurrentIndex(online->findData(static_cast<int>(OnlineCatalogueAccess::allowed)));
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    CHECK(starbench::app::stored_catalogue_choice(settings.store).online ==
          OnlineCatalogueAccess::allowed);
    REQUIRE(wait_until([&] { return dialog == nullptr; }));
}

TEST_CASE("catalogue: the user is asked once before the archive is", "[app][catalogue]") {
    TestSettings settings(QStringLiteral("catalogue-consent"));
    const auto cache = settings.directory / "catalogue-cache";
    CatalogueChoice choice;
    starbench::app::store_catalogue_choice(settings.store, choice);
    CatalogueAccess access(settings.store, nullptr, text(cache));
    std::vector<starbench::OnlineQueryNotice> asked;
    OnlineConsent answer = OnlineConsent::not_now;
    access.set_asker([&](const starbench::OnlineQueryNotice& notice) {
        asked.push_back(notice);
        return answer;
    });
    const QSignalSpy allowed(&access, &CatalogueAccess::allowed);
    const auto archive = std::make_shared<EmptyArchive>();

    // Not now: the query fails and says what to do; nothing is sent.
    CHECK_THROWS_WITH(access.open(archive)->query(cone(83.8, -5.4)),
                      ContainsSubstring("was not allowed"));
    REQUIRE(asked.size() == 1);
    CHECK(asked[0].host == "gea.esac.esa.int");
    CHECK(asked[0].radius == 0.5);
    CHECK(archive->requests == 0);
    // The question comes again next time.
    starbench::OnlineQueryNotice notice;
    notice.centre = {83.8, -5.4};
    notice.radius = 0.5;
    notice.host = "gea.esac.esa.int";
    CHECK_FALSE(access.permit(notice));
    CHECK(asked.size() == 2);
    CHECK(starbench::app::stored_catalogue_choice(settings.store).online ==
          OnlineCatalogueAccess::ask);

    // Allow: the query goes out, the answer is kept, and the question does not come again.
    answer = OnlineConsent::allow;
    (void)access.open(archive)->query(cone(83.8, -5.4));
    CHECK(asked.size() == 3);
    CHECK(archive->requests > 0);
    CHECK(allowed.count() == 1);
    CHECK(starbench::app::stored_catalogue_choice(settings.store).online ==
          OnlineCatalogueAccess::allowed);
    CHECK(starbench::catalogue_size(cache) > 0);
    CHECK(access.permit(notice));
    (void)access.open(archive)->query(cone(120.0, 40.0));
    CHECK(asked.size() == 3);

    // Never: not asked, and nothing is sent.
    choice.online = OnlineCatalogueAccess::never;
    starbench::app::store_catalogue_choice(settings.store, choice);
    const int requests = archive->requests;
    CHECK_FALSE(access.permit(notice));
    CHECK_THROWS_WITH(access.open(archive)->query(cone(200.0, -40.0)),
                      ContainsSubstring("online queries are off"));
    CHECK(asked.size() == 3);
    CHECK(archive->requests == requests);
}

TEST_CASE("catalogue: a query from a worker thread asks on the thread of the user interface",
          "[app][catalogue]") {
    TestSettings settings(QStringLiteral("catalogue-worker"));
    CatalogueAccess access(settings.store, nullptr, text(settings.directory / "cache"));
    std::atomic<bool> on_interface_thread{false};
    std::atomic<int> questions{0};
    access.set_asker([&](const starbench::OnlineQueryNotice& notice) {
        on_interface_thread = QThread::currentThread() == qApp->thread();
        CHECK(notice.host == "gea.esac.esa.int");
        ++questions;
        return OnlineConsent::allow;
    });
    starbench::OnlineQueryNotice notice;
    notice.host = "gea.esac.esa.int";
    auto answer = std::async(std::launch::async, [&] { return access.permit(notice); });
    REQUIRE(wait_until(
        [&] { return answer.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }));
    CHECK(answer.get());
    CHECK(on_interface_thread);
    CHECK(questions == 1);
}

TEST_CASE("catalogue: the consent question says what is sent", "[app][catalogue]") {
    starbench::OnlineQueryNotice notice;
    notice.centre = {83.82208, -5.39111};
    notice.radius = 0.75;
    notice.tiles = 4;
    notice.host = "gea.esac.esa.int";
    notice.hosts = {"gea.esac.esa.int", "vizier.cds.unistra.fr", "vizier.cfa.harvard.edu"};
    const QString question = CatalogueAccess::consent_text(notice);
    CHECK(question.contains(QStringLiteral("RA 83.822°, Dec -5.391° (radius 0.75°)")));
    CHECK(question.contains(QStringLiteral("European Space Agency (gea.esac.esa.int)")));
    // The services asked when the archive does not answer are named too.
    CHECK(question.contains(QStringLiteral("(vizier.cds.unistra.fr, vizier.cfa.harvard.edu)")));
    CHECK(question.contains(QStringLiteral("No image, file name")));
    CHECK(question.contains(QStringLiteral("Edit > Settings > Star Catalogue")));
    CHECK_FALSE(question.contains(QStringLiteral("megabytes")));
    auto survey = notice;
    survey.survey = "H-alpha";
    const auto cutout = CatalogueAccess::consent_text(survey);
    for (const auto& text : {question, cutout}) {
        CHECK(text.contains(QStringLiteral("Gaia")));
        CHECK(text.contains(QStringLiteral("individual Gaia source IDs")));
        CHECK(text.contains(QStringLiteral("VizieR")));
        CHECK(text.contains(QStringLiteral("hips2fits")));
        CHECK(text.contains(QStringLiteral("orientation and projection")));
        CHECK(text.contains(QStringLiteral("IP address")));
        CHECK(text.contains(QStringLiteral("Starbench version")));
    }

    // With the files of Gaia DR3 among the services: their host, and what a first run costs.
    starbench::OnlineQueryNotice with_files = notice;
    with_files.hosts = {"gea.esac.esa.int", "cdn.gea.esac.esa.int", "vizier.cds.unistra.fr",
                        "vizier.cfa.harvard.edu"};
    with_files.bulk_host = "cdn.gea.esac.esa.int";
    const QString files_question = CatalogueAccess::consent_text(with_files);
    CHECK(files_question.contains(QStringLiteral("for bulk download (cdn.gea.esac.esa.int)")));
    CHECK(
        files_question.contains(QStringLiteral("(vizier.cds.unistra.fr, vizier.cfa.harvard.edu)")));
    CHECK(files_question.contains(QStringLiteral("hundreds of megabytes")));
    CHECK(files_question.contains(QStringLiteral("210 to 235 MB")));
    CHECK(files_question.contains(QStringLiteral("more than 500 MB")));

    // The message box: Not Now is the default; Allow is the answer when chosen.
    for (const bool allow : {false, true}) {
        QString shown;
        QTimer answerer;
        answerer.setInterval(10);
        QObject::connect(&answerer, &QTimer::timeout, &answerer, [&] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (box == nullptr || box->objectName() != QStringLiteral("catalogue_consent")) {
                return;
            }
            shown = box->text();
            CHECK(box->defaultButton()->objectName() ==
                  QStringLiteral("catalogue_consent_not_now"));
            child<QPushButton>(*box, allow ? QStringLiteral("catalogue_consent_allow")
                                           : QStringLiteral("catalogue_consent_not_now"))
                ->click();
        });
        answerer.start();
        const OnlineConsent consent = CatalogueAccess::ask(nullptr, notice);
        answerer.stop();
        CHECK(shown == question);
        CHECK(consent == (allow ? OnlineConsent::allow : OnlineConsent::not_now));
    }
}

TEST_CASE("catalogue: cancelling a local temperature import leaves the scale alone",
          "[app][catalogue]") {
    TestSettings settings(QStringLiteral("temperature-panel"));
    CatalogueSettingsPanel panel(settings.store, text(settings.directory / "cache"));
    auto* status = child<QLabel>(panel, QStringLiteral("temperature_status"));
    auto* choose = child<QPushButton>(panel, QStringLiteral("temperature_import"));
    const QString before = status->text();
    namespace dialogs = starbench::app::file_dialogs;
    bool asked = false;
    auto previous = dialogs::set_hook([&](const dialogs::Request& request) {
        asked = request.mode == dialogs::Mode::open_file &&
                request.filter.contains(QStringLiteral("*.csv"));
        return dialogs::Answer{};
    });
    choose->click();
    dialogs::set_hook(std::move(previous));
    CHECK(asked);
    CHECK_FALSE(before.isEmpty());
    CHECK(status->text() == before);
}

TEST_CASE("catalogue: SPCC asks separately and defaults to cancellation", "[app][catalogue]") {
    QString shown;
    QTimer answerer;
    QObject::connect(&answerer, &QTimer::timeout, &answerer, [&] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (box && box->objectName() == QStringLiteral("spcc_consent")) {
            shown = box->text();
            CHECK(box->defaultButton() == box->button(QMessageBox::Cancel));
            box->reject();
        }
    });
    answerer.start(10);
    CHECK_FALSE(CatalogueSettingsPanel::download_spcc(nullptr));
    CHECK(shown.contains(QStringLiteral("gitlab.com/free-astro/siril-spcc-database")));
    CHECK(shown.contains(QStringLiteral("CC BY-NC-SA")));
}

TEST_CASE("catalogue: the program's transport", "[app][catalogue]") {
    const auto transport = starbench::app::catalogue_transport(std::chrono::milliseconds(2000));
    starbench::HttpRequest request;
    request.body = "REQUEST=doQuery&LANG=ADQL&FORMAT=csv&QUERY=SELECT%201";

    SECTION("an answer") {
        LocalServer server(http_response(200, "text/csv", "source_id\n1\n"));
        request.url = server.url();
        const starbench::HttpResponse response = transport->post(request, nullptr);
        CHECK(response.status == 200);
        CHECK(response.content_type == "text/csv");
        CHECK(response.body == "source_id\n1\n");
        // The request: a POST of the form with the user agent and nothing to identify anyone.
        const QByteArray sent = server.received;
        CHECK(sent.startsWith("POST /tap/sync HTTP/1.1\r\n"));
        CHECK(sent.contains("\r\nUser-Agent: " +
                            QByteArray::fromStdString(starbench::catalogue_user_agent()) + "\r\n"));
        CHECK(sent.contains("\r\nContent-Type: application/x-www-form-urlencoded\r\n"));
        CHECK(sent.endsWith("\r\n\r\n" + QByteArray::fromStdString(request.body)));
        CHECK_FALSE(sent.toLower().contains("cookie"));
    }
    SECTION("an error of the archive comes back as an answer") {
        LocalServer server(http_response(400, "text/xml", "<VOTABLE/>"));
        request.url = server.url();
        const starbench::HttpResponse response = transport->post(request, nullptr);
        CHECK(response.status == 400);
        CHECK(response.body == "<VOTABLE/>");
    }
    SECTION("no server") {
        QTcpServer closed;
        REQUIRE(closed.listen(QHostAddress::LocalHost));
        const quint16 port = closed.serverPort();
        closed.close();
        request.url = "http://127.0.0.1:" + std::to_string(port) + "/tap/sync";
        CHECK_THROWS_WITH(transport->post(request, nullptr),
                          ContainsSubstring("cannot reach 127.0.0.1: "));
    }
    SECTION("no answer within the time limit") {
        LocalServer server{QByteArray()};
        request.url = server.url();
        const auto quick = starbench::app::catalogue_transport(std::chrono::milliseconds(300));
        CHECK_THROWS_WITH(quick->post(request, nullptr),
                          ContainsSubstring("cannot reach 127.0.0.1: no answer within"));
        // A time-out of its own kind, after which the catalogue asks the next service.
        CHECK_THROWS_AS(quick->post(request, nullptr), starbench::CatalogueTimeout);
    }
    SECTION("the limits of a request take the place of the transport's") {
        LocalServer server{QByteArray()};
        request.url = server.url();
        // A shorter silence than the transport's.
        request.silence_limit = std::chrono::milliseconds(200);
        const auto start = std::chrono::steady_clock::now();
        CHECK_THROWS_WITH(transport->post(request, nullptr),
                          ContainsSubstring("cannot reach 127.0.0.1: no answer within 1 second"));
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(1500));
        // A limit for the whole request, shorter than the silence.
        request.silence_limit = std::chrono::milliseconds(0);
        request.time_limit = std::chrono::milliseconds(200);
        CHECK_THROWS_AS(transport->post(request, nullptr), starbench::CatalogueTimeout);
        CHECK_THROWS_WITH(transport->post(request, nullptr),
                          ContainsSubstring("the answer of 127.0.0.1 did not come within"));
    }
    SECTION("an answer that keeps coming for longer than the time limit is not cut off") {
        // The limit is for silence: an answer in pieces, each well within the limit, that
        // takes several limits in all.
        QTcpServer server;
        REQUIRE(server.listen(QHostAddress::LocalHost));
        QTimer drip;
        drip.setInterval(60);
        QTcpSocket* socket = nullptr;
        int pieces = 0;
        bool silent = false;
        QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
            socket = server.nextPendingConnection();
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/csv\r\n"
                          "Connection: close\r\n\r\nsource_id\n");
            if (!silent) {
                drip.start();
            }
        });
        QObject::connect(&drip, &QTimer::timeout, &server, [&] {
            if (++pieces <= 15) {
                socket->write(QByteArray::number(pieces) + "\n");
                socket->flush();
            } else {
                drip.stop();
                socket->disconnectFromHost();
            }
        });
        request.url = "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/tap/sync";
        const auto quick = starbench::app::catalogue_transport(std::chrono::milliseconds(300));
        const starbench::HttpResponse response = quick->post(request, nullptr);
        CHECK(response.status == 200);
        CHECK(response.body.ends_with("\n15\n"));
        // And one that falls silent after it began is a time-out.
        silent = true;
        CHECK_THROWS_WITH(quick->post(request, nullptr), ContainsSubstring("stopped coming"));
        drip.stop();
    }
    SECTION("the bytes of an answer as they arrive, with and without its length") {
        const QByteArray body(2'000'000, 'x');
        for (const bool announced : {true, false}) {
            CAPTURE(announced);
            LocalServer server(
                announced
                    ? http_response(200, "text/csv", body)
                    : "HTTP/1.1 200 OK\r\nContent-Type: text/csv\r\nConnection: close\r\n\r\n" +
                          body);
            request.url = server.url();
            std::vector<starbench::TransferProgress> reports;
            const starbench::HttpResponse response = transport->post_reporting(
                request, nullptr,
                [&](const starbench::TransferProgress& arrived) { reports.push_back(arrived); });
            CHECK(response.body.size() == static_cast<std::size_t>(body.size()));
            REQUIRE_FALSE(reports.empty());
            CHECK(reports.back().received == static_cast<std::uint64_t>(body.size()));
            for (std::size_t i = 1; i < reports.size(); ++i) {
                CHECK(reports[i].received >= reports[i - 1].received);
            }
            // The length while the answer arrives only when the answer says it (Qt tells it with
            // the last report in any case).
            for (std::size_t i = 0; i + 1 < reports.size(); ++i) {
                if (announced) {
                    CHECK(reports[i].total == static_cast<std::uint64_t>(body.size()));
                } else {
                    CHECK_FALSE(reports[i].total);
                }
            }
            if (reports.back().total) {
                CHECK(*reports.back().total == reports.back().received);
            }
        }
    }
    SECTION("cancelled while waiting") {
        LocalServer server{QByteArray()};
        request.url = server.url();
        std::atomic<bool> cancel{false};
        QTimer::singleShot(100, [&] { cancel = true; });
        CHECK_THROWS_AS(transport->post(request, &cancel), starbench::CatalogueCancelled);
        cancel = true;
        CHECK_THROWS_AS(transport->post(request, &cancel), starbench::CatalogueCancelled);
    }
}

TEST_CASE("catalogue: a query through the program's settings", "[app][catalogue]") {
    TestSettings settings(QStringLiteral("catalogue-query"));
    CatalogueAccess access(settings.store, nullptr, text(settings.directory / "cache"));
    int questions = 0;
    access.set_asker([&](const starbench::OnlineQueryNotice&) {
        ++questions;
        return OnlineConsent::allow;
    });
    // The local catalogue of the settings is used, and nothing is asked while it covers the cone.
    const auto local = settings.directory / "catalogue-local";
    auto archive = std::make_shared<EmptyArchive>();
    starbench::CatalogueBuildRequest build;
    build.centre = {10.0, 10.0};
    build.radius = 1.0;
    build.magnitude_limit = 12.0;
    (void)starbench::build_local_catalogue(local, build, *archive);
    archive->requests = 0;
    CatalogueChoice choice;
    choice.local_folder = text(local);
    choice.online = OnlineCatalogueAccess::never;
    starbench::app::store_catalogue_choice(settings.store, choice);
    const auto catalogue = access.open(archive);
    const starbench::ConeResult result = catalogue->query(cone(10.0, 10.0));
    CHECK(result.local_tiles > 0);
    CHECK(archive->requests == 0);
    CHECK(questions == 0);
    // Outside it, with online queries off, the error says where to change that.
    CHECK_THROWS_WITH(catalogue->query(cone(100.0, 10.0)),
                      ContainsSubstring("Edit > Settings > Star Catalogue"));
    CHECK(archive->requests == 0);
}

TEST_CASE("catalogue: the question before a large download of Gaia's files", "[app][catalogue]") {
    starbench::BulkDownloadNotice notice;
    notice.spectra = true;
    notice.files = {"XpSampledMeanSpectrum_000000-003111.csv.gz",
                    "XpSampledMeanSpectrum_003112-005263.csv.gz"};
    notice.bytes = 150'077'773;
    notice.host = "cdn.gea.esac.esa.int";
    const QString text = CatalogueAccess::bulk_text(notice);
    CHECK(text.contains(QStringLiteral("The spectra for this region of the sky are in 2 file(s)")));
    CHECK(text.contains(QStringLiteral("cdn.gea.esac.esa.int, 150 MB in all")));
    CHECK(text.contains(QStringLiteral("Edit > Settings > Star Catalogue")));
    CHECK(starbench::app::megabytes_text(1'234'000'000) == QStringLiteral("1.2 GB"));

    // Skip is the default; Download is the answer when chosen.
    for (const bool download : {false, true}) {
        QTimer answerer;
        answerer.setInterval(10);
        QObject::connect(&answerer, &QTimer::timeout, &answerer, [&] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (box == nullptr || box->objectName() != QStringLiteral("catalogue_bulk")) {
                return;
            }
            CHECK(box->defaultButton()->objectName() == QStringLiteral("catalogue_bulk_skip"));
            CHECK(box->defaultButton() != nullptr);
            child<QPushButton>(*box, download ? QStringLiteral("catalogue_bulk_download")
                                              : QStringLiteral("catalogue_bulk_skip"))
                ->click();
        });
        answerer.start();
        CHECK(CatalogueAccess::ask_bulk(nullptr, notice) == download);
    }
}
