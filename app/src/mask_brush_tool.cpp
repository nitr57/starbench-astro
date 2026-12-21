// SPDX-License-Identifier: GPL-3.0-or-later

#include "mask_brush_tool.h"

#include "form_layout.h"
#include "image_session.h"
#include "image_view.h"

#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace starbench::app {

namespace {
QPointer<MaskBrushTool> current;
}

// A transparent child above the normal image. The trace is transient feedback while the
// worker renders the actual mask. It is never composited into image or selection data.
class StrokeOverlay final : public QWidget {
  public:
    explicit StrokeOverlay(ImageView& view) : QWidget(&view), view_(view) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(view.rect());
        show();
        raise();
    }

    void show_tip(QPointF position, const Brush& brush, const MaskStroke* stroke) {
        position_ = position;
        radius_ = 0.5 * brush.diameter * view_.scale() / view_.devicePixelRatioF();
        hardness_ = brush.hardness;
        path_ = {};
        if (stroke) {
            colour_ = stroke->action == MaskAction::add      ? QColor(20, 220, 185)
                      : stroke->action == MaskAction::remove ? QColor(255, 75, 70)
                                                             : QColor(230, 230, 230);
            for (const auto& p : stroke->stroke.points) {
                const auto point = view_.widget_point_of({p.x, p.y});
                if (path_.elementCount() == 0) {
                    path_.moveTo(point);
                } else {
                    path_.lineTo(point);
                }
            }
        }
        update();
    }

    void resize_tip(const Brush& brush) { show_tip(position_, brush, nullptr); }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (!path_.isEmpty()) {
            colour_.setAlpha(70);
            painter.setPen(QPen(colour_, 2.0 * radius_, Qt::SolidLine, Qt::RoundCap,
                                Qt::RoundJoin));
            painter.drawPath(path_);
        }
        painter.setPen(QPen(Qt::black, 3));
        painter.drawEllipse(position_, radius_, radius_);
        painter.setPen(QPen(Qt::white, 1));
        painter.drawEllipse(position_, radius_, radius_);
        painter.setPen(QPen(Qt::white, 1, Qt::DotLine));
        painter.drawEllipse(position_, radius_ * hardness_, radius_ * hardness_);
    }

  private:
    ImageView& view_;
    QPointF position_;
    QPainterPath path_;
    QColor colour_;
    double radius_ = 0.0;
    double hardness_ = 0.0;
};

