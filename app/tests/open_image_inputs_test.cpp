// SPDX-License-Identifier: GPL-3.0-or-later

// Open frames, masters and references use the render at the start of the run.
// Saved process icons keep the image names.

#include "app_test_support.h"
#include "calibration_window.h"
#include "drizzle_window.h"
#include "integration_window.h"
#include "file_io.h"
#include "image_session.h"
#include "local_normalisation_window.h"
#include "log.h"
#include "open_image_input.h"
#include "parameter_form.h"
#include "process_icon_file.h"
#include "star_alignment_window.h"
#include "star_field_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>
#include <starbench/drizzle.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/local_normalisation.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QLineEdit>
#include <QMenu>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTableWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QTranslator>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using starbench::Image;
using starbench::app::CalibrationWindow;
using starbench::app::IconMissing;
using starbench::app::ImageSession;
using starbench::app::LocalNormalisationWindow;
using starbench::app::Log;
using starbench::app::OpenSessions;
using starbench::app::StarAlignmentWindow;
using starbench::app::calibration::Master;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

constexpr std::size_t width = 24;
constexpr std::size_t height = 16;

/// An image of the size of the test whose samples are value(x, y), with the keywords.
Image image_of(double (*value)(std::size_t, std::size_t),
               const std::vector<starbench::HeaderKeyword>& keywords) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            image.at(x, y) = static_cast<float>(value(x, y));
        }
    }
    image.metadata().keywords = keywords;
    return image;
}

double light_value(std::size_t x, std::size_t y) {
    return 0.4 + 0.001 * static_cast<double>(x) + 0.002 * static_cast<double>(y);
}

double bias_value(std::size_t x, std::size_t /*y*/) {
    return 0.05 + 0.0001 * static_cast<double>(x);
}

/// A midtone stretch applied to the session, waited for.
void stretch(ImageSession& session, double midtone) {
    starbench::ParameterSet parameters =
        starbench::app::test::process("midtone_stretch").default_parameters();
    parameters.set("midtone", midtone);
    QObject owner;
    REQUIRE(session.apply(&owner, starbench::app::test::process("midtone_stretch"), parameters,
                          starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
}

bool logged(const Log& log, const QString& part) {
    const auto& entries = log.entries();
    return std::any_of(entries.begin(), entries.end(),
                       [&](const auto& entry) { return entry.text.contains(part); });
}

/// Whether a text holds what the engine calls an open image in the place of a path: the key of
/// FrameNames::add, or that of the reference of Star Alignment. No text for the user may hold it.
/// No file has these names: the image stays in memory.
bool holds_key(const QString& text) {
    return text.contains(QStringLiteral("auxiliary")) ||
           text.contains(QStringLiteral("reference/")) ||
           text.contains(QStringLiteral("reference\\"));
}

/// Whether any line of the log holds the key of an open image.
bool logs_key(const Log& log) {
    const auto& entries = log.entries();
    return std::any_of(entries.begin(), entries.end(),
                       [](const auto& entry) { return holds_key(entry.text); });
}

/// The HISTORY lines of the header (their text is the keyword's comment), one per line.
std::string history_of(const Image& image) {
    std::string lines;
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == "HISTORY") {
            lines += keyword.comment + "\n";
        }
    }
    return lines;
}

OpenSessions sessions_of(const std::vector<ImageSession*>& open) {
    return [&open] { return open; };
}

} // namespace

