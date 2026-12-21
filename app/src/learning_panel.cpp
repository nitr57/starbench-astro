// SPDX-License-Identifier: GPL-3.0-or-later

#include "learning_panel.h"

#include "display_stretch_window.h"
#include "export_dialog.h"
#include "floating_process_window.h"
#include "icons.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "panel_dock.h"
#include "pipeline_window.h"
#include "process_window.h"
#include "selection_menu.h"
#include "settings.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "tutorial_mark.h"

#include <QAction>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace starbench::app {

// A child of the actual control, including in floating windows and menus. The frame moves
// with its parent and takes neither mouse events nor keyboard focus.
class TutorialMark final : public QWidget {
  public:
    explicit TutorialMark(QWidget& parent) : QWidget(&parent) {
        setObjectName(QStringLiteral("learning_mark"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(parent.rect());
        parent.installEventFilter(this);
    }

    void point_to(QAction* action, QTreeWidgetItem* row = nullptr) {
        if (row) {
            if (!tree_) {
                tree_ = row->treeWidget();
                connect(tree_->verticalScrollBar(), &QScrollBar::valueChanged, this,
                        [this] { place(); });
            }
            row_ = tree_->indexFromItem(row);
        }
        action_ = action;
        place();
        raise();
        show();
    }

  protected:
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) {
            place();
        }
        return false;
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        paint_tutorial_mark(painter, rect());
    }

  private:
    void place() {
        QWidget* host = parentWidget();
        if (tree_) {
            setGeometry(tree_->visualRect(row_));
        } else if (auto* bar = qobject_cast<QMenuBar*>(host)) {
            setGeometry(bar->actionGeometry(action_));
        } else if (auto* menu = qobject_cast<QMenu*>(host)) {
            setGeometry(menu->actionGeometry(action_));
        } else {
            setGeometry(host->rect());
        }
    }

    QPointer<QAction> action_;
    QPointer<QTreeWidget> tree_;
    QPersistentModelIndex row_;
};

namespace {

struct LessonInfo {
    Lesson lesson;
    QString id;
    QString title;
    QString description;
    int steps = 4;
};

const std::array<LessonInfo, 8>& lessons() {
    static const std::array<LessonInfo, 8> entries{
        {{Lesson::navigation, QStringLiteral("navigation"),
          LearningPanel::tr("Navigating the image"),
          LearningPanel::tr(
              "Zoom in on a pair of stars, pan across the nebula and return to the whole image."),
          3},
         {Lesson::image_strip, QStringLiteral("image_strip"),
          LearningPanel::tr("Buttons on the image edge"),
          LearningPanel::tr(
              "Try the four view buttons, then use the name tab to duplicate and rename an image."),
          6},
         {Lesson::nebula, QStringLiteral("nebula"), LearningPanel::tr("Discover the nebula"),
          LearningPanel::tr(
              "Reveal a faint nebula, apply the display stretch and try Undo and Redo.")},
         {Lesson::preview, QStringLiteral("preview"),
          LearningPanel::tr("Your first process preview"),
          LearningPanel::tr(
              "Adjust the midtone, compare the preview with the original and apply the result.")},
         {Lesson::layers, QStringLiteral("layers"), LearningPanel::tr("Working with layers"),
          LearningPanel::tr(
              "Duplicate a layer and control its effect with blending, opacity and visibility."),
          5},
         {Lesson::masks, QStringLiteral("masks"), LearningPanel::tr("Understanding masks"),
          LearningPanel::tr(
              "Turn a selection into a mask, stretch the top layer and see how the mask keeps "
              "the sky dark."),
          10},
         {Lesson::histogram, QStringLiteral("histogram"),
          LearningPanel::tr("Reading the histogram"),
          LearningPanel::tr(
              "See how the black point clips shadows and how midtones reveal faint detail.")},
         {Lesson::stacking, QStringLiteral("stacking"),
          LearningPanel::tr("Preprocessing and stacking"),
          LearningPanel::tr("Explore lights, darks, bias frames and flats. Make masters, calibrate "
                            "the lights and stack five aligned exposures."),
          11}}};
    return entries;
}

const LessonInfo& info(Lesson lesson) { return lessons().at(static_cast<std::size_t>(lesson)); }

QString completion_key(Lesson lesson) {
    return QStringLiteral("tutorials/") + info(lesson).id + QStringLiteral("/completed");
}

bool stronger(const ImageView& view) {
    const auto& choice = view.display_stretch_choice();
    return choice.kind == DisplayStretchKind::automatic &&
           choice.automatic.background_target == strong_display_stretch.background_target &&
           choice.automatic.shadow_clipping == strong_display_stretch.shadow_clipping;
}

} // namespace

