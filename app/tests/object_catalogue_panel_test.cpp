// SPDX-License-Identifier: GPL-3.0-or-later

// The object catalogue of Annotation in the program (object_catalogue_panel.h): the panel in the
// process window, the question before a download, a download refused through a transport of the
// test, files given by hand, the further catalogues asked for one by one, and the objects
// settled into the settings; nothing reaches a network.

#include "app_test_support.h"
#include "compute_devices.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "layer_input.h"
#include "object_catalogue_panel.h"
#include "parameter_form.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/annotation.h>
#include <starbench/document.h>
#include <starbench/poster.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QObject>
#include <QPushButton>
#include <QSignalSpy>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

using starbench::app::ObjectCataloguePanel;
using starbench::app::test::wait_until;

/// Answers every request with HTTP 404, and counts them.
class MissingFiles final : public starbench::HttpTransport {
  public:
    int requests = 0;

    starbench::HttpResponse post(const starbench::HttpRequest& /*request*/,
                                 const std::atomic<bool>* /*cancel*/) override {
        ++requests;
        return {404, "text/plain", "not found"};
    }
    [[nodiscard]] bool fetches_files() const override { return true; }
    starbench::HttpPartResponse
    get_part(const starbench::HttpPartRequest& /*request*/, const std::atomic<bool>* /*cancel*/,
             const std::function<void(const starbench::TransferProgress&)>& /*received*/) override {
        ++requests;
        return {404, "text/plain", "not found", std::nullopt};
    }
};

/// Sets the folder of the catalogue for the test, and the standard one again after it.
struct CatalogueFolder {
    explicit CatalogueFolder(const char* name)
        : folder(starbench::test::fresh_directory(std::string("app_objects_") + name)) {
        starbench::set_object_catalogue_folder(folder / "objects");
    }
    ~CatalogueFolder() { starbench::set_object_catalogue_folder({}); }
    CatalogueFolder(const CatalogueFolder&) = delete;
    CatalogueFolder& operator=(const CatalogueFolder&) = delete;

    std::filesystem::path folder;
};

} // namespace

TEST_CASE("object catalogue panel: asks before a download and says how it went",
          "[app][annotate]") {
    const CatalogueFolder catalogue("panel");
    ObjectCataloguePanel panel;
    CHECK(panel.status()->text().contains(QStringLiteral("not stored yet")));
    CHECK_FALSE(panel.download_button()->isHidden());

    // The question names every file, its server and its licence; "Not now" sends nothing.
    const QString text = starbench::app::object_catalogue_consent_text();
    for (const starbench::ObjectCatalogueFile& file : starbench::object_catalogue_files()) {
        CHECK(text.contains(QString::fromStdString(file.name)));
        CHECK(text.contains(QString::fromStdString(file.host)));
    }
    CHECK(text.contains(QStringLiteral("CC BY-SA 4.0")));
    auto transport = std::make_shared<MissingFiles>();
    panel.set_transport(transport);
    QString asked;
    panel.set_asker([&](QWidget* /*parent*/, const QString& question) {
        asked = question;
        return false;
    });
    CHECK_FALSE(panel.download());
    CHECK(asked == text);
    CHECK(transport->requests == 0);
    CHECK(panel.status()->text() == QStringLiteral("Nothing was downloaded."));

    // Allowed: the server has no such file, and the panel says so.
    panel.set_asker([](QWidget* /*parent*/, const QString& /*question*/) { return true; });
    QSignalSpy finished(&panel, &ObjectCataloguePanel::download_finished);
    REQUIRE(panel.download());
    CHECK(panel.downloading());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK_FALSE(panel.downloading());
    CHECK(transport->requests == 1);
    CHECK(panel.status()->text().contains(QStringLiteral("HTTP 404")));
    CHECK_FALSE(std::filesystem::exists(catalogue.folder / "objects" / "NGC.csv"));

    // A file given by hand that is none of the catalogue's.
    const std::filesystem::path other = catalogue.folder / "other.csv";
    std::ofstream(other) << "Name;Type\n";
    panel.install({QString::fromStdString(other.string())});
    CHECK(panel.status()->text().contains(QStringLiteral("none of the files")));
}

