// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPointer>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QComboBox;
class QProgressBar;
class QPushButton;
class QThreadPool;

namespace starbench {

class Image;

namespace app {

class DecimalSpinBox;
class ImageWindow;
class SteadyText;

/// HDR Composition and PSF Matching operate on the composites of open documents. Each
/// publishes a new image, leaving its inputs, their display settings and their history alone.
class ChannelMatching : public QWidget {
    Q_OBJECT

  public:
    ChannelMatching(bool hdr, QThreadPool& pool,
                    std::function<void(std::shared_ptr<Image>, QString)> publish);
    ~ChannelMatching() override;

    void set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active);

  private:
    void refresh();
    [[nodiscard]] ImageWindow* selected(const QComboBox& box) const;
    [[nodiscard]] QString problem() const;
    void update_state();
    void apply();

    bool hdr_;
    QThreadPool& pool_;
    std::function<void(std::shared_ptr<Image>, QString)> publish_;
    std::vector<QPointer<ImageWindow>> windows_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    QComboBox* source_ = nullptr;
    QComboBox* shorter_ = nullptr;
    DecimalSpinBox* start_ = nullptr;
    DecimalSpinBox* end_ = nullptr;
    QProgressBar* progress_ = nullptr;
    SteadyText* message_ = nullptr;
    QPushButton* make_ = nullptr;
    QPushButton* stop_ = nullptr;
};

} // namespace app
} // namespace starbench
