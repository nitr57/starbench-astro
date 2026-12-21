// SPDX-License-Identifier: GPL-3.0-or-later

// Process icons of Plate Solve (command_icons.h, plate_solve_window.h): the declaration and the
// file format with every setting, older files, the words about an icon, Keep as Icon in the
// window with what the image gave left to the image, the icon opened again and dropped on the
// window, and the icon applied to an image on every way there (Apply in the menu, Apply Selected
// in Order among other icons, dropped on an image window) with the icon's settings, a failure,
// a refusal and Cancel. The solves run on a synthetic field with a local catalogue of its sky,
// with online queries off, as in plate_solve_test.cpp.

#include "app_test_support.h"
#include "catalogue_settings.h"
#include "catalogue_test_support.h"
#include "command_icons.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "plate_solve.h"
#include "plate_solve_window.h"
#include "plate_test_support.h"
#include "process_catalogue.h"
#include "process_icon_file.h"
#include "process_icon_handle.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_symbols.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalSpy>
#include <QStatusBar>
#include <QThreadPool>

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using starbench::ImageMetadata;
using starbench::ParameterSet;
using starbench::app::find_icon_command;
using starbench::app::IconCommand;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::PlateSolveCommand;
using starbench::app::PlateSolveWindow;
using starbench::app::ProcessIcon;
using starbench::app::ProcessIconReading;
using starbench::app::ProcessIcons;
using starbench::app::ProcessIconWorkspace;
using starbench::app::read_process_icons;
using starbench::app::write_process_icons;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

const IconCommand& plate_solve_command() { return *find_icon_command("plate_solve"); }

void place(ProcessIcons& icons, ProcessIcons::Id id, QPoint position) {
    const std::pair<ProcessIcons::Id, QPoint> where{id, position};
    icons.move(std::span(&where, 1));
}

/// An icon of Plate Solve with every setting other than a new window's.
ProcessIcon changed_icon() {
    ProcessIcon icon = ProcessIcon::with_defaults(plate_solve_command());
    icon.parameters.set("scale", std::string("optics"));
    icon.parameters.set("focal_length", 1000.0);
    icon.parameters.set("pixel_size", 4.63);
    icon.parameters.set("search_radius", 5.5);
    icon.parameters.set("distortion_order", std::string("order_4"));
    icon.parameters.set("blind", std::string("always"));
    icon.fields[QStringLiteral("right_ascension")] = QStringLiteral("05 35 17.3");
    icon.fields[QStringLiteral("declination")] = QStringLiteral("-05 23 28");
    icon.name = QStringLiteral("Orion at 1000 mm");
    icon.position = QPoint(30, 40);
    return icon;
}

