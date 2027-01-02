// SPDX-License-Identifier: GPL-3.0-or-later

// The Preprocessing window (pipeline_window.h) end to end, with small synthetic frames in a
// folder of the test: the pages and the rail, own settings of a scope shown, changed and taken
// back, presets and their differences, findings at their places and the jump to them, a run to
// stacks with its progress and report, a cancelled run, the arrangement saved, loaded and kept,
// an arrangement of the earlier format refused, process icons, both languages, a narrow and a
// wide window, and the reach of the keyboard; a cancelled run resumed and the steps taken from
// an earlier run, the arrangement of a run's output folder, the reference of the earlier run,
// the recognition of frames, the exposures of a stack and the mark of an own setting; Clear,
// Reset and Reset Page; a run that waits for the review before integrating, Review..., Leave Out
// by hand, the window closed and opened anew, and Continue.

#include "app_test_support.h"
#include "calibration_window.h"
#include "command_icons.h"
#include "frame_review_frames.h"
#include "frame_review_link.h"
#include "frame_review_window.h"
#include "integration_run.h"
#include "log.h"
#include "main_window.h"
#include "parameter_form.h"
#include "pipeline_texts.h"
#include "pipeline_window.h"
#include "preprocessing/preprocessing_journal_detail.h"
#include "preprocessing_test_frames.h"
#include "process_icon_handle.h"
#include "scoped_parameter_form.h"
#include "section_title.h"
#include "steady_text.h"
#include "style.h"
#include "test_support.h"

#include <starbench/frame_review_rules.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/preprocessing_report.h>
#include <starbench/registration_record.h>

#include <catch2/catch_approx.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QTranslator>
#include <QTreeWidget>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

using starbench::app::Log;
using starbench::app::PipelineWindow;
using starbench::app::ScopedParameterForm;
using starbench::app::test::SyntheticNights;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::app::test::write_synthetic_nights;
namespace pre = starbench::preprocessing;
namespace pipeline = starbench::app::pipeline;
using Page = PipelineWindow::Page;

namespace {

QString text_of(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

/// One night of lights of the filters, with bias, darks and flats, in folders by kind.
void write_night(const std::filesystem::path& folder, std::vector<std::string> filters = {"L"},
                 unsigned lights = 4) {
    SyntheticNights nights;
    nights.nights = 1;
    nights.filters = std::move(filters);
    nights.lights = lights;
    nights.odd_lights = false;
    write_synthetic_nights(folder, nights);
}

/// Adds the folders and waits for their headers.
void add_and_read(PipelineWindow& window, const QStringList& folders) {
    QSignalSpy read(&window, &PipelineWindow::reading_finished);
    window.add_files(folders);
    REQUIRE(wait_until([&] { return read.count() > 0 && !window.reading(); }));
}

/// The processes a short run leaves out, so that it makes masters, calibrates, registers and
/// integrates only.
void keep_short(PipelineWindow& window) {
    for (const pre::ProcessId process :
         {pre::ProcessId::local_normalisation, pre::ProcessId::drizzle_integration,
          pre::ProcessId::combine_channels, pre::ProcessId::plate_solve,
          pre::ProcessId::frame_review}) {
        window.set_process_on(process, false);
    }
}

/// The texts of buttons and plain labels of the page shown that do not fit their width.
QStringList cut_texts(const QWidget& window) {
    QStringList cut;
    for (const QAbstractButton* button : window.findChildren<QAbstractButton*>()) {
        if (!button->isVisible() || button->text().isEmpty()) {
            continue;
        }
        const int needed = button->fontMetrics().horizontalAdvance(
            QString(button->text()).remove(QLatin1Char('&')));
        if (needed > button->width()) {
            cut << button->text();
        }
    }
    for (const QLabel* label : window.findChildren<QLabel*>()) {
        if (!label->isVisible() || label->wordWrap() || label->text().isEmpty() ||
            label->inherits("starbench::app::ElidedLabel") ||
            label->inherits("starbench::app::SteadyText") || label->textFormat() == Qt::RichText) {
            continue;
        }
        const QString text = label->text();
        if (text.contains(QLatin1Char('\n')) || text.startsWith(QLatin1Char('<'))) {
            continue;
        }
        if (label->fontMetrics().horizontalAdvance(text) > label->contentsRect().width()) {
            cut << text;
        }
    }
    return cut;
}

/// Writes an arrangement of the earlier window's format (version 1).
void write_first_version(const std::filesystem::path& file) {
    starbench::test::write_file(
        file, R"({"format": "starbench-preprocessing", "version": 1, "frames": []})");
}

} // namespace

TEST_CASE("preprocessing window: the rail, the pages and the frames as the engine groups them",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_pages"));
    write_night(settings.directory / "night", {"L", "R"});
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    CHECK(window.windowTitle() == QStringLiteral("Preprocessing"));
    CHECK(window.objectName() == QStringLiteral("preprocessing"));

    // Three sections and fourteen pages; the processes have their switch.
    QTreeWidget* rail = window.rail();
    CHECK(rail->topLevelItemCount() == 17);
    int switches = 0;
    for (int i = 0; i < rail->topLevelItemCount(); ++i) {
        switches += (rail->topLevelItem(i)->flags() & Qt::ItemIsUserCheckable) != 0 ? 1 : 0;
    }
    CHECK(switches == 9);

    add_and_read(window, {text_of(settings.directory / "night")});
    CHECK(window.frames().size() == 3 + 3 + 3 * 2 + 4 * 2);
    // The tree: the kinds, their groups and the files.
    QTreeWidget* frames = window.frames_view();
    REQUIRE(frames->topLevelItemCount() >= 4);
    int files = 0;
    for (int i = 0; i < frames->topLevelItemCount(); ++i) {
        for (int g = 0; g < frames->topLevelItem(i)->childCount(); ++g) {
            files += frames->topLevelItem(i)->child(g)->childCount();
        }
    }
    CHECK(files == static_cast<int>(window.frames().size()));
    // A target is named in its group's row.
    bool named = false;
    for (QTreeWidgetItemIterator it(frames); *it != nullptr; ++it) {
        named = named || (*it)->text(6) == QStringLiteral("M 31");
    }
    CHECK(named);

    // Each page shows; the Masters and Calibration tables have their rows.
    for (int page = 0; page <= static_cast<int>(Page::run); ++page) {
        window.show_page(static_cast<Page>(page));
        CHECK(window.page() == static_cast<Page>(page));
    }
    QTreeWidget* masters = window.scope_view(pre::ProcessId::masters);
    CHECK(masters->topLevelItemCount() == 1 + 1 + 2);
    QTreeWidget* calibration = window.scope_view(pre::ProcessId::calibration);
    REQUIRE(calibration->topLevelItemCount() == 2);
    CHECK_FALSE(calibration->topLevelItem(0)->text(1).isEmpty());
    CHECK_FALSE(calibration->topLevelItem(0)->text(2).isEmpty());
    // The integration's table has the stacks: one per filter.
    CHECK(window.scope_view(pre::ProcessId::integration)->topLevelItemCount() == 2);
    // The rail says the number of frames, and what the processes work on.
    CHECK(rail->findItems(QStringLiteral("Frames"), Qt::MatchExactly).front()->text(1) ==
          QStringLiteral("20 frame(s)"));
    CHECK(rail->findItems(pipeline::process_name(pre::ProcessId::integration), Qt::MatchExactly)
              .front()
              ->text(1) == QStringLiteral("2 stack(s)"));
    CHECK(rail->findItems(pipeline::process_name(pre::ProcessId::debayer), Qt::MatchExactly)
              .front()
              ->text(1) == QStringLiteral("no colour frames"));

    // A frame's kind set in the arrangement, then as the header says again.
    const QString light = QString::fromStdString(window.arrangement().frames.back().path);
    window.set_kind({light}, pre::FrameKind::flat);
    CHECK(window.arrangement().frames.back().kind == pre::FrameKind::flat);
    window.set_kind({light}, std::nullopt);
    CHECK_FALSE(window.arrangement().frames.back().kind.has_value());
    // Removing frames.
    window.remove_frames({light});
    CHECK(window.frames().size() == 19);
}

TEST_CASE("preprocessing window: own settings of a scope are shown, changed and taken back",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_own"));
    write_night(settings.directory / "night", {"L", "R"});
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    add_and_read(window, {text_of(settings.directory / "night")});
    window.show_page(Page::integration);
    ScopedParameterForm* form = window.settings_form(pre::ProcessId::integration);
    QComboBox* scopes = window.scope_box(pre::ProcessId::integration);
    REQUIRE(scopes->count() == 3);

    // The rejection of all stacks is Automatic by count, as the declaration gives it.
    CHECK(form->values().choice("rejection") == "automatic");
    // A stack chosen: its own rejection.
    const pre::Scope stack{pre::ScopeKind::stack, window.plan().stacks.front().stack.key};
    window.show_scope(pre::ProcessId::integration, stack);
    CHECK(window.shown_scope(pre::ProcessId::integration) == stack);
    CHECK(scopes->currentIndex() == 1);
    starbench::ParameterSet values = form->form().parameters();
    values.set("rejection", std::string("winsorised_sigma_clipping"));
    form->form().set_parameters(values);
    emit form->form().changed();
    const pre::ProcessSettings& integration =
        window.arrangement().settings.of(pre::ProcessId::integration);
    REQUIRE(integration.find_own(stack) != nullptr);
    CHECK(integration.find_own(stack)->values.at("rejection") == "winsorised_sigma_clipping");
    CHECK(form->marked("rejection"));
    CHECK_FALSE(form->marked("weighting"));
    // The mark is a diamond in the text colour: its form tells it, not the accent.
    {
        QWidget* mark = nullptr;
        for (QWidget* child : form->label_of("rejection")->findChildren<QWidget*>()) {
            if (child->isVisible()) {
                mark = child;
            }
        }
        REQUIRE(mark != nullptr);
        const QImage drawn = mark->grab().toImage();
        const QColor middle = drawn.pixelColor(drawn.width() / 2, drawn.height() / 2);
        CHECK(middle.rgb() == starbench::app::text_colour().rgb());
        CHECK(middle.rgb() != starbench::app::accent_colour().rgb());
    }
    CHECK(scopes->itemText(1).endsWith(QStringLiteral("(1 own)")));
    // All stacks keep theirs.
    window.show_scope(pre::ProcessId::integration, pre::Scope{});
    CHECK(form->values().choice("rejection") == "automatic");
    CHECK_FALSE(form->marked("rejection"));
    // The rail says the own settings.
    CHECK(window.rail()
              ->findItems(pipeline::process_name(pre::ProcessId::integration), Qt::MatchExactly)
              .front()
              ->text(1) == QStringLiteral("1 own"));
    // As for All takes it back.
    window.show_scope(pre::ProcessId::integration, stack);
    form->as_for_all("rejection");
    CHECK(window.arrangement().settings.of(pre::ProcessId::integration).find_own(stack) == nullptr);
    CHECK_FALSE(form->marked("rejection"));

    // A switch for one stack where the process can be off for one.
    window.set_process_on(pre::ProcessId::drizzle_integration, true);
    window.set_scope_on(pre::ProcessId::drizzle_integration, stack, false);
    QTreeWidget* solve = window.scope_view(pre::ProcessId::drizzle_integration);
    REQUIRE(solve->topLevelItemCount() == 2);
    CHECK(solve->topLevelItem(0)->checkState(2) == Qt::Unchecked);
    CHECK(solve->topLevelItem(1)->checkState(2) == Qt::Checked);
    window.set_scope_on(pre::ProcessId::drizzle_integration, stack, std::nullopt);
    CHECK(solve->topLevelItem(0)->checkState(2) == Qt::Checked);

    // Dark optimisation offers its three choices.
    const auto* dark =
        dynamic_cast<QComboBox*>(window.settings_form(pre::ProcessId::calibration)
                                     ->findChild<QWidget*>(QStringLiteral("dark_optimisation")));
    REQUIRE(dark != nullptr);
    CHECK(dark->count() == 3);
    CHECK(window.arrangement()
              .settings.of(pre::ProcessId::calibration)
              .all.choice("dark_optimisation") == "automatic");
}

TEST_CASE("preprocessing window: presets set values, lock nothing and say their differences",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_presets"));
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    QComboBox* presets = window.preset_box();
    CHECK(presets->currentText() == QStringLiteral("Balanced"));
    // Drizzle and Combine Channels are off at first, and can be switched on.
    CHECK_FALSE(window.arrangement().settings.of(pre::ProcessId::drizzle_integration).on);
    window.set_process_on(pre::ProcessId::drizzle_integration, true);
    CHECK(window.arrangement().settings.of(pre::ProcessId::drizzle_integration).on);
    CHECK(presets->currentText() == QStringLiteral("Balanced, changed"));
    CHECK(presets->toolTip().contains(pipeline::process_name(pre::ProcessId::drizzle_integration)));

    // An own setting stays when a preset is chosen.
    const pre::Scope stack{pre::ScopeKind::stack, "some stack"};
    window.edit_settings([&](pre::Settings& all) {
        all.of(pre::ProcessId::integration).own_settings(stack).values["rejection"] =
            "percentile_clipping";
    });
    window.set_preset(pre::Preset::thorough);
    CHECK(presets->currentText() == QStringLiteral("Thorough"));
    CHECK(pre::preset_differences(window.arrangement().settings, pre::Preset::thorough).empty());
    REQUIRE(window.arrangement().settings.of(pre::ProcessId::integration).find_own(stack) !=
            nullptr);
    // Every option can be changed afterwards.
    window.set_process_on(pre::ProcessId::combine_channels, true);
    CHECK(window.arrangement().settings.of(pre::ProcessId::combine_channels).on);
    window.set_preset(pre::Preset::quick);
    CHECK(window.arrangement().settings.preset == pre::Preset::quick);
}

TEST_CASE("preprocessing window: the findings are at their places, and lead there",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_findings"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    // Lights alone, no output folder.
    add_and_read(window, {text_of(settings.directory / "night" / "lights")});
    const auto findings = window.findings();
    const auto has = [&](std::string_view form) {
        return std::any_of(findings.begin(), findings.end(),
                           [&](const pre::Finding& finding) { return finding.form == form; });
    };
    REQUIRE(has("Choose an output folder."));
    REQUIRE(has("{1}: no master to calibrate them with."));
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK_FALSE(window.problem_line()->text().isEmpty());
    CHECK_FALSE(window.run());
    CHECK(window.page() == Page::check);

    // The check lists them; Enter on one goes to its place.
    QTreeWidget* view = window.findings_view();
    QTreeWidgetItem* masters = nullptr;
    QTreeWidgetItem* folder = nullptr;
    for (QTreeWidgetItemIterator it(view); *it != nullptr; ++it) {
        if ((*it)->text(0) == QStringLiteral("Choose an output folder.")) {
            folder = *it;
        } else if ((*it)->text(0).endsWith(QStringLiteral("no master to calibrate them with."))) {
            masters = *it;
        }
    }
    REQUIRE(folder != nullptr);
    REQUIRE(masters != nullptr);
    view->setFocus();
    view->setCurrentItem(masters);
    QTest::keyClick(view, Qt::Key_Return);
    CHECK(window.page() == Page::calibration);
    // Check finds again as it opens.
    window.show_page(Page::check);
    folder = nullptr;
    for (QTreeWidgetItemIterator it(view); *it != nullptr; ++it) {
        if ((*it)->text(0) == QStringLiteral("Choose an output folder.")) {
            folder = *it;
        }
    }
    REQUIRE(folder != nullptr);
    view->setCurrentItem(folder);
    QTest::keyClick(view, Qt::Key_Return);
    CHECK(window.page() == Page::run);
    // The rail marks the pages with findings.
    const auto row = [&](const QString& name) {
        return window.rail()->findItems(name, Qt::MatchExactly).front();
    };
    CHECK_FALSE(row(QStringLiteral("Calibration"))->icon(0).isNull());
    CHECK(row(QStringLiteral("Calibration"))->toolTip(0).contains(QStringLiteral("no master")));
    INFO(window.findings_view()->topLevelItemCount());
    int problems = 0;
    for (const pre::Finding& finding : window.findings()) {
        problems += finding.severity == pre::Severity::problem ? 1 : 0;
        UNSCOPED_INFO(finding.form);
    }
    CHECK(row(QStringLiteral("Check"))->text(1) == QStringLiteral("%1 problem(s)").arg(problems));

    // A click on the problem line opens Check.
    window.show_page(Page::frames);
    QTest::mouseClick(window.problem_line(), Qt::LeftButton);
    CHECK(window.page() == Page::check);

    // Also one that is cut, which offers no Show All: Check shows it whole.
    auto* problem = window.problem_line();
    window.show_page(Page::frames);
    problem->setText(QStringLiteral("A problem with many words. ").repeated(60));
    QCoreApplication::processEvents();
    REQUIRE(problem->cut());
    CHECK(problem->show_all_rect().isEmpty());
    QTest::mouseClick(problem, Qt::LeftButton);
    CHECK(window.page() == Page::check);
    CHECK(problem->cursor().shape() == Qt::PointingHandCursor);

    // Every form of the plan's messages has the window's words. The engine's list is longer
    // than its forms: its last entry is empty.
    std::size_t forms = 0;
    for (const std::string_view form : pre::plan_message_forms()) {
        if (form.empty()) {
            continue;
        }
        ++forms;
        INFO(std::string(form));
        CHECK(pipeline::has_finding_text(form));
    }
    CHECK(pipeline::finding_text_count() == forms);
}

TEST_CASE("Integration, Frame Review and preprocessing weight the same candidates",
          "[app][preprocessing_window][frame_review]") {
    namespace review = starbench::app::review;
    TestSettings settings(QStringLiteral("candidate_weights"));
    SyntheticNights nights;
    nights.nights = 1;
    nights.filters = {"L"};
    nights.odd_lights = false;
    nights.dithered = GENERATE(true, false);
    nights.lights = nights.dithered ? 4 : 3;
    write_synthetic_nights(settings.directory / "night", nights);
    if (!nights.dithered) {
        // Give one frame fewer stars so the comparison exercises unequal weights.
        namespace test = starbench::app::test;
        auto field = test::nights_field();
        field.resize(25);
        test::SyntheticFrame sparse;
        sparse.width = test::nights_width;
        sparse.height = test::nights_height;
        sparse.object = "M 31";
        sparse.stars = &field;
        sparse.hot_pixels = test::nights_hot_pixels();
        test::write_synthetic_frame(settings.directory / "night" / "lights" / "M31_L_0_2.fits",
                                    sparse);
    }
    // A compact spot in one frame is detected but too sharp for the fitted list.
    const auto path = settings.directory / "night" / "lights" / "M31_L_0_0.fits";
    auto light = starbench::load_image(path);
    for (std::size_t y = 7; y <= 9; ++y) {
        for (std::size_t x = 7; x <= 9; ++x) {
            light.at(x, y) += 0.02F;
        }
    }
    light.at(8, 8) += 0.2F;
    starbench::save_image(light, path);
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    window.set_process_on(pre::ProcessId::cosmetic_correction, false);
    window.set_output_folder(text_of(settings.directory / "out"));
    auto run = window.arrangement().run;
    run.intermediates = pre::Intermediates::keep_all;
    window.set_run_settings(run);
    window.edit_settings([](pre::Settings& choices) {
        auto& integration = choices.of(pre::ProcessId::integration).all;
        integration.set_from_text("weights", "formula");
        integration.set_from_text("weight_formula", "stars");
        integration.set_from_text("weighted_copies", "true");
    });
    const auto& plan = window.plan();
    REQUIRE(plan.runnable());
    const auto done = pre::run_plan(plan);
    REQUIRE_FALSE(done.cancelled);
    starbench::RegistrationRecord record;
    std::map<std::filesystem::path, std::filesystem::path> copies;
    for (const auto& step : plan.steps) {
        if (!step.record.empty()) {
            record = starbench::read_registration_record(step.record);
        }
        if (step.kind == pre::StepKind::integration) {
            copies = step.weighted_copies;
        }
    }
    // Both standalone tools see the pixels that registration measured, before resampling.
    REQUIRE(record.frames.size() == nights.lights);
    std::vector<std::filesystem::path> inputs;
    std::vector<review::ReviewFrame> frames;
    std::vector<double> automatic;
    bool different = false;
    for (const auto& frame : record.frames) {
        inputs.push_back(frame.input);
        auto& row = frames.emplace_back();
        row.numbers = review::measure_frame(text_of(frame.input), false, 2);
        CHECK(frame.candidates == row.numbers->stars);
        different |= row.numbers->stars != frame.stars;
        REQUIRE(copies.contains(frame.output));
        const auto image = starbench::load_image(copies.at(frame.output));
        const auto weights = starbench::image_weights(image.metadata(), 1);
        REQUIRE(weights.size() == 1);
        automatic.push_back(weights.front());
    }
    REQUIRE(different);
    review::FrameModel model(frames);
    model.set_weight_formula(starbench::WeightFormula("stars"));
    model.find_best_weight();
    starbench::IntegrationOptions options;
    options.weighting = starbench::IntegrationWeighting::formula;
    options.weight_formula = "stars";
    options.reference_highest_weight = true;
    const auto standalone = starbench::integrate_frames(inputs, options);
    const double best = *std::max_element(automatic.begin(), automatic.end());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const double weight = standalone.report.frames.at(i).weight.at(0);
        CHECK(model.relative_weight(static_cast<int>(i)) == Catch::Approx(weight));
        CHECK(automatic[i] / best == Catch::Approx(weight));
    }
    if (!nights.dithered) {
        // With the same pointing the spots survive registration. Let standalone
        // Integration find them afresh on the actual inputs to the stack.
        std::vector<std::filesystem::path> registered;
        for (const auto& frame : record.frames) {
            registered.push_back(frame.output);
        }
        const auto aligned = starbench::integrate_frames(registered, options);
        REQUIRE(*std::min_element(automatic.begin(), automatic.end()) < best);
        for (std::size_t i = 0; i < registered.size(); ++i) {
            CHECK(automatic[i] / best == Catch::Approx(aligned.report.frames.at(i).weight.at(0)));
        }
    }
}

