// SPDX-License-Identifier: GPL-3.0-or-later

#include "learning_panel.h"

#include "file_io.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "pipeline_window.h"
#include "steady_text.h"
#include "tutorial_image.h"

#include <starbench/display.h>
#include <starbench/image_io.h>
#include <starbench/statistics.h>

#include <QComboBox>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace starbench::app {
namespace {

namespace pre = ::starbench::preprocessing;
using PipelinePage = PipelineWindow::Page;
using Kind = pre::FrameKind;
struct Series {
    Kind kind;
    const char* name;
    int count;
    double seconds;
};
constexpr int lights = 5;
constexpr std::array series{
    Series{Kind::light, "Light", lights, 60.0}, Series{Kind::dark, "Dark", 3, 60.0},
    Series{Kind::bias, "Bias", 3, 0.001}, Series{Kind::flat, "Flat", 3, 0.5}};
constexpr std::array pages{PipelinePage::masters, PipelinePage::calibration,
                           PipelinePage::star_alignment, PipelinePage::integration,
                           PipelinePage::check};
constexpr int overview = static_cast<int>(series.size());
constexpr int run_step = overview + static_cast<int>(pages.size());

QPixmap preview(Image frame) {
    ImageView::Thumbnail thumbnail;
    thumbnail.transfers = suggest_display_transfers(image_statistics(frame));
    thumbnail.size = QSize(160, 108);
    thumbnail.scale = 160.0 / static_cast<double>(frame.width());
    thumbnail.image = std::make_shared<Image>(std::move(frame));
    return QPixmap::fromImage(thumbnail.render());
}

// The practice window has its own files and workers. On close the workers finish before
// the temporary directory goes away, including when a run was cancelled.
struct PracticeFiles final : QObject {
    QTemporaryDir directory;
    QThreadPool pool;

    QStringList write_frames(std::array<QPixmap, series.size()>& pictures) const {
        const auto field = tutorial_image(false);
        SaveOptions options;
        options.format = FileFormat::fits;
        options.sample_format = SampleFormat::float32;
        QStringList paths;
        for (std::size_t n = 0; n < series.size(); ++n) {
            const auto& group = series[n];
            const std::string kind(group.name);
            for (int i = 0; i < group.count; ++i) {
                Image frame = tutorial_exposure(field, static_cast<unsigned>(i), group.kind);
                auto& headers = frame.metadata().keywords;
                headers = {{"IMAGETYP", kind, ""},
                           {"EXPTIME", group.seconds, "[s]"},
                           {"GAIN", 100.0, ""},
                           {"CCD-TEMP", -10.0, ""}};
                if (group.kind == Kind::light)
                    headers.push_back({"OBJECT", std::string("Nebula"), ""});
                if (group.kind == Kind::light || group.kind == Kind::flat)
                    headers.push_back({"FILTER", std::string("L"), ""});
                const auto path = directory.filePath(
                    QStringLiteral("%1-%2.fits").arg(QString::fromStdString(kind)).arg(i + 1));
                save_image(frame, to_path(path), options);
                if (i == 0)
                    pictures[n] = preview(std::move(frame));
                paths.append(path);
            }
        }
        return paths;
    }
};

QTreeWidgetItem* entry(QTreeWidget* rail, PipelinePage page) {
    for (int i = 0; i < rail->topLevelItemCount(); ++i) {
        auto* item = rail->topLevelItem(i);
        if (item->data(0, Qt::UserRole).toInt() == static_cast<int>(page))
            return item;
    }
    return nullptr;
}

} // namespace

