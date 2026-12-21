// SPDX-License-Identifier: GPL-3.0-or-later

// Plate Solve in the program (plate_solve.h, plate_solve_window.h): sky positions as text, the
// window's hint from the header keywords and the note of where it came from (FITS and XISF files
// with several keyword variants and none), a run from the Process menu on a synthetic field with
// a local catalogue of its sky (no network: online queries are off), the result in the window,
// the console's lines per stage, the history and the image window's title bar, a failure and a
// cancellation, a second solve with the same result, the solution moved by a transform of the
// only layer and removed by one of several, and the MCP tool; the progress line and bar from
// given figures (the catalogue's are injected, not fetched); and the window's size in every
// state, which its sub-window follows without squeezing a row.

#include "app_test_support.h"
#include "catalogue_settings.h"
#include "catalogue_test_support.h"
#include "floating_process_window.h"
#include "help_tip.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "plate_solve.h"
#include "plate_solve_window.h"
#include "plate_test_support.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/image_io.h>
#include <starbench/layer_transform.h>
#include <starbench/plate_solver.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QThreadPool>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::ImageMetadata;
using starbench::PlateSolveHint;
using starbench::SkyPosition;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::PlateSolveCommand;
using starbench::app::PlateSolveWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// A main window with a synthetic field open (RA 150, Dec +30, 2 arcsec/pixel, turned by 30
/// degrees) whose header points 0.1 degrees off, and a local catalogue of its sky as the
/// program's catalogue, with online queries off.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_plate_solve_") + name)),
          settings(QStringLiteral("plate-solve-") + QString::fromLatin1(name)) {
        starbench::test::FieldSpec spec;
        spec.rotation = 30.0;
        spec.seed = 9;
        starbench::test::SyntheticField field = starbench::test::make_field(spec);
        truth = field.truth;
        field.image.metadata().keywords = {{"OBJCTRA", std::string("10 00 20"), ""},
                                           {"OBJCTDEC", std::string("+30 05 00"), ""},
                                           {"FOCALLEN", 400.0, ""},
                                           {"XPIXSZ", 4.0, ""},
                                           {"DATE-OBS", std::string("2024-03-01T22:00:00"), ""}};
        const auto file = directory / "field.fits";
        starbench::save_image(field.image, file);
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
        window.open_files({text_of(file)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
    }

    [[nodiscard]] ImageWindow& image() const { return *window.active_image_window(); }
    [[nodiscard]] PlateSolveCommand& command() const { return window.plate_solve(); }

    /// Opens the window from the Process menu, as the user does.
    PlateSolveWindow& open_from_menu() {
        QAction* entry = nullptr;
        for (QAction* action : window.process_menu()->findChildren<QAction*>()) {
            if (action->objectName() == QStringLiteral("plate_solve")) {
                entry = action;
            }
        }
        REQUIRE(entry != nullptr);
        entry->trigger();
        REQUIRE(command().window() != nullptr);
        return *command().window();
    }

    /// Clicks Run and waits until the solve has ended.
    void run(PlateSolveWindow& solve_window) {
        REQUIRE(solve_window.run_button()->isEnabled());
        solve_window.run_button()->click();
        REQUIRE(command().running());
        REQUIRE(wait_until([&] { return !command().running(); }));
        REQUIRE(wait_until([&] { return !image().session().busy(); }));
    }

    [[nodiscard]] std::optional<starbench::WorldCoordinates> solution() const {
        return starbench::read_world_coordinates(image().session().document().metadata()).solution;
    }

    bool logged(const QString& part) const {
        const auto& entries = window.log().entries();
        return std::any_of(entries.begin(), entries.end(),
                           [&](const auto& entry) { return entry.text.contains(part); });
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    starbench::WorldCoordinates truth;
};

/// The largest distance in pixels between where two solutions put the same sky over the field.
double pixel_error(const starbench::WorldCoordinates& solved,
                   const starbench::WorldCoordinates& truth) {
    return starbench::test::pixel_error(solved, truth, 640, 480);
}

} // namespace

TEST_CASE("plate solve: sky positions as text", "[app][plate_solve]") {
    using starbench::app::declination_text;
    using starbench::app::parse_sky_position;
    using starbench::app::right_ascension_text;
    CHECK(right_ascension_text(150.0) == QStringLiteral("10:00:00.00"));
    CHECK(right_ascension_text(83.82208, 1) == QStringLiteral("05:35:17.3"));
    // Rounding carries into the minutes and hours, and wraps at 24 hours.
    CHECK(right_ascension_text(359.99999999, 1) == QStringLiteral("00:00:00.0"));
    CHECK(right_ascension_text(-15.0, 0) == QStringLiteral("23:00:00"));
    CHECK(declination_text(-5.391111, 1) == QStringLiteral("-05:23:28.0"));
    CHECK(declination_text(30.0, 0) == QStringLiteral("+30:00:00"));
    CHECK(declination_text(-0.0001, 0) == QStringLiteral("-00:00:00"));
    CHECK(declination_text(89.99999999, 1) == QStringLiteral("+90:00:00.0"));

    const auto hours = parse_sky_position(QStringLiteral("10 00 00"), QStringLiteral("+30 00 00"));
    REQUIRE(hours);
    CHECK(hours->ra == Catch::Approx(150.0));
    CHECK(hours->dec == Catch::Approx(30.0));
    const auto colons =
        parse_sky_position(QStringLiteral("05:35:17.3"), QStringLiteral("-05:23:28"));
    REQUIRE(colons);
    CHECK(colons->ra == Catch::Approx(83.82208).margin(1e-4));
    CHECK(colons->dec == Catch::Approx(-5.391111).margin(1e-4));
    // A plain number is degrees, also for the right ascension.
    const auto degrees = parse_sky_position(QStringLiteral(" 150.5 "), QStringLiteral("-30"));
    REQUIRE(degrees);
    CHECK(degrees->ra == Catch::Approx(150.5));
    CHECK(degrees->dec == Catch::Approx(-30.0));
    CHECK_FALSE(parse_sky_position(QString(), QStringLiteral("30")));
    CHECK_FALSE(parse_sky_position(QStringLiteral("150"), QStringLiteral("north")));
    CHECK_FALSE(parse_sky_position(QStringLiteral("400"), QStringLiteral("30")));
    CHECK_FALSE(parse_sky_position(QStringLiteral("150"), QStringLiteral("95")));

    const auto solution =
        starbench::WorldCoordinates::from_pointing({150.0, 30.0}, 640, 480, 2.0, 30.0, true);
    const QString summary = starbench::app::solution_summary(solution, 640, 480);
    CHECK(summary.contains(QStringLiteral("RA 10:00:00.00, Dec +30:00:00.0")));
    CHECK(summary.contains(QStringLiteral("2.0000″ per pixel; field 21.3′ × 16.0′")));
    CHECK(summary.contains(QStringLiteral("30.00° east of north, mirrored")));
    CHECK(summary.contains(QStringLiteral("Distortion: none")));
}

TEST_CASE("plate solve: the window takes its hint from the header", "[app][plate_solve]") {
    PlateSolveWindow window;
    // No image: nothing to run.
    window.set_target(QString(), {}, {});
    CHECK_FALSE(window.run_button()->isEnabled());
    QString problem;
    CHECK_FALSE(window.job(&problem));
    CHECK_FALSE(problem.isEmpty());

    // The optics of the header, with the binning tried as well while the fields keep them.
    ImageMetadata metadata;
    metadata.keywords = {{"OBJCTRA", std::string("05 35 17.3"), ""},
                         {"OBJCTDEC", std::string("-05 23 28"), ""},
                         {"FOCALLEN", 1000.0, ""},
                         {"XPIXSZ", 3.76, ""},
                         {"XBINNING", std::int64_t{2}, ""}};
    const PlateSolveHint hint = starbench::hint_from_metadata(metadata);
    const starbench::ApproximatePointing pointing = starbench::approximate_pointing(metadata);
    window.set_target(QStringLiteral("M42"), hint, pointing);
    CHECK(window.run_button()->isEnabled());
    CHECK_FALSE(window.cancel_button()->isEnabled());
    CHECK(window.right_ascension_field()->text() == QStringLiteral("05:35:17.3"));
    CHECK(window.declination_field()->text() == QStringLiteral("-05:23:28"));
    CHECK(window.scale_mode() == PlateSolveWindow::ScaleMode::optics);
    CHECK(window.focal_length_field()->value() == Catch::Approx(1000.0));
    CHECK(window.pixel_size_field()->value() == Catch::Approx(*pointing.pixel_size));
    auto job = window.job();
    REQUIRE(job);
    REQUIRE(job->hint.centre);
    CHECK(job->hint.centre->ra == Catch::Approx(83.82208).margin(1e-3));
    REQUIRE(job->hint.pixel_scale);
    CHECK(*job->hint.pixel_scale == Catch::Approx(*hint.pixel_scale));
    CHECK(job->hint.scale_factors == std::vector<double>{2.0});
    CHECK(job->search_radius == Catch::Approx(2.0));
    CHECK(job->distortion_order == 2);
    CHECK(job->blind == starbench::BlindSolveMode::when_needed);

    // Another focal length is the user's: no binning factor any more.
    window.focal_length_field()->setValue(800.0);
    job = window.job();
    REQUIRE(job);
    CHECK(job->hint.scale_factors.empty());
    CHECK(*job->hint.pixel_scale == Catch::Approx(starbench::pixel_scale_of(800.0, 3.76)));
    // A pixel scale, or none.
    window.choose_scale_mode(PlateSolveWindow::ScaleMode::pixel_scale);
    window.scale_field()->setValue(1.25);
    window.radius_field()->setValue(5.0);
    window.order_box()->setCurrentIndex(window.order_box()->findData(0));
    job = window.job();
    REQUIRE(job);
    CHECK(*job->hint.pixel_scale == Catch::Approx(1.25));
    CHECK(job->search_radius == Catch::Approx(5.0));
    CHECK(job->distortion_order == 0);
    CHECK(window.focal_length_field()->isHidden());
    window.choose_scale_mode(PlateSolveWindow::ScaleMode::unknown);
    job = window.job();
    REQUIRE(job);
    CHECK_FALSE(job->hint.pixel_scale);
    CHECK(window.scale_field()->isHidden());
    // Without a centre, a blind solve; blind solving off, a centre is needed.
    const QString right_ascension = window.right_ascension_field()->text();
    const QString declination = window.declination_field()->text();
    window.right_ascension_field()->clear();
    window.declination_field()->clear();
    job = window.job();
    REQUIRE(job);
    CHECK_FALSE(job->hint.centre);
    CHECK(job->blind == starbench::BlindSolveMode::when_needed);
    window.blind_box()->setCurrentIndex(
        window.blind_box()->findData(static_cast<int>(starbench::BlindSolveMode::off)));
    CHECK_FALSE(window.job(&problem));
    CHECK(problem.startsWith(QStringLiteral("Give the centre: ")));
    window.blind_box()->setCurrentIndex(
        window.blind_box()->findData(static_cast<int>(starbench::BlindSolveMode::always)));
    window.right_ascension_field()->setText(right_ascension);
    window.declination_field()->setText(declination);
    job = window.job();
    REQUIRE(job);
    CHECK(job->hint.centre);
    CHECK(job->blind == starbench::BlindSolveMode::always);
    // A centre that is not one says what is wanted.
    window.right_ascension_field()->setText(QStringLiteral("somewhere"));
    CHECK_FALSE(window.job(&problem));
    CHECK(problem.contains(QStringLiteral("right ascension")));
    CHECK(problem.contains(QStringLiteral("leave both fields empty for a blind solve")));

    // The same image keeps the user's fields; another one is filled from its header.
    window.set_target(QStringLiteral("M42"), hint, pointing);
    CHECK(window.right_ascension_field()->text() == QStringLiteral("somewhere"));
    window.set_target(QStringLiteral("M31"), {}, {});
    CHECK(window.right_ascension_field()->text().isEmpty());
    CHECK(window.scale_mode() == PlateSolveWindow::ScaleMode::unknown);
    CHECK(window.radius_field()->value() == Catch::Approx(5.0));

    // While it runs, only Cancel.
    window.set_running(true);
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.cancel_button()->isEnabled());
    CHECK_FALSE(window.right_ascension_field()->isEnabled());
    starbench::PlateSolveProgress figures;
    figures.stage = starbench::PlateSolveProgress::Stage::matching;
    figures.image_stars = 412;
    figures.fields_total = 40;
    figures.fields_tried = 2;
    figures.field_distance = 1.2;
    figures.field_scale = 1.5;
    window.show_progress(figures);
    CHECK(window.progress_text() ==
          QStringLiteral("Matching the 412 star(s) of the image: trial field 3 of 40, 1.20° from "
                         "the hint at 1.500″ per pixel."));
    window.set_running(false);
    CHECK(window.progress_text().isEmpty());
    window.show_result(QStringLiteral("M31 was not solved."), true);
    CHECK(window.result_failed());
}

