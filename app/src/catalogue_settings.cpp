// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalogue_settings.h"

#include "catalogue_transport.h"
#include "file_io.h"

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

const QString online_key = QStringLiteral("catalogue/online");
const QString local_folder_key = QStringLiteral("catalogue/local_folder");
const QString cache_budget_key = QStringLiteral("catalogue/cache_budget");
const QString bulk_ask_above_key = QStringLiteral("catalogue/bulk_ask_above");

QString access_text(OnlineCatalogueAccess access) {
    switch (access) {
    case OnlineCatalogueAccess::allowed:
        return QStringLiteral("allowed");
    case OnlineCatalogueAccess::never:
        return QStringLiteral("never");
    case OnlineCatalogueAccess::ask:
        break;
    }
    return QStringLiteral("ask");
}

/// A number of degrees for the question, in the C locale as everywhere in the program.
QString degrees(double value, int decimals) { return QLocale::c().toString(value, 'f', decimals); }

/// The hosts of VizieR in the notice, joined: those after the archive and the files of Gaia DR3.
QString other_hosts(const OnlineQueryNotice& notice) {
    QStringList hosts;
    for (std::size_t i = 1; i < notice.hosts.size(); ++i) {
        if (notice.hosts[i] != notice.bulk_host) {
            hosts << to_qstring(notice.hosts[i]);
        }
    }
    return hosts.join(QStringLiteral(", "));
}

} // namespace

CatalogueChoice stored_catalogue_choice(const QSettings& store) {
    CatalogueChoice choice;
    const QString online = store.value(online_key).toString();
    if (online == QStringLiteral("allowed")) {
        choice.online = OnlineCatalogueAccess::allowed;
    } else if (online == QStringLiteral("never")) {
        choice.online = OnlineCatalogueAccess::never;
    }
    choice.local_folder = store.value(local_folder_key).toString();
    bool valid = false;
    const qulonglong budget = store.value(cache_budget_key).toULongLong(&valid);
    if (valid && budget > 0) {
        choice.cache_budget = budget;
    }
    const qulonglong bulk = store.value(bulk_ask_above_key).toULongLong(&valid);
    if (valid) {
        choice.bulk_ask_above = bulk;
    }
    return choice;
}

void store_catalogue_choice(QSettings& store, const CatalogueChoice& choice) {
    store.setValue(online_key, access_text(choice.online));
    const QString folder = choice.local_folder.trimmed();
    if (folder.isEmpty()) {
        store.remove(local_folder_key);
    } else {
        store.setValue(local_folder_key, QDir::fromNativeSeparators(folder));
    }
    store.setValue(cache_budget_key, static_cast<qulonglong>(choice.cache_budget));
    store.setValue(bulk_ask_above_key, static_cast<qulonglong>(choice.bulk_ask_above));
}

QString megabytes_text(std::uint64_t bytes) {
    const double megabytes = static_cast<double>(bytes) / 1e6;
    if (megabytes >= 1000.0) {
        return QCoreApplication::translate("starbench::app::CatalogueAccess", "%1 GB")
            .arg(QLocale::c().toString(megabytes / 1000.0, 'f', 1));
    }
    return QCoreApplication::translate("starbench::app::CatalogueAccess", "%1 MB")
        .arg(QLocale::c().toString(std::max(1.0, std::round(megabytes)), 'f', 0));
}

QString catalogue_cache_folder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
        .filePath(QStringLiteral("catalogue"));
}

QString catalogue_download_folder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath(QStringLiteral("catalogue"));
}

QString effective_local_folder(const CatalogueChoice& choice) {
    const QString folder = choice.local_folder.trimmed();
    return folder.isEmpty() ? catalogue_download_folder() : folder;
}

