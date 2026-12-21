// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/background_model_check.h>

#include <QPointer>
#include <QWidget>

#include <memory>

class QCheckBox;
class QComboBox;
class QPushButton;

namespace starbench::app {

class GradientOverlay;
class ImageSession;
class ProcessWindow;
class SteadyText;

/// The grid belongs to one exact preview. A change discards it until the new fit arrives.
class GradientGrid : public QWidget {
    Q_OBJECT

  public:
    explicit GradientGrid(ProcessWindow& window);
    ~GradientGrid() override;
    void update_state();
    static QString advice(const GradientSamples& sample, bool flexible);

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void refresh();
    ProcessWindow& window_;
    QCheckBox* show_;
    QComboBox* channel_;
    QCheckBox* edit_;
    QPushButton* clear_;
    SteadyText* report_;
    QPointer<ImageSession> watched_;
    QPointer<GradientOverlay> overlay_;
};

} // namespace starbench::app
