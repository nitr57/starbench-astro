// SPDX-License-Identifier: GPL-3.0-or-later

// Dual-Band Separation in the program: its entry in the Channels group; its process window with
// the panel of curves (dual_band_panel.h); Apply, which puts H-alpha into red and O III into
// green and blue as a step and writes the report of the separation to the console; the Result
// "Open the lines as new images", which opens NAME_Ha and NAME_OIII with the image's header,
// their filters and its astrometric solution, by the path of LRGB Combination's new image; the
// curves and factors of the image's colour calibration; the window of an adjustment layer whose
// imported curve was imported again, which names the kept curve and takes the imported one on
// request; and a mono image, which the window refuses with the reason.

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/catalogue_colour_calibration.h>

#include "app_test_support.h"
#include "dual_band_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_window.h"
#include "steady_text.h"
#include "step_feedback.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/broadband_star_colour.h>
#include <starbench/dual_band.h>
#include <starbench/image_io.h>
#include <starbench/spectral_curves.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QThreadPool>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::app::DualBandPanel;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 96;
constexpr std::size_t height = 64;

const Process& separation() { return *starbench::find_process(starbench::dual_band_identifier); }

/// A colour image of a dual-band field: H-alpha in a disc, O III in a ring, mixed through a
/// matrix with crosstalk, a sky per channel and a little noise, with a header and a solution.
Image dual_band_field() {
    constexpr std::array<std::array<double, 2>, 3> matrix{{{0.8, 0.09}, {0.09, 1.0}, {0.04, 0.62}}};
    Image image(width, height, 3);
    unsigned state = 12345;
    const auto noise = [&state] {
        // A small linear congruential generator: deterministic and good enough for a test.
        state = state * 1103515245U + 12345U;
        return (static_cast<double>((state >> 8U) & 0xFFFFU) / 65535.0 - 0.5) * 0.002;
    };
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double dx = static_cast<double>(x) - 30.0;
            const double dy = static_cast<double>(y) - 32.0;
            const double ha = 0.02 * std::max(0.0, 1.0 - std::hypot(dx, dy) / 20.0);
            const double ring = std::hypot(static_cast<double>(x) - 70.0, dy) - 14.0;
            const double oiii = 0.015 * std::max(0.0, 1.0 - std::abs(ring) / 5.0);
            for (std::size_t c = 0; c < 3; ++c) {
                image.at(x, y, c) =
                    static_cast<float>(0.01 + matrix[c][0] * ha + matrix[c][1] * oiii + noise());
            }
        }
    }
    image.metadata().keywords = {{"OBJECT", std::string("NGC 6888"), ""},
                                 {"FILTER", std::string("DualBand"), ""},
                                 {"EXPTIME", 300.0, "s"}};
    starbench::write_world_coordinates(
        image.metadata(),
        starbench::WorldCoordinates::from_pointing({303.0, 38.3}, width, height, 2.0, 0.0, false));
    return image;
}

