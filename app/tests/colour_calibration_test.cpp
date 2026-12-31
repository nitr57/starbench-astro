// SPDX-License-Identifier: GPL-3.0-or-later

// Spectrophotometric Colour Calibration in the program: its entry in the Colour group, found by
// its short name; its process window without a preview, with the panel that imports curves and
// shows the fit (colour_calibration_panel.h); a run on a synthetic field of black-body stars
// with a local catalogue of their spectra (no network: online queries are off), whose step the
// history keeps with the fitted factors; the refusal of an image without a solution and the
// solve first; cancelling; a process icon, which fits anew; a curve imported and one that has
// gone; the camera described as its owner knows it, by maker and model in two lists that agree
// with the value, with only the rows that mean something for the kind of camera, and the note
// on curves that end before the infrared, whole at the window's least height; no adjustment
// layer; a field
// without spectra, whose stars count as black bodies; apply_process of the MCP tools; and what
// the target's header suggests for the camera (camera_suggestion_box.h), here and in Dual-Band
// Separation, taken by itself only into a form nobody set. The field
// and its catalogue come from the engine tests' helpers (plate_test_support.h,
// catalogue_test_support.h).

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/broadband_star_colour.h>
#include <starbench/catalogue_colour_calibration.h>

#include "app_test_support.h"
#include "camera_suggestion_box.h"
#include "catalogue_settings.h"
#include "catalogue_test_support.h"
#include "channel_commands.h"
#include "channel_dialog.h"
#include "colour_calibration_panel.h"
#include "dual_band_panel.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "plate_test_support.h"
#include "process_catalogue.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_window.h"
#include "steady_text.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/camera_suggestions.h>
#include <starbench/channels.h>
#include <starbench/dual_band.h>
#include <starbench/flux_scale.h>
#include <starbench/image_io.h>
#include <starbench/spectral_curves.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMdiArea>
#include <QPoint>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using starbench::CatalogueColourCalibration;
using starbench::ParameterSet;
using starbench::Process;
using starbench::app::ColourCalibrationPanel;
using starbench::app::FloatingProcessWindow;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::ProcessWindow;
using starbench::app::SteadyText;
using starbench::app::StepResult;
using starbench::app::test::ScreenRoom;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

const Process& spcc() { return *starbench::find_process(starbench::colour_calibration_identifier); }