TEST_CASE("preprocessing window: a run makes stacks, with progress and a report",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_run"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    QStringList opened;
    QObject::connect(&window, &PipelineWindow::open_requested,
                     [&](const QStringList& files) { opened = files; });
    QString shown_folder;
    window.set_folder_opener([&](const QString& folder) { shown_folder = folder; });
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    const auto out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    REQUIRE(window.plan().runnable());

    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.run());
    CHECK(window.running());
    CHECK(window.page() == Page::run);
    CHECK_FALSE(window.progress()->isHidden());
    // The time the run has taken counts beside the progress.
    CHECK_FALSE(window.elapsed_label()->isHidden());
    CHECK(window.elapsed_label()->text() == PipelineWindow::run_time_text(0.0));
    CHECK_FALSE(window.cancel_button()->isHidden());
    CHECK(window.run_button()->isHidden());
    // The pages take no change while it runs.
    CHECK_FALSE(window.page_widget(Page::frames)->isEnabled());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(240)));
    CHECK_FALSE(window.running());
    CHECK(window.progress()->isHidden());
    CHECK(window.elapsed_label()->isHidden());
    // The run's whole time is in the message and the log, and a step that started or ended
    // well is no warning there.
    CHECK(window.run_seconds() > 0.0);
    CHECK(window.message_line()->text().contains(
        PipelineWindow::run_time_text(window.run_seconds())));
    {
        std::size_t started = 0;
        for (const auto& entry : log.entries()) {
            INFO(entry.text.toStdString());
            CHECK((entry.level == starbench::app::LogLevel::info));
            started +=
                entry.text.endsWith(QStringLiteral(": started")) ? std::size_t{1} : std::size_t{0};
        }
        CHECK(started == window.run_plan().steps.size());
    }
    CHECK(PipelineWindow::run_time_text(12.2) == QStringLiteral("12 s"));
    CHECK(PipelineWindow::run_time_text(185.0) == QStringLiteral("3 min 5 s"));
    CHECK(PipelineWindow::run_time_text(3725.0) == QStringLiteral("1 h 2 min 5 s"));
    CHECK_FALSE(window.run_cancelled());
    REQUIRE(window.reports().size() == window.run_plan().steps.size());
    for (std::size_t i = 0; i < window.reports().size(); ++i) {
        INFO(window.run_plan().steps[i].title << ": " << window.reports()[i].reason);
        CHECK(window.reports()[i].state == pre::StepState::done);
    }
    // The stack is written, and Open Results opens it.
    const QStringList results = window.results();
    REQUIRE(results.size() == 1);
    CHECK(QFileInfo::exists(results.front()));
    window.findChild<QPushButton*>(QStringLiteral("open_results"))->click();
    CHECK(opened == results);
    window.findChild<QPushButton*>(QStringLiteral("show_output_folder"))->click();
    CHECK(QDir::fromNativeSeparators(shown_folder) == text_of(out));

    // The steps under their processes, each done; a chosen step shows its report.
    QTreeWidget* steps = window.steps_view();
    REQUIRE(steps->topLevelItemCount() > 0);
    QTreeWidgetItem* first = steps->topLevelItem(0)->child(0);
    REQUIRE(first != nullptr);
    CHECK(first->text(2) == QStringLiteral("done"));
    steps->setCurrentItem(first);
    CHECK(window.step_report_view()->toPlainText().contains(QStringLiteral("State: done")));
    // The report of the run, in words.
    CHECK(window.report().contains(first->text(0)));
    // Every text of the run has the window's words.
    for (std::size_t i = 0; i < window.reports().size(); ++i) {
        const pre::Step& step = window.run_plan().steps[i];
        const pre::StepReport& report = window.reports()[i];
        INFO(step.title);
        CHECK(pipeline::engine_text_known(step.title));
        for (const std::string& note : step.notes) {
            INFO(note);
            CHECK(pipeline::engine_text_known(note));
        }
        for (const std::string& text : {report.summary, report.reason}) {
            if (!text.empty()) {
                INFO(text);
                CHECK(pipeline::engine_text_known(text));
            }
        }
        for (const std::string& detail : report.details) {
            INFO(detail);
            CHECK(pipeline::engine_text_known(detail));
        }
    }
    // Those of another rejection as well.
    CHECK(pipeline::engine_text_known(
        "Integrated 8 of 8 light(s) into M31_L.fits with sensor_noise_clipping, weights by noise. "
        "Sensor noise model: gain 0.25 e-/DN from the header (EGAIN), read noise 1.5 e-. "
        "Normalised locally. Noise 0.0012."));
    CHECK(pipeline::engine_text_known(
        "Drizzled 8 of 8 light(s) into M31_L.fits at 1.5 x, 300 x 200 px. Sensor noise model: gain "
        "0.5 e-/DN, read noise 3 e-."));
    CHECK(window.rail()->findItems(QStringLiteral("Run"), Qt::MatchExactly).front()->text(1) ==
          QStringLiteral("done"));
}