MaskBrushTool::MaskBrushTool(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    layout->addLayout(row);
    const auto button = [this, row](const QString& name, const QString& text, const QString& tip) {
        auto* part = new QToolButton(this);
        part->setObjectName(name);
        part->setText(text);
        part->setToolTip(tip);
        part->setAccessibleName(tip);
        row->addWidget(part);
        return part;
    };
    toggle_ = button(QStringLiteral("mask_brush"), tr("Mask Brush"),
                     tr("Paint on the process mask. [ and ] change size, Shift+[ and Shift+] "
                        "change hardness. Alt+drag sideways for size or vertically for hardness. "
                        "Esc cancels the stroke or adjustment."));
    toggle_->setCheckable(true);
    mode_ = new QComboBox(this);
    mode_->setObjectName(QStringLiteral("mask_mode"));
    mode_->addItems({tr("+ Add"), tr("− Remove"), tr("Eraser")});
    mode_->setToolTip(tr("Add includes pixels, Remove protects them and Eraser restores the "
                         "automatic mask."));
    row->addWidget(mode_);
    undo_ = button(QStringLiteral("mask_undo"), QStringLiteral("↶"), tr("Undo mask stroke"));
    redo_ = button(QStringLiteral("mask_redo"), QStringLiteral("↷"), tr("Redo mask stroke"));
    clear_ = button(QStringLiteral("mask_clear"), tr("Clear"), tr("Clear manual mask edits"));
    row->addStretch();
    auto* options = new QWidget(this);
    auto* grid = new QGridLayout(options);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(form_layout::row_spacing);
    const auto field = [grid, options](int i, const QString& name, const QString& label,
                                       int initial) {
        auto* spin = new QSpinBox(options);
        spin->setObjectName(name);
        spin->setRange(i == 0 ? 1 : 0, i == 0 ? static_cast<int>(largest_brush_diameter) : 100);
        spin->setSuffix(i == 0 ? QStringLiteral(" px") : QStringLiteral(" %"));
        spin->setValue(initial);
        auto* title = new QLabel(label, options);
        title->setBuddy(spin);
        grid->addWidget(title, i / 2, (i % 2) * 2);
        grid->addWidget(spin, i / 2, (i % 2) * 2 + 1);
        return spin;
    };
    size_ = field(0, QStringLiteral("mask_size"), tr("Size"), 120);
    hardness_ = field(1, QStringLiteral("mask_hardness"), tr("Hardness"), 30);
    for (QSpinBox* spin : {size_, hardness_}) {
        connect(spin, &QSpinBox::valueChanged, this, [this] {
            if (overlay_ && !stroke_) {
                overlay_->resize_tip(brush());
            }
        });
    }
    opacity_ = field(2, QStringLiteral("mask_opacity"), tr("Opacity"), 100);
    flow_ = field(3, QStringLiteral("mask_flow"), tr("Flow"), 100);
    layout->addWidget(options);
    options->hide();
    connect(toggle_, &QToolButton::toggled, this, [this, options](bool on) {
        options->setVisible(on);
        if (on) {
            if (current && current != this) {
                current->stop();
            }
            current = this;
            qApp->installEventFilter(this);
            emit activated();
        } else {
            qApp->removeEventFilter(this);
            current = nullptr;
            cancel();
        }
        emit layout_changed();
    });
    connect(undo_, &QToolButton::clicked, this, [this] { move_to(history_.position - 1); });
    connect(redo_, &QToolButton::clicked, this, [this] { move_to(history_.position + 1); });
    connect(clear_, &QToolButton::clicked, this, [this] { append(std::nullopt); });
    preview_.setSingleShot(true);
    preview_.setInterval(120);
    connect(&preview_, &QTimer::timeout, this, [this] {
        if (stroke_ && target_ && !target_->preview_busy()) {
            previewed_ = true;
            emit preview_requested();
        }
    });
    update_buttons();
}

MaskBrushTool::~MaskBrushTool() {
    if (qApp) {
        qApp->removeEventFilter(this);
    }
    delete overlay_.data();
}

bool MaskBrushTool::active() const { return toggle_->isChecked(); }

void MaskBrushTool::stop() { toggle_->setChecked(false); }

void MaskBrushTool::reset() {
    previewed_ = false;
    stop();
    history_ = {};
    move_to(0);
}

void MaskBrushTool::hideEvent(QHideEvent* event) {
    stop();
    QWidget::hideEvent(event);
}

Brush MaskBrushTool::brush() const {
    return {static_cast<double>(size_->value()), hardness_->value() / 100.0,
            opacity_->value() / 100.0, flow_->value() / 100.0};
}

void MaskBrushTool::set_shape(const Brush& brush) {
    size_->setValue(static_cast<int>(std::lround(brush.diameter)));
    hardness_->setValue(static_cast<int>(std::lround(brush.hardness * 100.0)));
}

bool MaskBrushTool::brush_shortcut(QKeyEvent& key) {
    const bool shift = key.modifiers() == Qt::ShiftModifier;
    if (!shift && key.modifiers() != Qt::NoModifier) {
        return false;
    }
    // Shift may report the resulting symbol instead of the unshifted key.
    const int code = key.key();
    const bool smaller = code == Qt::Key_BracketLeft || code == Qt::Key_Odiaeresis ||
                         (shift && code == Qt::Key_BraceLeft);
    const bool larger = code == Qt::Key_BracketRight || code == Qt::Key_NumberSign ||
                        (shift && (code == Qt::Key_BraceRight || code == Qt::Key_Apostrophe));
    if (!smaller && !larger) {
        return false;
    }
    // Claim ShortcutOverride before the main window can change the layer brush.
    key.accept();
    if (key.type() == QEvent::KeyPress && !adjust_) {
        Brush changed = brush();
        if (shift) {
            changed.hardness += larger ? brush_hardness_step : -brush_hardness_step;
        } else {
            const double factor = larger ? brush_size_factor : 1.0 / brush_size_factor;
            changed.diameter = scaled_brush_diameter(changed.diameter, factor, 1.0);
        }
        set_shape(changed);
    }
    return true;
}