/// A main window with the synthetic colour field open (RA 150, Dec +30, 3 arcsec/pixel, the
/// channel gains 0.7, 1 and 0.55), solved or not, and a local catalogue of its stars with their
/// spectra (or a share of them) as the program's catalogue, with online queries off. Imported
/// curves go to a folder of the test.
struct Fixture {
    explicit Fixture(const char* name, bool solved = true, double spectrum_share = 1.0)
        : directory(starbench::test::fresh_directory(std::string("app_colour_") + name)),
          settings(QStringLiteral("colour-calibration-") + QString::fromLatin1(name)) {
        starbench::set_curve_folder(directory / "curves");
        starbench::test::ColourFieldSpec spec;
        spec.spectrum_share = spectrum_share;
        starbench::test::ColourField field = starbench::test::make_colour_field(spec);
        if (!solved) {
            starbench::remove_world_coordinates(field.image.metadata());
        }
        original = field.image;
        const auto file = directory / "colour.fits";
        starbench::save_image(field.image, file);
        starbench::test::FakeArchive archive(field.sky);
        archive.spectrum_of = [&](std::int64_t source_id) { return field.spectra.at(source_id); };
        starbench::CatalogueBuildRequest request;
        request.centre = spec.centre;
        request.radius = 1.0;
        request.magnitude_limit = 20.0;
        request.spectra = true;
        request.spectra_limit = 15.0;
        starbench::build_local_catalogue(directory / "catalogue", request, archive);
        starbench::app::CatalogueChoice choice;
        choice.online = starbench::app::OnlineCatalogueAccess::never;
        choice.local_folder = text_of(directory / "catalogue");
        starbench::app::store_catalogue_choice(settings.store, choice);

        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        window.open_files({text_of(file)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
    }
    ~Fixture() { starbench::set_curve_folder({}); }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    [[nodiscard]] ImageWindow& image() const { return *window.active_image_window(); }
    [[nodiscard]] const starbench::Document& document() const {
        return image().session().document();
    }

    ProcessWindow& open() {
        ProcessWindow* opened = window.open_process_window(spcc());
        REQUIRE(opened != nullptr);
        return *opened;
    }

    /// Clicks Apply and waits until the step has ended.
    void apply(ProcessWindow& process_window) {
        REQUIRE(process_window.apply_button()->isEnabled());
        process_window.apply_button()->click();
        REQUIRE(wait_until([&] { return !image().session().busy(); }));
    }

    /// The parameters of the latest step of the history.
    [[nodiscard]] ParameterSet last_step() const {
        const auto& history = document().history();
        REQUIRE_FALSE(history.empty());
        REQUIRE(history.back().process);
        return history.back().process->parameter_set(spcc());
    }

    std::filesystem::path directory;
    starbench::Image original;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// A curve file of a Gaussian band, as a filter maker might publish it.
std::filesystem::path write_band(const std::filesystem::path& folder, const std::string& name,
                                 double centre) {
    std::filesystem::create_directories(folder);
    const auto file = folder / (name + ".csv");
    std::ofstream out(file);
    out << "wavelength_nm,transmission\n";
    for (int wavelength = 330; wavelength <= 1050; wavelength += 5) {
        const double t = (wavelength - centre) / 45.0;
        out << wavelength << ',' << std::exp(-0.5 * t * t) << '\n';
    }
    return file;
}

} // namespace

TEST_CASE("colour calibration: the entry, found by its short name, opens a window without a "
          "preview",
          "[app][colour_calibration]") {
    Fixture fixture("window");
    starbench::app::ToolPanel& panel = fixture.window.tool_panel();
    panel.set_search(QStringLiteral("SPCC"));
    const auto listed = panel.listed();
    CHECK(std::any_of(listed.begin(), listed.end(), [](const auto& entry) {
        return entry.identifier() == starbench::colour_calibration_identifier;
    }));
    panel.set_search(QStringLiteral("spectrophotometric"));
    CHECK_FALSE(panel.listed().empty());
    panel.set_search(QString());
    CHECK(panel.group_titles().contains(QStringLiteral("Colour")));

    ProcessWindow& process_window = fixture.open();
    CHECK(process_window.preview_box()->isHidden());
    CHECK_FALSE(process_window.preview_box()->isEnabled());
    ColourCalibrationPanel* colour = process_window.colour_panel();
    REQUIRE(colour != nullptr);
    CHECK(colour->note()->text().contains(QStringLiteral("No live preview")));
    CHECK(colour->summary()->isHidden());
    CHECK(colour->plot()->isHidden());
    CHECK(process_window.apply_button()->isEnabled());
    // No other process window has the panel.
    ProcessWindow* other = fixture.window.open_process_window(*starbench::find_process("invert"));
    CHECK(other->colour_panel() == nullptr);
    // It cannot be an adjustment layer.
    CHECK_FALSE(starbench::app::suits_adjustment_layer(spcc().declaration()));
}

TEST_CASE("colour calibration: Broadband Star Colour shares the panel and shows where the "
          "stars' colours came from",
          "[app][colour_calibration][star_colour]") {
    Fixture fixture("star_colour");
    ProcessWindow* window = fixture.window.open_process_window(
        *starbench::find_process(starbench::broadband_star_colour_identifier));
    REQUIRE(window != nullptr);
    CHECK(window->preview_box()->isHidden());
    ColourCalibrationPanel* colour = window->colour_panel();
    REQUIRE(colour != nullptr);
    CHECK(colour->note()->text().contains(QStringLiteral("measures the stars")));
    CHECK(colour->summary()->isHidden());

    auto found = std::make_shared<starbench::BroadbandStarColours>();
    found->stars.resize(12);
    found->counts[static_cast<std::size_t>(starbench::StarColourSource::spectrum)] = 7;
    found->counts[static_cast<std::size_t>(starbench::StarColourSource::measured)] = 5;
    found->catalogue_asked = true;
    found->magnitude_limit = 16.5;
    found->anchor = starbench::ChannelAnchor::calibration;
    found->warnings.push_back("A warning.");
    const std::any findings = std::shared_ptr<const starbench::BroadbandStarColours>(found);
    colour->show_findings(findings);
    CHECK_FALSE(colour->summary()->isHidden());
    CHECK(colour->summary()->text().contains(QStringLiteral("12 found; 7 from spectra")));
    CHECK(colour->summary()->text().contains(QStringLiteral("anchored on the image's colour")));
    CHECK(colour->warnings()->text() == QStringLiteral("A warning."));
    // Without the catalogue's anchor there is no fit to plot.
    CHECK(colour->plot()->isHidden());
    CHECK(starbench::app::colour_fit_sentence(findings).contains(QStringLiteral("7 from spectra")));
    CHECK(starbench::app::colour_fit_json(findings).isEmpty());
    const QJsonObject json = starbench::app::star_colour_json(findings);
    CHECK(json.value(QStringLiteral("stars")).toInt() == 12);
    CHECK(json.value(QStringLiteral("sources"))
              .toObject()
              .value(QStringLiteral("measured"))
              .toInt() == 5);
    CHECK(json.value(QStringLiteral("anchor")).toString() == QStringLiteral("calibration"));
    colour->clear_findings();
    CHECK(colour->summary()->isHidden());
}

TEST_CASE("colour calibration: at its least height the window shows every note whole, held in "
          "the workspace and floating",
          "[app][colour_calibration][process_window]") {
    for (const std::string_view identifier :
         {starbench::colour_calibration_identifier, starbench::broadband_star_colour_identifier}) {
        for (const bool held : {true, false}) {
            INFO("process " << identifier << (held ? ", held" : ", floating"));
            QThreadPool pool;
            TestSettings settings(QStringLiteral("colour-calibration-least"));
            const ScreenRoom screen(QRect(0, 0, 1920, 1080));
            MainWindow window(pool, settings.settings);
            window.resize(1366, 768);
            window.move(0, 0);
            window.show();
            REQUIRE(QTest::qWaitForWindowExposed(&window));
            const starbench::Process& process = *starbench::find_process(identifier);
            const auto settle = [] {
                for (int i = 0; i < 4; ++i) {
                    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
                    QApplication::processEvents();
                }
            };
            // Its least height, measured where it has all the room it asks for.
            ProcessWindow* opened = window.open_process_window(process);
            REQUIRE(opened != nullptr);
            FloatingProcessWindow* floating = window.floating_window_of(opened);
            REQUIRE(floating != nullptr);
            settle();
            const int least = floating->layout()->minimumSize().height();
            floating->close();
            settle();
            // Opened again into a room exactly as high as that: the workspace of a lower main
            // window, or a lower screen beside a main window whose workspace cannot hold it.
            auto* workspace = window.findChild<QMdiArea*>(QStringLiteral("workspace"));
            REQUIRE(workspace != nullptr);
            // The main window's own minimum height may exceed the frame we want to test.
            QWidget* viewport = workspace->viewport();
            viewport->setFixedHeight(held ? least : least - 1);
            settle();
            const auto key =
                QString::fromStdString(std::string(starbench::app::window_process(identifier)));
            window.process_window_places().remember(key, viewport->mapToGlobal(QPoint()),
                                                    std::nullopt);
            if (!held) {
                FloatingProcessWindow::set_room_for_tests(QRect(0, 0, 1920, least));
            }
            opened = window.open_process_window(process);
            REQUIRE(opened != nullptr);
            floating = window.floating_window_of(opened);
            REQUIRE(floating != nullptr);
            settle();
            CHECK(floating->held() == held);
            CAPTURE(least, floating->room().height());
            CHECK(floating->height() == least);
            ColourCalibrationPanel* colour = opened->colour_panel();
            REQUIRE(colour != nullptr);
            // No findings were shown, so they keep no room.
            for (const QWidget* part : std::initializer_list<const QWidget*>{
                     colour->summary(), colour->warnings(), colour->plot()}) {
                CHECK(part->isHidden());
                CHECK_FALSE(part->sizePolicy().retainSizeWhenHidden());
            }
            const QRect frame = floating->frame();
            SteadyText* note = colour->note();
            REQUIRE(note->possible_texts().size() > 1);
            for (const QString& text : note->possible_texts()) {
                CAPTURE(text);
                note->setText(text);
                settle();
                CHECK_FALSE(note->cut());
                CHECK(note->height() == note->reserved_height(note->width()));
                CHECK(floating->frame() == frame);
            }
        }
    }
}

TEST_CASE("colour calibration: a run applies the fitted factors as a step and shows the fit",
          "[app][colour_calibration]") {
    Fixture fixture("run");
    ProcessWindow& process_window = fixture.open();
    const std::size_t steps = fixture.document().history().size();
    QSignalSpy said(&fixture.image().session(), &starbench::app::ImageSession::step_text_changed);
    fixture.apply(process_window);
    INFO(process_window.message_label()->text().toStdString());
    REQUIRE(fixture.document().history().size() == steps + 1);
    // While it ran, the window said what the catalogue was asked and where the stars came from.
    QStringList texts;
    for (const auto& arguments : said) {
        CHECK(arguments.at(0).value<QObject*>() == &process_window);
        texts << arguments.at(1).toString();
    }
    INFO(texts.join(QLatin1Char('|')).toStdString());
    CHECK(texts
              .filter(QStringLiteral("Asking the catalogue for the stars in the image down to "
                                     "G = 15.0"))
              .size() == 1);
    CHECK(texts.filter(QStringLiteral("come from the local catalogue")).size() >= 1);
    for (const QString& text : texts) {
        CHECK(text.startsWith(QStringLiteral("Spectrophotometric Colour Calibration: ")));
    }

    // The history keeps the factors, and its result is the process with them.
    const ParameterSet kept = fixture.last_step();
    CHECK(kept.choice("factors") == "given");
    CHECK(kept.real("green_factor") == 1.0);
    CHECK(kept.real("red_factor") == Catch::Approx(1.16).epsilon(0.02));
    CHECK(kept.real("blue_factor") == Catch::Approx(2.62).epsilon(0.02));
    starbench::Image expected = fixture.original;
    spcc().apply(expected, kept);
    const starbench::Image& now = *fixture.document().layer_at(0).pixels();
    CHECK(std::equal(now.samples().begin(), now.samples().end(), expected.samples().begin()));

    // The message names the factors and the stars; the panel shows the fit.
    CHECK(process_window.message_label()->text().contains(QStringLiteral("red_factor=")));
    CHECK(process_window.message_label()->text().contains(QStringLiteral("all with a spectrum.")));
    ColourCalibrationPanel& colour = *process_window.colour_panel();
    REQUIRE(colour.findings() != nullptr);
    CHECK(colour.findings()->factors[0] == kept.real("red_factor"));
    CHECK(colour.summary()->isVisible());
    CHECK(colour.summary()->text().startsWith(QStringLiteral("Factors: red ")));
    CHECK(colour.summary()->text().contains(QStringLiteral("used")));
    CHECK(colour.summary()->text().contains(QStringLiteral("Scatter: ")));
    CHECK(colour.warnings()->isHidden());
    CHECK(colour.plot()->isVisible());
    CHECK(colour.plot()->points() > 60);
    // The plot draws without trouble.
    const QPixmap drawn = colour.plot()->grab();
    CHECK_FALSE(drawn.isNull());

    // Undo takes the step back; the step recomputes without the catalogue.
    fixture.image().session().undo(nullptr);
    REQUIRE(wait_until([&] { return !fixture.image().session().busy(); }));
    CHECK(fixture.document().history_position() == steps);
}

TEST_CASE("colour calibration: an image without a solution is refused, or solved first",
          "[app][colour_calibration]") {
    Fixture fixture("unsolved", false);
    ProcessWindow& process_window = fixture.open();
    const std::size_t steps = fixture.document().history().size();
    fixture.apply(process_window);
    CHECK(fixture.document().history().size() == steps);
    const QString message = process_window.message_label()->text();
    INFO(message.toStdString());
    CHECK(message.contains(QStringLiteral("Plate Solve")));
    CHECK(message.contains(QStringLiteral("The image is unchanged")));
    CHECK(process_window.colour_panel()->summary()->isHidden());

    ParameterSet parameters = process_window.form().parameters();
    parameters.set("solve_first", true);
    process_window.form().set_parameters(parameters);
    fixture.apply(process_window);
    INFO(process_window.message_label()->text().toStdString());
    REQUIRE(fixture.document().history().size() == steps + 1);
    CHECK(starbench::read_world_coordinates(fixture.document().metadata()).solution);
    CHECK(fixture.last_step().choice("factors") == "given");
    CHECK(process_window.colour_panel()->summary()->text().contains(QStringLiteral("solved")));
}

TEST_CASE("colour calibration: an RGB combined from three solved channels is solved at once",
          "[app][colour_calibration][channels]") {
    Fixture fixture("combined");
    // The channels of the field as files, each solved on its own: green and blue a few
    // hundredths of a pixel away from red, as independent solutions of registered images are.
    const std::vector<starbench::Image> parts =
        starbench::split_channels(fixture.original, "field");
    const auto red_solution = starbench::read_world_coordinates(parts[0].metadata()).solution;
    REQUIRE(red_solution);
    QStringList files;
    for (std::size_t c = 0; c < parts.size(); ++c) {
        starbench::Image part = parts[c];
        starbench::WorldCoordinates own = *red_solution;
        own.reference_pixel.x += 0.03 * static_cast<double>(c);
        own.reference_pixel.y -= 0.02 * static_cast<double>(c);
        starbench::write_world_coordinates(part.metadata(), own);
        const auto file = fixture.directory /
                          ("field_" + std::string(starbench::colour_channel_suffix(c)) + ".fits");
        starbench::save_image(part, file);
        files << text_of(file);
    }
    fixture.window.open_files(files);
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));