TEST_CASE("object catalogue panel: files given by hand are named by their sets",
          "[app][annotate]") {
    using starbench::app::object_catalogue_taken_text;
    const CatalogueFolder catalogue("taken");
    const std::filesystem::path folder = catalogue.folder / "objects";
    const starbench::ObjectCatalogueSet* sharpless =
        starbench::find_object_catalogue_set("sharpless");
    REQUIRE(sharpless != nullptr);
    const QString title = QString::fromStdString(sharpless->title);
    const QString one = object_catalogue_taken_text({sharpless->files.front().name}, folder);
    CHECK(one ==
          QStringLiteral("Taken from the files: %1. Files are still missing for: %1.").arg(title));
    const QString both = object_catalogue_taken_text(
        {starbench::object_catalogue_files().front().name, sharpless->files.back().name}, folder);
    CHECK(both.startsWith(
        QStringLiteral("Taken from the files: Objects and star names; %1.").arg(title)));
    CHECK(object_catalogue_taken_text({}, folder).isEmpty());
}

TEST_CASE("object catalogue panel: in the window of Annotation, and the objects settled",
          "[app][annotate]") {
    const CatalogueFolder catalogue("window");
    starbench::app::ComputeDevices devices;
    const starbench::Process& annotate = starbench::app::test::process("annotate");
    starbench::app::ProcessWindow window(annotate, devices);
    CHECK(window.findChild<ObjectCataloguePanel*>() != nullptr);
    starbench::app::ProcessWindow other(starbench::app::test::process("midtone_stretch"), devices);
    CHECK(other.findChild<ObjectCataloguePanel*>() == nullptr);

    starbench::ImageMetadata metadata;
    const starbench::ParameterSet defaults = annotate.default_parameters();
    // Without a solution nothing is settled: the process says why it draws nothing.
    CHECK(starbench::app::with_field_objects(annotate, defaults, metadata, 200, 100) == defaults);
    // Objects given stay as they are.
    starbench::write_world_coordinates(metadata, starbench::WorldCoordinates::from_pointing(
                                                     {150.0, 20.0}, 200, 100, 5.0, 0.0, false));
    starbench::ParameterSet given = defaults;
    given.set("objects", std::string("galaxy | NGC 1 | | | 150 | 20 | | | | |\n"));
    CHECK(starbench::app::with_field_objects(annotate, given, metadata, 200, 100) == given);
    // Otherwise the catalogue is read, and its absence refuses.
    CHECK_THROWS_AS(starbench::app::with_field_objects(annotate, defaults, metadata, 200, 100),
                    starbench::CatalogueError);
    const starbench::Process& stretch = starbench::app::test::process("midtone_stretch");
    CHECK(starbench::app::with_field_objects(stretch, stretch.default_parameters(), metadata, 200,
                                             100) == stretch.default_parameters());
}

TEST_CASE("object catalogue panel: a preview draws the objects of the catalogues named, not those "
          "kept from others",
          "[app][annotate]") {
    const CatalogueFolder catalogue("preview");
    const starbench::Process& annotate = starbench::app::test::process("annotate");
    starbench::Image image(300, 200, 1);
    std::fill(image.samples().begin(), image.samples().end(), 0.2F);
    starbench::write_world_coordinates(
        image.metadata(),
        starbench::WorldCoordinates::from_pointing({150.0, 20.0}, 300, 200, 5.0, 0.0, false));
    const auto drawn = [&](const starbench::ParameterSet& parameters) {
        starbench::Image result = image;
        annotate.apply(result, parameters);
        return result;
    };
    const auto same = [](const starbench::Image& a, const starbench::Image& b) {
        return std::equal(a.samples().begin(), a.samples().end(), b.samples().begin(),
                          b.samples().end());
    };
    // An object kept from the object catalogue alone, and then a further catalogue named. That
    // one is not stored here, so the picture is drawn without objects.
    starbench::ParameterSet kept = annotate.default_parameters();
    kept.set("objects", std::string("galaxy | NGC 1 | | | 150 | 20 | | 3 | | |\n"));
    starbench::ParameterSet other = kept;
    other.set("catalogues", std::string("sharpless"));
    starbench::ParameterSet anew = other;
    anew.set("objects", std::string());
    REQUIRE_FALSE(same(drawn(kept), drawn(anew)));

    starbench::app::test::SessionEnvironment environment;
    auto session = environment.session(image);
    session->set_preview_resolution(starbench::app::PreviewResolution::full);
    QObject owner;
    const auto cpu = starbench::app::ComputeDevices::cpu();
    const auto wait_for_result = [&] {
        REQUIRE(wait_until([&] { return !session->preview_busy(); }));
        REQUIRE(session->shown().preview_result);
    };
    session->show_preview(&owner, annotate, kept, cpu);
    wait_for_result();
    CHECK(same(*session->shown().image, drawn(kept)));
    session->show_preview(&owner, annotate, other, cpu);
    wait_for_result();
    CHECK(same(*session->shown().image, drawn(anew)));
    session->end_preview(&owner);

    // The settings of a layer likewise.
    REQUIRE(session->add_adjustment_layer(nullptr, annotate, kept));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    REQUIRE(session->document().layer_count() == 2);
    session->show_adjustment_preview(&owner, session->document().active_layer(), other, cpu);
    wait_for_result();
    CHECK(same(*session->shown().image, drawn(anew)));
}