TEST_CASE("plate solve: a run writes the solution as a step, shown in the title bar",
          "[app][plate_solve]") {
    Fixture fixture("run");
    PlateSolveWindow& solve_window = fixture.open_from_menu();
    CHECK(solve_window.target() == fixture.image().session().name());
    // The hint of the header.
    CHECK(solve_window.right_ascension_field()->text() == QStringLiteral("10:00:20.0"));
    CHECK(solve_window.declination_field()->text() == QStringLiteral("+30:05:00"));
    CHECK(solve_window.scale_mode() == PlateSolveWindow::ScaleMode::optics);
    CHECK_FALSE(fixture.solution());
    const std::size_t steps = fixture.image().session().document().history().size();

    fixture.run(solve_window);
    INFO(solve_window.result_text().toStdString());
    CHECK_FALSE(solve_window.result_failed());
    CHECK(solve_window.result_text().contains(QStringLiteral("Centre: RA 10:00:00.0")));
    CHECK(solve_window.result_text().contains(QStringLiteral("Scale: 2.0000″ per pixel")));
    CHECK(solve_window.result_text().contains(QStringLiteral("Rotation: 30.00° east of north")));
    CHECK(solve_window.result_text().contains(QStringLiteral("Matched")));
    CHECK(solve_window.result_text().contains(QStringLiteral("Catalogue stars down to G = ")));
    CHECK(solve_window.result_text().contains(QStringLiteral("from the local catalogue")));
    CHECK(solve_window.run_button()->isEnabled());
    const auto solution = fixture.solution();
    REQUIRE(solution);
    CHECK(pixel_error(*solution, fixture.truth) < 0.25);
    // One step of the history, which undo takes back.
    const starbench::Document& document = fixture.image().session().document();
    REQUIRE(document.history().size() == steps + 1);
    CHECK(document.history().back().kind == starbench::StepKind::set_metadata);
    CHECK(document.history().back().description == "Plate Solve");
    CHECK(fixture.logged(QStringLiteral("solved at RA 10:00:00")));
    // The console: a line per stage, saying where the stars came from.
    CHECK(fixture.logged(QStringLiteral("star(s) found in the image")));
    CHECK(fixture.logged(QStringLiteral("sky tile(s) from the local catalogue")));
    CHECK(solve_window.source_text() ==
          QStringLiteral("From the header: OBJCTRA, OBJCTDEC, FOCALLEN, XPIXSZ."));
    // Listed among the entries used last.
    const auto recent = fixture.window.tool_panel().recent();
    REQUIRE_FALSE(recent.empty());
    CHECK(recent.front().identifier() == "plate_solve");

    // The title bar: a cell with the summary, and the sky under the pointer.
    const auto& cells = fixture.image().title_bar_contents().cells;
    const auto solved = std::find_if(cells.begin(), cells.end(), [](const auto& cell) {
        return cell.text == QStringLiteral("plate solved");
    });
    REQUIRE(solved != cells.end());
    CHECK(solved->tip.contains(QStringLiteral("Centre: RA 10:00:00")));
    emit fixture.image().view().pointer_moved(QPoint(319, 239));
    const auto& readout = fixture.image().title_bar_contents().readout;
    REQUIRE(readout.size() >= 4);
    CHECK(readout[0].text == QStringLiteral("x 319"));
    CHECK(readout[2].text.startsWith(QStringLiteral("RA 10:00:00")));
    CHECK(readout[3].text.startsWith(QStringLiteral("Dec +30:00:0")));

    fixture.image().session().undo(nullptr);
    REQUIRE(wait_until([&] { return !fixture.image().session().busy(); }));
    CHECK_FALSE(fixture.solution());
    const auto& after = fixture.image().title_bar_contents();
    CHECK(std::none_of(after.cells.begin(), after.cells.end(), [](const auto& cell) {
        return cell.text == QStringLiteral("plate solved");
    }));
    emit fixture.image().view().pointer_moved(QPoint(319, 239));
    CHECK_FALSE(
        fixture.image().title_bar_contents().readout[2].text.startsWith(QStringLiteral("RA")));
}

