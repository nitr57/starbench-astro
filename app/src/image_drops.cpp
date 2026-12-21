// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_drops.h"

#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "status_line.h"
#include "style.h"

#include <QAction>
#include <QDropEvent>
#include <QGuiApplication>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMimeData>
#include <QPainter>

#include <cstdint>
#include <memory>
#include <vector>

namespace starbench::app {

namespace {

/// How long the outcome of a drop stays in the status line, in ms.
constexpr int message_time = 10000;

/// The frame over the picture of a window that a drop would give a layer: a line of the accent
/// along its edges, as the layers panel marks a drop into a group. It lets every mouse event
/// through to the view below it.
class DropFrame final : public QWidget {
  public:
    explicit DropFrame(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("image_drop_frame"));
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setFocusPolicy(Qt::NoFocus);
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setPen(QPen(workspace_accent_colour(), 3.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
    }
};

QString quoted(const QString& name) { return QStringLiteral("'%1'").arg(name); }

} // namespace

QPointF match_view(ImageWindow& target, const ImageWindow& source) {
    const ImageView& from = source.view();
    const QPointF centre = from.image_point_at(QPointF(from.width() / 2.0, from.height() / 2.0));
    const Image& source_image = *source.session().shown().image;
    const Image& image = *target.session().shown().image;
    const auto width = static_cast<double>(image.width());
    const auto height = static_cast<double>(image.height());
    QPointF point = centre;
    // The same pixel where the other image has it; otherwise the same place relative to the
    // image's size, so that a smaller image is not shown at its edge.
    if (centre.x() < 0.0 || centre.x() > width || centre.y() < 0.0 || centre.y() > height) {
        point = QPointF(centre.x() / static_cast<double>(source_image.width()) * width,
                        centre.y() / static_cast<double>(source_image.height()) * height);
    }
    ImageView& view = target.view();
    view.set_scale_at_centre(from.scale());
    view.center_on(point);
    return point;
}

ImageDrops::ImageDrops(MainWindow& window)
    : QObject(&window), window_(window), match_menu_(std::make_unique<QMenu>()) {
    match_menu_->setTitle(tr("&Match View of"));
    match_menu_->setObjectName(QStringLiteral("match_view"));
    match_menu_->setToolTipsVisible(true);
    match_menu_->menuAction()->setObjectName(QStringLiteral("match_view_action"));
    match_menu_->menuAction()->setStatusTip(
        tr("Shows the active image at the zoom and position of another open image, to compare "
           "the two; its window keeps its size. Dropping the other image's name tab onto the "
           "name tab of this one does the same."));
    connect(match_menu_.get(), &QMenu::aboutToShow, this, &ImageDrops::fill_match_view_menu);
    connect(&window, &MainWindow::active_image_changed, this, &ImageDrops::active_changed);
    update_actions();
}

void ImageDrops::active_changed(ImageWindow* window) {
    if (QGuiApplication::mouseButtons() != Qt::NoButton && window != active_) {
        // Made active by a press: the press on a name tab, handled after this, notes it. Once
        // the events of the press are handled, it is forgotten.
        pressed_into_ = window;
        pressed_from_ = active_;
        QMetaObject::invokeMethod(
            this,
            [this] {
                pressed_into_ = nullptr;
                pressed_from_ = nullptr;
            },
            Qt::QueuedConnection);
    }
    active_ = window;
}

ImageDrops::~ImageDrops() { delete frame_; }

ImageDrops::Zone ImageDrops::zone_at(const ImageWindow& window, QPoint point, bool shift) {
    const ImageWindowStrip& strip = window.strip();
    // A minimised window shows no strip, and a window that is not shown takes nothing.
    if (!strip.isVisible()) {
        return Zone::none;
    }
    const ImageNameTab& tab = strip.tab();
    if (tab.isVisible() && QRect(strip.mapTo(&window, tab.pos()), tab.size()).contains(point)) {
        return Zone::name_tab;
    }
    if (QRect(strip.pos(), strip.size()).contains(point) ||
        window.view().geometry().contains(point)) {
        return shift ? Zone::selection : Zone::layer;
    }
    return Zone::none;
}

ImageDrops::Answer ImageDrops::answer(const ImageWindow& target, const ImageWindow& source,
                                      Zone zone) {
    if (zone == Zone::none) {
        return {};
    }
    const ImageSession& session = target.session();
    const QString target_name = session.name();
    const QString source_name = source.session().name();
    if (&target == &source) {
        // Every drag starts over its own name tab: nothing to say there.
        return {.possible = false,
                .text = zone == Zone::layer
                            ? tr("%1 cannot be a layer of itself; drop it on another image.")
                                  .arg(quoted(source_name))
                        : zone == Zone::selection
                            ? tr("%1 cannot be its own selection; drop it on another image.")
                                  .arg(quoted(source_name))
                            : QString()};
    }
    if (zone == Zone::name_tab) {
        return {.possible = true,
                .text = tr("Drop to show %1 at the zoom and position of %2.")
                            .arg(quoted(target_name), quoted(source_name))};
    }
    if (session.busy()) {
        return {.possible = false,
                .text = tr("A step is running on %1; drop again when it has finished.")
                            .arg(quoted(target_name))};
    }
    const std::shared_ptr<const Image>& image = source.session().image();
    if (!image) {
        return {.possible = false,
                .text =
                    zone == Zone::selection
                        ? tr("%1 has no pixels to take as a selection.").arg(quoted(source_name))
                        : tr("%1 has no pixels to take as a layer.").arg(quoted(source_name))};
    }
    const QString selection_problem =
        selection_from_image_problem(session.document(), target_name, *image, source_name);
    if (zone == Zone::selection) {
        if (!selection_problem.isEmpty()) {
            return {.possible = false, .text = selection_problem};
        }
        QString text = tr("Drop to make the grey of %1 the selection of %2.")
                           .arg(quoted(source_name), quoted(target_name));
        if (session.document().selection()) {
            text += QLatin1Char(' ') + tr("It replaces the selection there is.");
        }
        return {.possible = true, .text = text};
    }
    // Shift makes the image the selection instead, where it can be one.
    const QString shift =
        selection_problem.isEmpty()
            ? QLatin1Char(' ') + tr("With Shift held, it becomes the selection instead.")
            : QString();
    if (const QString problem =
            layer_from_image_problem(session.document(), target_name, *image,
                                     source.session().document().metadata(), source_name);
        !problem.isEmpty()) {
        return {.possible = false, .text = problem + shift};
    }
    if (const QString conversion = layer_from_image_conversion(session.document(), *image);
        !conversion.isEmpty()) {
        return {.possible = true,
                .text = tr("Drop to add %1 as a layer of %2: %3.")
                            .arg(quoted(source_name), quoted(target_name), conversion) +
                        shift};
    }
    return {
        .possible = true,
        .text =
            tr("Drop to add %1 as a layer of %2.").arg(quoted(source_name), quoted(target_name)) +
            shift};
}

void ImageDrops::watch(ImageWindow& window) {
    QMdiSubWindow* sub = window.sub_window();
    if (sub == nullptr) {
        return;
    }
    sub->setAcceptDrops(true);
    sub->installEventFilter(this);
    ImageSession& session = window.session();
    connect(
        &session, &ImageSession::step_finished, this,
        [this](QObject* owner, const StepResult& result) { step_ended(owner, result.message); });
    connect(&session, &ImageSession::step_refused, this, &ImageDrops::step_ended);
    const QPointer<ImageWindow> guarded(&window);
    connect(&window.strip().tab(), &ImageNameTab::pressed, this, [this, guarded] {
        drag_from_ = guarded;
        restore_ = guarded != nullptr && pressed_into_ == guarded ? pressed_from_ : nullptr;
    });
    connect(&window, &ImageWindow::drag_started, this, [this, guarded] {
        if (guarded != nullptr && drag_from_ == guarded && restore_ != nullptr &&
            restore_ != guarded) {
            window_.activate(restore_);
        }
        restore_ = nullptr;
        refusal_.clear();
    });
    connect(&window, &ImageWindow::drag_ended, this, [this](Qt::DropAction action) {
        // Where the system delivers no drop after a refused move, the drag ends here with
        // nothing taken: the reason said while it was over the window is said once more.
        if (action == Qt::IgnoreAction && !refusal_.isEmpty()) {
            report_refusal(refusal_);
        }
        refusal_.clear();
    });
}

void ImageDrops::report_refusal(const QString& reason) {
    const QString text = tr("Not dropped: %1").arg(reason);
    window_.status_line().showMessage(text, message_time);
    window_.log().warning(text);
}

void ImageDrops::note_refusal(const Answer& answer) {
    ++refusal_count_;
    refusal_ = !answer.possible ? answer.text : QString();
}

void ImageDrops::step_ended(QObject* owner, const QString& message) {
    if (owner == this) {
        window_.status_line().showMessage(message, message_time);
    }
}

bool ImageDrops::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::DragLeave &&
        type != QEvent::Drop) {
        return QObject::eventFilter(watched, event);
    }
    auto* sub = qobject_cast<QMdiSubWindow*>(watched);
    auto* target = sub != nullptr ? qobject_cast<ImageWindow*>(sub->widget()) : nullptr;
    if (target == nullptr) {
        return false;
    }
    if (type == QEvent::DragLeave) {
        if (marked_ == target || message_shown_) {
            mark(nullptr, Zone::none, QString());
        }
        // A refusal is forgotten once the drag has moved on. Some systems end a drag over a
        // window that refused it with a leave instead of a drop, and the end of the drag
        // follows at once: until then the refusal stays, to be said when the drag ends.
        const std::uint64_t count = ++refusal_count_;
        QMetaObject::invokeMethod(
            this,
            [this, count] {
                if (count == refusal_count_) {
                    refusal_.clear();
                }
            },
            Qt::QueuedConnection);
        return false;
    }
    auto* drag = static_cast<QDropEvent*>(event);
    ImageWindow* source = ImageWindow::dragged(*drag->mimeData(), window_.image_windows());
    if (source == nullptr) {
        // Not a name tab: the process icons and others.
        return false;
    }
    const Zone zone = zone_at(*target, target->mapFrom(sub, drag->position().toPoint()),
                              drag->modifiers().testFlag(Qt::ShiftModifier));
    const Answer result = answer(*target, *source, zone);
    if (type == QEvent::Drop) {
        mark(nullptr, Zone::none, QString());
        refusal_.clear();
        if (!result.possible) {
            if (!result.text.isEmpty()) {
                report_refusal(result.text);
            }
            drag->ignore();
            return true;
        }
        drag->setDropAction(Qt::CopyAction);
        drag->accept();
        if (zone == Zone::name_tab) {
            match_view(*target, *source);
            window_.status_line().showMessage(
                tr("%1 is shown at the zoom and position of %2.")
                    .arg(quoted(target->session().name()), quoted(source->session().name())),
                message_time);
        } else if (zone == Zone::selection) {
            // The selection shows on the image it went into.
            window_.activate(target);
            target->session().set_selection_from_image(this, source->session().image(),
                                                       source->session().name());
        } else {
            // The new layer shows in the layers panel of the image it went into.
            window_.activate(target);
            target->session().add_layer_from_image(this, source->session().image(),
                                                   source->session().document().metadata(),
                                                   source->session().name());
        }
        return true;
    }
    mark(result.possible ? target : nullptr, result.possible ? zone : Zone::none, result.text);
    note_refusal(result);
    // Taken on entering, whatever the place, so that the moves come here; each move says
    // whether a drop there would work, which the pointer shows.
    if (type == QEvent::DragEnter || result.possible) {
        drag->setDropAction(Qt::CopyAction);
        drag->accept();
    } else {
        drag->ignore();
    }
    return true;
}

