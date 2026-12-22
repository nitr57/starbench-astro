// SPDX-License-Identifier: GPL-3.0-or-later

// Process icons of the commands Calibration and Integration (command_icons.h), with Cosmetic
// Correction, Debayer, Star Alignment and Local Normalisation in the round trip of the file format:
// the file format with every option and field, old files and files with commands this version does
// not know, the words about an icon, the icons as the workspace keeps them (rename, duplicate,
// delete, selection, the store file), Keep as Icon in both windows and the icons opened again,
// dropped on the windows, and refused wherever they would be applied to an image.

#include "app_test_support.h"
#include "calibration_options.h"
#include "calibration_window.h"
#include "command_icons.h"
#include "drizzle_window.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "frame_batch_window.h"
#include "image_session.h"
#include "image_window.h"
#include "integration_run.h"
#include "integration_window.h"
#include "local_normalisation_window.h"
#include "log.h"
#include "main_window.h"
#include "option_texts.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_icon_file.h"
#include "process_icon_handle.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_symbols.h"
#include "process_window.h"
#include "star_alignment_window.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStatusBar>
#include <QThreadPool>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <variant>
#include <vector>

using starbench::ParameterSet;
using starbench::app::CalibrationWindow;
using starbench::app::find_icon_command;
using starbench::app::IconCommand;
using starbench::app::IconField;
using starbench::app::ImageWindow;
using starbench::app::IntegrationWindow;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::ProcessIcon;
using starbench::app::ProcessIconHandle;
using starbench::app::ProcessIconReading;
using starbench::app::ProcessIcons;
using starbench::app::ProcessIconWorkspace;
using starbench::app::read_process_icons;
using starbench::app::to_qstring;
using starbench::app::write_process_icons;
using starbench::app::write_process_icons_within_limits;
using starbench::app::calibration::Master;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString path_text(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

const IconCommand& calibration_command() { return *find_icon_command("calibration"); }
const IconCommand& integration_command() { return *find_icon_command("integration"); }

/// The options of the declaration, each other than its default.
ParameterSet changed_options(const starbench::ProcessDeclaration& declaration) {
    ParameterSet set(declaration);
    for (const auto& parameter : declaration.parameters) {
        if (const auto* boolean = std::get_if<starbench::BooleanParameter>(&parameter.kind)) {
            set.set(parameter.identifier, !boolean->default_value);
        } else if (const auto* integer =
                       std::get_if<starbench::IntegerParameter>(&parameter.kind)) {
            set.set(parameter.identifier, integer->default_value == integer->maximum
                                              ? integer->minimum
                                              : integer->maximum);
        } else if (const auto* real = std::get_if<starbench::RealParameter>(&parameter.kind)) {
            double value = real->minimum + (real->maximum - real->minimum) / 3.0;
            if (value == real->default_value) {
                value = std::nextafter(value, real->maximum);
            }
            set.set(parameter.identifier, value);
        } else if (const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
            for (const auto& option : starbench::choice_options(*choice)) {
                if (option.identifier != choice->default_value) {
                    set.set(parameter.identifier, option.identifier);
                    break;
                }
            }
        }
    }
    return set;
}

/// An icon of the command with every option and field changed.
ProcessIcon changed_icon(const IconCommand& command) {
    ProcessIcon icon = ProcessIcon::with_defaults(command);
    icon.parameters = changed_options(command.declaration());
    for (const IconField& field : command.fields) {
        const QString key = QString::fromLatin1(field.key);
        // A file is chosen, so the open image in its place is none.
        if (field.image) {
            icon.fields[key] = QString();
            continue;
        }
        icon.fields[key] = field.file
                               ? QStringLiteral("/data/masters/Camera at −10 °C/%1.xisf").arg(key)
                               : QStringLiteral("KEY%1").arg(key.size() % 10);
    }
    // Every list with three files, the second switched off and the third marked where the list
    // has that; every path.
    for (const starbench::app::IconList& list : command.lists) {
        std::vector<starbench::app::IconListFile>& files =
            icon.lists[QString::fromLatin1(list.key)];
        for (int i = 1; i <= 3; ++i) {
            files.push_back({QStringLiteral("/data/lights/Night −10 °C/%1_%2.fits")
                                 .arg(QString::fromLatin1(list.key))
                                 .arg(i),
                             !(list.used && i == 2), list.marked && i == 3});
        }
    }
    for (const starbench::app::IconPath& path : command.paths) {
        icon.paths[QString::fromLatin1(path.key)] =
            QStringLiteral("/data/out/%1").arg(QString::fromLatin1(path.key));
    }
    icon.name = QStringLiteral("Night recipe %1").arg(command.label());
    icon.position = QPoint(30, 40);
    return icon;
}

QJsonObject root_of(const QByteArray& text) { return QJsonDocument::fromJson(text).object(); }
QByteArray text_of(const QJsonObject& root) { return QJsonDocument(root).toJson(); }

/// A file with an icon of Calibration, changed by edit, and an icon of Crop after it.
QByteArray calibration_file(const std::function<void(QJsonObject&)>& edit) {
    const std::vector<ProcessIcon> icons{changed_icon(calibration_command()),
                                         ProcessIcon::with_defaults(process("crop"))};
    QJsonObject root = root_of(write_process_icons(icons));
    QJsonArray array = root.value(QStringLiteral("icons")).toArray();
    QJsonObject first = array.at(0).toObject();
    edit(first);
    array.replace(0, first);
    root.insert(QStringLiteral("icons"), array);
    return text_of(root);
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

/// Sets the runner of drags of Keep as Icon while it lives.
struct HandleDrags {
    explicit HandleDrags(ProcessIconHandle::DragRunner runner) {
        ProcessIconHandle::set_drag_runner(std::move(runner));
    }
    ~HandleDrags() { ProcessIconHandle::set_drag_runner({}); }
    HandleDrags(const HandleDrags&) = delete;
    HandleDrags& operator=(const HandleDrags&) = delete;
    HandleDrags(HandleDrags&&) = delete;
    HandleDrags& operator=(HandleDrags&&) = delete;
};

/// Presses the left button on the widget, moves the pointer past the drag distance with the
/// button held, and releases it, as dragging with the mouse does.
void drag_with_mouse(QWidget& widget) {
    const QPoint start(6, 6);
    const QPoint end = start + QPoint(QApplication::startDragDistance() + 4, 0);
    QMouseEvent press(QEvent::MouseButtonPress, start, widget.mapToGlobal(start), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QMouseEvent move(QEvent::MouseMove, end, widget.mapToGlobal(end), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(&widget, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, end, widget.mapToGlobal(end), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
}

void send_key(QWidget& widget, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QApplication::sendEvent(&widget, &release);
}

/// A main window with a folder of its own.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_command_icons_") + name)),
          settings(QString::fromLatin1(name)) {
        window = std::make_unique<MainWindow>(pool, settings.settings);
        window->set_confirm_discard(false);
        window->resize(1366, 768);
        window->show();
    }

    ~Fixture() {
        window->close();
        window.reset();
        pool.waitForDone();
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    /// An image file written and opened.
    ImageWindow& open(const char* file = "image.fits") {
        const std::filesystem::path path = directory / file;
        starbench::save_image(starbench::app::test::linear_image(32, 24, 3), path);
        const auto before = window->image_windows().size();
        window->open_files({path_text(path)});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->image_windows().size() == before + 1);
        return *window->image_windows().back();
    }

    /// A small image file that stands for a master.
    QString master(const char* file) const {
        const std::filesystem::path path = directory / "masters" / file;
        std::filesystem::create_directories(path.parent_path());
        starbench::save_image(starbench::app::test::linear_image(8, 6, 1), path);
        return QDir::cleanPath(path_text(path));
    }

    ProcessIconWorkspace& workspace() const { return window->process_icons(); }
    ProcessIcons& icons() const { return window->process_icons().icons(); }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

} // namespace

TEST_CASE("command icons: Calibration, Cosmetic Correction, Debayer, Star Alignment, Local "
          "Normalisation, Integration and Drizzle Integration round-trip with every option and "
          "field",
          "[app][process_icons][command_icons]") {
    // Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation,
    // Integration, Drizzle Integration, Plate Solve (plate_solve_icon_test.cpp) and Display
    // Stretch (display_stretch_window_test.cpp).
    REQUIRE(starbench::app::icon_commands().size() == 9);
    std::vector<ProcessIcon> icons;
    for (const IconCommand& command : starbench::app::icon_commands()) {
        // Every command whose settings an icon keeps is a command of the catalogue, no process.
        CHECK(starbench::app::find_command(command.identifier) != nullptr);
        CHECK(starbench::find_process(command.identifier) == nullptr);
        CHECK(starbench::app::has_process_symbol(command.identifier));
        icons.push_back(changed_icon(command));
    }
    // An icon of a process among them keeps what it keeps.
    ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.125);
    icons.push_back(
        ProcessIcon{&process("midtone_stretch"), midtone, QStringLiteral("M"), QPoint(5, 6)});

    const QByteArray text = write_process_icons(icons);
    const ProcessIconReading reading = read_process_icons(text);
    INFO("problems: " << reading.problems.join(QStringLiteral(" | ")).toStdString());
    CHECK(reading.error.isEmpty());
    CHECK(reading.problems.isEmpty());
    REQUIRE(reading.icons.size() == icons.size());
    for (std::size_t i = 0; i < icons.size(); ++i) {
        const ProcessIcon& read = reading.icons[i];
        CAPTURE(icons[i].name.toStdString());
        CHECK(read.process == icons[i].process);
        CHECK(read.command == icons[i].command);
        CHECK(read.parameters == icons[i].parameters);
        CHECK(read.fields == icons[i].fields);
        CHECK(read.lists == icons[i].lists);
        CHECK(read.paths == icons[i].paths);
        CHECK(read.name == icons[i].name);
        CHECK(read.position == icons[i].position);
    }
    CHECK(reading.icons.front().identifier() == "calibration");
    CHECK(reading.icons.front().label() == QStringLiteral("Calibration"));
    CHECK(reading.icons[1].label() == QStringLiteral("Cosmetic Correction"));
    CHECK(reading.icons[2].label() == QStringLiteral("Debayer"));
    CHECK(reading.icons[3].label() == QStringLiteral("Star Alignment"));
    CHECK(reading.icons[4].label() == QStringLiteral("Local Normalisation"));
    CHECK(reading.icons[5].label() == QStringLiteral("Integration"));
    CHECK(reading.icons[6].label() == QStringLiteral("Drizzle Integration"));

    // In the file: the command, the options in the text form the window keeps them in the
    // program's settings, every field, and the new minor version of the format.
    const QJsonObject root = root_of(text);
    CHECK(root.value(QStringLiteral("format_version")).toString() == QStringLiteral("1.6"));
    const QJsonArray array = root.value(QStringLiteral("icons")).toArray();
    for (std::size_t i = 0; i < 7; ++i) {
        const QJsonObject object = array.at(static_cast<qsizetype>(i)).toObject();
        CHECK_FALSE(object.contains(QStringLiteral("process")));
        CHECK(object.value(QStringLiteral("command")).toString() ==
              to_qstring(icons[i].command->identifier));
        std::map<QString, QString> texts;
        starbench::app::preprocessing::add_option_texts(icons[i].parameters, texts);
        const QJsonObject options = object.value(QStringLiteral("parameters")).toObject();
        CHECK(static_cast<std::size_t>(options.size()) == texts.size());
        for (const auto& [identifier, value] : texts) {
            CHECK(options.value(identifier).toString() == value);
        }
        const QJsonObject fields = object.value(QStringLiteral("fields")).toObject();
        CHECK(static_cast<std::size_t>(fields.size()) == icons[i].command->fields.size());
    }
    CHECK(array.at(9).toObject().value(QStringLiteral("process")).toString() ==
          QStringLiteral("midtone_stretch"));
    CHECK_FALSE(array.at(9).toObject().contains(QStringLiteral("fields")));

    // An icon of a command is no step of a process sequence: nothing turns it into one.
    CHECK(reading.icons.front().process == nullptr);
}

TEST_CASE("command icons: an icon with the defaults has the settings of a new window",
          "[app][process_icons][command_icons]") {
    QThreadPool pool;
    Log log;
    CalibrationWindow calibration(pool, log);
    IntegrationWindow integration(pool, log);
    starbench::app::StarAlignmentWindow alignment(pool, log);
    starbench::app::DrizzleWindow drizzle(pool, log);
    for (const starbench::app::CommandIconWindow* window :
         std::initializer_list<const starbench::app::CommandIconWindow*>{&calibration, &alignment,
                                                                         &integration, &drizzle}) {
        const ProcessIcon standard = ProcessIcon::with_defaults(window->icon_command());
        const ProcessIcon kept = window->icon();
        CHECK(kept.command == &window->icon_command());
        CHECK(kept.parameters == standard.parameters);
        CHECK(kept.fields == standard.fields);
        // An empty window has no files: the icon holds none, and leaves a window's as they are.
        CHECK(kept.lists.empty());
        CHECK(kept.paths.empty());
        CHECK(kept.name == window->icon_command().label());
        // Every path is a field of the window, by its object name.
        for (const starbench::app::IconPath& path : window->icon_command().paths) {
            CHECK(dynamic_cast<const QWidget*>(window)->findChild<QLineEdit*>(
                      QString::fromLatin1(path.key)) != nullptr);
        }
        // Every field of the command is a field of the window, by its object name, but for the
        // open images chosen in the place of a file, which have none of their own.
        for (const IconField& field : window->icon_command().fields) {
            if (field.image) {
                continue;
            }
            CHECK(dynamic_cast<const QWidget*>(window)->findChild<QLineEdit*>(
                      QString::fromLatin1(field.key)) != nullptr);
        }
        // The words say that every setting is at its default, and that it works on files.
        const QString description = starbench::app::process_icon_description(standard);
        CHECK(description.contains(QStringLiteral("with every setting at its default")));
        CHECK(description.contains(QStringLiteral("works on files")));
    }
    const starbench::app::calibration::Setup setup;
    CHECK(calibration.icon().fields.at(QStringLiteral("input_pedestal_keyword")) == setup.keyword);
    CHECK(calibration.icon().fields.at(QStringLiteral("suffix")) == setup.suffix);
}

TEST_CASE("command icons: old files load as before, unknown commands are left out with a reason",
          "[app][process_icons][command_icons]") {
    // Files of format versions 1.0 and 1.1, as earlier versions wrote them.
    const QByteArray version_1_0 = R"({
    "format": "starbench-process-icons",
    "format_version": "1.0",
    "icons": [
        {"name": "Gentle stretch", "parameters": {"midtone": "0.15"},
         "position": {"x": 10, "y": 20}, "process": "midtone_stretch"}
    ],
    "program_version": "0.1.0"
})";
    const QByteArray version_1_1 = R"({
    "format": "starbench-process-icons",
    "format_version": "1.1",
    "icons": [
        {"name": "Select stars", "process": "star_selection", "selection": "add"},
        {"name": "Crop", "process": "crop"}
    ]
})";
    const ProcessIconReading old = read_process_icons(version_1_0);
    CHECK(old.error.isEmpty());
    CHECK(old.problems.isEmpty());
    REQUIRE(old.icons.size() == 1);
    CHECK(old.icons.front().process == &process("midtone_stretch"));
    CHECK(old.icons.front().command == nullptr);
    CHECK(old.icons.front().parameters.real("midtone") == 0.15);
    const ProcessIconReading older = read_process_icons(version_1_1);
    CHECK(older.error.isEmpty());
    CHECK(older.problems.isEmpty());
    REQUIRE(older.icons.size() == 2);
    CHECK(older.icons.front().combination == starbench::SelectionCombination::add);

    // An icon of a command is left out, with a sentence, where it cannot be read; the icon of
    // Crop after it is read.
    const auto left_out = [](const std::function<void(QJsonObject&)>& edit, const QString& words) {
        const ProcessIconReading reading = read_process_icons(calibration_file(edit));
        CHECK(reading.error.isEmpty());
        REQUIRE(reading.icons.size() == 1);
        CHECK(reading.icons.front().process == &process("crop"));
        REQUIRE(reading.problems.size() == 1);
        INFO("problem: " << reading.problems.front().toStdString());
        CHECK(reading.problems.front().startsWith(QStringLiteral("Icon 1")));
        CHECK(reading.problems.front().contains(QStringLiteral("left out")));
        CHECK(reading.problems.front().contains(words));
    };
    left_out(
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("command"), QStringLiteral("stack_the_night"));
        },
        QStringLiteral("no command \"stack_the_night\""));
    // A command of the catalogue whose settings no icon keeps.
    left_out(
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("command"), QStringLiteral("split_channels"));
        },
        QStringLiteral("no command \"split_channels\""));
    left_out(
        [](QJsonObject& icon) { icon.insert(QStringLiteral("process"), QStringLiteral("crop")); },
        QStringLiteral("both a process and a command"));
    left_out([](QJsonObject& icon) { icon.insert(QStringLiteral("command"), 7); },
             QStringLiteral("does not name a process or a command"));
    left_out([](QJsonObject& icon) { icon.insert(QStringLiteral("fields"), QJsonArray{}); },
             QStringLiteral("not a list of fields"));
    const auto with_field = [](const QString& key, const QJsonValue& value) {
        return [key, value](QJsonObject& icon) {
            QJsonObject fields = icon.value(QStringLiteral("fields")).toObject();
            fields.insert(key, value);
            icon.insert(QStringLiteral("fields"), fields);
        };
    };
    left_out(with_field(QStringLiteral("colour"), QStringLiteral("red")),
             QStringLiteral("Calibration has no setting \"colour\""));
    left_out(with_field(QStringLiteral("suffix"), 3), QStringLiteral("Suffix is not written"));
    left_out(with_field(QStringLiteral("input_pedestal_keyword"), QString(69, QLatin1Char('K'))),
             QStringLiteral("longer than 68 characters"));
    left_out(
        [](QJsonObject& icon) {
            QJsonObject options = icon.value(QStringLiteral("parameters")).toObject();
            options.insert(QStringLiteral("strength"), QStringLiteral("1"));
            icon.insert(QStringLiteral("parameters"), options);
        },
        QStringLiteral("Calibration has no parameter \"strength\""));
    left_out(
        [](QJsonObject& icon) {
            QJsonObject options = icon.value(QStringLiteral("parameters")).toObject();
            options.insert(QStringLiteral("flat_normalisation"), QStringLiteral("sideways"));
            icon.insert(QStringLiteral("parameters"), options);
        },
        QStringLiteral("left out"));

    // Fields and options the file does not give keep those of a new window; the name is the
    // command's.
    const ProcessIconReading sparse = read_process_icons(calibration_file([](QJsonObject& icon) {
        icon.remove(QStringLiteral("fields"));
        icon.remove(QStringLiteral("parameters"));
        icon.remove(QStringLiteral("name"));
    }));
    CHECK(sparse.problems.isEmpty());
    REQUIRE(sparse.icons.size() == 2);
    const ProcessIcon standard = ProcessIcon::with_defaults(calibration_command());
    CHECK(sparse.icons.front().fields == standard.fields);
    CHECK(sparse.icons.front().parameters == standard.parameters);
    CHECK(sparse.icons.front().name == QStringLiteral("Calibration"));

    // An icon of Calibration written before the cosmetic correction within the run and the
    // defect list: the correction stays off, the list empty, and the older defect options are
    // used as they were.
    const ProcessIconReading before = read_process_icons(calibration_file([](QJsonObject& icon) {
        QJsonObject options = icon.value(QStringLiteral("parameters")).toObject();
        for (const QString& key : options.keys()) {
            if (key.startsWith(QStringLiteral("cosmetic_"))) {
                options.remove(key);
            }
        }
        icon.insert(QStringLiteral("parameters"), options);
        QJsonObject fields = icon.value(QStringLiteral("fields")).toObject();
        fields.remove(QStringLiteral("defect_list"));
        icon.insert(QStringLiteral("fields"), fields);
    }));
    CHECK(before.problems.isEmpty());
    REQUIRE(before.icons.size() == 2);
    const ProcessIcon& old_calibration = before.icons.front();
    CHECK_FALSE(old_calibration.parameters.boolean("cosmetic_correction"));
    CHECK(old_calibration.fields.at(QStringLiteral("defect_list")).isEmpty());
    starbench::app::calibration::Masters masters;
    masters.defect_map = old_calibration.fields.at(QStringLiteral("defect_map"));
    const starbench::CalibrationOptions old_options = starbench::app::calibration::engine_options(
        old_calibration.parameters, masters, QStringLiteral("PEDESTAL"));
    CHECK_FALSE(old_options.cosmetic_correction.has_value());
    CHECK(old_options.detect_defects == old_calibration.parameters.boolean("detect_defects"));
    CHECK(old_options.defect_map.has_value());

    // A file of a newer minor version is read, its additions ignored.
    QJsonObject newer = root_of(calibration_file(
        [](QJsonObject& icon) { icon.insert(QStringLiteral("thumbnail"), QStringLiteral("x")); }));
    newer.insert(QStringLiteral("format_version"), QStringLiteral("1.7"));
    const ProcessIconReading newer_reading = read_process_icons(text_of(newer));
    CHECK(newer_reading.problems.isEmpty());
    CHECK(newer_reading.icons.size() == 2);
}

