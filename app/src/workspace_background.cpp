// SPDX-License-Identifier: GPL-3.0-or-later

#include "workspace_background.h"

#include "branding.h"
#include "recent_images.h"
#include "style.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

WorkspaceBackground background_in_use = default_workspace_background;

/// The painters of the workspaces there are, which a new choice repaints.
std::vector<WorkspaceBackgroundPainter*>& painters() {
    static std::vector<WorkspaceBackgroundPainter*> list;
    return list;
}

// The lock-up's width: a share of the workspace's width, within bounds, and no taller than a
// share of its height. Below the smallest width the workspace is too small to show it calmly.
constexpr double lockup_width_share = 0.30;
constexpr double lockup_least_width = 220.0;
constexpr double lockup_most_width = 520.0;
constexpr double lockup_most_height_share = 0.12;
/// The middle of the lock-up and its line, a little above the middle of the workspace, where
/// the eye places the centre of an area.
constexpr double group_centre_share = 0.46;

/// The room between the line and the list of recent images, between the list's title and its
/// first entry, and between an entry's name and its folder; the height an entry adds to its
/// text's, and the least room kept below the list.
constexpr double recent_gap = 20.0;
constexpr double recent_title_gap = 6.0;
constexpr double recent_folder_gap = 14.0;
constexpr double recent_line_padding = 8.0;
constexpr double recent_bottom_room = 8.0;
/// The room between the line and the link to the tutorials below it.
constexpr double tutorial_gap = 8.0;

/// The names of the recent images are what is clicked: larger than the texts around them by this
/// factor.
constexpr double recent_name_scale = 1.25;

QFont recent_name_font(const QFont& font) {
    QFont name = font;
    if (font.pixelSize() > 0) {
        name.setPixelSize(static_cast<int>(std::lround(font.pixelSize() * recent_name_scale)));
    } else if (font.pointSizeF() > 0.0) {
        name.setPointSizeF(font.pointSizeF() * recent_name_scale);
    }
    return name;
}

/// The title of the list of recent images.
QString recent_title() {
    return QCoreApplication::translate("starbench::app::WorkspaceBackground", "Recently opened");
}

QString tutorial_title() {
    return QCoreApplication::translate("starbench::app::WorkspaceBackground",
                                       "Start with a tutorial");
}

// The click target of the link, distinct from the absolute paths of recent images.
const QString tutorial_link = QStringLiteral(":tutorial");

/// A recent image as the empty workspace lists it.
struct RecentLine {
    QString path;
    QString name;
    QString folder;
    /// The whole line, the part of it its text takes, where it takes clicks, and the name and
    /// the folder in it.
    QRectF line;
    QRectF hit;
    QRectF name_rect;
    QRectF folder_rect;
};

/// Where the lock-up and its line lie in a workspace of the size; empty where they do not fit.
struct EmptyLayout {
    QRectF lockup;
    QRectF hint;
    QRectF tutorial;
    /// The title of the recent images and their lines; none where none is listed.
    QRectF recent_title;
    std::vector<RecentLine> recent;
    /// All of it, with a margin for the antialiased edges.
    QRectF group;
};