TEST_CASE("open image inputs: Calibration takes an open image as a master, as it is when the "
          "run starts",
          "[app][open_image_inputs]") {
    TestSettings settings(QStringLiteral("open_image_inputs_calibration"));
    const std::filesystem::path out = settings.directory / "calibrated";
    const std::filesystem::path light = settings.directory / "lights" / "light_0.fits";
    std::filesystem::create_directories(light.parent_path());
    starbench::save_image(
        image_of(light_value, {{"IMAGETYP", std::string("Light"), ""}, {"EXPTIME", 60.0, "[s]"}}),
        light);
    SessionEnvironment environment;
    std::unique_ptr<ImageSession> bias =
        environment.session(image_of(bias_value, {{"IMAGETYP", std::string("Master Bias"), ""}}),
                            QStringLiteral("Bias of the night.fits"));
    const QString name = bias->name();
    std::vector<ImageSession*> open{bias.get()};

    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.set_open_sessions(sessions_of(open));
    window.add_lights({text_of(light)});
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.set_output_folder(text_of(out));

    // Choose...'s menu lists the open images; the one taken stands in the field by its name.
    QMenu* menu = window.choose_button(Master::bias)->menu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    QAction* entry = nullptr;
    for (QAction* action : menu->actions()) {
        if (action->objectName() == QStringLiteral("open_image") && action->text() == name) {
            entry = action;
        }
    }
    REQUIRE(entry != nullptr);
    entry->trigger();
    CHECK(window.master_image(Master::bias) == name);
    CHECK(window.master(Master::bias).isEmpty());
    CHECK(window.master_field(Master::bias)->text() == name + QStringLiteral(" (open image)"));
    CHECK(window.master_field(Master::bias)->isReadOnly());
    CHECK(window.master_field(Master::bias)->toolTip().contains(QStringLiteral("when the run")));
    CHECK(window.problems().isEmpty());

    // A step that runs on the image refuses the run until it has ended.
    environment.pool.setMaxThreadCount(1);
    {
        QSemaphore gate;
        environment.pool.start([&gate] { gate.acquire(); });
        starbench::ParameterSet parameters =
            starbench::app::test::process("midtone_stretch").default_parameters();
        QObject owner;
        REQUIRE(bias->apply(&owner, starbench::app::test::process("midtone_stretch"), parameters,
                            starbench::app::ComputeDevices::cpu()));
        REQUIRE(bias->busy());
        CHECK(window.problems()
                  .join(QLatin1Char(' '))
                  .contains(QStringLiteral("A step runs on %1, the master bias").arg(name)));
        CHECK_FALSE(window.run());
        gate.release();
        REQUIRE(wait_until([&] { return !bias->busy(); }));
    }
    // Changed after it was chosen: the run takes it as it is when it starts, and a change while
    // the run waits for its thread is not taken.
    stretch(*bias, 0.3);
    REQUIRE(bias->image() != nullptr);
    const double taken = bias->image()->at(5, 5);
    CHECK(std::abs(taken - bias_value(5, 5)) > 0.01);
    QSignalSpy finished(&window, &CalibrationWindow::run_finished);
    {
        // The gate lives until the run has ended, after its thread has passed it.
        QSemaphore gate;
        pool.start([&gate] { gate.acquire(); });
        REQUIRE(window.run());
        stretch(*bias, 0.2);
        gate.release();
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    }
    REQUIRE(window.report().has_value());
    CHECK(window.report()->calibrated == 1);
    const Image result = starbench::load_image(out / "light_0_calibrated.fits");
    CHECK(std::abs(result.at(5, 5) - (light_value(5, 5) - taken)) < 1e-4);
    // The header and the console name the image, never the key it has during the run.
    const std::string history = history_of(result);
    INFO(history);
    CHECK(history.find("subtracted master bias " + name.toStdString()) != std::string::npos);
    CHECK_FALSE(holds_key(QString::fromStdString(history)));
    CHECK(logged(log, QStringLiteral("takes the open image %1 as the master bias").arg(name)));
    CHECK_FALSE(logs_key(log));

    // The icon keeps the image by its name; opened with the image open it takes it again.
    const starbench::app::ProcessIcon icon = window.icon();
    CHECK(icon.fields.at(QStringLiteral("master_bias_image")) == name);
    CHECK(icon.fields.at(QStringLiteral("master_bias")).isEmpty());
    {
        CalibrationWindow other(pool, log);
        other.set_open_sessions(sessions_of(open));
        IconMissing missing;
        REQUIRE(other.load_icon(icon, missing));
        CHECK(missing.empty());
        CHECK(other.master_image(Master::bias) == name);
        CHECK(other.icon().fields == icon.fields);
    }

    // Closed before the run: the field says so, and the run is refused with why.
    open.clear();
    bias.reset();
    window.open_images_changed();
    CHECK(window.master_field(Master::bias)->text() == name + QStringLiteral(" (not open)"));
    CHECK(window.problems()
              .join(QLatin1Char(' '))
              .contains(QStringLiteral("The master bias %1 is not open").arg(name)));
    CHECK_FALSE(window.run());
    // An icon of an image that is not open names it among what is missing.
    {
        CalibrationWindow other(pool, log);
        other.set_open_sessions(sessions_of(open));
        IconMissing missing;
        REQUIRE(other.load_icon(icon, missing));
        REQUIRE(missing.fields.size() == 1);
        CHECK(missing.fields.front().contains(name + QStringLiteral(" (not open)")));
    }
    // A file chosen again takes the image's place; the settings keep files only.
    window.set_master(Master::bias, text_of(light));
    CHECK(window.master_image(Master::bias).isEmpty());
    CHECK_FALSE(window.master_field(Master::bias)->isReadOnly());
}

TEST_CASE("open image inputs: an open image stays in memory, and messages name it, not its key",
          "[app][open_image_inputs]") {
    SessionEnvironment environment;
    const std::unique_ptr<ImageSession> bias =
        environment.session(image_of(bias_value, {}), QStringLiteral("Bias: night 1.fits"));
    starbench::FrameIO io;
    starbench::app::FrameNames names;
    const std::filesystem::path key = names.add(io, *bias);
    CHECK(io.images.size() == 1);
    CHECK(io.images.contains(key));
    CHECK_FALSE(std::filesystem::exists(key));
    const QString text = QString::fromStdString(key.generic_string());
    CHECK(holds_key(text));
    CHECK(names.image_at(key) == bias->name());
    CHECK(names.named(QStringLiteral("cannot read %1: no samples").arg(text)) ==
          QStringLiteral("cannot read %1 (open image): no samples").arg(bias->name()));
}

TEST_CASE("open image inputs: a cancelled Calibration with an open image writes no result",
          "[app][open_image_inputs]") {
    TestSettings settings(QStringLiteral("open_image_inputs_cancel"));
    const std::filesystem::path light = settings.directory / "lights" / "light_0.fits";
    std::filesystem::create_directories(light.parent_path());
    starbench::save_image(image_of(light_value, {{"IMAGETYP", std::string("Light"), ""}}), light);
    SessionEnvironment environment;
    std::unique_ptr<ImageSession> bias =
        environment.session(image_of(bias_value, {{"IMAGETYP", std::string("Master Bias"), ""}}),
                            QStringLiteral("bias.fits"));
    const std::vector<ImageSession*> open{bias.get()};
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    CalibrationWindow window(pool, log);
    window.set_open_sessions(sessions_of(open));
    window.add_lights({text_of(light)});
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.set_output_folder(text_of(settings.directory / "out"));
    window.set_master_image(Master::bias, *bias);
    QSignalSpy finished(&window, &CalibrationWindow::run_finished);
    QSemaphore gate;
    pool.start([&gate] { gate.acquire(); });
    REQUIRE(window.run());
    window.cancel();
    gate.release();
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK_FALSE(window.report().has_value());
    CHECK_FALSE(std::filesystem::exists(settings.directory / "out" / "light_0_calibrated.fits"));
}

