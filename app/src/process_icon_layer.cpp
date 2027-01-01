// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_icon_layer.h"

#include "command_icons.h"
#include "file_io.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "style.h"

#include <QApplication>
#include <QChildEvent>
#include <QContextMenuEvent>
#include <QDrag>
#include <QFileInfo>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMdiSubWindow>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QRubberBand>
#include <QToolTip>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace starbench::app {

namespace {

/// The width of the frame of a selected icon.
constexpr double selected_frame = 1.5;

/// The colour of the second line of an icon (the process) on its fill: muted where that keeps
/// 4.5:1, otherwise the secondary text colour.
QColor second_line_colour(const QColor& fill) {
    return contrast_ratio(muted_text_colour(), fill) >= 4.5 ? muted_text_colour()
                                                            : secondary_text_colour();
}

/// Opacity of the veil over the windows while the icons are in front.
constexpr int veil_alpha = 215;

/// How far Ctrl with an arrow key moves the selected icons.
constexpr int key_step = 8;

/// Drawn icons of a drag at most this many. Written with braces, not "=": lupdate would take the
/// texts below for those of another context (docs/developer/translations.md).
constexpr std::size_t drag_pixmap_icons{12};

QString hint_suffix(const ProcessIcon& icon) {
    // An icon of a command that works on files only opens its window.
    return icon.process == nullptr && !icon.command->applies_to_image
               ? ProcessIconLayer::tr("Double-click opens its window with these settings.")
               : ProcessIconLayer::tr("Double-click opens it; dragging it onto an image applies "
                                      "it.");
}

} // namespace

QString process_icon_tip(const ProcessIcon& icon) {
    // As plain text: an expression may hold "<", which a tooltip would take for markup.
    return QStringLiteral("<p style='white-space:pre'>") +
           (process_icon_description(icon) + QLatin1Char('\n') + hint_suffix(icon))
               .toHtmlEscaped() +
           QStringLiteral("</p>");
}

QString process_icon_explanation(const ProcessIcon& icon) {
    return process_icon_summary(icon) + QLatin1Char(' ') + hint_suffix(icon);
}

ProcessIconLayer::ProcessIconLayer(ProcessIcons& icons, QWidget& workspace)
    : QWidget(&workspace), icons_(icons), workspace_(workspace) {
    setObjectName(QStringLiteral("process_icon_layer"));
    setAccessibleName(tr("Process icons"));
    setAccessibleDescription(tr("The process icons on the workspace. Arrow keys go from icon to "
                                "icon, Enter opens one, F2 renames it and Delete deletes it."));
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    setMouseTracking(true);
    rubber_band_ = new QRubberBand(QRubberBand::Rectangle, this);
    // New places and Arrange avoid the windows of the workspace.
    icons_.set_covered([layer = QPointer<ProcessIconLayer>(this)] {
        std::vector<QRect> windows;
        if (layer == nullptr) {
            return windows;
        }
        for (QObject* child : layer->workspace_.children()) {
            const auto* window = qobject_cast<const QMdiSubWindow*>(child);
            if (window != nullptr && window->isVisible()) {
                windows.push_back(window->geometry());
            }
        }
        return windows;
    });
    workspace_.installEventFilter(this);
    for (QObject* child : workspace_.children()) {
        if (child != this && child->isWidgetType()) {
            child->installEventFilter(this);
        }
    }
    connect(&icons_, &ProcessIcons::changed, this, [this] {
        if (current_ && icons_.find(*current_) == nullptr) {
            current_.reset();
        }
        if (hovered_ && icons_.find(*hovered_) == nullptr) {
            hovered_.reset();
        }
        update();
    });
    connect(&icons_, &ProcessIcons::selection_changed, this, qOverload<>(&QWidget::update));
    fit_to_workspace();
    show();
}