/// Lays out the recent images below the line, as many as fit above the bottom of the workspace.
void lay_out_recent(EmptyLayout& layout, QSizeF size, const QFont& font,
                    const QStringList& recent) {
    if (recent.isEmpty()) {
        return;
    }
    const QFontMetricsF name_metrics(recent_name_font(font));
    const QFontMetricsF metrics(font);
    const double most_width = size.width() - 32.0;
    // The column as wide as its widest line, centred under the line about opening images.
    double width = metrics.horizontalAdvance(recent_title());
    for (const QString& path : recent) {
        const QString folder = recent_folder_text(path);
        width = std::max(width, name_metrics.horizontalAdvance(QFileInfo(path).fileName()) +
                                    recent_folder_gap + metrics.horizontalAdvance(folder));
    }
    width = std::min(std::ceil(width) + 2.0, most_width);
    const double left = std::round(size.width() / 2.0 - width / 2.0);
    const double line_height = name_metrics.height() + recent_line_padding;
    const double title_top =
        (layout.tutorial.isEmpty() ? layout.hint : layout.tutorial).bottom() + recent_gap;
    double top = title_top + metrics.height() + recent_title_gap;
    for (const QString& path : recent) {
        if (top + line_height > size.height() - recent_bottom_room) {
            break;
        }
        RecentLine line;
        line.path = path;
        line.line = QRectF(left, top, width, line_height);
        // The name takes what it needs, up to what the whole folder leaves of the line or two
        // thirds of it, whichever is more; the folder the rest.
        const double folder_width = metrics.horizontalAdvance(recent_folder_text(path));
        const double name_room =
            std::min(name_metrics.horizontalAdvance(QFileInfo(path).fileName()),
                     std::max(width * 2.0 / 3.0, width - recent_folder_gap - folder_width - 1.0));
        line.name = name_metrics.elidedText(QFileInfo(path).fileName(), Qt::ElideRight, name_room);
        line.name_rect = QRectF(
            left, top, std::ceil(name_metrics.horizontalAdvance(line.name)) + 1.0, line_height);
        const double folder_left = line.name_rect.right() + recent_folder_gap;
        const double folder_room = std::max(0.0, left + width - folder_left);
        line.folder = metrics.elidedText(recent_folder_text(path), Qt::ElideMiddle, folder_room);
        // On the line the larger name stands on.
        const double baseline = top + recent_line_padding / 2.0 + name_metrics.ascent();
        line.folder_rect =
            QRectF(folder_left, baseline - metrics.ascent(), folder_room, metrics.height());
        line.hit = QRectF(
            left, top,
            std::min(folder_left + metrics.horizontalAdvance(line.folder), left + width) - left,
            line_height);
        layout.recent.push_back(std::move(line));
        top += line_height;
    }
    if (!layout.recent.empty()) {
        layout.recent_title = QRectF(left, title_top, width, metrics.height());
        layout.group = layout.group.united(
            QRectF(left, title_top, width, top - title_top).adjusted(-2.0, -2.0, 2.0, 2.0));
    }
}

EmptyLayout empty_layout(QSizeF size, const QFont& font) {
    EmptyLayout layout;
    double width =
        std::clamp(size.width() * lockup_width_share, lockup_least_width, lockup_most_width);
    width = std::min(width, size.height() * lockup_most_height_share * lockup_aspect());
    const QFontMetricsF metrics(font);
    if (width < lockup_least_width * 0.75 || size.width() < width + 32.0) {
        return layout;
    }
    const double height = width / lockup_aspect();
    const double gap = std::max(16.0, height * 0.75);
    const double group_height = height + gap + metrics.height();
    const double top = std::round(size.height() * group_centre_share - group_height / 2.0);
    const double centre_x = size.width() / 2.0;
    layout.lockup = QRectF(std::round(centre_x - width / 2.0), top, width, height);
    const double hint_width =
        std::min(size.width() - 32.0, metrics.horizontalAdvance(empty_workspace_hint()) + 2.0);
    layout.hint = QRectF(std::round(centre_x - hint_width / 2.0), top + height + gap, hint_width,
                         metrics.height());
    const double link_width = metrics.horizontalAdvance(tutorial_title()) + 2.0;
    const double link_top = layout.hint.bottom() + tutorial_gap;
    if (link_width < size.width() && link_top + metrics.height() < size.height()) {
        layout.tutorial =
            QRectF(std::round(centre_x - link_width / 2.0), link_top, link_width, metrics.height());
    }
    layout.group =
        layout.lockup.united(layout.hint).united(layout.tutorial).adjusted(-2.0, -2.0, 2.0, 2.0);
    return layout;
}

