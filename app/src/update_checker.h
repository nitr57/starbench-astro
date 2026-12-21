// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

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
    void read_run(const QJsonObject& response);
    void read_artifacts(const QJsonObject& response);
    void finish(const QString& message, const QUrl& page = {});

    QWidget& window_;
    QSettings& store_;
    QAction* action_;
    QNetworkAccessManager* network_;
    QNetworkReply* reply_ = nullptr;
    bool manual_ = false;
    bool nightly_ = false;
    qint64 run_id_ = 0;
    qint64 run_number_ = 0;
};

} // namespace starbench::app