void ProcessIconLayer::fit_to_workspace() {
    setGeometry(workspace_.rect());
    icons_.set_area(workspace_.size());
    if (in_front_) {
        raise();
    } else {
        lower();
    }
}

void ProcessIconLayer::set_in_front(bool in_front) {
    if (in_front == in_front_) {
        return;
    }
    in_front_ = in_front;
    fit_to_workspace();
    if (in_front) {
        setFocus(Qt::OtherFocusReason);
    }
    update();
    emit in_front_changed(in_front);
}

std::optional<ProcessIcons::Id> ProcessIconLayer::icon_at(QPoint point) const {
    const auto& entries = icons_.entries();
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (icons_.shown_rect(*it).contains(point)) {
            return it->id;
        }
    }
    return std::nullopt;
}

void ProcessIconLayer::set_current(std::optional<ProcessIcons::Id> id) {
    current_ = id;
    update();
}

// --- Painting ---------------------------------------------------------------------------------

void ProcessIconLayer::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    if (in_front_) {
        QColor veil = workspace_colour();
        veil.setAlpha(veil_alpha);
        painter.fillRect(rect(), veil);
        const QString text = tr("The process icons are in front of the windows. Escape or a "
                                "click on an empty place puts them back.");
        const QRect band(0, 0, width(), fontMetrics().height() + 12);
        painter.fillRect(band, bar_colour());
        painter.setPen(text_colour());
        painter.drawText(band.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                         fontMetrics().elidedText(text, Qt::ElideRight, band.width() - 16));
    }
    const std::vector<ProcessIcons::Id> selection = icons_.selection();
    std::map<ProcessIcons::Id, int> order;
    if (selection.size() > 1) {
        const auto ordered = icons_.in_reading_order(selection);
        for (std::size_t i = 0; i < ordered.size(); ++i) {
            order[ordered[i]] = static_cast<int>(i) + 1;
        }
    }
    for (const ProcessIcons::Entry& entry : icons_.entries()) {
        const auto found = order.find(entry.id);
        paint_icon(painter, entry, found == order.end() ? 0 : found->second);
    }
}

namespace {

/// What a chip shows: the identifier of its symbol, the name and the label of the process or
/// the command.
struct ChipTexts {
    std::string_view identifier;
    QString name;
    QString label;
};

ChipTexts texts_of(const ProcessIcon& icon) { return {icon.identifier(), icon.name, icon.label()}; }

/// Draws the chip of an icon (its fill and frame, the symbol, the name unless it is left out
/// for a rename, and the label of the process) into tile in the font. Returns the metrics of
/// the label's line.
QFontMetrics draw_chip(QPainter& painter, const QRectF& tile, const ChipTexts& icon,
                       const QColor& fill, const QColor& frame, double frame_width,
                       const QFont& font, bool with_name) {
    painter.setPen(QPen(frame, frame_width));
    painter.setBrush(fill);
    painter.drawRoundedRect(tile, 3.0, 3.0);

    // The symbol of the process.
    constexpr double symbol_side = 16.0;
    draw_process_symbol(painter, icon.identifier,
                        QRectF(std::round(tile.left() + 3.0),
                               std::round(tile.center().y() - symbol_side / 2.0), symbol_side,
                               symbol_side),
                        secondary_text_colour());
    const QColor text = text_colour();
    const QColor second = second_line_colour(fill);

    const double text_left = tile.left() + 24.0;
    const int text_width = static_cast<int>(tile.right() - text_left - 4.0);
    QFont name_font = font;
    name_font.setWeight(QFont::DemiBold);
    const QFontMetrics name_metrics(name_font);
    const QFontMetrics label_metrics(font);
    const double top =
        tile.top() + (tile.height() - name_metrics.height() - label_metrics.height()) / 2.0;
    painter.setFont(name_font);
    painter.setPen(text);
    if (with_name) {
        painter.drawText(QPointF(text_left, top + name_metrics.ascent()),
                         name_metrics.elidedText(icon.name, Qt::ElideRight, text_width));
    }
    painter.setFont(font);
    painter.setPen(second);
    painter.drawText(QPointF(text_left, top + name_metrics.height() + label_metrics.ascent()),
                     label_metrics.elidedText(icon.label, Qt::ElideRight, text_width));
    return label_metrics;
}

/// A number in a badge at the upper right corner of a tile, its middle on the line at middle_y.
void draw_badge(QPainter& painter, double right, double middle_y, const QFontMetrics& metrics,
                int number) {
    const QString text = QString::number(number);
    const double size = metrics.height();
    const double width = std::max(size, metrics.horizontalAdvance(text) + 8.0);
    const QRectF badge(right - width, middle_y - size / 2.0, width, size);
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent_colour());
    painter.drawRoundedRect(badge, size / 2.0, size / 2.0);
    painter.setPen(on_accent_colour());
    painter.drawText(badge, Qt::AlignCenter, text);
}