void MaskBrushTool::follow(ImageSession* target) {
    if (target == target_) {
        return;
    }
    previewed_ = false;
    stop();
    if (target_) {
        saved_[target_.data()] = std::move(history_);
        history_ = {};
    }
    target_ = target;
    if (target) {
        if (auto found = saved_.find(target); found != saved_.end()) {
            history_ = std::move(found->second);
        } else {
            saved_.emplace(target, History{});
            connect(target, &QObject::destroyed, this, [this, target] {
                saved_.erase(target);
                if (!target_) {
                    stop();
                    history_ = {};
                    move_to(0);
                }
            });
        }
    }
    move_to(history_.position);
}

void MaskBrushTool::load(const std::string& value) {
    if (text_ == value) {
        return;
    }
    cancel();
    history_ = {};
    text_ = value;
    try {
        for (auto& edit : read_mask_strokes(value)) {
            history_.commands.emplace_back(std::move(edit));
        }
    } catch (const std::invalid_argument&) {
        // Keep invalid external input intact. The process reports it and Clear can discard it.
    }
    history_.position = history_.commands.size();
    update_buttons();
}

void MaskBrushTool::update_buttons() {
    toggle_->setEnabled(target_ != nullptr);
    undo_->setEnabled(history_.position > 0);
    redo_->setEnabled(history_.position < history_.commands.size());
    clear_->setEnabled(!text_.empty());
}

std::string MaskBrushTool::encode(std::size_t position, bool pending) const {
    std::vector<MaskStroke> applied;
    for (std::size_t i = 0; i < position; ++i) {
        if (const auto& entry = history_.commands[i]) {
            applied.push_back(*entry);
        } else {
            applied.clear();
        }
    }
    if (pending && stroke_) {
        applied.push_back(*stroke_);
    }
    return mask_strokes_text(applied);
}

void MaskBrushTool::include_pending(ParameterSet& parameters) const {
    if (stroke_ && parameters.declaration().find_parameter(mask_strokes_key)) {
        try {
            parameters.set(mask_strokes_key, encode(history_.position, true));
        } catch (const std::exception&) {
            // The stroke is checked again on release and any error reported there.
        }
    }
}

void MaskBrushTool::move_to(std::size_t position) {
    if (position > history_.commands.size()) {
        return;
    }
    auto value = encode(position, false);
    history_.position = position;
    const bool changed = value != text_;
    text_ = std::move(value);
    update_buttons();
    if (changed) {
        emit edited();
    }
}

void MaskBrushTool::append(std::optional<MaskStroke> edit) {
    history_.commands.resize(history_.position);
    history_.commands.push_back(std::move(edit));
    try {
        move_to(history_.position + 1);
    } catch (const std::exception& error) {
        history_.commands.pop_back();
        update_buttons();
        emit preview_requested();
        QMessageBox::warning(this, tr("Mask Brush"), QString::fromUtf8(error.what()));
    }
}

void MaskBrushTool::cancel() {
    preview_.stop();
    adjust_.reset();
    swallow_menu_ = false;
    stroke_.reset();
    delete overlay_.data();
    view_ = nullptr;
    if (std::exchange(previewed_, false) && target_) {
        emit preview_requested();
    }
}

void MaskBrushTool::finish() {
    auto completed = std::move(stroke_);
    previewed_ = false;
    cancel();
    append(std::move(completed));
}

void MaskBrushTool::track(ImageView& view, QPointF position) {
    if (view_ != &view || !overlay_) {
        delete overlay_.data();
        view_ = &view;
        overlay_ = new StrokeOverlay(view);
    }
    if (stroke_) {
        const auto image = view.image_point_at(position);
        const ShapePoint point{image.x(), image.y()};
        auto& points = stroke_->stroke.points;
        if (points.empty() || point != points.back()) {
            points.push_back(point);
            if (!preview_.isActive()) {
                preview_.start();
            }
        }
    }
    overlay_->show_tip(position, stroke_ ? stroke_->stroke.brush : brush(),
                       stroke_ ? &*stroke_ : nullptr);
}