TEST_CASE("plate solve: failures and cancelling leave the image as it was", "[app][plate_solve]") {
    Fixture fixture("failure");
    PlateSolveWindow& solve_window = fixture.open_from_menu();
    const std::size_t steps = fixture.image().session().document().history().size();

    // Away from the field, without a search: no match, said in the window and the console.
    solve_window.right_ascension_field()->setText(QStringLiteral("150.6"));
    solve_window.radius_field()->setValue(0.0);
    fixture.run(solve_window);
    CHECK(solve_window.result_failed());
    CHECK(solve_window.result_text().contains(QStringLiteral("was not solved: no match within "
                                                             "0.00 degrees")));
    CHECK(fixture.logged(QStringLiteral("was not solved")));

    // A long search, cancelled.
    solve_window.choose_scale_mode(PlateSolveWindow::ScaleMode::unknown);
    solve_window.right_ascension_field()->setText(QStringLiteral("152"));
    solve_window.radius_field()->setValue(10.0);
    solve_window.run_button()->click();
    REQUIRE(fixture.command().running());
    solve_window.cancel_button()->click();
    REQUIRE(wait_until([&] { return !fixture.command().running(); }));
    CHECK(solve_window.result_failed());
    CHECK(solve_window.result_text().contains(QStringLiteral("cancelled")));
    CHECK_FALSE(fixture.solution());
    CHECK(fixture.image().session().document().history().size() == steps);

    // Without a catalogue for the field: the catalogue's own words.
    starbench::app::CatalogueChoice choice;
    choice.online = starbench::app::OnlineCatalogueAccess::never;
    starbench::app::store_catalogue_choice(fixture.settings.store, choice);
    solve_window.choose_scale_mode(PlateSolveWindow::ScaleMode::pixel_scale);
    solve_window.scale_field()->setValue(2.0);
    solve_window.right_ascension_field()->setText(QStringLiteral("10 00 00"));
    solve_window.radius_field()->setValue(0.0);
    fixture.run(solve_window);
    CHECK(solve_window.result_text().contains(QStringLiteral("the catalogue has no stars")));
    CHECK(solve_window.result_text().contains(QStringLiteral("online queries are off")));
}