TEST_CASE("command icons: mutated files never give an icon that is not whole",
          "[app][process_icons][command_icons][fuzz]") {
    const std::vector<ProcessIcon> icons{changed_icon(calibration_command()),
                                         changed_icon(integration_command())};
    const QByteArray original = write_process_icons(icons);
    std::mt19937 generator(20261210);
    const auto random_index = [&](std::size_t size) {
        return std::uniform_int_distribution<std::size_t>(0, size - 1)(generator);
    };
    const std::vector<QByteArray> fragments{
        "\"command\"", "\"process\"", "\"fields\"", "\"crop\"", "\"calibration\"",
        "{",           "}",           ",",          "\"\"",     "1"};
    int read_some = 0;
    for (int run = 0; run < 1500; ++run) {
        QByteArray text = original;
        for (int m = 0; m < 3 && !text.isEmpty(); ++m) {
            const auto at =
                static_cast<qsizetype>(random_index(static_cast<std::size_t>(text.size())));
            if (random_index(2) == 0) {
                text.remove(at, static_cast<qsizetype>(random_index(30)));
            } else {
                text.insert(at, fragments[random_index(fragments.size())]);
            }
        }
        const ProcessIconReading reading = read_process_icons(text);
        for (const ProcessIcon& icon : reading.icons) {
            ++read_some;
            // A process or a command, never both, with a full set and every field.
            REQUIRE((icon.process == nullptr) != (icon.command == nullptr));
            if (icon.command != nullptr) {
                REQUIRE(&icon.parameters.declaration() == &icon.command->declaration());
                REQUIRE(icon.fields.size() == icon.command->fields.size());
            }
            (void)starbench::app::process_icon_description(icon);
            (void)starbench::app::process_icon_summary(icon);
        }
    }
    CHECK(read_some > 0);
}