struct Fixture {
    explicit Fixture(const char* name, std::size_t channels = 3,
                     const std::function<void(Image&)>& adjust = {})
        : directory(starbench::test::fresh_directory(std::string("app_dual_band_") + name)),
          settings(QStringLiteral("dual-band-") + QString::fromLatin1(name)),
          window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        Image image = dual_band_field();
        if (adjust) {
            adjust(image);
        }
        if (channels == 1) {
            Image mono(width, height, 1);
            const auto plane = image.plane(0);
            std::copy(plane.begin(), plane.end(), mono.plane(0).begin());
            mono.metadata() = image.metadata();
            image = std::move(mono);
        }
        const auto file = directory / "field.fits";
        starbench::save_image(image, file);
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
    }

    [[nodiscard]] ImageWindow& image() const { return *window.active_image_window(); }

    ProcessWindow& open(const Process& process) {
        ProcessWindow* opened = window.open_process_window(process);
        REQUIRE(opened != nullptr);
        return *opened;
    }

    void apply(ProcessWindow& process_window) {
        REQUIRE(process_window.apply_button()->isEnabled());
        process_window.apply_button()->click();
        REQUIRE(wait_until([&] { return !image().session().busy(); }));
    }

    [[nodiscard]] ImageWindow* window_named(const QString& name) const {
        for (ImageWindow* image_window : window.image_windows()) {
            if (image_window->session().name() == name) {
                return image_window;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool logged(const QString& text) const {
        for (const auto& entry : window.log().entries()) {
            if (entry.text.contains(text)) {
                return true;
            }
        }
        return false;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
};

/// Imports (or imports again) into the folder of imported curves a dual-band filter under the
/// identifier: ha in 650 to 664 nm, oiii in 494 to 508 nm, nothing elsewhere.
void import_dual_band_filter(const std::filesystem::path& directory, const std::string& identifier,
                             double ha, double oiii) {
    const auto file = directory / (identifier + ".csv");
    {
        std::ofstream out(file);
        out << "wavelength_nm,value\n";
        for (int nm = 380; nm <= 720; nm += 2) {
            const double value = nm >= 650 && nm <= 664 ? ha : nm >= 494 && nm <= 508 ? oiii : 0.0;
            out << nm << "," << value << "\n";
        }
    }
    starbench::CurveImportOptions options;
    options.kind = starbench::CurveKind::filter;
    options.identifier = identifier;
    options.name = "Window dual band";
    (void)starbench::import_curve_file(file, options, true);
}

std::vector<std::string> filters_of(const starbench::ImageMetadata& metadata) {
    std::vector<std::string> filters;
    for (const auto& keyword : metadata.keywords) {
        if (keyword.name == "FILTER") {
            filters.push_back(std::get<std::string>(keyword.value));
        }
    }
    return filters;
}

} // namespace

TEST_CASE("dual band: the entry in Channels opens a window with the panel, and Apply makes HOO",
          "[app][dual_band]") {
    Fixture fixture("apply");
    starbench::app::ToolPanel& tools = fixture.window.tool_panel();
    tools.set_search(QStringLiteral("dual-band"));
    const auto listed = tools.listed();
    CHECK(std::any_of(listed.begin(), listed.end(), [](const auto& entry) {
        return entry.identifier() == starbench::dual_band_identifier;
    }));
    tools.set_search(QString());

    ProcessWindow& process_window = fixture.open(separation());
    DualBandPanel* panel = process_window.dual_band_panel();
    REQUIRE(panel != nullptr);
    CHECK(panel->note()->text().contains(QStringLiteral("crosstalk")));
    // The Result choice of a process that can make new images, at first on the target.
    REQUIRE(process_window.result_box() != nullptr);
    CHECK(process_window.result_box()->count() == 2);
    CHECK_FALSE(process_window.makes_new_image());
    // Without a colour calibration in its history, there are no curves to take.
    CHECK_FALSE(panel->calibration_button()->isEnabled());
    CHECK(
        fixture.window.open_process_window(*starbench::find_process("invert"))->dual_band_panel() ==
        nullptr);

    const Image before = *fixture.image().session().image();
    fixture.apply(process_window);
    INFO(process_window.message_label()->text().toStdString());
    const auto& history = fixture.image().session().document().history();
    REQUIRE_FALSE(history.empty());
    REQUIRE(history.back().process);
    CHECK(history.back().process->process == starbench::dual_band_identifier);
    // The step is the process: the engine gives the same pixels.
    Image expected = before;
    separation().apply(expected, separation().default_parameters());
    const Image& now = *fixture.image().session().document().layer_at(0).pixels();
    CHECK(std::equal(now.samples().begin(), now.samples().end(), expected.samples().begin()));
    // The console has the report, with the noise the separation costs.
    CHECK(fixture.logged(QStringLiteral("Noise of the results: H-alpha")));
}

TEST_CASE("dual band: the lines open as new images with the header and the solution",
          "[app][dual_band]") {
    Fixture fixture("open");
    ProcessWindow& process_window = fixture.open(separation());
    ImageWindow& source = fixture.image();
    const std::size_t steps = source.session().document().history().size();
    const std::size_t images = fixture.window.image_windows().size();
    process_window.result_box()->setCurrentIndex(1);
    REQUIRE(process_window.makes_new_image());
    // New images have no preview on the target.
    CHECK_FALSE(process_window.preview_box()->isEnabled());
    REQUIRE(process_window.apply_button()->isEnabled());
    CHECK(process_window.apply_button()->toolTip().contains(QStringLiteral("new images")));
    process_window.apply_button()->click();
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == images + 2; }));
    ImageWindow* h_alpha = fixture.window_named(QStringLiteral("field_Ha"));
    ImageWindow* oiii = fixture.window_named(QStringLiteral("field_OIII"));
    REQUIRE(h_alpha != nullptr);
    REQUIRE(oiii != nullptr);
    CHECK(process_window.apply_button()->text() == QStringLiteral("Applied"));
    CHECK_FALSE(process_window.apply_button()->icon().isNull());
    CHECK(source.view().step_mark().state() == starbench::app::StepMark::State::hidden);
    // The image itself is unchanged.
    CHECK(source.session().document().history().size() == steps);
    const auto solution = starbench::read_world_coordinates(dual_band_field().metadata()).solution;
    for (const auto& [window, filter] :
         {std::pair{h_alpha, std::string("Ha")}, std::pair{oiii, std::string("OIII")}}) {
        const auto& mark = window->view().step_mark();
        CHECK(mark.state() == starbench::app::StepMark::State::applied);
        CHECK(mark.text().contains(window->session().name()));
        const starbench::ImageMetadata& metadata = window->session().document().metadata();
        CHECK(filters_of(metadata) == std::vector<std::string>{filter});
        CHECK(starbench::read_world_coordinates(metadata).solution == solution);
        CHECK(window->session().image()->channels() == 1);
    }
    // The pixels are those of the engine's separation.
    const starbench::DualBandSeparation separated =
        starbench::separate_dual_band(dual_band_field(), source.session().name().toStdString(),
                                      separation().default_parameters());
    const auto made = h_alpha->session().image()->plane(0);
    const auto engine = separated.h_alpha.plane(0);
    CHECK(std::equal(made.begin(), made.end(), engine.begin(), engine.end()));
    CHECK(fixture.logged(QStringLiteral("into field_Ha and field_OIII")));
    CHECK(fixture.logged(QStringLiteral("Noise of the results")));
    // The window's message line says how it ended, as for LRGB Combination's new image.
    REQUIRE(wait_until([&] {
        return process_window.message_label()->text().contains(QStringLiteral("Separated"));
    }));
}

