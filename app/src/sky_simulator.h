// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/display.h>

#include <QWidget>

#include <array>
#include <atomic>
#include <memory>

class QCheckBox;
class QSlider;
class QThreadPool;

namespace starbench::app {

class FrameReviewView;
class MainWindow;
class SteadyText;

/// A fixed, reduced view of one image and its smooth per-channel background.
struct SkySimulation {
    Image original;
    Image sky;

    /// Fractions of the fitted horizontal slope, vertical slope, curvature and mean sky
    /// remaining. All ones leave the image unchanged.
    [[nodiscard]] Image simulate(const std::array<double, 4>& factors, bool sky_only) const;
};

[[nodiscard]] SkySimulation fit_sky_preview(const Image& image, const std::atomic<bool>& cancel);

class SkySimulator : public QWidget {
    Q_OBJECT
  public:
    SkySimulator(MainWindow& owner, QThreadPool& pool);
    ~SkySimulator() override;

  private:
    void refresh();
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::shared_ptr<SkySimulation> fit_;
    std::vector<DisplayTransfer> transfers_;
    FrameReviewView* view_;
    SteadyText* status_;
    QCheckBox* sky_only_;
    std::array<QSlider*, 4> sliders_{};
};

} // namespace starbench::app
