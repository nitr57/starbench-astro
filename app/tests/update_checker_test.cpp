// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "settings_dialog.h"
#include "update_checker.h"

#include <starbench/version.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QTest>

#include <algorithm>
#include <cstring>

using namespace starbench::app;

namespace {

class Reply final : public QNetworkReply {
  public:
    Reply(const QNetworkRequest& request, QObject* parent) : QNetworkReply(parent) {
        setRequest(request);
        setUrl(request.url());
        open(ReadOnly);
    }

    void answer(QByteArray body, int status = 200) {
        body_ = std::move(body);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        setFinished(true);
        emit finished();
    }

    void abort() override {
        setError(OperationCanceledError, QStringLiteral("cancelled"));
        answer({}, 0);
    }

    qint64 bytesAvailable() const override {
        return body_.size() + QNetworkReply::bytesAvailable();
    }

  protected:
    qint64 readData(char* buffer, qint64 size) override {
        if (body_.isEmpty())
            return -1;
        const auto count = std::min<qint64>(size, body_.size());
        std::memcpy(buffer, body_.constData(), static_cast<std::size_t>(count));
        body_.remove(0, static_cast<qsizetype>(count));
        return count;
    }

  private:
    QByteArray body_;
};

class GitHub final : public QNetworkAccessManager {
  public:
    Reply* latest = nullptr;
    int requests = 0;

  protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request,
                                 QIODevice* body) override {
        CHECK(operation == GetOperation);
        CHECK(body == nullptr);
        CHECK(request.url().host() == QStringLiteral("api.github.com"));
        CHECK(request.url().scheme() == QStringLiteral("https"));
        CHECK(request.rawHeader("User-Agent") == "Starbench");
        CHECK(request.rawHeader("Accept-Language") == "en");
        ++requests;
        latest = new Reply(request, this);
        return latest;
    }
};

struct Fixture {
    test::TestSettings settings{QStringLiteral("update-checker")};
    QWidget window;
    QMenu menu;
    GitHub github;

    void enable(bool nightly) {
        settings.store.setValue(QStringLiteral("updates/automatic"), true);
        settings.store.setValue(QStringLiteral("updates/nightly"), nightly);
    }
};

const QByteArray release = R"({"tag_name":"v42.10.1","draft":false,"prerelease":false,
                              "html_url":"https://example.org"})";
#if defined(Q_OS_MACOS)
#define PACKAGE_WORKFLOW "macos.yml"
#define OTHER_WORKFLOW "ci.yml"
#else
#define PACKAGE_WORKFLOW "ci.yml"
#define OTHER_WORKFLOW "macos.yml"
#endif
const QByteArray run = R"({"id":12345678901,"run_number":314,
    "path":".github/workflows/)" PACKAGE_WORKFLOW R"(",
    "head_branch":"develop","conclusion":"success","event":"push",
    "created_at":"2099-01-01T12:00:00Z"})";

QByteArray packages(int runs = 1) {
    QByteArray files = R"(
        {"name":"starbench-VERSION-linux-x86_64.tar.gz","expired":false,"workflow_run":RUN},
        {"name":"starbench-VERSION-macos-arm64.dmg","expired":false,"workflow_run":RUN},
        {"name":"starbench-VERSION-windows-x86_64.zip","expired":false,"workflow_run":RUN})";
    files.replace("VERSION", QByteArray(starbench::version().data()));
    QByteArray artifacts = R"({"artifacts":[)";
    for (int i = 0; i < runs; ++i) {
        if (i > 0)
            artifacts += ',';
        QByteArray metadata = R"({"id":ID,"head_branch":"develop"})";
        metadata.replace("ID", QByteArray::number(12345678901LL + i));
        artifacts += QByteArray(files).replace("RUN", metadata);
    }
    return artifacts + "]}";
}

} // namespace