TEST_CASE("plate solve: solving again with the same result writes nothing and warns of nothing",
          "[app][plate_solve]") {
    Fixture fixture("again");
    PlateSolveWindow& solve_window = fixture.open_from_menu();
    fixture.run(solve_window);
    REQUIRE_FALSE(solve_window.result_failed());
    REQUIRE(fixture.solution());
    const starbench::Document& document = fixture.image().session().document();
    const std::size_t steps = document.history().size();
    const std::size_t position = document.history_position();
    const ImageMetadata metadata = document.metadata();
    const auto warnings = [&] {
        const auto& entries = fixture.window.log().entries();
        return std::count_if(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.level != starbench::app::LogLevel::info;
        });
    };
    const auto warned = warnings();

    // The same image, the same settings: the same solution, which the image has already.
    fixture.run(solve_window);
    INFO(solve_window.result_text().toStdString());
    CHECK_FALSE(solve_window.result_failed());
    CHECK(solve_window.result_text().contains(QStringLiteral("Centre: RA 10:00:00.0")));
    CHECK(fixture.logged(QStringLiteral("the image has this solution already")));
    CHECK(warnings() == warned);
    CHECK(document.history().size() == steps);
    CHECK(document.history_position() == position);
    CHECK(document.metadata() == metadata);
    CHECK_FALSE(fixture.image().session().busy());
    CHECK(fixture.image().session().document().history().back().description == "Plate Solve");
}

TEST_CASE("plate solve: a transform of the only layer moves the solution; of one of several it "
          "removes it, with a note",
          "[app][plate_solve]") {
    Fixture fixture("transform");
    PlateSolveWindow& solve_window = fixture.open_from_menu();
    fixture.run(solve_window);
    REQUIRE(fixture.solution());
    starbench::app::ImageSession& session = fixture.image().session();
    const starbench::WorldCoordinates before = *fixture.solution();
    const starbench::LayerId bottom = session.document().active_layer();
    starbench::LayerTransform flip;
    flip.scale_x = -1.0;
    REQUIRE(session.transform_layer(nullptr, bottom, flip, starbench::Interpolation::nearest));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    // The whole image turned round its vertical axis: so did the sky.
    const auto flipped = fixture.solution();
    REQUIRE(flipped);
    CHECK(pixel_error(*flipped, starbench::with_pixels_moved(before, {-1.0, 0.0, 0.0, 1.0},
                                                             {640.0, 0.0})) < 1e-6);
    CHECK(flipped->mirrored() != before.mirrored());
    CHECK_FALSE(fixture.logged(starbench::app::transform_drops_solution_text(session.name())));
    const auto& cells = fixture.image().title_bar_contents().cells;
    CHECK(std::any_of(cells.begin(), cells.end(), [](const auto& cell) {
        return cell.text == QStringLiteral("plate solved");
    }));

    // With a second pixel layer, moving one of them leaves the other where the solution puts
    // it: the solution goes.
    REQUIRE(session.duplicate_layer(nullptr, bottom));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().layer_count() == 2);
    REQUIRE(session.transform_layer(nullptr, bottom, starbench::LayerTransform::translation(5, 0),
                                    starbench::Interpolation::nearest));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK_FALSE(fixture.solution());
    CHECK(fixture.logged(starbench::app::transform_drops_solution_text(session.name())));
    // Undo brings it back with the pixels.
    session.undo(nullptr);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(fixture.solution());
}

