// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "clipping.h"
#include "histogram_plot.h"

#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <memory>
#include <optional>
#include <vector>

class QComboBox;
class QImage;
class QToolButton;

namespace starbench::app {

class ClippingBar;
class ImageSession;
struct ViewArea;
struct ComparisonGrid;

struct LiveResult {
    std::shared_ptr<const Image> image;
    std::shared_ptr<const SampleHistogram> histogram;
    std::vector<ClipCount> counts;
    std::vector<std::uint8_t> mask;
    std::shared_ptr<const ComparisonGrid> comparison;
    bool approximate = false;
};

/// One worker and one set of switches per image, shared by Curves, the dock and all views.
class LiveHistogram : public QObject {
    Q_OBJECT

  public:
    static LiveHistogram& of(ImageSession& session);
    void draw(QImage& frame, const ViewArea& area) const;
    [[nodiscard]] const LiveResult& result() const { return result_; }
    [[nodiscard]] ImageSession& session() const { return session_; }

  signals:
    void changed();
    void overlay_changed();

  private:
    friend class ClippingBar;
    explicit LiveHistogram(ImageSession& session);
    void watch();
    void unwatch(const ClippingBar& bar);
    void schedule();
    void start();
    void reset();
    [[nodiscard]] bool comparing() const;
    [[nodiscard]] std::optional<std::size_t> channel() const;

    ImageSession& session_;
    QTimer timer_;
    int watchers_ = 0;
    int channel_ = 0;
    bool only_new_ = false;
    // Each warning lasts while the bar that switched it on watches this image.
    const ClippingBar* low_ = nullptr;
    const ClippingBar* high_ = nullptr;
    bool running_ = false;
    bool pending_ = false;
    std::uint64_t epoch_ = 0;
    LiveResult result_;
    std::weak_ptr<const Image> mask_image_;
};

class ClippingBar : public QWidget {
    Q_OBJECT

  public:
    explicit ClippingBar(QWidget* parent);
    ~ClippingBar() override;
    void follow(ImageSession* session);
    [[nodiscard]] LiveHistogram* live() const { return live_.data(); }
    void set_counts(const std::vector<ClipCount>& counts, bool approximate);
    [[nodiscard]] QString summary() const { return summary_; }

  signals:
    void changed();

  protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void refresh();
    QPointer<LiveHistogram> live_;
    QToolButton* low_;
    QToolButton* high_;
    QToolButton* only_new_;
    QComboBox* channel_;
    QString summary_;
    bool watching_ = false;
};

[[nodiscard]] std::vector<ClipCount> clipping_counts(const SampleHistogram& histogram);

} // namespace starbench::app