TEST_CASE("preprocessing window: a cancelled run stops and says so",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_cancel"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.run());
    window.cancel_button()->click();
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK(window.run_cancelled());
    CHECK_FALSE(window.running());
    CHECK(window.message_line()->text().startsWith(QStringLiteral("The run was cancelled")));
    // A step not reached is cancelled.
    CHECK(window.reports().back().state == pre::StepState::cancelled);

    // Closing the window while it runs asks; no keeps it running.
    REQUIRE(window.run());
    int asked = 0;
    window.set_close_question([&] {
        ++asked;
        return false;
    });
    window.show();
    CHECK_FALSE(window.close());
    CHECK(asked == 1);
    CHECK(window.running());
    window.cancel();
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
}

TEST_CASE("preprocessing window: the arrangement is saved, loaded and kept; version 1 is refused",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_arrangement"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    const auto file = settings.directory / "night.json";
    pre::Arrangement saved;
    {
        // The arrangement of the earlier window goes from the settings.
        settings.store.setValue(QStringLiteral("preprocessing/arrangement"), QStringLiteral("{}"));
        PipelineWindow window(pool, log, &settings.store);
        CHECK_FALSE(settings.store.contains(QStringLiteral("preprocessing/arrangement")));
        add_and_read(window, {text_of(settings.directory / "night")});
        window.set_output_folder(text_of(settings.directory / "out"));
        window.set_preset(pre::Preset::quick);
        for (const pre::Group& group : window.plan().groups) {
            if (group.kind == pre::FrameKind::light) {
                window.name_target(group.key, QStringLiteral("Andromeda"));
            }
        }
        CHECK(window.plan().targets.front().name == "Andromeda");
        QString problem;
        REQUIRE(window.save_arrangement(text_of(file), &problem));
        CHECK(problem.isEmpty());
        saved = window.arrangement();
    }
    {
        // Kept in the settings: the next window has it.
        PipelineWindow window(pool, log, &settings.store);
        CHECK(window.arrangement() == saved);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.frames().size() == saved.frames.size());
    }
    {
        // Loaded into a window without settings.
        PipelineWindow window(pool, log);
        CHECK(window.arrangement().frames.empty());
        REQUIRE(window.load_arrangement(text_of(file)));
        CHECK(window.arrangement() == saved);
        CHECK(window.preset_box()->currentText() == QStringLiteral("Quick"));
        CHECK(QDir::fromNativeSeparators(window.output_folder()) ==
              text_of(settings.directory / "out"));

        // An arrangement of the earlier window is refused with the engine's reason; the window
        // keeps what it has.
        const auto old = settings.directory / "old.json";
        write_first_version(old);
        QString problem;
        CHECK_FALSE(window.load_arrangement(text_of(old), &problem));
        CHECK(problem.contains(QStringLiteral("version 1")));
        CHECK(problem.contains(QStringLiteral("not read")));
        CHECK(window.message_line()->text() == problem);
        CHECK(window.arrangement() == saved);
        // Something that is no arrangement.
        const auto other = settings.directory / "other.json";
        starbench::test::write_file(other, R"({"format": "something"})");
        CHECK_FALSE(window.load_arrangement(text_of(other), &problem));
        CHECK(problem.contains(QStringLiteral("starbench-preprocessing")));
    }
}

TEST_CASE("preprocessing window: process icons keep and set the settings of a page",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_icons"));
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    // The pages whose commands keep icons have Keep as Icon; Masters has none.
    CHECK(window.keep_button(pre::ProcessId::integration) != nullptr);
    CHECK(window.keep_button(pre::ProcessId::calibration) != nullptr);
    CHECK(window.keep_button(pre::ProcessId::masters) == nullptr);
    CHECK(window.keep_button(pre::ProcessId::frame_review) == nullptr);

    // The icon of Integration has the settings shown.
    window.edit_settings([](pre::Settings& all) {
        all.of(pre::ProcessId::integration)
            .all.set("rejection", std::string("percentile_clipping"));
    });
    const std::optional<starbench::app::ProcessIcon> icon =
        window.icon(pre::ProcessId::integration);
    REQUIRE(icon.has_value());
    REQUIRE(icon->command != nullptr);
    CHECK(icon->command->identifier == "integration");
    CHECK(icon->parameters.choice("rejection") == "percentile_clipping");
    QSignalSpy kept(&window, &PipelineWindow::keep_as_icon_requested);
    window.keep_button(pre::ProcessId::integration)->click();
    CHECK(kept.count() == 1);

    // An icon taken sets the settings shown, on its page.
    starbench::app::ProcessIcon other = *icon;
    other.parameters.set("rejection", std::string("winsorised_sigma_clipping"));
    other.name = QStringLiteral("Integration of nights");
    window.show_page(Page::frames);
    QString problem;
    REQUIRE(window.take_icon(other, &problem));
    CHECK(window.page() == Page::integration);
    CHECK(window.arrangement().settings.of(pre::ProcessId::integration).all.choice("rejection") ==
          "winsorised_sigma_clipping");
    // An icon of an image process sets nothing.
    starbench::app::ProcessIcon crop{&starbench::app::test::process("crop"),
                                     starbench::app::test::process("crop").default_parameters(),
                                     QStringLiteral("Trim"), std::nullopt};
    CHECK_FALSE(window.take_icon(crop, &problem));
    CHECK(problem.contains(QStringLiteral("Preprocessing")));
}

TEST_CASE("preprocessing window: German, narrow and wide, and the keyboard",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_language"));
    write_night(settings.directory / "night", {"L", "R"});
    QThreadPool pool;
    Log log;

    // Narrow and wide: no text of a button or label is cut, on any page.
    {
        PipelineWindow window(pool, log, &settings.store);
        window.show();
        add_and_read(window, {text_of(settings.directory / "night")});
        // The least size fits a screen of 1366 x 768, as the design asks.
        CHECK(window.minimumSizeHint().width() <= 1366);
        CHECK(window.minimumSizeHint().height() <= 768);
        for (const QSize size : {window.minimumSizeHint(), QSize(1800, 1000)}) {
            window.resize(size);
            for (int page = 0; page <= static_cast<int>(Page::run); ++page) {
                window.show_page(static_cast<Page>(page));
                QCoreApplication::processEvents();
                INFO(size.width() << " x " << size.height() << ", page " << page);
                CHECK(cut_texts(window).isEmpty());
                // Every control of the page is reached by the keyboard.
                for (QWidget* control :
                     window.page_widget(static_cast<Page>(page))->findChildren<QWidget*>()) {
                    if (!control->isVisible() ||
                        !(control->inherits("QAbstractButton") || control->inherits("QComboBox") ||
                          control->inherits("QLineEdit") || control->inherits("QAbstractSpinBox") ||
                          control->inherits("QTreeWidget"))) {
                        continue;
                    }
                    INFO(control->objectName().toStdString());
                    CHECK((control->focusPolicy() & Qt::TabFocus) != 0);
                }
            }
        }
        // The rail is gone through with the arrow keys.
        window.show_page(Page::frames);
        window.rail()->setFocus();
        for (int i = 0; i < 5 && window.page() != Page::masters; ++i) {
            QTest::keyClick(window.rail(), Qt::Key_Down);
        }
        CHECK(window.page() == Page::masters);
        CHECK((window.rail()->focusPolicy() & Qt::TabFocus) != 0);
    }

    // In German: the window's words, the engine's declarations and the findings.
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    {
        PipelineWindow window(pool, log, &settings.store);
        window.show();
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.windowTitle() == QStringLiteral("Vorverarbeitung"));
        CHECK(window.run_button()->text() != QStringLiteral("Run"));
        CHECK(pipeline::process_name(pre::ProcessId::masters) != QStringLiteral("Masters"));
        CHECK(pipeline::process_name(pre::ProcessId::local_normalisation) !=
              QStringLiteral("Local Normalisation"));
        CHECK(window.preset_box()->itemText(1) != QStringLiteral("Balanced"));
        // The findings in German.
        window.set_output_folder(QString());
        bool translated = false;
        for (const pre::Finding& finding : window.findings()) {
            if (finding.form == "Choose an output folder.") {
                translated =
                    pipeline::finding_text(finding) != QStringLiteral("Choose an output folder.");
            }
        }
        CHECK(translated);
        // The refusal of the earlier format, in German.
        const auto old = settings.directory / "old.json";
        write_first_version(old);
        QString problem;
        CHECK_FALSE(window.load_arrangement(text_of(old), &problem));
        CHECK_FALSE(problem.contains(QStringLiteral("which the earlier Preprocessing window")));
        // Narrow in German too.
        // The least size fits a screen of 1366 x 768 with the German texts too.
        CHECK(window.minimumSizeHint().width() <= 1366);
        CHECK(window.minimumSizeHint().height() <= 768);
        window.resize(window.minimumSizeHint());
        for (int page = 0; page <= static_cast<int>(Page::run); ++page) {
            window.show_page(static_cast<Page>(page));
            QCoreApplication::processEvents();
            INFO("German, page " << page);
            CHECK(cut_texts(window).isEmpty());
        }
    }
    QCoreApplication::removeTranslator(&german);
}

TEST_CASE("preprocessing window: File › Preprocessing opens it, and Calibration hands frames to it",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_main"));
    write_night(settings.directory / "night");
    starbench::app::MainWindow main(*QThreadPool::globalInstance(), settings.settings);
    auto* action = main.findChild<QAction*>(QStringLiteral("preprocessing_action"));
    REQUIRE(action != nullptr);
    action->trigger();
    PipelineWindow* window = main.preprocessing_window();
    REQUIRE(window != nullptr);
    CHECK(main.open_preprocessing_window() == window);

    // Open in Preprocessing of Calibration: the group's lights as lights, and the masters it
    // calibrates with as finished masters of their kinds.
    QStringList lights;
    std::map<QString, QString> masters;
    for (const std::string& file : pre::frame_files(settings.directory / "night")) {
        const QString path = QString::fromStdString(file);
        if (path.contains(QStringLiteral("/lights/"))) {
            lights << path;
        }
        for (const char* kind : {"bias", "dark", "flat"}) {
            if (path.contains(QStringLiteral("/%1").arg(QLatin1String(kind))) &&
                masters.count(QLatin1String(kind)) == 0) {
                masters[QLatin1String(kind)] = path;
            }
        }
    }
    REQUIRE(lights.size() == 4);
    REQUIRE(masters.size() == 3);
    starbench::app::CalibrationWindow* calibration = main.open_calibration_window();
    REQUIRE(calibration != nullptr);
    QSignalSpy read(window, &PipelineWindow::reading_finished);
    emit calibration->preprocessing_requested(lights, masters);
    REQUIRE(wait_until([&] { return read.count() > 0 && !window->reading(); }));
    REQUIRE(window->arrangement().frames.size() == 7);
    for (const pre::ArrangedFrame& frame : window->arrangement().frames) {
        INFO(frame.path);
        const QString path = QString::fromStdString(frame.path);
        if (lights.contains(path)) {
            CHECK(frame.kind == pre::FrameKind::light);
            CHECK_FALSE(frame.master.has_value());
            continue;
        }
        const auto master = std::find_if(masters.begin(), masters.end(),
                                         [&](const auto& each) { return each.second == path; });
        REQUIRE(master != masters.end());
        const std::map<QString, pre::FrameKind> kinds{
            {QStringLiteral("bias"), pre::FrameKind::bias},
            {QStringLiteral("dark"), pre::FrameKind::dark},
            {QStringLiteral("flat"), pre::FrameKind::flat}};
        CHECK(frame.kind == kinds.at(master->first));
        CHECK(frame.master == std::optional<bool>(true));
    }
    for (const pre::Frame& frame : window->frames()) {
        if (frame.master_choice == std::optional<bool>(true)) {
            INFO(frame.path);
            CHECK(frame.master());
        }
    }
}