    auto* commands = fixture.window.findChild<starbench::app::ChannelCommands*>(
        QStringLiteral("channel_commands"));
    REQUIRE(commands != nullptr);
    starbench::app::ChannelCombineWindow* combine = commands->open_combine_window();
    REQUIRE(combine != nullptr);
    combine->choose_preset(QStringLiteral("rgb"));
    REQUIRE(combine->message().isEmpty());
    const auto before = fixture.window.image_windows().size();
    REQUIRE(combine->combine());
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == before + 1; }));
    ImageWindow& combined = fixture.image();
    REQUIRE(combined.session().name() == QStringLiteral("RGB"));
    const starbench::Image& samples = *combined.session().image();
    CHECK(std::equal(samples.samples().begin(), samples.samples().end(),
                     fixture.original.samples().begin(), fixture.original.samples().end()));

    // The red channel's solution, so the window's bar shows the image as solved and the sky
    // under the pointer.
    const auto solution = starbench::read_world_coordinates(fixture.document().metadata()).solution;
    REQUIRE(solution);
    CHECK(*solution == *red_solution);
    const auto& cells = combined.title_bar_contents().cells;
    CHECK(std::any_of(cells.begin(), cells.end(), [](const auto& cell) {
        return cell.text == QStringLiteral("plate solved");
    }));
    emit combined.view().pointer_moved(QPoint(40, 30));
    const auto& readout = combined.title_bar_contents().readout;
    REQUIRE(readout.size() >= 4);
    CHECK(readout[2].text.startsWith(QStringLiteral("RA ")));
    CHECK(readout[3].text.startsWith(QStringLiteral("Dec ")));

    // The calibration takes it as it is: with its settings as they start (no solving first) it
    // applies, and the header keeps the solution it had.
    ProcessWindow& process_window = fixture.open();
    REQUIRE(process_window.target() == &combined.session());
    const std::size_t steps = fixture.document().history().size();
    fixture.apply(process_window);
    INFO(process_window.message_label()->text().toStdString());
    REQUIRE(fixture.document().history().size() == steps + 1);
    CHECK(fixture.last_step().real("red_factor") == Catch::Approx(1.16).epsilon(0.02));
    CHECK(fixture.last_step().real("blue_factor") == Catch::Approx(2.62).epsilon(0.02));
    CHECK(starbench::read_world_coordinates(fixture.document().metadata()).solution == solution);
    CHECK_FALSE(
        process_window.colour_panel()->summary()->text().contains(QStringLiteral("solved")));
}

TEST_CASE("colour calibration: Cancel stops the run and leaves the image",
          "[app][colour_calibration]") {
    Fixture fixture("cancel");
    ProcessWindow& process_window = fixture.open();
    const std::size_t steps = fixture.document().history().size();
    process_window.apply_button()->click();
    REQUIRE(fixture.image().session().busy());
    CHECK(process_window.cancel_button()->isVisible());
    process_window.cancel_button()->click();
    REQUIRE(wait_until([&] { return !fixture.image().session().busy(); }));
    CHECK(fixture.document().history().size() == steps);
    CHECK(process_window.message_label()->text().contains(QStringLiteral("cancelled")));
}

TEST_CASE("colour calibration: a process icon keeps the settings and fits anew",
          "[app][colour_calibration]") {
    Fixture fixture("icon");
    ProcessWindow& process_window = fixture.open();
    starbench::app::ProcessIconWorkspace& icons = fixture.window.process_icons();
    const auto id = icons.keep(process_window);
    const starbench::app::ProcessIcons::Entry* entry = icons.icons().find(id);
    REQUIRE(entry != nullptr);
    CHECK(entry->icon.parameters.choice("factors") == "fit");

    bool done = false;
    QObject::connect(&icons, &starbench::app::ProcessIconWorkspace::run_finished,
                     [&](bool success, const QString& message) {
                         INFO(message.toStdString());
                         CHECK(success);
                         done = true;
                     });
    REQUIRE(icons.apply(fixture.image().session(), {entry->icon}));
    REQUIRE(wait_until([&] { return done; }));
    const ParameterSet kept = fixture.last_step();
    CHECK(kept.choice("factors") == "given");
    CHECK(kept.real("red_factor") == Catch::Approx(1.16).epsilon(0.02));
}

