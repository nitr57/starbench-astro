// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QPushButton;

namespace starbench::app {

class FaintStarOverlay;
class ImageSession;
class ProcessWindow;
class SteadyText;

/// The overlay follows the exact preview of a single target layer.
class FaintStarPanel : public QWidget {
    Q_OBJECT

  public:
    explicit FaintStarPanel(ProcessWindow& window);
    ~FaintStarPanel() override;
    void update_state();

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void refresh();
    ProcessWindow& window_;
    QCheckBox* show_;
    QComboBox* mode_;
    QPushButton* clear_;
    SteadyText* report_;
    QPointer<ImageSession> watched_;
    QPointer<FaintStarOverlay> overlay_;
};

} // namespace starbench::app
