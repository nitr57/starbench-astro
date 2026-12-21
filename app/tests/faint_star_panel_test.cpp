// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "floating_process_window.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/faint_stars.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>

#include <algorithm>
#include <any>
#include <cmath>
#include <random>

namespace {

using starbench::app::test::wait_until;

starbench::Image star_field() {
    starbench::Image image(192, 128, 1);
    std::mt19937 random(17);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double dx = static_cast<double>(x % 32) - 16;
            const double dy = static_cast<double>(y % 32) - 16;
            const double height = x < 96 ? 0.05 : 0.008;
            const double noise = 0.007 * (static_cast<double>(random()) / random.max() - 0.5);
            image.at(x, y, 0) =
                static_cast<float>(0.1 + noise + height * std::exp(-(dx * dx + dy * dy) / 4.5));
        }
    }
    return image;
}

TEST_CASE("faint stars: preview marks edit measured stars and apply the edits to history",
          "[app][process_window][faint_stars]") {
    const auto directory = starbench::test::fresh_directory("app_faint_star_panel");
    starbench::save_image(star_field(), directory / "field.fits");
    QThreadPool pool;
    starbench::app::test::TestSettings settings(QStringLiteral("star-panel"));
    starbench::app::MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    window.open_files({QString::fromStdString((directory / "field.fits").string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    auto* field = window.active_image_window();
    REQUIRE(field);
    auto& session = field->session();
    auto& view = field->view();
    const auto& process = starbench::app::test::process("faint_stars");
    auto* panel = window.open_process_window(process);
    auto* show = panel->findChild<QCheckBox*>(QStringLiteral("markFaintStars"));
    auto* clear = panel->findChild<QPushButton*>(QStringLiteral("clearStarEdits"));
    auto* mode = panel->findChild<QComboBox*>(QStringLiteral("starProtectionShape"));
    auto* report = panel->findChild<QLabel*>(QStringLiteral("faintStarReport"));
    REQUIRE(show);
    REQUIRE(mode);
    REQUIRE(clear);
    REQUIRE(report);
    REQUIRE(wait_until([&] { return show->isEnabled() && show->isVisible(); }));
    // Keep the process window's resize grip away from the simulated star clicks.
    auto* floating = window.floating_window_of(panel);
    REQUIRE(floating);
    auto bounds = floating->frame();
    bounds.moveLeft(view.mapToGlobal(view.rect().topRight()).x() + 24);
    floating->set_frame(bounds);
    auto settings_before = panel->form().parameters();
    settings_before.set("threshold", 12.0);
    panel->form().set_parameters(settings_before);
    show->click();
    const auto overlay = [&] {
        return view.findChild<QWidget*>(QStringLiteral("faintStarOverlay"));
    };
    const auto ready = [&] {
        if (!overlay() || !overlay()->isVisible() || session.preview_busy())
            return false;
        const auto* last = std::any_cast<std::shared_ptr<const starbench::FaintStarFindings>>(
            &session.preview_findings());
        return last && *last &&
               starbench::faint_star_edits((*last)->width, (*last)->height, (*last)->edits) ==
                   panel->form().parameters().text("star_edits");
    };
    REQUIRE(wait_until(ready));
    CHECK(panel->preview_on());
    const auto findings = [&] {
        return std::any_cast<std::shared_ptr<const starbench::FaintStarFindings>>(
            session.preview_findings());
    };
    const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButton button = Qt::LeftButton,
                           Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        const auto p = view.widget_point_of(at);
        QMouseEvent event(type, p, overlay()->mapToGlobal(p), button,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : button, modifiers);
        QApplication::sendEvent(overlay(), &event);
    };
    const auto click = [&](QPointF at, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, modifiers);
        mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, modifiers);
        REQUIRE(wait_until(ready));
    };
    const QPointF first(16.5, 16.5);
    mouse(QEvent::MouseButtonPress, first, Qt::RightButton);
    mouse(QEvent::MouseButtonRelease, first, Qt::RightButton);
    CHECK(report->text().contains(QStringLiteral("FWHM")));
    CHECK(report->text().contains(QStringLiteral("eccentricity")));
    // Two edits without waiting for the first new preview must both survive.
    mouse(QEvent::MouseButtonPress, first);
    mouse(QEvent::MouseButtonRelease, first);
    CHECK_FALSE(panel->form().parameters().text("star_edits").empty());
    click(first);
    CHECK(findings()->edits.empty());
    click({0, 0}, Qt::ShiftModifier);
    CHECK(findings()->edits.empty());
    auto found = findings();
    const auto faint = std::find_if(found->stars.begin(), found->stars.end(), [](const auto& star) {
        return star.state == starbench::FaintStar::State::candidate;
    });
    REQUIRE(faint != found->stars.end());
    const QPointF centre(static_cast<double>(faint->index % found->width) + 0.5,
                         static_cast<double>(faint->index / found->width) + 0.5);
    click(centre, Qt::ShiftModifier);
    CAPTURE(faint->index, panel->form().parameters().text("star_edits"),
            report->text().toStdString());
    REQUIRE(findings()->edits.contains(faint->index));
    CHECK(findings()->edits.at(faint->index) == starbench::FaintStarEdit::add);
    click(centre);
    CHECK(findings()->edits.at(faint->index) == starbench::FaintStarEdit::exclude_added);
    click(centre);
    CHECK(findings()->edits.at(faint->index) == starbench::FaintStarEdit::add);
    clear->click();
    REQUIRE(wait_until(ready));
    CHECK(findings()->edits.empty());
    mouse(QEvent::MouseButtonPress, {4, 4});
    mouse(QEvent::MouseButtonRelease, {60, 60});
    REQUIRE(wait_until(ready));
    CHECK(findings()->edits.size() >= 4);
    clear->click();
    REQUIRE(wait_until(ready));
    mode->setCurrentIndex(1);
    mouse(QEvent::MouseButtonPress, {4, 4});
    mouse(QEvent::MouseMove, {60, 4});
    mouse(QEvent::MouseMove, {4, 60});
    mouse(QEvent::MouseButtonRelease, {4, 4});
    REQUIRE(wait_until(ready));
    REQUIRE_FALSE(findings()->edits.empty());
    CHECK_FALSE(findings()->edits.contains(48 * found->width + 48));
    const auto kept = panel->form().parameters();
    const auto preview = session.shown().image;
    REQUIRE(preview);
    panel->set_preview(false);
    CHECK_FALSE(show->isChecked());
    CHECK_FALSE(overlay());
    REQUIRE(panel->apply());
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history().size() == 1; }));
    CHECK(starbench::test::identical(*preview, *session.image()));
    const auto& step = session.document().history().back();
    REQUIRE(step.process);
    CHECK(step.process->parameter_set(process) == kept);
}

} // namespace