TEST_CASE("object catalogue panel: further catalogues are asked for one by one",
          "[app][annotate]") {
    const CatalogueFolder catalogue("sets");
    starbench::app::ComputeDevices devices;
    const starbench::Process& annotate = starbench::app::test::process("annotate");
    starbench::app::ProcessWindow window(annotate, devices);
    auto* panel = window.findChild<ObjectCataloguePanel*>();
    REQUIRE(panel != nullptr);
    REQUIRE(panel->catalogues_button() != nullptr);

    // Every set in the menu, with its size while it is not stored.
    emit panel->catalogues_menu()->aboutToShow();
    const auto actions = panel->catalogues_menu()->actions();
    for (const starbench::ObjectCatalogueSet& set : starbench::object_catalogue_sets()) {
        const auto found = std::find_if(actions.begin(), actions.end(), [&](QAction* action) {
            return action->objectName() ==
                   QStringLiteral("object_catalogue_set_") + QString::fromStdString(set.identifier);
        });
        REQUIRE(found != actions.end());
        CHECK((*found)->text().contains(QString::fromStdString(set.title)));
        CHECK((*found)->text().contains(QStringLiteral("to download")));
    }

    // The question for one set names each of its files, the server, and that no licence is
    // stated; "Not now" sends nothing and ticks nothing.
    const starbench::ObjectCatalogueSet* sharpless =
        starbench::find_object_catalogue_set("sharpless");
    REQUIRE(sharpless != nullptr);
    const QString text = starbench::app::object_catalogue_set_consent_text(*sharpless);
    for (const starbench::ObjectCatalogueFile& file : sharpless->files) {
        CHECK(text.contains(QString::fromStdString(file.name)));
        CHECK(text.contains(QString::fromStdString(file.host)));
    }
    CHECK(text.contains(QStringLiteral("no licence is stated")));
    auto transport = std::make_shared<MissingFiles>();
    panel->set_transport(transport);
    QString asked;
    panel->set_asker([&](QWidget* /*parent*/, const QString& question) {
        asked = question;
        return false;
    });
    panel->choose_set(QStringLiteral("sharpless"), true);
    CHECK(asked == text);
    CHECK(transport->requests == 0);

    // Allowed, but the server has no such file: nothing is ticked.
    panel->set_asker([](QWidget* /*parent*/, const QString& /*question*/) { return true; });
    QSignalSpy finished(panel, &ObjectCataloguePanel::download_finished);
    REQUIRE(panel->download_set(QStringLiteral("sharpless")));
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK(transport->requests == 1);
    CHECK(panel->status()->text().contains(QStringLiteral("HTTP 404")));
    CHECK(window.form().parameters().text("catalogues").empty());

    // A set named that is not stored refuses with how to fetch it; so do the borders without
    // the boundaries.
    starbench::ImageMetadata metadata;
    starbench::write_world_coordinates(metadata, starbench::WorldCoordinates::from_pointing(
                                                     {150.0, 20.0}, 200, 100, 5.0, 0.0, false));
    starbench::ParameterSet parameters = annotate.default_parameters();
    parameters.set("objects", std::string("galaxy | NGC 1 | | | 150 | 20 | | | | |\n"));
    parameters.set("catalogues", std::string("sharpless"));
    CHECK_THROWS_AS(starbench::app::with_field_objects(annotate, parameters, metadata, 200, 100),
                    starbench::CatalogueError);
    parameters.set("catalogues", std::string());
    parameters.set("constellation_borders", true);
    CHECK_THROWS_AS(starbench::app::with_field_objects(annotate, parameters, metadata, 200, 100),
                    starbench::CatalogueError);
    // Poster draws no names, so that the names alone need none.
    starbench::ParameterSet names = parameters;
    names.set("constellation_borders", false);
    names.set("constellation_names", true);
    CHECK_THROWS_AS(starbench::app::with_field_objects(annotate, names, metadata, 200, 100),
                    starbench::CatalogueError);
    names.set("style", std::string("poster"));
    CHECK(starbench::app::with_field_objects(annotate, names, metadata, 200, 100) == names);
    // Given, the boundaries stay as they are.
    parameters.set("constellations", std::string("ORI 5 10, 6 10, 6 -10, 5 -10"));
    CHECK(starbench::app::with_field_objects(annotate, parameters, metadata, 200, 100) ==
          parameters);
}

