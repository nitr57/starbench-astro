// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPointer>
#include <QWidget>

class QProgressBar;

namespace starbench::app {

class ImageWindow;
class MainWindow;
class PanelDock;

/// A guided sequence belongs to an image. Lessons stay with their simulation, ordinary
/// workflows follow the active image. Only the concrete guide decides what completes a step.
class GuidedPanel : public QWidget {
  public:
    void show_guide();
    void bind(ImageWindow* image);
    void set_progress(int position, int count);

  protected:
    GuidedPanel(MainWindow& window, const QString& title, const QString& name, const QString& tip,
                QSize size);
    void install(QSize size);
    virtual void refresh() = 0;
    [[nodiscard]] bool active() const;
    MainWindow& window_;
    PanelDock* dock_ = nullptr;
    bool expanded_ = true;
    QPointer<ImageWindow> image_;
    QProgressBar* steps_;
};

} // namespace starbench::app