namespace {

constexpr std::size_t field_width = 160;
constexpr std::size_t field_height = 128;

/// Frames of one star field, shifted a little from frame to frame if asked (else registered),
/// with a sky that tilts more from frame to frame; the field as seen without a shift, for an open
/// image.
struct Field {
    Field(const std::filesystem::path& folder, bool shifted) {
        std::filesystem::create_directories(folder);
        const auto stars = starbench::test::star_field(field_width, field_height, 140, 5);
        for (int k = 0; k <= 3; ++k) {
            starbench::test::FrameSettings frame;
            frame.width = field_width;
            frame.height = field_height;
            frame.seed = static_cast<unsigned>(30 + k);
            frame.fwhm = 3.0;
            frame.sky = 0.05 + 0.01 * k;
            frame.gradient = 0.00002 * k;
            frame.transform = starbench::test::matrix_transform(starbench::test::similarity_matrix(
                field_width, field_height, 0.0, 1.0, shifted ? 1.5 * k : 0.0,
                shifted ? -1.0 * k : 0.0));
            Image image = starbench::test::render_frame(stars, frame);
            if (k == 0) {
                reference = std::move(image);
                continue;
            }
            paths.push_back(folder / ("light_" + std::to_string(k) + ".fits"));
            starbench::save_image(image, paths.back());
        }
    }

    [[nodiscard]] QStringList files() const {
        QStringList list;
        for (const auto& path : paths) {
            list << text_of(path);
        }
        return list;
    }

    std::vector<std::filesystem::path> paths;
    Image reference{1, 1, 1};
};

} // namespace