/// The lock-up in the colours of the workspace, and its line and the recent images if wanted.
/// The lock-up stands at the same place with and without them, so that it does not jump when an
/// image opens. hovered is the recent image under the pointer.
void paint_empty(QPainter& painter, const EmptyLayout& layout, const QFont& font, bool hint,
                 const QString& hovered = {}) {
    const QColor grey = workspace_logo_colour();
    paint_lockup(painter, layout.lockup, {grey, workspace_logo_star_colour(), grey, grey});
    if (!hint) {
        return;
    }
    painter.setFont(font);
    painter.setPen(workspace_text_colour());
    const QFontMetricsF metrics(font);
    painter.drawText(
        layout.hint, Qt::AlignCenter,
        metrics.elidedText(empty_workspace_hint(), Qt::ElideRight, layout.hint.width()));
    if (!layout.tutorial.isEmpty()) {
        QFont link_font = font;
        link_font.setUnderline(true);
        painter.setFont(link_font);
        painter.setPen(hovered == tutorial_link ? text_colour() : workspace_text_colour());
        painter.drawText(layout.tutorial, Qt::AlignCenter, tutorial_title());
        painter.setPen(workspace_text_colour());
    }
    if (layout.recent.empty()) {
        return;
    }
    // Text alone, in the grey of the line: the title and the folders in its font, the names
    // larger. The name under the pointer brighter and underlined.
    painter.setFont(font);
    painter.drawText(layout.recent_title, Qt::AlignLeft | Qt::AlignVCenter, recent_title());
    for (const RecentLine& line : layout.recent) {
        const bool lit = line.path == hovered;
        QFont name_font = recent_name_font(font);
        name_font.setUnderline(lit);
        painter.setFont(name_font);
        painter.setPen(lit ? text_colour() : workspace_text_colour());
        painter.drawText(line.name_rect, Qt::AlignLeft | Qt::AlignVCenter, line.name);
        painter.setFont(font);
        painter.setPen(workspace_text_colour());
        painter.drawText(line.folder_rect, Qt::AlignLeft | Qt::AlignVCenter, line.folder);
    }
}

/// A point of the painter's device in logical units that falls on a whole device pixel.
QPointF on_device_pixel(QPointF point, qreal ratio) {
    return {std::round(point.x() * ratio) / ratio, std::round(point.y() * ratio) / ratio};
}

} // namespace

QString workspace_background_key(WorkspaceBackground background) {
    switch (background) {
    case WorkspaceBackground::plain:
        return QStringLiteral("plain");
    case WorkspaceBackground::logo:
        break;
    }
    return QStringLiteral("logo");
}

WorkspaceBackground workspace_background_of_key(const QString& key) {
    for (const auto background : {WorkspaceBackground::logo, WorkspaceBackground::plain}) {
        if (key == workspace_background_key(background)) {
            return background;
        }
    }
    return default_workspace_background;
}

WorkspaceBackground workspace_background() { return background_in_use; }

void set_workspace_background(WorkspaceBackground background) {
    if (background == background_in_use) {
        return;
    }
    background_in_use = background;
    for (WorkspaceBackgroundPainter* painter : painters()) {
        painter->refresh();
    }
}

QString empty_workspace_hint() {
    return QCoreApplication::translate("starbench::app::WorkspaceBackground",
                                       "Open an image: %1, a double-click here, or drop a file "
                                       "on the window")
        .arg(QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText));
}

void paint_workspace_background(QPainter& painter, QSize size, bool images_open,
                                WorkspaceBackground background) {
    painter.fillRect(QRect(QPoint(0, 0), size), workspace_colour());
    if (background != WorkspaceBackground::logo) {
        return;
    }
    const QFont font = QApplication::font();
    const EmptyLayout layout = empty_layout(QSizeF(size), font);
    if (!layout.group.isEmpty()) {
        paint_empty(painter, layout, font, !images_open);
    }
}

WorkspaceBackgroundPainter::WorkspaceBackgroundPainter(QAbstractScrollArea& workspace,
                                                       std::function<bool()> images_open,
                                                       QObject* parent)
    : QObject(parent), workspace_(workspace), images_open_(std::move(images_open)) {
    images_ = images_open_ && images_open_();
    workspace_.viewport()->installEventFilter(this);
    painters().push_back(this);
}