/// The icon with its defaults that data dragged from the tool panel makes on the workspace: of
/// the process it names, or of the command if it keeps its settings as icons; nothing for
/// other data.
std::optional<ProcessIcon> default_icon(const QMimeData& mime) {
    const QString type = QString::fromLatin1(process_mime_type);
    if (!mime.hasFormat(type)) {
        return std::nullopt;
    }
    const QByteArray data = mime.data(type);
    const std::string_view identifier(data.constData(), static_cast<std::size_t>(data.size()));
    if (const Process* process = find_process(identifier)) {
        return ProcessIcon::with_defaults(*process);
    }
    if (const IconCommand* command = find_icon_command(identifier)) {
        return ProcessIcon::with_defaults(*command);
    }
    return std::nullopt;
}

QPixmap chip_picture(const ChipTexts& texts, const QFont& font, qreal ratio, int count = 1) {
    const QSize size = ProcessIcons::icon_size;
    QPixmap pixmap(size * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF tile = QRectF(QPointF(0.0, 0.0), QSizeF(size)).adjusted(1.0, 1.0, -1.0, -1.0);
        const QFontMetrics metrics = draw_chip(painter, tile, texts, control_colour(),
                                               quiet_border_colour(), 1.0, font, true);
        if (count > 1) {
            draw_badge(painter, tile.right() - 3.0, tile.center().y(), metrics, count);
        }
    }
    return pixmap;
}

} // namespace

QPixmap process_icon_picture(const ProcessIcon& icon, const QFont& font, qreal ratio, int count) {
    return chip_picture(texts_of(icon), font, ratio, count);
}

QPixmap process_chip_picture(std::string_view identifier, const QString& label, const QFont& font,
                             qreal ratio) {
    return chip_picture({identifier, label, label}, font, ratio);
}