TEST_CASE_METHOD(Fixture, "updates: ask once before the first automatic check", "[app][updates]") {
    UpdateChecker checker(window, menu, settings.store, &github);
    checker.on_startup();
    auto* prompt = window.findChild<QDialog*>();
    REQUIRE(prompt);
    const auto labels = prompt->findChildren<QLabel*>();
    CHECK(std::any_of(labels.begin(), labels.end(), [](const QLabel* label) {
        return label->text().contains(QStringLiteral("IP address"));
    }));
    auto* channel = prompt->findChild<QComboBox*>(QStringLiteral("update_channel"));
    REQUIRE(channel);
    CHECK(channel->count() == 2);
    CHECK(channel->currentText().startsWith(QStringLiteral("Stable")));
    CHECK(channel->itemText(1).startsWith(QStringLiteral("Nightly")));
    auto* buttons = prompt->findChild<QDialogButtonBox*>();
    REQUIRE(buttons);
    QPushButton* startup = nullptr;
    QPushButton* manual = nullptr;
    for (auto* button : buttons->findChildren<QPushButton*>()) {
        if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
            startup = button;
        if (buttons->buttonRole(button) == QDialogButtonBox::RejectRole)
            manual = button;
    }
    REQUIRE(startup);
    CHECK(startup->text() == QStringLiteral("Check on Startup"));
    REQUIRE(manual);
    CHECK(manual->isDefault());
    CHECK(github.requests == 0);

    bool automatic = false;
    bool nightly = false;
    SECTION("startup check on the default channel") {
        automatic = true;
        startup->click();
    }
    SECTION("startup check on Nightly") {
        automatic = true;
        nightly = true;
        channel->setCurrentIndex(1);
        CHECK(github.requests == 0);
        startup->click();
    }
    SECTION("manual on Nightly") {
        nightly = true;
        channel->setCurrentIndex(1);
        manual->click();
    }
    SECTION("escape") { QTest::keyClick(prompt, Qt::Key_Escape); }
    SECTION("close") { prompt->close(); }

    CHECK_FALSE(prompt->isVisible());
    REQUIRE(settings.store.contains(QStringLiteral("updates/automatic")));
    CHECK(settings.store.value(QStringLiteral("updates/automatic")).toBool() == automatic);
    CHECK(settings.store.value(QStringLiteral("updates/nightly")).toBool() == nightly);
    REQUIRE(github.requests == (automatic ? 1 : 0));
    if (automatic) {
        const auto path = nightly ? QStringLiteral("/actions/artifacts")
                                  : QStringLiteral("/releases/latest");
        CHECK(github.latest->url().path().endsWith(path));
        github.latest->answer({}, 404);
    }

    QWidget next_window;
    QMenu next_menu;
    UpdateChecker restart(next_window, next_menu, settings.store, &github);
    restart.on_startup();
    CHECK_FALSE(next_window.findChild<QDialog*>());
    CHECK(github.requests == (automatic ? 2 : 0));
    SettingsDialog dialog(settings.settings, &next_window);
    restart.extend(dialog);
    auto* saved = dialog.findChild<QComboBox*>(QStringLiteral("update_channel"));
    REQUIRE(saved);
    CHECK(saved->currentIndex() == (nightly ? 1 : 0));
}

TEST_CASE_METHOD(Fixture, "updates: off by default, manual check asks before connecting",
                 "[app][updates]") {
    UpdateChecker checker(window, menu, settings.store, &github);
    REQUIRE(github.requests == 0);
    auto* action = menu.actions().first();
    action->trigger();
    auto* prompt = window.findChild<QMessageBox*>();
    REQUIRE(prompt);
    CHECK(prompt->informativeText().contains(QStringLiteral("IP address")));
    CHECK(github.requests == 0);
    for (auto* button : prompt->buttons()) {
        if (prompt->buttonRole(button) == QMessageBox::AcceptRole)
            button->click();
    }
    REQUIRE(github.requests == 1);
    CHECK_FALSE(action->isEnabled());
    github.latest->answer({}, 404);
    CHECK(action->isEnabled());
    CHECK_FALSE(settings.store.value(QStringLiteral("updates/automatic")).toBool());
    CHECK(window.findChildren<QMessageBox*>().last()->text().contains(QStringLiteral("No Stable")));
}