// Keep the explanation beside the actual frame and the navigation inside the modal
// window. The images use individual display stretches to reveal faint sensor patterns.
class StackingHeader final : public QWidget {
  public:
    explicit StackingHeader(PipelineWindow& tool) : QWidget(&tool) {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        picture = new QLabel(this);
        picture->setObjectName(QStringLiteral("stack_picture"));
        row->addWidget(picture);
        auto* text = new QVBoxLayout;
        title = new SteadyText(this);
        title->setObjectName(QStringLiteral("stack_title"));
        auto font = title->font();
        font.setWeight(QFont::DemiBold);
        title->setFont(font);
        text->addWidget(title);
        explanation = new SteadyText(this);
        explanation->setObjectName(QStringLiteral("stack_instructions"));
        explanation->set_least_lines(4);
        text->addWidget(explanation);
        text->addStretch();
        row->addLayout(text, 1);
        auto* navigation = new QVBoxLayout;
        next = new QPushButton(LearningPanel::tr("Next"), this);
        next->setObjectName(QStringLiteral("stack_next"));
        back = new QPushButton(LearningPanel::tr("Back"), this);
        back->setObjectName(QStringLiteral("stack_back"));
        navigation->addWidget(next);
        navigation->addWidget(back);
        row->addLayout(navigation);
        static_cast<QVBoxLayout*>(tool.layout())->insertWidget(0, this);
    }

    std::array<QPixmap, series.size()> pictures;
    QLabel* picture;
    SteadyText* title;
    SteadyText* explanation;
    QPushButton* next;
    QPushButton* back;
};

void LearningPanel::open_stacking() {
    if (stacking_ || stacked_)
        return;
    auto files = std::make_unique<PracticeFiles>();
    stack_problem_.clear();
    stage_ = 0;
    if (!files->directory.isValid()) {
        stack_problem_ = files->directory.errorString();
        return;
    }
    QStringList paths;
    std::array<QPixmap, series.size()> pictures;
    try {
        paths = files->write_frames(pictures);
    } catch (const std::exception& error) {
        stack_problem_ = QString::fromUtf8(error.what());
        return;
    }

    // Never use the main window's saved arrangement or add temporary results to Recent.
    auto* tool = new PipelineWindow(files->pool, window_.log());
    tool->setParent(&window_, Qt::Dialog);
    tool->setWindowModality(Qt::WindowModal);
    tool->setAttribute(Qt::WA_DeleteOnClose);
    tool->setObjectName(QStringLiteral("practice_preprocessing"));
    tool->setWindowTitle(tr("Preprocessing and stacking"));
    tool->set_output_folder(files->directory.filePath(QStringLiteral("output")));
    files.release()->setParent(tool);
    stacking_ = tool;
    for (auto process : {pre::ProcessId::local_normalisation, pre::ProcessId::drizzle_integration,
                         pre::ProcessId::combine_channels, pre::ProcessId::plate_solve,
                         pre::ProcessId::frame_review, pre::ProcessId::cosmetic_correction,
                         pre::ProcessId::debayer})
        tool->set_process_on(process, false);

    // Keep the example inputs, output and process switches fixed during the tour.
    tool->setAcceptDrops(false);
    for (auto* child : tool->findChildren<QWidget*>())
        child->setAcceptDrops(false);
    for (auto name : {"load", "save", "choose_folder", "reset", "show_output_folder"})
        tool->findChild<QPushButton*>(QString::fromLatin1(name))->hide();
    tool->folder_field()->setReadOnly(true);
    for (int i = 0; i < tool->rail()->topLevelItemCount(); ++i) {
        auto* item = tool->rail()->topLevelItem(i);
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
    }
    stack_header_ = new StackingHeader(*tool);
    stack_header_->pictures = std::move(pictures);
    connect(stack_header_->next, &QPushButton::clicked, this, [this] {
        if (stage_ < overview) {
            ++stage_;
            refresh();
        }
    });
    connect(stack_header_->back, &QPushButton::clicked, this, [this, tool] {
        if (stage_ > 0 && stage_ <= run_step && !tool->running()) {
            --stage_;
            tool->show_page(stage_ <= overview
                                ? PipelinePage::frames
                                : pages[static_cast<std::size_t>(stage_ - overview - 1)]);
            refresh();
        }
    });
    connect(
        tool, &QObject::destroyed, this,
        [this] {
            if (lesson() == Lesson::stacking && !stacked_ && !stacking_) {
                stage_ = 0;
                refresh();
            }
        },
        Qt::QueuedConnection);
    connect(tool, &PipelineWindow::reading_finished, this, &LearningPanel::refresh);
    connect(tool->rail(), &QTreeWidget::currentItemChanged, this, [this, tool] {
        if (stacking_ != tool)
            return;
        if (!tool->reading() && stage_ >= overview && stage_ < run_step &&
            tool->page() == pages[static_cast<std::size_t>(stage_ - overview)])
            ++stage_;
        refresh();
    });
    connect(tool->run_button(), &QPushButton::clicked, this, &LearningPanel::refresh);
    connect(tool, &PipelineWindow::run_finished, this, [this, tool] {
        if (!tool->run_cancelled() && !tool->results().isEmpty())
            stage_ = run_step + 1;
        refresh();
    });
    connect(tool, &PipelineWindow::open_requested, this, [this, tool](const QStringList& results) {
        if (stage_ != run_step + 1 || results.empty())
            return;
        IntegratedDocuments result;
        try {
            result.image = make_rendered_document(load_image(to_path(results.front())));
        } catch (const std::exception& error) {
            stack_problem_ = QString::fromUtf8(error.what());
            refresh();
            return;
        }
        result.report.included = lights;
        auto* stack = window_.open_integration(result).front();
        bind(stack);
        stack->view().set_display_stretch(true);
        stacked_ = true;
        tool->close();
        refresh();
    });
    // These are individual exposures, even though we stored them in floating point.
    tool->add_files(paths, std::nullopt, false);
    tool->resize(QSize(1160, 760).boundedTo(window_.screen()->availableSize()));
    tool->show();
}