/// Drags the data over the widget and drops it there, as Qt delivers a drag and drop; returns
/// whether the drop was accepted.
bool drag_and_drop(QWidget& target, const QMimeData& data, QPoint point = {10, 10}) {
    QDragEnterEvent enter(point, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(&target, &enter);
    if (!enter.isAccepted()) {
        return false;
    }
    QDragMoveEvent move(point, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton,
                        Qt::NoModifier);
    QApplication::sendEvent(&target, &move);
    if (!move.isAccepted()) {
        return false;
    }
    QDropEvent drop(QPointF(point), Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(&target, &drop);
    return drop.isAccepted();
}

/// A main window with two images open: the synthetic field of plate_solve_test.cpp (RA 150, Dec
/// +30, 2 arcsec/pixel, turned by 30 degrees, whose header points 0.1 degrees off) as "field",
/// and the same field as "other" with another header (another centre and other optics, or none),
/// and a local catalogue of its sky as the program's catalogue, with online queries off. The
/// first image is the active one.
struct Fixture {
    explicit Fixture(const char* name, bool other_has_header = true)
        : directory(starbench::test::fresh_directory(std::string("app_plate_solve_icon_") + name)),
          settings(QStringLiteral("plate-solve-icon-") + QString::fromLatin1(name)) {
        starbench::test::FieldSpec spec;
        spec.rotation = 30.0;
        spec.seed = 9;
        starbench::test::SyntheticField field = starbench::test::make_field(spec);
        field.image.metadata().keywords = {{"OBJCTRA", std::string("10 00 20"), ""},
                                           {"OBJCTDEC", std::string("+30 05 00"), ""},
                                           {"FOCALLEN", 400.0, ""},
                                           {"XPIXSZ", 4.0, ""},
                                           {"DATE-OBS", std::string("2024-03-01T22:00:00"), ""}};
        starbench::save_image(field.image, directory / "field.fits");
        if (other_has_header) {
            field.image.metadata().keywords = {{"OBJCTRA", std::string("09 59 40"), ""},
                                               {"OBJCTDEC", std::string("+29 57 00"), ""},
                                               {"FOCALLEN", 800.0, ""},
                                               {"XPIXSZ", 8.0, ""}};
        } else {
            field.image.metadata().keywords.clear();
        }
        starbench::save_image(field.image, directory / "other.fits");
        starbench::test::FakeArchive archive(field.sky);
        starbench::CatalogueBuildRequest request;
        request.centre = spec.centre;
        request.radius = 1.0;
        request.magnitude_limit = 20.0;
        starbench::build_local_catalogue(directory / "catalogue", request, archive);
        starbench::app::CatalogueChoice choice;
        choice.online = starbench::app::OnlineCatalogueAccess::never;
        choice.local_folder = text_of(directory / "catalogue");
        starbench::app::store_catalogue_choice(settings.store, choice);

        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        window.open_files({text_of(directory / "field.fits")});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        window.open_files({text_of(directory / "other.fits")});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 2);
        window.activate(&field_image());
        REQUIRE(window.active_image_window() == &field_image());
    }

    [[nodiscard]] ImageWindow& field_image() const { return *window.image_windows().front(); }
    [[nodiscard]] ImageWindow& other_image() const { return *window.image_windows().back(); }
    [[nodiscard]] PlateSolveCommand& command() const { return window.plate_solve(); }
    [[nodiscard]] ProcessIconWorkspace& workspace() const { return window.process_icons(); }
    [[nodiscard]] ProcessIcons& icons() const { return window.process_icons().icons(); }

    /// Opens the window of Plate Solve for the active image.
    PlateSolveWindow& open_window() {
        PlateSolveWindow* solve_window = command().open_window();
        REQUIRE(solve_window != nullptr);
        return *solve_window;
    }

    /// Waits until the run of icons has ended and the image is idle.
    void wait_for_run(const QSignalSpy& finished, qsizetype count, const ImageWindow& image) {
        REQUIRE(wait_until([&] { return finished.count() == count; }));
        REQUIRE(wait_until([&] { return !image.session().busy(); }));
        REQUIRE_FALSE(command().running());
    }

    [[nodiscard]] static std::optional<starbench::WorldCoordinates>
    solution(const ImageWindow& image) {
        return starbench::read_world_coordinates(image.session().document().metadata()).solution;
    }

    static void undo(ImageWindow& image) {
        image.session().undo(nullptr);
        REQUIRE(wait_until([&] { return !image.session().busy(); }));
        REQUIRE_FALSE(solution(image));
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

} // namespace

TEST_CASE("plate solve icons: the declaration, the file and older files",
          "[app][process_icons][command_icons][plate_solve]") {
    const IconCommand& command = plate_solve_command();
    CHECK(command.applies_to_image);
    CHECK(starbench::app::find_command("plate_solve") != nullptr);
    CHECK(starbench::find_process("plate_solve") == nullptr);
    CHECK(starbench::app::has_process_symbol("plate_solve"));
    CHECK(command.label() == QStringLiteral("Plate Solve"));
    const auto& declaration = command.declaration();
    CHECK(declaration.identifier == "plate_solve");
    std::vector<std::string> identifiers;
    for (const auto& parameter : declaration.parameters) {
        identifiers.push_back(parameter.identifier);
    }
    CHECK(identifiers == std::vector<std::string>{"scale", "pixel_scale", "focal_length",
                                                  "pixel_size", "search_radius", "distortion_order",
                                                  "blind"});
    REQUIRE(command.fields.size() == 2);
    CHECK(command.find_field(QStringLiteral("right_ascension")) != nullptr);
    CHECK(command.find_field(QStringLiteral("declination")) != nullptr);
    // A new window's settings: everything from the image, the radius and order of a new window.
    const ProcessIcon standard = ProcessIcon::with_defaults(command);
    CHECK(standard.parameters.choice("scale") == "image");
    CHECK(standard.parameters.real("search_radius") == 2.0);
    CHECK(standard.parameters.choice("distortion_order") == "order_2");
    CHECK(standard.parameters.choice("blind") == "when_needed");
    CHECK(standard.fields.at(QStringLiteral("right_ascension")).isEmpty());

    // Round trip with every setting, with an icon of a process after it.
    ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.125);
    const std::vector<ProcessIcon> icons{
        changed_icon(),
        ProcessIcon{&process("midtone_stretch"), midtone, QStringLiteral("M"), QPoint(5, 6)}};
    const QByteArray text = write_process_icons(icons);
    const ProcessIconReading reading = read_process_icons(text);
    INFO("problems: " << reading.problems.join(QStringLiteral(" | ")).toStdString());
    CHECK(reading.problems.isEmpty());
    REQUIRE(reading.icons.size() == 2);
    const ProcessIcon& read = reading.icons.front();
    CHECK(read.command == &command);
    CHECK(read.process == nullptr);
    CHECK(read.parameters == icons.front().parameters);
    CHECK(read.fields == icons.front().fields);
    CHECK(read.name == icons.front().name);
    CHECK(read.position == icons.front().position);
    CHECK(reading.icons[1].parameters == midtone);

    // In the file: the command form of version 1.2, every option as text and both fields.
    const QJsonObject root = QJsonDocument::fromJson(text).object();
    CHECK(root.value(QStringLiteral("format_version")).toString() == QStringLiteral("1.5"));
    const QJsonObject object = root.value(QStringLiteral("icons")).toArray().at(0).toObject();
    CHECK(object.value(QStringLiteral("command")).toString() == QStringLiteral("plate_solve"));
    CHECK_FALSE(object.contains(QStringLiteral("process")));
    const QJsonObject options = object.value(QStringLiteral("parameters")).toObject();
    CHECK(options.size() == 7);
    CHECK(options.value(QStringLiteral("blind")).toString() == QStringLiteral("always"));
    CHECK(options.value(QStringLiteral("scale")).toString() == QStringLiteral("optics"));
    CHECK(options.value(QStringLiteral("focal_length")).toString() == QStringLiteral("1000"));
    CHECK(options.value(QStringLiteral("distortion_order")).toString() ==
          QStringLiteral("order_4"));
    const QJsonObject fields = object.value(QStringLiteral("fields")).toObject();
    CHECK(fields.value(QStringLiteral("right_ascension")).toString() ==
          QStringLiteral("05 35 17.3"));
    CHECK(fields.size() == 2);

    // A file as version 1.2 was written before: Calibration and a process, read as before.
    const QByteArray earlier = R"({
    "format": "starbench-process-icons",
    "format_version": "1.2",
    "icons": [
        {"command": "integration", "fields": {"weight_keyword": "NOISE00"}, "name": "Stack",
         "parameters": {}},
        {"name": "Gentle stretch", "parameters": {"midtone": "0.15"},
         "position": {"x": 10, "y": 20}, "process": "midtone_stretch"}
    ],
    "program_version": "0.1.1"
})";
    const ProcessIconReading earlier_reading = read_process_icons(earlier);
    CHECK(earlier_reading.problems.isEmpty());
    REQUIRE(earlier_reading.icons.size() == 2);
    CHECK(earlier_reading.icons[0].identifier() == "integration");
    CHECK(earlier_reading.icons[1].parameters.real("midtone") == 0.15);
    const QByteArray version_1_1 = R"({
    "format": "starbench-process-icons",
    "format_version": "1.1",
    "icons": [{"name": "Gentle stretch", "parameters": {"midtone": "0.15"},
               "process": "midtone_stretch", "removed_part": "discarded"}]
})";
    const ProcessIconReading old_reading = read_process_icons(version_1_1);
    CHECK(old_reading.problems.isEmpty());
    CHECK(old_reading.icons.size() == 1);

    // Options and fields that a file leaves out are a new window's; wrong ones leave the icon
    // out with the reason.
    const QByteArray partial = R"({
    "format": "starbench-process-icons",
    "format_version": "1.2",
    "icons": [
        {"command": "plate_solve", "name": "Wide", "parameters": {"search_radius": "10"}},
        {"command": "plate_solve", "name": "Odd", "parameters": {"distortion_order": "order_1"}},
        {"command": "plate_solve", "name": "Long", "fields": {"declination": "%1"}}
    ]
})";
    const ProcessIconReading partial_reading = read_process_icons(
        QString::fromLatin1(partial).arg(QString(101, QLatin1Char('1'))).toUtf8());
    REQUIRE(partial_reading.icons.size() == 1);
    CHECK(partial_reading.icons[0].parameters.real("search_radius") == 10.0);
    CHECK(partial_reading.icons[0].parameters.choice("scale") == "image");
    CHECK(partial_reading.icons[0].fields.at(QStringLiteral("declination")).isEmpty());
    REQUIRE(partial_reading.problems.size() == 2);
    CHECK(partial_reading.problems[0].contains(QStringLiteral("\"Odd\"")));
    CHECK(partial_reading.problems[0].contains(QStringLiteral("Distortion order")));
    CHECK(partial_reading.problems[1].contains(QStringLiteral("longer than 100 characters")));
}

