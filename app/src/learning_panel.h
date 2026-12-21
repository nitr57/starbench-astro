// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "guided_panel.h"

#include <QPointer>
#include <QWidget>

#include <functional>
#include <memory>

class QAction;
class QLabel;
class QProgressBar;
class QTreeWidgetItem;
class QPushButton;

namespace starbench {
class Image;
}

namespace starbench::app {

enum class Lesson { navigation, image_strip, nebula, preview, layers, masks, histogram, stacking };

class PipelineWindow;
class StackingHeader;
class ImageWindow;
class MainWindow;
class PanelDock;
class SteadyText;
class TutorialMark;
class ProcessWindow;
struct RenderedDocument;

/// A guided exercise on a generated image. Navigation changes only the instructions.
class LearningPanel final : public GuidedPanel {
    Q_OBJECT

  public:
    explicit LearningPanel(MainWindow& window);
    static void choose(MainWindow& window, LearningPanel* current,
                       const std::function<void(Lesson)>& start);
    void open(Lesson lesson);
    void follow(ImageWindow* image, bool challenge);
    void image_duplicated(ImageWindow* source, ImageWindow* copy);
    [[nodiscard]] RenderedDocument practice_image(bool challenge) const;
    /// Follow a tool or dialogue even when opened outside the panel.
    void watch(QWidget& widget);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  signals:
    void example_requested(bool challenge);

  private:
    void refresh() override;
    void show_control();
    void advance();
    void guide();
    void mark(QWidget* widget, QAction* action = nullptr, QTreeWidgetItem* row = nullptr);
    void mark_command(QAction* action, QWidget* button = nullptr);

    enum class Page { discover, compare, apply, undo, challenge, end };
    [[nodiscard]] Lesson lesson() const { return selected_; }
    [[nodiscard]] bool basic() const { return selected_ != Lesson::nebula; }
    [[nodiscard]] bool view_lesson() const {
        return selected_ == Lesson::navigation || selected_ == Lesson::image_strip;
    }
    struct Prompt {
        QString task;
        QString feedback;
        bool ready;
        QWidget* control = nullptr;
        QAction* command = nullptr;
    };
    void prepare_basic();
    void close_practice_process();
    void bind_practice(ImageWindow* image);
    void watch_strip();
    void show_basic_control();
    [[nodiscard]] Prompt basic_prompt() const;
    [[nodiscard]] Prompt navigation_prompt() const;
    [[nodiscard]] Prompt strip_prompt() const;
    [[nodiscard]] Prompt preview_prompt() const;
    [[nodiscard]] Prompt layer_prompt() const;
    [[nodiscard]] Prompt mask_prompt() const;
    [[nodiscard]] Prompt masked_stretch_prompt() const;
    [[nodiscard]] Prompt histogram_prompt() const;
    void guide_basic();
    void open_stacking();
    void guide_stacking();
    [[nodiscard]] Prompt stacking_prompt() const;
    QPointer<PipelineWindow> stacking_;
    QPointer<StackingHeader> stack_header_;
    QString stack_problem_;
    bool stacked_ = false;
    Lesson selected_ = Lesson::navigation;
    int stage_ = 0;
    bool view_task_done_ = false;
    QString copy_name_;
    std::shared_ptr<const Image> prepared_selection_;
    QPointer<ProcessWindow> preview_;
    QPointer<QWidget> basic_control_;
    QPointer<QAction> basic_command_;

    Page page_ = Page::discover;
    bool compared_ = false;
    bool applied_ = false;
    bool undone_ = false;
    bool restored_ = false;
    QAction* toggle_;
    QAction* adjust_;
    QAction* export_image_;
    QPointer<TutorialMark> mark_;
    QLabel* title_;
    QPushButton* next_lesson_;
    SteadyText* progress_;
    SteadyText* task_;
    SteadyText* feedback_;
    QPushButton* hint_;
    QPushButton* next_;
    TutorialMark* next_mark_;
    TutorialMark* close_mark_;
    QPushButton* back_;
    QPushButton* restart_;
};

} // namespace starbench::app
