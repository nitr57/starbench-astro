// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/background_model_check.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <QPointer>
#include <QString>
#include <QWidget>

#include <atomic>
#include <memory>
#include <optional>

class QCheckBox;
class QComboBox;
class QPushButton;

namespace starbench::app {

class GradientOverlay;
class ImageSession;
class ProcessWindow;
class SteadyText;

/// The grid belongs to one exact preview, or, in a window bound to an adjustment layer, to what
/// the layer's process finds with the settings of the window in what the layer receives
/// (layer_input.h). The render of the image gives no findings where its cache holds the layer, so
/// the process runs once more for the grid, on a thread of the global pool and only while the grid
/// is shown. A change discards the grid until the new fit arrives.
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
    using Fit = std::shared_ptr<const GradientRemovalFindings>;

    void refresh();
    /// Makes layer_fit_ the fit of the bound layer, or starts it.
    void follow_layer();
    void drop_layer_fit();
    ProcessWindow& window_;
    QCheckBox* show_;
    QComboBox* channel_;
    QCheckBox* edit_;
    QPushButton* clear_;
    SteadyText* report_;
    QPointer<ImageSession> watched_;
    QPointer<GradientOverlay> overlay_;
    /// For a bound window: the fit of these settings to this input, or why there is none; while
    /// it is computed, cancel_ stops it.
    Fit layer_fit_;
    QString layer_problem_;
    std::weak_ptr<const Image> fitted_input_;
    std::optional<ParameterSet> fitted_parameters_;
    std::shared_ptr<std::atomic<bool>> cancel_;
};

} // namespace starbench::app