void ProcessIconLayer::paint_icon(QPainter& painter, const ProcessIcons::Entry& entry,
                                  int order) const {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF tile = QRectF(icons_.shown_rect(entry)).adjusted(1.0, 1.0, -1.0, -1.0);
    const bool selected = icons_.selected(entry.id);
    const bool hovered = hovered_ == entry.id;
    // A chip on the workspace: the fill of a control with a quiet frame; under the pointer the
    // fill and the frame of a control under the pointer; selected, the fill of a selected row
    // and a frame in the accent colour for the workspace. The text of the theme is legible on
    // all of them.
    QColor fill = control_colour();
    QColor frame = quiet_border_colour();
    double frame_width = 1.0;
    if (selected) {
        fill = selection_colour();
        frame = workspace_accent_colour();
        frame_width = selected_frame;
    } else if (hovered) {
        fill = hover_colour();
        frame = border_colour();
    }
    const QFontMetrics label_metrics = draw_chip(painter, tile, texts_of(entry.icon), fill, frame,
                                                 frame_width, font(), renaming_ != entry.id);

    if (order > 0) {
        // The place in the order of "Apply selected in order".
        draw_badge(painter, tile.right() + 4.0, tile.top(), label_metrics, order);
    }
    if (current_ == entry.id && hasFocus()) {
        // The keyboard focus: a dashed ring in the focus colour around the chip.
        painter.setPen(QPen(workspace_focus_colour(), 1.0, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(tile.adjusted(-3.0, -3.0, 3.0, 3.0), 4.0, 4.0);
    }
    painter.restore();
}

// --- Mouse ------------------------------------------------------------------------------------

void ProcessIconLayer::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    setFocus(Qt::MouseFocusReason);
    const QPoint point = event->position().toPoint();
    const auto id = icon_at(point);
    const bool control = (event->modifiers() & Qt::ControlModifier) != 0;
    const bool shift = (event->modifiers() & Qt::ShiftModifier) != 0;
    press_ = point;
    pressed_ = id;
    press_toggled_ = false;
    if (id) {
        std::vector<ProcessIcons::Id> selection = icons_.selection();
        if (control && icons_.selected(*id)) {
            std::erase(selection, *id);
            icons_.set_selection(selection);
        } else if (control || shift) {
            selection.push_back(*id);
            icons_.set_selection(selection);
            press_toggled_ = true;
        } else if (!icons_.selected(*id)) {
            const std::vector<ProcessIcons::Id> one{*id};
            icons_.set_selection(one);
            press_toggled_ = true;
        }
        current_ = id;
        update();
    } else {
        selection_before_band_ = control ? icons_.selection() : std::vector<ProcessIcons::Id>{};
        if (!control) {
            icons_.clear_selection();
        }
        emit background_pressed(event->modifiers());
    }
}

void ProcessIconLayer::mouseMoveEvent(QMouseEvent* event) {
    const QPoint point = event->position().toPoint();
    if ((event->buttons() & Qt::LeftButton) != 0 && press_) {
        if (pressed_) {
            if ((point - *press_).manhattanLength() >= QApplication::startDragDistance()) {
                const QPoint press = *press_;
                press_.reset();
                start_drag(press);
            }
        } else {
            const QRect band = QRect(*press_, point).normalized();
            rubber_band_->setGeometry(band);
            rubber_band_->show();
            std::vector<ProcessIcons::Id> chosen = selection_before_band_;
            for (const ProcessIcons::Id id : rubber_band_ids(band)) {
                chosen.push_back(id);
            }
            icons_.set_selection(chosen);
            emit rubber_band_changed(band);
        }
        return;
    }
    const auto id = icon_at(point);
    if (id != hovered_) {
        hovered_ = id;
        update();
        const ProcessIcons::Entry* entry = id ? icons_.find(*id) : nullptr;
        emit hint_changed(entry != nullptr ? process_icon_explanation(entry->icon) : QString());
    }
}

void ProcessIconLayer::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    if (press_ && pressed_ && !press_toggled_ && event->modifiers() == Qt::NoModifier) {
        // A click on one of several selected icons selects it alone.
        const std::vector<ProcessIcons::Id> one{*pressed_};
        icons_.set_selection(one);
    }
    if (press_ && !pressed_) {
        if (rubber_band_->isVisible()) {
            rubber_band_->hide();
        } else if (in_front_) {
            set_in_front(false);
        }
    }
    press_.reset();
    pressed_.reset();
}

void ProcessIconLayer::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (const auto id = icon_at(event->position().toPoint())) {
            emit open_requested(*id);
            return;
        }
        emit background_double_clicked();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void ProcessIconLayer::leaveEvent(QEvent* event) {
    if (hovered_) {
        hovered_.reset();
        update();
        emit hint_changed(QString());
    }
    QWidget::leaveEvent(event);
}