TEST_CASE("open image inputs: Local Normalisation takes an open image as its reference file",
          "[app][open_image_inputs]") {
    TestSettings settings(QStringLiteral("open_image_inputs_normalisation"));
    Field field(settings.directory / "frames", false);
    SessionEnvironment environment;
    std::unique_ptr<ImageSession> stack =
        environment.session(std::move(field.reference), QStringLiteral("Stack.fits"));
    const QString name = stack->name();
    std::vector<ImageSession*> open{stack.get()};
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    LocalNormalisationWindow window(pool, log, &settings.store);
    window.set_open_sessions(sessions_of(open));
    REQUIRE(window.add_files(field.files()) == 3);
    window.set_output_folder(text_of(settings.directory / "out"));
    // A scale the small frames allow.
    starbench::ParameterSet small = window.form().parameters();
    small.set_from_text("scale", "64");
    window.form().set_parameters(small);

    // Choose...'s menu lists the open images; the one taken is the reference file, by its name.
    QMenu* menu = window.reference_choose_button()->menu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    QAction* entry = nullptr;
    for (QAction* action : menu->actions()) {
        if (action->objectName() == QStringLiteral("open_image") && action->text() == name) {
            entry = action;
        }
    }
    REQUIRE(entry != nullptr);
    entry->trigger();
    CHECK(window.form().parameters().choice("reference") == "file");
    CHECK(window.reference_image() == name);
    CHECK(window.reference_file().isEmpty());
    CHECK(window.reference_field()->text() == name + QStringLiteral(" (open image)"));
    CHECK(window.problem().isEmpty());

    // The run reads it as it is then, and the report names it.
    QSignalSpy finished(&window, &LocalNormalisationWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    INFO(window.message_label()->text().toStdString());
    REQUIRE(window.report().has_value());
    std::string messages;
    for (const auto& frame : window.report()->frames) {
        messages += frame.message + "\n";
    }
    INFO(messages);
    CHECK(window.report()->normalised == 3);
    CHECK(window.report()->reference == "the open image " + name.toStdString());
    CHECK(std::filesystem::exists(settings.directory / "out" / "light_1.sbnorm"));
    CHECK(logged(log, QStringLiteral("takes the open image %1 as the reference").arg(name)));
    CHECK_FALSE(logs_key(log));

    // The icon keeps the image by its name; the settings keep no file for it.
    const starbench::app::ProcessIcon icon = window.icon();
    CHECK(icon.fields.at(QStringLiteral("reference_image")) == name);
    CHECK(icon.fields.at(QStringLiteral("reference_file")).isEmpty());
    CHECK(settings.store.value(QStringLiteral("local_normalisation/reference_file"))
              .toString()
              .isEmpty());
    {
        LocalNormalisationWindow other(pool, log);
        other.set_open_sessions(sessions_of(open));
        IconMissing missing;
        REQUIRE(other.load_icon(icon, missing));
        CHECK(missing.empty());
        CHECK(other.reference_image() == name);
    }

    // The reference dimensions must match the frames.
    stack = environment.session(Image(40, 30, 1), QStringLiteral("Small.fits"));
    open = {stack.get()};
    window.set_reference_image(*stack);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    CHECK_FALSE(logs_key(log));

    // Closed before the run: refused, with the name.
    open.clear();
    stack.reset();
    window.open_images_changed();
    CHECK(window.reference_field()->text() == QStringLiteral("Small (not open)"));
    CHECK(window.problem().contains(QStringLiteral("The reference Small is not open")));
    CHECK_FALSE(window.run());
}

TEST_CASE("open image inputs: Star Alignment aligns the frames onto an open image",
          "[app][open_image_inputs]") {
    TestSettings settings(QStringLiteral("open_image_inputs_alignment"));
    Field field(settings.directory / "frames", true);
    // A header with an astrometric solution, for the registration record below.
    using starbench::HeaderKeyword;
    for (HeaderKeyword keyword :
         {HeaderKeyword{"OBJECT", std::string("Test field"), ""},
          HeaderKeyword{"CTYPE1", std::string("RA---TAN"), ""},
          HeaderKeyword{"CTYPE2", std::string("DEC--TAN"), ""}, HeaderKeyword{"CRVAL1", 10.0, ""},
          HeaderKeyword{"CRVAL2", 41.0, ""}, HeaderKeyword{"CRPIX1", 80.5, ""},
          HeaderKeyword{"CRPIX2", 64.5, ""}, HeaderKeyword{"CD1_1", -0.0005, ""},
          HeaderKeyword{"CD1_2", 0.0, ""}, HeaderKeyword{"CD2_1", 0.0, ""},
          HeaderKeyword{"CD2_2", 0.0005, ""},
          // An integer that a double does not hold beside it, which the record keeps exactly.
          HeaderKeyword{"FRAMEID", std::int64_t{9000000000000001}, ""}}) {
        field.reference.metadata().keywords.push_back(std::move(keyword));
    }
    SessionEnvironment environment;
    std::unique_ptr<ImageSession> stack =
        environment.session(std::move(field.reference), QStringLiteral("Stack.fits"));
    const QString name = stack->name();
    std::vector<ImageSession*> open{stack.get()};
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    StarAlignmentWindow window(pool, log, &settings.store);
    window.set_open_sessions(sessions_of(open));
    REQUIRE(window.add_files(field.files()) == 3);
    window.set_output_folder(text_of(settings.directory / "out"));

    // Open image as the reference: Reference image lists the open images.
    auto* reference = window.form().findChild<QComboBox*>(QStringLiteral("reference"));
    REQUIRE(reference != nullptr);
    reference->setCurrentIndex(reference->findData(QStringLiteral("open_image")));
    CHECK(window.problem().contains(QStringLiteral("Choose the open image to align onto")));
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("reference_image", name.toStdString());
    window.form().set_parameters(parameters);
    auto* image_box = window.form().findChild<QComboBox*>(QStringLiteral("reference_image"));
    REQUIRE(image_box != nullptr);
    CHECK(image_box->currentText() == name);
    CHECK(window.problem().isEmpty());
    // No frame of the list is marked as the reference.
    for (int row = 0; row < window.table()->rowCount(); ++row) {
        CHECK_FALSE(window.table()
                        ->item(row, StarAlignmentWindow::frame_column)
                        ->text()
                        .contains(QStringLiteral("(reference)")));
    }

    QSignalSpy finished(&window, &StarAlignmentWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window.report().has_value());
    // Every frame is aligned onto the image and written; none is the reference.
    CHECK(window.report()->registered == 3);
    for (const starbench::RegisteredFrame& frame : window.report()->frames) {
        CHECK_FALSE(frame.is_reference);
    }
    CHECK(window.report()->reference.filename().string() == name.toStdString() + " (open image)");
    CHECK(std::filesystem::exists(settings.directory / "out" / "light_1_registered.fits"));
    for (int row = 0; row < window.table()->rowCount(); ++row) {
        CHECK(window.table()
                  ->item(row, StarAlignmentWindow::result_column)
                  ->text()
                  .startsWith(QStringLiteral("registered")));
    }
    CHECK(logged(log, QStringLiteral("aligns onto the open image %1").arg(name)));
    CHECK(logged(log, QStringLiteral("Reference %1 (open image)").arg(name)));
    CHECK_FALSE(logs_key(log));

    // The icon keeps the image by its name; the settings do not.
    const starbench::app::ProcessIcon icon = window.icon();
    CHECK(icon.parameters.choice("reference") == "open_image");
    CHECK(icon.parameters.text("reference_image") == name.toStdString());
    CHECK_FALSE(settings.store.value(QStringLiteral("star_alignment/options"))
                    .toMap()
                    .contains(QStringLiteral("reference_image")));
    {
        StarAlignmentWindow other(pool, log);
        other.set_open_sessions(sessions_of(open));
        IconMissing missing;
        REQUIRE(other.load_icon(icon, missing));
        CHECK(other.form().parameters().text("reference_image") == name.toStdString());
        CHECK(missing.empty());
        // With the image closed it stays named, and is listed as missing.
        const std::vector<ImageSession*> none;
        other.set_open_sessions(sessions_of(none));
        missing = IconMissing{};
        REQUIRE(other.load_icon(icon, missing));
        CHECK(other.form().parameters().text("reference_image") == name.toStdString());
        CHECK(missing.fields ==
              QStringList{QStringLiteral("Reference image: %1 (not open)").arg(name)});
    }

    // A reference without stars fails, and the message names the image, not its key.
    std::unique_ptr<ImageSession> blank =
        environment.session(Image(field_width, field_height, 1), QStringLiteral("Blank.fits"));
    open.push_back(blank.get());
    window.open_images_changed();
    parameters = window.form().parameters();
    parameters.set("reference_image", std::string("Blank"));
    // Else the run would stop at the record of the run before.
    parameters.set("overwrite", true);
    window.form().set_parameters(parameters);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    INFO(window.message_label()->text().toStdString());
    CHECK(window.message_label()->text().contains(
        QStringLiteral("Blank (open image): no stars were found")));
    CHECK_FALSE(holds_key(window.message_label()->text()));
    CHECK_FALSE(logs_key(log));

    // A cancelled run ends.
    {
        QSemaphore gate;
        pool.start([&gate] { gate.acquire(); });
        REQUIRE(window.run());
        window.cancel();
        gate.release();
        REQUIRE(wait_until([&] { return finished.count() == 3; }, std::chrono::seconds(120)));
    }

    // Closed before the run: the box says so, and the run is refused.
    open.pop_back();
    blank.reset();
    window.open_images_changed();
    CHECK(image_box->currentText() == QStringLiteral("Blank (not open)"));
    CHECK(window.problem().contains(QStringLiteral("The reference Blank is not open")));
    CHECK_FALSE(window.run());
    // Renamed while chosen: the choice follows the image.
    parameters = window.form().parameters();
    parameters.set("reference_image", name.toStdString());
    window.form().set_parameters(parameters);
    stack->set_name(QStringLiteral("Stack of two nights"), true);
    window.open_images_changed();
    CHECK(window.form().parameters().text("reference_image") == "Stack of two nights");
    CHECK(window.problem().isEmpty());

    // A record only, the image renamed while the run waits: the choice follows the image when the
    // run ends, and the record names the image as it was taken, with its header, and no path.
    parameters = window.form().parameters();
    parameters.set("output", std::string("record"));
    parameters.set("overwrite", true);
    window.form().set_parameters(parameters);
    {
        QSemaphore gate;
        pool.start([&gate] { gate.acquire(); });
        REQUIRE(window.run());
        stack->set_name(QStringLiteral("Stack of three nights"), true);
        window.open_images_changed();
        gate.release();
        REQUIRE(wait_until([&] { return finished.count() == 4; }, std::chrono::seconds(120)));
    }
    REQUIRE(window.report().has_value());
    CHECK(window.report()->registered == 3);
    CHECK(window.form().parameters().text("reference_image") == "Stack of three nights");
    CHECK(window.icon().parameters.text("reference_image") == "Stack of three nights");
    const std::filesystem::path record_file = settings.directory / "out" / "registration.json";
    const starbench::RegistrationRecord record = starbench::read_registration_record(record_file);
    CHECK(record.reference.empty());
    CHECK(record.reference_image == "Stack of two nights");
    CHECK(record.reference_width == field_width);
    CHECK(record.reference_height == field_height);
    starbench::ImageMetadata kept;
    kept.keywords = record.reference_keywords;
    const auto object = std::find_if(kept.keywords.begin(), kept.keywords.end(),
                                     [](const HeaderKeyword& k) { return k.name == "OBJECT"; });
    REQUIRE(object != kept.keywords.end());
    CHECK(object->value == starbench::HeaderValue(std::string("Test field")));
    const auto frame_id = std::find_if(kept.keywords.begin(), kept.keywords.end(),
                                       [](const HeaderKeyword& k) { return k.name == "FRAMEID"; });
    REQUIRE(frame_id != kept.keywords.end());
    CHECK(frame_id->value == starbench::HeaderValue(std::int64_t{9000000000000001}));
    const starbench::WorldCoordinatesReading solved = starbench::read_world_coordinates(kept);
    REQUIRE(solved.solution.has_value());
    // A drizzle integration takes that header, and says whose it is.
    const starbench::Drizzle drizzle = starbench::drizzle_frames(record_file);
    CHECK(drizzle.report.reference_path.empty());
    CHECK(drizzle.report.reference_image == "Stack of two nights");
    CHECK(drizzle.report.included == 3);
    CHECK(std::any_of(drizzle.report.warnings.begin(), drizzle.report.warnings.end(),
                      [](const std::string& warning) {
                          return warning.find("open image Stack of two nights") !=
                                 std::string::npos;
                      }));
    const auto& written = drizzle.image.metadata().keywords;
    CHECK(std::any_of(written.begin(), written.end(),
                      [](const HeaderKeyword& k) { return k.name == "OBJECT"; }));
    CHECK(std::any_of(written.begin(), written.end(), [](const HeaderKeyword& k) {
        return k.name == "FRAMEID" &&
               k.value == starbench::HeaderValue(std::int64_t{9000000000000001});
    }));
    CHECK(starbench::read_world_coordinates(drizzle.image.metadata()).solution.has_value());
}

TEST_CASE("open image inputs: the words are German in the German program",
          "[app][open_image_inputs]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    CHECK(starbench::app::open_image_text(QStringLiteral("M31")) ==
          QStringLiteral("M31 (geöffnetes Bild)"));
    const starbench::app::OpenImageChoice closed(QStringLiteral("M31"));
    CHECK(closed.field_text() == QStringLiteral("M31 (nicht geöffnet)"));
    CHECK(starbench::app::open_image_problem(closed, QStringLiteral("Master-Bias")) ==
          QStringLiteral("M31, gewählt als Master-Bias, ist nicht geöffnet: Öffnen Sie es "
                         "wieder, oder wählen Sie ein anderes geöffnetes Bild oder eine Datei."));
    {
        QThreadPool pool;
        Log log;
        // The declaration takes its words when it is first made, here in English before.
        CHECK(QCoreApplication::translate("StarAlignment", "Open image") ==
              QStringLiteral("Geöffnetes Bild"));
        LocalNormalisationWindow window(pool, log);
        CHECK(window.reference_choose_button()->accessibleName() ==
              QStringLiteral("Referenz wählen"));
    }
    QCoreApplication::removeTranslator(&german);
}