WorkspaceBackgroundPainter::~WorkspaceBackgroundPainter() { std::erase(painters(), this); }

bool WorkspaceBackgroundPainter::shows_logo() const {
    return workspace_background() == WorkspaceBackground::logo;
}

bool WorkspaceBackgroundPainter::shows_hint() const { return shows_logo() && !images_; }

void WorkspaceBackgroundPainter::check_images() {
    check_waiting_ = false;
    const bool images = images_open_ && images_open_();
    if (images != images_) {
        images_ = images;
        workspace_.viewport()->update();
    }
}

void WorkspaceBackgroundPainter::refresh() { workspace_.viewport()->update(); }

void WorkspaceBackgroundPainter::show_recent_images(RecentImages& recent) {
    recent_ = &recent;
    connect(&recent, &RecentImages::changed, this, &WorkspaceBackgroundPainter::refresh);
    refresh();
}

QStringList WorkspaceBackgroundPainter::shown_recent() const {
    if (recent_ == nullptr || !shows_hint()) {
        return {};
    }
    return recent_->files().mid(0, RecentImages::shown_on_workspace);
}

std::vector<std::pair<QString, QRect>> WorkspaceBackgroundPainter::recent_image_lines() const {
    std::vector<std::pair<QString, QRect>> lines;
    const QStringList recent = shown_recent();
    if (recent.isEmpty()) {
        return lines;
    }
    const QWidget* viewport = workspace_.viewport();
    EmptyLayout layout = empty_layout(QSizeF(viewport->size()), viewport->font());
    if (layout.group.isEmpty()) {
        return lines;
    }
    lay_out_recent(layout, QSizeF(viewport->size()), viewport->font(), recent);
    for (const RecentLine& line : layout.recent) {
        // The name and the folder take clicks, not the room of the line after them.
        lines.emplace_back(line.path, line.hit.toAlignedRect());
    }
    return lines;
}

QRect WorkspaceBackgroundPainter::tutorial_rect() const {
    if (!shows_hint()) {
        return {};
    }
    const QWidget* viewport = workspace_.viewport();
    return empty_layout(QSizeF(viewport->size()), viewport->font()).tutorial.toAlignedRect();
}

QString WorkspaceBackgroundPainter::recent_image_at(QPoint point) const {
    for (const auto& [path, rect] : recent_image_lines()) {
        if (rect.contains(point)) {
            return path;
        }
    }
    return {};
}

void WorkspaceBackgroundPainter::take_clicks_from(QWidget& cover,
                                                  std::function<bool(QPoint)> free) {
    cover_free_ = std::move(free);
    cover.installEventFilter(this);
}

void WorkspaceBackgroundPainter::set_hovered(const QString& file_path) {
    if (file_path != hovered_) {
        hovered_ = file_path;
        refresh();
    }
}

