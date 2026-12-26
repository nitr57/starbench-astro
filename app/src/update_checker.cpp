// SPDX-License-Identifier: GPL-3.0-or-later

#include "update_checker.h"

#include "settings_dialog.h"
#include "spacing.h"

#include <starbench/version.h>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <QVersionNumber>

namespace starbench::app {

namespace {

const QString automatic_key = QStringLiteral("updates/automatic");
const QString nightly_key = QStringLiteral("updates/nightly");
const QString repository = QStringLiteral("https://github.com/nitr57/starbench-astro");
constexpr qint64 max_bytes = 1024 * 1024;

QString privacy_text() {
    return UpdateChecker::tr("GitHub receives your IP address, the time and the requested channel. "
                             "Starbench sends no images, device identifiers or installed version. "
                             "You choose whether to download and install an update.");
}

QLabel* paragraph(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    return label;
}

QComboBox* add_channel(QFormLayout& layout, bool nightly) {
    auto* parent = layout.parentWidget();
    auto* channel = new QComboBox(parent);
    channel->setObjectName(QStringLiteral("update_channel"));
    channel->addItems({UpdateChecker::tr("Stable (GitHub Releases)"),
                       UpdateChecker::tr("Nightly (GitHub Actions)")});
    channel->setCurrentIndex(nightly ? 1 : 0);
    layout.addRow(UpdateChecker::tr("Channel:"), channel);
    layout.addRow(paragraph(
        UpdateChecker::tr("Nightly builds come from CI runs on develop, after the tests for your "
                          "system passed. They may be unstable. Downloading them requires a "
                          "GitHub account."),
        parent));
    return channel;
}

QString version_text() {
    const auto version = starbench::version();
    return QString::fromLatin1(version.data(), static_cast<qsizetype>(version.size()));
}

QString package_suffix() {
#if defined(Q_OS_WIN)
    return QStringLiteral("-windows-x86_64.zip");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("-macos-arm64.dmg");
#else
    return QStringLiteral("-linux-x86_64.tar.gz");
#endif
}

// The workflow that makes this system's packages. Its run numbers are its own.
QString package_workflow() {
#if defined(Q_OS_MACOS)
    return QStringLiteral(".github/workflows/macos.yml");
#else
    return QStringLiteral(".github/workflows/ci.yml");
#endif
}

} // namespace

UpdateChecker::UpdateChecker(QWidget& window, QMenu& help, QSettings& store,
                             QNetworkAccessManager* network)
    : QObject(&window), window_(window), store_(store),
      action_(help.addAction(tr("Check for &Updates..."))), network_(network) {
    action_->setObjectName(QStringLiteral("check_for_updates"));
    action_->setMenuRole(QAction::NoRole);
    action_->setStatusTip(tr("Checks GitHub for updates on the channel selected in Settings."));
    connect(action_, &QAction::triggered, this, [this] {
        if (store_.value(automatic_key, false).toBool()) {
            check(true);
            return;
        }
        const bool nightly = store_.value(nightly_key, false).toBool();
        auto* box = new QMessageBox(QMessageBox::Question, tr("Updates"),
                                    nightly ? tr("Check GitHub for Nightly builds?")
                                            : tr("Check GitHub for Stable releases?"),
                                    QMessageBox::Cancel, &window_);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setInformativeText(privacy_text());
        auto* once = box->addButton(tr("Check Once"), QMessageBox::AcceptRole);
        box->setDefaultButton(QMessageBox::Cancel);
        connect(box, &QMessageBox::finished, this, [this, box, once] {
            if (box->clickedButton() == once)
                check(true);
        });
        box->open();
    });
}

void UpdateChecker::on_startup() {
    if (store_.contains(automatic_key)) {
        if (store_.value(automatic_key).toBool())
            check(false);
        return;
    }

    auto* dialog = new QDialog(&window_);
    dialog->setWindowTitle(tr("Updates"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setMinimumWidth(440);
    auto* layout = new QFormLayout(dialog);
    layout->setVerticalSpacing(spacing::form_rows);
    auto* question =
        paragraph(tr("Should Starbench check GitHub for updates at startup?"), dialog);
    auto font = question->font();
    font.setBold(true);
    question->setFont(font);
    layout->addRow(question);
    auto* channel = add_channel(*layout, false);
    layout->addRow(paragraph(privacy_text(), dialog));
    layout->addRow(paragraph(tr("You can change this choice and the update channel at any time "
                                "under Edit > Settings > Updates."),
                             dialog));

    auto* buttons = new QDialogButtonBox(dialog);
    buttons->addButton(tr("Check on Startup"), QDialogButtonBox::AcceptRole);
    auto* manual = buttons->addButton(tr("Only Manually"), QDialogButtonBox::RejectRole);
    manual->setDefault(true);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, channel](int result) {
        store_.setValue(nightly_key, channel->currentIndex() == 1);
        store_.setValue(automatic_key, result == QDialog::Accepted);
        if (result == QDialog::Accepted)
            check(false);
    });
    dialog->open();
}

void UpdateChecker::extend(SettingsDialog& dialog) {
    auto* group = new QGroupBox(tr("Software Updates"), &dialog);
    auto* layout = new QFormLayout(group);
    layout->setVerticalSpacing(spacing::form_rows);
    auto* channel = add_channel(*layout, store_.value(nightly_key, false).toBool());
    auto* automatic = new QCheckBox(tr("Check for updates at startup"), group);
    automatic->setObjectName(QStringLiteral("automatic_updates"));
    automatic->setChecked(store_.value(automatic_key, false).toBool());
    layout->addRow(automatic);
    layout->addRow(paragraph(privacy_text(), group));
    layout->addRow(paragraph(tr("Turn this off here at any time. To check manually, choose "
                                "Help > Check for Updates..."),
                             group));
    dialog.add_part(tr("Updates"), group);
    const auto* buttons = dialog.findChild<QDialogButtonBox*>();
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, group,
            [automatic, channel] {
                automatic->setChecked(false);
                channel->setCurrentIndex(0);
            });
    connect(&dialog, &QDialog::accepted, this, [this, automatic, channel] {
        const bool nightly = channel->currentIndex() == 1;
        store_.setValue(automatic_key, automatic->isChecked());
        store_.setValue(nightly_key, nightly);
        if (reply_ && (nightly != nightly_ || (!manual_ && !automatic->isChecked()))) {
            auto* previous = reply_;
            reply_ = nullptr;
            previous->abort();
            action_->setEnabled(true);
        }
    });
}