TEST_CASE("preprocessing window: a cancelled run is resumed, and steps are taken from it",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_resume"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    const auto out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    QSignalSpy finished(&window, &PipelineWindow::run_finished);

    // Nothing to go on with before a run.
    window.show_page(Page::run);
    CHECK_FALSE(window.can_resume());
    CHECK_FALSE(window.resume_button()->isEnabled());
    CHECK_FALSE(window.resume());

    // Cancel at engine dispatch, after preparation, so the engine owns a run to resume.
    window.set_device_source([&] {
        window.cancel();
        return starbench::app::IntegrationDevice{};
    });
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window.run_cancelled());
    CHECK(window.can_resume());
    CHECK(window.resume_button()->isEnabled());
    CHECK(window.findChild<starbench::app::SteadyText*>(QStringLiteral("run_summary"))
              ->text()
              .contains(QStringLiteral("Resume goes on with it")));
    CHECK(window.arrangement().run.existing == starbench::ExistingResults::fail);

    window.set_device_source({});
    // Resume: Existing results becomes Skip and the run goes on to its end.
    window.resume_button()->click();
    CHECK(window.running());
    CHECK(window.arrangement().run.existing == starbench::ExistingResults::skip);
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(240)));
    CHECK_FALSE(window.run_cancelled());
    for (std::size_t i = 0; i < window.reports().size(); ++i) {
        INFO(window.run_plan().steps[i].title << ": " << window.reports()[i].reason);
        CHECK(window.reports()[i].state == pre::StepState::done);
    }
    CHECK_FALSE(window.can_resume());
    CHECK_FALSE(window.resume_button()->isEnabled());

    // The check says that every step is taken from the earlier run: the record's note.
    window.show_page(Page::check);
    REQUIRE(wait_until([&] {
        for (QTreeWidgetItemIterator it(window.findings_view()); *it != nullptr; ++it) {
            if ((*it)->text(0).endsWith(QStringLiteral(
                    "steps are taken from an earlier run: their settings are unchanged, "
                    "and their frames by path, size and time of change."))) {
                return true;
            }
        }
        return false;
    }));
    // The check says the free room of the drive.
    CHECK(window.findChild<QLabel*>(QStringLiteral("room"))
              ->text()
              .contains(QStringLiteral("are free there")));

    // A run again: every step is taken from the earlier run, with its time.
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 3; }, std::chrono::seconds(240)));
    QTreeWidget* steps = window.steps_view();
    QTreeWidgetItem* first = steps->topLevelItem(0)->child(0);
    REQUIRE(first != nullptr);
    for (std::size_t i = 0; i < window.reports().size(); ++i) {
        const pre::StepReport& report = window.reports()[i];
        INFO(window.run_plan().steps[i].title);
        REQUIRE_FALSE(report.earlier.empty());
        for (const std::string& text : {report.summary, report.reason}) {
            if (!text.empty()) {
                INFO(text);
                CHECK(pipeline::engine_text_known(text));
            }
        }
        for (const std::string& detail : report.details) {
            INFO(detail);
            CHECK(pipeline::engine_text_known(detail));
        }
    }
    const QString taken = QStringLiteral("taken from the run of %1")
                              .arg(pipeline::earlier_time_text(window.reports().front().earlier));
    CHECK(first->text(2) == taken);
    steps->setCurrentItem(first);
    CHECK(window.step_report_view()->toPlainText().contains(QStringLiteral("State: ") + taken));
    CHECK(window.report().contains(taken));
    // The time is the earlier run's, in local time, to the minute.
    CHECK(pipeline::earlier_time_text("2026-12-15T21:04:11Z") ==
          QDateTime::fromString(QStringLiteral("2026-12-15T21:04:00Z"), Qt::ISODate)
              .toLocalTime()
              .toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    CHECK(pipeline::earlier_time_text("no time") == QStringLiteral("no time"));
}

TEST_CASE("preprocessing window: the output folder of a run opens as its arrangement, and its "
          "reference can be kept",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_run_folder"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    const auto out = settings.directory / "out";
    pre::Arrangement ran;
    {
        PipelineWindow window(pool, log, &settings.store);
        add_and_read(window, {text_of(settings.directory / "night")});
        keep_short(window);
        window.set_output_folder(text_of(out));
        QSignalSpy finished(&window, &PipelineWindow::run_finished);
        REQUIRE(window.run());
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(240)));
        ran = window.arrangement();
    }
    PipelineWindow window(pool, log);
    // A folder that holds no run is refused with the engine's reason.
    QString problem;
    CHECK_FALSE(window.open_run_folder(text_of(settings.directory / "night"), &problem));
    CHECK(problem.contains(QStringLiteral("holds no record or arrangement of a run")));
    // Loading the arrangement a run wrote beside its record opens the run: its folder, Skip.
    REQUIRE(window.load_arrangement(text_of(out / "logs" / "arrangement.json"), &problem));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.arrangement().frames == ran.frames);
    CHECK(QDir::fromNativeSeparators(window.output_folder()) == text_of(out));
    CHECK(window.arrangement().run.existing == starbench::ExistingResults::skip);
    CHECK(window.message_line()->text().contains(QStringLiteral("Run goes on with it")));
    CHECK_FALSE(window.can_resume());

    // The reference of the earlier run, offered by a double-click on the reference of the
    // target, is one of the lights as added; choosing it keeps it in the arrangement.
    window.show();
    QSignalSpy inspected(&window, &PipelineWindow::inspection_finished);
    window.show_page(Page::star_alignment);
    REQUIRE(wait_until([&] { return !inspected.isEmpty(); }));
    QTreeWidget* targets = window.scope_view(pre::ProcessId::star_alignment);
    REQUIRE(targets->topLevelItemCount() == 1);
    QTreeWidgetItem* target = targets->topLevelItem(0);
    CHECK(target->text(2) == QStringLiteral("Automatic"));
    QStringList offered;
    QTimer::singleShot(0, &window, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            return;
        }
        for (QAction* action : menu->actions()) {
            offered << action->text();
            if (action->text().startsWith(QStringLiteral("As in the Earlier Run: "))) {
                action->trigger();
            }
        }
        menu->close();
    });
    emit targets->itemDoubleClicked(target, 2);
    REQUIRE_FALSE(offered.isEmpty());
    CHECK(offered.front() == QStringLiteral("Automatic"));
    CHECK(offered.filter(QStringLiteral("As in the Earlier Run: ")).size() == 1);
    REQUIRE(window.plan().targets.size() == 1);
    const std::string key = window.plan().targets.front().key;
    REQUIRE(window.arrangement().references.count(key) == 1);
    const std::string reference = window.arrangement().references.at(key);
    bool among = false;
    for (const pre::ArrangedFrame& frame : window.arrangement().frames) {
        among = among || frame.path == reference;
    }
    CHECK(among);
    CHECK(window.scope_view(pre::ProcessId::star_alignment)->topLevelItem(0)->text(2) ==
          QFileInfo(QString::fromStdString(reference)).fileName());
}

TEST_CASE("preprocessing window: how frames are recognised is switched in the Fine tuning",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_recognition"));
    namespace test = starbench::app::test;
    // A flat without IMAGETYP or FILTER, in folders that say both; a light whose header and
    // path name different filters.
    test::SyntheticFrame flat;
    flat.image_type.clear();
    const auto flat_path = settings.directory / "frames" / "flats" / "FILTER_Ha" / "a.fits";
    test::write_synthetic_frame(flat_path, flat);
    test::SyntheticFrame light;
    light.filter = "L";
    const auto light_path = settings.directory / "frames" / "lights" / "FILTER_R" / "b.fits";
    test::write_synthetic_frame(light_path, light);
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    add_and_read(window, {text_of(settings.directory / "frames")});
    REQUIRE(window.frames().size() == 2);
    const auto frame_of = [&](const std::filesystem::path& path) -> const pre::Frame& {
        for (const pre::Frame& frame : window.frames()) {
            if (std::filesystem::path(frame.path).filename() == path.filename()) {
                return frame;
            }
        }
        FAIL("no such frame");
        return window.frames().front();
    };
    const auto tooltip_of = [&](const std::filesystem::path& path) {
        for (QTreeWidgetItemIterator it(window.frames_view()); *it != nullptr; ++it) {
            if ((*it)->text(0) == QString::fromStdString(path.filename().string())) {
                return (*it)->toolTip(0);
            }
        }
        return QString();
    };
    const auto switch_box = [&](const char* name) {
        auto* box = window.recognition_panel()->findChild<QCheckBox*>(QLatin1String(name));
        REQUIRE(box != nullptr);
        return box;
    };
    const auto click = [&](const char* name) {
        QSignalSpy read(&window, &PipelineWindow::reading_finished);
        switch_box(name)->click();
        REQUIRE(wait_until([&] { return read.count() > 0 && !window.reading(); }));
    };

    // Fine tuning is folded at first, says what holds in it, and stays open once opened.
    auto* fine_tuning =
        window.findChild<starbench::app::SectionTitle*>(QStringLiteral("fine_tuning"));
    REQUIRE(fine_tuning != nullptr);
    CHECK_FALSE(fine_tuning->open());
    CHECK(window.recognition_panel()->isHidden());
    CHECK_FALSE(fine_tuning->summary().isEmpty());
    fine_tuning->click();
    CHECK(fine_tuning->open());
    CHECK_FALSE(window.recognition_panel()->isHidden());
    CHECK(settings.store.value(QStringLiteral("preprocessing/frames_fine_tuning_open")).toBool());

    // At first: the kind and the filter from the folders; the header's filter where both say.
    CHECK(switch_box("kind_from_path")->isChecked());
    CHECK(switch_box("path_values")->isChecked());
    CHECK_FALSE(switch_box("path_before_header")->isChecked());
    CHECK(switch_box("xisf_properties")->isChecked());
    CHECK(frame_of(flat_path).kind() == pre::FrameKind::flat);
    REQUIRE(frame_of(flat_path).facts.has_value());
    CHECK(frame_of(flat_path).facts->filter.value == std::optional<std::string>("Ha"));
    CHECK(tooltip_of(flat_path).contains(QStringLiteral("Flat, from a folder name")));
    CHECK(tooltip_of(flat_path).contains(QStringLiteral("Filter Ha, from a folder name")));
    CHECK(frame_of(light_path).facts->filter.value == std::optional<std::string>("L"));
    CHECK(tooltip_of(light_path).contains(QStringLiteral("Light, from IMAGETYP")));
    CHECK(tooltip_of(light_path)
              .contains(
                  QStringLiteral("FILTER: the header says L, the path R; the header's is taken.")));

    // The path's values before the header's.
    click("path_before_header");
    CHECK(window.arrangement().recognition.path_before_header);
    CHECK(frame_of(light_path).facts->filter.value == std::optional<std::string>("R"));
    CHECK(tooltip_of(light_path).contains(QStringLiteral("the path's is taken")));
    // No values from the path: the flat has no filter, and the path cannot come first.
    click("path_values");
    CHECK_FALSE(window.arrangement().recognition.path_values);
    CHECK_FALSE(frame_of(flat_path).facts->filter.has_value());
    CHECK_FALSE(switch_box("path_before_header")->isEnabled());
    // No kinds from the names: the flat's kind is unknown.
    click("kind_from_path");
    CHECK_FALSE(window.arrangement().recognition.kind_from_path);
    CHECK_FALSE(frame_of(flat_path).kind().has_value());
    CHECK(fine_tuning->summary().contains(QStringLiteral("kinds from the header")));
    // The arrangement keeps them.
    const pre::Arrangement read =
        pre::parse_arrangement(pre::arrangement_json(window.arrangement()));
    CHECK_FALSE(read.recognition.kind_from_path);
    CHECK_FALSE(read.recognition.path_values);
}

