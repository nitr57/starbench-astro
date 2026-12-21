// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>

#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <array>
#include <atomic>
#include <memory>
#include <optional>

class QCheckBox;
class QPushButton;
class QThreadPool;

namespace starbench::app {

class BusyIndicator;
class ImageSession;
class MainWindow;
class SteadyText;

struct ExposurePlan {
    double snr_factor;
    double extra_seconds;
};

[[nodiscard]] ExposurePlan plan_exposure(double current, double extra, double target_factor);
[[nodiscard]] std::optional<double> exposure_seconds(const ImageMetadata& metadata);

class ExposureAnalysis : public QWidget {
    Q_OBJECT
  public:
    explicit ExposureAnalysis(MainWindow& owner);
};

struct QualityFigures {
    double noise;
    double fwhm;
    std::size_t high;
    std::size_t low;
    std::size_t valid;
};

[[nodiscard]] QualityFigures measure_quality(const Image& image, const std::atomic<bool>& cancel);

/// A locked reference keeps its measurements across images without retaining any pixels.
class QualityMonitor : public QWidget {
    Q_OBJECT
  public:
    QualityMonitor(MainWindow& owner, QThreadPool& pool);
    ~QualityMonitor() override;

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void follow(ImageSession* session);
    void update_source();
    void set_reference(std::optional<QualityFigures> figures);
    void schedule();
    void measure();
    void display(std::size_t column, const std::optional<QualityFigures>& figures);
    void display_difference();

    QThreadPool& pool_;
    QPointer<ImageSession> session_;
    QPointer<ImageSession> reference_session_;
    QTimer timer_;
    std::shared_ptr<std::atomic<bool>> running_;
    std::optional<QualityFigures> reference_;
    std::optional<QualityFigures> current_;
    std::array<std::array<SteadyText*, 4>, 2> cells_{};
    std::array<SteadyText*, 4> differences_{};
    SteadyText* reference_name_;
    SteadyText* current_name_;
    BusyIndicator* busy_;
    SteadyText* status_;
    QPushButton* keep_;
    QCheckBox* lock_;
};

} // namespace starbench::app
