// SPDX-License-Identifier: GPL-3.0-or-later

#include "live_comparison.h"

#include "frame_review_view.h"
#include "image_view.h"
#include "image_window.h"
#include "steady_text.h"
#include "style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

// Only a complete render covers the independent comparison viewport. While the quick pass
// covers part of a source view, use the last full result or the document until one arrives.
ImageView::Thumbnail source(const ImageWindow& window) {
    const auto shown = window.session().shown();
    ImageView::Thumbnail result;
    result.image = shown.image;
    result.transfers = shown.preview_result ? window.view().shown_display_stretch().transfers
                                            : window.view().document_display_stretch().transfers;
    return result;
}

} // namespace

// Frame Review supplies the common view geometry, gestures and first display buffer. The
// second conversion uses the same device-pixel rectangle. Moving the wipe just changes a clip.
class LiveComparison::View : public FrameReviewView {
  public:
    explicit View(QWidget* parent) : FrameReviewView(parent) {
        setObjectName(QStringLiteral("comparison_view"));
        setMouseTracking(true);
    }

    void show_pair(const ImageView::Thumbnail& a, const ImageView::Thumbnail& b) {
        if (picture().full != a.image || picture().transfers != a.transfers) {
            const bool resized =
                picture().width != a.image->width() || picture().height != a.image->height();
            ReviewPicture first;
            first.width = a.image->width();
            first.height = a.image->height();
            first.full = a.image;
            first.transfers = a.transfers;
            set_picture(std::move(first));
            if (resized) {
                zoom_to_fit();
            }
        }
        if (second_.image != b.image || second_.transfers != b.transfers) {
            second_ = b;
            update();
        }
    }

    void reset() {
        clear();
        second_ = {};
        frame_ = {};
        moving_ = false;
        unsetCursor();
    }

    void set_difference(bool on) {
        difference_ = on;
        moving_ = false;
        unsetCursor();
        update();
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), workspace_colour());
        if (picture().empty()) {
            return;
        }
        const double ratio = devicePixelRatioF();
        const QSize pixels = (QSizeF(size()) * ratio).toSize();
        if (pixels.isEmpty()) {
            return;
        }
        if (outside_ != workspace_colour().rgb() || ratio_ != ratio) {
            outside_ = workspace_colour().rgb();
            ratio_ = ratio;
            set_picture(picture());
        }
        const QPointF origin = centre() - QPointF(pixels.width(), pixels.height()) / 2 / scale();
        if (second_.size != pixels || second_.origin != origin || second_.scale != scale() ||
            second_.outside != outside_ || frame_.devicePixelRatio() != ratio) {
            second_.size = pixels;
            second_.origin = origin;
            second_.scale = scale();
            second_.outside = outside_;
            frame_ = second_.render();
            frame_.setDevicePixelRatio(ratio);
        }
        painter.drawImage(QPointF(), rendered());
        if (difference_) {
            // Difference on the image alone keeps the neutral workspace around it.
            const double factor = scale() / ratio;
            const QSizeF size(static_cast<double>(picture().width),
                              static_cast<double>(picture().height));
            painter.setClipRect(QRectF(-origin * factor, size * factor));
            painter.setCompositionMode(QPainter::CompositionMode_Difference);
            painter.drawImage(QPointF(), frame_);
            return;
        }

        const int x = divider();
        painter.save();
        painter.setClipRect(x, 0, width() - x, height());
        painter.drawImage(QPointF(), frame_);
        painter.restore();
        painter.fillRect(x - 1, 0, 3, height(), workspace_colour());
        painter.fillRect(x, 0, 1, height(), workspace_accent_colour());
        painter.setBrush(workspace_accent_colour());
        painter.setPen(workspace_colour());
        painter.drawEllipse(QPoint(x, height() / 2), 6, 6);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && over_divider(event->position())) {
            moving_ = true;
            setCursor(Qt::SplitHCursor);
            event->accept();
            return;
        }
        FrameReviewView::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (moving_) {
            move_divider(event->position().x());
            event->accept();
            return;
        }
        if (event->buttons() == Qt::NoButton) {
            setCursor(over_divider(event->position()) ? Qt::SplitHCursor : Qt::OpenHandCursor);
        }
        FrameReviewView::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (moving_ && event->button() == Qt::LeftButton) {
            moving_ = false;
            move_divider(event->position().x());
            event->accept();
            return;
        }
        FrameReviewView::mouseReleaseEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (!difference_ && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)) {
            move_divider(divider() + (event->key() == Qt::Key_Left ? -1 : 1));
            event->accept();
            return;
        }
        FrameReviewView::keyPressEvent(event);
    }

  private:
    int divider() const { return qRound(split_ * width()); }
    bool over_divider(QPointF point) const {
        return !difference_ && std::abs(point.x() - divider()) <= 8;
    }
    void move_divider(double x) {
        split_ = std::clamp(x / width(), 0.0, 1.0);
        update();
    }

    ImageView::Thumbnail second_;
    QImage frame_;
    double ratio_ = devicePixelRatioF();
    QRgb outside_ = workspace_colour().rgb();
    double split_ = 0.5;
    bool difference_ = false;
    bool moving_ = false;
};

