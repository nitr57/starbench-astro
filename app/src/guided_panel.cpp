// SPDX-License-Identifier: GPL-3.0-or-later

#include "guided_panel.h"

#include "icons.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "panel_dock.h"
#include "small_widgets.h"
#include "spacing.h"
#include "style.h"

#include <QPainter>
#include <QProgressBar>

#include <algorithm>

namespace starbench::app {
namespace {

class GuideSteps final : public QProgressBar {
  public:
    explicit GuideSteps(QWidget* parent) : QProgressBar(parent) {
        setRange(0, 1);
        setTextVisible(false);
        setFixedHeight(spacing::step_1);
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        if (maximum() > width() / (spacing::tight + 1)) {
            painter.fillRect(rect(), border_colour());
            painter.fillRect(0, 0, width() * value() / maximum(), height(), accent_colour());
            return;
        }
        const int stride = width() + spacing::tight;
        for (int i = 0; i < maximum(); ++i) {
            const int left = i * stride / maximum();
            const int right = (i + 1) * stride / maximum() - spacing::tight;
            painter.fillRect(left, 0, right - left, height(),
                             i < value() ? accent_colour() : border_colour());
        }
    }
};

} // namespace

GuidedPanel::GuidedPanel(MainWindow& window, const QString& title, const QString& name,
                         const QString& tip, QSize size)
    : QWidget(&window), window_(window) {
    auto* header = new PanelHeader(title, Icon::chevron_right, this);
    header->setToolTip(tip);
    dock_ = new PanelDock(title, name, *this, *header,
                          {[this] { return expanded_; },
                           [this](bool on) {
                               expanded_ = on;
                               dock_->update_fold();
                           }},
                          size, window);
    connect(header, &QAbstractButton::clicked, this, [this] { dock_->set_folded(expanded_); });
    steps_ = new GuideSteps(this);
}

void GuidedPanel::install(QSize size) {
    auto& panels = window_.arrangement();
    panels.add_above(*dock_, *panels.dock(QStringLiteral("tool_panel_dock")), size);
    window_.resizeDocks({dock_}, {size.height()}, Qt::Vertical);
}

void GuidedPanel::show_guide() { window_.arrangement().show_panel(*dock_, true); }

bool GuidedPanel::active() const { return image_ && window_.active_image_window() == image_; }

void GuidedPanel::bind(ImageWindow* image) {
    if (image_) {
        disconnect(image_, nullptr, this, nullptr);
        disconnect(&image_->session(), nullptr, this, nullptr);
        disconnect(&image_->view(), nullptr, this, nullptr);
    }
    image_ = image;
    if (!image)
        return;
    auto update = [this] { refresh(); };
    connect(image, &QObject::destroyed, this, update, Qt::QueuedConnection);
    auto& session = image->session();
    connect(&session, &ImageSession::name_changed, this, update);
    connect(&session, &ImageSession::history_changed, this, update);
    connect(&session, &ImageSession::busy_changed, this, update);
}

void GuidedPanel::set_progress(int position, int count) {
    steps_->setRange(0, std::max(1, count));
    steps_->setValue(position);
}

} // namespace starbench::app