bool MaskBrushTool::eventFilter(QObject* watched, QEvent* event) {
    if (!active() || !target_) {
        return false;
    }
    const auto type = event->type();
    if (type == QEvent::ApplicationDeactivate) {
        cancel();
        return false;
    }
    auto* view = qobject_cast<ImageView*>(watched);
    const bool here = view && &view->session() == target_.data();
    if ((type == QEvent::ShortcutOverride || type == QEvent::KeyPress) &&
        (here || watched == this ||
         (watched->isWidgetType() && isAncestorOf(static_cast<QWidget*>(watched))))) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (brush_shortcut(*key)) {
            return true;
        }
        const bool undo = key->matches(QKeySequence::Undo);
        const bool redo = key->matches(QKeySequence::Redo);
        if (undo || redo || key->key() == Qt::Key_Escape) {
            key->accept();
            if (type == QEvent::KeyPress) {
                if (adjust_) {
                    set_shape(adjust_->before);
                    adjust_->cancelled = true;
                } else if (stroke_) {
                    cancel();
                } else if (undo || redo) {
                    (undo ? undo_ : redo_)->click();
                } else {
                    stop();
                }
            }
            return true;
        }
    }
    if (!here) {
        return false;
    }
    // Consume painting events before the image's layer brush and selection tools.
    switch (type) {
    case QEvent::Hide:
    case QEvent::UngrabMouse:
        cancel();
        return false;
    case QEvent::Leave:
        if (!stroke_ && !adjust_) {
            cancel();
        }
        return false;
    case QEvent::Resize:
        if (overlay_ && view_ == view) {
            overlay_->setGeometry(view->rect());
        }
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (adjust_ && mouse->button() != adjust_->button &&
            mouse->buttons().testFlag(adjust_->button)) {
            return true;
        }
        adjust_.reset();
        swallow_menu_ = false;
        const auto button = mouse->button();
        if (mouse->modifiers().testFlag(Qt::AltModifier) &&
            (button == Qt::LeftButton || button == Qt::RightButton)) {
            swallow_menu_ = button == Qt::RightButton;
            if (!stroke_ && mouse->buttons() == button) {
                view->setFocus(Qt::MouseFocusReason);
                adjust_ = BrushAdjustment{
                    .button = button, .start = mouse->position(), .before = brush()};
                track(*view, mouse->position());
            }
            return true;
        }
        if (mouse->button() != Qt::LeftButton) {
            return false;
        }
        if (!target_->busy() && view->image_pixel_at(mouse->position())) {
            view->setFocus(Qt::MouseFocusReason);
            const auto mode = mode_->currentIndex();
            stroke_ = MaskStroke{mode == 0 ? MaskAction::add
                                 : mode == 1 ? MaskAction::remove
                                             : MaskAction::restore,
                                 BrushStroke{{}, brush()}};
            track(*view, mouse->position());
        }
        return true;
    }
    case QEvent::MouseMove: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (adjust_) {
            Brush changed = brush();
            if (!adjust_->cancelled &&
                adjust_->update(changed, mouse->position(),
                                view->scale() / view->devicePixelRatioF(), 1.0)) {
                set_shape(changed);
            }
            return true;
        }
        if (stroke_ || mouse->buttons() == Qt::NoButton) {
            track(*view, mouse->position());
        }
        return stroke_.has_value() || mouse->buttons().testFlag(Qt::LeftButton);
    }
    case QEvent::MouseButtonRelease: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (adjust_) {
            if (mouse->button() == adjust_->button) {
                adjust_.reset();
                if (view->rect().contains(mouse->position().toPoint())) {
                    track(*view, mouse->position());
                } else {
                    cancel();
                }
            }
            return true;
        }
        if (mouse->button() != Qt::LeftButton) {
            return false;
        }
        if (stroke_ && view == view_) {
            track(*view, mouse->position());
            finish();
        }
        return true;
    }
    case QEvent::Wheel:
        return adjust_.has_value();
    case QEvent::ContextMenu:
        if (swallow_menu_ &&
            static_cast<QContextMenuEvent*>(event)->reason() == QContextMenuEvent::Mouse) {
            event->accept();
            return true;
        }
        return false;
    default:
        return false;
    }
}

} // namespace starbench::app
