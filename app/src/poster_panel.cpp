// SPDX-License-Identifier: GPL-3.0-or-later

#include "poster_panel.h"

#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "object_catalogue_panel.h"
#include "parameter_form.h"
#include "process_window.h"

#include <starbench/pixel_metadata.h>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>

namespace starbench::app {

// A screen-sized draft follows the mouse even on a large image while the full preview
// is computing. Only the photograph moves here. The renderer replaces it with the
// annotated result when the preview finishes.
class PosterFeedback final : public QWidget {
  public:
    PosterFeedback(ImageView& view, const std::shared_ptr<const Image>& input)
        : QWidget(&view), view_(view), idle_(this) {
        setObjectName(QStringLiteral("poster_feedback"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        auto draft = view.thumbnail(std::min(1600, std::max(view.width(), view.height()) * 2));
        draft.image = input;
        picture_ = draft.render();
        connect(&view.session(), &ImageSession::preview_busy_changed, this, [this](bool busy) {
            if (!busy) {
                hide();
            }
        });
        connect(&view, &ImageView::view_changed, this, &QWidget::hide);
        connect(&idle_, &QTimer::timeout, this, [this] {
            if (isVisible() && view_.session().preview_busy()) {
                idle_.start();
            } else {
                deleteLater();
            }
        });
        idle_.setSingleShot(true);
    }

    void display(const PosterView& frame, PixelPosition centre, double zoom, const Image& input) {
        const auto middle = view_.widget_point_of({frame.middle.x, frame.middle.y});
        const double scale = view_.scale() / view_.devicePixelRatioF();
        const QSizeF size(frame.width * scale, frame.height * scale);
        QRectF opening(QPointF(), size);
        opening.moveCenter(middle);
        setGeometry(opening.toAlignedRect().intersected(view_.rect()));
        const double factor = zoom * scale;
        middle_ = middle - pos();
        picture_rect_ = QRectF(middle_ - QPointF(centre.x, centre.y) * factor,
                               QSizeF(static_cast<double>(input.width()) * factor,
                                      static_cast<double>(input.height()) * factor));
        photo_rect_ = QRectF(
            picture_rect_.topLeft() + QPointF(frame.top_left.x, frame.top_left.y) * factor,
            picture_rect_.topLeft() + QPointF(frame.bottom_right.x, frame.bottom_right.y) * factor);
        show();
        update();
        idle_.start(2000);
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(18, 19, 22));
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setClipRect(photo_rect_);
        painter.drawImage(picture_rect_, picture_);
        painter.setClipping(false);
        painter.setPen(Qt::white);
        for (const auto& direction :
             {QPointF(1, 0), QPointF(0, 1), QPointF(-1, 0), QPointF(0, -1)}) {
            painter.drawLine(middle_ + 5 * direction, middle_ + 12 * direction);
        }
    }

  private:
    ImageView& view_;
    QImage picture_;
    QRectF picture_rect_;
    QRectF photo_rect_;
    QPointF middle_;
    QTimer idle_;
};

PosterPanel::PosterPanel(ProcessWindow& window) : QWidget(&window), window_(window) {
    auto& form = window.form();
    for (const auto& name : {QStringLiteral("poster_x"), QStringLiteral("poster_y")}) {
        form.findChild<QDoubleSpinBox*>(name)->setSpecialValueText(tr("Auto"));
    }
    form.findChild<QDoubleSpinBox*>(QStringLiteral("poster_zoom"))->setSpecialValueText(tr("Fit"));
    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    edit_ = new QCheckBox(tr("Drag and zoom"), this);
    edit_->setObjectName(QStringLiteral("poster_edit"));
    edit_->setToolTip(tr("Drag the picture with the left button. Turn the wheel to zoom at the "
                         "pointer. Hold Ctrl to zoom the window instead."));
    layout->addWidget(edit_, 0, 0);
    auto* centre = new QPushButton(tr("Centre on object"), this);
    menu_ = new QMenu(centre);
    menu_->setObjectName(QStringLiteral("poster_objects"));
    centre->setMenu(menu_);
    layout->addWidget(centre, 0, 1);
    auto* fit = new QPushButton(tr("Fit whole picture"), this);
    fit->setObjectName(QStringLiteral("poster_fit"));
    layout->addWidget(fit, 1, 0);
    auto* reset = new QPushButton(tr("Reset framing"), this);
    reset->setObjectName(QStringLiteral("poster_reset"));
    layout->addWidget(reset, 1, 1);
    connect(menu_, &QMenu::aboutToShow, this, &PosterPanel::fill_menu);
    connect(edit_, &QCheckBox::clicked, this, [this](bool on) {
        if (on) {
            show_picture();
        } else {
            drag_.reset();
        }
    });
    const auto frame = [this](double zoom) {
        auto parameters = window_.form().parameters();
        parameters.set("poster_zoom", zoom);
        parameters.set("poster_x", -1.0);
        parameters.set("poster_y", -1.0);
        window_.form().set_parameters(parameters);
        show_picture();
    };
    connect(fit, &QPushButton::clicked, this, [frame] { frame(0.0); });
    connect(reset, &QPushButton::clicked, this, [frame] { frame(100.0); });
}

void PosterPanel::show_picture() {
    if (!window_.adjustment_layer() && !window_.preview_on()) {
        window_.set_preview(true);
    }
}

void PosterPanel::update_state(const std::shared_ptr<const Image>& input, bool valid) {
    const auto parameters = window_.form().parameters();
    const bool poster = parameters.choice("style") == "poster";
    for (const auto& name : {QStringLiteral("poster_x"), QStringLiteral("poster_y")}) {
        for (const auto& suffix :
             {QString(), QStringLiteral("_slider"), QStringLiteral("_label")}) {
            if (auto* editor = window_.form().findChild<QWidget*>(name + suffix)) {
                editor->setEnabled(parameters.real("poster_zoom") != 0.0);
            }
        }
    }
    setVisible(poster);
    auto* session = window_.target();
    const bool active = poster && (window_.preview_on() || window_.adjustment_layer());
    if (active_ != active) {
        active_ = active;
        edit_->setChecked(active);
    }
    if (!active || !valid || input != input_.lock()) {
        drag_.reset();
        delete feedback_.data();
    }
    input_ = input;
    setEnabled(poster && session && input && valid &&
               read_world_coordinates(header()).solution.has_value());
    ImageView* view = nullptr;
    if (poster && session) {
        if (auto* image = qobject_cast<ImageWindow*>(session->parent())) {
            view = &image->view();
        }
    }
    if (view_ != view) {
        if (view_) {
            view_->removeEventFilter(this);
        }
        drag_.reset();
        delete feedback_.data();
        view_ = view;
        if (view_) {
            view_->installEventFilter(this);
        }
    }
}

ImageMetadata PosterPanel::header() const {
    const auto input = input_.lock();
    const auto& document = window_.target()->document();
    return input ? metadata_for_pixels(*input, document.metadata()) : document.metadata();
}

ParameterSet PosterPanel::field() const {
    const auto& document = window_.target()->document();
    return with_field_objects(window_.process(), window_.form().parameters(), header(),
                              document.width(), document.height());
}

void PosterPanel::fill_menu() {
    menu_->clear();
    if (!window_.target()) {
        return;
    }
    const auto& document = window_.target()->document();
    const auto reading = read_world_coordinates(header());
    if (!reading.solution) {
        return;
    }
    try {
        // Include objects under the margins and outside the current zoom, also those
        // without room for a label. A saved layer supplies its own field catalogue.
        const auto parameters = field();
        const auto objects = read_sky_object_list(parameters.text("objects"));
        const auto input = input_.lock();
        const auto frame = input ? poster_view(*input, header(), parameters) : std::nullopt;
        std::vector<std::pair<QString, PixelPosition>> choices;
        for (const auto& object : objects) {
            const auto pixel = reading.solution->sky_to_pixel(object.position);
            if (!pixel || pixel->x < 0 || pixel->x >= static_cast<double>(document.width()) ||
                pixel->y < 0 || pixel->y >= static_cast<double>(document.height())) {
                continue;
            }
            if (frame && (pixel->x < frame->top_left.x || pixel->x >= frame->bottom_right.x ||
                          pixel->y < frame->top_left.y || pixel->y >= frame->bottom_right.y)) {
                continue;
            }
            QString title = QString::fromStdString(object.designation);
            for (const auto& other : object.other_designations) {
                title += QStringLiteral(" / ") + QString::fromStdString(other);
            }
            if (!object.name.empty()) {
                title += QStringLiteral(" · ") + QString::fromStdString(object.name);
            }
            choices.emplace_back(title, *pixel);
        }
        const auto select = [this](PixelPosition at) {
            menu_->close();
            set_position(at, window_.form().parameters().real("poster_zoom"));
            show_picture();
        };
        if (choices.size() <= 20) {
            for (auto& [title, pixel] : choices) {
                auto* action =
                    menu_->addAction(title.replace(QLatin1Char('&'), QStringLiteral("&&")));
                connect(action, &QAction::triggered, this, [select, at = pixel] { select(at); });
            }
        } else {
            auto* action = new QWidgetAction(menu_);
            auto* panel = new QWidget;
            auto* layout = new QVBoxLayout(panel);
            auto* search = new QLineEdit(panel);
            search->setPlaceholderText(tr("Search by name or designation"));
            search->setObjectName(QStringLiteral("poster_search"));
            auto* list = new QListWidget(panel);
            list->setMinimumWidth(24 * fontMetrics().averageCharWidth());
            list->setFixedHeight(12 * fontMetrics().lineSpacing());
            layout->addWidget(search);
            layout->addWidget(list);
            action->setDefaultWidget(panel);
            menu_->addAction(action);
            const auto key = [](QString text) {
                return text.simplified().remove(QLatin1Char(' ')).toCaseFolded();
            };
            for (const auto& [title, at] : choices) {
                auto* item = new QListWidgetItem(title, list);
                item->setData(Qt::UserRole, key(title));
                item->setData(Qt::UserRole + 1, QPointF(at.x, at.y));
                item->setToolTip(title);
            }
            list->setCurrentRow(0);
            connect(search, &QLineEdit::textChanged, list, [list, key](const QString& text) {
                const auto query = key(text);
                int first = -1;
                for (int i = 0; i < list->count(); ++i) {
                    auto* item = list->item(i);
                    const bool match = item->data(Qt::UserRole).toString().contains(query);
                    item->setHidden(!match);
                    if (first < 0 && match) {
                        first = i;
                    }
                }
                list->setCurrentRow(first);
            });
            const auto choose = [select](QListWidgetItem* item) {
                if (item && !item->isHidden()) {
                    const auto point = item->data(Qt::UserRole + 1).toPointF();
                    select({point.x(), point.y()});
                }
            };
            connect(list, &QListWidget::itemClicked, list, choose);
            connect(list, &QListWidget::itemActivated, list, choose);
            connect(search, &QLineEdit::returnPressed, list,
                    [list, choose] { choose(list->currentItem()); });
            QTimer::singleShot(0, search, [search] { search->setFocus(); });
        }
    } catch (const CatalogueError&) {
        menu_->addAction(tr("Download the object catalogue first"))->setEnabled(false);
    }
    if (menu_->isEmpty()) {
        menu_->addAction(tr("No catalogue objects in this picture"))->setEnabled(false);
    }
}

void PosterPanel::set_position(PixelPosition centre, double zoom, const PosterView* frame,
                               bool final) {
    if (const auto input = input_.lock()) {
        auto parameters = window_.form().parameters();
        const double w = static_cast<double>(input->width());
        const double h = static_cast<double>(input->height());
        centre.x = std::clamp(centre.x, 0.0, w);
        centre.y = std::clamp(centre.y, 0.0, h);
        if (zoom == 0.0) {
            // Moving away from Fit keeps its scale, but no longer promises the whole picture.
            if (const auto fit = frame ? std::optional(*frame) : measure()) {
                zoom = std::max(5.0, 100.0 * fit->zoom);
            }
        }
        parameters.set("poster_x", 100.0 * centre.x / w);
        parameters.set("poster_y", 100.0 * centre.y / h);
        parameters.set("poster_zoom", zoom);
        std::optional<PosterView> updated;
        if (frame && final) {
            // A new scale or position can wrap the footer and move the opening. Keep the
            // source pixel under the pointer fixed through that change too.
            updated = measure(&parameters);
            if (updated && updated->middle != frame->middle) {
                centre.x = std::clamp(
                    centre.x + (updated->middle.x - frame->middle.x) / updated->zoom, 0.0, w);
                centre.y = std::clamp(
                    centre.y + (updated->middle.y - frame->middle.y) / updated->zoom, 0.0, h);
                parameters.set("poster_x", 100.0 * centre.x / w);
                parameters.set("poster_y", 100.0 * centre.y / h);
                frame = &*updated;
            }
        }
        if (frame && view_ && input->channels() == view_->session().image()->channels()) {
            if (!feedback_) {
                feedback_ = new PosterFeedback(*view_, input);
                connect(this, &QObject::destroyed, feedback_, &QObject::deleteLater);
            }
            feedback_->display(*frame, centre, zoom / 100.0, *input);
        }
        window_.form().set_parameters(parameters);
        if (feedback_ && view_ && !view_->session().preview_busy()) {
            feedback_->hide();
        }
    }
}

std::optional<PosterView> PosterPanel::measure(const ParameterSet* framing) const {
    if (const auto input = input_.lock()) {
        const auto metadata = header();
        auto parameters = framing ? *framing : window_.form().parameters();
        try {
            parameters = with_field_objects(window_.process(), parameters, metadata, input->width(),
                                            input->height());
        } catch (const CatalogueError&) {
            parameters = without_other_objects(window_.process(), parameters);
        }
        return poster_view(*input, metadata, parameters);
    }
    return std::nullopt;
}

void PosterPanel::hideEvent(QHideEvent* event) {
    drag_.reset();
    delete feedback_.data();
    QWidget::hideEvent(event);
}

bool PosterPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == view_ &&
        (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide ||
         event->type() == QEvent::WindowDeactivate)) {
        drag_.reset();
    }
    if (watched != view_ || !isVisible() || !isEnabled() || !edit_->isChecked() ||
        !window_.target()) {
        return false;
    }
    const auto* owner = window_.target()->preview_owner();
    if ((owner && owner != &window_) || (!window_.preview_on() && !window_.adjustment_layer())) {
        drag_.reset();
        return false;
    }
    const auto type = event->type();
    if (drag_ && (type == QEvent::ShortcutOverride || type == QEvent::KeyPress) &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        if (type == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        delete feedback_.data();
        const auto before = drag_->before;
        drag_.reset();
        window_.form().set_parameters(before);
        return true;
    }
    if (drag_ && (type == QEvent::MouseMove || type == QEvent::MouseButtonRelease)) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (type == QEvent::MouseMove && !mouse->buttons().testFlag(Qt::LeftButton)) {
            drag_.reset();
            return false;
        }
        if (type == QEvent::MouseButtonRelease && mouse->button() != Qt::LeftButton) {
            return false;
        }
        const auto delta =
            (view_->image_point_at(mouse->position()) - drag_->press) / drag_->view.zoom;
        const auto centre = drag_->view.centre;
        if (!delta.isNull() || window_.form().parameters() != drag_->before) {
            set_position({centre.x - delta.x(), centre.y - delta.y()},
                         drag_->before.real("poster_zoom"), &drag_->view,
                         type == QEvent::MouseButtonRelease);
        }
        if (type == QEvent::MouseButtonRelease) {
            drag_.reset();
        }
        return true;
    }
    const bool press = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick;
    if (!press && type != QEvent::Wheel) {
        return false;
    }
    const auto* pointer = static_cast<QSinglePointEvent*>(event);
    if (pointer->modifiers() != Qt::NoModifier || (press && pointer->button() != Qt::LeftButton)) {
        return false;
    }
    const auto frame = measure();
    const QPointF point = view_->image_point_at(pointer->position());
    if (!frame || std::abs(point.x() - frame->middle.x) >= frame->width / 2.0 ||
        std::abs(point.y() - frame->middle.y) >= frame->height / 2.0) {
        return false;
    }
    if (press) {
        drag_ = Drag{*frame, point, window_.form().parameters()};
        view_->setFocus(Qt::MouseFocusReason);
    } else if (!drag_) {
        const auto* wheel = static_cast<QWheelEvent*>(event);
        const double steps = wheel->angleDelta().y() / 120.0;
        if (steps != 0.0) {
            const double zoom = std::clamp(frame->zoom * std::pow(1.15, steps), 0.05, 8.0);
            // The source pixel under the pointer must land at the same place after zooming.
            const double change = 1.0 / frame->zoom - 1.0 / zoom;
            set_position({frame->centre.x + (point.x() - frame->middle.x) * change,
                          frame->centre.y + (point.y() - frame->middle.y) * change},
                         100.0 * zoom, &*frame);
        }
    }
    event->accept();
    return true;
}

} // namespace starbench::app
