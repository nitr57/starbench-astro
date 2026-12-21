// SPDX-License-Identifier: GPL-3.0-or-later

#include "stack_analysis.h"

#include "background.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "form_layout.h"
#include "numbers.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/stack_analysis.h>

#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>

#include <cmath>
#include <utility>

namespace starbench::app {

StackAnalysis::StackAnalysis(bool comet, QThreadPool& pool, Publish publish)
    : comet_(comet), pool_(pool), publish_(std::move(publish)), controls_(new QWidget(this)),
      files_(new QListWidget(controls_)), run_(new QPushButton(tr("Stack"), this)),
      cancel_(new QPushButton(tr("Cancel"), this)), progress_(new QProgressBar(this)),
      status_(new SteadyText(this)) {
    setWindowTitle(comet_ ? tr("Comet Stacking") : tr("Split Stack"));
    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addWidget(controls_, 1);
    auto* form = new QVBoxLayout(controls_);
    form_layout::set_row(*form);
    auto* instructions = new QLabel(
        comet_ ? tr("Add at least three lights registered on the stars, in time order at equal "
                    "intervals. Drag rows to reorder. Use matching exposures and backgrounds.")
               : tr("Add at least two registered lights in time order. Drag rows to reorder. "
                    "The odd and even frames are averaged separately without normalisation. "
                    "Their signed difference is odd minus even."),
        controls_);
    instructions->setWordWrap(true);
    form->addWidget(instructions);
    files_->setObjectName(QStringLiteral("frames"));
    files_->setAccessibleName(tr("Registered lights"));
    files_->setDragDropMode(QAbstractItemView::InternalMove);
    files_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    form->addWidget(files_, 1);
    auto* actions = new QHBoxLayout;
    form_layout::set_row(*actions);
    form->addLayout(actions);
    auto* add = new QPushButton(tr("Add Lights…"), controls_);
    add->setObjectName(QStringLiteral("add_files"));
    auto* remove = new QPushButton(tr("Remove"), controls_);
    auto* clear = new QPushButton(tr("Clear"), controls_);
    actions->addWidget(add);
    actions->addStretch();
    actions->addWidget(remove);
    actions->addWidget(clear);
    remove->setEnabled(false);
    clear->setEnabled(false);
    connect(files_, &QListWidget::itemSelectionChanged, this,
            [this, remove] { remove->setEnabled(!files_->selectedItems().isEmpty()); });
    connect(add, &QPushButton::clicked, this, [this] {
        const auto paths =
            file_dialogs::open_files(this, tr("Add Registered Lights"), {}, image_files_filter());
        QSet<QString> existing;
        for (int i = 0; i < files_->count(); ++i) {
            existing.insert(files_->item(i)->data(Qt::UserRole).toString());
        }
        for (const auto& path : paths) {
            const QFileInfo file(path);
            QString key = file.canonicalFilePath();
            if (key.isEmpty()) {
                key = file.absoluteFilePath();
            }
            if (!existing.contains(key)) {
                auto* item = new QListWidgetItem(file.fileName(), files_);
                item->setData(Qt::UserRole, key);
                item->setToolTip(key);
                existing.insert(key);
            }
        }
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        for (auto* item : files_->selectedItems()) {
            delete item;
        }
    });
    connect(clear, &QPushButton::clicked, files_, &QListWidget::clear);
    const auto refresh = [this, clear] {
        clear->setEnabled(files_->count() > 0);
        update_state();
    };
    connect(files_->model(), &QAbstractItemModel::rowsInserted, this, refresh);
    connect(files_->model(), &QAbstractItemModel::rowsRemoved, this, refresh);
    connect(files_->model(), &QAbstractItemModel::rowsMoved, this, refresh);
    connect(files_->model(), &QAbstractItemModel::modelReset, this, refresh);
    if (comet_) {
        auto* tip = new QLabel(
            tr("Enter the comet centre in pixels from the top left (0, 0). The comet must move "
               "far enough to leave each pixel clear in most frames. Its path is treated as "
               "straight. The combined image places it at the midpoint."),
            controls_);
        tip->setWordWrap(true);
        form->addWidget(tip);
        auto* grid = new QGridLayout;
        form_layout::set_grid(*grid, 2);
        grid->setColumnStretch(4, 1);
        form->addLayout(grid);
        for (std::size_t i = 0; i < endpoints_.size(); ++i) {
            const int row = static_cast<int>(i / 2);
            const int col = i % 2 == 0 ? 1 : 3;
            const auto label = row == 0 ? tr("First frame") : tr("Last frame");
            const auto axis = col == 1 ? tr("X") : tr("Y");
            if (col == 1) {
                grid->addWidget(new QLabel(label, controls_), row, 0);
            }
            grid->addWidget(new QLabel(axis, controls_), row, col);
            auto* field = new DecimalSpinBox(controls_);
            field->setObjectName(QStringLiteral("endpoint_%1").arg(i));
            field->setAccessibleName(label + QStringLiteral(" ") + axis);
            field->setRange(0, 10000000);
            field->setDecimals(2);
            field->setFont(fixed_width_font(font()));
            grid->addWidget(field, row, col + 1);
            endpoints_[i] = field;
            connect(field, &QDoubleSpinBox::valueChanged, this, &StackAnalysis::update_state);
        }
    }
    status_->set_least_lines(2);
    layout->addWidget(status_);
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    run_->setObjectName(QStringLiteral("stack"));
    cancel_->setObjectName(QStringLiteral("cancel"));
    set_button_look(*run_, ButtonLook::primary);
    progress_->setRange(0, progress_steps);
    row->addWidget(progress_, 1);
    row->addWidget(cancel_);
    row->addWidget(run_);
    layout->addLayout(row);
    connect(run_, &QPushButton::clicked, this, &StackAnalysis::start);
    connect(cancel_, &QPushButton::clicked, this, [this] {
        stop_->store(true);
        cancel_->setEnabled(false);
        status_->setText(tr("Cancelling…"));
    });
    update_state();
}

StackAnalysis::~StackAnalysis() {
    if (stop_) {
        stop_->store(true);
    }
}

void StackAnalysis::update_state() {
    const bool running = stop_ != nullptr;
    controls_->setEnabled(!running);
    progress_->setVisible(running);
    cancel_->setVisible(running);
    cancel_->setEnabled(running);
    const int count = files_->count();
    const bool still = comet_ && endpoints_[0]->value() == endpoints_[2]->value() &&
                       endpoints_[1]->value() == endpoints_[3]->value();
    run_->setEnabled(!running && !still && count >= (comet_ ? 3 : 2));
    status_->setText(running  ? tr("Stacking %1 frames…").arg(count)
                     : still  ? tr("Enter two different comet positions.")
                     : comet_ ? tr("%1 frames · Stars, comet and combined image").arg(count)
                              : tr("Odd frames %1 · Even frames %2 · Signed difference")
                                    .arg((count + 1) / 2)
                                    .arg(count / 2));
}

void StackAnalysis::start() {
    std::vector<std::filesystem::path> paths;
    for (int i = 0; i < files_->count(); ++i) {
        paths.push_back(to_path(files_->item(i)->data(Qt::UserRole).toString()));
    }
    std::optional<CometTrack> track;
    if (comet_) {
        track = CometTrack{endpoints_[0]->value(), endpoints_[1]->value(), endpoints_[2]->value(),
                           endpoints_[3]->value()};
    }
    stop_ = std::make_shared<std::atomic<bool>>(false);
    progress_->setValue(0);
    update_state();
    auto cautions = std::make_shared<QStringList>();
    run_in_background<std::shared_ptr<AnalysedStack>>(
        pool_, this,
        [paths = std::move(paths), track, cautions,
         stop = stop_](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.progress = progress;
            context.cancel = stop.get();
            context.cautions = [cautions](std::string_view text) {
                cautions->append(to_qstring(text));
            };
            return std::make_shared<AnalysedStack>(analyse_stack(paths, track, context));
        },
        [this, cautions](Outcome<std::shared_ptr<AnalysedStack>> outcome) {
            const bool cancelled = stop_->load();
            stop_.reset();
            update_state();
            if (cancelled) {
                status_->setText(tr("Stacking cancelled."));
                return;
            }
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                status_->setText(failure_message(*failure));
                return;
            }
            auto& images = *std::get<std::shared_ptr<AnalysedStack>>(outcome);
            status_->setText(comet_
                                 ? tr("Stars, comet and combined image created.")
                                 : tr("Both stacks and their difference created. RMS difference %1")
                                       .arg(number_locale().toString(images.rms, 'g', 6)));
            if (!cautions->isEmpty())
                status_->setText(status_->text() + QLatin1Char('\n') +
                                 cautions->join(QLatin1Char('\n')));
            publish_(std::make_shared<Image>(std::move(images.first)),
                     comet_ ? tr("Stars") : tr("Odd frames"));
            publish_(std::make_shared<Image>(std::move(images.second)),
                     comet_ ? tr("Comet") : tr("Even frames"));
            publish_(std::make_shared<Image>(std::move(images.result)),
                     comet_ ? tr("Stars and comet") : tr("Odd minus even"));
        },
        [this](double fraction) {
            progress_->setValue(static_cast<int>(std::lround(progress_steps * fraction)));
        });
}

} // namespace starbench::app
