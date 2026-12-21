// SPDX-License-Identifier: GPL-3.0-or-later

// Two open images at one zoom and position, independent of their own windows' positions.
// Compare the displayed colours after each window's stretch. No overlays, edits or history.

#pragma once

#include <starbench/display.h>

#include <QPointer>
#include <QWidget>

#include <memory>
#include <vector>

class QComboBox;
class QPushButton;

namespace starbench::app {

class ImageWindow;
class SteadyText;

class ImagePair : public QWidget {
    Q_OBJECT

  public:
    ImagePair(const QString& first, const QString& second, QWidget* parent);

    /// Called when images open, close or change name. Keep the chosen pair while both are
    /// available. Start with the active image and prefer a partner of the same size.
    void set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active);

    [[nodiscard]] ImageWindow* left() const;
    [[nodiscard]] ImageWindow* right() const;

  signals:
    /// Either source or its displayed content changed, including the display stretch.
    void changed();

  private:
    void choose(ImageWindow* a, ImageWindow* b);

    std::vector<QPointer<ImageWindow>> windows_;
    std::vector<QMetaObject::Connection> connections_;
    QPointer<ImageWindow> a_;
    QPointer<ImageWindow> b_;
    QComboBox* left_;
    QComboBox* right_;
    QPushButton* swap_;
};

class LiveComparison : public QWidget {
    Q_OBJECT

  public:
    explicit LiveComparison(QWidget* parent = nullptr);
    void set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active);

    /// Compare stored composites without opening two extra images. Both use the same
    /// optional transfer and the same pixel coordinates relative to the top left.
    void set_variants(std::shared_ptr<const Image> first, std::shared_ptr<const Image> second,
                      const DisplayTransfer& common);

    [[nodiscard]] ImageWindow* left() const { return inputs_->left(); }
    [[nodiscard]] ImageWindow* right() const { return inputs_->right(); }

  private:
    class View;
    void refresh();

    bool variants_ = false;
    ImagePair* inputs_;
    QWidget* controls_;
    QComboBox* mode_;
    View* view_;
    SteadyText* hint_;
};

} // namespace starbench::app