TEST_CASE("dual band: the curves and factors of the image's colour calibration are offered",
          "[app][dual_band]") {
    Fixture fixture("calibration");
    // A colour calibration with given factors and the ideal channels behind a filter in front.
    ProcessWindow& calibration =
        fixture.open(*starbench::find_process(starbench::colour_calibration_identifier));
    ParameterSet settings = calibration.form().parameters();
    settings.set("factors", std::string("given"));
    settings.set("red_factor", 1.25);
    settings.set("blue_factor", 0.8);
    settings.set("front_filter", std::string("ideal_luminance"));
    calibration.form().set_parameters(settings);
    fixture.apply(calibration);
    REQUIRE(fixture.image().session().document().history().back().process->process ==
            starbench::colour_calibration_identifier);

    ProcessWindow& process_window = fixture.open(separation());
    DualBandPanel& panel = *process_window.dual_band_panel();
    REQUIRE(panel.calibration_button()->isEnabled());
    CHECK(panel.calibration_button()->toolTip().contains(QStringLiteral("ideal_luminance")));
    panel.calibration_button()->click();
    const ParameterSet taken = process_window.form().parameters();
    CHECK(taken.choice("matrix") == "filter_curve");
    CHECK(taken.choice("filter_curve") == "ideal_luminance");
    // The camera was not known: the ideal bands, flat.
    CHECK(taken.choice("camera") == "not_known");
    CHECK(taken.choice("red_filter") == "ideal_red");
    CHECK(taken.real("red_factor") == 1.25);
    CHECK(taken.real("green_factor") == 1.0);
    CHECK(taken.real("blue_factor") == 0.8);
    CHECK(panel.note()->text().contains(QStringLiteral("Took the curves and factors")));

    // Undone, the calibration is no longer offered.
    fixture.image().session().undo(nullptr);
    REQUIRE(wait_until([&] { return !fixture.image().session().busy(); }));
    CHECK_FALSE(panel.calibration_button()->isEnabled());
    CHECK_FALSE(panel.use_calibration_curves());

    // Without a filter in front, the filter's bands stay.
    const auto from_bands = starbench::app::with_calibration_curves(
        separation().default_parameters(),
        starbench::app::CalibrationCurves{.colour_sensor = {},
                                          .sensor = "flat_qe",
                                          .channels = {"ideal_red", "ideal_green", "ideal_blue"},
                                          .front_filter = {},
                                          .glass = {},
                                          .factors = std::array<double, 3>{1.0, 1.0, 1.0},
                                          .step = "calibration"});
    CHECK(from_bands.choice("matrix") == "filter_bands");
    CHECK(from_bands.choice("camera") == "curves");

    // A colour camera by its sensor, with its glass, from a calibration that described it so.
    settings = calibration.form().parameters();
    settings.set("camera", std::string("colour"));
    settings.set("colour_sensor", std::string("spcc.sony_imx571"));
    settings.set("glass", std::string("ideal_luminance"));
    settings.set("front_filter", std::string("none"));
    calibration.form().set_parameters(settings);
    fixture.apply(calibration);
    REQUIRE(wait_until([&] { return panel.calibration_button()->isEnabled(); }));
    CHECK(panel.calibration_button()->toolTip().contains(QStringLiteral("spcc.sony_imx571")));
    REQUIRE(panel.use_calibration_curves());
    const ParameterSet colour = process_window.form().parameters();
    CHECK(colour.choice("camera") == "colour");
    CHECK(colour.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(colour.choice("glass") == "ideal_luminance");
    CHECK(colour.choice("matrix") != "coefficients");
    // The rows of the curves of each channel mean nothing for it and are not shown.
    for (const char* hidden : {"red_filter", "sensor"}) {
        CHECK(process_window.findChild<QComboBox*>(QString::fromLatin1(hidden))->isHidden());
    }
    CHECK_FALSE(process_window.findChild<QComboBox*>(QStringLiteral("colour_sensor"))->isHidden());
}

TEST_CASE("dual band: the curves the header keywords of a calibration remember are offered",
          "[app][dual_band]") {
    // An image calibrated, saved and opened again: no step in its history, the keywords in its
    // header.
    Fixture fixture("header", 3, [](Image& image) {
        starbench::remember_calibration(
            image.metadata(), starbench::RememberedCalibration{
                                  .white_reference = "galaxy_sb",
                                  .sensor = "flat_qe",
                                  .front_filter = "none",
                                  .channels = {"ideal_red", "ideal_green", "ideal_blue"}});
    });
    ProcessWindow& process_window = fixture.open(separation());
    DualBandPanel& panel = *process_window.dual_band_panel();
    REQUIRE(panel.calibration_button()->isEnabled());
    CHECK(panel.calibration_button()->toolTip().contains(QStringLiteral("no factors")));
    ParameterSet before = process_window.form().parameters();
    before.set("red_factor", 1.5);
    process_window.form().set_parameters(before);
    panel.calibration_button()->click();
    const ParameterSet taken = process_window.form().parameters();
    // No filter in front: the filter's bands stay; the factors stay as they were.
    CHECK(taken.choice("matrix") == "filter_bands");
    CHECK(taken.choice("green_filter") == "ideal_green");
    CHECK(taken.real("red_factor") == 1.5);
    CHECK(panel.note()->text().contains(QStringLiteral("keeps no factors")));
}

TEST_CASE("dual band: a colour sensor's curves in the header keywords become that camera",
          "[app][dual_band]") {
    // As an earlier version wrote a colour camera: its three curves and the flat sensor; this
    // one adds the glass, which a file of an earlier version does not have.
    Fixture fixture("header_colour", 3, [](Image& image) {
        starbench::remember_calibration(
            image.metadata(), starbench::RememberedCalibration{
                                  .white_reference = "galaxy_sb",
                                  .sensor = "flat_qe",
                                  .front_filter = "none",
                                  .channels = {"spcc.sony_imx571.red", "spcc.sony_imx571.green",
                                               "spcc.sony_imx571.blue"},
                                  .glass = "ideal_luminance"});
    });
    ProcessWindow& process_window = fixture.open(separation());
    DualBandPanel& panel = *process_window.dual_band_panel();
    REQUIRE(panel.use_calibration_curves());
    const ParameterSet taken = process_window.form().parameters();
    CHECK(taken.choice("camera") == "colour");
    CHECK(taken.choice("colour_sensor") == "spcc.sony_imx571");
    CHECK(taken.choice("glass") == "ideal_luminance");
}

TEST_CASE("dual band: the window of a layer names its kept curve and takes the imported one",
          "[app][dual_band][kept_curves]") {
    Fixture fixture("kept");
    starbench::set_curve_folder(fixture.directory / "curves");
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    import_dual_band_filter(fixture.directory, "window_dual_band", 0.9, 0.9);

    starbench::app::ImageSession& session = fixture.image().session();
    ParameterSet parameters = separation().default_parameters();
    parameters.set("matrix", std::string("filter_curve"));
    parameters.set("camera", std::string("colour"));
    parameters.set("filter_curve", std::string("window_dual_band"));
    QObject owner;
    REQUIRE(session.add_adjustment_layer(&owner, separation(), parameters));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    const starbench::LayerId layer = session.document().active_layer();
    const ParameterSet kept = *session.document().layer(layer).parameters();
    REQUIRE_FALSE(kept.text("kept_curves").empty());
    const auto rendered = [&session] {
        starbench::Document copy = session.document();
        return copy.render();
    };
    const auto before = rendered();

    // Imported again with other values: the layer keeps its pixels, and its window says so.
    import_dual_band_filter(fixture.directory, "window_dual_band", 0.9, 0.3);
    ProcessWindow* window = fixture.window.open_adjustment_window(session, layer);
    REQUIRE(window != nullptr);
    DualBandPanel& panel = *window->dual_band_panel();
    REQUIRE(wait_until([&] { return panel.take_button()->isEnabled(); }));
    CHECK_FALSE(panel.kept_line()->isHidden());
    const QString line = panel.kept_line()->text();
    INFO(line.toStdString());
    CHECK(line.contains(QStringLiteral("Window dual band")));
    CHECK(line.contains(QStringLiteral("Imported again since with other values")));
    // The form shows the layer's settings as they are: nothing is stored.
    const std::size_t steps = session.document().history().size();
    CHECK(window->form().parameters() == kept);
    CHECK(starbench::test::identical(*rendered(), *before));

    // A process icon of the layer's settings names the curve and keeps none of it.
    const auto icon = fixture.window.add_process_icon(separation(), kept);
    const auto* entry = fixture.window.process_icons().icons().find(icon);
    REQUIRE(entry != nullptr);
    CHECK(entry->icon.parameters.text("kept_curves").empty());
    CHECK(entry->icon.parameters.choice("filter_curve") == "window_dual_band");

    // Taking the imported curve is one step that changes the pixels.
    panel.take_button()->click();
    REQUIRE(wait_until(
        [&] { return session.document().history().size() == steps + 1 && !session.busy(); }));
    const ParameterSet taken = *session.document().layer(layer).parameters();
    CHECK(taken != kept);
    CHECK_FALSE(taken.text("kept_curves").empty());
    CHECK_FALSE(starbench::test::identical(*rendered(), *before));
    REQUIRE(wait_until([&] { return !panel.take_button()->isEnabled(); }));
    CHECK_FALSE(panel.kept_line()->text().contains(QStringLiteral("Imported again")));

    // Undone, the layer keeps the curve as it was first imported, and the window says so again.
    session.undo(nullptr);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(*session.document().layer(layer).parameters() == kept);
    REQUIRE(wait_until([&] { return panel.take_button()->isEnabled(); }));
    CHECK(window->form().parameters() == kept);
}

TEST_CASE("dual band: a curve imported again is replaced after asking", "[app][dual_band]") {
    Fixture fixture("replace");
    starbench::set_curve_folder(fixture.directory / "curves");
    struct Restore {
        Restore() = default;
        Restore(const Restore&) = delete;
        Restore& operator=(const Restore&) = delete;
        Restore(Restore&&) = delete;
        Restore& operator=(Restore&&) = delete;
        ~Restore() { starbench::set_curve_folder({}); }
    } restore;
    import_dual_band_filter(fixture.directory, "again", 0.9, 0.9);
    DualBandPanel& panel = *fixture.open(separation()).dual_band_panel();
    const auto file = fixture.directory / "again.csv";
    std::ofstream(file) << "wavelength_nm,value\n490,0\n500,0.5\n510,0\n";
    const auto before = starbench::find_curve("again");
    REQUIRE(before);
    const QString path = QString::fromStdString(file.string());
    {
        starbench::app::test::QuestionAnswerer keep(QStringLiteral("Cancel"));
        CHECK_FALSE(panel.import_curve(path, starbench::CurveKind::filter));
        REQUIRE(keep.texts().size() == 1);
        CHECK(keep.texts().front().contains(QStringLiteral("Window dual band")));
    }
    CHECK(panel.note()->text().contains(QStringLiteral("not imported")));
    CHECK(starbench::find_curve("again") == before);
    {
        starbench::app::test::QuestionAnswerer replace(QStringLiteral("Replace"));
        CHECK(panel.import_curve(path, starbench::CurveKind::filter));
    }
    const auto replaced = starbench::find_curve("again");
    REQUIRE(replaced);
    CHECK(replaced->points().size() == 3);
}

TEST_CASE("dual band: a mono image is refused with the reason", "[app][dual_band]") {
    Fixture fixture("mono", 1);
    ProcessWindow& process_window = fixture.open(separation());
    REQUIRE(wait_until([&] { return !process_window.apply_button()->isEnabled(); }));
    CHECK(process_window.problem_label()->text().contains(
        QStringLiteral("needs a colour image of three channels")));
    // Nor does it make new images of a mono image.
    const std::size_t images = fixture.window.image_windows().size();
    process_window.result_box()->setCurrentIndex(1);
    CHECK_FALSE(process_window.apply_button()->isEnabled());
    CHECK(process_window.problem_label()->text().contains(
        QStringLiteral("needs a colour image of three channels")));
    CHECK_FALSE(process_window.apply());
    CHECK(fixture.window.image_windows().size() == images);
}
