// SPDX-License-Identifier: GPL-3.0-or-later

#include "clone_stamp.h"

#include "file_io.h"
#include "image_session.h"
#include "spacing.h"
#include "style.h"

#include <QAction>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCursor>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QSignalBlocker>
#include <QToolBar>
#include <QWidget>

#include <cmath>
#include <cstdint>
#include <utility>

namespace starbench::app {

namespace {

/// Draws a cross with a gap at its centre: a black line under a white one.
void cross(QPainter& painter, QPointF centre, double inner, double outer) {
    for (const auto& [colour, width] :
         {std::pair{QColor(0, 0, 0, 220), 3.0}, std::pair{QColor(Qt::white), 1.0}}) {
        painter.setPen(QPen(colour, width, Qt::SolidLine, Qt::FlatCap));
        painter.drawLine(centre + QPointF(0, -outer), centre + QPointF(0, -inner));
        painter.drawLine(centre + QPointF(0, inner), centre + QPointF(0, outer));
        painter.drawLine(centre + QPointF(-outer, 0), centre + QPointF(-inner, 0));
        painter.drawLine(centre + QPointF(inner, 0), centre + QPointF(outer, 0));
    }
}

} // namespace

QCursor clone_source_cursor() {
    constexpr int size = 32;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    const QPointF centre(10.5, 10.5);
    cross(painter, centre, 2.5, 9.5);
    // A badge with a ring round a dot: the source.
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(Qt::black, 1.0));
    painter.setBrush(Qt::white);
    painter.drawEllipse(QPointF(24.0, 24.0), 6.5, 6.5);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(Qt::black, 1.4));
    painter.drawEllipse(QPointF(24.0, 24.0), 3.5, 3.5);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawEllipse(QPointF(24.0, 24.0), 1.2, 1.2);
    painter.end();
    return QCursor(pixmap, 10, 10);
}

void draw_clone_source(QPainter& painter, QPointF centre, double radius) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    if (radius >= 4.0) {
        painter.setPen(QPen(QColor(0, 0, 0, 220), 3.0));
        painter.drawEllipse(centre, radius, radius);
        painter.setPen(QPen(Qt::white, 1.0));
        painter.drawEllipse(centre, radius, radius);
    }
    cross(painter, centre, 2.0, 8.0);
    painter.restore();
}

PixelOffset clone_offset(QPoint source, QPointF start) {
    return PixelOffset{.x = source.x() - static_cast<std::int64_t>(std::floor(start.x())),
                       .y = source.y() - static_cast<std::int64_t>(std::floor(start.y()))};
}

// --- CloneOptions -------------------------------------------------------------------------------

CloneOptions::CloneOptions(QToolBar& bar, QObject* parent) : QObject(parent) {
    auto* row = new QWidget(&bar);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(spacing::related - tool_bar_item_spacing, 0, 0, 0);
    layout->setSpacing(spacing::tight);
    aligned_box_ = new QCheckBox(tr("Aligned"), row);
    aligned_box_->setObjectName(QStringLiteral("clone_aligned"));
    aligned_box_->setChecked(aligned_);
    aligned_box_->setToolTip(
        tr("On: the source keeps its distance from the brush for the following strokes, wherever "
           "they start. Off: every stroke starts again from the source point."));
    layout->addWidget(aligned_box_);
    auto* label = new QLabel(tr("Source:"), row);
    label->setContentsMargins(spacing::option_label_indent, 0, 0, 0);
    layout->addWidget(label);
    source_box_ = new QComboBox(row);
    source_box_->setObjectName(QStringLiteral("clone_source"));
    source_box_->addItem(tr("This layer"));
    source_box_->addItem(tr("Image"));
    source_box_->setItemData(0, tr("Takes the pixels of the active layer."), Qt::ToolTipRole);
    source_box_->setItemData(
        1,
        tr("Takes the image as the layers up to and including this one make it, so that you can "
           "retouch on a layer of its own above the image; the layers above are left out, since "
           "they act on this layer's result."),
        Qt::ToolTipRole);
    source_box_->setToolTip(tr("Where the tool takes its pixels from: this layer, or the "
                               "image up to and including this layer."));
    label->setBuddy(source_box_);
    layout->addWidget(source_box_);
    action_ = bar.addWidget(row);
    action_->setVisible(false);
    connect(aligned_box_, &QCheckBox::toggled, this, [this](bool on) { set_aligned(on); });
    connect(source_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        set_source(index == 1 ? CloneSource::image : CloneSource::layer);
    });
}