void UpdateChecker::check(bool manual) {
    if (reply_)
        return;
    manual_ = manual;
    nightly_ = store_.value(nightly_key, false).toBool();
    packages_.clear();
    action_->setEnabled(false);
    if (!network_)
        network_ = new QNetworkAccessManager(this);
    request(nightly_ ? QStringLiteral("actions/artifacts?per_page=100")
                     : QStringLiteral("releases/latest"));
}

void UpdateChecker::request(const QString& path) {
    const QUrl url(QStringLiteral("https://api.github.com/repos/nitr57/starbench-astro/") + path);
    QNetworkRequest request(url);
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", "Starbench");
    // Qt would otherwise send the languages of the system.
    request.setRawHeader("Accept-Language", "en");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    auto* reply = network_->get(request);
    reply_ = reply;
    reply->setReadBufferSize(max_bytes + 1);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > max_bytes)
            reply->abort();
    });
    QTimer::singleShot(15000, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply_ != reply)
            return;
        reply_ = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404 && !nightly_) {
            finish(tr("No Stable release was found on GitHub."));
        } else if (reply->error() != QNetworkReply::NoError || status != 200 ||
                   reply->bytesAvailable() > max_bytes) {
            finish(tr("Could not check for updates on GitHub. Please try again later."));
        } else {
            const auto response = QJsonDocument::fromJson(reply->readAll()).object();
            if (!nightly_)
                read_release(response);
            else if (packages_.isEmpty())
                read_artifacts(response);
            else
                read_run(response);
        }
    });
}

void UpdateChecker::read_release(const QJsonObject& release) {
    const QString tag = release.value(QStringLiteral("tag_name")).toString();
    const QVersionNumber version = QVersionNumber::fromString(tag.mid(1));
    if (release.value(QStringLiteral("draft")).toBool(true) ||
        release.value(QStringLiteral("prerelease")).toBool(true) || version.segmentCount() != 3 ||
        tag != QLatin1Char('v') + version.toString()) {
        finish(tr("Unexpected response from GitHub."));
        return;
    }
    const QVersionNumber installed = QVersionNumber::fromString(version_text());
    const auto published = QDateTime::fromString(
        release.value(QStringLiteral("published_at")).toString(), Qt::ISODate);
    if (version > installed || (STARBENCH_NIGHTLY && version == installed &&
                                published.toSecsSinceEpoch() > STARBENCH_BUILT)) {
        finish(tr("Starbench %1 is available on Stable.").arg(version.toString()),
               QUrl(repository + QStringLiteral("/releases/tag/") + tag));
    } else {
        finish(tr("No newer Stable release is available."));
    }
}