TEST_CASE("preprocessing window: exposures together within take a share, seconds or any",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_exposures"));
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    QComboBox* box = window.exposures_box();
    REQUIRE(box->isEditable());
    // At first 1 %.
    CHECK(box->currentText() == QStringLiteral("1 %"));
    const auto type = [&](const QString& text) {
        box->lineEdit()->setText(text);
        emit box->lineEdit()->editingFinished();
    };
    const auto tolerance = [&] {
        return pre::tolerance_text(window.arrangement().grouping.stack_exposure);
    };
    type(QStringLiteral("2 s"));
    CHECK(tolerance() == "2s");
    CHECK(box->currentText() == QStringLiteral("2 s"));
    type(QStringLiteral("2,5 %"));
    CHECK(tolerance() == "2.5%");
    CHECK(box->currentText() == QStringLiteral("2.5 %"));
    type(QStringLiteral("0.5s"));
    CHECK(tolerance() == "0.5s");
    // Text that is none of them is refused, and the field shows what holds.
    type(QStringLiteral("soon"));
    CHECK(tolerance() == "0.5s");
    CHECK(window.message_line()->text().contains(QStringLiteral("\"soon\"")));
    CHECK(box->currentText() == QStringLiteral("0.5 s"));
    // Chosen from the list.
    const int any = box->findText(QStringLiteral("any"));
    REQUIRE(any >= 0);
    box->setCurrentIndex(any);
    emit box->activated(any);
    CHECK(tolerance() == "any");
    // As the user's language names it, and in either case.
    CHECK(pipeline::exposure_tolerance_from_text(QStringLiteral("ANY"))->kind ==
          pre::Tolerance::Kind::any);
    CHECK_FALSE(pipeline::exposure_tolerance_from_text(QStringLiteral("5")).has_value());
}

TEST_CASE("preprocessing window: frames come from the engine's listing, with its reasons",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_listing"));
    std::filesystem::create_directories(settings.directory / "empty");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "empty"),
                          text_of(settings.directory / "missing.fits")});
    CHECK(window.frames().empty());
    const QString message = window.message_line()->text();
    CHECK(message.contains(
        QStringLiteral("the folder holds no FITS, XISF, TIFF or camera raw file")));
    CHECK(message.contains(QStringLiteral("there is no such file or folder")));
    for (const std::string text :
         {"/a: there is no such file or folder", "/a: the folder cannot be read: denied",
          "/a: the folder holds no FITS, XISF, TIFF or camera raw file",
          "The folder /a holds no record or arrangement of a run (logs/journal.json, "
          "logs/arrangement.json).",
          "Another run of preprocessing writes into /a: wait until it has ended, or choose another "
          "output folder.",
          "No file can be written in /a.", "it was written by version 0.1.0 of the program",
          "it is of another format version",
          "Its intermediate files were removed after the earlier run; no step of this run "
          "needs them."}) {
        INFO(text);
        CHECK(pipeline::engine_text_known(text));
    }
    // Every reason the record of a run is not trusted for.
    for (const std::string_view form : pre::journal_reason_forms()) {
        std::string text(form);
        if (const std::size_t value = text.find("{1}"); value != std::string::npos) {
            text.replace(value, 3, "integration|m31|L|60");
        }
        INFO(text);
        CHECK(pipeline::engine_text_known(text));
    }
}

TEST_CASE("preprocessing window: Undo Review gives back the frames it removed and keeps every "
          "change made after it",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_undo_review"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    const std::vector<pre::ArrangedFrame> before = window.arrangement().frames;
    QStringList lights;
    for (const pre::Frame& frame : window.frames()) {
        if (frame.kind() == pre::FrameKind::light) {
            lights << QString::fromStdString(frame.path);
        }
    }
    REQUIRE(lights.size() == 4);
    auto* review = window.frames_review_buttons();
    REQUIRE(review != nullptr);
    CHECK(review->take_marks({lights[1], lights[2]}) == 2);
    CHECK(window.arrangement().frames.size() == before.size() - 2);
    // Changes after the review: a kind, the output folder and a setting.
    window.set_kind({lights[0]}, pre::FrameKind::flat);
    window.set_output_folder(text_of(settings.directory / "out"));
    window.set_process_on(pre::ProcessId::plate_solve, true);
    REQUIRE(review->can_undo());
    QSignalSpy read(&window, &PipelineWindow::reading_finished);
    REQUIRE(review->undo());
    REQUIRE(wait_until([&] { return !window.reading(); }));
    // The frames back at their places, each as it was; the changes after the review kept.
    REQUIRE(window.arrangement().frames.size() == before.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        CHECK(window.arrangement().frames[i].path == before[i].path);
        CHECK(window.frames()[i].path == before[i].path);
    }
    for (const pre::ArrangedFrame& frame : window.arrangement().frames) {
        INFO(frame.path);
        CHECK(frame.kind == (QString::fromStdString(frame.path) == lights[0]
                                 ? std::optional(pre::FrameKind::flat)
                                 : std::optional<pre::FrameKind>()));
    }
    CHECK(QDir::fromNativeSeparators(window.output_folder()) ==
          text_of(settings.directory / "out"));
    CHECK(window.arrangement().settings.of(pre::ProcessId::plate_solve).on);
    for (const pre::Frame& frame : window.frames()) {
        INFO(frame.path);
        CHECK(frame.facts.has_value());
    }
}

TEST_CASE("preprocessing window: files listed while the recognition changes are added and read "
          "with the new options",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_listing_in_flight"));
    namespace test = starbench::app::test;
    test::SyntheticFrame light;
    light.filter = "L";
    test::write_synthetic_frame(settings.directory / "frames" / "lights" / "FILTER_R" / "b.fits",
                                light);
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    QSignalSpy read(&window, &PipelineWindow::reading_finished);
    window.add_files({text_of(settings.directory / "frames")});
    // Before the listing has come back: the path's values first.
    auto* box =
        window.recognition_panel()->findChild<QCheckBox*>(QStringLiteral("path_before_header"));
    REQUIRE(box != nullptr);
    box->click();
    REQUIRE(window.arrangement().recognition.path_before_header);
    REQUIRE(wait_until([&] { return read.count() > 0 && !window.reading(); }));
    REQUIRE(window.frames().size() == 1);
    REQUIRE(window.frames().front().facts.has_value());
    CHECK(window.frames().front().facts->filter.value == std::optional<std::string>("R"));
}

TEST_CASE("preprocessing window: Resume goes by the state of the latest run in its record",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_latest_run"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    const auto out = settings.directory / "out";
    // A relative output folder is made absolute as the run takes it.
    const QString working = QDir::currentPath();
    QDir::setCurrent(text_of(settings.directory));
    window.set_output_folder(QStringLiteral("out/"));
    QDir::setCurrent(working);
    CHECK(QDir::fromNativeSeparators(window.output_folder()) == text_of(out));
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(240)));
    window.show_page(Page::check);
    window.show_page(Page::run);
    CHECK_FALSE(window.can_resume());
    // The record says that its latest run is still running, as after a crash in its last step
    // whose steps are all recorded done: Resume offers to go on.
    const auto journal = pre::journal_path(out);
    QFile file(text_of(journal));
    REQUIRE(file.open(QIODevice::ReadOnly));
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QJsonObject latest = root.value(QStringLiteral("run")).toObject();
    REQUIRE(latest.value(QStringLiteral("state")).toString() == QStringLiteral("done"));
    latest.insert(QStringLiteral("state"), QStringLiteral("running"));
    root.insert(QStringLiteral("run"), latest);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(root).toJson());
    file.close();
    REQUIRE(pre::read_journal(out).trust == pre::JournalTrust::trusted);
    window.show_page(Page::check);
    window.show_page(Page::run);
    // Inspecting the file system returns to the event loop before updating the controls.
    CHECK_FALSE(window.can_resume());
    // A reply already queued for the old folder must not enable Resume for a new one.
    pool.waitForDone();
    window.set_output_folder(text_of(settings.directory / "another"));
    QCoreApplication::processEvents();
    CHECK_FALSE(window.can_resume());
    window.set_output_folder(text_of(out));
    REQUIRE(wait_until([&] { return window.can_resume(); }));
    CHECK(window.resume_button()->isEnabled());
}

TEST_CASE("preprocessing window: Check follows a change of output folder without leaving the page",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_check_folder"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    const auto first = settings.directory / "first";
    const auto second = settings.directory / "second";
    std::filesystem::create_directories(second);
    pre::detail::FolderLock lock;
    REQUIRE(lock.take(second));
    window.set_output_folder(text_of(first));
    window.show_page(Page::check);
    const auto locked = [&] {
        return std::ranges::any_of(window.findings(), [](const auto& finding) {
            return finding.form.starts_with("Another run of preprocessing writes into");
        });
    };
    window.set_output_folder(text_of(second));
    REQUIRE(wait_until(locked));
    CHECK(window.page() == Page::check);
    window.set_output_folder(text_of(first));
    auto* room = window.findChild<QLabel*>(QStringLiteral("room"));
    REQUIRE(room);
    REQUIRE(wait_until([&] { return room->text().contains(QStringLiteral("are free there")); }));
    CHECK_FALSE(locked());
}

TEST_CASE("preprocessing window: frames are compared by content where the run says so",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_compare_content"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    window.show_page(Page::run);
    auto* compare = window.findChild<QCheckBox*>(QStringLiteral("compare_content"));
    REQUIRE(compare != nullptr);
    CHECK_FALSE(compare->isChecked());
    compare->click();
    CHECK(window.arrangement().run.compare_content);
    // The run waits for the content of the frames, read in the background, and starts then.
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    window.run();
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(240)));
    CHECK_FALSE(window.run_cancelled());
    for (const pre::StepReport& report : window.reports()) {
        CHECK(report.state == pre::StepState::done);
    }
    // Skip: the check says the frames were compared by their content.
    window.show_page(Page::run);
    auto* existing = window.findChild<QComboBox*>(QStringLiteral("existing_results"));
    REQUIRE(existing != nullptr);
    const int skip = existing->findData(static_cast<int>(starbench::ExistingResults::skip));
    existing->setCurrentIndex(skip);
    emit existing->activated(skip);
    window.show_page(Page::check);
    REQUIRE(wait_until([&] {
        for (QTreeWidgetItemIterator it(window.findings_view()); *it != nullptr; ++it) {
            if ((*it)->text(0).endsWith(QStringLiteral("and their frames by their content."))) {
                return true;
            }
        }
        return false;
    }));
    // The window's own lock is gone with its run; another holder of the folder is a problem.
    starbench::preprocessing::detail::FolderLock lock;
    REQUIRE(lock.take(settings.directory / "out"));
    window.check_system();
    REQUIRE(wait_until([&] {
        return std::ranges::any_of(window.findings(), [](const auto& finding) {
            return finding.form == "Another run of preprocessing writes into {1}: wait until "
                                   "it has ended, or choose another output folder.";
        });
    }));
    CHECK_FALSE(window.run());
}

