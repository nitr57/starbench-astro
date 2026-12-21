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
#include <QVersionNumber>

namespace starbench::app {

namespace {

const QString automatic_key = QStringLiteral("updates/automatic");
const QString nightly_key = QStringLiteral("updates/nightly");
const QString repository = QStringLiteral("https://github.com/nitr57/starbench-astro");
constexpr qint64 day = 24 * 60 * 60;
constexpr qint64 max_bytes = 1024 * 1024;

QString last_key(bool nightly) {
    return nightly ? QStringLiteral("updates/lastNightly") : QStringLiteral("updates/lastStable");
}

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
        UpdateChecker::tr("Nightly builds come from successful CI runs on develop. "
                          "They may be unstable. Downloading them requires a GitHub account."),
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
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &UpdateChecker::schedule);
    schedule();
}

void UpdateChecker::ask_on_first_start() {
    if (store_.contains(automatic_key))
        return;

    auto* dialog = new QDialog(&window_);
    dialog->setWindowTitle(tr("Updates"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setMinimumWidth(440);
    auto* layout = new QFormLayout(dialog);
    layout->setVerticalSpacing(spacing::form_rows);
    auto* question =
        paragraph(tr("Should Starbench check GitHub for updates once a day?"), dialog);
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
    buttons->addButton(tr("Check Daily"), QDialogButtonBox::AcceptRole);
    auto* manual = buttons->addButton(tr("Only Manually"), QDialogButtonBox::RejectRole);
    manual->setDefault(true);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, this, [this, channel](int result) {
        store_.setValue(nightly_key, channel->currentIndex() == 1);
        store_.setValue(automatic_key, result == QDialog::Accepted);
        schedule();
    });
    dialog->open();
}

void UpdateChecker::extend(SettingsDialog& dialog) {
    auto* group = new QGroupBox(tr("Software Updates"), &dialog);
    auto* layout = new QFormLayout(group);
    layout->setVerticalSpacing(spacing::form_rows);
    auto* channel = add_channel(*layout, store_.value(nightly_key, false).toBool());
    auto* automatic = new QCheckBox(tr("Check automatically once a day"), group);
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
        schedule();
    });
}

void UpdateChecker::schedule() {
    timer_.stop();
    if (!store_.value(automatic_key, false).toBool() || reply_)
        return;
    const bool nightly = store_.value(nightly_key, false).toBool();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const qint64 last = store_.value(last_key(nightly)).toLongLong();
    if (last > now || last <= now - day) {
        check(false);
    } else {
        timer_.start(static_cast<int>((day - (now - last)) * 1000));
    }
}

void UpdateChecker::check(bool manual) {
    if (reply_)
        return;
    timer_.stop();
    manual_ = manual;
    nightly_ = store_.value(nightly_key, false).toBool();
    run_id_ = 0;
    action_->setEnabled(false);
    if (!network_)
        network_ = new QNetworkAccessManager(this);
    store_.setValue(last_key(nightly_), QDateTime::currentSecsSinceEpoch());
    request(nightly_ ? QStringLiteral("actions/workflows/ci.yml/runs?branch=develop&event=push"
                                      "&status=success&per_page=1")
                     : QStringLiteral("releases/latest"));
}

void UpdateChecker::request(const QString& path) {
    const QUrl url(QStringLiteral("https://api.github.com/repos/nitr57/starbench-astro/") + path);
    QNetworkRequest request(url);
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", "Starbench");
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
            else if (!run_id_)
                read_run(response);
            else
                read_artifacts(response);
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

void UpdateChecker::read_run(const QJsonObject& response) {
    const auto runs = response.value(QStringLiteral("workflow_runs"));
    if (!runs.isArray()) {
        finish(tr("Unexpected response from GitHub."));
        return;
    }
    if (runs.toArray().isEmpty()) {
        finish(tr("No successful Nightly build was found."));
        return;
    }
    const auto run = runs.toArray().first().toObject();
    run_id_ = run.value(QStringLiteral("id")).toInteger();
    run_number_ = run.value(QStringLiteral("run_number")).toInteger();
    const auto created =
        QDateTime::fromString(run.value(QStringLiteral("created_at")).toString(), Qt::ISODate);
    if (run_id_ <= 0 || run_number_ <= 0 || !created.isValid() ||
        run.value(QStringLiteral("head_branch")).toString() != QStringLiteral("develop") ||
        run.value(QStringLiteral("event")).toString() != QStringLiteral("push") ||
        run.value(QStringLiteral("conclusion")).toString() != QStringLiteral("success")) {
        finish(tr("Unexpected response from GitHub."));
        return;
    }
    if (STARBENCH_NIGHTLY ? run_number_ <= STARBENCH_NIGHTLY
                          : created.toSecsSinceEpoch() <= STARBENCH_BUILT) {
        finish(tr("No newer Nightly build is available."));
        return;
    }
    request(QStringLiteral("actions/runs/%1/artifacts?per_page=100").arg(run_id_));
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
        const QString version = match.captured(1);
        if (QVersionNumber::fromString(version) < QVersionNumber::fromString(version_text())) {
            finish(tr("No newer Nightly build is available."));
            return;
        }
        finish(tr("Starbench %1 Nightly #%2 is available. Sign in to GitHub to download "
                  "the package under Artifacts.").arg(version).arg(run_number_),
               QUrl(repository + QStringLiteral("/actions/runs/%1").arg(run_id_)));
        return;
    }
    finish(tr("The latest Nightly has no available package for this system."));
}

void UpdateChecker::finish(const QString& message, const QUrl& page) {
    action_->setEnabled(true);
    schedule();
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