TEST_CASE("command icons: described in words, a master by its path or its name",
          "[app][process_icons][command_icons]") {
    ProcessIcon icon = ProcessIcon::with_defaults(calibration_command());
    icon.name = QStringLiteral("Cooled at -10");
    icon.parameters.set("scale_dark", true);
    icon.fields[QStringLiteral("input_pedestal_keyword")] = QStringLiteral("EXPTIME");
    icon.fields[QStringLiteral("master_dark")] = QStringLiteral("/library/darks/dark_300s.xisf");
    const QString description = starbench::app::process_icon_description(icon);
    INFO(description.toStdString());
    CHECK(description.startsWith(QStringLiteral("Cooled at -10\nCalibration with these settings")));
    CHECK(description.contains(QStringLiteral("Keyword: “EXPTIME” instead of "
                                              "“PEDESTAL”")));
    CHECK(description.contains(
        QStringLiteral("Master dark: ") +
        QDir::toNativeSeparators(QStringLiteral("/library/darks/dark_300s.xisf"))));
    CHECK(description.contains(QStringLiteral("works on files")));
    CHECK_FALSE(description.contains(QStringLiteral("cannot be applied")));
    const QString summary = starbench::app::process_icon_summary(icon);
    CHECK(summary.startsWith(QStringLiteral("Cooled at -10: Calibration with ")));
    CHECK(summary.contains(QStringLiteral("Master dark: dark_300s.xisf")));
    CHECK_FALSE(summary.contains(QStringLiteral("library")));

    // The lists by their number of files, the output folder by its path or its name.
    icon.lists[QStringLiteral("lights")] = {{QStringLiteral("/night/a.fits")},
                                            {QStringLiteral("/night/b.fits")}};
    icon.paths[QStringLiteral("output_folder")] = QStringLiteral("/night/calibrated");
    CHECK(starbench::app::process_icon_description(icon).contains(
        QStringLiteral("Lights: 2 file(s)")));
    CHECK(starbench::app::process_icon_description(icon).contains(
        QStringLiteral("Output folder: ") +
        QDir::toNativeSeparators(QStringLiteral("/night/calibrated"))));
    CHECK(starbench::app::process_icon_summary(icon).contains(
        QStringLiteral("Output folder: calibrated")));
    ProcessIcon frames = ProcessIcon::with_defaults(integration_command());
    frames.lists[QStringLiteral("frames")] = {{QStringLiteral("/f/a.fits")},
                                              {QStringLiteral("/f/b.fits"), false},
                                              {QStringLiteral("/f/c.fits"), true, true}};
    CHECK(starbench::app::process_icon_summary(frames).contains(
        QStringLiteral("Frames: 3 file(s), 1 not used")));

    ProcessIcon weights = ProcessIcon::with_defaults(integration_command());
    weights.fields[QStringLiteral("weight_keyword")] = QStringLiteral("NOISE00");
    CHECK(starbench::app::process_icon_summary(weights).contains(
        QStringLiteral("Keyword: “NOISE00”")));
}