TEST_CASE("preprocessing window: a run asked for while the content of the frames is read belongs "
          "to its arrangement, and a change, another arrangement or Cancel withdraws it",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_compare_withdrawn"));
    write_night(settings.directory / "a");
    write_night(settings.directory / "b");
    write_night(settings.directory / "c");
    // One worker, which the test holds while it asks for a run, so that the content of the frames
    // is read only once it lets go.
    QSemaphore holding;
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    const auto hold = [&] {
        // A previous inspection may still be reading the files whose times we will change.
        pool.waitForDone();
        pool.start([&holding] { holding.acquire(); });
    };
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    // Let the worker leave even when an assertion stops the test before read_through.
    QSemaphoreReleaser on_exit(holding);
    window.show();
    add_and_read(window, {text_of(settings.directory / "a")});
    keep_short(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    window.show_page(Page::run);
    auto* compare = window.findChild<QCheckBox*>(QStringLiteral("compare_content"));
    REQUIRE(compare != nullptr);
    hold();
    compare->click();
    REQUIRE(window.arrangement().run.compare_content);
    auto* cancel = window.findChild<QPushButton*>(QStringLiteral("cancel"));
    REQUIRE(cancel != nullptr);
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    // Waits until the content read in the background is in, and its answer has come.
    const auto read_through = [&] {
        holding.release();
        pool.waitForDone();
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
    };
    // Frames read with Compare frames by content are read whole: a change of their time makes
    // their content unread again.
    const auto touch = [&](const char* folder) {
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(settings.directory / folder)) {
            if (entry.is_regular_file()) {
                std::filesystem::last_write_time(entry.path(),
                                                 entry.last_write_time() + std::chrono::seconds(2));
            }
        }
    };
    const auto withdrawn = [&](const QString& message) {
        CHECK_FALSE(window.run_waiting());
        CHECK_FALSE(cancel->isVisible());
        CHECK(window.message_line()->text().contains(message));
        read_through();
        CHECK_FALSE(window.running());
        CHECK(finished.isEmpty());
        CHECK_FALSE(std::filesystem::exists(settings.directory / "out" / "logs"));
    };

    // Cancel withdraws it; it shows while the run waits.
    CHECK_FALSE(window.run());
    REQUIRE(window.run_waiting());
    CHECK(cancel->isVisible());
    QTest::mouseClick(cancel, Qt::LeftButton);
    withdrawn(QStringLiteral("The run asked for is withdrawn; the content of the frames is still "
                             "read for the next one."));

    // Another output folder: the run asked for into the first is withdrawn.
    add_and_read(window, {text_of(settings.directory / "b")});
    hold();
    touch("b");
    CHECK_FALSE(window.run());
    REQUIRE(window.run_waiting());
    window.set_output_folder(text_of(settings.directory / "elsewhere"));
    withdrawn(QStringLiteral("The run asked for is withdrawn: the arrangement changed"));

    // Another arrangement loaded, of Replace: it needs its own Run.
    add_and_read(window, {text_of(settings.directory / "c")});
    pre::Arrangement other = window.arrangement();
    other.run.existing = starbench::ExistingResults::replace;
    other.output_folder = (settings.directory / "replaced").generic_string();
    const auto file = settings.directory / "other.json";
    {
        QFile out(text_of(file));
        REQUIRE(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        out.write(QByteArray::fromStdString(pre::arrangement_json(other)));
    }
    window.set_output_folder(text_of(settings.directory / "out"));
    hold();
    touch("c");
    CHECK_FALSE(window.run());
    REQUIRE(window.run_waiting());
    REQUIRE(window.load_arrangement(text_of(file)));
    withdrawn(QStringLiteral("Loaded the arrangement other.json. The run asked for before it is "
                             "withdrawn; Run starts a run of it."));
    CHECK_FALSE(std::filesystem::exists(settings.directory / "replaced"));
}

TEST_CASE("preprocessing window: Clear takes every frame off the list, the settings staying",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_clear"));
    write_night(settings.directory / "a");
    write_night(settings.directory / "b");
    // One worker, which the test holds, so that neither a run nor the content of the frames
    // goes on while the test looks.
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    QSemaphore holding;
    const auto hold = [&] { pool.start([&holding] { holding.acquire(); }); };
    const auto let_go = [&] {
        holding.release();
        pool.waitForDone();
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
    };
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    QPushButton* clear = window.clear_button();
    REQUIRE(clear != nullptr);
    CHECK(clear->text() == QStringLiteral("Clear"));
    // Below the list, beside Remove.
    auto* remove =
        window.page_widget(Page::frames)->findChild<QPushButton*>(QStringLiteral("remove"));
    REQUIRE(remove != nullptr);
    CHECK(clear->parentWidget() == remove->parentWidget());
    CHECK(clear->geometry().top() == remove->geometry().top());
    CHECK(clear->geometry().left() > remove->geometry().left());
    CHECK(clear->geometry().top() > window.frames_view()->geometry().bottom());
    // Nothing to clear in an empty list.
    CHECK_FALSE(clear->isEnabled());

    add_and_read(window, {text_of(settings.directory / "a")});
    CHECK(clear->isEnabled());
    keep_short(window);
    window.set_preset(pre::Preset::thorough);
    keep_short(window);
    const pre::Scope stack{pre::ScopeKind::stack, window.plan().stacks.front().stack.key};
    window.edit_settings([&](pre::Settings& all) {
        all.of(pre::ProcessId::integration).own_settings(stack).values["rejection"] =
            "percentile_clipping";
    });
    window.set_output_folder(text_of(settings.directory / "out"));
    const pre::Arrangement before = window.arrangement();

    // Clear asks nothing, as the other windows of frames; the settings and the folder stay.
    QTest::mouseClick(clear, Qt::LeftButton);
    CHECK(window.frames().empty());
    CHECK(window.arrangement().frames.empty());
    CHECK(window.arrangement().settings == before.settings);
    CHECK(window.arrangement().recognition.kind_from_path == before.recognition.kind_from_path);
    CHECK(window.arrangement().run == before.run);
    CHECK(window.arrangement().output_folder == before.output_folder);
    CHECK(window.preset_box()->currentText() == QStringLiteral("Thorough, changed"));
    CHECK(window.rail()->findItems(QStringLiteral("Frames"), Qt::MatchExactly).front()->text(1) ==
          QStringLiteral("0 frame(s)"));
    CHECK_FALSE(clear->isEnabled());
    // The frames added afterwards are the only ones.
    add_and_read(window, {text_of(settings.directory / "b")});
    for (const pre::ArrangedFrame& frame : window.arrangement().frames) {
        CHECK(frame.path.find("/b/") != std::string::npos);
    }

    // A run that waits for the content of the frames is withdrawn.
    window.set_run_settings([] {
        pre::RunSettings run;
        run.compare_content = true;
        return run;
    }());
    hold();
    CHECK_FALSE(window.run());
    REQUIRE(window.run_waiting());
    CHECK(clear->isEnabled());
    clear->click();
    CHECK_FALSE(window.run_waiting());
    CHECK_FALSE(window.cancel_button()->isVisible());
    CHECK(window.message_line()->text().contains(
        QStringLiteral("The run asked for is withdrawn: the arrangement changed")));
    let_go();
    CHECK_FALSE(window.running());
    CHECK_FALSE(std::filesystem::exists(settings.directory / "out" / "logs"));

    // Disabled while a run goes; clear_frames then changes nothing.
    window.set_run_settings(pre::RunSettings{});
    window.clear_frames();
    add_and_read(window, {text_of(settings.directory / "a")});
    const std::size_t count = window.frames().size();
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    hold();
    REQUIRE(window.run());
    CHECK_FALSE(clear->isEnabled());
    window.clear_frames();
    CHECK(window.frames().size() == count);
    window.cancel();
    let_go();
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK(clear->isEnabled());
}

TEST_CASE("preprocessing window: Reset sets the settings back to a new window's, and Reset Page "
          "those of one process to the preset's",
          "[app][preprocessing_window]") {
    TestSettings settings(QStringLiteral("pipeline_reset"));
    write_night(settings.directory / "night", {"L", "R"});
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    QSemaphore holding;
    const auto hold = [&] { pool.start([&holding] { holding.acquire(); }); };
    const auto let_go = [&] {
        holding.release();
        pool.waitForDone();
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
    };
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    QPushButton* reset = window.reset_button();
    REQUIRE(reset != nullptr);
    CHECK(reset->text() == QStringLiteral("Reset"));
    // In the command row, at the right before Run.
    CHECK(reset->parentWidget() == window.run_button()->parentWidget());
    CHECK(reset->geometry().right() < window.run_button()->geometry().left());
    CHECK(reset->geometry().left() > window.folder_field()->geometry().right());
    CHECK(reset->isEnabled());

    add_and_read(window, {text_of(settings.directory / "night")});
    window.set_output_folder(text_of(settings.directory / "out"));
    // Everything Reset sets back, changed.
    window.set_preset(pre::Preset::thorough);
    window.set_process_on(pre::ProcessId::drizzle_integration, true);
    const pre::Scope stack{pre::ScopeKind::stack, window.plan().stacks.front().stack.key};
    window.edit_settings([&](pre::Settings& all) {
        all.of(pre::ProcessId::integration).own_settings(stack).values["rejection"] =
            "percentile_clipping";
        all.of(pre::ProcessId::integration)
            .all.set("rejection", std::string("winsorised_sigma_clipping"));
    });
    pre::RunSettings run;
    run.existing = starbench::ExistingResults::replace;
    run.intermediates = pre::Intermediates::keep_all;
    run.compare_content = true;
    window.set_run_settings(run);
    // The recognition, with Fine tuning open; a keyword kept apart in stacks.
    auto* fine_tuning = window.findChild<QAbstractButton*>(QStringLiteral("fine_tuning"));
    REQUIRE(fine_tuning != nullptr);
    window.show_page(Page::frames);
    fine_tuning->click();
    REQUIRE(window.recognition_panel()->isVisible());
    auto* before_header =
        window.recognition_panel()->findChild<QCheckBox*>(QStringLiteral("path_before_header"));
    REQUIRE(before_header != nullptr);
    before_header->click();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    REQUIRE(window.arrangement().recognition.path_before_header);
    window.keep_apart("PANEL", pre::KeepApartScope::stacks);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.choose_reference(window.plan().targets.front().key,
                            window.arrangement().frames.back().path);
    const pre::Arrangement before = window.arrangement();
    CHECK(window.preset_box()->currentText() == QStringLiteral("Thorough, changed"));

    // A run that waits for the content of the frames is withdrawn by it.
    hold();
    CHECK_FALSE(window.run());
    REQUIRE(window.run_waiting());
    CHECK(reset->isEnabled());
    // Reset asks nothing, as in a process window.
    QTest::mouseClick(reset, Qt::LeftButton);
    CHECK_FALSE(window.run_waiting());
    CHECK(window.message_line()->text().contains(
        QStringLiteral("The run asked for is withdrawn: the arrangement changed")));
    let_go();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK_FALSE(window.running());

    const pre::Arrangement fresh;
    const pre::Arrangement& now = window.arrangement();
    CHECK(now.settings == fresh.settings);
    CHECK(now.settings.of(pre::ProcessId::integration).own.empty());
    CHECK(now.run == fresh.run);
    CHECK(now.recognition.kind_from_path == fresh.recognition.kind_from_path);
    CHECK(now.recognition.path_values == fresh.recognition.path_values);
    CHECK(now.recognition.path_before_header == fresh.recognition.path_before_header);
    CHECK(now.recognition.xisf_properties == fresh.recognition.xisf_properties);
    CHECK_FALSE(before_header->isChecked());
    // The frames, their choices, the keyword they are kept apart by, the output folder and the
    // folding stay.
    CHECK(now.frames == before.frames);
    CHECK(window.frames().size() == before.frames.size());
    CHECK(now.recognition.keywords == before.recognition.keywords);
    CHECK(now.grouping.keep_apart.size() == 1);
    CHECK(now.references == before.references);
    CHECK(now.output_folder == before.output_folder);
    CHECK(window.recognition_panel()->isVisible());
    // The preset reads Balanced, not changed.
    CHECK(window.preset_box()->currentText() == QStringLiteral("Balanced"));
    CHECK(window.preset_box()->toolTip() ==
          QStringLiteral("The settings are those of the preset."));

    // Reset Page: the settings of one process back to the preset's, its switch staying.
    window.set_preset(pre::Preset::thorough);
    window.set_process_on(pre::ProcessId::integration, false);
    window.edit_settings([&](pre::Settings& all) {
        all.of(pre::ProcessId::integration).own_settings(stack).values["rejection"] =
            "percentile_clipping";
        all.of(pre::ProcessId::integration)
            .all.set("rejection", std::string("winsorised_sigma_clipping"));
        all.of(pre::ProcessId::star_alignment).all.set("model", std::string("affine"));
    });
    const pre::ProcessSettings alignment =
        window.arrangement().settings.of(pre::ProcessId::star_alignment);
    window.show_page(Page::integration);
    auto* reset_page = window.page_widget(Page::integration)
                           ->findChild<QPushButton*>(QStringLiteral("reset_page"));
    REQUIRE(reset_page != nullptr);
    CHECK(reset_page->text() == QStringLiteral("Reset Page"));
    CHECK(reset_page->isVisible());
    QTest::mouseClick(reset_page, Qt::LeftButton);
    const pre::ProcessSettings& integration =
        window.arrangement().settings.of(pre::ProcessId::integration);
    pre::ProcessSettings expected =
        pre::preset_settings(pre::Preset::thorough).of(pre::ProcessId::integration);
    expected.on = false;
    CHECK(integration == expected);
    CHECK(integration.own.empty());
    CHECK(window.settings_form(pre::ProcessId::integration)->values().choice("rejection") ==
          expected.all.choice("rejection"));
    // The other processes keep theirs.
    CHECK(window.arrangement().settings.of(pre::ProcessId::star_alignment) == alignment);
    // Every process's page has it.
    for (const pre::ProcessId process : pipeline::shown_processes()) {
        CHECK(window.settings_form(process)->parentWidget()->findChild<QPushButton*>(
                  QStringLiteral("reset_page")) != nullptr);
    }

    // Disabled while a run goes, as the pages are.
    window.set_preset(pre::Preset::balanced);
    keep_short(window);
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    hold();
    REQUIRE(window.run());
    CHECK_FALSE(reset->isEnabled());
    CHECK_FALSE(reset_page->isEnabled());
    const pre::Settings during = window.arrangement().settings;
    window.reset_settings();
    window.reset_process(pre::ProcessId::local_normalisation);
    CHECK(window.arrangement().settings == during);
    window.cancel();
    let_go();
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK(reset->isEnabled());
}

TEST_CASE("preprocessing window: a run that reviews before integrating waits, Review shows a "
          "stack's lights with their measures, Leave Out leaves them out by hand, and Continue "
          "goes on, also after the window was closed",
          "[app][preprocessing_window]") {
    namespace review = starbench::app::review;
    TestSettings settings(QStringLiteral("pipeline_review_wait"));
    review::forget_marks();
    review::forget_numbers();
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    std::optional<PipelineWindow> window;
    window.emplace(pool, log, &settings.store);
    window->show();
    add_and_read(*window, {text_of(settings.directory / "night")});
    keep_short(*window);
    window->set_process_on(pre::ProcessId::frame_review, true);
    const auto out = settings.directory / "out";
    window->set_output_folder(text_of(out));
    // The option is on Frame Review's page, off by default.
    ScopedParameterForm* form = window->settings_form(pre::ProcessId::frame_review);
    CHECK_FALSE(form->values().boolean("review"));
    {
        starbench::ParameterSet values = form->form().parameters();
        values.set("review", true);
        form->form().set_parameters(values);
        emit form->form().changed();
    }
    REQUIRE(window->arrangement().settings.of(pre::ProcessId::frame_review).all.boolean("review"));
    window->show_page(Page::run);
    CHECK_FALSE(window->review_buttons()->isVisible());
    CHECK(window->resume_button()->text() == QStringLiteral("Resume"));

    // The run stops after the measures: waiting, not failed or cancelled; Continue offered.
    QSignalSpy finished(&*window, &PipelineWindow::run_finished);
    REQUIRE(window->run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(240)));
    CHECK_FALSE(window->run_cancelled());
    REQUIRE(window->stopped_for_review().size() == 1);
    const std::string stack = window->stopped_for_review().front();
    CHECK(window->waiting_stacks() == std::vector<std::string>{stack});
    for (std::size_t i = 0; i < window->reports().size(); ++i) {
        const pre::StepKind kind = window->run_plan().steps[i].kind;
        INFO(window->run_plan().steps[i].title);
        CHECK(
            window->reports()[i].state ==
            (kind == pre::StepKind::integration ? pre::StepState::waiting : pre::StepState::done));
        for (const std::string& text :
             {window->reports()[i].summary, window->reports()[i].reason}) {
            if (!text.empty()) {
                INFO(text);
                CHECK(pipeline::engine_text_known(text));
            }
        }
    }
    CHECK(window->findChild<starbench::app::SteadyText*>(QStringLiteral("run_summary"))
              ->text()
              .contains(QStringLiteral("Waiting for the review of 1 stack(s)")));
    CHECK(window->resume_button()->text() == QStringLiteral("Continue"));
    CHECK(window->resume_button()->isEnabled());
    CHECK(window->review_buttons()->isVisible());
    CHECK(window->review_stack_box()->count() == 1);
    QTreeWidget* rail = window->rail();
    CHECK(rail->findItems(pipeline::process_name(pre::ProcessId::frame_review), Qt::MatchExactly)
              .front()
              ->text(1) == pipeline::state_name(pre::StepState::waiting));
    // Said as information, with the time so far.
    REQUIRE_FALSE(log.entries().empty());
    CHECK(log.entries().back().level == starbench::app::LogLevel::info);
    CHECK(log.entries().back().text.contains(
        QStringLiteral("The run waits for the review of 1 stack(s) after %1")
            .arg(PipelineWindow::run_time_text(window->run_seconds()))));

    // Review: Frame Review on the stack's registered lights, with the stack's rules, and the
    // measures of the run, none measured again.
    starbench::app::FrameReviewWindow reviewing(nullptr);
    std::optional<starbench::app::FrameReviewRequest> asked;
    starbench::app::FrameReviews::instance().set_handler(
        [&](const starbench::app::FrameReviewRequest& request) {
            asked = request;
            reviewing.request(request);
        });
    REQUIRE(window->review_stack(stack));
    starbench::app::FrameReviews::instance().set_handler({});
    REQUIRE(asked.has_value());
    REQUIRE(asked->files.size() == 4);
    for (const QString& file : asked->files) {
        INFO(file.toStdString());
        CHECK(file.contains(QStringLiteral("registered")));
        CHECK_FALSE(review::kept_numbers(file).has_value());
    }
    REQUIRE(asked->rules.has_value());
    CHECK(reviewing.rules() ==
          starbench::review::rules_of_text(
              window->arrangement().settings.of(pre::ProcessId::frame_review).all.text("rules")));
    REQUIRE(reviewing.count() == 4);
    REQUIRE(wait_until([&] { return reviewing.unmeasured_count() == 0; }));

    // Leave Out: the light rejected by hand is left out of the stack, by its raw path.
    reviewing.set_rejected(1, true);
    const QString rejected = reviewing.frame(1).path;
    CHECK(reviewing.leave_out_in_list() == 1);
    REQUIRE(window->arrangement().left_out.size() == 1);
    const std::filesystem::path raw(*window->arrangement().left_out.begin());
    CHECK(raw.parent_path().filename() == "lights");
    CHECK(QFileInfo(rejected).fileName().startsWith(QString::fromStdString(raw.stem().string())));
    // Undo Review takes it back, Leave Out leaves it out again.
    REQUIRE(window->review_buttons()->can_undo());
    REQUIRE(window->review_buttons()->undo());
    CHECK(window->arrangement().left_out.empty());
    CHECK(reviewing.leave_out_in_list() == 1);
    CHECK(window->arrangement().left_out.size() == 1);
    CHECK(window->waiting_stacks().size() == 1);

    // Closed and opened anew: the run still waits, the light is still left out.
    const auto left_out = window->arrangement().left_out;
    window.reset();
    window.emplace(pool, log, &settings.store);
    window->show();
    REQUIRE(wait_until([&] { return !window->reading(); }));
    window->show_page(Page::run);
    CHECK(window->arrangement().left_out == left_out);
    REQUIRE(
        wait_until([&] { return window->waiting_stacks() == std::vector<std::string>{stack}; }));
    CHECK(window->resume_button()->text() == QStringLiteral("Continue"));
    CHECK(window->review_buttons()->isVisible());

    // Continue: the steps before are taken, the stack integrated without the light.
    QSignalSpy going_on(&*window, &PipelineWindow::run_finished);
    window->resume_button()->click();
    CHECK(window->running());
    CHECK(window->arrangement().run.existing == starbench::ExistingResults::skip);
    REQUIRE(wait_until([&] { return going_on.count() == 1; }, std::chrono::seconds(240)));
    CHECK(window->stopped_for_review().empty());
    for (std::size_t i = 0; i < window->reports().size(); ++i) {
        const pre::Step& step = window->run_plan().steps[i];
        const pre::StepReport& report = window->reports()[i];
        INFO(step.title << ": " << report.reason);
        CHECK(report.state == pre::StepState::done);
        CHECK(report.earlier.empty() == (step.kind == pre::StepKind::integration));
        if (step.kind == pre::StepKind::integration) {
            CHECK(report.frames_done == 3);
            for (const std::string& detail : report.details) {
                INFO(detail);
                CHECK(pipeline::engine_text_known(detail));
            }
        }
    }
    CHECK(window->waiting_stacks().empty());
    CHECK(window->resume_button()->text() == QStringLiteral("Resume"));
    CHECK_FALSE(window->resume_button()->isEnabled());
    CHECK_FALSE(window->review_buttons()->isVisible());
    CHECK(window->rail()
              ->findItems(pipeline::process_name(pre::ProcessId::frame_review), Qt::MatchExactly)
              .front()
              ->text(1) != pipeline::state_name(pre::StepState::waiting));
    // Reset puts the review off again; the lights left out by hand stay with the frames.
    window->reset_settings();
    CHECK_FALSE(
        window->arrangement().settings.of(pre::ProcessId::frame_review).all.boolean("review"));
    CHECK(window->arrangement().left_out == left_out);
    review::forget_marks();
}

