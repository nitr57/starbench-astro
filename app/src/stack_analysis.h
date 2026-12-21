// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>

#include <QWidget>

#include <array>
#include <atomic>
#include <functional>
#include <memory>

class QDoubleSpinBox;
class QListWidget;
class QProgressBar;
class QPushButton;
class QThreadPool;

namespace starbench::app {

class SteadyText;

class StackAnalysis final : public QWidget {
    Q_OBJECT

  public:
    using Publish = std::function<void(std::shared_ptr<Image>, QString)>;
    StackAnalysis(bool comet, QThreadPool& pool, Publish publish);
    ~StackAnalysis() override;

  private:
    void update_state();
    void start();

    bool comet_;
    QThreadPool& pool_;
    Publish publish_;
    QWidget* controls_;
    QListWidget* files_;
    std::array<QDoubleSpinBox*, 4> endpoints_{};
    QPushButton* run_;
    QPushButton* cancel_;
    QProgressBar* progress_;
    SteadyText* status_;
    std::shared_ptr<std::atomic<bool>> stop_;
};

} // namespace starbench::app