TEST_CASE("open image inputs: an open image keeps the pattern of its colour filter array",
          "[app][open_image_inputs]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("this build has no XISF support");
    }
    TestSettings settings(QStringLiteral("open_image_inputs_mosaic"));
    // A 4 x 2 flat of 16-bit samples whose pattern, GRBG, only its ColorFilterArray element
    // records, with no BAYERPAT: greens 0x8000 and 0x6000, red 0x9000, blue 0x7000.
    const std::string xml =
        R"(<?xml version="1.0" encoding="UTF-8"?><xisf version="1.0">)"
        R"(<Image geometry="4:2:1" sampleFormat="UInt16" colorSpace="Gray" location="embedded">)"
        R"(<Data encoding="base64">AIAAkACAAJAAcABgAHAAYA==</Data>)"
        R"(<ColorFilterArray pattern="GRBG" width="2" height="2"/></Image></xisf>)";
    std::string bytes = "XISF0100";
    for (std::size_t i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<char>((xml.size() >> (8 * i)) & 0xFFU));
    }
    bytes.append(4, '\0');
    bytes += xml;
    const std::filesystem::path flat = settings.directory / "flat.xisf";
    starbench::test::write_file(flat, bytes);
    const starbench::ImageFileInfo flat_info = starbench::inspect_image(flat);
    REQUIRE(flat_info.cfa_pattern == "GRBG");

    // Opened as the program opens a file: the header names the pattern of the pixels.
    QThreadPool loading;
    QObject receiver;
    std::optional<starbench::app::Outcome<starbench::app::LoadedImage>> outcome;
    starbench::app::load_in_background(
        loading, &receiver, text_of(flat),
        [&](starbench::app::Outcome<starbench::app::LoadedImage> made) {
            outcome = std::move(made);
        });
    REQUIRE(wait_until([&] { return outcome.has_value(); }));
    auto* loaded = std::get_if<starbench::app::LoadedImage>(&*outcome);
    REQUIRE(loaded != nullptr);
    const starbench::CfaReading named =
        starbench::read_cfa_pattern(loaded->opened.document->metadata(), 1, 2);
    REQUIRE(named.pattern.has_value());
    CHECK(named.pattern->text() == "GRBG");
    SessionEnvironment environment;
    auto session =
        std::make_unique<ImageSession>(text_of(flat), std::move(loaded->opened),
                                       environment.devices, environment.pool, environment.log);
    const QString name = session->name();
    std::vector<ImageSession*> open{session.get()};

    // What Calibration reads before the run is the same for the file and for the image.
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.set_open_sessions(sessions_of(open));
    window.set_master(Master::flat, text_of(flat));
    // The file's header is read on the pool; the line says so until it is.
    REQUIRE(wait_until([&] {
        const QString text = window.facts_label(Master::flat)->text();
        return !text.isEmpty() && text != QStringLiteral("Reading the header...");
    }));
    const QString file_facts = window.facts_label(Master::flat)->text();
    CHECK(file_facts.contains(QStringLiteral("GRBG")));
    QMenu* menu = window.choose_button(Master::flat)->menu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    QAction* entry = nullptr;
    for (QAction* action : menu->actions()) {
        if (action->objectName() == QStringLiteral("open_image") && action->text() == name) {
            entry = action;
        }
    }
    REQUIRE(entry != nullptr);
    entry->trigger();
    REQUIRE(window.master_image(Master::flat) == name);
    CHECK(window.facts_label(Master::flat)->text() == file_facts);

    // The open render carries the same CFA information as the original file.
    starbench::CalibrationOptions from_file;
    from_file.master_flat = flat;
    starbench::CalibrationOptions from_image;
    starbench::app::FrameNames names;
    const auto written = names.add(from_image.io, *session);
    from_image.master_flat = written;
    const starbench::CalibrationMasters file_masters(from_file);
    const starbench::CalibrationMasters image_masters(from_image);
    REQUIRE(image_masters.flat_cfa_pattern().has_value());
    CHECK(image_masters.flat_cfa_pattern() == file_masters.flat_cfa_pattern());
    CHECK(image_masters.flat_normalisation() == starbench::FlatNormalisation::per_cfa_colour);
    CHECK(image_masters.flat_means() == file_masters.flat_means());
    const starbench::ImageFileInfo written_info = from_image.io.inspect(written);
    const Image written_image = from_image.io.load(written);
    CHECK(starbench::read_cfa_pattern(written_image.metadata(), 1, 2, &written_info).pattern ==
          starbench::read_cfa_pattern(starbench::load_image(flat).metadata(), 1, 2, &flat_info)
              .pattern);
    CHECK_FALSE(std::filesystem::exists(written));
}