void ImageDrops::mark(ImageWindow* window, Zone zone, const QString& text) {
    if (marked_ != nullptr && (marked_ != window || marked_zone_ != zone)) {
        marked_->strip().set_drop_mark(StripDropMark::none);
    }
    const bool picture = zone == Zone::layer || zone == Zone::selection;
    if (frame_ != nullptr && (window != marked_ || !picture)) {
        delete frame_;
    }
    marked_ = window;
    marked_zone_ = window != nullptr ? zone : Zone::none;
    if (window != nullptr && zone != Zone::none) {
        window->strip().set_drop_mark(zone == Zone::name_tab ? StripDropMark::name_tab
                                                             : StripDropMark::rest);
        if (picture) {
            if (frame_ == nullptr) {
                frame_ = new DropFrame(window);
            }
            frame_->setGeometry(window->view().geometry());
            frame_->raise();
            frame_->show();
        }
    }
    StatusLine& line = window_.status_line();
    if (!text.isEmpty()) {
        if (line.currentMessage() != text) {
            line.showMessage(text);
        }
        message_shown_ = true;
    } else if (message_shown_) {
        line.clearMessage();
        message_shown_ = false;
    }
}

void ImageDrops::fill_match_view_menu() {
    match_menu_->clear();
    ImageWindow* active = window_.active_image_window();
    if (active == nullptr) {
        return;
    }
    for (ImageWindow* other : window_.image_windows()) {
        if (other == active) {
            continue;
        }
        const QString name = other->session().name();
        // A '&' in a name would mark a shortcut letter.
        QAction* entry =
            match_menu_->addAction(QString(name).replace(QLatin1Char('&'), QStringLiteral("&&")));
        entry->setToolTip(tr("Shows %1 at the zoom and position of %2.")
                              .arg(quoted(active->session().name()), quoted(name)));
        const QPointer<ImageWindow> source(other);
        const QPointer<ImageWindow> target(active);
        connect(entry, &QAction::triggered, this, [this, source, target] {
            if (source != nullptr && target != nullptr) {
                match_view(*target, *source);
                window_.status_line().showMessage(
                    tr("%1 is shown at the zoom and position of %2.")
                        .arg(quoted(target->session().name()), quoted(source->session().name())),
                    message_time);
            }
        });
    }
}

void ImageDrops::update_actions() {
    const bool other =
        window_.active_image_window() != nullptr && window_.image_windows().size() > 1;
    QAction* entry = match_menu_->menuAction();
    entry->setEnabled(other);
    entry->setToolTip(other ? entry->statusTip()
                            : tr("Open another image to show this one at its zoom and position."));
}

} // namespace starbench::app