TEST_CASE("plate solve icons: described in words, with what comes from the image",
          "[app][process_icons][command_icons][plate_solve]") {
    ProcessIcon icon = ProcessIcon::with_defaults(plate_solve_command());
    QString description = starbench::app::process_icon_description(icon);
    INFO(description.toStdString());
    CHECK(description.contains(QStringLiteral("Plate Solve with every setting at its default")));
    CHECK(description.contains(
        QStringLiteral("The centre and the scale come from the image it is applied to")));
    CHECK_FALSE(description.contains(QStringLiteral("works on files")));

    icon.name = QStringLiteral("Wide search");
    icon.parameters.set("search_radius", 6.0);
    icon.parameters.set("distortion_order", std::string("order_3"));
    icon.parameters.set("scale", std::string("pixel_scale"));
    icon.parameters.set("pixel_scale", 1.25);
    description = starbench::app::process_icon_description(icon);
    CHECK(description.contains(QStringLiteral("Search radius: 6 ° instead of 2 °")));
    CHECK(description.contains(QStringLiteral("Distortion order: 3 instead of 2")));
    CHECK(description.contains(QStringLiteral("Scale: Pixel scale instead of From the image")));
    CHECK(description.contains(QStringLiteral("The centre comes from the image")));

    icon.fields[QStringLiteral("right_ascension")] = QStringLiteral("10 00 00");
    icon.fields[QStringLiteral("declination")] = QStringLiteral("+30 00 00");
    description = starbench::app::process_icon_description(icon);
    CHECK(description.contains(QStringLiteral("Right ascension: “10 00 00”")));
    CHECK_FALSE(description.contains(QStringLiteral("come from the image")));
    CHECK_FALSE(description.contains(QStringLiteral("comes from the image")));
    const QString summary = starbench::app::process_icon_summary(icon);
    CHECK(summary.startsWith(QStringLiteral("Wide search: Plate Solve with ")));
    CHECK(summary.contains(QStringLiteral("Declination: “+30 00 00”")));
}

