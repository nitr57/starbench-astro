// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of the star catalogue (starbench/star_catalogue.h) as the program stores them,
// under "catalogue/" in the program's settings store (QSettings): whether the program may ask the
// Gaia archive of ESA over the network (by default it asks the user the first time), the folder
// of a local catalogue, the size of the cache, and the size of a download of the files of Gaia DR3
// for bulk download above which the program asks first.
//
// The cache is the folder "catalogue" in the program's cache location, beside the folder of the
// history; the command line and Python use the same folder (standard_catalogue_cache_folder of
// the engine), so that what one fetched the others find. The local catalogue is, unless the user
// chose another folder, the downloaded catalogue: the folder "catalogue" in the program's local
// data location, which the download window (catalogue_download.h), 'starbench-cli catalogue
// download' and starbench.download_catalogue fill (standard_local_catalogue_folder of the
// engine). The cache's size limit never deletes anything there.
//
// CatalogueAccess opens the catalogue for a process with these settings, the transport of the
// program (catalogue_transport.h) and the question to the user. Its consent question may be asked
// from any thread: it is shown on the thread of the user interface, which waits for nothing else
// meanwhile.

#pragma once

#include <starbench/star_catalogue.h>

#include <QObject>
#include <QPointer>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

class QSettings;
class QWidget;

namespace starbench::app {

/// Whether the program may send queries to the Gaia archive.
enum class OnlineCatalogueAccess {
    /// Ask the user when a query needs the archive; the answer "Allow" is kept.
    ask,
    allowed,
    never,
};

struct CatalogueChoice {
    OnlineCatalogueAccess online = OnlineCatalogueAccess::ask;
    /// The folder of a local catalogue; empty for the downloaded catalogue
    /// (catalogue_download_folder()).
    QString local_folder;
    /// The most the cache may hold, in bytes.
    std::uint64_t cache_budget = default_catalogue_cache_budget;
    /// A request that would read more bytes than this of the files of Gaia DR3 for bulk download
    /// asks the user first (BulkFilePolicy::ask_above).
    std::uint64_t bulk_ask_above = default_bulk_ask_above;

    friend bool operator==(const CatalogueChoice&, const CatalogueChoice&) = default;
};

/// The choice as stored; the defaults where nothing (or nothing valid) is stored.
[[nodiscard]] CatalogueChoice stored_catalogue_choice(const QSettings& store);

/// Stores the choice.
void store_catalogue_choice(QSettings& store, const CatalogueChoice& choice);

/// The cache folder: "catalogue" in the program's cache location.
[[nodiscard]] QString catalogue_cache_folder();

/// The folder of the downloaded catalogue: "catalogue" in the program's local data location.
[[nodiscard]] QString catalogue_download_folder();

/// The local catalogue the choice uses: its folder, else the downloaded catalogue.
[[nodiscard]] QString effective_local_folder(const CatalogueChoice& choice);

/// The user's answer to the consent question.
enum class OnlineConsent {
    /// Allowed, now and from now on.
    allow,
    /// Not this time; asked again next time.
    not_now,
};

class CatalogueAccess : public QObject {
    Q_OBJECT

  public:
    /// A question for the user; the default shows ask over the dialog parent.
    using Asker = std::function<OnlineConsent(const OnlineQueryNotice&)>;
    /// The question before a large read of the files of Gaia DR3; true to read them.
    using BulkAsker = std::function<bool(const BulkDownloadNotice&)>;

    /// The store must outlive the access. Questions appear over dialog_parent. The cache is in
    /// cache_folder (by default catalogue_cache_folder()).
    CatalogueAccess(QSettings& store, QWidget* dialog_parent, QString cache_folder = {},
                    QObject* parent = nullptr);

    /// The catalogue with the stored settings (the local catalogue as effective_local_folder
    /// says), the given transport (by default the program's,
    /// catalogue_transport.h) and the consent question. The catalogue may be used from any
    /// thread while the access exists.
    [[nodiscard]] std::unique_ptr<StarCatalogue>
    open(std::shared_ptr<HttpTransport> transport = {});

    /// Whether a query may go to the archive: the stored choice, else the user's answer (asked
    /// on the thread of the user interface; an answer "Allow" is stored). Callable from any
    /// thread.
    [[nodiscard]] bool permit(const OnlineQueryNotice& notice);

    /// The text of the consent question: what is sent, to whom, and why.
    [[nodiscard]] static QString consent_text(const OnlineQueryNotice& notice);

    /// Asks the user with a modal message box whether a query may go to the Gaia archive.
    [[nodiscard]] static OnlineConsent ask(QWidget* parent, const OnlineQueryNotice& notice);

    /// Whether files of Gaia DR3 larger than the stored limit may be read: the user's answer,
    /// asked on the thread of the user interface. Callable from any thread.
    [[nodiscard]] bool permit_bulk(const BulkDownloadNotice& notice);

    /// The text of the question before a large read of the files of Gaia DR3.
    [[nodiscard]] static QString bulk_text(const BulkDownloadNotice& notice);

    /// Asks the user with a modal message box whether the files may be read.
    [[nodiscard]] static bool ask_bulk(QWidget* parent, const BulkDownloadNotice& notice);

    /// Replaces the questions, for tests.
    void set_asker(Asker asker) { asker_ = std::move(asker); }
    void set_bulk_asker(BulkAsker asker) { bulk_asker_ = std::move(asker); }

  signals:
    /// The user allowed online queries from now on.
    void allowed();

  private:
    bool permit_here(const OnlineQueryNotice& notice);

    QSettings& store_;
    QPointer<QWidget> dialog_parent_;
    QString cache_folder_;
    Asker asker_;
    BulkAsker bulk_asker_;
};

/// A size in megabytes for the user, in the C locale: "77 MB", "1.2 GB".
[[nodiscard]] QString megabytes_text(std::uint64_t bytes);

} // namespace starbench::app