TEST_CASE("colour calibration: an imported curve is a choice at once, and a vanished one a "
          "problem",
          "[app][colour_calibration]") {
    Fixture fixture("curves");
    ProcessWindow& process_window = fixture.open();
    ColourCalibrationPanel& colour = *process_window.colour_panel();
    const auto file = write_band(fixture.directory / "downloads", "my_red", 640.0);
    REQUIRE(colour.import_curve(text_of(file), starbench::CurveKind::filter));
    CHECK(colour.note()->text().contains(QStringLiteral("my_red")));
    // Imported again with other values, it is replaced only when the user says so.
    (void)write_band(fixture.directory / "downloads", "my_red", 660.0);
    const auto before = starbench::find_curve("my_red");
    REQUIRE(before);
    {
        starbench::app::test::QuestionAnswerer keep(QStringLiteral("Cancel"));
        CHECK_FALSE(colour.import_curve(text_of(file), starbench::CurveKind::filter));
        REQUIRE(keep.texts().size() == 1);
        CHECK(keep.texts().front().contains(QStringLiteral("my_red")));
        CHECK(keep.defaults().front() == QStringLiteral("Cancel"));
    }
    CHECK(colour.note()->text().contains(QStringLiteral("not imported")));
    CHECK(starbench::find_curve("my_red") == before);
    {
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        CHECK(colour.import_curve(text_of(file), starbench::CurveKind::filter));
        CHECK(replace.texts().size() == 1);
    }
    CHECK(colour.note()->text().contains(QStringLiteral("Imported")));
    const auto replaced = starbench::find_curve("my_red");
    REQUIRE(replaced);
    CHECK(replaced->value_at(660.0) > before->value_at(660.0));
    // A curve of another kind: the question says what would be replaced by what.
    {
        starbench::app::test::QuestionAnswerer keep(QStringLiteral("Cancel"));
        CHECK_FALSE(colour.import_curve(text_of(file), starbench::CurveKind::sensor));
        REQUIRE(keep.texts().size() == 1);
        CHECK(keep.texts().front().contains(
            QStringLiteral("\"Filter or Channel Response\" would be replaced by \"Sensor "
                           "Quantum Efficiency\"")));
        CHECK(keep.defaults().front() == QStringLiteral("Cancel"));
    }
    CHECK(starbench::find_curve("my_red") == replaced);
    {
        starbench::app::test::QuestionAnswerer same(QStringLiteral("Cancel"));
        CHECK_FALSE(colour.import_curve(text_of(file), starbench::CurveKind::filter));
        REQUIRE(same.texts().size() == 1);
        CHECK_FALSE(same.texts().front().contains(QStringLiteral("another kind")));
    }
    // The import of before did not say whether it is a filter or a colour sensor's channel, so
    // nothing speaks of another kind; replaced, the curve has the mark, and a filter would replace
    // a channel.
    {
        using starbench::CurveResponse;
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        CHECK(colour.import_curve(text_of(file), starbench::CurveKind::filter,
                                  CurveResponse::colour_sensor));
        REQUIRE(replace.texts().size() == 1);
        CHECK_FALSE(replace.texts().front().contains(QStringLiteral("another kind")));
    }
    {
        const auto marked = starbench::find_curve("my_red");
        REQUIRE(marked);
        CHECK(starbench::colour_sensor_channel(*marked));
        starbench::app::test::QuestionAnswerer keep(QStringLiteral("Cancel"));
        CHECK_FALSE(colour.import_curve(text_of(file), starbench::CurveKind::filter,
                                        starbench::CurveResponse::filter));
        REQUIRE(keep.texts().size() == 1);
        CHECK(keep.texts().front().contains(
            QStringLiteral("\"Colour Sensor Channel\" would be replaced by \"Filter\"")));
    }
    {
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        CHECK(colour.import_curve(text_of(file), starbench::CurveKind::filter));
    }
    CHECK(starbench::find_curve("my_red") == replaced);
    // A stored curve that cannot be read is no reason to refuse the file: the window asks.
    const auto stored = starbench::curve_folder() / "my_red.csv";
    REQUIRE(std::filesystem::exists(stored));
    std::ofstream(stored) << "# identifier: my_red\n400,x\n";
    REQUIRE_FALSE(starbench::find_curve("my_red"));
    {
        starbench::app::test::QuestionAnswerer keep(QStringLiteral("Cancel"));
        CHECK_FALSE(colour.import_curve(text_of(file), starbench::CurveKind::filter));
        REQUIRE(keep.texts().size() == 1);
        CHECK(keep.texts().front().contains(QStringLiteral("cannot be used")));
        CHECK(keep.defaults().front() == QStringLiteral("Cancel"));
    }
    CHECK(colour.note()->text().contains(QStringLiteral("not imported")));
    CHECK_FALSE(starbench::find_curve("my_red"));
    {
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        CHECK(colour.import_curve(text_of(file), starbench::CurveKind::filter));
        CHECK(replace.texts().size() == 1);
    }
    CHECK(starbench::find_curve("my_red") == replaced);
    // The identifier of a curve that comes with Starbench is refused without a question.
    {
        starbench::app::test::QuestionAnswerer none(QStringLiteral("Replace"));
        const auto taken = write_band(fixture.directory / "downloads", "ideal_red", 640.0);
        CHECK_FALSE(colour.import_curve(text_of(taken), starbench::CurveKind::filter));
        CHECK(none.texts().isEmpty());
        // Nor is there a question where a curve of that identifier was imported before it came with
        // Starbench.
        const auto earlier = starbench::curve_folder() / "ideal_red.csv";
        std::filesystem::copy_file(stored, earlier);
        std::string text;
        {
            std::ifstream in(earlier);
            text.assign(std::istreambuf_iterator<char>(in), {});
        }
        const auto at = text.find("my_red");
        REQUIRE(at != std::string::npos);
        text.replace(at, 6, "ideal_red");
        std::ofstream(earlier, std::ios::trunc) << text;
        CHECK_FALSE(colour.import_curve(text_of(taken), starbench::CurveKind::filter));
        CHECK(none.texts().isEmpty());
        CHECK(colour.note()->text().contains(QStringLiteral("comes with Starbench")));
        std::filesystem::remove(earlier);
    }
    CHECK(colour.note()->text().contains(QStringLiteral("not imported")));

    // Imported curves have their own entry among the makers.
    auto* red_maker = process_window.findChild<QComboBox*>(QStringLiteral("red_filter_maker"));
    REQUIRE(red_maker != nullptr);
    CHECK(red_maker->findData(QStringLiteral("group:Imported")) >= 0);
    ParameterSet parameters = process_window.form().parameters();
    parameters.set("camera", std::string("mono"));
    parameters.set("red_filter", std::string("my_red"));
    process_window.form().set_parameters(parameters);
    auto* red = process_window.findChild<QComboBox*>(QStringLiteral("red_filter"));
    REQUIRE(red != nullptr);
    CHECK(red_maker->currentData().toString() == QStringLiteral("group:Imported"));
    CHECK(red->currentData().toString() == QStringLiteral("my_red"));
    CHECK(process_window.problem_label()->isHidden());
    CHECK(process_window.apply_button()->isEnabled());

    // The curve goes; listed again, the choice says so and Apply is off.
    starbench::remove_imported_curve("my_red");
    process_window.form().refresh_choices();
    INFO(process_window.problem_label()->text().toStdString());
    CHECK(process_window.problem_label()->isVisible());
    CHECK(process_window.problem_label()->text().contains(QStringLiteral("my_red")));
    CHECK_FALSE(process_window.apply_button()->isEnabled());
}