TEST_CASE("open image inputs: an open image whose file records no known pattern records none",
          "[app][open_image_inputs]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("this build has no XISF support");
    }
    TestSettings settings(QStringLiteral("open_image_inputs_unknown_mosaic"));
    // The flat of the test above with a ColorFilterArray element of a pattern no debayering
    // knows, RGBW, and the keyword BAYERPAT = 'RGGB', which the element overrides when the file
    // is read.
    const std::string xml =
        R"(<?xml version="1.0" encoding="UTF-8"?><xisf version="1.0">)"
        R"(<Image geometry="4:2:1" sampleFormat="UInt16" colorSpace="Gray" location="embedded">)"
        R"(<Data encoding="base64">AIAAkACAAJAAcABgAHAAYA==</Data>)"
        R"(<FITSKeyword name="BAYERPAT" value="'RGGB'" comment=""/>)"
        R"(<ColorFilterArray pattern="RGBW" width="2" height="2"/></Image></xisf>)";
    std::string bytes = "XISF0100";
    for (std::size_t i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<char>((xml.size() >> (8 * i)) & 0xFFU));
    }
    bytes.append(4, '\0');
    bytes += xml;
    const std::filesystem::path flat = settings.directory / "flat.xisf";
    starbench::test::write_file(flat, bytes);
    const starbench::ImageFileInfo flat_info = starbench::inspect_image(flat);
    REQUIRE(flat_info.cfa_pattern == "RGBW");
    const starbench::CfaReading from_file =
        starbench::read_cfa_pattern(starbench::load_image(flat).metadata(), 1, 2, &flat_info);
    REQUIRE_FALSE(from_file.pattern.has_value());

    // Opened as the program opens a file: the header gives no pattern either.
    QThreadPool loading;
    QObject receiver;
    std::optional<starbench::app::Outcome<starbench::app::LoadedImage>> outcome;
    starbench::app::load_in_background(
        loading, &receiver, text_of(flat),
        [&](starbench::app::Outcome<starbench::app::LoadedImage> made) {
            outcome = std::move(made);
        });
    REQUIRE(wait_until([&] { return outcome.has_value(); }));
    auto* loaded = std::get_if<starbench::app::LoadedImage>(&*outcome);
    REQUIRE(loaded != nullptr);
    const starbench::CfaReading named =
        starbench::read_cfa_pattern(loaded->opened.document->metadata(), 1, 2);
    CHECK_FALSE(named.pattern.has_value());
    CHECK(named.unrecognised == from_file.unrecognised);
    SessionEnvironment environment;
    auto session =
        std::make_unique<ImageSession>(text_of(flat), std::move(loaded->opened),
                                       environment.devices, environment.pool, environment.log);
    const QString name = session->name();
    std::vector<ImageSession*> open{session.get()};

    // What Calibration reads before the run is the same for the file and for the image.
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.set_open_sessions(sessions_of(open));
    window.set_master(Master::flat, text_of(flat));
    REQUIRE(wait_until([&] {
        const QString text = window.facts_label(Master::flat)->text();
        return !text.isEmpty() && text != QStringLiteral("Reading the header...");
    }));
    const QString file_facts = window.facts_label(Master::flat)->text();
    QMenu* menu = window.choose_button(Master::flat)->menu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    QAction* entry = nullptr;
    for (QAction* action : menu->actions()) {
        if (action->objectName() == QStringLiteral("open_image") && action->text() == name) {
            entry = action;
        }
    }
    REQUIRE(entry != nullptr);
    entry->trigger();
    REQUIRE(window.master_image(Master::flat) == name);
    CHECK(window.facts_label(Master::flat)->text() == file_facts);

    // The open render carries the same CFA information as the original file.
    starbench::CalibrationOptions with_file;
    with_file.master_flat = flat;
    starbench::CalibrationOptions with_image;
    starbench::app::FrameNames names;
    const auto written = names.add(with_image.io, *session);
    with_image.master_flat = written;
    const starbench::CalibrationMasters file_masters(with_file);
    const starbench::CalibrationMasters image_masters(with_image);
    CHECK_FALSE(image_masters.flat_cfa_pattern().has_value());
    CHECK(image_masters.flat_normalisation() == file_masters.flat_normalisation());
    CHECK(image_masters.flat_means() == file_masters.flat_means());
    // Per colour is refused for the image as for the file.
    with_file.flat_normalisation = starbench::FlatNormalisation::per_cfa_colour;
    with_image.flat_normalisation = starbench::FlatNormalisation::per_cfa_colour;
    CHECK_THROWS_AS(starbench::CalibrationMasters(with_file), starbench::ProcessError);
    CHECK_THROWS_AS(starbench::CalibrationMasters(with_image), starbench::ProcessError);
    const starbench::ImageFileInfo written_info = with_image.io.inspect(written);
    const starbench::CfaReading from_written =
        starbench::read_cfa_pattern(with_image.io.load(written).metadata(), 1, 2, &written_info);
    CHECK_FALSE(from_written.pattern.has_value());
    CHECK(from_written.unrecognised == from_file.unrecognised);
    CHECK_FALSE(std::filesystem::exists(written));
}