std::vector<ProcessIcons::Id> ProcessIconLayer::rubber_band_ids(const QRect& band) const {
    std::vector<ProcessIcons::Id> ids;
    for (const ProcessIcons::Entry& entry : icons_.entries()) {
        if (band.intersects(icons_.shown_rect(entry))) {
            ids.push_back(entry.id);
        }
    }
    return ids;
}

// --- Dragging ---------------------------------------------------------------------------------

QMimeData* ProcessIconLayer::mime_data(const std::vector<ProcessIcons::Id>& ids) const {
    auto* mime = new QMimeData;
    const std::vector<ProcessIcon> list = icons_.icons(ids);
    // Empty where the reader would not take the icons whole: nothing is written then.
    mime->setData(QString::fromLatin1(process_icon_mime_type),
                  write_process_icons_within_limits(list).text);
    QStringList names;
    for (const ProcessIcon& icon : list) {
        names << icon.name;
    }
    mime->setText(names.join(QLatin1Char('\n')));
    return mime;
}

void ProcessIconLayer::start_drag(QPoint press) {
    const auto pressed = pressed_;
    pressed_.reset();
    if (!pressed) {
        return;
    }
    std::vector<ProcessIcons::Id> ids;
    if (icons_.selected(*pressed)) {
        ids = icons_.in_reading_order(icons_.selection());
    } else {
        ids = {*pressed};
    }
    // Icons the reader would not take whole still move on the workspace, but carry no icons
    // elsewhere (mime_data): the hint says why.
    if (const QString refusal = write_process_icons_within_limits(icons_.icons(ids)).refusal;
        !refusal.isEmpty()) {
        emit hint_changed(refusal);
    }
    // Windows take the drop only when the layer is behind them.
    set_in_front(false);

    QRect bounds;
    for (const ProcessIcons::Id id : ids) {
        bounds |= icons_.shown_rect(*icons_.find(id));
    }
    bounds = bounds.intersected(rect());
    const qreal ratio = devicePixelRatioF();
    QPixmap pixmap(bounds.size() * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        painter.setOpacity(0.85);
        painter.translate(-bounds.topLeft());
        std::size_t drawn = 0;
        for (const ProcessIcons::Id id : ids) {
            if (++drawn > drag_pixmap_icons) {
                break;
            }
            paint_icon(painter, *icons_.find(id), 0);
        }
    }

    dragged_ = ids;
    drag_start_ = press;
    auto* drag = new QDrag(this);
    drag->setMimeData(mime_data(ids));
    drag->setPixmap(pixmap);
    drag->setHotSpot(press - bounds.topLeft());
    drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
    dragged_.clear();
}

bool ProcessIconLayer::accepts(const QMimeData& mime) {
    if (mime.hasFormat(QString::fromLatin1(process_icon_mime_type)) ||
        default_icon(mime).has_value()) {
        return true;
    }
    const auto urls = mime.urls();
    return std::any_of(urls.begin(), urls.end(), [](const QUrl& url) {
        return url.isLocalFile() && QFileInfo(url.toLocalFile())
                                            .suffix()
                                            .compare(QString::fromLatin1(process_icon_extension),
                                                     Qt::CaseInsensitive) == 0;
    });
}