bool WorkspaceBackgroundPainter::cover_event(QWidget& cover, QEvent* event) {
    const auto at = [&](QPointF position) {
        const QPoint point = position.toPoint();
        if (cover_free_ && !cover_free_(point)) {
            return QString();
        }
        const QPoint mapped = cover.mapTo(workspace_.viewport(), point);
        return tutorial_rect().contains(mapped) ? tutorial_link : recent_image_at(mapped);
    };
    switch (event->type()) {
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const QString path = mouse->buttons() == Qt::NoButton ? at(mouse->position()) : QString();
        if (path != hovered_) {
            set_hovered(path);
            if (path.isEmpty()) {
                cover.unsetCursor();
            } else {
                cover.setCursor(Qt::PointingHandCursor);
            }
        }
        return false;
    }
    case QEvent::Leave:
        set_hovered({});
        cover.unsetCursor();
        return false;
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton) {
            return false;
        }
        pressed_ = at(mouse->position());
        return !pressed_.isEmpty();
    }
    case QEvent::MouseButtonDblClick: {
        // The first click opened the image already; the second neither opens it again nor
        // reaches the workspace, whose double-click would offer File › Open.
        const auto* mouse = static_cast<QMouseEvent*>(event);
        return mouse->button() == Qt::LeftButton && !at(mouse->position()).isEmpty();
    }
    case QEvent::MouseButtonRelease: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton || pressed_.isEmpty()) {
            return false;
        }
        const QString path = std::exchange(pressed_, QString());
        if (at(mouse->position()) == path) {
            set_hovered({});
            cover.unsetCursor();
            if (path == tutorial_link) {
                emit tutorial_requested();
            } else {
                emit recent_image_chosen(path);
            }
        }
        return true;
    }
    case QEvent::ToolTip: {
        const auto* help = static_cast<QHelpEvent*>(event);
        const QString path = at(help->pos());
        if (path.isEmpty()) {
            return false;
        }
        QToolTip::showText(
            help->globalPos(),
            path == tutorial_link ? tutorial_title() : QDir::toNativeSeparators(path), &cover);
        return true;
    }
    default:
        return false;
    }
}

bool WorkspaceBackgroundPainter::eventFilter(QObject* watched, QEvent* event) {
    if (watched != workspace_.viewport()) {
        auto* cover = qobject_cast<QWidget*>(watched);
        return cover != nullptr && cover_event(*cover, event);
    }
    switch (event->type()) {
    case QEvent::Paint:
        // In place of QMdiArea's fill of the surface.
        paint(static_cast<QPaintEvent*>(event)->rect());
        return true;
    case QEvent::ChildAdded:
    case QEvent::ChildRemoved:
        // A window is added before it holds its contents: asked once the event loop is back.
        if (!check_waiting_) {
            check_waiting_ = true;
            QTimer::singleShot(0, this, &WorkspaceBackgroundPainter::check_images);
        }
        break;
    default:
        break;
    }
    return false;
}

void WorkspaceBackgroundPainter::paint(const QRect& exposed) {
    QWidget* viewport = workspace_.viewport();
    QPainter painter(viewport);
    painter.fillRect(exposed, workspace_colour());
    if (!shows_logo()) {
        return;
    }
    const qreal ratio = viewport->devicePixelRatioF();
    const QFont font = viewport->font();
    const QStringList recent = shown_recent();
    EmptyLayout layout = empty_layout(QSizeF(viewport->size()), font);
    if (layout.group.isEmpty()) {
        return;
    }
    lay_out_recent(layout, QSizeF(viewport->size()), font, recent);
    const QPointF corner = on_device_pixel(layout.group.topLeft(), ratio);
    if (!exposed.intersects(QRectF(corner, layout.group.size()).toAlignedRect())) {
        return;
    }
    const QString key =
        QStringLiteral("%1x%2@%3 %7 %4 %5 %6")
            .arg(viewport->width())
            .arg(viewport->height())
            .arg(ratio)
            .arg(shows_hint() ? 1 : 0)
            .arg(accent_scheme_key(accent_scheme()), font.key(), empty_workspace_hint()) +
        QLatin1Char(' ') + theme_key(theme()) + QLatin1Char('\n') + recent.join(QLatin1Char('\n')) +
        QLatin1Char('\n') + hovered_;
    if (key != logo_key_) {
        const QSize pixels(static_cast<int>(std::ceil(layout.group.width() * ratio)),
                           static_cast<int>(std::ceil(layout.group.height() * ratio)));
        QPixmap pixmap(pixels);
        pixmap.setDevicePixelRatio(ratio);
        pixmap.fill(workspace_colour());
        {
            QPainter on_pixmap(&pixmap);
            on_pixmap.translate(-corner);
            paint_empty(on_pixmap, layout, font, shows_hint(), hovered_);
        }
        logo_ = std::move(pixmap);
        logo_key_ = key;
        ++renderings_;
    }
    painter.drawPixmap(corner, logo_);
}

} // namespace starbench::app