TEST_CASE_METHOD(Fixture, "updates: only show a new Stable release once unless asked",
                 "[app][updates]") {
    enable(false);
    UpdateChecker checker(window, menu, settings.store, &github);
    CHECK(github.requests == 0);
    checker.on_startup();
    REQUIRE(github.requests == 1);
    CHECK(github.latest->url().path().endsWith(QStringLiteral("/releases/latest")));
    github.latest->answer(release);
    auto* popup = window.findChild<QMessageBox*>();
    REQUIRE(popup);
    CHECK_FALSE(popup->isModal());
    CHECK(popup->text().contains(QStringLiteral("42.10.1")));
    CHECK(settings.store.value(QStringLiteral("updates/shownStable")).toString() ==
          QStringLiteral("https://github.com/nitr57/starbench-astro/releases/tag/v42.10.1"));
    popup->close();
    QMenu second;
    UpdateChecker restart(window, second, settings.store, &github);
    restart.on_startup();
    REQUIRE(github.requests == 2);
    github.latest->answer(release);
    CHECK(window.findChildren<QMessageBox*>().size() == 1);
    second.actions().first()->trigger();
    REQUIRE(github.requests == 3);
    github.latest->answer(release);
    CHECK(window.findChildren<QMessageBox*>().size() == 2);
}

TEST_CASE_METHOD(Fixture, "updates: ignore older releases, prereleases and errors automatically",
                 "[app][updates]") {
    enable(false);
    UpdateChecker checker(window, menu, settings.store, &github);
    CHECK(github.requests == 0);
    checker.on_startup();
    REQUIRE(github.requests == 1);
    SECTION("older") {
        github.latest->answer(QByteArray(release).replace("42.10.1", "0.0.1"));
    }
    SECTION("installed") {
        github.latest->answer(QByteArray(release).replace("42.10.1", starbench::version().data()));
    }
    SECTION("prerelease") {
        github.latest->answer(QByteArray(release).replace(R"("prerelease":false)",
                                                        R"("prerelease":true)"));
    }
    SECTION("malformed") { github.latest->answer("not JSON"); }
    SECTION("rate limit") { github.latest->answer({}, 403); }
    CHECK_FALSE(window.findChild<QMessageBox*>());
    CHECK(menu.actions().first()->isEnabled());
}

TEST_CASE_METHOD(Fixture, "updates: only develop pushes with live Nightly packages",
                 "[app][updates]") {
    enable(true);
    UpdateChecker checker(window, menu, settings.store, &github);
    CHECK(github.requests == 0);
    checker.on_startup();
    REQUIRE(github.requests == 1);
    CHECK(github.latest->url().path().endsWith(QStringLiteral("/actions/artifacts")));
    SECTION("expired") { github.latest->answer(packages().replace("false", "true")); }
    SECTION("another branch") { github.latest->answer(packages().replace("develop", "main")); }
    SECTION("a live package still needs a CI push") {
        github.latest->answer(packages());
        REQUIRE(github.requests == 2);
        CHECK(github.latest->url().path().endsWith(QStringLiteral("/actions/runs/12345678901")));
        SECTION("pull request") {
            github.latest->answer(QByteArray(run).replace("push", "pull_request"));
        }
        SECTION("another workflow") {
            github.latest->answer(QByteArray(run).replace(PACKAGE_WORKFLOW, "release.yml"));
        }
        SECTION("the workflow of another system") {
            github.latest->answer(QByteArray(run).replace(PACKAGE_WORKFLOW, OTHER_WORKFLOW));
        }
        SECTION("older build") { github.latest->answer(QByteArray(run).replace("2099", "2000")); }
        SECTION("different run") {
            github.latest->answer(QByteArray(run).replace("12345678901", "12345678902"));
        }
        SECTION("same version, later build") {
            QByteArray response = run;
            SECTION("successful run") {}
            SECTION("cancelled on another system") { response.replace("success", "cancelled"); }
            SECTION("failed on another system") { response.replace("success", "failure"); }
            SECTION("still running") { response.replace(R"("success")", "null"); }
            github.latest->answer(response);
            auto* popup = window.findChild<QMessageBox*>();
            REQUIRE(popup);
            CHECK(popup->text().contains(QStringLiteral("#314")));
            CHECK(settings.store.value(QStringLiteral("updates/shownNightly")).toString() ==
                  QStringLiteral("https://github.com/nitr57/starbench-astro/actions/runs/12345678901"));
            return;
        }
    }
    CHECK_FALSE(window.findChild<QMessageBox*>());
    CHECK(menu.actions().first()->isEnabled());
}