TEST_CASE("command icons: renamed, duplicated, deleted, selected and kept like other icons",
          "[app][process_icons][command_icons]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_command_icons_model");
    const QString store = path_text(directory / "process-icons.sbicons");
    const ProcessIcon calibration = changed_icon(calibration_command());
    {
        ProcessIcons icons;
        icons.set_store_file(store);
        ProcessIcon unnamed = ProcessIcon::with_defaults(integration_command());
        unnamed.name.clear();
        const auto a = icons.add(calibration);
        const auto b = icons.add(unnamed);
        CHECK(icons.find(b)->icon.name == QStringLiteral("Integration"));
        CHECK(icons.rename(a, QStringLiteral("Dark library")));
        CHECK_FALSE(icons.rename(a, QStringLiteral("  ")));
        const auto copies = icons.duplicate(std::vector<ProcessIcons::Id>{a});
        REQUIRE(copies.size() == 1);
        const ProcessIcon& copy = icons.find(copies.front())->icon;
        CHECK(copy.name == QStringLiteral("Dark library (copy)"));
        CHECK(copy.command == calibration.command);
        CHECK(copy.parameters == calibration.parameters);
        CHECK(copy.fields == calibration.fields);
        // Parameters of the same command replace those of an icon; those of another do not.
        icons.set_parameters(b, changed_options(integration_command().declaration()));
        CHECK(icons.find(b)->icon.parameters ==
              changed_options(integration_command().declaration()));
        icons.set_parameters(b, process("crop").default_parameters());
        CHECK(icons.find(b)->icon.parameters ==
              changed_options(integration_command().declaration()));
        icons.set_selection(std::vector<ProcessIcons::Id>{a, b});
        CHECK(icons.selection().size() == 2);
        icons.remove(std::vector<ProcessIcons::Id>{b});
        CHECK(icons.find(b) == nullptr);
        CHECK(icons.selection() == std::vector<ProcessIcons::Id>{a});

        // Saved to a file and loaded again, selected.
        const QString file = path_text(directory / "recipes.sbicons");
        CHECK(icons.save(file, std::vector<ProcessIcons::Id>{a}).isEmpty());
        const ProcessIconReading loaded = icons.load(file);
        CHECK(loaded.problems.isEmpty());
        REQUIRE(icons.selection().size() == 1);
        const ProcessIcon& again = icons.find(icons.selection().front())->icon;
        CHECK(again.name == QStringLiteral("Dark library"));
        CHECK(again.fields == calibration.fields);
    }
    // Kept in the store file for the next start.
    ProcessIcons restored;
    const ProcessIconReading reading = restored.set_store_file(store);
    CHECK(reading.problems.isEmpty());
    REQUIRE(restored.size() == 3);
    CHECK(restored.entries().front().icon.command == calibration.command);
    CHECK(restored.entries().front().icon.fields == calibration.fields);
    CHECK(restored.entries().front().icon.name == QStringLiteral("Dark library"));
}