TEST_CASE("plate solve: the MCP tool", "[app][plate_solve][mcp]") {
    Fixture fixture("mcp");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(QStringLiteral("plate_solve"), arguments, client,
                   [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const int id = workspace.images().front().id;

    const McpToolResult refused = call({{QStringLiteral("image"), id},
                                        {QStringLiteral("ra"), QStringLiteral("nowhere")},
                                        {QStringLiteral("dec"), 30}});
    CHECK(refused.error);
    const McpToolResult wrong_order =
        call({{QStringLiteral("image"), id}, {QStringLiteral("distortion_order"), 1}});
    CHECK(wrong_order.error);
    const McpToolResult wrong_blind =
        call({{QStringLiteral("image"), id}, {QStringLiteral("blind"), QStringLiteral("maybe")}});
    CHECK(wrong_blind.error);

    const McpToolResult solved = call({{QStringLiteral("image"), id},
                                       {QStringLiteral("ra"), 150.05},
                                       {QStringLiteral("dec"), QStringLiteral("+30 00 00")},
                                       {QStringLiteral("pixel_scale"), 2.0},
                                       {QStringLiteral("distortion_order"), 0}});
    INFO(solved.content.last().toObject().value(QStringLiteral("text")).toString().toStdString());
    REQUIRE_FALSE(solved.error);
    const QJsonObject result = solved.structured.toObject();
    CHECK(result.value(QStringLiteral("stars_matched")).toInt() > 100);
    CHECK(result.value(QStringLiteral("catalogue_depth")).toDouble() >=
          result.value(QStringLiteral("search_depth")).toDouble());
    CHECK(result.value(QStringLiteral("search_depth")).toDouble() > 8.0);
    CHECK(result.value(QStringLiteral("catalogue_source")).toString() ==
          QStringLiteral("the local catalogue"));
    const QJsonObject solution = result.value(QStringLiteral("solution")).toObject();
    CHECK(solution.value(QStringLiteral("ra")).toDouble() == Catch::Approx(150.0).margin(1e-5));
    CHECK(solution.value(QStringLiteral("dec")).toDouble() == Catch::Approx(30.0).margin(1e-5));
    CHECK(solution.value(QStringLiteral("pixel_scale")).toDouble() ==
          Catch::Approx(2.0).epsilon(1e-4));
    CHECK(solution.value(QStringLiteral("distortion_order")).toInt() == 0);
    CHECK(fixture.solution());
    CHECK(fixture.logged(QStringLiteral("tester")));

    // list_images tells the solution too.
    auto listed = std::make_shared<std::optional<McpToolResult>>();
    tools.call(QStringLiteral("list_images"), {}, client,
               [listed](McpToolResult value) { *listed = value; });
    REQUIRE(wait_until([&] { return listed->has_value(); }));
    const QJsonArray images =
        (*listed)->structured.toObject().value(QStringLiteral("images")).toArray();
    REQUIRE(images.size() == 1);
    CHECK(images[0]
              .toObject()
              .value(QStringLiteral("solution"))
              .toObject()
              .value(QStringLiteral("rotation"))
              .toDouble() == Catch::Approx(30.0).margin(0.02));
}

namespace {

/// The floating window that holds the window.
starbench::app::FloatingProcessWindow& floating_of(PlateSolveWindow& window) {
    auto* floating = qobject_cast<starbench::app::FloatingProcessWindow*>(window.window());
    REQUIRE(floating != nullptr);
    return *floating;
}

/// Lets the queued fitting of the floating window run, and waits until it has the height its
/// contents need.
void settle(PlateSolveWindow& window) {
    const starbench::app::FloatingProcessWindow& sub = floating_of(window);
    // The window measures itself once the event loop has run, and the floating window follows
    // with the next turn.
    for (int turn = 0; turn < 3; ++turn) {
        QCoreApplication::processEvents();
    }
    const auto needed = [&] {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        return std::max(window.heightForWidth(window.width()), window.minimumSizeHint().height());
    };
    const bool fitted = wait_until([&] { return window.height() >= needed(); });
    INFO("height " << window.height() << ", needed " << needed() << ", width " << window.width());
    REQUIRE(fitted);
    CHECK(sub.width() >= sub.minimumSizeHint().width());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
}

/// Every row of the settings and every text of the window has at least the height it needs.
void check_rows(PlateSolveWindow& window, const char* state) {
    CAPTURE(state);
    settle(window);
    QGridLayout* grid = window.settings_grid();
    int shown = 0;
    for (int i = 0; i < grid->count(); ++i) {
        QWidget* widget = grid->itemAt(i)->widget();
        if (widget == nullptr || !widget->isVisible()) {
            continue;
        }
        ++shown;
        CAPTURE(widget->objectName(), widget->metaObject()->className());
        CHECK(widget->height() >= widget->sizeHint().height());
    }
    CHECK(shown >= 10);
    for (QLabel* label : {window.progress_label(), window.result_label(), window.source_label()}) {
        if (label->isVisible()) {
            CAPTURE(label->objectName(), label->text().toStdString());
            CHECK(label->height() >= label->heightForWidth(label->width()));
            CHECK(label->wordWrap());
        }
    }
    // On its screen.
    const starbench::app::FloatingProcessWindow& sub = floating_of(window);
    CHECK(sub.y() >=
          starbench::app::FloatingProcessWindow::available_room(sub.geometry(), nullptr).top());
}

/// A catalogue figure of a request for the stars of sky tiles.
starbench::PlateSolveProgress catalogue_figures(std::optional<std::uint64_t> total,
                                                std::size_t requests) {
    starbench::PlateSolveProgress figures;
    figures.stage = starbench::PlateSolveProgress::Stage::catalogue;
    auto& catalogue = figures.catalogue;
    catalogue.step = starbench::CatalogueProgress::Step::stars;
    catalogue.magnitude_limit = 11.3;
    catalogue.tiles = 45;
    catalogue.cached_tiles = 33;
    catalogue.tiles_to_fetch = 12;
    catalogue.tiles_fetched = 3;
    catalogue.sources = 1840;
    catalogue.request = 2;
    catalogue.requests = requests;
    catalogue.answer.received = 230'000;
    catalogue.answer.total = total;
    return figures;
}

} // namespace

TEST_CASE("plate solve: the progress, the bar and the texts of the figures", "[app][plate_solve]") {
    using starbench::app::byte_text;
    using starbench::app::elapsed_text;
    using starbench::app::plate_solve_progress_position;
    using starbench::app::plate_solve_progress_text;
    CHECK(byte_text(830) == QStringLiteral("830 byte(s)"));
    CHECK(byte_text(1234) == QStringLiteral("1.2 kB"));
    CHECK(byte_text(230'000) == QStringLiteral("230 kB"));
    CHECK(byte_text(4'560'000) == QStringLiteral("4.56 MB"));
    CHECK(elapsed_text(12) == QStringLiteral("12 s"));
    CHECK(elapsed_text(185) == QStringLiteral("3 min 05 s"));

    // Each stage in words.
    starbench::PlateSolveProgress figures;
    CHECK(plate_solve_progress_text(figures) == QStringLiteral("Finding the stars of the image."));
    CHECK(plate_solve_progress_position(figures).maximum == 0);
    figures.stage = starbench::PlateSolveProgress::Stage::fitting;
    figures.matched = 57;
    CHECK(plate_solve_progress_text(figures) ==
          QStringLiteral("Found a match with 57 star(s); fitting the solution."));

    // The stars of sky tiles from the archive: a bar from the tiles and the answer under way.
    const auto known = catalogue_figures(std::uint64_t{460'000}, 5);
    CHECK(plate_solve_progress_text(known) ==
          QStringLiteral("Asking online for the stars down to G = 11.3: sky tiles 3 of "
                         "12 (request 2 of 5), 1840 star(s) received, 230 kB of 460 kB of this "
                         "answer. Besides: 33 sky tile(s) from the cache."));
    const auto position = plate_solve_progress_position(known);
    CHECK(position.maximum == 1000);
    // 3 tiles and half of the 9 / 4 tiles of the request under way, of 12.
    CHECK(position.value == static_cast<int>(std::lround((3.0 + 0.5 * 9.0 / 4.0) / 12.0 * 1000)));
    // Without the length of the answer: still the tiles, as long as there are several requests.
    const auto unknown = catalogue_figures(std::nullopt, 5);
    CHECK(plate_solve_progress_text(unknown).contains(QStringLiteral("230 kB of this answer.")));
    CHECK(plate_solve_progress_position(unknown).value == 250);
    // One request and no length: a bar that only moves.
    auto single = catalogue_figures(std::nullopt, 1);
    single.catalogue.request = 1;
    single.catalogue.tiles_fetched = 0;
    CHECK(plate_solve_progress_position(single).maximum == 0);

    // Spectra, a retry, and what came from the local catalogue and the cache.
    starbench::PlateSolveProgress spectra;
    spectra.stage = starbench::PlateSolveProgress::Stage::catalogue;
    spectra.catalogue.step = starbench::CatalogueProgress::Step::spectra;
    spectra.catalogue.spectra_to_fetch = 120;
    spectra.catalogue.spectra_fetched = 50;
    spectra.catalogue.request = 2;
    spectra.catalogue.requests = 3;
    spectra.catalogue.retries = 1;
    CHECK(plate_solve_progress_text(spectra) ==
          QStringLiteral("Asking online for spectra: 50 of 120 (request 2 of 3). A service "
                         "that could not answer was left out, and the next one asked."));
    CHECK(plate_solve_progress_position(spectra).value == 417);
    // Spectra from the files of Gaia DR3: the path, its size, and the bar from the bytes.
    starbench::PlateSolveProgress files = spectra;
    files.catalogue.retries = 0;
    files.catalogue.bulk_files = 2;
    files.catalogue.bulk_file_number = 2;
    files.catalogue.bulk_bytes = 150'000'000;
    files.catalogue.answer = {25'000'000, 100'000'000};
    CHECK(plate_solve_progress_text(files) ==
          QStringLiteral("Downloading Gaia's spectra for this region of the sky, 150 MB, once; "
                         "later runs use the stored copy. File 2 of 2, 25.00 MB of 100.0 MB."));
    CHECK(plate_solve_progress_position(files).value == 625);
    starbench::PlateSolveProgress stored;
    stored.stage = starbench::PlateSolveProgress::Stage::catalogue;
    stored.catalogue.magnitude_limit = 12.0;
    stored.catalogue.local_tiles = 4;
    stored.catalogue.cached_tiles = 2;
    CHECK(plate_solve_progress_text(stored) ==
          QStringLiteral("Reading the stars down to G = 12.0: 4 sky tile(s) from the local "
                         "catalogue and 2 sky tile(s) from the cache."));
    starbench::CatalogueProgress answered;
    answered.step = starbench::CatalogueProgress::Step::answered;
    answered.magnitude_limit = 11.3;
    answered.answer_sources = 2210;
    answered.cached_tiles = 33;
    answered.tiles_fetched = 12;
    answered.requests_sent = 5;
    answered.bytes = 1'250'000;
    CHECK(starbench::app::catalogue_summary_text(answered) ==
          QStringLiteral("the catalogue gave 2210 star(s) down to G = 11.3: 33 sky tile(s) from "
                         "the cache; 12 sky tile(s) fetched online in 5 request(s) (1.25 MB)"));

    // In the window: the whole text, wrapped, and the bar as the figures have it.
    PlateSolveWindow window;
    window.resize(window.sizeHint());
    window.show();
    window.set_target(QStringLiteral("field"), {}, {});
    window.set_running(true);
    CHECK(window.progress_label()->isVisible());
    CHECK(window.progress_bar()->isVisible());
    CHECK_FALSE(window.elapsed_label()->text().isEmpty());
    window.show_progress(known);
    CHECK(window.progress_text() == plate_solve_progress_text(known));
    CHECK(window.progress_label()->wordWrap());
    CHECK(window.progress_bar()->maximum() == 1000);
    CHECK(window.progress_bar()->value() == position.value);
    window.show_progress(single);
    CHECK(window.progress_bar()->maximum() == 0);
    window.set_running(false);
    CHECK_FALSE(window.progress_bar()->isVisible());
}

TEST_CASE("plate solve: the control under the pointer explains itself in its tooltip",
          "[app][plate_solve]") {
    PlateSolveWindow window;
    window.resize(window.sizeHint());
    window.show();
    window.set_target(QStringLiteral("field"), {}, {});
    starbench::app::HelpTip* explanation = window.explanation();
    REQUIRE(explanation != nullptr);
    const QString summary =
        QString::fromStdString(starbench::app::plate_solve_declaration().summary);
    // At rest nothing is explained; where nothing explains itself the tooltip says what the
    // command does.
    CHECK(explanation->text().isEmpty());
    CHECK(explanation->fallback() == summary);
    CHECK(starbench::app::test::tooltip_of(window, QPoint(1, 1)) == summary);
    QCoreApplication::processEvents();
    const int height = window.heightForWidth(window.width());
    QSignalSpy changes(&window, &PlateSolveWindow::size_hint_changed);

    const auto send = [](QWidget* widget, QEvent::Type type) {
        QEvent event(type);
        QCoreApplication::sendEvent(widget, &event);
    };
    // A field says it in its own tooltip, once.
    QDoubleSpinBox* radius = window.radius_field();
    REQUIRE_FALSE(radius->toolTip().isEmpty());
    send(radius, QEvent::Enter);
    CHECK(explanation->text().isEmpty());
    CHECK(starbench::app::test::tooltip_of(*radius) == radius->toolTip());
    send(radius, QEvent::Leave);
    // A label explains as its field does.
    QLabel* label = nullptr;
    QGridLayout* grid = window.settings_grid();
    for (int index = 0; index < grid->count(); ++index) {
        if (auto* candidate = qobject_cast<QLabel*>(grid->itemAt(index)->widget());
            candidate != nullptr && candidate->buddy() == radius) {
            label = candidate;
        }
    }
    REQUIRE(label != nullptr);
    send(label, QEvent::Enter);
    CHECK(explanation->text() == radius->toolTip());
    CHECK(starbench::app::test::tooltip_of(*label) == radius->toolTip());
    send(label, QEvent::Leave);
    CHECK(explanation->text().isEmpty());

    // A run shows its progress; its result then shows itself, whatever the pointer is on.
    window.set_running(true);
    CHECK(window.progress_label()->isVisible());
    window.set_running(false);
    window.show_result(QStringLiteral("Centre: RA 10:00:00.0"), false);
    CHECK(window.result_label()->isVisible());
    send(radius, QEvent::Enter);
    CHECK(window.result_label()->isVisible());
    send(radius, QEvent::Leave);
    CHECK(window.result_text() == QStringLiteral("Centre: RA 10:00:00.0"));
    // None of it changes the height the window needs.
    QCoreApplication::processEvents();
    CHECK(window.heightForWidth(window.width()) == height);
    CHECK(changes.count() == 0);
}

TEST_CASE("plate solve: the window has the size its contents need in every state",
          "[app][plate_solve]") {
    Fixture fixture("sizes");
    PlateSolveWindow& solve_window = fixture.open_from_menu();
    const starbench::app::FloatingProcessWindow& sub = floating_of(solve_window);
    QSignalSpy changes(&solve_window, &PlateSolveWindow::size_hint_changed);
    check_rows(solve_window, "before a run");
    const int before = sub.height();

    // Each way of giving the scale.
    for (const auto mode :
         {PlateSolveWindow::ScaleMode::pixel_scale, PlateSolveWindow::ScaleMode::unknown,
          PlateSolveWindow::ScaleMode::optics}) {
        solve_window.choose_scale_mode(mode);
        check_rows(solve_window, "a scale mode");
    }
    CHECK(changes.count() > 0);

    // Running, with a progress line of three lines and more.
    solve_window.set_running(true);
    auto figures = catalogue_figures(std::uint64_t{460'000}, 5);
    solve_window.show_progress(figures);
    check_rows(solve_window, "running");
    solve_window.set_running(false);

    // A result: the place kept for it from the start, of the lines of the longest summary, so
    // the window keeps its size.
    fixture.run(solve_window);
    REQUIRE_FALSE(solve_window.result_failed());
    check_rows(solve_window, "with a result");
    CHECK(sub.height() == before);
    CHECK_FALSE(solve_window.result_label()->cut());

    // A long failure: the window keeps its size, and the rows theirs; the text is cut, whole in
    // its tooltip.
    QString failure = QStringLiteral("The image was not solved: the star catalogue cannot give "
                                     "the stars of the field.");
    for (int line = 0; line < 8; ++line) {
        failure += QStringLiteral("\nThe request %1 of 9, for the stars of 1 sky tile, failed: "
                                  "no online service could answer.")
                       .arg(line + 1);
    }
    solve_window.show_result(failure, true);
    check_rows(solve_window, "with a long failure");
    CHECK(sub.height() == before);
    CHECK(solve_window.result_label()->cut());

    // A short text again: back to the height of the start.
    solve_window.show_result(QStringLiteral("Solved."), false);
    check_rows(solve_window, "a short result again");
    CHECK(sub.height() == before);
}

TEST_CASE("plate solve: the window says where its hint came from", "[app][plate_solve]") {
    using starbench::app::hint_source_text;
    const auto directory = starbench::test::fresh_directory("app_plate_solve_sources");
    struct Case {
        const char* name;
        std::vector<starbench::HeaderKeyword> keywords;
        QString said;
    };
    const std::vector<Case> cases = {
        {"capture",
         {{"OBJCTRA", std::string("05 35 17.3"), ""},
          {"OBJCTDEC", std::string("-05 23 28"), ""},
          {"FOCALLEN", 530.0, ""},
          {"XPIXSZ", 3.76, ""},
          {"XBINNING", std::int64_t{2}, ""}},
         QStringLiteral("From the header: OBJCTRA, OBJCTDEC, FOCALLEN, XPIXSZ, XBINNING.")},
        {"degrees",
         {{"RA", 83.8, ""}, {"DEC", -5.4, ""}, {"FOCALLEN", 400.0, ""}, {"PIXSIZE1", 4.63, ""}},
         QStringLiteral("From the header: RA, DEC, FOCALLEN, PIXSIZE1.")},
        {"scale",
         {{"RA", 83.8, ""}, {"DEC", -5.4, ""}, {"PIXSCALE", 1.25, ""}},
         QStringLiteral("From the header: RA, DEC, PIXSCALE.")},
        {"reference",
         {{"CTYPE1", std::string("RA---TAN"), ""},
          {"CTYPE2", std::string("DEC--TAN"), ""},
          {"CRVAL1", 83.8, ""},
          {"CRVAL2", -5.4, ""},
          {"SCALE", 2.5, ""}},
         QStringLiteral("From the header: CRVAL1, CRVAL2, SCALE.")},
        {"position",
         {{"OBJCTRA", std::string("05 35 17.3"), ""}, {"OBJCTDEC", std::string("-05 23 28"), ""}},
         QStringLiteral("From the header: OBJCTRA, OBJCTDEC. The header gives no scale.")},
        {"optics",
         {{"FOCALLEN", 530.0, ""}, {"YPIXSZ", 3.76, ""}},
         QStringLiteral("From the header: FOCALLEN, YPIXSZ. The header gives no position: give "
                        "the centre.")},
        {"nothing",
         {{"OBJECT", std::string("M42"), ""}},
         QStringLiteral("The header gives no position and no scale: give the centre, and the "
                        "scale if it is known.")},
    };
    for (const Case& c : cases) {
        for (const char* extension : {".fits", ".xisf"}) {
            CAPTURE(c.name, extension);
            starbench::Image image(8, 8, 1);
            image.metadata().keywords = c.keywords;
            const auto file = directory / (std::string(c.name) + extension);
            starbench::save_image(image, file);
            const ImageMetadata read = starbench::load_image(file).metadata();
            const auto pointing = starbench::approximate_pointing(read);
            CHECK(hint_source_text(pointing, false) == c.said);
            PlateSolveWindow window;
            window.set_target(QString::fromLatin1(c.name) + QString::fromLatin1(extension),
                              starbench::hint_from_metadata(read), pointing);
            CHECK(window.source_text() == c.said);
        }
    }
    // An image solved before is solved again around its solution.
    PlateSolveWindow window;
    PlateSolveHint hint;
    hint.centre = SkyPosition{83.8, -5.4};
    hint.pixel_scale = 2.0;
    window.set_target(QStringLiteral("solved"), hint, {}, true);
    CHECK(window.source_text().startsWith(QStringLiteral("From the image's solution")));
}