QString CatalogueAccess::consent_text(const OnlineQueryNotice& notice) {
    const QString scope =
        tr("Allow covers both Gaia star searches (ESA, VizieR and its mirrors) and H-alpha "
           "cutouts (CDS hips2fits and its mirror). Star searches send the sky position, radius "
           "and magnitude limit or request regional files. Spectrum requests can include "
           "individual Gaia source IDs. Cutouts send the field centre, size, orientation and "
           "projection. You can change this in Edit > Settings > Star Catalogue.");
    if (!notice.survey.empty()) {
        return tr("Starbench needs %1 for the field around RA %2°, Dec %3° (%4° x %5°), which "
                  "is not in the cache.")
                   .arg(to_qstring(notice.survey), degrees(notice.centre.ra, 3),
                        degrees(notice.centre.dec, 3), degrees(notice.width, 2),
                        degrees(notice.height, 2)) +
               QStringLiteral("\n\n") +
               tr("It can ask hips2fits, the cutout service of the CDS in Strasbourg (%1, or its "
                  "mirror %2), over HTTPS. The request includes the field centre, dimensions, "
                  "orientation, scale and projection. The service sees your IP address and the "
                  "Starbench version. No image, file name or observer details are sent. "
                  "Starbench caches the cutout.")
                   .arg(to_qstring(notice.host),
                        to_qstring(notice.hosts.size() > 1 ? notice.hosts[1] : notice.host)) +
               QStringLiteral("\n\n") + scope;
    }
    const QString start =
        tr("Starbench needs stars of the Gaia catalogue for the sky around RA %1°, Dec %2° "
           "(radius %3°) that are neither in your local catalogue nor in the cache.")
            .arg(degrees(notice.centre.ra, 3), degrees(notice.centre.dec, 3),
                 degrees(notice.radius, 2));
    const QString services =
        notice.bulk_host.empty()
            ? tr("It can ask the Gaia archive of the European Space Agency (%1) for them over "
                 "HTTPS, and when the archive does not answer, VizieR at the CDS in Strasbourg, "
                 "which serves the same data, or one of its mirrors (%2).")
                  .arg(to_qstring(notice.host), other_hosts(notice))
            : tr("It can ask the Gaia archive of the European Space Agency (%1) for them over "
                 "HTTPS. When the archive does not answer, it reads the files of Gaia DR3 that "
                 "the agency publishes for bulk download (%2), then asks VizieR at the CDS in "
                 "Strasbourg, which serves the same data, or one of its mirrors (%3). Each of "
                 "those files covers a region of the sky: a first run in a new region can "
                 "download hundreds of megabytes (stars about 210 to 235 MB a file, spectra 13 "
                 "to 77 MB a file, one to a few files for a field), once; Starbench asks before "
                 "it downloads more than %4 for one request.")
                  .arg(to_qstring(notice.host), to_qstring(notice.bulk_host), other_hosts(notice),
                       megabytes_text(default_bulk_ask_above));
    return start + QStringLiteral("\n\n") + services + QStringLiteral(" ") +
           tr("Queries can identify the sky region, the magnitude limit, individual Gaia stars "
              "or regional files. The services see your IP address and the Starbench version. No "
              "image, file name from your computer or observer details are sent. Starbench "
              "caches the results.") +
           QStringLiteral("\n\n") + scope;
}

QString CatalogueAccess::bulk_text(const BulkDownloadNotice& notice) {
    const QString what = notice.spectra ? tr("spectra") : tr("stars");
    return tr("The Gaia archive did not answer. The %1 for this region of the sky are in %n "
              "file(s) of Gaia DR3 for bulk download at %2, %3 in all, which Starbench would "
              "download once and keep in the cache in its own, smaller form; later runs in this "
              "region use the stored copy.\n\n"
              "Without them, Starbench asks VizieR at the CDS, which is slower and often does "
              "not answer. The limit above which Starbench asks is in Edit > Settings > Star "
              "Catalogue.",
              nullptr, static_cast<int>(notice.files.size()))
        .arg(what, to_qstring(notice.host), megabytes_text(notice.bytes));
}