TEST_CASE("plate solve icons: kept from the window, opened again, what the image gave stays the "
          "image's",
          "[app][process_icons][command_icons][plate_solve]") {
    Fixture fixture("keep");
    ProcessIconWorkspace& workspace = fixture.workspace();
    ProcessIcons& icons = fixture.icons();
    PlateSolveWindow* window = &fixture.open_window();
    REQUIRE(window->keep_button() != nullptr);
    CHECK(window->keep_button()->text() == QStringLiteral("Keep as Icon"));
    CHECK(window->right_ascension_field()->text() == QStringLiteral("10:00:20.0"));
    CHECK(window->scale_mode() == PlateSolveWindow::ScaleMode::optics);

    // As the header filled it: the centre and the scale stay the image's.
    window->radius_field()->setValue(3.5);
    window->order_box()->setCurrentIndex(window->order_box()->findData(3));
    window->keep_button()->click();
    REQUIRE(icons.size() == 1);
    const ProcessIcons::Id from_image = icons.entries().front().id;
    const ProcessIcon image_icon = icons.find(from_image)->icon;
    CHECK(image_icon.command == &plate_solve_command());
    CHECK(image_icon.name == QStringLiteral("Plate Solve"));
    CHECK(image_icon.fields.at(QStringLiteral("right_ascension")).isEmpty());
    CHECK(image_icon.fields.at(QStringLiteral("declination")).isEmpty());
    CHECK(image_icon.parameters.choice("scale") == "image");
    // The numbers of a scale from the image are not kept: a new window's.
    CHECK(image_icon.parameters.real("focal_length") == 500.0);
    CHECK(image_icon.parameters.real("search_radius") == 3.5);
    CHECK(image_icon.parameters.choice("distortion_order") == "order_3");
    CHECK(icons.selected(from_image));
    CHECK(fixture.window.statusBar()->currentMessage().contains(QStringLiteral("Kept as")));
    REQUIRE(fixture.window.floating_window_of(window) != nullptr);
    CHECK(fixture.window.floating_window_of(window)->isVisible());

    // The centre and the scale the user gave are kept.
    window->right_ascension_field()->setText(QStringLiteral("150.1"));
    window->declination_field()->setText(QStringLiteral("+30 01 00"));
    window->choose_scale_mode(PlateSolveWindow::ScaleMode::pixel_scale);
    window->scale_field()->setValue(2.05);
    window->radius_field()->setValue(1.5);
    window->order_box()->setCurrentIndex(window->order_box()->findData(0));
    window->keep_button()->click();
    REQUIRE(icons.size() == 2);
    const ProcessIcons::Id given = icons.entries().back().id;
    const ProcessIcon given_icon = icons.find(given)->icon;
    CHECK(given_icon.name == QStringLiteral("Plate Solve 2"));
    CHECK(given_icon.fields.at(QStringLiteral("right_ascension")) == QStringLiteral("150.1"));
    CHECK(given_icon.fields.at(QStringLiteral("declination")) == QStringLiteral("+30 01 00"));
    CHECK(given_icon.parameters.choice("scale") == "pixel_scale");
    CHECK(given_icon.parameters.real("pixel_scale") == 2.05);
    CHECK(given_icon.parameters.real("search_radius") == 1.5);
    CHECK(given_icon.parameters.choice("distortion_order") == "none");
    // Optics and unknown, the user's too.
    window->choose_scale_mode(PlateSolveWindow::ScaleMode::optics);
    window->focal_length_field()->setValue(420.0);
    CHECK(window->icon().parameters.choice("scale") == "optics");
    CHECK(window->icon().parameters.real("focal_length") == 420.0);
    CHECK(window->icon().parameters.real("pixel_size") == 4.0);
    window->choose_scale_mode(PlateSolveWindow::ScaleMode::unknown);
    CHECK(window->icon().parameters.choice("scale") == "unknown");
    // The handle's drag carries the icon.
    const std::unique_ptr<QMimeData> dragged(window->keep_button()->mime_data());
    const ProcessIconReading carried = read_process_icons(
        dragged->data(QString::fromLatin1(starbench::app::process_icon_mime_type)));
    REQUIRE(carried.icons.size() == 1);
    CHECK(carried.icons.front().command == &plate_solve_command());

    // Opened again: the icon's settings replace the window's, and the status line says so.
    fixture.window.statusBar()->clearMessage();
    CHECK(workspace.open_window(given) == window);
    CHECK(window->right_ascension_field()->text() == QStringLiteral("150.1"));
    CHECK(window->declination_field()->text() == QStringLiteral("+30 01 00"));
    CHECK(window->scale_mode() == PlateSolveWindow::ScaleMode::pixel_scale);
    CHECK(window->scale_field()->value() == 2.05);
    CHECK(window->radius_field()->value() == 1.5);
    CHECK(window->order_box()->currentData().toInt() == 0);
    CHECK(window->icon().parameters == given_icon.parameters);
    CHECK(window->icon().fields == given_icon.fields);
    CHECK(fixture.window.statusBar()->currentMessage().contains(
        QStringLiteral("replaced the settings of the open window of Plate Solve")));
    // The icon that leaves them to the image takes the image's centre and scale again.
    CHECK(workspace.open_window(from_image) == window);
    CHECK(window->right_ascension_field()->text() == QStringLiteral("10:00:20.0"));
    CHECK(window->declination_field()->text() == QStringLiteral("+30:05:00"));
    CHECK(window->scale_mode() == PlateSolveWindow::ScaleMode::optics);
    CHECK(window->focal_length_field()->value() == 400.0);
    CHECK(window->radius_field()->value() == 3.5);
    CHECK(window->order_box()->currentData().toInt() == 3);
    CHECK(window->icon().parameters == image_icon.parameters);
    CHECK(window->icon().fields == image_icon.fields);
    const auto job = window->job();
    REQUIRE(job);
    CHECK(job->distortion_order == 3);

    // On another image the same icon takes that image's centre and optics, not the first's.
    fixture.window.activate(&fixture.other_image());
    REQUIRE(window->target() == fixture.other_image().session().name());
    window->right_ascension_field()->setText(QStringLiteral("1 00 00"));
    window->choose_scale_mode(PlateSolveWindow::ScaleMode::unknown);
    workspace.open_window(from_image);
    CHECK(window->right_ascension_field()->text() == QStringLiteral("09:59:40.0"));
    CHECK(window->declination_field()->text() == QStringLiteral("+29:57:00"));
    CHECK(window->scale_mode() == PlateSolveWindow::ScaleMode::optics);
    CHECK(window->focal_length_field()->value() == 800.0);
    CHECK(window->pixel_size_field()->value() == 8.0);
    // That window kept as an icon again leaves them to the image as well.
    CHECK(window->icon().fields == image_icon.fields);
    CHECK(window->icon().parameters == image_icon.parameters);
    // An icon with a centre given keeps it on every image.
    workspace.open_window(given);
    CHECK(window->right_ascension_field()->text() == QStringLiteral("150.1"));

    // Closed, a double-click on the icon opens the window with its settings.
    fixture.window.activate(&fixture.field_image());
    fixture.window.floating_window_of(window)->close();
    REQUIRE(wait_until([&] { return fixture.command().window() == nullptr; }));
    starbench::app::ProcessIconLayer& layer = workspace.layer();
    const QPoint centre = icons.shown_rect(*icons.find(given)).center();
    QMouseEvent twice(QEvent::MouseButtonDblClick, QPointF(centre),
                      layer.mapToGlobal(QPointF(centre)), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(&layer, &twice);
    window = fixture.command().window();
    REQUIRE(window != nullptr);
    CHECK(window->icon().fields == given_icon.fields);
    CHECK(window->icon().parameters == given_icon.parameters);

    // Dropped on the window, floating or minimised, it loads there.
    window->radius_field()->setValue(9.0);
    const std::unique_ptr<QMimeData> data(workspace.layer().mime_data({given}));
    CHECK(drag_and_drop(*fixture.window.floating_window_of(window), *data));
    CHECK(window->radius_field()->value() == given_icon.parameters.real("search_radius"));
    window->radius_field()->setValue(9.0);
    QMdiSubWindow* minimised = fixture.window.minimise_process_window(window);
    REQUIRE(minimised != nullptr);
    CHECK(drag_and_drop(*minimised, *data));
    CHECK(window->radius_field()->value() == given_icon.parameters.real("search_radius"));

    // Renamed, duplicated, deleted, selected, saved and loaded as every icon.
    CHECK(icons.rename(given, QStringLiteral("M82 at 2 arcsec")));
    const auto copies = icons.duplicate(std::vector<ProcessIcons::Id>{given});
    REQUIRE(copies.size() == 1);
    const ProcessIcon& copy = icons.find(copies.front())->icon;
    CHECK(copy.name == QStringLiteral("M82 at 2 arcsec (copy)"));
    CHECK(copy.parameters == given_icon.parameters);
    CHECK(copy.fields == given_icon.fields);
    icons.set_selection(std::vector<ProcessIcons::Id>{given, copies.front()});
    CHECK(icons.selection().size() == 2);
    icons.remove(std::vector<ProcessIcons::Id>{copies.front()});
    CHECK(icons.selection() == std::vector<ProcessIcons::Id>{given});
    const QString file = text_of(fixture.directory / "solve.sbicons");
    CHECK(icons.save(file, std::vector<ProcessIcons::Id>{given}).isEmpty());
    const ProcessIconReading loaded = icons.load(file);
    CHECK(loaded.problems.isEmpty());
    REQUIRE(icons.selection().size() == 1);
    const ProcessIcon& again = icons.find(icons.selection().front())->icon;
    CHECK(again.name == QStringLiteral("M82 at 2 arcsec"));
    CHECK(again.parameters == given_icon.parameters);
    CHECK(again.fields == given_icon.fields);

    // Its menu opens it, and applies it to the active image.
    std::unique_ptr<QMenu> menu(workspace.context_menu({given}));
    QAction* open = menu->findChild<QAction*>(QStringLiteral("open_icon"));
    REQUIRE(open != nullptr);
    CHECK(menu->defaultAction() == open);
    QAction* apply = menu->findChild<QAction*>(QStringLiteral("apply_icons"));
    REQUIRE(apply != nullptr);
    CHECK(apply->isEnabled());
    CHECK(apply->text() ==
          QStringLiteral("&Apply to %1").arg(fixture.field_image().session().name()));
}

TEST_CASE("plate solve icons: applied to an image, it solves it with the icon's settings",
          "[app][process_icons][command_icons][plate_solve]") {
    Fixture fixture("apply");
    ProcessIconWorkspace& workspace = fixture.workspace();
    ProcessIcons& icons = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    ImageWindow& field = fixture.field_image();
    ImageWindow& other = fixture.other_image();

    // The centre and the scale from the image, the distortion order of the icon (not the
    // window's 2).
    ProcessIcon icon = ProcessIcon::with_defaults(plate_solve_command());
    icon.name = QStringLiteral("Solve with order 3");
    icon.parameters.set("distortion_order", std::string("order_3"));
    icon.position = QPoint(10, 10);
    const ProcessIcons::Id solve = icons.add(icon);

    // Apply from the menu, without the window open: it opens, runs and shows the result.
    REQUIRE(fixture.command().window() == nullptr);
    const std::size_t steps = field.session().document().history().size();
    {
        std::unique_ptr<QMenu> menu(workspace.context_menu({solve}));
        QAction* apply = menu->findChild<QAction*>(QStringLiteral("apply_icons"));
        REQUIRE(apply != nullptr);
        REQUIRE(apply->isEnabled());
        apply->trigger();
    }
    PlateSolveWindow* window = fixture.command().window();
    REQUIRE(window != nullptr);
    CHECK(fixture.command().running());
    CHECK(window->running());
    CHECK(window->cancel_button()->isEnabled());
    CHECK(window->target() == field.session().name());
    CHECK(window->order_box()->currentData().toInt() == 3);
    fixture.wait_for_run(finished, 1, field);
    INFO(workspace.last_message().toStdString());
    CHECK(finished.at(0).at(0).toBool());
    CHECK(workspace.last_message() == QStringLiteral("The icon \"Solve with order 3\" was applied "
                                                     "to %1.")
                                          .arg(field.session().name()));
    CHECK_FALSE(window->result_failed());
    CHECK(window->result_text().contains(QStringLiteral("Distortion: SIP of order 3")));
    CHECK(window->result_text().contains(QStringLiteral("Centre: RA 10:00:00.0")));
    const auto solved = Fixture::solution(field);
    REQUIRE(solved);
    CHECK(solved->distortion.a.order() == 3);
    const starbench::Document& document = field.session().document();
    REQUIRE(document.history().size() == steps + 1);
    CHECK(document.history().back().kind == starbench::StepKind::set_metadata);
    CHECK(document.history().back().description == "Plate Solve");
    Fixture::undo(field);

    // Apply Selected in Order, before an icon of a process: the solve, then the stretch.
    ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.4);
    const ProcessIcons::Id stretch = fixture.window.add_process_icon(
        process("midtone_stretch"), midtone, QStringLiteral("Stretch"));
    place(icons, stretch, QPoint(400, 10));
    const std::size_t before_order = document.history_position();
    CHECK(workspace.apply_to_active({stretch, solve}));
    fixture.wait_for_run(finished, 2, field);
    INFO(workspace.last_message().toStdString());
    CHECK(finished.at(1).at(0).toBool());
    CHECK(workspace.last_message().contains(
        QStringLiteral("These icons were applied to %1 in order: \"Solve with order 3\", "
                       "\"Stretch\".")
            .arg(field.session().name())));
    REQUIRE(document.history_position() == before_order + 2);
    CHECK(document.history()[before_order].description == "Plate Solve");
    CHECK(Fixture::solution(field));
    field.session().undo(nullptr);
    REQUIRE(wait_until([&] { return !field.session().busy(); }));
    Fixture::undo(field);

    // Dropped on the image window that is not the active one: that image becomes the active
    // one and is solved, with the centre and the scale of its own header.
    fixture.window.activate(&field);
    const std::unique_ptr<QMimeData> data(workspace.layer().mime_data({solve}));
    auto* sub = qobject_cast<QMdiSubWindow*>(other.parentWidget());
    REQUIRE(sub != nullptr);
    CHECK(drag_and_drop(*sub, *data));
    CHECK(fixture.window.active_image_window() == &other);
    CHECK(window->target() == other.session().name());
    CHECK(window->right_ascension_field()->text() == QStringLiteral("09:59:40.0"));
    CHECK(window->focal_length_field()->value() == 800.0);
    fixture.wait_for_run(finished, 3, other);
    INFO(workspace.last_message().toStdString());
    CHECK(finished.at(2).at(0).toBool());
    CHECK(Fixture::solution(other));
    CHECK_FALSE(Fixture::solution(field));

    // The handle of the window dragged onto an image applies the window's settings there.
    Fixture::undo(other);
    const std::unique_ptr<QMimeData> handle(window->keep_button()->mime_data());
    CHECK(drag_and_drop(*qobject_cast<QMdiSubWindow*>(field.parentWidget()), *handle));
    fixture.wait_for_run(finished, 4, field);
    CHECK(finished.at(3).at(0).toBool());
    CHECK(Fixture::solution(field));
}