TEST_CASE("Poster: choose an object, drag and wheel on the preview and reopen the same layer",
          "[app][annotate][poster]") {
    using namespace starbench;
    using namespace starbench::app;
    const CatalogueFolder catalogue("framing");
    const auto& process = app::test::process("annotate");
    auto parameters = process.default_parameters();
    parameters.set("style", std::string("poster"));
    parameters.set("objects", std::string("galaxy | NGC 1 | M 1 | Crab | 150 | 20 | | | | |"));
    Image image(1000, 800, 1);
    std::fill(image.samples().begin(), image.samples().end(), 0.2F);
    auto solution = WorldCoordinates::from_pointing({150, 20}, 1000, 800, 5, 0, false);
    solution.reference_pixel = {260, 310};
    write_world_coordinates(image.metadata(), solution);
    app::test::SessionEnvironment env;
    ImageWindow picture(env.session(image).release());
    auto& session = picture.session();
    auto& view = picture.view();
    picture.resize(700, 500);
    picture.show();
    ComputeDevices devices;
    ProcessWindow window(process, devices);
    window.set_active_session(&session);
    window.form().set_parameters(parameters);
    window.show();
    QApplication::processEvents();
    auto* menu = window.findChild<QMenu*>(QStringLiteral("poster_objects"));
    REQUIRE(menu);
    auto many = parameters;
    auto objects = read_sky_object_list(parameters.text("objects"));
    for (int i = 2; i < 40; ++i) {
        auto extra = objects.front();
        extra.designation = "NGC " + std::to_string(i);
        extra.other_designations.clear();
        extra.name.clear();
        extra.position.ra += 0.001 * i;
        objects.push_back(extra);
    }
    many.set("objects", write_sky_object_list(objects));
    window.form().set_parameters(many);
    menu->aboutToShow();
    REQUIRE(menu->actions().size() == 1);
    auto* search = menu->findChild<QLineEdit*>(QStringLiteral("poster_search"));
    auto* matches = menu->findChild<QListWidget*>();
    REQUIRE(search);
    REQUIRE(matches);
    search->setText(QStringLiteral("ngc39"));
    REQUIRE(matches->currentItem());
    CHECK(matches->currentItem()->text() == QStringLiteral("NGC 39"));
    search->setText(QStringLiteral("M1"));
    REQUIRE(matches->currentItem());
    CHECK(matches->currentItem()->text().contains(QStringLiteral("Crab")));
    search->returnPressed();
    CHECK(std::abs(window.form().parameters().real("poster_x") - 26.0) < 1e-6);
    window.form().set_parameters(parameters);
    menu->aboutToShow();
    REQUIRE(menu->actions().size() == 1);
    REQUIRE(menu->actions().front()->text().contains(QStringLiteral("M 1")));
    menu->actions().front()->trigger();
    REQUIRE(window.preview_on());
    REQUIRE(wait_until([&] { return !session.preview_busy(); }));
    REQUIRE(session.shown().preview_result);
    const auto preview_solution = read_world_coordinates(session.shown_sky_grid()).solution;
    REQUIRE(preview_solution);
    const auto preview_frame = poster_view(image, image.metadata(), window.form().parameters());
    REQUIRE(preview_frame);
    CHECK(angular_distance(preview_solution->pixel_to_sky(preview_frame->middle),
                           solution.reference) < 1e-8);
    auto current = [&] { return window.form().parameters(); };
    CHECK(std::abs(current().real("poster_x") - 26.0) < 1e-6);
    CHECK(std::abs(current().real("poster_y") - 38.75) < 1e-6);
    const auto drag = [&](QPointF from, QPointF to, bool cancel = false) {
        const auto press = view.widget_point_of(from);
        const auto end = view.widget_point_of(to);
        QMouseEvent down(QEvent::MouseButtonPress, press, view.mapToGlobal(press), Qt::LeftButton,
                         Qt::LeftButton, Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove, end, view.mapToGlobal(end), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, end, view.mapToGlobal(end), Qt::LeftButton,
                       Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &down);
        QApplication::sendEvent(&view, &move);
        if (cancel) {
            QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QApplication::sendEvent(&view, &escape);
        }
        QApplication::sendEvent(&view, &up);
    };
    const auto mouse = [&](QEvent::Type type, QPointF where, Qt::MouseButton button,
                           Qt::MouseButtons buttons) {
        const auto at = view.widget_point_of(where);
        QMouseEvent event(type, at, view.mapToGlobal(at), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&view, &event);
    };
    drag({500, 300}, {500, 300});
    mouse(QEvent::MouseButtonDblClick, {500, 300}, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, {540, 276}, Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, {540, 276}, Qt::LeftButton, Qt::NoButton);
    CHECK(std::abs(current().real("poster_x") - 22.0) < 1e-6);
    CHECK(std::abs(current().real("poster_y") - 41.75) < 1e-6);
    // Simulate expiry of the idle timer before the worker result can be delivered.
    QPointer<QWidget> draft = view.findChild<QWidget*>(QStringLiteral("poster_feedback"));
    REQUIRE(draft);
    REQUIRE(session.preview_busy());
    REQUIRE(draft->isVisible());
    auto* expiry = draft->findChild<QTimer*>();
    REQUIRE(expiry);
    REQUIRE(QMetaObject::invokeMethod(expiry, "timeout", Qt::DirectConnection));
    QApplication::sendPostedEvents(draft, QEvent::DeferredDelete);
    REQUIRE(draft);
    CHECK(draft->isVisible());
    REQUIRE(wait_until([&] { return !session.preview_busy(); }));
    CHECK((!draft || !draft->isVisible()));
    const auto placed = current();
    mouse(QEvent::MouseButtonPress, {500, 300}, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, {540, 276}, Qt::NoButton, Qt::NoButton);
    mouse(QEvent::MouseButtonRelease, {540, 276}, Qt::LeftButton, Qt::NoButton);
    CHECK(placed == current());
    drag({500, 300}, {570, 276}, true);
    CHECK(placed == current());
    auto* edit = window.findChild<QCheckBox*>(QStringLiteral("poster_edit"));
    REQUIRE(edit);
    REQUIRE(edit->isChecked());
    edit->click();
    drag({500, 300}, {530, 290});
    CHECK(placed == current());
    edit->click();
    const auto before = poster_view(image, image.metadata(), current());
    REQUIRE(before);
    const auto at = view.widget_point_of({600, 300});
    const double scale = view.scale();
    QWheelEvent wheel(at, view.mapToGlobal(at), {}, {0, 120}, Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(&view, &wheel);
    const auto after = poster_view(image, image.metadata(), current());
    REQUIRE(after);
    CHECK(after->zoom > before->zoom);
    CHECK(view.scale() == scale);
    CHECK(std::abs(after->centre.x + (600 - after->middle.x) / after->zoom - before->centre.x -
                   (600 - before->middle.x)) < 1e-6);
    const auto saved = current();
    window.findChild<QPushButton*>(QStringLiteral("poster_fit"))->click();
    CHECK(current().real("poster_zoom") == 0.0);
    CHECK_FALSE(window.form().findChild<QDoubleSpinBox*>(QStringLiteral("poster_x"))->isEnabled());
    const auto fitted = poster_view(image, image.metadata(), current());
    REQUIRE(fitted);
    drag({500, 300}, {520, 300});
    CHECK(std::abs(current().real("poster_zoom") - fitted->zoom * 100.0) < 1e-6);
    window.findChild<QPushButton*>(QStringLiteral("poster_reset"))->click();
    CHECK(current() == parameters);
    window.set_preview(false);
    window.hide();
    REQUIRE(session.add_adjustment_layer(nullptr, process, saved));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const auto layer = session.document().active_layer();
    ProcessWindow bound(process, devices);
    bound.bind_to_adjustment_layer(session, layer);
    bound.show();
    REQUIRE(wait_until([&] { return bound.layer_input() && bound.layer_input()->image(); }));
    REQUIRE(bound.form().parameters() == saved);
    drag({500, 300}, {465, 300});
    const auto changed = bound.form().parameters();
    REQUIRE(changed.real("poster_x") > saved.real("poster_x"));
    bound.settle();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(*session.document().layer(layer).parameters() == changed);
}