TEST_CASE("colour calibration: the camera by maker and model, with only the rows it needs",
          "[app][colour_calibration]") {
    Fixture fixture("camera");
    ProcessWindow& process_window = fixture.open();
    ColourCalibrationPanel& colour = *process_window.colour_panel();
    const auto combo = [&](const char* name) {
        auto* found = process_window.findChild<QComboBox*>(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return found;
    };
    const auto shown = [&](const char* name) { return !combo(name)->isHidden(); };
    // Hidden by the values, not by a folded section.
    const auto row_shown = [&](const char* name) {
        const auto* label =
            process_window.findChild<QLabel*>(QString::fromLatin1(name) + QStringLiteral("_label"));
        REQUIRE(label != nullptr);
        return !label->isHidden();
    };
    process_window.form().fold_all_sections(false);

    // Not known: no sensor, glass or filters to choose; the filter in front stays.
    QComboBox* camera = combo("camera");
    // A short choice without makers stays one list.
    CHECK(process_window.findChild<QComboBox*>(QStringLiteral("camera_maker")) == nullptr);
    CHECK(process_window.form().parameters().choice("camera") == "not_known");
    for (const char* row :
         {"colour_sensor", "sensor", "glass", "filters", "red_filter", "red_centre"}) {
        INFO(row);
        CHECK_FALSE(row_shown(row));
    }
    CHECK(row_shown("front_filter"));

    // A colour camera: its sensor and glass, no channels of their own.
    camera->setCurrentIndex(camera->findData(QStringLiteral("colour")));
    CHECK(row_shown("colour_sensor"));
    CHECK(row_shown("glass"));
    for (const char* row : {"sensor", "filters", "red_filter", "green_filter", "red_centre"}) {
        INFO(row);
        CHECK_FALSE(row_shown(row));
    }
    // Maker, then model: one setting.
    QComboBox* maker = combo("colour_sensor_maker");
    QComboBox* model = combo("colour_sensor");
    CHECK(maker->itemData(0).toString() == QStringLiteral("option:ideal"));
    CHECK_FALSE(shown("colour_sensor"));
    maker->setCurrentIndex(maker->findData(QStringLiteral("group:Sony")));
    CHECK(shown("colour_sensor"));
    REQUIRE(model->findData(QStringLiteral("spcc.sony_imx571")) >= 0);
    CHECK(model->findData(QStringLiteral("spcc.canon_eos20d")) < 0);
    model->setCurrentIndex(model->findData(QStringLiteral("spcc.sony_imx571")));
    ParameterSet parameters = process_window.form().parameters();
    CHECK(parameters.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(model->currentText() == QStringLiteral("IMX571"));
    // The value set from outside shows in both lists.
    parameters.set("colour_sensor", std::string("spcc.canon_eos20d"));
    process_window.form().set_parameters(parameters);
    CHECK(maker->currentData().toString() == QStringLiteral("group:Canon"));
    CHECK(model->currentData().toString() == QStringLiteral("spcc.canon_eos20d"));
    // Back to a maker, its model chosen last.
    maker->setCurrentIndex(maker->findData(QStringLiteral("group:Sony")));
    CHECK(process_window.form().parameters().choice("colour_sensor") == "spcc.sony_imx571");

    // Curves that end at about 700 nm behind clear glass: the note says what is not counted.
    CHECK(process_window.form().parameters().choice("glass") == "none");
    CHECK(colour.note()->text().contains(QStringLiteral("Sony IMX571")));
    CHECK(colour.note()->text().contains(QStringLiteral("699 nm")));
    parameters = process_window.form().parameters();
    parameters.set("glass", std::string("ideal_luminance"));
    process_window.form().set_parameters(parameters);
    CHECK_FALSE(colour.note()->text().contains(QStringLiteral("IMX571")));
    CHECK(process_window.problem_label()->isHidden());

    // The glass: clear on its own, the built-in UV/IR cut, built-in filters by maker.
    QComboBox* glass = combo("glass_maker");
    CHECK(glass->itemData(0).toString() == QStringLiteral("option:none"));
    CHECK(glass->findData(QStringLiteral("option:ideal_luminance")) >= 0);
    // The makers of filters in one spelling each.
    QComboBox* front = combo("front_filter_maker");
    QStringList makers;
    for (int i = 0; i < front->count(); ++i) {
        makers << front->itemText(i).toLower();
    }
    CHECK(makers.removeDuplicates() == 0);
    CHECK_FALSE(makers.contains(QStringLiteral("n/a")));

    // A mono camera: its sensor and filters; a colour sensor's channel is among the others.
    camera->setCurrentIndex(camera->findData(QStringLiteral("mono")));
    for (const char* row : {"sensor", "glass", "filters", "red_filter", "blue_filter"}) {
        INFO(row);
        CHECK(row_shown(row));
    }
    CHECK_FALSE(row_shown("colour_sensor"));
    CHECK_FALSE(row_shown("red_centre"));
    QComboBox* red_maker = combo("red_filter_maker");
    QComboBox* red = combo("red_filter");
    const int others = red_maker->findData(QStringLiteral("others"));
    REQUIRE(others >= 0);
    CHECK(red_maker->findData(QStringLiteral("group:Sony")) < 0);
    red_maker->setCurrentIndex(others);
    CHECK(red->findData(QStringLiteral("spcc.sony_imx571.red")) >= 0);
    CHECK(red->isEditable());
    // Narrowband lines: their rows in place of the curves'.
    QComboBox* filters = combo("filters");
    CHECK_FALSE(filters->isEditable());
    filters->setCurrentIndex(filters->findData(QStringLiteral("narrowband")));
    CHECK(row_shown("red_centre"));
    CHECK_FALSE(row_shown("red_filter"));
}

TEST_CASE("colour calibration: a step of an earlier version opens as the mono camera it "
          "described",
          "[app][colour_calibration]") {
    Fixture fixture("earlier");
    ProcessWindow& process_window = fixture.open();
    // Its settings name the channels' curves and no kind of camera.
    ParameterSet earlier = spcc().default_parameters();
    earlier.set("red_filter", std::string("spcc.sony_imx571.red"));
    earlier.set("green_filter", std::string("spcc.sony_imx571.green"));
    earlier.set("blue_filter", std::string("spcc.sony_imx571.blue"));
    process_window.form().set_parameters(earlier);
    const ParameterSet shown = process_window.form().parameters();
    CHECK(shown.choice("camera") == "mono");
    CHECK(shown.choice("red_filter") == "spcc.sony_imx571.red");
    // In the list of others, under its maker.
    auto* red_maker = process_window.findChild<QComboBox*>(QStringLiteral("red_filter_maker"));
    REQUIRE(red_maker != nullptr);
    CHECK(red_maker->currentData().toString() == QStringLiteral("others"));
    CHECK(process_window.problem_label()->isHidden());
}

TEST_CASE("colour calibration: apply_process of the MCP tools fits and reports the factors",
          "[app][colour_calibration][mcp]") {
    Fixture fixture("mcp");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    auto result = std::make_shared<std::optional<McpToolResult>>();
    const int id = workspace.images().front().id;
    tools.call(
        QStringLiteral("apply_process"),
        {{QStringLiteral("image"), id},
         {QStringLiteral("process"), QString::fromLatin1(starbench::colour_calibration_identifier)},
         {QStringLiteral("parameters"),
          QJsonObject{{QStringLiteral("background_area"), QStringLiteral("rectangle")},
                      {QStringLiteral("area_left"), 17},
                      {QStringLiteral("area_top"), 23},
                      {QStringLiteral("area_width"), 64},
                      {QStringLiteral("area_height"), 48}}}},
        client, [result](McpToolResult value) { *result = value; });
    REQUIRE(wait_until([&] { return result->has_value(); }));
    INFO((*result)
             ->content.last()
             .toObject()
             .value(QStringLiteral("text"))
             .toString()
             .toStdString());
    REQUIRE_FALSE((*result)->error);
    const QJsonObject parameters =
        (*result)->structured.toObject().value(QStringLiteral("parameters")).toObject();
    CHECK(parameters.value(QStringLiteral("factors")).toString() == QStringLiteral("given"));
    CHECK(parameters.value(QStringLiteral("red_factor")).toDouble() ==
          Catch::Approx(1.16).epsilon(0.02));
    CHECK(fixture.last_step().choice("factors") == "given");
    CHECK(fixture.last_step().choice("background_area") == "rectangle");
    CHECK(fixture.last_step().integer("area_left") == 17);
    CHECK(parameters.value(QStringLiteral("area_height")) == 48);
    // The small sky measurement area does not limit the stars used to fit the factors.
    const QJsonObject colour =
        (*result)->structured.toObject().value(QStringLiteral("colour_calibration")).toObject();
    CHECK(colour.value(QStringLiteral("spectrum_stars_used")).toInt() > 30);
    CHECK(colour.value(QStringLiteral("colour_index_stars")).toInt() == 0);
    CHECK(colour.value(QStringLiteral("colour_index_as")).toString() == QStringLiteral("none"));
    CHECK(colour.value(QStringLiteral("factors")).toArray().at(0).toDouble() ==
          parameters.value(QStringLiteral("red_factor")).toDouble());
}

TEST_CASE("colour calibration: without spectra the stars count as black bodies of their colour "
          "index, and say so",
          "[app][colour_calibration]") {
    Fixture fixture("without_spectra", true, 0.0);
    ProcessWindow& process_window = fixture.open();
    CHECK(process_window.form().parameters().boolean("colour_index_stars"));
    fixture.apply(process_window);
    INFO(process_window.message_label()->text().toStdString());
    const ParameterSet kept = fixture.last_step();
    CHECK(kept.real("red_factor") == Catch::Approx(1.16).epsilon(0.02));
    CHECK(kept.real("blue_factor") == Catch::Approx(2.62).epsilon(0.02));
    CHECK(process_window.message_label()->text().contains(
        QStringLiteral(": 0 with a spectrum and ")));
    ColourCalibrationPanel& colour = *process_window.colour_panel();
    REQUIRE(colour.findings() != nullptr);
    CHECK(colour.findings()->spectrum_stars == 0);
    const QString summary = colour.summary()->text();
    INFO(summary.toStdString());
    CHECK(summary.contains(QStringLiteral("Of those used, 0 had a spectrum and ")));
    CHECK(summary.contains(QStringLiteral("those count as black bodies of their colour BP - RP.")));
    CHECK(colour.warnings()->isVisible());
    CHECK(
        colour.warnings()->text().contains(QStringLiteral("No star in the image has a spectrum")));
    CHECK(colour.plot()->points() > 60);
    CHECK_FALSE(colour.plot()->grab().isNull());

    // Off, too few stars are left: refused, the image unchanged.
    const std::size_t steps = fixture.document().history().size();
    ParameterSet spectra_only = process_window.form().parameters();
    spectra_only.set("colour_index_stars", false);
    process_window.form().set_parameters(spectra_only);
    process_window.apply_button()->click();
    REQUIRE(wait_until([&] { return !fixture.image().session().busy(); }));
    CHECK(fixture.document().history().size() == steps);
    CHECK(process_window.message_label()->text().contains(QStringLiteral("have a spectrum")));
}

namespace {

/// Opens a small image of a colour camera with the keywords as the active image.
ImageWindow& open_with_header(Fixture& fixture, const std::string& name,
                              std::vector<starbench::HeaderKeyword> keywords) {
    starbench::Image image(8, 6, 3);
    image.metadata().keywords = std::move(keywords);
    const auto file = fixture.directory / (name + ".fits");
    starbench::save_image(image, file);
    fixture.window.open_files({text_of(file)});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    REQUIRE(fixture.window.active_image_window() != nullptr);
    return *fixture.window.active_image_window();
}

std::vector<starbench::HeaderKeyword> colour_camera_header() {
    return {{"BAYERPAT", std::string("RGGB"), ""},
            {"INSTRUME", std::string("ZWO CCD ASI2600MC Pro"), ""},
            {"FILTER", std::string("L-Pro"), ""}};
}

} // namespace

TEST_CASE("colour calibration: the header's suggestions, a line each and taken with the button",
          "[app][colour_calibration][camera_suggestions]") {
    Fixture fixture("suggestions");
    ImageWindow& plain = fixture.image();
    ImageWindow& named = open_with_header(fixture, "named", colour_camera_header());
    ProcessWindow& process_window = fixture.open();
    starbench::app::CameraSuggestionBox* box = process_window.colour_panel()->suggestions();
    REQUIRE(box != nullptr);
    const QString lines = box->lines()->text();
    INFO(lines.toStdString());
    CHECK(lines.contains(QStringLiteral("From the header: colour camera (BAYERPAT RGGB).")));
    CHECK(lines.contains(
        QStringLiteral("From the header: sensor Sony IMX571 (camera ZWO ASI2600MC Pro).")));
    CHECK(lines.contains(QStringLiteral("From the header: filter in front Optolong L-Pro")));
    CHECK(box->lines()->least_lines() == 1);
    CHECK(lines.startsWith(QStringLiteral("From the header: sensor Sony IMX571")));

    // Of a form nobody set, the certain colour camera is taken by itself, and nothing else.
    const auto parameters = [&] { return process_window.form().parameters(); };
    const ParameterSet defaults(spcc().declaration());
    CHECK(parameters().choice("camera") == "colour");
    CHECK(parameters().choice("colour_sensor") == defaults.choice("colour_sensor"));
    CHECK(parameters().choice("front_filter") == defaults.choice("front_filter"));
    CHECK_FALSE(box->form_set());
    REQUIRE(box->take_button()->isEnabled());
    CHECK(box->take_button()->toolTip() ==
          QStringLiteral("Sets what the header suggests: Sensor, Filter in front."));

    // Another target without a pattern: the form is as it was before.
    fixture.window.activate(&plain);
    CHECK(parameters().choice("camera") == defaults.choice("camera"));
    CHECK_FALSE(box->lines()->text().contains(QStringLiteral("colour camera")));
    fixture.window.activate(&named);
    CHECK(parameters().choice("camera") == "colour");

    // The button takes everything.
    box->take_button()->click();
    CHECK(parameters().choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(parameters().choice("front_filter") == "spcc.optolong_l-pro_light_pollution");
    CHECK_FALSE(box->take_button()->isEnabled());
    CHECK(box->form_set());
    // Set by the button, the form stays when the target changes.
    fixture.window.activate(&plain);
    CHECK(parameters().choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(parameters().choice("camera") == "colour");
}

TEST_CASE("colour calibration: a form the user, Reset or a process icon set is never changed by "
          "a suggestion",
          "[app][colour_calibration][camera_suggestions]") {
    Fixture fixture("suggestions_kept");
    ImageWindow& plain = fixture.image();
    // An icon of the settings as they are by default, kept from a window on the plain image.
    ProcessWindow& first = fixture.open();
    CHECK(first.form().parameters().choice("camera") == "not_known");
    starbench::app::ProcessIconWorkspace& icons = fixture.window.process_icons();
    const auto id = icons.keep(first);
    first.close();

    ImageWindow& named = open_with_header(fixture, "named", colour_camera_header());
    // Loaded from the icon: the icon's settings, though the header suggests a colour camera.
    ProcessWindow* loaded = icons.open(id);
    REQUIRE(loaded != nullptr);
    starbench::app::CameraSuggestionBox* box = loaded->colour_panel()->suggestions();
    CHECK(loaded->form().parameters().choice("camera") == "not_known");
    CHECK(box->form_set());
    fixture.window.activate(&plain);
    fixture.window.activate(&named);
    CHECK(loaded->form().parameters().choice("camera") == "not_known");
    CHECK(box->take_button()->isEnabled());

    // A user's change: kept when the target changes.
    ProcessWindow& changed = fixture.open();
    CHECK(changed.form().parameters().choice("camera") == "colour");
    ParameterSet mono = changed.form().parameters();
    mono.set("camera", std::string("mono"));
    changed.form().set_parameters(mono);
    fixture.window.activate(&plain);
    fixture.window.activate(&named);
    CHECK(changed.form().parameters().choice("camera") == "mono");

    // Reset: the defaults, and they stay.
    ProcessWindow& reset = fixture.open();
    CHECK(reset.form().parameters().choice("camera") == "colour");
    reset.form().reset();
    fixture.window.activate(&plain);
    fixture.window.activate(&named);
    CHECK(reset.form().parameters().choice("camera") == "not_known");
}

TEST_CASE("colour calibration: Dual-Band Separation shows the header's suggestions too",
          "[app][colour_calibration][camera_suggestions]") {
    Fixture fixture("suggestions_dual_band");
    open_with_header(fixture, "named",
                     {{"BAYERPAT", std::string("RGGB"), ""},
                      {"INSTRUME", std::string("ZWO ASI2600MC Pro"), ""},
                      {"FILTER", std::string("ZWO Duo-Band"), ""}});
    ProcessWindow* window = fixture.window.open_process_window(
        *starbench::find_process(starbench::dual_band_identifier));
    REQUIRE(window != nullptr);
    REQUIRE(window->dual_band_panel() != nullptr);
    starbench::app::CameraSuggestionBox* box = window->dual_band_panel()->suggestions();
    REQUIRE(box != nullptr);
    CHECK(box->lines()->text().contains(QStringLiteral("sensor Sony IMX571")));
    CHECK(window->form().parameters().choice("camera") == "colour");
    REQUIRE(box->take_suggestions());
    const ParameterSet taken = window->form().parameters();
    CHECK(taken.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(taken.choice("filter_curve") == "spcc.zwo_duo-band_cleaned");
    CHECK(taken.choice("matrix") == "filter_curve");
    // The panel of Broadband Star Colour has none.
    ProcessWindow* star_colour = fixture.window.open_process_window(
        *starbench::find_process(starbench::broadband_star_colour_identifier));
    CHECK(star_colour->colour_panel()->suggestions() == nullptr);
}

TEST_CASE("colour calibration: Flux Calibration takes the header's suggestions",
          "[app][colour_calibration][camera_suggestions]") {
    Fixture fixture("suggestions_flux");
    ImageWindow& plain = fixture.image();
    ImageWindow& named = open_with_header(fixture, "named", colour_camera_header());
    // A single channel of the same camera, which Flux Calibration takes as a mono camera's.
    starbench::Image channel(8, 6, 1);
    channel.metadata().keywords = colour_camera_header();
    const auto file = fixture.directory / "channel.fits";
    starbench::save_image(channel, file);
    fixture.window.open_files({text_of(file)});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    ImageWindow& single = *fixture.window.active_image_window();
    REQUIRE(&single != &named);

    fixture.window.activate(&named);
    ProcessWindow* window = fixture.window.open_process_window(
        *starbench::find_process(starbench::flux_calibration_identifier));
    REQUIRE(window != nullptr);
    starbench::app::CameraSuggestionBox* box = window->colour_panel()->suggestions();
    REQUIRE(box != nullptr);
    const auto parameters = [&] { return window->form().parameters(); };
    CHECK(parameters().choice("camera") == "colour");
    CHECK(box->take_button()->isEnabled());

    // The colour camera, which the process refuses for one channel, is not taken there.
    fixture.window.activate(&single);
    CHECK(parameters().choice("camera") == "not_known");
    CHECK_FALSE(box->take_button()->isEnabled());
    CHECK(box->take_button()->toolTip().contains(QStringLiteral("one channel")));
    CHECK_FALSE(box->take_suggestions());
    CHECK(parameters().choice("camera") == "not_known");

    fixture.window.activate(&named);
    REQUIRE(box->take_button()->isEnabled());
    box->take_button()->click();
    CHECK(parameters().choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(parameters().choice("front_filter") == "spcc.optolong_l-pro_light_pollution");
    CHECK_FALSE(box->take_button()->isEnabled());
    fixture.window.activate(&plain);
    CHECK(parameters().choice("colour_sensor") == "spcc.sony_imx571");
}

TEST_CASE("colour calibration: files of curves and cameras that are left out are named",
          "[app][colour_calibration][camera_suggestions]") {
    Fixture fixture("left_out_files");
    std::filesystem::create_directories(fixture.directory / "curves");
    {
        std::ofstream table(fixture.directory / "curves" / "cameras.tsv");
        table << "Me\tMy Cam\n";
        std::ofstream curve(fixture.directory / "curves" / "broken.csv");
        curve << "no curve at all\n";
    }
    ProcessWindow& process_window = fixture.open();
    const QString lines = process_window.colour_panel()->suggestions()->lines()->text();
    INFO(lines.toStdString());
    CHECK(lines.contains(QStringLiteral("cameras.tsv line 1")));
    const QString note = process_window.colour_panel()->note()->text();
    INFO(note.toStdString());
    CHECK(note.contains(QStringLiteral("broken.csv")));

    ProcessWindow* dual = fixture.window.open_process_window(
        *starbench::find_process(starbench::dual_band_identifier));
    REQUIRE(dual != nullptr);
    const auto* dual_note =
        dual->dual_band_panel()->findChild<SteadyText*>(QStringLiteral("dual_band_note"));
    REQUIRE(dual_note != nullptr);
    CHECK(dual_note->text().contains(QStringLiteral("broken.csv")));
}

TEST_CASE("colour calibration: the lines say what is ambiguous and unknown",
          "[app][colour_calibration][camera_suggestions]") {
    starbench::CameraSuggestions suggestions;
    suggestions.findings.push_back({.topic = starbench::SuggestionTopic::sensor,
                                    .status = starbench::SuggestionStatus::unknown,
                                    .keywords = {"INSTRUME"},
                                    .header_text = "Nobody's Camera"});
    suggestions.findings.push_back({.topic = starbench::SuggestionTopic::front_filter,
                                    .status = starbench::SuggestionStatus::ambiguous,
                                    .keywords = {"FILTER"},
                                    .header_text = "R",
                                    .candidates = {"Baader R", "Antlia R"}});
    suggestions.findings.push_back({.topic = starbench::SuggestionTopic::channel_filters,
                                    .status = starbench::SuggestionStatus::unusable,
                                    .keywords = {"FILTER"},
                                    .header_text = "Ha"});
    const QStringList lines = starbench::app::camera_suggestion_lines(suggestions);
    REQUIRE(lines.size() == 3);
    CHECK(lines[0] == QStringLiteral("The header names the camera Nobody's Camera, which the "
                                     "camera table and the collections do not know."));
    CHECK(lines[1] == QStringLiteral("The header names the filter R, which fits several "
                                     "filters: Baader R, Antlia R."));
    CHECK(lines[2].contains(QStringLiteral("one filter, Ha, for three channels")));
    CHECK(starbench::app::camera_suggestion_lines({}).isEmpty());
}

TEST_CASE("colour calibration: Duo Narrowband works without a solution or catalogue",
          "[app][colour_calibration][duo_narrowband]") {
    Fixture fixture("duo", false);
    const auto& process = *starbench::find_process(starbench::duo_narrowband_identifier);
    ProcessWindow* window = fixture.window.open_process_window(process);
    REQUIRE(window);
    REQUIRE(window->colour_panel());
    CHECK(window->preview_box()->isHidden());
    auto parameters = process.default_parameters();
    parameters.set("colour_sensor", std::string("spcc.sony_imx477"));
    parameters.set("factors", std::string("response"));
    parameters.set("mode", std::string("balanced"));
    window->form().set_parameters(parameters);
    const auto steps = fixture.document().history().size();
    fixture.apply(*window);
    INFO(window->message_label()->text().toStdString());
    REQUIRE(fixture.document().history().size() == steps + 1);
    const auto& step = fixture.document().history().back();
    REQUIRE(step.process);
    CHECK(step.process->parameter_set(process).choice("mode") == "balanced");
    CHECK(window->colour_panel()->summary()->text().contains(QStringLiteral("Factors")));
    CHECK(window->colour_panel()->warnings()->text().contains(QStringLiteral("physical")));
    CHECK(window->colour_panel()->plot()->isHidden());
}

TEST_CASE("colour calibration: Duo Narrowband shows replaced curves and takes them explicitly",
          "[app][colour_calibration][duo_narrowband]") {
    Fixture fixture("duo_reimport");
    const auto& process = *starbench::find_process(starbench::duo_narrowband_identifier);
    ProcessWindow* window = fixture.window.open_process_window(process);
    REQUIRE(window);
    auto& panel = *window->colour_panel();
    auto* row = panel.findChild<starbench::app::KeptCurvesRow*>();
    REQUIRE(row);
    const auto file = fixture.directory / "duofilter.csv";
    const auto write_filter = [&](double red) {
        std::ofstream(file) << "wavelength_nm,value\n490,0\n498,0.9\n504,0.9\n510,0\n650,0\n"
                            << "653," << red << "\n660," << red << "\n665,0\n";
    };
    write_filter(0.7);
    REQUIRE(panel.import_curve(text_of(file), starbench::CurveKind::filter));
    auto fresh = process.default_parameters();
    fresh.set("colour_sensor", std::string("spcc.sony_imx477"));
    fresh.set("factors", std::string("response"));
    fresh.set("front_filter", std::string("duofilter"));
    window->form().set_parameters(fresh);
    fixture.apply(*window);
    REQUIRE_FALSE(fixture.document().history().empty());
    const auto& step = fixture.document().history().back();
    REQUIRE(step.process);
    const auto kept = step.process->parameter_set(process);
    window->form().set_parameters(kept);
    CHECK_FALSE(row->isHidden());
    CHECK_FALSE(row->take_button()->isEnabled());

    write_filter(0.4);
    {
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        REQUIRE(panel.import_curve(text_of(file), starbench::CurveKind::filter));
    }
    REQUIRE(row->take_button()->isEnabled());
    CHECK(row->kept_line()->text().contains(QStringLiteral("Imported again")));
    CHECK(window->form().parameters() == kept);
    const auto before = process.result_for(fixture.original, kept);
    const auto expected = process.result_for(fixture.original, fresh);
    CHECK_FALSE(std::ranges::equal(before.samples(), expected.samples()));
    row->take_button()->click();
    CHECK_FALSE(row->take_button()->isEnabled());
    const auto taken = window->form().parameters();
    CHECK(taken.text("kept_response") != kept.text("kept_response"));
    const auto current = process.result_for(fixture.original, taken);
    CHECK(std::ranges::equal(current.samples(), expected.samples()));
    CHECK(step.process->parameter_set(process) == kept);

    // Reopening the same history step and switching to Gaia must also allow
    // choosing today's filter instead of silently fitting with the old one.
    auto for_fit = kept;
    for_fit.set("factors", std::string("fit"));
    window->form().set_parameters(for_fit);
    REQUIRE(row->take_button()->isEnabled());
    row->take_button()->click();
    const auto fit = window->form().parameters();
    CHECK(fit.text("kept_curves") == taken.text("kept_curves"));
    CHECK(fit.text("kept_response").empty());
    CHECK_FALSE(row->take_button()->isEnabled());
}

TEST_CASE("colour calibration: Duo Narrowband takes an imported sensor as one unit for Gaia",
          "[app][colour_calibration][duo_narrowband]") {
    Fixture fixture("duo_sensor");
    const auto& process = *starbench::find_process(starbench::duo_narrowband_identifier);
    auto* window = fixture.window.open_process_window(process);
    REQUIRE(window);
    REQUIRE(window->colour_panel());
    auto& panel = *window->colour_panel();
    auto* row = panel.findChild<starbench::app::KeptCurvesRow*>();
    REQUIRE(row);
    const auto channel = [&](const char* name, double ha, double oxygen) {
        const auto file = fixture.directory / (std::string("osc_") + name + ".csv");
        std::ofstream(file) << "wavelength_nm,value\n490,0\n498," << oxygen << "\n504," << oxygen
                            << "\n510,0\n650,0\n653," << ha << "\n660," << ha << "\n665,0\n";
        REQUIRE(panel.import_curve(text_of(file), starbench::CurveKind::filter,
                                   starbench::CurveResponse::colour_sensor));
    };
    channel("red", 0.8, 0.05);
    channel("green", 0.1, 0.7);
    channel("blue", 0.05, 0.4);
    auto p = process.default_parameters();
    p.set("colour_sensor", std::string("osc"));
    p.set("factors", std::string("response"));
    window->form().set_parameters(p);
    fixture.apply(*window);
    const auto& history = fixture.document().history();
    REQUIRE_FALSE(history.empty());
    REQUIRE(history.back().process);
    auto kept = history.back().process->parameter_set(process);
    kept.set("factors", std::string("fit"));
    window->form().set_parameters(kept);
    const auto reference = [](const ParameterSet& settings) {
        return starbench::colour_settings_of(settings).options.line_reference.value();
    };
    const auto original = reference(kept);
    {
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        channel("red", 0.7, 0.05);
    }
    REQUIRE(row->take_button()->isEnabled());
    CHECK(starbench::kept_dual_band_curves(starbench::with_imported_curves(kept)).empty());
    row->take_button()->click();
    const auto taken = window->form().parameters();
    CHECK(starbench::kept_dual_band_curves(taken).size() == 3);
    CHECK_FALSE(row->take_button()->isEnabled());
    const auto accepted = reference(taken);
    CHECK(accepted != original);
    {
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        channel("red", 0.5, 0.05);
    }
    CHECK(row->take_button()->isEnabled());
    CHECK(reference(window->form().parameters()) == accepted);
    REQUIRE(starbench::remove_imported_curve("osc_green"));
    row->refresh();
    CHECK_FALSE(row->take_button()->isEnabled());
    CHECK(starbench::with_imported_curves(taken) == taken);
    CHECK(reference(window->form().parameters()) == accepted);
}