namespace {
void enable_review(PipelineWindow& window) {
    keep_short(window);
    window.set_process_on(pre::ProcessId::frame_review, true);
    auto& form = window.settings_form(pre::ProcessId::frame_review)->form();
    auto values = form.parameters();
    values.set("review", true);
    values.set_from_text("rules", "weight below value 0.75 on");
    form.set_parameters(values);
    emit form.changed();
}
} // namespace

TEST_CASE("preprocessing window refreshes changed headers before Run and Continue",
          "[app][preprocessing_window][record_window]") {
    TestSettings settings(QStringLiteral("record_headers"));
    write_night(settings.directory / "night", {"R", "G"});
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    enable_review(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    bool resume = false;
    SECTION("Run") {}
    SECTION("Continue") {
        REQUIRE(window.run());
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
        REQUIRE(window.waiting_stacks().size() == 2);
        resume = true;
        finished.clear();
    }
    const auto lights = settings.directory / "night" / "lights";
    const auto red = lights / "M31_R_0_0.fits";
    const auto time = std::filesystem::last_write_time(red);
    std::filesystem::copy_file(lights / "M31_G_0_0.fits", red,
                               std::filesystem::copy_options::overwrite_existing);
    std::filesystem::last_write_time(red, time + std::chrono::seconds(5));
    const auto expected = pre::read_frames(window.arrangement());
    if (resume) {
        window.resume();
    } else {
        window.run();
    }
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window.run_plan().frames.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        REQUIRE(window.run_plan().frames[i].facts);
        REQUIRE(expected[i].facts);
        CHECK(window.run_plan().frames[i].facts->filter == expected[i].facts->filter);
    }
    const auto fresh = pre::make_plan(window.arrangement(), expected);
    REQUIRE(window.run_plan().steps.size() == fresh.steps.size());
    for (std::size_t i = 0; i < fresh.steps.size(); ++i) {
        CHECK(window.run_plan().steps[i].inputs == fresh.steps[i].inputs);
    }
}