void CloneOptions::set_aligned(bool aligned) {
    {
        const QSignalBlocker blocker(aligned_box_);
        aligned_box_->setChecked(aligned);
    }
    if (aligned != aligned_) {
        aligned_ = aligned;
        emit aligned_changed(aligned);
    }
}

void CloneOptions::set_source(CloneSource source) {
    {
        const QSignalBlocker blocker(source_box_);
        source_box_->setCurrentIndex(source == CloneSource::image ? 1 : 0);
    }
    if (source != source_) {
        source_ = source;
        emit source_changed();
    }
}

void CloneOptions::set_visible(bool visible, bool automatic) {
    if (visible) {
        aligned_box_->setVisible(!automatic);
    }
    action_->setVisible(visible);
}

QString CloneOptions::hint(const ImageSession* session, std::optional<QPoint> source_point,
                           std::optional<PixelOffset> offset, bool drawing, CloneMode mode) const {
    const bool spot = mode == CloneMode::spot_heal;
    const bool heal = mode != CloneMode::copy;
    if (session == nullptr) {
        if (spot) {
            return tr("Spot Healing Brush: open an image to retouch it.");
        }
        return heal ? tr("Healing Brush: open an image to retouch it.")
                    : tr("Clone Stamp: open an image to retouch it.");
    }
    const Document& document = session->document();
    const Target target = paint_target(document);
    const QString layer = to_qstring(document.layer(target.layer).name());
    const QString on = spot   ? tr("Spot Healing Brush on %1 › %2").arg(session->name(), layer)
                       : heal ? tr("Healing Brush on %1 › %2").arg(session->name(), layer)
                       : target.part == TargetPart::mask
                           ? tr("Clone Stamp on %1 › mask of %2").arg(session->name(), layer)
                           : tr("Clone Stamp on %1 › %2").arg(session->name(), layer);
    if (const QString problem = clone_problem(document, mode); !problem.isEmpty()) {
        return tr("%1: %2").arg(on, problem);
    }
    const QString from =
        source_ == CloneSource::image ? tr("from the image") : tr("from this layer");
    if (spot) {
        return (drawing ? tr("%1, %2: release to repair the area. Esc cancels.")
                        : tr("%1, %2: click or paint over a defect. The brush chooses a nearby "
                             "source automatically."))
            .arg(on, from);
    }
    if (!source_point) {
        return tr("%1, %2: Ctrl+click on the image where the pixels are to come from.")
            .arg(on, from);
    }
    if (drawing && heal) {
        return tr("%1, %2: release to match local brightness and colour. Esc cancels.")
            .arg(on, from);
    }
    if (drawing) {
        return tr("%1, %2: release to paint the stroke; Esc cancels it.").arg(on, from);
    }
    if (offset && aligned_) {
        return tr("%1, %2 at an offset of %3, %4 px: drag to paint; Ctrl+click sets another "
                  "source; [ and ] or Alt+drag change the brush; Esc cancels.")
            .arg(on, from)
            .arg(static_cast<qlonglong>(offset->x))
            .arg(static_cast<qlonglong>(offset->y));
    }
    return tr("%1, %2 at pixel %3, %4: paint where its pixels are to go; Ctrl+click sets another "
              "source; [ and ] or Alt+drag change the brush; Esc cancels.")
        .arg(on, from)
        .arg(source_point->x())
        .arg(source_point->y());
}

} // namespace starbench::app