TEST_CASE("plate solve icons: a failure, a refusal and Cancel, as the window reports them",
          "[app][process_icons][command_icons][plate_solve]") {
    Fixture fixture("failure", false);
    ProcessIconWorkspace& workspace = fixture.workspace();
    ProcessIcons& icons = fixture.icons();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    ImageWindow& field = fixture.field_image();
    ImageWindow& other = fixture.other_image();
    const std::size_t steps = field.session().document().history().size();

    // Away from the field without a search: no match, said in the window as Run says it, and
    // by the run, which applies nothing after it.
    ProcessIcon away = ProcessIcon::with_defaults(plate_solve_command());
    away.name = QStringLiteral("Away");
    away.fields[QStringLiteral("right_ascension")] = QStringLiteral("150.6");
    away.fields[QStringLiteral("declination")] = QStringLiteral("+30 05 00");
    away.parameters.set("search_radius", 0.0);
    away.position = QPoint(10, 10);
    const ProcessIcons::Id away_id = icons.add(away);
    ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.4);
    const ProcessIcons::Id stretch = fixture.window.add_process_icon(
        process("midtone_stretch"), midtone, QStringLiteral("Stretch"));
    place(icons, stretch, QPoint(400, 10));
    CHECK(workspace.apply_to_active({away_id, stretch}));
    fixture.wait_for_run(finished, 1, field);
    CHECK_FALSE(finished.at(0).at(0).toBool());
    PlateSolveWindow* window = fixture.command().window();
    REQUIRE(window != nullptr);
    INFO(workspace.last_message().toStdString());
    CHECK(window->result_failed());
    CHECK(window->result_text().contains(QStringLiteral("was not solved: no match within "
                                                        "0.00 degrees")));
    CHECK(workspace.last_message().contains(
        QStringLiteral("Step 1 of 2, the icon \"Away\" (Plate Solve), was not applied to %1: ")
            .arg(field.session().name())));
    CHECK(workspace.last_message().contains(window->result_text()));
    CHECK(workspace.last_message().contains(QStringLiteral("Not applied after it: \"Stretch\"")));
    CHECK(field.session().document().history().size() == steps);

    // An image without a centre in its header, and an icon that leaves the centre to the image
    // with blind solving off: refused before anything runs, with the window's words.
    ProcessIcon from_image = ProcessIcon::with_defaults(plate_solve_command());
    from_image.name = QStringLiteral("From the image");
    from_image.parameters.set("blind", std::string("off"));
    const ProcessIcons::Id from_image_id = icons.add(from_image);
    fixture.window.activate(&other);
    CHECK_FALSE(workspace.apply_to_active({from_image_id}));
    REQUIRE(finished.size() == 2);
    CHECK_FALSE(finished.at(1).at(0).toBool());
    CHECK_FALSE(fixture.command().running());
    CHECK(window->result_failed());
    CHECK(window->result_text().contains(QStringLiteral("Give the centre")));
    CHECK(workspace.last_message().contains(QStringLiteral("Give the centre")));
    CHECK(other.session().document().history().size() == 0);

    // With blind solving when needed, the default, the same icon runs; without Skyshot the blind
    // solver gives no position, and the window says why.
    ProcessIcon blind = ProcessIcon::with_defaults(plate_solve_command());
    blind.name = QStringLiteral("Blind");
    const ProcessIcons::Id blind_id = icons.add(blind);
    CHECK(workspace.apply_to_active({blind_id}));
    fixture.wait_for_run(finished, 3, other);
    CHECK_FALSE(finished.at(2).at(0).toBool());
    CHECK(window->result_failed());
    CHECK(window->result_text().contains(QStringLiteral("Skyshot was not found")));
    CHECK(other.session().document().history().size() == 0);

    // A long search, cancelled in the window: the run stops and says so.
    fixture.window.activate(&field);
    ProcessIcon long_search = ProcessIcon::with_defaults(plate_solve_command());
    long_search.name = QStringLiteral("Long search");
    long_search.fields[QStringLiteral("right_ascension")] = QStringLiteral("152");
    long_search.fields[QStringLiteral("declination")] = QStringLiteral("+30");
    long_search.parameters.set("scale", std::string("unknown"));
    long_search.parameters.set("search_radius", 10.0);
    const ProcessIcons::Id long_id = icons.add(long_search);
    CHECK(workspace.apply_to_active({long_id}));
    REQUIRE(fixture.command().running());
    // Meanwhile another solve is refused, and the window keeps the settings of the one that runs.
    CHECK_FALSE(workspace.apply_to_active({away_id}));
    CHECK(workspace.last_message().contains(QStringLiteral("A plate solve runs already")));
    CHECK(window->right_ascension_field()->text() == QStringLiteral("152"));
    // While it runs, the window takes no icon.
    workspace.open_window(away_id);
    CHECK(workspace.last_message().contains(QStringLiteral("runs in its window")));
    CHECK(window->right_ascension_field()->text() == QStringLiteral("152"));
    window->cancel_button()->click();
    fixture.wait_for_run(finished, 5, field);
    INFO(workspace.last_message().toStdString());
    CHECK_FALSE(finished.at(4).at(0).toBool());
    CHECK(window->result_failed());
    CHECK(window->result_text().contains(QStringLiteral("cancelled")));
    CHECK(workspace.last_message().contains(QStringLiteral("(Plate Solve) was not applied")));
    CHECK(workspace.last_message().contains(QStringLiteral("cancelled")));
    CHECK_FALSE(Fixture::solution(field));
    CHECK(field.session().document().history().size() == steps);
}