void UpdateChecker::read_artifacts(const QJsonObject& response) {
    const auto artifacts = response.value(QStringLiteral("artifacts"));
    if (!artifacts.isArray()) {
        finish(tr("Unexpected response from GitHub."));
        return;
    }
    const QRegularExpression package(QStringLiteral(R"(^starbench-([0-9]+\.[0-9]+\.[0-9]+))") +
                                     QRegularExpression::escape(package_suffix()) + QLatin1Char('$'));
    for (const auto& item : artifacts.toArray()) {
        const auto artifact = item.toObject();
        if (artifact.value(QStringLiteral("expired")).toBool(true))
            continue;
        const auto match = package.match(artifact.value(QStringLiteral("name")).toString());
        if (!match.hasMatch())
            continue;
        const auto run = artifact.value(QStringLiteral("workflow_run")).toObject();
        const auto id = run.value(QStringLiteral("id")).toInteger();
        if (id > 0 && run.value(QStringLiteral("head_branch")).toString() == QStringLiteral("develop"))
            packages_.insert(id, match.captured(1));
    }
    if (packages_.isEmpty()) {
        finish(tr("The latest Nightly has no available package for this system."));
        return;
    }
    // Start with live packages and verify that their runs are CI pushes, limiting the
    // requests even if several recent ones are not.
    while (packages_.size() > 5)
        packages_.erase(packages_.begin());
    check_next_run();
}

void UpdateChecker::check_next_run() {
    if (packages_.isEmpty()) {
        finish(tr("No Nightly build was found."));
        return;
    }
    request(QStringLiteral("actions/runs/%1").arg(packages_.lastKey()));
}

void UpdateChecker::read_run(const QJsonObject& run) {
    const auto id = run.value(QStringLiteral("id")).toInteger();
    const auto number = run.value(QStringLiteral("run_number")).toInteger();
    const auto created =
        QDateTime::fromString(run.value(QStringLiteral("created_at")).toString(), Qt::ISODate);
    if (id != packages_.lastKey() || number <= 0 || !created.isValid()) {
        finish(tr("Unexpected response from GitHub."));
        return;
    }
    const QString version = packages_.take(id);
    // CI uploads a package only after the build, the tests and the package checks of its
    // system passed (package.yml). The run itself may still be going or have failed on
    // another system, so its status and conclusion do not matter here.
    if (run.value(QStringLiteral("path")).toString() != package_workflow() ||
        run.value(QStringLiteral("head_branch")).toString() != QStringLiteral("develop") ||
        run.value(QStringLiteral("event")).toString() != QStringLiteral("push")) {
        check_next_run();
        return;
    }
    if ((STARBENCH_NIGHTLY ? number <= STARBENCH_NIGHTLY
                           : created.toSecsSinceEpoch() <= STARBENCH_BUILT) ||
        QVersionNumber::fromString(version) < QVersionNumber::fromString(version_text())) {
        finish(tr("No newer Nightly build is available."));
        return;
    }
    finish(tr("Starbench %1 Nightly #%2 is available. Sign in to GitHub to download "
              "the package under Artifacts.").arg(version).arg(number),
           QUrl(repository + QStringLiteral("/actions/runs/%1").arg(id)));
}

void UpdateChecker::finish(const QString& message, const QUrl& page) {
    action_->setEnabled(true);
    const QString key = nightly_ ? QStringLiteral("updates/shownNightly")
                                 : QStringLiteral("updates/shownStable");
    if (!manual_ && (page.isEmpty() || store_.value(key).toString() == page.toString()))
        return;
    auto* box = new QMessageBox(QMessageBox::Information, tr("Updates"), message,
                                QMessageBox::Close, &window_);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText(STARBENCH_NIGHTLY
        ? tr("Installed: Starbench %1 Nightly #%2").arg(version_text()).arg(STARBENCH_NIGHTLY)
        : tr("Installed: Starbench %1").arg(version_text()));
    if (!page.isEmpty()) {
        store_.setValue(key, page.toString());
        auto* open = box->addButton(tr("Open on GitHub"), QMessageBox::ActionRole);
        connect(open, &QPushButton::clicked, box, [page] { QDesktopServices::openUrl(page); });
    }
    box->setDefaultButton(QMessageBox::Close);
    if (manual_) {
        box->open();
    } else {
        box->setWindowModality(Qt::NonModal);
        box->setAttribute(Qt::WA_ShowWithoutActivating);
        box->show();
    }
}

} // namespace starbench::app