TEST_CASE("command icons: kept from the Calibration window and opened again",
          "[app][process_icons][command_icons][calibration_window]") {
    Fixture fixture("calibration");
    ProcessIconWorkspace& workspace = fixture.workspace();
    ProcessIcons& icons = fixture.icons();
    const QString bias = fixture.master("bias.fits");
    const QString dark = fixture.master("dark.fits");
    const QString defects = fixture.master("defects.fits");

    CalibrationWindow* window = fixture.window->open_calibration_window();
    REQUIRE(window != nullptr);
    ParameterSet options = window->form().parameters();
    options.set("scale_dark", true);
    options.set("flat_normalisation", std::string("per_channel"));
    window->form().set_parameters(options);
    window->keyword_field()->setText(QStringLiteral("PEDESTL2"));
    window->suffix_field()->setText(QStringLiteral("_cal"));
    window->set_master(Master::bias, bias);
    window->set_master(Master::dark, dark);
    window->set_master(Master::defect_map, defects);
    window->set_output_folder(path_text(fixture.directory / "out"));
    window->add_lights({fixture.master("light_1.fits"), fixture.master("light_2.fits")});
    REQUIRE(wait_until([&] { return !window->reading(); }));
    REQUIRE(window->lights().size() == 2);

    // Keep as Icon: the icon of the settings, the window stays open.
    window->keep_button()->click();
    REQUIRE(icons.size() == 1);
    const ProcessIcons::Id kept = icons.entries().front().id;
    const ProcessIcon icon = icons.find(kept)->icon;
    CHECK(icon.command == &calibration_command());
    CHECK(icon.process == nullptr);
    CHECK(icon.name == QStringLiteral("Calibration"));
    CHECK(icon.parameters == options);
    CHECK(icon.fields.at(QStringLiteral("input_pedestal_keyword")) == QStringLiteral("PEDESTL2"));
    CHECK(icon.fields.at(QStringLiteral("suffix")) == QStringLiteral("_cal"));
    CHECK(icon.fields.at(QStringLiteral("master_bias")) == bias);
    CHECK(icon.fields.at(QStringLiteral("master_dark")) == dark);
    CHECK(icon.fields.at(QStringLiteral("defect_map")) == defects);
    CHECK(icon.fields.at(QStringLiteral("master_flat")).isEmpty());
    CHECK(icons.selected(kept));
    CHECK(fixture.window->statusBar()->currentMessage().contains(QStringLiteral("Kept as")));
    CHECK(fixture.window->calibration_window() == window);
    REQUIRE(fixture.window->floating_window_of(window) != nullptr);
    CHECK(fixture.window->floating_window_of(window)->isVisible());
    window->keep_button()->click();
    CHECK(icons.entries().back().icon.name == QStringLiteral("Calibration 2"));
    icons.remove(std::vector<ProcessIcons::Id>{icons.entries().back().id});
    // The handle's drag carries the icon, which lands on the workspace.
    const std::unique_ptr<QMimeData> dragged(window->keep_button()->mime_data());
    const ProcessIconReading carried = read_process_icons(
        dragged->data(QString::fromLatin1(starbench::app::process_icon_mime_type)));
    REQUIRE(carried.icons.size() == 1);
    CHECK(carried.icons.front().fields == icon.fields);
    const ProcessIcon kept_icon = icon;

    // Other settings in the window; opening the icon brings its settings back, says that it
    // replaced the window's, and keeps the lights and the output folder.
    window->form().set_parameters(ParameterSet(window->form().declaration()));
    window->keyword_field()->setText(QStringLiteral("OTHER"));
    window->set_master(Master::dark, QString());
    window->set_master(Master::flat, fixture.master("flat.fits"));
    CHECK(workspace.open_window(kept) == window);
    CHECK(workspace.open(kept) == nullptr);
    CHECK(window->icon().parameters == kept_icon.parameters);
    CHECK(window->icon().fields == kept_icon.fields);
    CHECK(window->master(Master::flat).isEmpty());
    CHECK(window->lights().size() == 2);
    CHECK(window->output_folder() == path_text(fixture.directory / "out"));
    // The window's own memory follows, as it does for every change.
    CHECK(starbench::app::calibration::stored_setup(fixture.settings.store).keyword ==
          QStringLiteral("PEDESTL2"));
    window->keyword_field()->setText(QStringLiteral("OTHER"));
    fixture.window->statusBar()->clearMessage();
    workspace.open_window(kept);
    CHECK(fixture.window->statusBar()->currentMessage().contains(
        QStringLiteral("replaced the settings of the open window of Calibration")));

    // Closed, the window opens again with the icon's settings by a double-click on the icon.
    window->keyword_field()->setText(QStringLiteral("OTHER"));
    fixture.window->floating_window_of(window)->close();
    REQUIRE(wait_until([&] { return fixture.window->calibration_window() == nullptr; }));
    starbench::app::ProcessIconLayer& layer = workspace.layer();
    const QPoint centre = icons.shown_rect(*icons.find(kept)).center();
    QMouseEvent twice(QEvent::MouseButtonDblClick, QPointF(centre),
                      layer.mapToGlobal(QPointF(centre)), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(&layer, &twice);
    window = fixture.window->calibration_window();
    REQUIRE(window != nullptr);
    CHECK(window->icon().fields == kept_icon.fields);
    CHECK(window->icon().parameters == kept_icon.parameters);
    // The lights and the output folder of the icon come back with them.
    CHECK(window->lights().size() == 2);
    CHECK(window->output_folder() == path_text(fixture.directory / "out"));

    // A master that is not there any more is named, and stays in its field, where the window's
    // problems name it too.
    std::filesystem::remove(fixture.directory / "masters" / "dark.fits");
    workspace.open_window(kept);
    CHECK(workspace.last_message().contains(QStringLiteral("names files that are not there")));
    CHECK(workspace.last_message().contains(QStringLiteral("Master dark: ") +
                                            QDir::toNativeSeparators(dark)));
    CHECK_FALSE(workspace.last_message().contains(QStringLiteral("Master bias")));
    CHECK(window->master(Master::dark) == dark);
    CHECK(window->problems().join(QLatin1Char(' ')).contains(QStringLiteral("is not a file")));

    // The keyboard opens, renames and deletes it as any icon.
    layer.setFocus();
    layer.set_current(kept);
    send_key(layer, Qt::Key_F2);
    REQUIRE(layer.rename_field() != nullptr);
    layer.rename_field()->setText(QStringLiteral("Winter darks"));
    send_key(*layer.rename_field(), Qt::Key_Return);
    CHECK(icons.find(kept)->icon.name == QStringLiteral("Winter darks"));
    send_key(layer, Qt::Key_D, Qt::ControlModifier);
    REQUIRE(icons.size() == 2);
    CHECK(icons.entries().back().icon.fields == kept_icon.fields);
    send_key(layer, Qt::Key_Delete);
    CHECK(icons.size() == 1);
}

TEST_CASE("command icons: kept from the Integration window, opened again, refused while it runs",
          "[app][process_icons][command_icons][integration_window]") {
    Fixture fixture("integration");
    ProcessIconWorkspace& workspace = fixture.workspace();
    ProcessIcons& icons = fixture.icons();
    IntegrationWindow* window = fixture.window->open_integration_window();
    REQUIRE(window != nullptr);
    ParameterSet options = window->form().parameters();
    options.set("weights", std::string("keyword"));
    window->form().set_parameters(options);
    window->keyword_field()->setText(QStringLiteral("NOISE00"));
    window->add_files({fixture.master("frame_1.fits"), fixture.master("frame_2.fits"),
                       fixture.master("frame_3.fits")});
    REQUIRE(window->frames().size() == 3);

    REQUIRE(window->keep_button() != nullptr);
    CHECK(window->keep_button()->text() == QStringLiteral("Keep as Icon"));
    window->keep_button()->click();
    REQUIRE(icons.size() == 1);
    const ProcessIcons::Id kept = icons.entries().front().id;
    const ProcessIcon kept_icon = icons.find(kept)->icon;
    CHECK(kept_icon.command == &integration_command());
    CHECK(kept_icon.name == QStringLiteral("Integration"));
    CHECK(kept_icon.parameters == options);
    CHECK(kept_icon.fields.at(QStringLiteral("weight_keyword")) == QStringLiteral("NOISE00"));
    CHECK(fixture.window->integration_window() == window);
    CHECK(kept_icon.paths.empty());

    // The output folder: an icon with one brings it, one without leaves the window's.
    auto* output = window->findChild<QLineEdit*>(QStringLiteral("output_folder"));
    REQUIRE(output != nullptr);
    const QString folder = path_text(fixture.directory / "out");
    output->setText(QDir::toNativeSeparators(folder));
    const ProcessIcon with_folder = window->icon();
    CHECK(with_folder.paths.at(QStringLiteral("output_folder")) == folder);
    starbench::app::IconMissing nothing;
    REQUIRE(window->load_icon(kept_icon, nothing));
    CHECK(QDir::fromNativeSeparators(output->text()) == folder);
    output->clear();
    REQUIRE(window->load_icon(with_folder, nothing));
    CHECK(QDir::fromNativeSeparators(output->text()) == folder);
    CHECK(nothing.empty());
    output->clear();

    // Opened onto the open window with other settings: the icon's replace them, the frames stay.
    window->form().set_parameters(ParameterSet(window->form().declaration()));
    window->keyword_field()->setText(QStringLiteral("EXPTIME"));
    CHECK(workspace.open_window(kept) == window);
    CHECK(window->form().parameters() == options);
    CHECK(window->keyword_field()->text() == QStringLiteral("NOISE00"));
    CHECK(window->frames().size() == 3);
    CHECK(fixture.window->statusBar()->currentMessage().contains(
        QStringLiteral("replaced the settings of the open window of Integration")));

    // Dropped on the Integration window it loads there; on the Calibration window it is not
    // taken.
    window->keyword_field()->setText(QStringLiteral("EXPTIME"));
    const std::unique_ptr<QMimeData> data(workspace.layer().mime_data({kept}));
    REQUIRE(fixture.window->floating_window_of(window) != nullptr);
    CHECK(drag_and_drop(*fixture.window->floating_window_of(window), *data));
    CHECK(window->keyword_field()->text() == QStringLiteral("NOISE00"));
    CalibrationWindow* calibration = fixture.window->open_calibration_window();
    const ProcessIcon calibration_before = calibration->icon();
    CHECK_FALSE(drag_and_drop(*fixture.window->floating_window_of(calibration), *data));
    CHECK(calibration->icon().fields == calibration_before.fields);

    // While it runs, the window takes no icon, and says so.
    window->keyword_field()->setText(QStringLiteral("EXPTIME"));
    options.set("weights", std::string("none"));
    window->form().set_parameters(options);
    fixture.pool.setMaxThreadCount(1);
    QSemaphore gate;
    fixture.pool.start([&gate] { gate.acquire(); });
    QSignalSpy finished(window, &IntegrationWindow::run_finished);
    REQUIRE(window->run());
    REQUIRE(window->running());
    workspace.open_window(kept);
    CHECK(workspace.last_message().contains(QStringLiteral("runs in its window")));
    CHECK(window->keyword_field()->text() == QStringLiteral("EXPTIME"));
    window->cancel();
    gate.release();
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK_FALSE(window->running());
}

TEST_CASE("command icons: never applied to an image, in any way",
          "[app][process_icons][command_icons]") {
    Fixture fixture("refused");
    ProcessIconWorkspace& workspace = fixture.workspace();
    ProcessIcons& icons = fixture.icons();
    ImageWindow& image = fixture.open();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    const auto calibration = icons.add(changed_icon(calibration_command()));
    const ProcessIcon calibration_icon = icons.find(calibration)->icon;
    ParameterSet midtone = process("midtone_stretch").default_parameters();
    midtone.set("midtone", 0.3);
    const auto stretch =
        fixture.window->add_process_icon(process("midtone_stretch"), midtone, QStringLiteral("M"));

    // Through the interface: refused before anything runs, with the reason.
    CHECK_FALSE(workspace.apply_to_active({calibration}));
    REQUIRE(finished.size() == 1);
    CHECK_FALSE(finished.at(0).at(0).toBool());
    CHECK(workspace.last_message().contains(
        QStringLiteral("(Calibration) was not applied: Calibration works on files")));
    // Together with an icon of a process: none of them is applied.
    CHECK_FALSE(workspace.apply_to_active({stretch, calibration}));
    CHECK(workspace.last_message().contains(QStringLiteral("No icon was applied")));
    CHECK(image.session().document().history_position() == 0);

    // Dropped on the image: taken, so that the reason can be given, and not applied.
    const std::unique_ptr<QMimeData> data(workspace.layer().mime_data({calibration}));
    auto* sub = qobject_cast<QMdiSubWindow*>(image.parentWidget());
    REQUIRE(sub != nullptr);
    CHECK(drag_and_drop(*sub, *data));
    CHECK(finished.size() == 3);
    CHECK(workspace.last_message().contains(QStringLiteral("works on files")));
    CHECK_FALSE(image.session().busy());
    CHECK(image.session().document().history_position() == 0);

    // Not taken by a process window.
    starbench::app::ProcessWindow* process_window =
        fixture.window->open_process_window(process("midtone_stretch"));
    CHECK_FALSE(drag_and_drop(*process_window->parentWidget(), *data));

    // The menu of the icon opens it and offers no Apply, saying why.
    std::unique_ptr<QMenu> menu(workspace.context_menu({calibration}));
    QAction* apply = menu->findChild<QAction*>(QStringLiteral("apply_icons"));
    REQUIRE(apply != nullptr);
    CHECK_FALSE(apply->isEnabled());
    CHECK(apply->text() == QStringLiteral("Apply: Calibration works on files"));
    std::unique_ptr<QMenu> both(workspace.context_menu({stretch, calibration}));
    CHECK_FALSE(both->findChild<QAction*>(QStringLiteral("apply_icons"))->isEnabled());
    std::unique_ptr<QMenu> plain(workspace.context_menu({stretch}));
    CHECK(plain->findChild<QAction*>(QStringLiteral("apply_icons"))->isEnabled());
    QAction* open = menu->findChild<QAction*>(QStringLiteral("open_icon"));
    REQUIRE(open != nullptr);
    CHECK(menu->defaultAction() == open);
    open->trigger();
    CalibrationWindow* window = fixture.window->calibration_window();
    REQUIRE(window != nullptr);
    CHECK(window->icon().fields == calibration_icon.fields);
    // The masters of the icon are not there: said so.
    CHECK(workspace.last_message().contains(QStringLiteral("names files that are not there")));

    // Minimised, the window still takes its icon dropped on it.
    window->keyword_field()->setText(QStringLiteral("OTHER"));
    QMdiSubWindow* minimised = fixture.window->minimise_process_window(window);
    REQUIRE(minimised != nullptr);
    CHECK(drag_and_drop(*minimised, *data));
    CHECK(window->keyword_field()->text() ==
          calibration_icon.fields.at(QStringLiteral("input_pedestal_keyword")));
    CHECK(image.session().document().history_position() == 0);
}

TEST_CASE("command icons: Keep as Icon of a command on files dragged onto an image is refused",
          "[app][process_icons][command_icons][integration_window]") {
    Fixture fixture("keep_dragged");
    ProcessIconWorkspace& workspace = fixture.workspace();
    ProcessIcons& icons = fixture.icons();
    ImageWindow& image = fixture.open();
    QSignalSpy finished(&workspace, &ProcessIconWorkspace::run_finished);
    IntegrationWindow* window = fixture.window->open_integration_window();
    REQUIRE(window != nullptr);
    window->keyword_field()->setText(QStringLiteral("NOISE00"));
    ProcessIconHandle& handle = *window->keep_button();
    // The tooltip says where it can be dragged.
    CHECK(handle.toolTip().contains(QStringLiteral("Drag it onto the workspace")));

    QWidget* target = nullptr;
    bool taken = false;
    const HandleDrags runner([&](QDrag& drag) {
        taken = target != nullptr && drag_and_drop(*target, *drag.mimeData());
        return taken ? Qt::CopyAction : Qt::IgnoreAction;
    });

    // Onto the image: refused with the message its icons give, before anything runs; no icon.
    target = image.parentWidget();
    drag_with_mouse(handle);
    CHECK(taken);
    REQUIRE(finished.size() == 1);
    CHECK_FALSE(finished.at(0).at(0).toBool());
    CHECK(workspace.last_message().contains(
        QStringLiteral("(Integration) was not applied: Integration works on files")));
    CHECK(image.session().document().history_position() == 0);
    CHECK(icons.size() == 0);

    // Onto its own window: nothing; onto the workspace: the icon with the window's settings.
    target = fixture.window->floating_window_of(window);
    REQUIRE(target != nullptr);
    drag_with_mouse(handle);
    CHECK_FALSE(taken);
    CHECK(icons.size() == 0);
    target = &workspace.layer();
    drag_with_mouse(handle);
    CHECK(taken);
    REQUIRE(icons.size() == 1);
    CHECK(icons.entries().front().icon.command == &integration_command());
    CHECK(icons.entries().front().icon.fields.at(QStringLiteral("weight_keyword")) ==
          QStringLiteral("NOISE00"));
}

namespace {

/// A window of a command that works on files, as the test of its files sees it.
struct FilesWindow {
    const char* identifier;
    QWidget* widget;
    /// The label of its list, as the report names it.
    QString list_label;
    bool used = false;
    bool marked = false;
    std::function<void(const QStringList&)> add;
    std::function<QStringList()> files;
    std::function<void()> clear;
    std::function<void(int, bool)> set_used;
    std::function<bool(int)> is_used;
    std::function<void(int)> set_reference;
    std::function<int()> reference;
    std::function<QString()> place;
    std::function<void(const QString&)> set_place;
};

/// Removes every frame of a window with rows.
template <typename Window> void remove_all(Window& window) {
    std::vector<int> rows(static_cast<std::size_t>(window.frames().size()));
    for (std::size_t i = 0; i < rows.size(); ++i) {
        rows[i] = static_cast<int>(i);
    }
    window.remove_frames(rows);
}

/// The window of the identifier, opened in the main window, with its hooks.
FilesWindow files_window(MainWindow& main, const char* identifier) {
    const std::string_view id(identifier);
    if (id == "calibration") {
        CalibrationWindow* window = main.open_calibration_window();
        return {identifier,
                window,
                QStringLiteral("Lights"),
                false,
                false,
                [window](const QStringList& paths) {
                    window->add_lights(paths);
                    REQUIRE(wait_until([&] { return !window->reading(); }));
                },
                [window] { return window->lights(); },
                [window] { window->clear_lights(); },
                {},
                {},
                {},
                {},
                [window] { return window->output_folder(); },
                [window](const QString& folder) { window->set_output_folder(folder); }};
    }
    if (id == "cosmetic_correction" || id == "debayer") {
        starbench::app::FrameBatchWindow* window = main.open_frame_batch_window(id);
        return {identifier,
                window,
                QStringLiteral("Frames"),
                false,
                false,
                [window](const QStringList& paths) { window->add_files(paths); },
                [window] { return window->frames(); },
                [window] { window->clear_frames(); },
                {},
                {},
                {},
                {},
                [window] { return QDir::fromNativeSeparators(window->output_folder()); },
                [window](const QString& folder) { window->set_output_folder(folder); }};
    }
    if (id == "star_alignment") {
        starbench::app::StarAlignmentWindow* window = main.open_star_alignment_window();
        return {identifier,
                window,
                QStringLiteral("Frames"),
                true,
                true,
                [window](const QStringList& paths) { window->add_files(paths); },
                [window] { return window->frames(); },
                [window] { remove_all(*window); },
                [window](int row, bool used) { window->set_used(row, used); },
                [window](int row) { return window->used(row); },
                [window](int row) { window->set_reference(row); },
                [window] { return window->reference(); },
                [window] { return window->output_folder(); },
                [window](const QString& folder) { window->set_output_folder(folder); }};
    }
    if (id == "local_normalisation") {
        starbench::app::LocalNormalisationWindow* window = main.open_local_normalisation_window();
        return {identifier,
                window,
                QStringLiteral("Frames"),
                true,
                false,
                [window](const QStringList& paths) { window->add_files(paths); },
                [window] { return window->frames(); },
                [window] { remove_all(*window); },
                [window](int row, bool used) { window->set_used(row, used); },
                [window](int row) { return window->used(row); },
                {},
                {},
                [window] { return window->output_folder(); },
                [window](const QString& folder) { window->set_output_folder(folder); }};
    }
    // Integration: its place is the folder of the local normalisation data.
    IntegrationWindow* window = main.open_integration_window();
    return {identifier,
            window,
            QStringLiteral("Frames"),
            true,
            true,
            [window](const QStringList& paths) { window->add_files(paths); },
            [window] { return window->frames(); },
            [window] { remove_all(*window); },
            [window](int row, bool used) { window->set_used(row, used); },
            [window](int row) { return window->used(row); },
            [window](int row) { window->set_reference(row); },
            [window] { return window->reference(); },
            [window] {
                return QDir::fromNativeSeparators(window->local_folder_field()->text().trimmed());
            },
            [window](const QString& folder) {
                window->local_folder_field()->setText(QDir::toNativeSeparators(folder));
            }};
}

} // namespace

TEST_CASE("command icons: the files a window works on come back, missing ones are reported",
          "[app][process_icons][command_icons]") {
    for (const char* identifier : {"calibration", "cosmetic_correction", "debayer",
                                   "star_alignment", "local_normalisation", "integration"}) {
        CAPTURE(identifier);
        // A folder and settings of its own, apart from the other tests of these windows.
        const std::string name = std::string("files_") + identifier;
        Fixture fixture(name.c_str());
        ProcessIconWorkspace& workspace = fixture.workspace();
        ProcessIcons& icons = fixture.icons();
        FilesWindow window = files_window(*fixture.window, identifier);
        REQUIRE(window.widget != nullptr);
        auto* target = dynamic_cast<starbench::app::CommandIconWindow*>(window.widget);
        REQUIRE(target != nullptr);

        // Four files in an order that is not their names', the second switched off, the third
        // marked, and the output place (a folder that is there, for Integration's data).
        const QStringList paths{fixture.master("frame_c.fits"), fixture.master("frame_a.fits"),
                                fixture.master("frame_d.fits"), fixture.master("frame_b.fits")};
        for (const QString& path : paths) {
            window.add({path});
        }
        REQUIRE(window.files() == paths);
        if (window.used) {
            window.set_used(1, false);
        }
        if (window.marked) {
            window.set_reference(2);
        }
        const QString place = QDir::cleanPath(path_text(fixture.directory / "masters"));
        window.set_place(place);
        target->keep_button()->click();
        REQUIRE(icons.size() == 1);
        const ProcessIcons::Id kept = icons.entries().front().id;
        const ProcessIcon icon = icons.find(kept)->icon;
        REQUIRE(icon.lists.size() == 1);
        CHECK(icon.lists.begin()->second.size() == 4);
        CHECK(icon.paths.size() == 1);

        const auto check_state = [&](const QStringList& expected, int unused, int marked) {
            CHECK(window.files() == expected);
            if (window.used) {
                for (int row = 0; row < expected.size(); ++row) {
                    CHECK(window.is_used(row) == (row != unused));
                }
            }
            if (window.marked) {
                CHECK(window.reference() == marked);
            }
            CHECK(window.place() == place);
        };

        // Cleared, the window gets them back from the icon: order, state and place.
        window.clear();
        window.set_place(QString());
        REQUIRE(window.files().isEmpty());
        CHECK(workspace.open_window(kept) == window.widget);
        check_state(paths, 1, 2);
        CHECK(workspace.last_message().isEmpty());

        // Saved to a file and read again, the icon holds the same, and gives the same.
        const ProcessIconReading reading =
            read_process_icons(write_process_icons(std::span<const ProcessIcon>(&icon, 1)));
        REQUIRE(reading.icons.size() == 1);
        CHECK(reading.icons.front().lists == icon.lists);
        CHECK(reading.icons.front().paths == icon.paths);
        window.clear();
        window.set_place(QString());
        starbench::app::IconMissing missing;
        REQUIRE(target->load_icon(reading.icons.front(), missing));
        CHECK(missing.empty());
        check_state(paths, 1, 2);

        // An icon of the earlier form, without files, leaves the window's as they are.
        QJsonObject old = root_of(write_process_icons(std::span<const ProcessIcon>(&icon, 1)));
        QJsonArray array = old.value(QStringLiteral("icons")).toArray();
        QJsonObject object = array.at(0).toObject();
        object.remove(QStringLiteral("lists"));
        object.remove(QStringLiteral("paths"));
        array.replace(0, object);
        old.insert(QStringLiteral("icons"), array);
        old.insert(QStringLiteral("format_version"), QStringLiteral("1.4"));
        const ProcessIconReading earlier = read_process_icons(text_of(old));
        REQUIRE(earlier.icons.size() == 1);
        CHECK(earlier.problems.isEmpty());
        CHECK(earlier.icons.front().lists.empty());
        CHECK(earlier.icons.front().paths.empty());
        window.clear();
        window.add({paths[3]});
        window.set_place(place);
        REQUIRE(target->load_icon(earlier.icons.front(), missing));
        CHECK(window.files() == QStringList{paths[3]});
        CHECK(window.place() == place);

        // A file that is not there any more is reported and left out; the others are loaded
        // with their state.
        std::filesystem::remove(fixture.directory / "masters" / "frame_c.fits");
        window.clear();
        workspace.open_window(kept);
        INFO(workspace.last_message().toStdString());
        CHECK(workspace.last_message().contains(QStringLiteral("were left out")));
        CHECK(workspace.last_message().contains(window.list_label + QStringLiteral(": ") +
                                                QDir::toNativeSeparators(paths[0])));
        check_state(paths.mid(1), 0, 1);
    }
}

TEST_CASE("command icons: a file with a list or a path that is not whole is refused",
          "[app][process_icons][command_icons]") {
    const auto read_with = [](const std::function<void(QJsonObject&)>& edit) {
        const QByteArray text = calibration_file(edit);
        return read_process_icons(text);
    };
    // Unknown lists and paths, files without a path, states a list does not have, two marks.
    const std::vector<std::function<void(QJsonObject&)>> wrong{
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("lists"),
                        QJsonObject{{QStringLiteral("darks"), QJsonArray{}}});
        },
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("paths"),
                        QJsonObject{{QStringLiteral("output_file"), QStringLiteral("/a.fits")}});
        },
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("lists"),
                        QJsonObject{{QStringLiteral("lights"), QJsonArray{QJsonObject{}}}});
        },
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("lists"),
                        QJsonObject{{QStringLiteral("lights"),
                                     QJsonArray{QJsonObject{
                                         {QStringLiteral("path"), QStringLiteral("/a.fits")},
                                         {QStringLiteral("used"), false}}}}});
        },
        [](QJsonObject& icon) { icon.insert(QStringLiteral("lists"), QJsonArray{}); },
        [](QJsonObject& icon) {
            icon.insert(QStringLiteral("paths"),
                        QJsonObject{{QStringLiteral("output_folder"),
                                     QString(starbench::app::process_icon_max_path_length + 1,
                                             QLatin1Char('a'))}});
        },
    };
    for (std::size_t i = 0; i < wrong.size(); ++i) {
        CAPTURE(i);
        const ProcessIconReading reading = read_with(wrong[i]);
        // The icon of Calibration is left out with a sentence; Crop after it is read.
        REQUIRE(reading.icons.size() == 1);
        CHECK(reading.icons.front().process != nullptr);
        REQUIRE(reading.problems.size() == 1);
        CHECK(reading.problems.front().startsWith(QStringLiteral("Icon 1")));
    }
    // Integration's list marks one file at most.
    ProcessIcon icon = ProcessIcon::with_defaults(integration_command());
    icon.lists[QStringLiteral("frames")] = {{QStringLiteral("/a.fits"), true, true},
                                            {QStringLiteral("/b.fits"), true, true}};
    const ProcessIconReading twice =
        read_process_icons(write_process_icons(std::span<const ProcessIcon>(&icon, 1)));
    CHECK(twice.icons.empty());
    REQUIRE(twice.problems.size() == 1);
    CHECK(twice.problems.front().contains(QStringLiteral("marks more than one file")));
}