LearningPanel::Prompt LearningPanel::stacking_prompt() const {
    if (stacked_)
        return {tr("Compare the stack with the first light."),
                tr("Look at the corners and the sky between the stars at 1:1. The field should "
                   "look more even and less noisy. Display Stretch is on for viewing. Save the "
                   "stack as XISF to keep the linear data for processing."),
                true};
    if (!stack_problem_.isEmpty())
        return {tr("Could not prepare or open the exercise."), stack_problem_, false};
    if (!stacking_)
        return {tr("Open the practice run to stack five exposures."),
                tr("Look for the glow on the right and the darker corners of this single light. "
                   "You will correct both with simulated calibration frames. The run uses a "
                   "temporary folder and leaves your Preprocessing settings alone."),
                false};
    if (stacking_->reading())
        return {tr("Reading the simulated frames…"), {}, false};
    if (stacking_->running())
        return {tr("Follow the run from the masters to the stack."),
                tr("Select a step to read its report. After registration, check how many lights "
                   "aligned successfully. Only aligned lights can contribute to this stack."),
                false};
    switch (stage_) {
    case 0:
        return {tr("Lights · The sky you want to keep"),
                tr("These are the only frames taken through the telescope on the nebula. Five "
                   "60 s lights give five minutes of exposure. Each also records sensor noise "
                   "and uneven illumination. The previews here are stretched individually so "
                   "you can see faint patterns."),
                false};
    case 1:
        return {tr("Darks · Sensor glow and dark current"),
                tr("Cover the camera and match the lights’ exposure, temperature and gain. "
                   "These three 60 s darks show a glow on the right even without light. "
                   "Subtracting their master removes the recurring pattern. Random noise "
                   "varies between frames and cannot be subtracted this way."),
                false};
    case 2:
        return {tr("Bias · The camera’s electronic offset"),
                tr("Keep the camera covered and use its shortest exposure with the same gain "
                   "and offset. These three 0.001 s frames show a faint band pattern. Their "
                   "master removes the electronic offset from the flats. The darks already "
                   "contain that offset, so it is removed just once from each light."),
                false};
    case 3:
        return {tr("Flats · Dark corners and dust shadows"),
                tr("Illuminate the telescope evenly without changing focus, filter or camera "
                   "angle. These three 0.5 s flats show dark corners and a dust shadow at the "
                   "upper right. Keep the brightest pixels below saturation. Dividing by the "
                   "corrected flat compensates for this light loss."),
                false};
    case overview:
        return {tr("Select Masters on the left."),
                tr("For your own data, choose File › Preprocessing and Add Files. Starbench "
                   "groups frames by their headers. Here the files are already loaded. Check "
                   "that lights and darks both show 60 s and that lights and flats share the "
                   "L filter. Each calibration group will make one master."),
                false};
    case overview + 1:
        return {tr("Inspect the three masters, then select Calibration."),
                tr("Combining several frames makes a less noisy correction. Look at the "
                   "Subtracted column for the flat. Here each short flat has its master bias "
                   "subtracted first. For longer flats with noticeable dark current, use "
                   "matching flat darks instead."),
                false};
    case overview + 2:
        return {tr("Check the calibration path, then select Star Alignment."),
                tr("For each light, Starbench subtracts the matching master dark, including "
                   "its bias. It then divides by the master flat scaled to an average of one. "
                   "This corrects the dim corners before the stars move to new pixel positions."),
                false};
    case overview + 3:
        return {tr("Find the reference setting, then select Integration."),
                tr("The telescope shifted slightly between exposures. Automatic reference "
                   "selection picks one light as the grid for the others. Starbench matches "
                   "stars and resamples the images onto that grid so the stars stay sharp."),
                false};
    case overview + 4:
        return {tr("Review the stack settings, then select Check."),
                tr("Integration combines the aligned lights pixel by pixel. Weights give "
                   "better frames more influence. Rejection limits isolated outliers such as "
                   "a satellite trail. Averaging reduces random noise and reveals fainter gas."),
                false};
    case run_step:
        return {tr("Read the findings, then click Run at the bottom right."),
                tr("Check the available disk space and look for missing calibration frames. "
                   "A problem blocks the run. A warning calls for a decision. For your own "
                   "images, check the output folder before starting."),
                false};
    default:
        return {tr("Check the Integration report, then click Open Results."),
                tr("Select the integration step in the run list. Look for five combined lights "
                   "and compare their weights. Open Results loads the stack as a new image. "
                   "The first light stays open for comparison."),
                false};
    }
}

