// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QMap>
#include <QObject>
#include <QUrl>

class QAction;
class QJsonObject;
class QMenu;
class QNetworkAccessManager;
class QNetworkReply;
class QSettings;
class QWidget;

namespace starbench::app {

class SettingsDialog;

/// Checks GitHub metadata only. The user opens the download page in a browser.
class UpdateChecker final : public QObject {
    Q_OBJECT

  public:
    UpdateChecker(QWidget& window, QMenu& help, QSettings& store,
                  QNetworkAccessManager* network = nullptr);
    /// Called once per normal desktop start, after the main window is visible.
    void on_startup();
    void extend(SettingsDialog& dialog);

  private:
    void check(bool manual);
    void request(const QString& path);
    void read_release(const QJsonObject& release);
    void check_next_run();
    void read_run(const QJsonObject& run);
    void read_artifacts(const QJsonObject& response);
    void finish(const QString& message, const QUrl& page = {});

    QWidget& window_;
    QSettings& store_;
    QAction* action_;
    QNetworkAccessManager* network_;
    QNetworkReply* reply_ = nullptr;
    bool manual_ = false;
    bool nightly_ = false;
    QMap<qint64, QString> packages_; // CI run ID to version, newest ID last
};

} // namespace starbench::app
