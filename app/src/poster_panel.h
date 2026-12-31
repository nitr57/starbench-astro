// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/poster.h>
#include <starbench/process.h>

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QMenu;

namespace starbench::app {

class ImageView;
class PosterFeedback;
class ProcessWindow;

/// Mouse editing of the opening between the margins of Annotation. Only the settings
/// change. The normal preview or adjustment layer renders the result from the source.
class PosterPanel final : public QWidget {
    Q_OBJECT

  public:
    explicit PosterPanel(ProcessWindow& window);
    void update_state(const std::shared_ptr<const Image>& input, bool valid);

  protected:
    void hideEvent(QHideEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void fill_menu();
    void show_picture();
    void set_position(PixelPosition centre, double zoom, const PosterView* frame = nullptr,
                      bool final = true);
    std::optional<PosterView> measure(const ParameterSet* framing = nullptr) const;
    ImageMetadata header() const;
    ParameterSet field() const;

    ProcessWindow& window_;
    QMenu* menu_;
    QCheckBox* edit_;
    QPointer<ImageView> view_;
    QPointer<PosterFeedback> feedback_;
    bool active_ = false;
    std::weak_ptr<const Image> input_;
    struct Drag {
        PosterView view;
        QPointF press;
        ParameterSet before;
    };
    std::optional<Drag> drag_;
};

} // namespace starbench::app