TEST_CASE("open image inputs: an element of an unknown pattern names it in BAYERPAT, whatever "
          "the header held",
          "[app][open_image_inputs]") {
    // The file's ColorFilterArray element names RGBW; the header holds no BAYERPAT, one of a
    // pattern not known with offsets, or a known pattern of another kind with offsets.
    starbench::ImageFileInfo file;
    file.cfa_pattern = "RGBW";
    const std::vector<std::vector<starbench::HeaderKeyword>> headers{
        {},
        {{"BAYERPAT", std::string("CMYG"), ""},
         {"XBAYROFF", std::int64_t{1}, ""},
         {"YBAYROFF", std::int64_t{1}, ""}},
        {{"BAYERPAT", std::string("RGGB"), ""}, {"XBAYROFF", std::int64_t{1}, ""}},
    };
    for (std::size_t k = 0; k < headers.size(); ++k) {
        CAPTURE(k);
        Image image(4, 2, 1);
        image.metadata().keywords = headers[k];
        CHECK(starbench::app::name_cfa_pattern_as_loaded(image, file));
        const auto& keywords = image.metadata().keywords;
        const auto named = [&keywords](const char* name) {
            return std::count_if(
                keywords.begin(), keywords.end(),
                [name](const starbench::HeaderKeyword& keyword) { return keyword.name == name; });
        };
        CHECK(named("BAYERPAT") == 1);
        CHECK(named("XBAYROFF") == 0);
        CHECK(named("YBAYROFF") == 0);
        const starbench::HeaderKeyword* bayer = nullptr;
        for (const starbench::HeaderKeyword& keyword : keywords) {
            if (keyword.name == "BAYERPAT") {
                bayer = &keyword;
            }
        }
        REQUIRE(bayer != nullptr);
        CHECK(bayer->value == starbench::HeaderValue(std::string("RGBW")));
        const starbench::CfaReading reading = starbench::read_cfa_pattern(image.metadata(), 1, 2);
        CHECK_FALSE(reading.pattern.has_value());
        CHECK(reading.unrecognised);
        // Named so already: the header stays as it is.
        CHECK_FALSE(starbench::app::name_cfa_pattern_as_loaded(image, file));
    }
}