bool CatalogueAccess::ask_bulk(QWidget* parent, const BulkDownloadNotice& notice) {
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("catalogue_bulk"));
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Download Gaia Files?"));
    box.setText(bulk_text(notice));
    QPushButton* download =
        box.addButton(tr("Download %1").arg(megabytes_text(notice.bytes)), QMessageBox::AcceptRole);
    download->setObjectName(QStringLiteral("catalogue_bulk_download"));
    QPushButton* skip = box.addButton(tr("Skip"), QMessageBox::RejectRole);
    skip->setObjectName(QStringLiteral("catalogue_bulk_skip"));
    box.setDefaultButton(skip);
    box.exec();
    return box.clickedButton() == download;
}

bool CatalogueAccess::permit_bulk(const BulkDownloadNotice& notice) {
    if (QThread::currentThread() == thread()) {
        return bulk_asker_(notice);
    }
    bool permitted = false;
    QMetaObject::invokeMethod(
        this, [&] { permitted = bulk_asker_(notice); }, Qt::BlockingQueuedConnection);
    return permitted;
}

OnlineConsent CatalogueAccess::ask(QWidget* parent, const OnlineQueryNotice& notice) {
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("catalogue_consent"));
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(notice.survey.empty() ? tr("Ask for Gaia Data Online?")
                                             : tr("Ask for Survey Data Online?"));
    box.setText(consent_text(notice));
    QPushButton* allow = box.addButton(tr("Allow"), QMessageBox::AcceptRole);
    allow->setObjectName(QStringLiteral("catalogue_consent_allow"));
    QPushButton* not_now = box.addButton(tr("Not Now"), QMessageBox::RejectRole);
    not_now->setObjectName(QStringLiteral("catalogue_consent_not_now"));
    box.setDefaultButton(not_now);
    box.exec();
    return box.clickedButton() == allow ? OnlineConsent::allow : OnlineConsent::not_now;
}

CatalogueAccess::CatalogueAccess(QSettings& store, QWidget* dialog_parent, QString cache_folder,
                                 QObject* parent)
    : QObject(parent), store_(store), dialog_parent_(dialog_parent),
      cache_folder_(cache_folder.isEmpty() ? catalogue_cache_folder() : std::move(cache_folder)) {
    asker_ = [this](const OnlineQueryNotice& notice) { return ask(dialog_parent_.data(), notice); };
    bulk_asker_ = [this](const BulkDownloadNotice& notice) {
        return ask_bulk(dialog_parent_.data(), notice);
    };
}

std::unique_ptr<StarCatalogue> CatalogueAccess::open(std::shared_ptr<HttpTransport> transport) {
    const CatalogueChoice choice = stored_catalogue_choice(store_);
    CatalogueSettings settings;
    settings.local_folder = to_path(effective_local_folder(choice));
    settings.cache_folder = to_path(cache_folder_);
    settings.cache_budget = choice.cache_budget;
    if (choice.online != OnlineCatalogueAccess::never) {
        settings.transport = transport ? std::move(transport) : catalogue_transport();
        settings.permit_online = [this](const OnlineQueryNotice& notice) { return permit(notice); };
        settings.bulk_files.ask_above = choice.bulk_ask_above;
        settings.bulk_files.ask = [this](const BulkDownloadNotice& notice) {
            return permit_bulk(notice);
        };
    }
    return open_star_catalogue(std::move(settings));
}

bool CatalogueAccess::permit(const OnlineQueryNotice& notice) {
    if (QThread::currentThread() == thread()) {
        return permit_here(notice);
    }
    // The settings and the question belong to the thread of the user interface.
    bool permitted = false;
    QMetaObject::invokeMethod(
        this, [&] { permitted = permit_here(notice); }, Qt::BlockingQueuedConnection);
    return permitted;
}

bool CatalogueAccess::permit_here(const OnlineQueryNotice& notice) {
    CatalogueChoice choice = stored_catalogue_choice(store_);
    if (choice.online != OnlineCatalogueAccess::ask) {
        return choice.online == OnlineCatalogueAccess::allowed;
    }
    if (asker_(notice) != OnlineConsent::allow) {
        return false;
    }
    choice.online = OnlineCatalogueAccess::allowed;
    store_catalogue_choice(store_, choice);
    emit allowed();
    return true;
}

} // namespace starbench::app