TEST_CASE("preprocessing window reviews after an interrupted headless run",
          "[app][preprocessing_window][record_window]") {
    TestSettings settings(QStringLiteral("record_headless"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    keep_short(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    REQUIRE(pre::run_plan(window.plan(), context).cancelled);
    enable_review(window);
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.resume());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK(window.waiting_stacks().size() == 1);
}

TEST_CASE("preprocessing window reviews only the successful lights with current numbers",
          "[app][preprocessing_window][record_window]") {
    namespace review = starbench::app::review;
    TestSettings settings(QStringLiteral("record_review"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    add_and_read(window, {text_of(settings.directory / "night")});
    enable_review(window);
    const auto out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    auto options = window.arrangement().run;
    options.existing = starbench::ExistingResults::replace;
    options.intermediates = pre::Intermediates::keep_all;
    window.set_run_settings(options);
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    const auto raw = settings.directory / "night" / "lights" / "M31_L_0_0.fits";
    starbench::app::test::SyntheticFrame blank;
    blank.width = starbench::app::test::nights_width;
    blank.height = starbench::app::test::nights_height;
    blank.object = "M 31";
    starbench::app::test::write_synthetic_frame(raw, blank);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    REQUIRE(window.waiting_stacks().size() == 1);
    const auto journal = pre::read_journal(out).journal;
    std::map<QString, double> weights;
    std::set<QString> rejected;
    for (const auto& [key, entry] : journal.steps) {
        if (entry.kept.empty()) {
            continue;
        }
        for (const auto& path : entry.left_out) {
            rejected.insert(text_of(path));
        }
        for (const auto& [path, numbers] : entry.measures) {
            const QString file = text_of(path);
            weights[file] = numbers.weight;
            review::FrameNumbers stale;
            const QFileInfo info(file);
            stale.size = info.size();
            stale.modified = info.lastModified().toMSecsSinceEpoch();
            stale.weight = 42;
            review::keep_numbers(file, stale);
        }
    }
    REQUIRE(weights.size() == 3);
    starbench::app::FrameReviewWindow reviewing(nullptr);
    starbench::app::FrameReviews::instance().set_handler(
        [&](const auto& request) { reviewing.request(request); });
    const bool shown = window.review_stack(window.waiting_stacks().front());
    starbench::app::FrameReviews::instance().set_handler({});
    REQUIRE(shown);
    CHECK(reviewing.count() == 3);
    REQUIRE(wait_until([&] { return reviewing.unmeasured_count() == 0; }));
    reviewing.flush();
    for (int i = 0; i < reviewing.count(); ++i) {
        const auto& frame = reviewing.frame(i);
        REQUIRE(weights.contains(frame.path));
        REQUIRE(frame.numbers);
        CHECK(frame.numbers->weight == weights.at(frame.path));
        CHECK(frame.rejected == rejected.contains(frame.path));
    }
}

TEST_CASE("preprocessing window reports a failed review snapshot",
          "[app][preprocessing_window][record_window]") {
    TestSettings settings(QStringLiteral("record_snapshot"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    enable_review(window);
    const auto out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    const auto snapshot = pre::journal_path(out);
    const auto plan = window.plan();
    pre::detail::run_seam = [&](pre::detail::RunPoint point, std::size_t step) {
        if (point == pre::detail::RunPoint::recorded &&
            plan.steps[step].kind == pre::StepKind::measures) {
            std::filesystem::remove(snapshot);
            std::filesystem::create_directory(snapshot);
        }
    };
    struct Clear {
        ~Clear() { pre::detail::run_seam = nullptr; }
    } clear;
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK(window.waiting_stacks().empty());
    CHECK(window.stopped_for_review().empty());
    CHECK(window.message_line()->text().contains(QStringLiteral("could not be saved")));
    CHECK(window.report().contains(QStringLiteral("could not be saved")));
}

TEST_CASE("preprocessing window retains waiting reviews across retries",
          "[app][preprocessing_window][record_window]") {
    namespace review = starbench::app::review;
    TestSettings settings(QStringLiteral("retry_review"));
    const auto night = settings.directory / u8"Nächte-星";
    write_night(night, {"R", "G", "B"});
    bool retry = false;
    SECTION("failed registration") {
        retry = true;
        starbench::app::test::SyntheticFrame blank;
        blank.width = starbench::app::test::nights_width;
        blank.height = starbench::app::test::nights_height;
        blank.object = "M 31";
        blank.filter = "R";
        blank.gain = 100;
        blank.exposure = 30;
        for (unsigned i = 0; i < 3; ++i) {
            starbench::app::test::write_synthetic_frame(
                night / "lights" / ("short" + std::to_string(i) + ".fits"), blank);
        }
    }
    SECTION("changed settings") {}
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(night)});
    enable_review(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window.stopped_for_review().size() == 3);
    if (!retry) {
        window.set_process_on(pre::ProcessId::calibration, false);
        window.set_process_on(pre::ProcessId::cosmetic_correction, false);
    }
    window.show_page(Page::run);
    REQUIRE(wait_until([&] { return window.waiting_stacks().size() == 3; }));
    const auto key = window.waiting_stacks().front();
    QStringList files;
    starbench::app::FrameReviews::instance().set_handler(
        [&](const auto& request) { files = request.files; });
    const bool shown = window.review_stack(key);
    starbench::app::FrameReviews::instance().set_handler({});
    REQUIRE(shown);
    REQUIRE(files.size() == 4);
    review::set_hand_mark(files.back(), review::HandMark::rejected);
    REQUIRE(window.review_buttons()->take_marks({files.back()}) == 1);
    REQUIRE(window.arrangement().left_out.size() == 1);
    const auto& rejected = *window.arrangement().left_out.begin();
    CHECK(QString::fromStdString(rejected).contains(QStringLiteral("Nächte-星")));
    CHECK(std::ranges::any_of(window.arrangement().frames,
                              [&](const auto& frame) { return frame.path == rejected; }));
    review::forget_marks();
    REQUIRE(window.resume());
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    if (retry) {
        CHECK(window.stopped_for_review().empty());
        REQUIRE(window.run());
        REQUIRE(wait_until([&] { return finished.count() == 3; }, std::chrono::seconds(120)));
        REQUIRE(window.waiting_stacks().size() == 3);
        REQUIRE(QFile::remove(files.front()));
        REQUIRE_FALSE(window.review_stack(key));
        CHECK(window.message_line()->text().contains(QStringLiteral("cannot be reviewed")));
        REQUIRE(window.resume());
        REQUIRE(wait_until([&] { return finished.count() == 4; }, std::chrono::seconds(120)));
        CHECK(window.waiting_stacks() == std::vector<std::string>{key});
    }
}

TEST_CASE("preprocessing window separates preparation and execution failures",
          "[app][preprocessing_window][record_window]") {
    TestSettings settings(QStringLiteral("record_start"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    window.show();
    add_and_read(window, {text_of(settings.directory / "night")});
    enable_review(window);
    const auto out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    SECTION("a change of output folder during preparation is refused") {
        REQUIRE(window.run());
        const auto original = window.arrangement().output_folder;
        window.set_output_folder(text_of(settings.directory / "other"));
        CHECK(window.arrangement().output_folder == original);
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
        CHECK(window.waiting_stacks().size() == 1);
    }
    SECTION("folder taken after preparation") {
        pre::detail::FolderLock lock;
        window.set_device_source([&] {
            std::filesystem::create_directories(out);
            REQUIRE(lock.take(out));
            return starbench::app::IntegrationDevice{};
        });
        REQUIRE(window.run());
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
        const auto reason = QStringLiteral("Another run");
        CHECK(window.message_line()->text().contains(reason));
        CHECK(window.report().contains(reason));
        REQUIRE_FALSE(log.entries().empty());
        CHECK(log.entries().back().level == starbench::app::LogLevel::error);
        CHECK(log.entries().back().text.contains(reason));
    }
    SECTION("waiting run") {
        REQUIRE(window.run());
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
        REQUIRE(window.waiting_stacks().size() == 1);
        SECTION("cancel during preparation") {
            const auto before = starbench::test::read_file(pre::journal_path(out));
            REQUIRE(window.resume());
            window.cancel();
            REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
            CHECK(window.run_cancelled());
            CHECK((starbench::test::read_file(pre::journal_path(out)) == before));
        }
        SECTION("load while on Run") {
            window.show_page(Page::run);
            REQUIRE(window.load_arrangement(text_of(out / "logs" / "arrangement.json")));
            CHECK_FALSE(window.can_resume());
            CHECK(window.waiting_stacks().empty());
            CHECK(window.reports().empty());
            REQUIRE(wait_until([&] { return !window.reading(); }));
            REQUIRE(wait_until([&] { return window.can_resume(); }));
            CHECK(window.waiting_stacks().size() == 1);
            CHECK(window.resume_button()->isEnabled());
            CHECK(window.review_buttons()->isVisible());
        }
    }
}

TEST_CASE("preprocessing window isolates stack requests from the own list",
          "[app][preprocessing_window][record_window]") {
    namespace review = starbench::app::review;
    using Review = starbench::app::FrameReviewWindow;
    TestSettings settings(QStringLiteral("record_request"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    Log log;
    PipelineWindow window(pool, log, &settings.store);
    add_and_read(window, {text_of(settings.directory / "night")});
    enable_review(window);
    const auto out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    QSignalSpy finished(&window, &PipelineWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window.waiting_stacks().size() == 1);
    const auto key = window.waiting_stacks().front();
    const auto& steps = window.run_plan().steps;
    const auto step = std::find_if(steps.begin(), steps.end(), [](const auto& item) {
        return item.kind == pre::StepKind::measures;
    });
    REQUIRE(step != steps.end());
    const auto file = text_of(step->inputs.front());
    Review reviewing(nullptr);
    reviewing.set_rules({});
    const QFileInfo info(file);
    review::FrameNumbers own;
    own.size = info.size();
    own.modified = info.lastModified().toMSecsSinceEpoch();
    own.weight = 42;
    review::keep_numbers(file, own);
    reviewing.set_frames({file});
    reviewing.set_rejected(0, true);
    auto ask = [&] {
        starbench::app::FrameReviews::instance().set_handler(
            [&](const auto& request) { reviewing.request(request); });
        const bool shown = window.review_stack(key);
        starbench::app::FrameReviews::instance().set_handler({});
        REQUIRE(shown);
        REQUIRE(reviewing.question() == Review::Question::replace);
    };
    ask();
    reviewing.keep_own_list();
    CHECK(review::hand_mark(file) == review::HandMark::rejected);
    REQUIRE(review::kept_numbers(file));
    CHECK(review::kept_numbers(file)->weight == 42);
    ask();
    reviewing.confirm_replace();
    REQUIRE(wait_until([&] { return reviewing.unmeasured_count() == 0; }));
    CHECK_FALSE(reviewing.rules().empty());
    CHECK(review::kept_numbers(file)->weight == 42);
    reviewing.add_frames({text_of(settings.directory / "night" / "lights" / "M31_L_0_0.fits")});
    REQUIRE(wait_until([&] { return reviewing.question() == Review::Question::add; }));
    reviewing.confirm_add();
    CHECK(reviewing.own_list());
    CHECK(reviewing.rules().empty());
    REQUIRE(reviewing.frame(0).numbers);
    CHECK(reviewing.frame(0).numbers->weight == 42);
    review::forget_marks();
    review::forget_numbers();
}

TEST_CASE("preprocessing window: a run that stops for the review opens Frame Review by itself",
          "[app][preprocessing_window][record_window]") {
    namespace review = starbench::app::review;
    using Review = starbench::app::FrameReviewWindow;
    review::forget_marks();
    review::forget_numbers();
    TestSettings settings(QStringLiteral("review_opens"));
    write_night(settings.directory / "night");
    QThreadPool pool;
    starbench::app::MainWindow main(pool, settings.settings);
    main.resize(1600, 1000);
    main.show();
    PipelineWindow& window = *main.open_preprocessing_window();
    add_and_read(window, {text_of(settings.directory / "night")});
    enable_review(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    const QString raw = text_of(settings.directory / "night" / "lights" / "M31_L_0_0.fits");
    const auto run = [&] {
        // What the Run page says, in order.
        QStringList said;
        auto* summary =
            window.findChild<starbench::app::SteadyText*>(QStringLiteral("run_summary"));
        REQUIRE(summary != nullptr);
        QSignalSpy finished(&window, &PipelineWindow::run_finished);
        REQUIRE(window.run());
        REQUIRE(wait_until(
            [&] {
                if (said.isEmpty() || said.back() != summary->text()) {
                    said << summary->text();
                }
                return finished.count() == 1;
            },
            std::chrono::seconds(120)));
        REQUIRE(window.waiting_stacks().size() == 1);
        return said;
    };

    SECTION("it shows the lights of the stack") {
        CHECK(main.frame_review_window() == nullptr);
        const QStringList said = run();
        // Once a step was shown, the page does not go back to the start of the run.
        const auto step = std::find_if(said.begin(), said.end(), [](const QString& text) {
            return text.startsWith(QStringLiteral("Step "));
        });
        CHECK(std::find(step, said.end(), QStringLiteral("The run starts.")) == said.end());
        Review* shown = main.frame_review_window();
        REQUIRE(shown != nullptr);
        CHECK(shown->isVisible());
        CHECK(shown->count() == 4);
        CHECK_FALSE(shown->own_list());
        CHECK(shown->question() == Review::Question::none);
        shown->set_rejected(1, true);
        CHECK(shown->leave_out_in_list() == 1);
        CHECK(window.arrangement().left_out.size() == 1);
    }
    SECTION("it asks before it replaces other frames") {
        Review* shown = main.open_frame_review_window();
        shown->add_frames({raw});
        REQUIRE(shown->count() == 1);
        run();
        REQUIRE(shown->question() == Review::Question::replace);
        CHECK(shown->count() == 1);
        CHECK(shown->own_list());
        SECTION("Keep List") {
            shown->keep_button()->click();
            CHECK(shown->question() == Review::Question::none);
            CHECK(shown->count() == 1);
            CHECK(shown->message()->text().contains(QStringLiteral("keeps its list")));
            // Pressed by hand, a list without marks gives way as before.
            REQUIRE(window.review_stack(window.waiting_stacks().front()));
            CHECK(shown->count() == 4);
        }
        SECTION("Replace") {
            shown->replace_button()->click();
            CHECK(shown->count() == 4);
            CHECK_FALSE(shown->own_list());
        }
    }
    review::forget_marks();
    review::forget_numbers();
}