TEST_CASE("Star Alignment takes open frames at start and returns new images without files",
          "[app][open_image_inputs][star_alignment_window]") {
    TestSettings settings(QStringLiteral("alignment_open_frames"));
    Field field(settings.directory / "frames", true);
    SessionEnvironment environment;
    auto red = environment.session(std::move(field.reference), QStringLiteral("R.fits"));
    auto green =
        environment.session(starbench::load_image(field.paths[0]), QStringLiteral("G.fits"));
    auto blue =
        environment.session(starbench::load_image(field.paths[1]), QStringLiteral("B.fits"));
    std::vector<ImageSession*> open{red.get(), green.get(), blue.get()};
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    StarAlignmentWindow window(pool, log, &settings.store);
    window.set_open_sessions(sessions_of(open));
    REQUIRE(window.add_open_images({red->name(), green->name(), blue->name()}) == 3);
    CHECK(window.add_open_images({red->name()}) == 0);
    CHECK(window.output().return_images);
    CHECK_FALSE(window.folder_field()->isEnabled());
    CHECK(window.problem().isEmpty());
    window.set_reference(1);
    auto parameters = window.form().parameters();
    parameters.set("reference", std::string("marked"));
    parameters.set("output", std::string("images_and_record"));
    window.form().set_parameters(parameters);
    CHECK(window.problem().contains(QStringLiteral("registration record")));
    parameters.set("output", std::string("open_images"));
    window.form().set_parameters(parameters);
    green->set_name(QStringLiteral("Green"), true);
    window.open_images_changed();
    CHECK(window.frames().at(1) == QStringLiteral("Green"));

    const std::vector<starbench::app::ProcessIcon> icons{window.icon()};
    const auto bytes = starbench::app::write_process_icons(icons);
    const auto read = starbench::app::read_process_icons(bytes);
    REQUIRE(read.icons.size() == 1);
    IconMissing missing;
    REQUIRE(window.load_icon(read.icons.front(), missing));
    CHECK(missing.empty());
    CHECK(window.reference() == 1);
    CHECK(window.output().return_images);

    QStringList names;
    QObject::connect(&window, &StarAlignmentWindow::image_made, &window,
                     [&](const std::shared_ptr<Image>& result, const QString& name) {
                         CHECK(result->width() == field_width);
                         CHECK(result->height() == field_height);
                         names << name;
                     });
    QSignalSpy finished(&window, &StarAlignmentWindow::run_finished);
    QSemaphore gate;
    pool.start([&gate] { gate.acquire(); });
    const bool started = window.run();
    open.pop_back();
    blue.reset();
    window.open_images_changed();
    gate.release();
    REQUIRE(started);
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window.report().has_value());
    CHECK(window.report()->reference_index == 1);
    CHECK(window.report()->registered == 3);
    CHECK(window.report()->images.empty());
    const QStringList expected{QStringLiteral("R_registered"), QStringLiteral("Green_registered"),
                               QStringLiteral("B_registered")};
    CHECK(names == expected);
    // B was closed during alignment. The matching original and transform stay available.
    starbench::app::DrizzleWindow drizzle(pool, log, &settings.store);
    drizzle.alignment_source = [&] { return window.last_alignment(); };
    drizzle.use_last_alignment();
    REQUIRE(drizzle.record().has_value());
    CHECK(drizzle.record()->frames.size() == 3);
    CHECK(drizzle.record_path().isEmpty());
    CHECK(drizzle.problem().isEmpty());
    CHECK(window.problem().contains(QStringLiteral("not open")));
    CHECK_FALSE(window.run());

    // A mix of file and open frames. Cancelling the queued run publishes nothing.
    window.set_used(2, false);
    REQUIRE(window.add_files({text_of(field.paths[2])}) == 1);
    pool.start([&gate] { gate.acquire(); });
    const bool queued = window.run();
    window.cancel();
    gate.release();
    REQUIRE(queued);
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    CHECK(names == expected);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 3; }, std::chrono::seconds(120)));
    REQUIRE(names.size() == 6);
    CHECK(names.back() == QStringLiteral("light_3_registered"));
}

TEST_CASE("Integration keeps mixed input choices and a memory destination in an icon",
          "[app][open_image_inputs]") {
    TestSettings settings(QStringLiteral("integration_open_frames"));
    Field field(settings.directory / "frames", true);
    SessionEnvironment environment;
    auto red = environment.session(std::move(field.reference), QStringLiteral("R.fits"));
    std::vector<ImageSession*> open{red.get()};
    QThreadPool pool;
    Log log;
    starbench::app::IntegrationWindow window(pool, log, &settings.store);
    window.set_open_sessions(sessions_of(open));
    auto* workspace = window.findChild<starbench::app::FrameWorkspace*>();
    REQUIRE(workspace != nullptr);
    workspace->selected({red->name(), red->name()});
    REQUIRE(window.add_files(field.files()) == 3);
    auto icon = window.icon();
    const auto& list = icon.lists.at(QStringLiteral("frames"));
    REQUIRE(list.size() == 4);
    CHECK(list.front().image);
    CHECK_FALSE(list.back().image);
    CHECK(icon.destination == QStringLiteral("memory"));
    const std::vector<starbench::app::ProcessIcon> icons{icon};
    const auto read = starbench::app::read_process_icons(starbench::app::write_process_icons(icons));
    REQUIRE(read.icons.size() == 1);
    IconMissing missing;
    REQUIRE(window.load_icon(read.icons.front(), missing));
    CHECK(window.problem().isEmpty());
    open.clear();
    red.reset();
    window.open_images_changed();
    CHECK(window.problem().contains(QStringLiteral("not open")));
    CHECK_FALSE(window.run());
}
