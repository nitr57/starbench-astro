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
const QByteArray run = R"({"workflow_runs":[{"id":12345678901,"run_number":314,
    "head_branch":"develop","conclusion":"success","event":"push",
    "created_at":"2099-01-01T12:00:00Z"}]})";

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
        const auto path = nightly ? QStringLiteral("/actions/workflows/ci.yml/runs")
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

TEST_CASE_METHOD(Fixture, "updates: only successful develop pushes with live Nightly packages",
                 "[app][updates]") {
    enable(true);
    UpdateChecker checker(window, menu, settings.store, &github);
    CHECK(github.requests == 0);
    checker.on_startup();
    REQUIRE(github.requests == 1);
    CHECK(github.latest->url().query().contains(QStringLiteral("branch=develop&event=push")));
    SECTION("pull request") {
        github.latest->answer(QByteArray(run).replace("push", "pull_request"));
    }
    SECTION("older build") {
        github.latest->answer(QByteArray(run).replace("2099", "2000"));
    }
    SECTION("same version, later build") {
        github.latest->answer(run);
        REQUIRE(github.requests == 2);
        CHECK(github.latest->url().path().endsWith(QStringLiteral("/runs/12345678901/artifacts")));
        const QByteArray version(starbench::version().data());
        QByteArray artifacts = R"({"artifacts":[
            {"name":"starbench-VERSION-linux-x86_64.tar.gz","expired":false},
            {"name":"starbench-VERSION-macos-arm64.dmg","expired":false},
            {"name":"starbench-VERSION-windows-x86_64.zip","expired":false}]})";
        artifacts.replace("VERSION", version);
        SECTION("expired") {
            github.latest->answer(artifacts.replace("false", "true"));
            CHECK_FALSE(window.findChild<QMessageBox*>());
        }
        SECTION("available") {
            github.latest->answer(artifacts);
            auto* popup = window.findChild<QMessageBox*>();
            REQUIRE(popup);
            CHECK(popup->text().contains(QStringLiteral("#314")));
            CHECK(settings.store.value(QStringLiteral("updates/shownNightly")).toString() ==
                  QStringLiteral("https://github.com/nitr57/starbench-astro/actions/runs/12345678901"));
        }
        return;
    }
    CHECK(github.requests == 1);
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
    CHECK(github.latest->url().path().contains(QStringLiteral("ci.yml")));
    SettingsDialog next(settings.settings, &window);
    restart.extend(next);
    CHECK(next.findChild<QComboBox*>(QStringLiteral("update_channel"))->currentIndex() == 1);
    next.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::RestoreDefaults)->click();
    next.accept();
    CHECK(github.latest->error() == QNetworkReply::OperationCanceledError);
    CHECK_FALSE(settings.store.value(QStringLiteral("updates/automatic")).toBool());
    CHECK_FALSE(window.findChild<QMessageBox*>());
}