void LearningPanel::guide_stacking() {
    if (!stacking_) {
        mark(hint_);
        return;
    }
    auto& tool = *stacking_;
    auto& header = *stack_header_;
    const auto prompt = stacking_prompt();
    const auto title =
        tr("Step %1 of %2").arg(stage_ + 1).arg(run_step + 2) + QStringLiteral(" · ") + prompt.task;
    header.title->set_possible_texts({title});
    header.title->setText(title);
    header.explanation->set_possible_texts({prompt.feedback});
    header.explanation->setText(prompt.feedback);
    const bool ready = !tool.reading() && !tool.running();
    const bool example = ready && stage_ < overview;
    header.next->setVisible(example);
    header.back->setEnabled(ready && stage_ > 0 && stage_ <= run_step);
    header.picture->setVisible(example);
    tool.rail()->setEnabled(ready && !example);
    tool.run_button()->setVisible(stage_ == run_step && !tool.running());
    tool.preset_box()->setEnabled(false);
    for (int i = 0; i < static_cast<int>(PipelinePage::check); ++i)
        tool.page_widget(static_cast<PipelinePage>(i))->setEnabled(false);
    if (!ready) {
        mark(nullptr);
    } else if (example) {
        const auto n = static_cast<std::size_t>(stage_);
        header.picture->setPixmap(header.pictures[n]);
        header.picture->setAccessibleName(prompt.task);
        auto* frames = tool.frames_view();
        const auto index =
            std::ranges::find(pre::frame_kinds, series[n].kind) - pre::frame_kinds.begin();
        for (int i = 0; i < frames->topLevelItemCount(); ++i) {
            auto* item = frames->topLevelItem(i);
            item->setExpanded(true);
            for (int g = 0; g < item->childCount(); ++g)
                item->child(g)->setExpanded(i == index);
        }
        frames->scrollToItem(frames->topLevelItem(static_cast<int>(index)),
                             QAbstractItemView::PositionAtTop);
        mark(header.next);
    } else if (stage_ == run_step) {
        mark(tool.run_button());
    } else if (stage_ > run_step && tool.page() == PipelinePage::run) {
        mark(tool.findChild<QPushButton*>(QStringLiteral("open_results")));
    } else {
        if (stage_ == overview) {
            // The four group rows show the exposure times and filters side by side.
            tool.frames_view()->expandToDepth(0);
            tool.frames_view()->scrollToTop();
        }
        const auto page = stage_ < run_step ? pages[static_cast<std::size_t>(stage_ - overview)]
                                            : PipelinePage::run;
        auto* item = entry(tool.rail(), page);
        tool.rail()->scrollToItem(item);
        mark(tool.rail()->viewport(), nullptr, item);
    }
}

} // namespace starbench::app