LiveComparison::LiveComparison(QWidget* parent) : QWidget(parent) {
    setWindowTitle(tr("Live Comparison"));
    setObjectName(QStringLiteral("live_comparison"));
    setToolTip(tr("Compares the latest full images and previews with each window’s display "
                  "stretch, without mask or selection overlays."));
    auto* layout = new QVBoxLayout(this);
    inputs_ = new ImagePair(tr("Left"), tr("Right"), this);
    layout->addWidget(inputs_);

    view_ = new View(this);
    view_->setAccessibleName(tr("Live Comparison"));
    layout->addWidget(view_, 1);

    controls_ = new QWidget(this);
    auto* controls = new QHBoxLayout(controls_);
    controls->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(controls_);
    mode_ = new QComboBox(this);
    mode_->setObjectName(QStringLiteral("comparison_mode"));
    mode_->addItems({tr("Split View"), tr("Display Difference")});
    auto* label = new QLabel(tr("Mode"), this);
    label->setBuddy(mode_);
    controls->addWidget(label);
    controls->addWidget(mode_);
    controls->addStretch();
    auto* fit = new QPushButton(tr("Fit"), this);
    fit->setObjectName(QStringLiteral("fit"));
    controls->addWidget(fit);
    auto* actual = new QPushButton(tr("Actual Pixels"), this);
    actual->setObjectName(QStringLiteral("actual_pixels"));
    controls->addWidget(actual);
    hint_ = new SteadyText(this);
    hint_->set_least_lines(2);
    layout->addWidget(hint_);

    connect(fit, &QPushButton::clicked, view_, &View::zoom_to_fit);
    connect(actual, &QPushButton::clicked, view_, &View::zoom_actual_pixels);
    connect(mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
        view_->set_difference(index == 1);
        refresh();
    });
    connect(inputs_, &ImagePair::changed, this, &LiveComparison::refresh);
    refresh();
}

void LiveComparison::set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active) {
    inputs_->set_windows(windows, active);
}

ImagePair::ImagePair(const QString& first, const QString& second, QWidget* parent)
    : QWidget(parent) {
    auto* sources = new QHBoxLayout(this);
    sources->setContentsMargins(0, 0, 0, 0);
    const auto selector = [this, sources](const QString& name, const QString& label) {
        auto* box = new QComboBox(this);
        box->setObjectName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(8);
        auto* caption = new QLabel(label, this);
        caption->setBuddy(box);
        sources->addWidget(caption);
        sources->addWidget(box, 1);
        return box;
    };
    left_ = selector(QStringLiteral("left_image"), first);
    swap_ = new QPushButton(tr("Swap"), this);
    swap_->setToolTip(tr("Exchanges the two images."));
    sources->addWidget(swap_);
    right_ = selector(QStringLiteral("right_image"), second);

    connect(swap_, &QPushButton::clicked, this, [this] { choose(right(), left()); });
    connect(left_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index >= 0) {
            ImageWindow* window = windows_[static_cast<std::size_t>(index)];
            choose(window, window == right() ? left() : right());
        }
    });
    connect(right_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index >= 0) {
            ImageWindow* window = windows_[static_cast<std::size_t>(index)];
            choose(window == left() ? right() : left(), window);
        }
    });
    set_windows({}, nullptr);
}

ImageWindow* ImagePair::left() const { return a_.data(); }
ImageWindow* ImagePair::right() const { return b_.data(); }