TEST_CASE("command icons: what the reader would not take whole is neither saved nor dragged",
          "[app][process_icons][command_icons]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_command_icons_beyond_limits");
    // An icon of Integration whose list has one file more than the reader takes.
    ProcessIcon long_list = ProcessIcon::with_defaults(integration_command());
    long_list.name = QStringLiteral("Every night");
    std::vector<starbench::app::IconListFile>& frames = long_list.lists[QStringLiteral("frames")];
    for (qsizetype i = 0; i <= starbench::app::process_icon_max_list_files; ++i) {
        frames.push_back({QStringLiteral("/f/%1.fits").arg(i), true, false});
    }
    // One whose list marks two files, which the reader leaves out as well.
    ProcessIcon two_marks = ProcessIcon::with_defaults(integration_command());
    two_marks.lists[QStringLiteral("frames")] = {{QStringLiteral("/a.fits"), true, true},
                                                 {QStringLiteral("/b.fits"), true, true}};
    const ProcessIcon crop = ProcessIcon::with_defaults(process("crop"));

    // The writer says which icon and which limit; it writes nothing.
    const std::vector<ProcessIcon> listed{crop, long_list};
    const auto refused = write_process_icons_within_limits(listed);
    CHECK(refused.text.isEmpty());
    CHECK(refused.refusal.contains(QStringLiteral("Icon 2 (\"Every night\")")));
    CHECK(refused.refusal.contains(QStringLiteral("10001 files")));
    CHECK(refused.refusal.contains(QStringLiteral("at most 10000")));
    const auto marked =
        write_process_icons_within_limits(std::span<const ProcessIcon>(&two_marks, 1));
    CHECK(marked.text.isEmpty());
    CHECK(marked.refusal.contains(QStringLiteral("marks more than one file")));
    // Within the limits it writes what write_process_icons writes, which reads back whole.
    frames.pop_back();
    const std::vector<ProcessIcon> within{crop, long_list};
    const auto written = write_process_icons_within_limits(within);
    CHECK(written.refusal.isEmpty());
    CHECK(written.text == write_process_icons(within));
    CHECK(read_process_icons(written.text).icons.size() == 2);
    frames.push_back({QStringLiteral("/f/last.fits"), true, false});

    // Saving: refused with the sentence, and the file is not touched.
    ProcessIcons icons;
    const auto first = icons.add(crop);
    const auto second = icons.add(long_list);
    const QString file = path_text(directory / "recipes.sbicons");
    CHECK(icons.save(file, std::vector<ProcessIcons::Id>{first}).isEmpty());
    const std::string before = starbench::test::read_file(directory / "recipes.sbicons");
    const QString error = icons.save(file);
    CHECK(error.contains(QStringLiteral("Icon 2 (\"Every night\")")));
    CHECK(starbench::test::read_file(directory / "recipes.sbicons") == before);
    CHECK(icons.save(file, std::vector<ProcessIcons::Id>{second})
              .contains(QStringLiteral("Icon 1 (\"Every night\")")));
    CHECK(starbench::test::read_file(directory / "recipes.sbicons") == before);

    // Dragged from the workspace: no icons in the data.
    QWidget workspace;
    starbench::app::ProcessIconLayer layer(icons, workspace);
    const std::unique_ptr<QMimeData> data(layer.mime_data({first, second}));
    CHECK(data->data(QString::fromLatin1(starbench::app::process_icon_mime_type)).isEmpty());
    const std::unique_ptr<QMimeData> fine(layer.mime_data({first}));
    CHECK(
        read_process_icons(fine->data(QString::fromLatin1(starbench::app::process_icon_mime_type)))
            .icons.size() == 1);

    // Dragged from Keep as Icon: no drag, and the button says why.
    ProcessIconHandle handle([&long_list] { return long_list; });
    handle.resize(40, 30);
    handle.show();
    QSignalSpy refusals(&handle, &ProcessIconHandle::drag_refused);
    int drags = 0;
    const HandleDrags runner([&](QDrag& /*drag*/) {
        ++drags;
        return Qt::IgnoreAction;
    });
    drag_with_mouse(handle);
    CHECK(drags == 0);
    REQUIRE(refusals.size() == 1);
    CHECK(refusals.at(0).at(0).toString().contains(QStringLiteral("10001 files")));
    const std::unique_ptr<QMimeData> handle_data(handle.mime_data());
    CHECK(handle_data->data(QString::fromLatin1(starbench::app::process_icon_mime_type)).isEmpty());
    // Within the limits it is dragged.
    frames.pop_back();
    frames.pop_back();
    drag_with_mouse(handle);
    CHECK(drags == 1);
    CHECK(refusals.size() == 1);
}