void LearningPanel::choose(MainWindow& window, LearningPanel* current,
                           const std::function<void(Lesson)>& start) {
    auto* dialog = new QDialog(&window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(QStringLiteral("tutorial_picker"));
    dialog->setWindowTitle(tr("Tutorials"));
    const auto& entries = lessons();
    const auto completed = [&window](Lesson lesson) {
        return window.settings().store().value(completion_key(lesson)).toBool();
    };
    const auto count = std::ranges::count_if(entries, completed, &LessonInfo::lesson);
    const auto pending = std::ranges::find_if_not(entries, completed, &LessonInfo::lesson);
    const auto suggested = current && current->image_ && !completed(current->lesson())
                               ? current->lesson()
                           : pending != entries.end() ? pending->lesson
                                                      : entries.front().lesson;
    auto* layout = new QVBoxLayout(dialog);
    layout->setSpacing(spacing::related);
    auto* caption = new QHBoxLayout;
    auto* title = new QLabel(tr("Fundamentals"), dialog);
    auto font = title->font();
    font.setWeight(QFont::DemiBold);
    title->setFont(font);
    caption->addWidget(title, 1);
    auto* total = new QLabel(tr("%1 of %2 completed").arg(count).arg(entries.size()), dialog);
    total->setObjectName(QStringLiteral("tutorial_count"));
    caption->addWidget(total);
    layout->addLayout(caption);
    auto* intro =
        new QLabel(tr("Practise on simulated images. Your own images stay open."), dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto* scroll = new QScrollArea(dialog);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* list = new QWidget(scroll);
    auto* grid = new QGridLayout(list);
    grid->setContentsMargins(0, 0, spacing::tight, 0);
    grid->setHorizontalSpacing(spacing::sections);
    grid->setVerticalSpacing(spacing::tight);
    grid->setColumnStretch(0, 1);
    scroll->setWidget(list);
    layout->addWidget(scroll, 1);
    int row = 0;
    QPushButton* primary = nullptr;
    for (const auto& entry : entries) {
        const auto lesson = entry.lesson;
        const bool done = completed(lesson);
        const bool resume = current && current->image_ && current->lesson() == lesson;
        auto* name =
            new QLabel(tr("%1. %2").arg(static_cast<int>(lesson) + 1).arg(entry.title), list);
        name->setFont(font);
        name->setWordWrap(true);
        auto* status = new QLabel(done     ? tr("Completed")
                                  : resume ? tr("In progress")
                                           : tr("Not completed"),
                                  list);
        status->setObjectName(entry.id + QStringLiteral("_status"));
        if (done) {
            auto* tick = new QLabel(list);
            tick->setPixmap(line_icon(Icon::check).pixmap(16, 16));
            grid->addWidget(tick, row, 1);
        }
        grid->addWidget(name, row, 0);
        grid->addWidget(status, row, 2, Qt::AlignRight);
        auto* description = new QLabel(entry.description, list);
        description->setWordWrap(true);
        grid->addWidget(description, row + 1, 0);
        auto* button = new QPushButton(resume ? tr("Continue")
                                       : done ? tr("Repeat")
                                              : tr("Start"),
                                       list);
        button->setObjectName(QStringLiteral("choose_") + entry.id);
        if (lesson == suggested) {
            primary = button;
            button->setDefault(true);
            set_button_look(*button, ButtonLook::primary);
        }
        button->setAccessibleName(button->text() + QStringLiteral(" · ") + entry.title);
        grid->addWidget(button, row + 1, 1, 1, 2);
        connect(button, &QPushButton::clicked, dialog, [dialog, start, lesson] {
            dialog->accept();
            start(lesson);
        });
        row += 2;
        if (&entry != &entries.back()) {
            auto* rule = new QFrame(list);
            rule->setFrameShape(QFrame::HLine);
            grid->addWidget(rule, row++, 0, 1, 3);
        }
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog->resize(580, 548);
    dialog->open();
    primary->setFocus();
    scroll->ensureWidgetVisible(primary);
}

LearningPanel::LearningPanel(MainWindow& window)
    : GuidedPanel(window, tr("Learn"), QStringLiteral("learning_dock"),
                  tr("Folds the tutorial away."), QSize(300, 380)) {
    auto* layout = new QVBoxLayout(this);
    const int pad = spacing::panel_padding;
    layout->setContentsMargins(pad, pad, pad, pad);
    layout->setSpacing(spacing::related);
    steps_->setAccessibleName(info(lesson()).title);
    layout->addWidget(steps_);
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* body = new QWidget(scroll);
    auto* text = new QVBoxLayout(body);
    text->setContentsMargins(0, 0, 0, 0);
    text->setSpacing(spacing::related);
    title_ = new QLabel(body);
    title_->setWordWrap(true);
    QFont font = title_->font();
    font.setWeight(QFont::DemiBold);
    title_->setFont(font);
    text->addWidget(title_);
    progress_ = new SteadyText(body);
    progress_->setObjectName(QStringLiteral("learning_progress"));
    progress_->set_least_lines(2);
    text->addWidget(progress_);
    task_ = new SteadyText(body);
    task_->setObjectName(QStringLiteral("learning_task"));
    text->addWidget(task_);
    feedback_ = new SteadyText(body);
    feedback_->setObjectName(QStringLiteral("learning_feedback"));
    text->addWidget(feedback_);
    text->addStretch();
    scroll->setWidget(body);
    layout->addWidget(scroll, 1);

    hint_ = new QPushButton(this);
    hint_->setObjectName(QStringLiteral("learning_hint"));
    layout->addWidget(hint_);
    auto* navigation = new QHBoxLayout;
    back_ = new QPushButton(tr("Back"), this);
    back_->setObjectName(QStringLiteral("learning_back"));
    next_ = new QPushButton(this);
    next_->setObjectName(QStringLiteral("learning_next"));
    set_button_look(*next_, ButtonLook::primary);
    // Keep navigation visible alongside optional controls such as Reset.
    next_mark_ = new TutorialMark(*next_);
    navigation->addWidget(back_);
    navigation->addWidget(next_, 1);
    layout->addLayout(navigation);
    next_lesson_ = new QPushButton(tr("Next tutorial"), this);
    next_lesson_->setObjectName(QStringLiteral("learning_next_lesson"));
    layout->addWidget(next_lesson_);
    connect(next_lesson_, &QPushButton::clicked, this,
            [this] { open(static_cast<Lesson>(static_cast<int>(lesson()) + 1)); });
    auto* actions = new QHBoxLayout;
    restart_ = new QPushButton(tr("Start again"), this);
    restart_->setObjectName(QStringLiteral("learning_restart"));
    restart_->setToolTip(tr("Opens a fresh simulation and leaves all open images in place."));
    auto* close = new QPushButton(tr("Close"), this);
    close->setObjectName(QStringLiteral("learning_close"));
    set_button_look(*restart_, ButtonLook::quiet);
    set_button_look(*close, ButtonLook::quiet);
    close_mark_ = new TutorialMark(*close);
    actions->addWidget(restart_);
    actions->addWidget(close);
    layout->addLayout(actions);
    connect(close, &QPushButton::clicked, dock_, &QWidget::hide);
    connect(restart_, &QPushButton::clicked, this, [this] { emit example_requested(false); });
    connect(hint_, &QPushButton::clicked, this, &LearningPanel::show_control);
    connect(next_, &QPushButton::clicked, this, &LearningPanel::advance);
    connect(back_, &QPushButton::clicked, this, [this] {
        if (basic() && stage_ > 0) {
            --stage_;
            view_task_done_ = false;
            refresh();
        } else if (page_ != Page::discover && page_ != Page::challenge) {
            page_ = static_cast<Page>(static_cast<int>(page_) - 1);
            refresh();
        }
    });
    connect(&window, &MainWindow::active_image_changed, this, &LearningPanel::refresh);
    // A display window opened during the lesson receives the new target after this panel.
    connect(&window, &MainWindow::active_image_changed, this, &LearningPanel::refresh,
            Qt::QueuedConnection);
    toggle_ = window.findChild<QAction*>(QStringLiteral("toggle_display_stretch"));
    adjust_ = window.findChild<QAction*>(QStringLiteral("display_stretch_window"));
    export_image_ = window.findChild<QAction*>(QStringLiteral("export_image"));
    for (auto* action : {toggle_, window.undo_action(), export_image_}) {
        if (action) {
            action->parent()->installEventFilter(this);
        }
    }
    watch(*window.layer_menu());
    watch(*window.selection_menu().menu());
    auto* bar = window.arrangement().tool_bars().front();
    for (auto* action : {window.undo_action(), window.redo_action()}) {
        if (auto* button = bar->widgetForAction(action)) {
            watch(*button);
        }
    }
    if (auto* stretch = window.display_stretch_window()) {
        watch(*stretch);
    }
    install(QSize(300, 380));
}

void LearningPanel::open(Lesson chosen) {
    show_guide();
    if (!image_ || chosen != lesson()) {
        selected_ = chosen;
        emit example_requested(false);
    } else if (!active()) {
        show_control();
    }
    refresh();
}

void LearningPanel::bind_practice(ImageWindow* image) {
    if (image_) {
        image_->set_stretch_guide(TitleButtonGuide::none);
        disconnect(&image_->strip(), nullptr, this, nullptr);
        disconnect(&image_->strip().tab(), nullptr, this, nullptr);
        image_->strip().tab().removeEventFilter(this);
    }
    bind(image);
    connect(&image->view(), &ImageView::view_changed, this, &LearningPanel::refresh);
    if (lesson() == Lesson::image_strip)
        watch_strip();
}

void LearningPanel::close_practice_process() {
    if (preview_) {
        auto* tool = preview_.data();
        preview_.clear();
        if (image_ && tool->pinned() && tool->target() == &image_->session()) {
            if (auto* frame = window_.floating_window_of(tool))
                frame->close();
            else if (auto* sub = window_.sub_window_of(tool))
                sub->close();
        }
    }
}

void LearningPanel::follow(ImageWindow* image, bool challenge) {
    close_practice_process();
    if (stacking_) {
        disconnect(stacking_, nullptr, this, nullptr);
        stacking_->close();
        stacking_.clear();
    }
    stacked_ = false;
    stack_problem_.clear();
    bind_practice(image);
    view_task_done_ = false;
    stage_ = 0;
    copy_name_.clear();
    // Keep the practice weights for checking the mask after the conversion.
    prepared_selection_ =
        lesson() == Lesson::masks ? image->session().document().selection()->image() : nullptr;
    page_ = challenge ? Page::challenge : Page::discover;
    title_->setText(info(lesson()).title);
    if (lesson() != lessons().back().lesson)
        next_lesson_->setToolTip(info(static_cast<Lesson>(static_cast<int>(lesson()) + 1)).title);
    steps_->setAccessibleName(title_->text());
    compared_ = applied_ = undone_ = restored_ = false;
    auto& session = image->session();
    if (basic()) {
        prepare_basic();
        refresh();
        return;
    }
    connect(&session, &ImageSession::step_finished, this,
            [this](QObject* owner, const StepResult& result) {
                if (!image_) {
                    return;
                }
                const auto position = image_->session().document().history_position();
                if (result.kind == StepResult::Kind::applied) {
                    // Only the display window's successful Apply counts, never a preview or
                    // a different edit with an identical history position.
                    if (position == 1) {
                        applied_ = qobject_cast<DisplayStretchWindow*>(owner) != nullptr;
                        undone_ = restored_ = false;
                        if (!applied_ && page_ == Page::undo) {
                            page_ = Page::apply;
                        }
                    }
                } else if (applied_ && position == 0 && result.kind == StepResult::Kind::undone) {
                    undone_ = true;
                    restored_ = false;
                } else if (undone_ && position == 1 && result.kind == StepResult::Kind::redone) {
                    restored_ = true;
                }
                refresh();
            });
    refresh();
}

void LearningPanel::refresh() {
    const bool active = this->active();
    const bool busy = image_ && image_->session().busy();
    const auto position = image_ ? image_->session().document().history_position() : 0;
    const bool on = active && image_->view().display_stretch();
    if (on && position == 0 && stronger(image_->view())) {
        compared_ = true;
    }

    QString task;
    QString feedback;
    QString hint = tr("Show the control");
    QString next = tr("Next");
    bool ready = false;
    const bool challenge = lesson() == Lesson::nebula && page_ >= Page::challenge;
    const int number = (basic() ? stage_ : static_cast<int>(page_)) + 1;
    const auto count = info(lesson()).steps;
    const QString label =
        challenge ? tr("Extra exercise") : tr("Step %1 of %2").arg(number).arg(count);
    set_progress(challenge ? count : number, count);
    progress_->setText(image_ ? tr("%1 · %2 (simulation)").arg(label, image_->session().name())
                              : label);
    if (!image_) {
        task = tr("The practice image was closed.");
        feedback = tr("Start again to open a fresh simulation.");
    } else if (!active) {
        task = tr("Paused. Another window is active.");
        feedback = tr("Return to the practice image before making any changes.");
        hint = tr("Return to practice image");
    } else if (basic()) {
        const auto prompt = basic_prompt();
        task = prompt.task;
        feedback = prompt.feedback;
        ready = prompt.ready;
        basic_control_ = prompt.control;
        basic_command_ = prompt.command;
        if (lesson() == Lesson::stacking)
            hint = tr("Open practice run");
        if (number == count)
            next = tr("Finish");
    } else if (position > (applied_ && !challenge ? 1U : 0U)) {
        task = tr("There are other edits on this image.");
        feedback = tr("Undo the extra steps or start again with a fresh simulation.");
        hint = tr("Show history");
    } else if (applied_ && position == 1 && page_ < Page::apply) {
        task = page_ == Page::discover
                   ? tr("Display Stretch brightens faint details on screen.")
                   : tr("Stronger reveals more of the nebula and the sky noise.");
        feedback = tr("You have already applied the stretch. Start again to try another view.");
        hint = tr("Show history");
        ready = true;
    } else if (page_ == Page::discover) {
        task = on ? tr("Look to the left of the bright pair of stars.")
                  : tr("Click Display Stretch in the image title bar or choose View › Display "
                       "Stretch.");
        feedback = on ? tr("Can you see the arc? Only the view changed. Try switching it off "
                           "and on again. No step was added to the history.")
                      : tr("The nebula is much fainter than the stars. A display stretch "
                           "brightens faint detail on screen.");
        ready = on;
    } else if (page_ == Page::compare) {
        auto* stretch = window_.display_stretch_window();
        task = stretch && stretch->isVisible() && stretch->target() == image_
                   ? tr("In Display Stretch, choose Stronger.")
                   : tr("Right-click Display Stretch in the image title bar or choose View › "
                        "Adjust Display Stretch… Then choose Stronger.");
        feedback = compared_ ? tr("The sky looks grainier too. Compare with Reset and keep "
                                  "the view you prefer.")
                             : tr("Watch both the edge of the nebula and the sky around it.");
        ready = on && compared_;
    } else if (page_ == Page::apply) {
        task = tr("In Display Stretch, check the image name and choose Apply to the Image.");
        feedback = tr("Watch the image and its history. What changes?");
        if (!on && position == 0) {
            feedback = tr("Switch Display Stretch on first.");
        } else if (auto* stretch = window_.display_stretch_window();
                   stretch && stretch->target() == image_ && !busy) {
            const QString problem = stretch->apply_problem();
            if (!problem.isEmpty()) {
                feedback = problem;
            }
        }
    } else if (page_ == Page::undo) {
        hint = tr("Show history");
        if (position == 0) {
            task = tr("Choose Edit › Redo.");
            feedback = on ? tr("The image has its original values again, and the display "
                               "stretch came back with the undo, so the picture looks the "
                               "same. Switch Display Stretch off to see the original values.")
                          : tr("The arc faded: the image has its original values again.");
        } else if (!restored_) {
            task = tr("Choose Edit › Undo. What do you expect to see?");
            feedback = tr("Follow the current position in the history.");
        } else {
            task = tr("The stretch is back in the image.");
            feedback = on ? tr("Switch Display Stretch off to check the result.")
                          : tr("The arc is visible with Display Stretch off. Start the next "
                               "tutorial, try the extra exercise or close the panel.");
            ready = !on;
            next = tr("New exercise");
        }
    } else if (page_ == Page::challenge) {
        task = tr("Find the arc in this new field. How could you share a bright PNG without "
                  "changing the image values?");
        feedback = tr("Try it on screen. You do not need to write a file.");
        next = tr("Show answer");
        ready = on;
    } else {
        task = tr("With Display Stretch on, choose File › Export…, PNG and As shown.");
        feedback = tr("The export uses the brightened view. The open image keeps its "
                      "original values. You can cancel the dialogue.");
        next = tr("Finish");
        ready = true;
    }
    if (active && page_ == Page::apply && applied_ && position == 1) {
        task = tr("The stretch is now a step in the history.");
        feedback = on ? tr("Switch Display Stretch off to check the result.")
                      : tr("The picture looks much the same. Display Stretch is off and the "
                           "image values have changed.");
        hint = tr("Show history");
        ready = !on;
    }
    const auto show = [](SteadyText* line, const QString& value) {
        if (line->text() != value) {
            line->set_possible_texts({value});
            line->setText(value);
        }
    };
    show(task_, task);
    show(feedback_, feedback);
    hint_->setText(hint);
    const bool show_hint =
        basic() ? !ready && !view_lesson() && !stacking_ : !challenge || position != 0;
    hint_->setVisible(image_ && (!active || show_hint));
    hint_->setEnabled(!busy);
    next_->setText(next);
    next_->setEnabled(ready && !busy);
    next_mark_->setVisible(next_->isEnabled());
    // The main lesson ends after Redo. The extra exercise has its own ending.
    const bool finished = next_->isEnabled() &&
                          (basic() ? number == count : page_ == Page::undo || page_ == Page::end);
    close_mark_->setVisible(finished);
    next_lesson_->setVisible(finished && lesson() != lessons().back().lesson);
    if (finished) {
        auto& store = window_.settings().store();
        const auto key = completion_key(lesson());
        if (!store.value(key).toBool())
            store.setValue(key, true);
    }
    back_->setEnabled(active && !busy &&
                      (basic() ? stage_ > 0 && lesson() != Lesson::stacking
                               : page_ != Page::discover && page_ != Page::challenge));
    restart_->setEnabled(!busy);
    guide();
}

void LearningPanel::watch(QWidget& widget) { widget.installEventFilter(this); }

bool LearningPanel::eventFilter(QObject* watched, QEvent* event) {
    if (isVisible() && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
        // Wait until the popup has its final geometry or the tool has finished closing.
        QTimer::singleShot(0, this, &LearningPanel::refresh);
    }
    return QWidget::eventFilter(watched, event);
}

void LearningPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    guide();
}

void LearningPanel::hideEvent(QHideEvent* event) {
    if (image_)
        image_->set_stretch_guide(TitleButtonGuide::none);
    mark(nullptr);
    QWidget::hideEvent(event);
}

void LearningPanel::mark(QWidget* widget, QAction* action, QTreeWidgetItem* row) {
    if (mark_ && mark_->parentWidget() != widget) {
        mark_->hide();
        mark_->deleteLater();
        mark_ = nullptr;
    }
    if (widget) {
        if (!mark_) {
            mark_ = new TutorialMark(*widget);
        }
        mark_->point_to(action, row);
    }
}

void LearningPanel::mark_command(QAction* action, QWidget* button) {
    auto* menu = action ? qobject_cast<QMenu*>(action->parent()) : nullptr;
    if (menu && menu->isVisible()) {
        mark(menu, action);
    } else if (button && button->isVisible()) {
        mark(button);
    } else if (menu && !window_.menuBar()->isNativeMenuBar()) {
        mark(window_.menuBar(), menu->menuAction());
    } else {
        mark(hint_->isVisible() ? hint_ : nullptr);
    }
}

void LearningPanel::guide() {
    if (!isVisible() || !image_ || image_->session().busy() ||
        window_.active_image_window() != image_) {
        if (image_)
            image_->set_stretch_guide(TitleButtonGuide::none);
        mark(nullptr);
        return;
    }
    auto* stretch = window_.display_stretch_window();
    const bool visible = stretch && stretch->isVisible() && stretch->target() == image_;
    if (basic()) {
        const bool toggle = lesson() == Lesson::histogram && !next_->isEnabled() &&
                            (!visible || basic_control_ == stretch->on_box());
        image_->set_stretch_guide(toggle ? TitleButtonGuide::highlight : TitleButtonGuide::none);
        guide_basic();
        return;
    }
    const auto position = image_->session().document().history_position();
    const bool on = image_->view().display_stretch();
    const bool extra = position > (applied_ && page_ < Page::challenge ? 1U : 0U);
    if (extra || (page_ == Page::undo && (!restored_ || position == 0))) {
        image_->set_stretch_guide(TitleButtonGuide::none);
        auto* action = position == 0 ? window_.redo_action() : window_.undo_action();
        mark_command(action, window_.arrangement().tool_bars().front()->widgetForAction(action));
        return;
    }
    if (page_ == Page::end && on) {
        image_->set_stretch_guide(TitleButtonGuide::none);
        if (auto* dialog = window_.findChild<ExportDialog*>(); dialog && dialog->isVisible()) {
            mark(dialog->as_shown_box());
        } else {
            mark_command(export_image_);
        }
        return;
    }
    // Left-click toggles the stretch. Right-click opens the adjustments. Once the tool
    // is open, point straight at the requested setting. Keep the title button in place
    // between steps so the user can toggle the view again even in a narrow window.
    const bool toggle = (position == 0 && !on) || (position == 1 && on && page_ >= Page::apply);
    const bool compare = position == 0 && page_ == Page::compare && !compared_;
    const bool apply = position == 0 && page_ == Page::apply;
    const bool highlight = toggle || (!visible && (compare || apply));
    image_->set_stretch_guide(highlight ? TitleButtonGuide::highlight
                                        : TitleButtonGuide::keep_visible);
    if (toggle) {
        mark_command(toggle_, visible ? stretch->on_box() : nullptr);
    } else if (compare || apply) {
        auto* button =
            visible ? (compare ? stretch->stronger_button() : stretch->apply_button()) : nullptr;
        mark_command(adjust_, button);
    } else if (position == 0 && page_ == Page::compare && visible && stronger(image_->view())) {
        mark(stretch->reset_button());
    } else {
        mark(nullptr);
    }
}

void LearningPanel::show_control() {
    if (!image_) {
        return;
    }
    if (window_.active_image_window() != image_) {
        if (auto* sub = window_.sub_window_of(image_); sub && sub->isMinimized()) {
            sub->showNormal();
        }
        window_.activate(image_);
    } else if (basic()) {
        show_basic_control();
        refresh();
    } else if (page_ == Page::undo || image_->session().document().history_position() > 0) {
        auto& panels = window_.arrangement();
        panels.show_panel(*panels.dock(QStringLiteral("history_dock")), true);
        guide();
    } else {
        auto* stretch = window_.open_display_stretch_window();
        QAbstractButton* control = stretch->apply_button();
        if (!image_->view().display_stretch() || page_ == Page::discover) {
            control = stretch->on_box();
        } else if (page_ == Page::compare) {
            control =
                stronger(image_->view()) ? stretch->reset_button() : stretch->stronger_button();
        }
        control->setFocus(Qt::TabFocusReason);
        mark(control);
    }
}

void LearningPanel::advance() {
    if (basic()) {
        if (stage_ + 1 == info(lesson()).steps) {
            dock_->hide();
        } else {
            ++stage_;
            view_task_done_ = false;
            if (lesson() == Lesson::masks) {
                if (stage_ == 2)
                    show_basic_control();
                if (stage_ == 4)
                    close_practice_process();
            }
            refresh();
        }
        return;
    }
    if (page_ == Page::undo) {
        emit example_requested(true);
        return;
    }
    if (page_ == Page::end) {
        dock_->hide();
        return;
    }
    page_ = static_cast<Page>(static_cast<int>(page_) + 1);
    refresh();
}

} // namespace starbench::app