TEST_CASE_METHOD(Fixture, "updates: skip a pull request and find the previous packaged Nightly",
                 "[app][updates]") {
    enable(true);
    UpdateChecker checker(window, menu, settings.store, &github);
    checker.on_startup();
    github.latest->answer(packages(2));
    REQUIRE(github.latest->url().path().endsWith(QStringLiteral("/actions/runs/12345678902")));
    github.latest->answer(QByteArray(run).replace("12345678901", "12345678902")
                              .replace("push", "pull_request"));
    CHECK_FALSE(window.findChild<QMessageBox*>());
    REQUIRE(github.latest->url().path().endsWith(QStringLiteral("/actions/runs/12345678901")));
    github.latest->answer(run);
    REQUIRE(window.findChild<QMessageBox*>());
}

TEST_CASE_METHOD(Fixture, "updates: limit the Nightly search to five runs", "[app][updates]") {
    enable(true);
    UpdateChecker checker(window, menu, settings.store, &github);
    checker.on_startup();
    github.latest->answer(packages(6));
    for (int i = 6; i > 1; --i) {
        const auto id = QByteArray::number(12345678900LL + i);
        REQUIRE(github.latest->url().path().endsWith(QString::fromLatin1(id)));
        github.latest->answer(QByteArray(run).replace("12345678901", id)
                                  .replace("push", "pull_request"));
    }
    CHECK(github.requests == 6);
    CHECK(menu.actions().first()->isEnabled());
    CHECK_FALSE(window.findChild<QMessageBox*>());
}

TEST_CASE_METHOD(Fixture, "updates: enable for the next startup and stop a running check when disabled",
                 "[app][updates]") {
    UpdateChecker checker(window, menu, settings.store, &github);
    SettingsDialog dialog(settings.settings, &window);
    checker.extend(dialog);
    auto* channel = dialog.findChild<QComboBox*>(QStringLiteral("update_channel"));
    auto* automatic = dialog.findChild<QCheckBox*>(QStringLiteral("automatic_updates"));
    REQUIRE(channel);
    REQUIRE(automatic);
    CHECK(channel->currentIndex() == 0);
    CHECK_FALSE(automatic->isChecked());
    channel->setCurrentIndex(1);
    automatic->setChecked(true);
    dialog.reject();
    CHECK(github.requests == 0);
    dialog.accept();
    CHECK(github.requests == 0);
    QMenu second;
    UpdateChecker restart(window, second, settings.store, &github);
    restart.on_startup();
    REQUIRE(github.requests == 1);
    CHECK(github.latest->url().path().endsWith(QStringLiteral("/actions/artifacts")));
    SettingsDialog next(settings.settings, &window);
    restart.extend(next);
    CHECK(next.findChild<QComboBox*>(QStringLiteral("update_channel"))->currentIndex() == 1);
    next.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::RestoreDefaults)->click();
    next.accept();
    CHECK(github.latest->error() == QNetworkReply::OperationCanceledError);
    CHECK_FALSE(settings.store.value(QStringLiteral("updates/automatic")).toBool());
    CHECK_FALSE(window.findChild<QMessageBox*>());
}