void ImagePair::set_windows(const std::vector<ImageWindow*>& windows, ImageWindow* active) {
    const QSignalBlocker first(left_);
    const QSignalBlocker second(right_);
    left_->clear();
    right_->clear();
    windows_.assign(windows.begin(), windows.end());
    for (ImageWindow* window : windows) {
        const QString name = window->session().name();
        left_->addItem(name);
        right_->addItem(name);
    }

    const auto available = [&windows](ImageWindow* window) {
        return std::find(windows.begin(), windows.end(), window) != windows.end();
    };
    ImageWindow* a = available(left()) ? left() : nullptr;
    ImageWindow* b = available(right()) ? right() : nullptr;
    if (!a && !b && !windows.empty()) {
        a = available(active) ? active : windows.front();
    }
    const auto partner = [&windows](ImageWindow* other) {
        ImageWindow* fallback = nullptr;
        for (auto* candidate : windows) {
            if (candidate == other) {
                continue;
            }
            if (candidate->view().image_size() == other->view().image_size()) {
                return candidate;
            }
            if (!fallback) {
                fallback = candidate;
            }
        }
        return fallback;
    };
    if (!a && b) {
        a = partner(b);
    } else if (a && !b) {
        b = partner(a);
    }
    choose(a, b);
}

void ImagePair::choose(ImageWindow* a, ImageWindow* b) {
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    a_ = a;
    b_ = b;
    const auto follow = [this](QComboBox* box, ImageWindow* window) {
        const QSignalBlocker blocked(box);
        box->setEnabled(windows_.size() > 1);
        if (!window) {
            box->setCurrentIndex(-1);
            box->setToolTip({});
            return;
        }
        const auto it = std::find(windows_.begin(), windows_.end(), window);
        box->setCurrentIndex(static_cast<int>(it - windows_.begin()));
        box->setToolTip(window->session().name());
        connections_.push_back(
            connect(&window->session(), &ImageSession::shown_changed, this, &ImagePair::changed));
        connections_.push_back(
            connect(&window->view(), &ImageView::view_changed, this, &ImagePair::changed));
        // QWidget can emit destroyed while a guarded pointer still holds its address.
        // Invalidate this side before notifying either reader. MainWindow repopulates
        // both lists once the closed window has left the workspace.
        connections_.push_back(connect(window, &QObject::destroyed, this, [this, box] {
            if (box == left_) {
                a_.clear();
            } else {
                b_.clear();
            }
            const QSignalBlocker guard(box);
            box->setCurrentIndex(-1);
            box->setToolTip({});
            swap_->setEnabled(false);
            emit changed();
        }));
    };
    follow(left_, a);
    follow(right_, b);
    swap_->setEnabled(a && b);
    emit changed();
}

void LiveComparison::set_variants(std::shared_ptr<const Image> first,
                                  std::shared_ptr<const Image> second,
                                  const DisplayTransfer& common) {
    variants_ = true;
    inputs_->hide();
    setToolTip(tr("The variants share the same scale and top left pixel."));
    auto* stretch = new QCheckBox(tr("Use Left Display Stretch"), controls_);
    stretch->setToolTip(tr("Applies the stretch suggested for the left image to both variants."));
    controls_->layout()->addWidget(stretch);
    const auto show = [this, first, second, common](bool enabled) {
        ImageView::Thumbnail a;
        ImageView::Thumbnail b;
        a.image = first;
        b.image = second;
        if (enabled) {
            a.transfers.assign(display_channel_count(*first), common);
            b.transfers.assign(display_channel_count(*second), common);
        }
        view_->show_pair(a, b);
    };
    connect(stretch, &QCheckBox::toggled, this, show);
    show(false);
    refresh();
}

void LiveComparison::refresh() {
    const bool paired = left() && right() && left() != right();
    const bool ready =
        variants_ || (paired && left()->view().image_size() == right()->view().image_size());
    view_->setEnabled(ready);
    controls_->setEnabled(ready);
    if (!ready) {
        view_->reset();
        hint_->setText(paired ? tr("Choose images with the same width and height in pixels.")
                              : tr("Open two images to compare them."));
        return;
    }
    if (!variants_)
        view_->show_pair(source(*left()), source(*right()));
    hint_->setText(mode_->currentIndex() == 0
                       ? tr("Drag the divider or use the arrow keys to move it. Drag the image "
                            "to pan and turn the wheel to zoom.")
                       : tr("Absolute difference per channel after display stretch and zoom. "
                            "Black means the displayed colours match."));
}

} // namespace starbench::app