bool ProcessIconLayer::drop(const QMimeData& mime, std::optional<QPoint> point, bool from_here,
                            QPoint offset) {
    const QString icon_type = QString::fromLatin1(process_icon_mime_type);
    const QPoint middle(ProcessIcons::icon_size.width() / 2, ProcessIcons::icon_size.height() / 2);
    if (!dragged_.empty() && mime.hasFormat(icon_type)) {
        if (!from_here) {
            // From the panel of the icons, where the pointer was over a row.
            const ProcessIcons::Entry* held = icons_.find(held_);
            if (!point || held == nullptr) {
                return false;
            }
            offset = *point - middle - icons_.shown_position(*held);
        }
        std::vector<std::pair<ProcessIcons::Id, QPoint>> positions;
        for (const ProcessIcons::Id id : dragged_) {
            if (const ProcessIcons::Entry* entry = icons_.find(id)) {
                positions.emplace_back(id, icons_.shown_position(*entry) + offset);
            }
        }
        icons_.move(positions);
        return true;
    }
    if (mime.hasFormat(icon_type)) {
        ProcessIconReading reading = read_process_icons(mime.data(icon_type));
        if (reading.icons.empty()) {
            return false;
        }
        // The first icon lands at the point; the others keep their places relative to it.
        std::optional<QPoint> origin;
        for (const ProcessIcon& icon : reading.icons) {
            if (icon.position) {
                origin = origin ? QPoint(std::min(origin->x(), icon.position->x()),
                                         std::min(origin->y(), icon.position->y()))
                                : *icon.position;
            }
        }
        int index = 0;
        for (ProcessIcon& icon : reading.icons) {
            if (!point) {
                icon.position.reset();
                continue;
            }
            const QPoint corner = *point - middle;
            icon.position = icon.position && origin ? corner + (*icon.position - *origin)
                                                    : corner + QPoint(16, 16) * index;
            ++index;
        }
        const auto ids = icons_.add_all(std::move(reading.icons));
        icons_.set_selection(ids);
        current_ = ids.front();
        return true;
    }
    if (mime.hasFormat(QString::fromLatin1(process_mime_type))) {
        std::optional<ProcessIcon> made = default_icon(mime);
        if (!made) {
            return false;
        }
        ProcessIcon icon = std::move(*made);
        if (point) {
            icon.position = *point - middle;
        }
        const ProcessIcons::Id id = icons_.add(std::move(icon));
        const std::vector<ProcessIcons::Id> one{id};
        icons_.set_selection(one);
        current_ = id;
        return true;
    }
    QStringList files;
    for (const QUrl& url : mime.urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile())
                                         .suffix()
                                         .compare(QString::fromLatin1(process_icon_extension),
                                                  Qt::CaseInsensitive) == 0) {
            files << url.toLocalFile();
        }
    }
    if (files.isEmpty()) {
        return false;
    }
    emit files_dropped(files);
    return true;
}

void ProcessIconLayer::dragEnterEvent(QDragEnterEvent* event) {
    if (accepts(*event->mimeData())) {
        event->setDropAction(dragging() ? Qt::MoveAction : Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ProcessIconLayer::dragMoveEvent(QDragMoveEvent* event) {
    if (accepts(*event->mimeData())) {
        event->setDropAction(dragging() ? Qt::MoveAction : Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ProcessIconLayer::dropEvent(QDropEvent* event) {
    const bool from_here = event->source() == this;
    const QPoint point = event->position().toPoint();
    if (drop(*event->mimeData(), point, from_here, point - drag_start_)) {
        event->setDropAction(dragging() ? Qt::MoveAction : Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

// --- Keyboard ---------------------------------------------------------------------------------

void ProcessIconLayer::move_current(int dx, int dy) {
    const auto& entries = icons_.entries();
    if (entries.empty()) {
        return;
    }
    const ProcessIcons::Entry* from = current_ ? icons_.find(*current_) : nullptr;
    std::optional<ProcessIcons::Id> best;
    if (from == nullptr) {
        best = icons_.in_reading_order().front();
    } else {
        // The nearest icon in the direction, preferring those straight ahead.
        const QPointF centre = QRectF(icons_.shown_rect(*from)).center();
        double best_score = std::numeric_limits<double>::max();
        for (const auto& entry : entries) {
            if (entry.id == from->id) {
                continue;
            }
            const QPointF delta = QRectF(icons_.shown_rect(entry)).center() - centre;
            const double ahead = delta.x() * dx + delta.y() * dy;
            if (ahead <= 0.0) {
                continue;
            }
            const double aside = std::abs(delta.x() * dy) + std::abs(delta.y() * dx);
            const double score = ahead + 2.0 * aside;
            if (score < best_score) {
                best_score = score;
                best = entry.id;
            }
        }
    }
    if (best) {
        current_ = best;
        const std::vector<ProcessIcons::Id> one{*best};
        icons_.set_selection(one);
        update();
    }
}

void ProcessIconLayer::move_selection(QPoint by) {
    std::vector<std::pair<ProcessIcons::Id, QPoint>> positions;
    for (const ProcessIcons::Id id : icons_.selection()) {
        positions.emplace_back(id, icons_.shown_position(*icons_.find(id)) + by);
    }
    icons_.move(positions);
}

void ProcessIconLayer::keyPressEvent(QKeyEvent* event) {
    const bool control = (event->modifiers() & Qt::ControlModifier) != 0;
    const auto selection_or_current = [this] {
        std::vector<ProcessIcons::Id> ids = icons_.selection();
        if (ids.empty() && current_) {
            ids.push_back(*current_);
        }
        return ids;
    };
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const int dx = event->key() == Qt::Key_Left ? -1 : event->key() == Qt::Key_Right ? 1 : 0;
        const int dy = event->key() == Qt::Key_Up ? -1 : event->key() == Qt::Key_Down ? 1 : 0;
        if (control) {
            move_selection(QPoint(dx, dy) * key_step);
        } else {
            move_current(dx, dy);
        }
        return;
    }
    case Qt::Key_Space:
        if (current_) {
            std::vector<ProcessIcons::Id> selection = icons_.selection();
            if (icons_.selected(*current_)) {
                std::erase(selection, *current_);
            } else {
                selection.push_back(*current_);
            }
            icons_.set_selection(selection);
        }
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (current_) {
            emit open_requested(*current_);
        }
        return;
    case Qt::Key_F2:
        if (current_) {
            start_rename(*current_);
        }
        return;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        icons_.remove(selection_or_current());
        return;
    case Qt::Key_Escape:
        if (in_front_) {
            set_in_front(false);
        } else {
            icons_.clear_selection();
            emit selection_cleared();
        }
        return;
    case Qt::Key_Menu: {
        const ProcessIcons::Entry* entry = current_ ? icons_.find(*current_) : nullptr;
        const QPoint point = entry != nullptr ? icons_.shown_rect(*entry).center() : QPoint(8, 8);
        QContextMenuEvent menu(QContextMenuEvent::Keyboard, point, mapToGlobal(point));
        contextMenuEvent(&menu);
        return;
    }
    default:
        break;
    }
    if (event->matches(QKeySequence::SelectAll)) {
        std::vector<ProcessIcons::Id> all;
        for (const auto& entry : icons_.entries()) {
            all.push_back(entry.id);
        }
        icons_.set_selection(all);
        return;
    }
    if (control && event->key() == Qt::Key_D) {
        const auto copies = icons_.duplicate(selection_or_current());
        icons_.set_selection(copies);
        return;
    }
    QWidget::keyPressEvent(event);
}

void ProcessIconLayer::contextMenuEvent(QContextMenuEvent* event) {
    std::optional<ProcessIcons::Id> id;
    if (event->reason() == QContextMenuEvent::Keyboard) {
        id = current_;
    } else {
        id = icon_at(event->pos());
    }
    std::vector<ProcessIcons::Id> ids;
    if (id) {
        if (!icons_.selected(*id)) {
            const std::vector<ProcessIcons::Id> one{*id};
            icons_.set_selection(one);
        }
        current_ = id;
        ids = icons_.in_reading_order(icons_.selection());
    }
    emit context_menu_requested(event->globalPos(), ids);
}

void ProcessIconLayer::focusInEvent(QFocusEvent* event) {
    if (!current_ && !icons_.entries().empty()) {
        current_ = icons_.in_reading_order().front();
    }
    update();
    QWidget::focusInEvent(event);
}

void ProcessIconLayer::focusOutEvent(QFocusEvent* event) {
    update();
    QWidget::focusOutEvent(event);
}

// --- Renaming ---------------------------------------------------------------------------------

void ProcessIconLayer::start_rename(ProcessIcons::Id id) {
    const ProcessIcons::Entry* entry = icons_.find(id);
    if (entry == nullptr) {
        return;
    }
    finish_rename(true);
    renaming_ = id;
    current_ = id;
    auto* field = new QLineEdit(this);
    field->setObjectName(QStringLiteral("process_icon_rename"));
    field->setAccessibleName(tr("Name of the process icon"));
    field->setMaxLength(static_cast<int>(process_icon_max_name_length));
    field->setText(entry->icon.name);
    field->selectAll();
    const QRect tile = icons_.shown_rect(*entry);
    // The field covers both lines of the tile, so that no half-hidden text shows beside it.
    field->setGeometry(tile.left() + 20, tile.top() + 2, tile.width() - 22, tile.height() - 4);
    field->installEventFilter(this);
    connect(field, &QLineEdit::editingFinished, this, [this] { finish_rename(true); });
    rename_field_ = field;
    field->show();
    field->setFocus(Qt::OtherFocusReason);
    update();
}

void ProcessIconLayer::finish_rename(bool keep) {
    if (!renaming_ || rename_field_ == nullptr) {
        return;
    }
    const ProcessIcons::Id id = *renaming_;
    renaming_.reset();
    QLineEdit* field = rename_field_;
    rename_field_ = nullptr;
    const QString text = field->text();
    // A click elsewhere in the window, such as in the panel of the icons, ends the renaming and
    // keeps the focus it took. When another window became the active one, the focus waits here.
    const bool had_focus = window()->focusWidget() == field;
    field->removeEventFilter(this);
    field->disconnect(this);
    field->hide();
    field->deleteLater();
    if (keep) {
        // An empty name is refused; the icon keeps its name.
        icons_.rename(id, text);
    }
    if (had_focus) {
        setFocus(Qt::OtherFocusReason);
    }
    update();
}

// --- Events -----------------------------------------------------------------------------------

bool ProcessIconLayer::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride &&
        static_cast<QKeyEvent*>(event)->matches(QKeySequence::SelectAll)) {
        // Ctrl+A selects all icons here, as it selects the text of a text field, rather than
        // switching the display stretch of the active image window.
        event->accept();
        return true;
    }
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        if (const auto id = icon_at(help->pos())) {
            const ProcessIcons::Entry* entry = icons_.find(*id);
            QToolTip::showText(help->globalPos(), process_icon_tip(entry->icon), this,
                               icons_.shown_rect(*entry));
        } else {
            QToolTip::hideText();
            event->ignore();
        }
        return true;
    }
    if (event->type() == QEvent::Move && pos() != QPoint(0, 0)) {
        // The workspace moves its children when it scrolls; the layer stays over its viewport.
        move(0, 0);
    }
    return QWidget::event(event);
}

bool ProcessIconLayer::eventFilter(QObject* watched, QEvent* event) {
    if (watched == &workspace_ && event->type() == QEvent::Resize) {
        fit_to_workspace();
    } else if (watched == &workspace_ && event->type() == QEvent::ChildAdded) {
        // The windows of the workspace are its other children: see below.
        QObject* child = static_cast<QChildEvent*>(event)->child();
        if (child != this && child->isWidgetType()) {
            child->installEventFilter(this);
        }
    } else if (event->type() == QEvent::ZOrderChange && watched != this && !in_front_ &&
               watched->parent() == &workspace_) {
        // The workspace lowers a window, a minimised one when another becomes the active one,
        // below every child of its viewport, this layer too, which would then lie over that
        // window and take its clicks: the layer goes below it again.
        lower();
    } else if (watched == rename_field_ && event->type() == QEvent::KeyPress &&
               static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        finish_rename(false);
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
