// SPDX-License-Identifier: GPL-3.0-or-later

#include "layers_panel.h"

#include "file_io.h"
#include "help_tip.h"
#include "icons.h"
#include "image_session.h"
#include "image_window.h"
#include "layer_actions.h"
#include "numbers.h"
#include "process_catalogue.h"
#include "process_icon_file.h"
#include "small_widgets.h"
#include "spacing.h"
#include "style.h"

#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/statistics.h>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>

namespace starbench::app {

namespace {

/// Width of the panel when it is unfolded at first.
constexpr int unfolded_width = 240;

/// Between the buttons of the row below the list: a hairline rather than a step of spacing.h,
/// since the row holds seven buttons and their gaps at the panel's narrowest, 200 pixels.
constexpr int button_gap = 1;
/// Around and between the blend mode, the opacity's label and its field: less than a step of
/// spacing.h, since the three just fit at the panel's narrowest, 200 pixels.
constexpr int properties_gap = 2;

/// The largest picture of a layer in a row, in pixels; a mask's picture is square.
constexpr int picture_width = 36;
constexpr int picture_height = 28;

/// Samples averaged per side for each pixel of a picture, at most.
constexpr std::size_t picture_samples = 6;

/// How far the rows of a level are indented from those of the level above it, in pixels.
constexpr int indent_step = 12;
/// The width of the chevron of a group, with its space.
constexpr int disclosure_width = 13;

/// The width of the bent arrow that marks a clipped layer, with its space.
constexpr int clip_width = 14;
/// How near the line between two rows Alt+click clips or releases, in pixels.
constexpr int clip_line_reach = 4;

/// The parts of a row: the eye, the chevron of a group (empty for other rows and where the
/// document has no group), the bent arrow of a clipped layer (empty for others), the picture of
/// the layer, the picture of its mask (empty without one), the line of the name (with the facts
/// at its right end) and the second line (empty for a row of one line, whose name is centred).
struct RowParts {
    QRect eye;
    QRect disclosure;
    QRect clip;
    QRect picture;
    QRect mask;
    QRect name;
    QRect kind;
};

/// Where the rows at a depth begin, right of the eye.
int level_left(const QRect& rect, int depth) {
    return rect.left() + 6 + 18 + 7 + depth * indent_step;
}

/// tree: the document has groups, so every row leaves room for a chevron; two_lines: the row
/// has a second line.
RowParts row_parts(const QRect& rect, bool mask, const QFontMetrics& metrics, int depth = 0,
                   bool tree = false, bool group = false, bool two_lines = false,
                   bool clipped = false) {
    RowParts parts;
    const int middle = rect.top() + rect.height() / 2;
    parts.eye = QRect(rect.left() + 6, middle - 8, 18, 16);
    int x = level_left(rect, tree ? depth : 0);
    if (tree) {
        if (group) {
            parts.disclosure = QRect(x - 1, middle - 6, 12, 12);
        }
        x += disclosure_width;
    }
    if (clipped) {
        parts.clip = QRect(x, rect.top(), clip_width, rect.height());
        x += clip_width;
    }
    parts.picture = QRect(x, middle - picture_height / 2, picture_width, picture_height);
    x = parts.picture.right() + 5;
    if (mask) {
        parts.mask = QRect(x, middle - picture_height / 2, picture_height, picture_height);
        x = parts.mask.right() + 5;
    }
    const int line = metrics.height();
    if (two_lines) {
        parts.name = QRect(x + 2, middle - line - 1, rect.right() - x - 6, line);
        parts.kind = QRect(x + 2, middle + 1, rect.right() - x - 6, line);
    } else {
        parts.name = QRect(x + 2, middle - line / 2, rect.right() - x - 6, line);
    }
    return parts;
}

/// The parts of the row of an index.
RowParts index_parts(const QModelIndex& index, const QRect& rect, const QFontMetrics& metrics) {
    return row_parts(rect, index.data(LayersModel::mask_role).toBool(), metrics,
                     index.data(LayersModel::depth_role).toInt(),
                     index.data(LayersModel::tree_role).toBool(),
                     index.data(LayersModel::group_role).toBool(),
                     !index.data(LayersModel::kind_role).toString().isEmpty() ||
                         !index.data(LayersModel::editing_role).toString().isEmpty(),
                     index.data(LayersModel::clipped_role).toBool());
}

/// The mark of a clipped layer: an arrow that comes from the layer's picture, bends and points
/// down to its base in the row below.
void draw_clip_mark(QPainter& painter, const QRect& box, const QColor& ink) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    const double right = box.right() - 2.0;
    const double left = box.left() + 4.5;
    const double top = box.center().y() - 3.0;
    const double bottom = box.bottom() - 4.0;
    QPainterPath arrow;
    arrow.moveTo(right, top);
    arrow.lineTo(left, top);
    arrow.lineTo(left, bottom);
    arrow.moveTo(left - 3.0, bottom - 3.0);
    arrow.lineTo(left, bottom);
    arrow.lineTo(left + 3.0, bottom - 3.0);
    painter.drawPath(arrow);
    painter.restore();
}

/// The side of the symbols in a row (the eye, the chevron of a group), and of the symbol of a
/// group or an adjustment layer in place of a picture, in pixels.
constexpr double row_symbol_side = 16.0;
constexpr double picture_symbol_side = 20.0;

/// A square of a side centred on a box.
QRectF centred_square(const QRectF& box, double side) {
    return {box.center().x() - side / 2.0, box.center().y() - side / 2.0, side, side};
}

/// Draws a picture centred in the box, with a quiet border.
void draw_picture(QPainter& painter, const QRect& box, const QImage& picture) {
    QRect target(QPoint(0, 0), picture.size().scaled(box.size(), Qt::KeepAspectRatio));
    target.moveCenter(box.center());
    painter.drawImage(target, picture);
    painter.setPen(QPen(quiet_border_colour(), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(target.adjusted(0, 0, -1, -1));
}

/// The contrasting inner edge keeps the frame visible over bright and dark thumbnails.
void draw_target_frame(QPainter& painter, const QRect& box) {
    painter.setPen(QPen(accent_colour(), 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(box).adjusted(-1.5, -1.5, 1.5, 1.5));
    painter.setPen(QPen(on_accent_colour(), 1.0));
    painter.drawRect(box.adjusted(0, 0, -1, -1));
}

/// Label the editing target before the other details. In a narrow row keep the noun.
void draw_editing_label(QPainter& painter, QRect& line, const QString& text, bool mask,
                        const QString& kind) {
    if (text.isEmpty() || line.width() <= 0) {
        return;
    }
    painter.save();
    QFont font = painter.font();
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    const QFontMetrics metrics(font);
    constexpr int pad = 4;
    const int details = kind.isEmpty() ? 0 : metrics.horizontalAdvance(kind) + 6;
    const int room = line.width() - 2 * pad - details;
    const QString label = metrics.horizontalAdvance(text) + 1 <= room
                              ? text
                              : (mask ? LayersModel::tr("Mask") : LayersModel::tr("Pixels"));
    const int width = metrics.horizontalAdvance(label) + 1 + 2 * pad;
    if (width <= line.width()) {
        const QRect badge(line.topLeft(), QSize(width, line.height()));
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent_colour());
        painter.drawRoundedRect(badge, 3, 3);
        painter.setPen(on_accent_colour());
        painter.drawText(badge, Qt::AlignCenter | Qt::TextSingleLine, label);
        line.setLeft(badge.right() + 6);
    }
    painter.restore();
}

/// The mark of a mask that is switched off: a cross over its picture in the problem colour, so
/// that the mask is seen to weigh nothing while its grey stays visible below the cross.
void draw_mask_off(QPainter& painter, const QRect& box) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(problem_colour(), 2.0, Qt::SolidLine, Qt::RoundCap));
    const QRectF cross = QRectF(box).adjusted(3.5, 3.5, -3.5, -3.5);
    painter.drawLine(cross.topLeft(), cross.bottomRight());
    painter.drawLine(cross.topRight(), cross.bottomLeft());
    painter.restore();
}

/// Draws the rows of the layers panel (see the top of layers_panel.h) as the style draws the rows
/// of a list: the active layer as a selected row with an accent bar at its left edge and its name
/// in semibold, the row under the pointer lit; hidden layers in the muted text colour and in
/// italics.
class LayerDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& /*index*/) const override {
        return {120, std::max(picture_height + 8, option.fontMetrics.height() * 2 + 8)};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        painter->save();
        const QRect rect = option.rect;
        const bool active = index.data(LayersModel::active_role).toBool();
        const bool selected = index.data(LayersModel::selected_role).toBool();
        const bool target = index.data(LayersModel::target_role).toBool();
        const bool visible = index.data(LayersModel::visible_role).toBool();
        // A layer in a hidden group is drawn as hidden, its eye as it is.
        const bool shown = index.data(LayersModel::shown_role).toBool();
        const bool mask = index.data(LayersModel::mask_role).toBool();
        const bool mask_selected = index.data(LayersModel::mask_selected_role).toBool();
        const bool group = index.data(LayersModel::group_role).toBool();
        const bool adjustment = index.data(LayersModel::adjustment_role).toBool();
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
        const RowParts parts = index_parts(index, rect, option.fontMetrics);

        // The row's background as the style draws it: the active layer and those selected with it,
        // marked by form as well as by the fill.
        draw_panel_row_background(*painter, option, selected);

        // The muted text colour keeps its contrast on the panel only; on the hover and the
        // selection fill the quieter parts take the secondary text colour.
        const bool lit = selected || hovered;
        const QColor text = selected ? selected_text_colour() : text_colour();
        const QColor dim = lit ? secondary_text_colour() : muted_text_colour();
        const QColor ink = visible && shown ? text : dim;
        draw_icon(*painter, visible ? Icon::eye : Icon::eye_closed,
                  centred_square(parts.eye, row_symbol_side), ink);
        if (!parts.clip.isNull()) {
            draw_clip_mark(*painter, parts.clip, ink);
        }

        const QImage picture = index.data(LayersModel::thumbnail_role).value<QImage>();
        if (group) {
            // Pointing right while the group's layers are folded away, down while they are
            // listed.
            draw_icon(*painter,
                      index.data(LayersModel::expanded_role).toBool() ? Icon::chevron_down
                                                                      : Icon::chevron_right,
                      centred_square(parts.disclosure, row_symbol_side), text);
            draw_icon(*painter, Icon::folder, centred_square(parts.picture, picture_symbol_side),
                      ink);
        } else if (adjustment || picture.isNull()) {
            draw_icon(*painter, Icon::adjustment,
                      centred_square(parts.picture, picture_symbol_side), ink);
        } else {
            draw_picture(*painter, parts.picture, picture);
        }
        if (mask) {
            draw_picture(*painter, parts.mask,
                         index.data(LayersModel::mask_thumbnail_role).value<QImage>());
            if (!index.data(LayersModel::mask_enabled_role).toBool()) {
                draw_mask_off(*painter, parts.mask);
            }
        }
        // The frame marks what processes act on: the mask of the active layer if it is
        // selected, else the pixels of the active pixel layer, or of the pixel layer below an
        // active adjustment layer or group (target).
        if (active && mask_selected) {
            draw_target_frame(*painter, parts.mask);
        } else if ((active && !group && !adjustment) || target) {
            draw_target_frame(*painter, parts.picture);
        }

        // The facts at the right end of the name's line and the second line in the muted text
        // colour, which keeps 4.5:1 on the panel; on the hover fill and the selection the
        // secondary one, which keeps it there.
        QRect name = parts.name;
        const QString facts = index.data(LayersModel::facts_role).toString();
        if (!facts.isEmpty()) {
            // At most half the line, so that the name keeps room; cut where it is longer.
            const QFontMetrics metrics(option.font);
            const int whole = metrics.horizontalAdvance(facts) + 1;
            const int width = std::min(whole, parts.name.width() / 2);
            painter->setFont(option.font);
            painter->setPen(dim);
            painter->drawText(
                QRect(parts.name.right() - width + 1, parts.name.top(), width, parts.name.height()),
                Qt::AlignRight | Qt::AlignVCenter,
                width < whole ? metrics.elidedText(facts, Qt::ElideRight, width) : facts);
            name.setRight(parts.name.right() - width - 6);
        }
        QFont font = option.font;
        font.setWeight(active ? QFont::DemiBold : QFont::Normal);
        font.setItalic(!visible || !shown);
        painter->setFont(font);
        painter->setPen(ink);
        const QFontMetrics name_metrics(font);
        painter->drawText(name, Qt::AlignLeft | Qt::AlignVCenter,
                          name_metrics.elidedText(index.data(Qt::DisplayRole).toString(),
                                                  Qt::ElideRight, name.width()));
        if (!parts.kind.isNull()) {
            painter->setFont(option.font);
            QRect line = parts.kind;
            const auto kind = index.data(LayersModel::kind_role).toString();
            draw_editing_label(*painter, line, index.data(LayersModel::editing_role).toString(),
                               mask_selected, kind);
            painter->setPen(dim);
            if (line.width() > 0) {
                painter->drawText(
                    line, Qt::AlignLeft | Qt::AlignVCenter,
                    option.fontMetrics.elidedText(kind, Qt::ElideRight, line.width()));
            }
        }
        painter->restore();
    }

    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override {
        // Over the name, which is what is edited.
        const RowParts parts = index_parts(index, option.rect, option.fontMetrics);
        editor->setGeometry(parts.name.adjusted(-2, -3, 0, 3));
    }
};

/// A small picture of an image: each pixel the mean of a few samples spread over its area; with
/// stretch, made visible by the display stretch of a linear image (an image that is stretched
/// already stays as it is), otherwise clipped to 0..1 (a mask).
QImage make_picture(const Image& image, bool stretch) {
    const auto full_width = static_cast<double>(image.width());
    const auto full_height = static_cast<double>(image.height());
    const double scale = std::min({static_cast<double>(picture_width) / full_width,
                                   static_cast<double>(picture_height) / full_height, 1.0});
    const std::size_t width =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(full_width * scale)));
    const std::size_t height =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(full_height * scale)));
    const std::size_t channels = std::min<std::size_t>(image.channels(), 3);
    Image small = Image::uninitialized(width, height, channels);
    const double step_x = static_cast<double>(image.width()) / static_cast<double>(width);
    const double step_y = static_cast<double>(image.height()) / static_cast<double>(height);
    const std::size_t across_x =
        std::clamp<std::size_t>(static_cast<std::size_t>(step_x), 1, picture_samples);
    const std::size_t across_y =
        std::clamp<std::size_t>(static_cast<std::size_t>(step_y), 1, picture_samples);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            for (std::size_t c = 0; c < channels; ++c) {
                double sum = 0.0;
                std::size_t count = 0;
                for (std::size_t j = 0; j < across_y; ++j) {
                    const auto sy = static_cast<std::size_t>(
                        (static_cast<double>(y) +
                         (static_cast<double>(j) + 0.5) / static_cast<double>(across_y)) *
                        step_y);
                    for (std::size_t i = 0; i < across_x; ++i) {
                        const auto sx = static_cast<std::size_t>(
                            (static_cast<double>(x) +
                             (static_cast<double>(i) + 0.5) / static_cast<double>(across_x)) *
                            step_x);
                        const float value = image.at(std::min(sx, image.width() - 1),
                                                     std::min(sy, image.height() - 1), c);
                        if (std::isfinite(value)) {
                            sum += static_cast<double>(value);
                            ++count;
                        }
                    }
                }
                small.at(x, y, c) =
                    count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : 0.0F;
            }
        }
    }
    std::vector<DisplayTransfer> transfers;
    if (stretch) {
        transfers = suggest_display_transfers(image_statistics(small));
        transfers.resize(display_channel_count(small));
    }
    QImage picture(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGB32);
    auto* bits = reinterpret_cast<std::uint32_t*>(picture.bits());
    const auto stride = static_cast<std::size_t>(picture.bytesPerLine()) / sizeof(std::uint32_t);
    render_display(small, DisplayView{}, transfers,
                   DisplayBuffer{.pixels = std::span(bits, stride * height),
                                 .width = width,
                                 .height = height,
                                 .stride = stride});
    return picture;
}

/// The size of the buttons below the list: one size for all, those with a menu included, so
/// that the seven of them fit the narrowest panel.
constexpr QSize panel_button_size(24, 24);

/// The choice of blend mode: where the panel is narrow, the mode's name is cut with an ellipsis,
/// as long names are elsewhere, and the tooltip names it whole. It may become as narrow as the
/// name of Normal needs, so that the opacity fits beside it at the panel's narrowest width.
class BlendModeBox final : public QComboBox {
  public:
    using QComboBox::QComboBox;

    [[nodiscard]] QSize minimumSizeHint() const override {
        QStyleOptionComboBox option;
        initStyleOption(&option);
        const QSize text(fontMetrics().horizontalAdvance(blend_mode_text(BlendMode::normal)),
                         fontMetrics().height());
        const QSize size = style()->sizeFromContents(QStyle::CT_ComboBox, &option, text, this);
        return {size.width(), QComboBox::minimumSizeHint().height()};
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QStylePainter painter(this);
        painter.setPen(palette().color(QPalette::Text));
        QStyleOptionComboBox option;
        initStyleOption(&option);
        painter.drawComplexControl(QStyle::CC_ComboBox, option);
        const QRect field = style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                    QStyle::SC_ComboBoxEditField, this);
        option.currentText =
            fontMetrics().elidedText(option.currentText, Qt::ElideRight, field.width() - 2);
        painter.drawControl(QStyle::CE_ComboBoxLabel, option);
    }
};

/// A button of the row below the list: its symbol only, with the command's name as its
/// accessible name and tooltip, and what it does as its status tip, which the status line shows.
QToolButton* panel_button(QWidget* parent, Icon icon, const QString& command,
                          const QString& explanation, const QString& name) {
    auto* button = new QToolButton(parent);
    button->setObjectName(name);
    button->setText(command);
    button->setIcon(line_icon(icon));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAutoRaise(true);
    button->setFixedSize(panel_button_size);
    button->setAccessibleName(command);
    button->setToolTip(command);
    button->setStatusTip(explanation);
    return button;
}

/// A button whose menu opens on a click, with the menu's chevron the style draws.
QToolButton* menu_button(QWidget* parent, Icon icon, const QString& command,
                         const QString& explanation, const QString& name) {
    QToolButton* button = panel_button(parent, icon, command, explanation, name);
    button->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(button);
    menu->setToolTipsVisible(true);
    button->setMenu(menu);
    return button;
}

/// A button that triggers the action and follows it: enabled with it, named as it is (a layer
/// or a group), and, where the action says why it cannot be used, with the reason in the
/// tooltip after the name.
QToolButton* action_button(QWidget* parent, QAction* action, Icon icon, const QString& name) {
    QToolButton* button = panel_button(parent, icon, {}, {}, name);
    const auto follow = [button, action] {
        button->setEnabled(action->isEnabled());
        const QString command = action->iconText();
        button->setText(command);
        button->setAccessibleName(command);
        button->setStatusTip(action->statusTip());
        const QString tip = action->toolTip();
        button->setToolTip(!tip.isEmpty() && tip != action->statusTip() && tip != command
                               ? command + QLatin1Char('\n') + tip
                               : command);
    };
    follow();
    QObject::connect(button, &QToolButton::clicked, action, &QAction::trigger);
    QObject::connect(action, &QAction::changed, button, follow);
    return button;
}

/// The tip of the choice of blend mode for a layer.
QString blend_tip() {
    return LayersPanel::tr("How the active layer mixes with the layers below it. Normal shows the "
                           "layer itself. Stars over a starless image: Add for a linear image, "
                           "Screen for a stretched one.");
}

/// The tip of a blend mode in the list: one sentence on what the mode does to the picture below.
QString blend_mode_tip(BlendMode mode) {
    switch (mode) {
    case BlendMode::normal:
        return LayersPanel::tr(
            "Shows the layer itself over the layers below it, as far as its opacity "
            "and mask let it.");
    case BlendMode::darken:
        return LayersPanel::tr("Keeps the darker of the layer and the picture below it, channel by "
                               "channel.");
    case BlendMode::multiply:
        return LayersPanel::tr(
            "Darkens the picture below it by the layer's brightness: white leaves "
            "it as it is, black makes it black.");
    case BlendMode::colour_burn:
        return LayersPanel::tr(
            "Darkens the picture below it and deepens its contrast the darker the "
            "layer is; white leaves it as it is.");
    case BlendMode::linear_burn:
        return LayersPanel::tr(
            "Darkens the picture below it by how far the layer lies below white, "
            "evenly from shadows to highlights; white leaves it as it is.");
    case BlendMode::lighten:
        return LayersPanel::tr(
            "Keeps the brighter of the layer and the picture below it, channel by "
            "channel.");
    case BlendMode::screen:
        return LayersPanel::tr("Brightens what lies below it as two pictures projected together "
                               "do, not past white: puts stars back onto a stretched starless "
                               "image.");
    case BlendMode::colour_dodge:
        return LayersPanel::tr(
            "Brightens the picture below it and flattens its contrast the brighter "
            "the layer is, up to white; black leaves it as it is.");
    case BlendMode::add:
        return LayersPanel::tr("Adds the layer to what lies below it: puts stars back onto a "
                               "linear starless image, where light adds up.");
    case BlendMode::overlay:
        return LayersPanel::tr(
            "Raises the contrast of the picture below it by the layer, keeping its "
            "own shadows and highlights; mid grey leaves it as it is.");
    case BlendMode::soft_light:
        return LayersPanel::tr(
            "Gently brightens the picture below it where the layer is lighter than "
            "mid grey and darkens it where the layer is darker.");
    case BlendMode::hard_light:
        return LayersPanel::tr(
            "Brightens the picture below it as Screen where the layer is lighter "
            "than mid grey and darkens it as Multiply where it is darker.");
    case BlendMode::vivid_light:
        return LayersPanel::tr(
            "Dodges the picture below it where the layer is lighter than mid grey "
            "and burns it where it is darker, changing its contrast strongly.");
    case BlendMode::linear_light:
        return LayersPanel::tr("Brightens or darkens the picture below it evenly by twice the "
                               "layer's distance from mid grey.");
    case BlendMode::pin_light:
        return LayersPanel::tr(
            "Lifts the shadows of the picture below it where the layer is light and "
            "lowers its highlights where the layer is dark; mid grey leaves it as it is.");
    case BlendMode::difference:
        return LayersPanel::tr("Shows how much the layer and the picture below it differ: equal "
                               "pixels become black.");
    case BlendMode::exclusion:
        return LayersPanel::tr("A softer Difference: black leaves the picture below it as it is, "
                               "white inverts it, mid grey makes it grey.");
    case BlendMode::subtract:
        return LayersPanel::tr(
            "Takes the layer away from the picture below it, such as a model of the "
            "background from a linear image.");
    case BlendMode::divide:
        return LayersPanel::tr(
            "Divides the picture below it by the layer, such as by a model of what "
            "dims it, vignetting for example.");
    case BlendMode::hue:
        return LayersPanel::tr("Gives the picture below it the hue of the layer and keeps its own "
                               "saturation and brightness.");
    case BlendMode::saturation:
        return LayersPanel::tr(
            "Gives the picture below it the saturation of the layer and keeps its "
            "own hue and brightness.");
    case BlendMode::colour:
        return LayersPanel::tr("Gives the picture below it the hue and saturation of the layer and "
                               "keeps its own brightness.");
    case BlendMode::luminosity:
        return LayersPanel::tr(
            "Gives the picture below it the brightness of the layer and keeps its "
            "own hue and saturation.");
    }
    return {};
}

} // namespace

std::size_t layers_memory(const Document& document) {
    std::set<const Image*> counted;
    std::size_t bytes = 0;
    const auto count = [&](const std::shared_ptr<const Image>& image) {
        if (image && counted.insert(image.get()).second) {
            bytes += image->samples().size() * sizeof(float);
        }
    };
    for (std::size_t i = 0; i < document.layer_count(); ++i) {
        const Layer& layer = document.layer_at(i);
        count(layer.pixels());
        count(layer.mask());
    }
    return bytes;
}

QString memory_text(std::size_t bytes) {
    const auto value = static_cast<double>(bytes);
    if (value < 1e6) {
        return LayersPanel::tr("%1 kB").arg(std::ceil(value / 1e3), 0, 'f', 0);
    }
    if (value < 1e9) {
        return LayersPanel::tr("%1 MB").arg(value / 1e6, 0, 'f', 0);
    }
    return LayersPanel::tr("%1 GB").arg(value / 1e9, 0, 'f', 2);
}

// --- LayersModel ------------------------------------------------------------------------------

LayersModel::LayersModel(QObject* parent) : QAbstractListModel(parent) {}

void LayersModel::set_session(ImageSession* session) {
    if (session == session_) {
        return;
    }
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    session_ = session;
    thumbnails_.clear();
    if (session_ && !collapsed_.contains(session_.data())) {
        // The view state of an image ends with it.
        collapsed_[session_.data()];
        const ImageSession* key = session_.data();
        connect(session_, &QObject::destroyed, this, [this, key] { collapsed_.erase(key); });
    }
    if (session_) {
        connections_.push_back(
            connect(session_, &ImageSession::history_changed, this, &LayersModel::refresh));
        connections_.push_back(
            connect(session_, &ImageSession::active_layer_changed, this, &LayersModel::refresh));
        connections_.push_back(connect(session_, &ImageSession::selected_layers_changed, this,
                                       &LayersModel::update_rows));
    }
    beginResetModel();
    rows_ = read_rows();
    endResetModel();
    emit refreshed();
}

QImage LayersModel::thumbnail(const std::shared_ptr<const Image>& image, bool stretch) {
    if (!image) {
        return {};
    }
    const auto found = thumbnails_.find(image.get());
    if (found != thumbnails_.end() && found->second.image.lock() == image) {
        return found->second.picture;
    }
    QImage picture = make_picture(*image, stretch);
    thumbnails_[image.get()] = Thumbnail{image, picture};
    return picture;
}

std::vector<LayersModel::Row> LayersModel::read_rows() {
    std::vector<Row> rows;
    target_.reset();
    selected_.clear();
    if (!session_) {
        return rows;
    }
    std::erase_if(thumbnails_, [](const auto& entry) { return entry.second.image.expired(); });
    const Document& document = session_->document();
    active_ = document.active_layer();
    selected_ = session_->selected_layers();
    mask_selected_ = document.mask_selected();
    active_kind_ = document.layer(active_).kind();
    try {
        target_ = document.target().layer;
    } catch (const DocumentError&) {
        target_.reset();
    }
    std::set<LayerId>& collapsed = collapsed_[session_.data()];
    // Groups that are gone are forgotten; the groups the selected layers are in are expanded, so
    // that the active layer and every other one a command acts on is always listed.
    std::erase_if(collapsed, [&document](LayerId group) { return !document.contains(group); });
    for (const LayerId layer : selected_) {
        for (LayerId group = document.layer(layer).parent(); group != LayerId{};
             group = document.layer(group).parent()) {
            collapsed.erase(group);
        }
    }
    tree_ = false;
    for (std::size_t i = 0; i < document.layer_count(); ++i) {
        tree_ = tree_ || document.layer_at(i).kind() == LayerKind::group;
    }
    // From the top of the stack down: a group's layers lie directly below its entry, so the rows
    // list each group with its layers below it.
    for (std::size_t i = document.layer_count(); i-- > 0;) {
        const Layer& layer = document.layer_at(i);
        Row row;
        bool folded = false;
        for (LayerId group = layer.parent(); group != LayerId{};
             group = document.layer(group).parent()) {
            const Layer& entry = document.layer(group);
            folded = folded || collapsed.contains(group);
            row.shown = row.shown && entry.visible();
            ++row.depth;
        }
        if (folded) {
            continue;
        }
        row.id = layer.id();
        row.name = to_qstring(layer.name());
        row.kind = layer.kind();
        row.parent = layer.parent();
        if (row.kind == LayerKind::group) {
            row.children = document.children(row.id).size();
        }
        if (row.kind == LayerKind::adjustment && layer.process() != nullptr) {
            row.process = to_qstring(layer.process()->declaration().label);
        }
        row.visible = layer.visible();
        row.opacity = layer.opacity();
        row.blend = layer.blend_mode();
        row.mask = layer.mask() != nullptr;
        row.mask_enabled = layer.mask_enabled();
        if (const std::optional<LayerId> base = document.clip_base(row.id)) {
            // A hidden base shows nothing of its clipped layers.
            const Layer& base_layer = document.layer(*base);
            row.clipped = true;
            row.base = to_qstring(base_layer.name());
            row.base_hidden = !base_layer.visible();
            row.shown = row.shown && base_layer.visible();
        }
        row.thumbnail = thumbnail(layer.pixels(), true);
        row.mask_thumbnail = thumbnail(layer.mask(), false);
        rows.push_back(std::move(row));
    }
    return rows;
}

void LayersModel::update_rows() {
    std::vector<Row> rows = read_rows();
    const bool same = rows.size() == rows_.size() &&
                      std::equal(rows.begin(), rows.end(), rows_.begin(),
                                 [](const Row& a, const Row& b) { return a.id == b.id; });
    if (same) {
        rows_ = std::move(rows);
        if (!rows_.empty()) {
            emit dataChanged(index(0), index(static_cast<int>(rows_.size()) - 1));
        }
    } else {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    }
}

void LayersModel::refresh() {
    update_rows();
    emit refreshed();
}

int LayersModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

Qt::ItemFlags LayersModel::flags(const QModelIndex& index) const {
    return index.isValid() ? Qt::ItemIsEnabled | Qt::ItemIsEditable : Qt::NoItemFlags;
}

QString LayersModel::details(const Row& row) const {
    QStringList parts;
    switch (row.kind) {
    case LayerKind::adjustment:
        parts << tr("Adjustment: %1").arg(row.process);
        break;
    case LayerKind::group:
        parts << (row.children == 1 ? tr("Group of 1 layer")
                                    : tr("Group of %1 layers").arg(row.children));
        break;
    case LayerKind::pixel:
        parts << tr("Pixel layer");
        break;
    }
    parts << QString::number(std::lround(row.opacity * 100.0)) + QStringLiteral(" %");
    if (row.blend != BlendMode::normal) {
        parts << blend_mode_text(row.blend);
    }
    if (row.mask) {
        parts << (row.mask_enabled ? tr("mask") : tr("mask off"));
    }
    if (row.clipped) {
        parts << tr("clipped to '%1'").arg(row.base);
    }
    if (!row.visible) {
        parts << tr("hidden");
    } else if (row.base_hidden) {
        parts << tr("its base is hidden");
    } else if (!row.shown) {
        parts << tr("in a hidden group");
    }
    return parts.join(QStringLiteral(" · "));
}

QString LayersModel::facts(const Row& row) {
    QStringList parts;
    if (row.blend != BlendMode::normal) {
        parts << blend_mode_text(row.blend);
    }
    if (const long percent = std::lround(row.opacity * 100.0); percent != 100) {
        parts << QString::number(percent) + QStringLiteral(" %");
    }
    return parts.join(QStringLiteral(" · "));
}

QString LayersModel::kind_line(const Row& row) const {
    QString text;
    switch (row.kind) {
    case LayerKind::adjustment:
        // The process where the name does not say it, as after a rename.
        text = row.process.isEmpty() || row.name == row.process
                   ? tr("Adjustment layer")
                   : tr("Adjustment layer: %1").arg(row.process);
        break;
    case LayerKind::group:
        text =
            row.children == 1 ? tr("Group of 1 layer") : tr("Group of %1 layers").arg(row.children);
        break;
    case LayerKind::pixel:
        // Its picture says what it is; a second line says only that its mask is off.
        return row.mask && !row.mask_enabled ? tr("Mask off") : QString();
    }
    if (row.mask) {
        text = row.mask_enabled ? tr("%1, mask").arg(text) : tr("%1, mask off").arg(text);
    }
    return text;
}

QVariant LayersModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= static_cast<int>(rows_.size())) {
        return {};
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    const bool active = row.id == active_;
    const bool selected = std::ranges::find(selected_, row.id) != selected_.end();
    switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole:
        return row.name;
    case Qt::ToolTipRole: {
        QString text = row.name + QStringLiteral(": ") + details(row) + QLatin1Char('.');
        if (active) {
            text +=
                QLatin1Char(' ') + (mask_selected_ ? tr("Processes act on its mask.")
                                    : row.kind != LayerKind::pixel ? tr("The active layer.")
                                                                   : tr("Processes act on it."));
        } else if (target_ && *target_ == row.id) {
            text += QLatin1Char(' ') +
                    (active_kind_ == LayerKind::group
                         ? tr("Processes act on it: the active layer above it is a group.")
                         : tr("Processes act on it: the active layer above it is an adjustment "
                              "layer."));
        }
        if (selected && !active) {
            text += QLatin1Char(' ') + tr("Selected together with the active layer.");
        }
        return text;
    }
    case id_role:
        return QVariant::fromValue(static_cast<qulonglong>(row.id));
    case adjustment_role:
        return row.kind == LayerKind::adjustment;
    case group_role:
        return row.kind == LayerKind::group;
    case depth_role:
        return row.depth;
    case expanded_role:
        return row.kind == LayerKind::group && expanded(row.id);
    case tree_role:
        return tree_;
    case shown_role:
        return row.shown;
    case visible_role:
        return row.visible;
    case opacity_role:
        return row.opacity;
    case clipped_role:
        return row.clipped;
    case mask_role:
        return row.mask;
    case mask_enabled_role:
        return row.mask_enabled;
    case editing_role:
        if (target_ == row.id && (row.mask || !active)) {
            return mask_selected_ ? tr("Editing mask") : tr("Editing pixels");
        }
        return QString();
    case Qt::AccessibleDescriptionRole: {
        QStringList parts;
        if (selected && selected_.size() > 1) {
            parts << (active ? tr("Active layer") : tr("Selected"));
        }
        if (const QString editing = data(index, editing_role).toString(); !editing.isEmpty()) {
            parts << editing;
        }
        parts << details(row);
        return parts.join(QStringLiteral(" · "));
    }
    case active_role:
        return active;
    case selected_role:
        return selected;
    case mask_selected_role:
        return active && mask_selected_;
    case target_role:
        return target_ && *target_ == row.id && !active;
    case details_role:
        return details(row);
    case facts_role:
        return facts(row);
    case kind_role:
        return kind_line(row);
    case thumbnail_role:
        return row.thumbnail;
    case mask_thumbnail_role:
        return row.mask_thumbnail;
    default:
        return {};
    }
}

bool LayersModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (!index.isValid() || role != Qt::EditRole || index.row() >= rowCount()) {
        return false;
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    const QString name = value.toString().trimmed();
    if (!name.isEmpty() && name != row.name) {
        emit rename_requested(row.id, name);
    }
    // The name changes when the step has succeeded.
    return false;
}

int LayersModel::row_of(LayerId layer) const {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].id == layer) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

LayerId LayersModel::layer_at(int row) const { return rows_.at(static_cast<std::size_t>(row)).id; }

int LayersModel::active_row() const { return session_ ? row_of(active_) : -1; }

std::size_t LayersModel::position_of_row(int row) const {
    return session_->document().position_of(layer_at(row));
}

int LayersModel::depth_at(int row) const { return rows_.at(static_cast<std::size_t>(row)).depth; }

bool LayersModel::group_at(int row) const {
    return rows_.at(static_cast<std::size_t>(row)).kind == LayerKind::group;
}

bool LayersModel::expanded(LayerId group) const {
    const auto found = collapsed_.find(session_.data());
    return found == collapsed_.end() || !found->second.contains(group);
}

void LayersModel::set_expanded(LayerId group, bool expanded) {
    if (!session_ || this->expanded(group) == expanded) {
        return;
    }
    if (expanded) {
        collapsed_[session_.data()].erase(group);
    } else {
        collapsed_[session_.data()].insert(group);
    }
    refresh();
}

std::optional<LayerPlace> LayersModel::place_of(const LayerDrop& drop, LayerId moved) const {
    if (!session_ || rows_.empty()) {
        return std::nullopt;
    }
    const Document& document = session_->document();
    const auto rows = static_cast<int>(rows_.size());
    // The index of a layer among the layers of its group without the moved one.
    const auto index_without = [&](LayerId layer) {
        std::vector<LayerId> siblings = document.children(document.layer(layer).parent());
        std::erase(siblings, moved);
        return static_cast<std::size_t>(std::find(siblings.begin(), siblings.end(), layer) -
                                        siblings.begin());
    };
    const auto count_without = [&](LayerId group) {
        std::vector<LayerId> inside = document.children(group);
        std::erase(inside, moved);
        return inside.size();
    };
    if (drop.into >= 0) {
        if (drop.into >= rows || !group_at(drop.into)) {
            return std::nullopt;
        }
        const LayerId group = layer_at(drop.into);
        return LayerPlace{group, count_without(group)};
    }
    if (drop.gap < 0 || drop.gap > rows) {
        return std::nullopt;
    }
    // Above the row below the gap, if it is at the depth.
    if (drop.gap < rows && depth_at(drop.gap) == drop.depth) {
        const LayerId below = layer_at(drop.gap);
        if (below == moved) {
            return LayerPlace{document.layer(below).parent(), index_in_group(document, below)};
        }
        return LayerPlace{document.layer(below).parent(), index_without(below) + 1};
    }
    if (drop.gap == 0) {
        return std::nullopt;
    }
    // Below the row above the gap, or below the group it is in at the depth.
    const int above = drop.gap - 1;
    LayerId layer = layer_at(above);
    int depth = depth_at(above);
    if (drop.depth == depth + 1 && group_at(above)) {
        // Into a group whose layers are not listed below it: at their top.
        return LayerPlace{layer, count_without(layer)};
    }
    if (drop.depth > depth) {
        return std::nullopt;
    }
    for (; depth > drop.depth; --depth) {
        layer = document.layer(layer).parent();
    }
    if (layer == moved) {
        return LayerPlace{document.layer(layer).parent(), index_in_group(document, layer)};
    }
    return LayerPlace{document.layer(layer).parent(), index_without(layer)};
}

// --- LayerList --------------------------------------------------------------------------------

LayerList::LayerList(QWidget* parent) : QListView(parent) {
    // The view's own dragging and dropping is off, since rows are dragged here; setting that
    // mode refuses drops as well, so drops are accepted again afterwards.
    setDragDropMode(QAbstractItemView::NoDragDrop);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
}

int LayerList::gap_at(const QPoint& point) const {
    const int rows = model() != nullptr ? model()->rowCount() : 0;
    const QModelIndex index = indexAt(point);
    if (!index.isValid()) {
        if (rows == 0) {
            return 0;
        }
        const QRect first = visualRect(model()->index(0, 0));
        return point.y() < first.top() ? 0 : rows;
    }
    const QRect rect = visualRect(index);
    return index.row() + (point.y() > rect.center().y() ? 1 : 0);
}

LayerDrop LayerList::drop_at(const QPoint& point) const {
    const auto* layers = qobject_cast<const LayersModel*>(model());
    const int rows = layers != nullptr ? layers->rowCount() : 0;
    if (rows == 0) {
        return LayerDrop{.gap = 0, .depth = 0, .into = -1};
    }
    const QModelIndex index = indexAt(point);
    if (!index.isValid()) {
        const QRect first = visualRect(layers->index(0, 0));
        // Below the last row: the bottom of the stack.
        return point.y() < first.top() ? LayerDrop{.gap = 0, .depth = 0, .into = -1}
                                       : LayerDrop{.gap = rows, .depth = 0, .into = -1};
    }
    const int row = index.row();
    const QRect rect = visualRect(index);
    const int depth = layers->depth_at(row);
    const double along = static_cast<double>(point.y() - rect.top()) /
                         static_cast<double>(std::max(1, rect.height()));
    if (layers->group_at(row) && along >= 0.3 && along <= 0.7) {
        return LayerDrop{.gap = -1, .depth = depth + 1, .into = row};
    }
    if (along < 0.5) {
        return LayerDrop{.gap = row, .depth = depth, .into = -1};
    }
    // Below the row: at the top of a group's listed layers, or at a depth from that of the row
    // below to that of this row, chosen by the pointer's distance from the left.
    const int next = row + 1;
    if (next < rows && layers->depth_at(next) > depth) {
        return LayerDrop{.gap = next, .depth = depth + 1, .into = -1};
    }
    const int lowest = next < rows ? layers->depth_at(next) : 0;
    const int chosen = std::clamp((point.x() - level_left(rect, 0) + indent_step / 2) / indent_step,
                                  lowest, depth);
    return LayerDrop{.gap = next, .depth = chosen, .into = -1};
}

void LayerList::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        press_point_ = event->position().toPoint();
        pressed_ = indexAt(press_point_);
    }
    QListView::mousePressEvent(event);
}

void LayerList::mouseMoveEvent(QMouseEvent* event) {
    if ((event->buttons() & Qt::LeftButton) == 0 || !pressed_.isValid() ||
        (event->position().toPoint() - press_point_).manhattanLength() <
            QApplication::startDragDistance()) {
        QListView::mouseMoveEvent(event);
        return;
    }
    auto* mime = new QMimeData;
    mime->setData(QString::fromLatin1(mime_type),
                  QByteArray::number(pressed_.data(LayersModel::id_role).toULongLong()));
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    // The row as it looks, under the pointer.
    const QRect rect = visualRect(pressed_);
    drag->setPixmap(viewport()->grab(rect));
    drag->setHotSpot(press_point_ - rect.topLeft());
    pressed_ = QPersistentModelIndex();
    // Within the list a row moves; dropped on the empty workspace, its layer becomes a new image
    // (MainWindow::new_image_from_layer), a copy.
    drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
}

void LayerList::forget_press() { pressed_ = QPersistentModelIndex(); }

void LayerList::mouseReleaseEvent(QMouseEvent* event) {
    forget_press();
    QListView::mouseReleaseEvent(event);
}

void LayerList::set_data_drops(DataDropCheck check, DataDropAction action) {
    data_check_ = std::move(check);
    data_action_ = std::move(action);
}

std::optional<LayerList::DataDrop> LayerList::data_drop(const QDropEvent& event) const {
    if (!data_check_) {
        return std::nullopt;
    }
    const QModelIndex index = indexAt(event.position().toPoint());
    return data_check_(*event.mimeData(), index.isValid() ? index.row() : -1);
}

void LayerList::show_data_drop(int row, const QString& text) {
    if (row != data_row_) {
        data_row_ = row;
        viewport()->update();
    }
    if (text != data_text_) {
        data_text_ = text;
        emit data_drop_text_changed(text);
    }
}

void LayerList::show_data_answer(const DataDrop& answer, const QPoint& point) {
    const LayerDrop line = answer.possible && answer.line ? *answer.line : LayerDrop{};
    if (line != drop_) {
        drop_ = line;
        viewport()->update();
    }
    show_data_drop(answer.possible && !answer.line ? indexAt(point).row() : -1, answer.text);
}

void LayerList::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasFormat(QString::fromLatin1(mime_type))) {
        event->acceptProposedAction();
        drop_ = drop_at(event->position().toPoint());
        viewport()->update();
    } else if (const std::optional<DataDrop> answer = data_drop(*event)) {
        // Taken on entering, whatever the row, so that the moves come here and say each row.
        show_data_answer(*answer, event->position().toPoint());
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void LayerList::dragMoveEvent(QDragMoveEvent* event) {
    if (event->mimeData()->hasFormat(QString::fromLatin1(mime_type))) {
        event->acceptProposedAction();
        drop_ = drop_at(event->position().toPoint());
        viewport()->update();
    } else if (const std::optional<DataDrop> answer = data_drop(*event)) {
        show_data_answer(*answer, event->position().toPoint());
        if (answer->possible || answer->refused_on_drop) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
        } else {
            event->ignore();
        }
    } else {
        event->ignore();
    }
}

void LayerList::dragLeaveEvent(QDragLeaveEvent* event) {
    drop_ = LayerDrop{};
    show_data_drop(-1, QString());
    viewport()->update();
    event->accept();
}

void LayerList::dropEvent(QDropEvent* event) {
    drop_ = LayerDrop{};
    viewport()->update();
    if (!event->mimeData()->hasFormat(QString::fromLatin1(mime_type))) {
        const std::optional<DataDrop> answer = data_drop(*event);
        show_data_drop(-1, QString());
        if (!answer || (!answer->possible && !answer->refused_on_drop) || !data_action_) {
            event->ignore();
            return;
        }
        event->setDropAction(Qt::CopyAction);
        event->accept();
        data_action_(*event->mimeData(), indexAt(event->position().toPoint()).row());
        return;
    }
    const QByteArray payload = event->mimeData()->data(QString::fromLatin1(mime_type));
    bool ok = false;
    const qulonglong id = payload.toULongLong(&ok);
    if (!ok) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    emit layer_dropped(static_cast<LayerId>(id), drop_at(event->position().toPoint()));
}

void LayerList::paintEvent(QPaintEvent* event) {
    QListView::paintEvent(event);
    if (data_row_ >= 0 && model() != nullptr && data_row_ < model()->rowCount()) {
        // A dragged image would become the mask of this row's layer: a frame around the row, as
        // around a group a row goes into.
        QPainter painter(viewport());
        painter.setPen(QPen(accent_colour(), 2.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(
            QRectF(visualRect(model()->index(data_row_, 0))).adjusted(1.0, 1.0, -1.0, -1.0));
    }
    if ((drop_.gap < 0 && drop_.into < 0) || model() == nullptr || model()->rowCount() == 0) {
        return;
    }
    const int rows = model()->rowCount();
    QPainter painter(viewport());
    if (drop_.into >= 0 && drop_.into < rows) {
        // Into a group: a frame around its row.
        const QRect rect = visualRect(model()->index(drop_.into, 0));
        painter.setPen(QPen(accent_colour(), 2.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(rect).adjusted(1.0, 1.0, -1.0, -1.0));
        return;
    }
    // The place the row goes to: a line between two rows, from where the rows of its level
    // begin, with a mark at its start.
    const QRect last = visualRect(model()->index(rows - 1, 0));
    const int y =
        drop_.gap < rows ? visualRect(model()->index(drop_.gap, 0)).top() : last.bottom() + 1;
    const bool tree = model()->index(0, 0).data(LayersModel::tree_role).toBool();
    const int left = tree ? level_left(last, drop_.depth) - 4 : 0;
    painter.fillRect(QRect(left, y - 1, viewport()->width() - left, 3), accent_colour());
    if (tree) {
        painter.fillRect(QRect(left, y - 4, 3, 9), accent_colour());
    }
}

// --- LayersPanel ------------------------------------------------------------------------------

LayersPanel::LayersPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("layers_panel"));
    model_ = new LayersModel(this);
    actions_ = new LayerActions(this, this);

    content_ = new QWidget(this);
    header_ = new PanelHeader(tr("Layers"), Icon::chevron_right, content_);
    header_->setObjectName(QStringLiteral("layers_header"));
    header_->setToolTip(tr("Folds the layers and the history away."));
    title_ = header_->subject();
    title_->setObjectName(QStringLiteral("layers_title"));
    // Small facts at the right of the header, quieter than the image's name in other headers.
    title_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    QPalette fact_colours = title_->palette();
    fact_colours.setColor(QPalette::WindowText, muted_text_colour());
    title_->setPalette(fact_colours);

    list_ = new LayerList(content_);
    list_->setObjectName(QStringLiteral("layers_list"));
    list_->setModel(model_);
    list_->setItemDelegate(new LayerDelegate(list_));
    list_->setUniformItemSizes(true);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setMouseTracking(true);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setFocusPolicy(Qt::ClickFocus);

    // What the panel will show, in one muted line.
    empty_label_ = empty_panel_line(tr("The layers of the active image"), content_);
    empty_label_->setObjectName(QStringLiteral("layers_empty"));

    pages_ = new QStackedWidget(content_);
    pages_->addWidget(empty_label_);
    pages_->addWidget(list_);

    // The properties of the active layer in one row above the list: how it mixes with what lies
    // below it at the left, and how much at the right. The opacity is a number field without a
    // slider: beside the field and the blend mode a slider would have no usable length at the
    // panel's narrowest width.
    properties_ = new QWidget(content_);
    properties_->setObjectName(QStringLiteral("layers_properties"));
    blend_box_ = new BlendModeBox(properties_);
    blend_box_->setObjectName(QStringLiteral("layers_blend_mode"));
    blend_box_->setAccessibleName(tr("Blend mode"));
    blend_box_->setToolTip(blend_tip());
    // The modes in their groups (darkening, lightening, contrast, difference, colour), each
    // group after a separator.
    std::optional<BlendModeGroup> group;
    for (const BlendMode mode : all_blend_modes()) {
        if (group && *group != blend_mode_group(mode)) {
            blend_box_->insertSeparator(blend_box_->count());
        }
        group = blend_mode_group(mode);
        blend_box_->addItem(blend_mode_text(mode), static_cast<int>(mode));
        blend_box_->setItemData(blend_box_->count() - 1, blend_mode_tip(mode), Qt::ToolTipRole);
    }
    // It takes the room the opacity leaves.
    blend_box_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* opacity_label = new QLabel(tr("Opacity"), properties_);
    opacity_label->setObjectName(QStringLiteral("layers_opacity_label"));
    opacity_box_ = new WholeSpinBox(properties_);
    opacity_box_->setObjectName(QStringLiteral("layers_opacity"));
    opacity_box_->setAccessibleName(tr("Opacity"));
    opacity_box_->setToolTip(tr("How much of the active layer shows over the layers below it, "
                                "from 0 % to 100 %."));
    opacity_box_->setRange(0, 100);
    opacity_box_->setSuffix(QStringLiteral(" %"));
    opacity_box_->setKeyboardTracking(false);
    opacity_label->setBuddy(opacity_box_);
    auto* properties_layout = new QHBoxLayout(properties_);
    // Tight at the panel's narrowest width, where the three just fit; wider, the label takes a
    // share of the room, so that a gap opens between the blend mode and the opacity.
    properties_layout->setContentsMargins(properties_gap, properties_gap, properties_gap,
                                          properties_gap);
    properties_layout->setSpacing(properties_gap);
    properties_layout->addWidget(blend_box_, 3);
    opacity_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    opacity_label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    properties_layout->addWidget(opacity_label, 1);
    properties_layout->addWidget(opacity_box_);

    // This row changes only the view, so it stays available while a layer is busy.
    auto* tint_label = new QLabel(tr("Tint"), content_);
    tint_slider_ = new QSlider(Qt::Horizontal, content_);
    tint_slider_->setObjectName(QStringLiteral("layers_tint_opacity"));
    tint_slider_->setRange(0, 100);
    tint_slider_->setAccessibleName(tint_label->text());
    tint_slider_->setToolTip(tr("Adjusts the tint of masks and selections in all images. Press M "
                                "to hide or show the active layer’s mask overlay."));
    tint_label->setBuddy(tint_slider_);
    auto* tint_value = new QLabel(QStringLiteral("100 %"), content_);
    tint_value->setMinimumWidth(tint_value->sizeHint().width());
    tint_value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const auto show_percent = [tint_value](int percent) {
        tint_value->setText(QString::number(percent) + QStringLiteral(" %"));
    };
    connect(tint_slider_, &QSlider::valueChanged, tint_value, show_percent);
    show_percent(tint_slider_->value());
    auto* tint_row = new QHBoxLayout;
    tint_row->setContentsMargins(properties_gap, 0, properties_gap, 0);
    tint_row->setSpacing(spacing::tight);
    tint_row->addWidget(tint_label);
    tint_row->addWidget(tint_slider_, 1);
    tint_row->addWidget(tint_value);

    // The buttons, one compact row of symbols of one size: new layers (and duplicate), new
    // adjustment layers, masks and groups with their menus at the left; moving at the right,
    // and removing at the right end.
    QToolButton* new_button =
        menu_button(content_, Icon::plus, tr("New Layer"),
                    tr("Adds a pixel layer, an adjustment layer or a group above the active one, "
                       "or duplicates the selected layers."),
                    QStringLiteral("layers_new"));
    QMenu* new_menu = new_button->menu();
    new_menu->addAction(actions_->action(QStringLiteral("new_pixel_layer")));
    new_menu->addMenu(actions_->image_menu());
    new_menu->addAction(actions_->action(QStringLiteral("new_empty_layer")));
    new_menu->addMenu(actions_->adjustment_menu());
    new_menu->addAction(actions_->action(QStringLiteral("new_group")));
    new_menu->addSeparator();
    new_menu->addAction(actions_->action(QStringLiteral("duplicate_layer")));
    QToolButton* adjustment_button =
        panel_button(content_, Icon::adjustment, tr("New Adjustment Layer"),
                     tr("Adds an adjustment layer above the active one: a process that acts on "
                        "the layers below it and stays editable. A selection becomes its mask."),
                     QStringLiteral("layers_adjustment"));
    adjustment_button->setPopupMode(QToolButton::InstantPopup);
    adjustment_button->setMenu(actions_->adjustment_menu());
    QToolButton* mask_button =
        menu_button(content_, Icon::mask, tr("Layer Mask"),
                    tr("Adds, inverts, switches off or removes the mask of the active layer."),
                    QStringLiteral("layers_mask"));
    mask_button->menu()->addAction(actions_->action(QStringLiteral("add_mask_from_selection")));
    mask_button->menu()->addAction(actions_->action(QStringLiteral("add_mask_showing_all")));
    mask_button->menu()->addMenu(actions_->mask_image_menu());
    for (const char* name :
         {"invert_mask", "remove_mask", "disable_mask", "hide_mask", "act_on_mask"}) {
        mask_button->menu()->addAction(actions_->action(QString::fromLatin1(name)));
    }
    QToolButton* group_button =
        menu_button(content_, Icon::folder, tr("Group"),
                    tr("Groups: makes a group, puts the selected layers into one, ungroups or "
                       "merges a group."),
                    QStringLiteral("layers_group"));
    for (const char* name : {"new_group", "group_layer", "ungroup", "merge_group"}) {
        group_button->menu()->addAction(actions_->action(QString::fromLatin1(name)));
    }
    QToolButton* up_button =
        action_button(content_, actions_->action(QStringLiteral("move_layer_up")), Icon::arrow_up,
                      QStringLiteral("layers_up"));
    QToolButton* down_button =
        action_button(content_, actions_->action(QStringLiteral("move_layer_down")),
                      Icon::arrow_down, QStringLiteral("layers_down"));
    QToolButton* remove_button =
        action_button(content_, actions_->action(QStringLiteral("remove_layer")), Icon::bin,
                      QStringLiteral("layers_remove"));
    auto* button_row = new QHBoxLayout;
    button_row->setContentsMargins(spacing::list_inset, 0, spacing::list_inset, 0);
    button_row->setSpacing(button_gap);
    for (QToolButton* button : {new_button, adjustment_button, mask_button, group_button}) {
        button_row->addWidget(button);
    }
    button_row->addStretch(1);
    button_row->addWidget(up_button);
    button_row->addWidget(down_button);
    button_row->addSpacing(spacing::related - button_gap);
    button_row->addWidget(remove_button);

    // Shown only while there is something to say, between the list and the buttons: the list
    // gives it the room, so that the buttons under the pointer stay where they are. It keeps
    // the same height whatever it says (steady_text.h).
    message_ = new SteadyText(content_);
    message_->setObjectName(QStringLiteral("layers_message"));
    message_->setMargin(spacing::tight);
    message_->set_least_lines(3);
    message_->hide();

    // What the part of the row under the pointer does, after the row's own tooltip; on no row,
    // how the list is used.
    help_tip_ = new HelpTip(this);
    help_tip_->set_fallback(hint_text());

    auto* content_layout = new QVBoxLayout(content_);
    content_layout->setContentsMargins(0, 0, 0, 0);
    content_layout->setSpacing(spacing::tight);
    content_layout->addWidget(header_);
    content_layout->addWidget(properties_);
    content_layout->addLayout(tint_row);
    content_layout->addWidget(pages_, 1);
    content_layout->addWidget(message_);
    content_layout->addLayout(button_row);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(content_, 1);
    setMinimumWidth(200);
    resize(unfolded_width, height());

    connect(header_, &QAbstractButton::clicked, this, [this] { set_expanded(!expanded_); });
    connect(list_, &QListView::customContextMenuRequested, this, &LayersPanel::show_context_menu);
    // The name tab of an image window dropped on a row: a mask from that image.
    list_->set_data_drops(
        [this](const QMimeData& dragged, int row) -> std::optional<LayerList::DataDrop> {
            const ImageWindow* source = ImageWindow::dragged(dragged, actions_->open_images());
            if (source == nullptr) {
                // A process icon or a process of the tool panel: an adjustment layer.
                return process_drop(dragged, row);
            }
            return mask_drop(*source, row);
        },
        [this](const QMimeData& dragged, int row) {
            if (const ImageWindow* source =
                    ImageWindow::dragged(dragged, actions_->open_images())) {
                drop_mask(*source, row);
            } else {
                drop_process(dragged, row);
            }
        });
    connect(list_, &LayerList::data_drop_text_changed, this, &LayersPanel::drop_text_changed);
    connect(list_, &LayerList::layer_dropped, this, [this](LayerId layer, const LayerDrop& drop) {
        const int row = model_->row_of(layer);
        if (row >= 0) {
            drop_row(row, drop);
        }
    });
    connect(model_, &LayersModel::rename_requested, actions_,
            [this](LayerId layer, const QString& name) { actions_->rename(layer, name); });
    connect(model_, &LayersModel::refreshed, this, &LayersPanel::update_properties);
    connect(model_, &LayersModel::refreshed, this, &LayersPanel::update_title);
    connect(actions_, &LayerActions::message, this, [this](const QString& text, bool problem) {
        // Steps that succeeded show in the history; the panel says what went wrong.
        show_message(problem ? text : QString(), problem);
    });
    list_->viewport()->installEventFilter(this);
    list_->installEventFilter(this);

    connect(blend_box_, &QComboBox::activated, this, &LayersPanel::commit_blend_mode);
    connect(opacity_box_, &QSpinBox::valueChanged, this, &LayersPanel::commit_opacity);
    set_session(nullptr);
}

LayersPanel::~LayersPanel() {
    // The parts of the panel are destroyed after its members; what they signal on the way must
    // not reach the panel any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

QString LayersPanel::hint_text() {
    return tr("Click the layer or mask thumbnail to choose what to edit. Shift+click the mask "
              "to switch its effect off or on. Right-click the layer to hide or show the mask "
              "overlay. Double-click renames. On an adjustment layer it opens its "
              "settings. Drag to reorder, onto a group to put a layer into it. Alt+click the line "
              "between two layers to clip the upper one to the lower one. A process dropped on "
              "a layer becomes an adjustment layer above it; on the empty part, at the top. "
              "Ctrl+click or Shift+click selects several layers, to duplicate, group, merge or "
              "remove them together.");
}

int LayersPanel::clip_line_at(const QPoint& point) const {
    // The line between a row and the row below it: near the lower edge of the one or the upper
    // edge of the other.
    const int rows = model_->rowCount();
    for (const int offset : {0, -clip_line_reach, clip_line_reach}) {
        const QModelIndex index = list_->indexAt(point + QPoint(0, offset));
        if (!index.isValid()) {
            continue;
        }
        const QRect rect = list_->visualRect(index);
        if (std::abs(point.y() - (rect.bottom() + 1)) <= clip_line_reach &&
            index.row() + 1 < rows) {
            return index.row();
        }
        if (std::abs(point.y() - rect.top()) <= clip_line_reach && index.row() > 0) {
            return index.row() - 1;
        }
    }
    return -1;
}

bool LayersPanel::toggle_clipped(int row) {
    if (row < 0 || row >= model_->rowCount() || session() == nullptr) {
        return false;
    }
    const LayerId layer = model_->layer_at(row);
    return actions_->set_clipped(layer, !session()->document().layer(layer).clipped());
}

void LayersPanel::set_session(ImageSession* session) {
    if (session == this->session() && session != nullptr) {
        return;
    }
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    show_message(QString(), false);
    model_->set_session(session);
    actions_->set_session(session);
    if (session != nullptr) {
        connections_.push_back(
            connect(session, &ImageSession::file_path_changed, this, &LayersPanel::update_title));
        connections_.push_back(
            connect(session, &ImageSession::name_changed, this, &LayersPanel::update_title));
        connections_.push_back(connect(session, &ImageSession::selected_layers_changed, this,
                                       &LayersPanel::update_title));
        connections_.push_back(
            connect(session, &ImageSession::busy_changed, this, &LayersPanel::update_properties));
        connections_.push_back(connect(session, &QObject::destroyed, this, [this] {
            // The image was closed; the main window names the next active one.
            connections_.clear();
            model_->set_session(nullptr);
            actions_->set_session(nullptr);
            pages_->setCurrentWidget(empty_label_);
            update_title();
            update_properties();
        }));
    }
    pages_->setCurrentWidget(session != nullptr ? static_cast<QWidget*>(list_) : empty_label_);
    update_title();
    update_properties();
}

void LayersPanel::update_title() {
    const ImageSession* current = session();
    if (current == nullptr) {
        title_->setText(QString());
        title_->setToolTip(QString());
        return;
    }
    const Document& document = current->document();
    const std::size_t count = document.layer_count();
    const QString memory = memory_text(layers_memory(document));
    const std::size_t selected = current->selected_layers().size();
    title_->setText((selected > 1 ? QString::number(selected) + QLatin1Char('/') : QString()) +
                    QString::number(count) + QStringLiteral(" · ") + memory);
    title_->setToolTip(
        subject_tooltip(current->name(), current->file_path()) + QLatin1Char('\n') +
        (count == 1 ? tr("1 layer, whose pixels and mask take %1.").arg(memory)
                    : tr("%1 layers, whose pixels and masks take %2.").arg(count).arg(memory)) +
        (selected > 1 ? QLatin1Char('\n') + tr("%1 of them are selected.").arg(selected)
                      : QString()));
}

void LayersPanel::update_properties() {
    const ImageSession* current = session();
    const bool free = current != nullptr && !current->busy();
    properties_->setEnabled(free);
    int percent = 100;
    BlendMode blend = BlendMode::normal;
    bool group = false;
    if (current != nullptr) {
        const Document& document = current->document();
        const Layer& active = document.layer(document.active_layer());
        percent = static_cast<int>(std::lround(active.opacity() * 100.0));
        blend = active.blend_mode();
        group = active.kind() == LayerKind::group;
    }
    // A group has no blend mode: its layers mix as they would without it.
    blend_box_->setEnabled(!group);
    blend_box_->setToolTip(group ? tr("A group has no blend mode: its layers mix with what lies "
                                      "below it as they would without the group, and the group "
                                      "mixes their result by its opacity and mask.")
                                 // The mode whole, which a narrow panel cuts.
                                 : tr("Blend mode: %1.").arg(blend_mode_text(blend)) +
                                       QLatin1Char('\n') + blend_tip());
    {
        const QSignalBlocker blocker(blend_box_);
        blend_box_->setCurrentIndex(blend_box_->findData(static_cast<int>(blend)));
    }
    {
        const QSignalBlocker blocker(opacity_box_);
        opacity_box_->setValue(percent);
    }
    if (const int row = model_->active_row(); row >= 0) {
        list_->scrollTo(model_->index(row), QAbstractItemView::EnsureVisible);
    }
}

void LayersPanel::commit_opacity() {
    const ImageSession* current = session();
    if (current == nullptr) {
        return;
    }
    const Document& document = current->document();
    const LayerId layer = document.active_layer();
    const int percent = opacity_box_->value();
    if (std::lround(document.layer(layer).opacity() * 100.0) == percent) {
        return;
    }
    set_opacity(percent / 100.0);
}

void LayersPanel::commit_blend_mode() {
    ImageSession* current = session();
    if (current == nullptr) {
        return;
    }
    const LayerId layer = current->document().active_layer();
    const auto mode = static_cast<BlendMode>(blend_box_->currentData().toInt());
    if (current->document().layer(layer).blend_mode() == mode) {
        return;
    }
    show_message(QString(), false);
    if (!actions_->set_blend_mode(layer, mode)) {
        update_properties();
    }
}

void LayersPanel::set_opacity(double opacity) {
    if (ImageSession* current = session()) {
        show_message(QString(), false);
        if (!actions_->set_opacity(current->document().active_layer(), opacity)) {
            update_properties();
        }
    }
}

void LayersPanel::set_expanded(bool expanded) {
    if (expanded == expanded_) {
        return;
    }
    expanded_ = expanded;
    content_->setVisible(expanded);
    emit expanded_changed(expanded);
}

void LayersPanel::describe(const QString& text) { help_tip_->set_text(text); }

void LayersPanel::show_message(const QString& text, bool problem) {
    QPalette colours = message_->palette();
    colours.setColor(QPalette::WindowText,
                     problem ? problem_colour() : palette().color(QPalette::WindowText));
    message_->setPalette(colours);
    message_->setText(text);
    message_->setVisible(!text.isEmpty());
}

void LayersPanel::choose_row(int row, bool mask) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    show_message(QString(), false);
    actions_->choose(model_->layer_at(row), mask);
}

void LayersPanel::toggle_selected(int row) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    const LayerId layer = model_->layer_at(row);
    LayerId active = session()->document().active_layer();
    std::vector<LayerId> selected = session()->selected_layers();
    if (std::ranges::find(selected, layer) == selected.end()) {
        selected.push_back(layer);
    } else if (selected.size() == 1) {
        return;
    } else {
        std::erase(selected, layer);
        if (layer == active) {
            // The nearest of the others; of two as near, the upper one.
            const auto distance = [&](LayerId other) {
                const int at = model_->row_of(other);
                return std::pair(std::abs(at - row), at);
            };
            active = *std::ranges::min_element(selected, {}, distance);
        }
    }
    show_message(QString(), false);
    actions_->select(selected, active);
}

void LayersPanel::select_to(int row) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    const int active = model_->active_row();
    std::vector<LayerId> selected;
    for (int at = std::min(active, row); at <= std::max(active, row); ++at) {
        selected.push_back(model_->layer_at(at));
    }
    show_message(QString(), false);
    actions_->select(selected, session()->document().active_layer());
}

void LayersPanel::toggle_visible(int row) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    show_message(QString(), false);
    const bool visible = model_->index(row).data(LayersModel::visible_role).toBool();
    actions_->set_visible(model_->layer_at(row), !visible);
}

QRect LayersPanel::mask_rect(int row) const {
    if (row < 0 || row >= model_->rowCount()) {
        return {};
    }
    const QModelIndex index = model_->index(row);
    return index_parts(index, list_->visualRect(index), list_->fontMetrics()).mask;
}

void LayersPanel::toggle_mask(int row) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount() ||
        !model_->index(row).data(LayersModel::mask_role).toBool()) {
        return;
    }
    show_message(QString(), false);
    const bool enabled = model_->index(row).data(LayersModel::mask_enabled_role).toBool();
    actions_->set_mask_enabled(model_->layer_at(row), !enabled);
}

void LayersPanel::open_row(int row) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    if (model_->index(row).data(LayersModel::adjustment_role).toBool()) {
        actions_->edit_adjustment(model_->layer_at(row));
    } else {
        rename_row(row);
    }
}

void LayersPanel::rename_row(int row) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    show_message(QString(), false);
    list_->edit(model_->index(row));
}

void LayersPanel::move_row(int row, int gap) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount() || gap < 0 ||
        gap > model_->rowCount()) {
        return;
    }
    const int depth = gap < model_->rowCount() ? model_->depth_at(gap) : 0;
    drop_row(row, LayerDrop{.gap = gap, .depth = depth, .into = -1});
}

void LayersPanel::drop_row(int row, const LayerDrop& drop) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount()) {
        return;
    }
    const LayerId layer = model_->layer_at(row);
    const std::optional<LayerPlace> place = model_->place_of(drop, layer);
    if (!place) {
        return;
    }
    // A drop where the layer is changes nothing, and says nothing.
    const Document& document = session()->document();
    if (document.layer(layer).parent() == place->group &&
        index_in_group(document, layer) == place->index) {
        return;
    }
    show_message(QString(), false);
    actions_->move(layer, place->group, place->index);
}

void LayersPanel::set_row_expanded(int row, bool expanded) {
    if (session() == nullptr || row < 0 || row >= model_->rowCount() || !model_->group_at(row)) {
        return;
    }
    const LayerId group = model_->layer_at(row);
    if (!expanded) {
        // What a command acts on stays listed: folding takes the layers in the group out of the
        // selection, and if the active one was among them, the group is active and selected.
        const Document& document = session()->document();
        const auto inside = [&document, group](LayerId layer) {
            for (LayerId at = document.layer(layer).parent(); at != LayerId{};
                 at = document.layer(at).parent()) {
                if (at == group) {
                    return true;
                }
            }
            return false;
        };
        LayerId active = document.active_layer();
        std::vector<LayerId> selected = session()->selected_layers();
        if (std::erase_if(selected, inside) > 0) {
            if (inside(active)) {
                active = group;
                if (std::ranges::find(selected, group) == selected.end()) {
                    selected.push_back(group);
                }
            }
            show_message(QString(), false);
            actions_->select(selected, active);
        }
    }
    model_->set_expanded(group, expanded);
}

LayerList::DataDrop LayersPanel::mask_drop(const ImageWindow& source, int row) const {
    const ImageSession* session = model_->session();
    if (session == nullptr) {
        return {};
    }
    const QString source_name = QStringLiteral("'%1'").arg(source.session().name());
    const QString target_name = QStringLiteral("'%1'").arg(session->name());
    if (&source.session() == session) {
        return {.possible = false,
                .text = tr("The layers panel shows the layers of %1 itself. Make another image "
                           "the active one to give one of its layers a mask from %1.")
                            .arg(source_name)};
    }
    if (row < 0 || row >= model_->rowCount()) {
        return {.possible = false,
                .text = tr("Drop %1 on a layer of %2 to make it that layer's mask.")
                            .arg(source_name, target_name)};
    }
    if (session->busy()) {
        return {
            .possible = false,
            .text =
                tr("A step is running on %1; drop again when it has finished.").arg(target_name)};
    }
    if (!source.session().image()) {
        return {};
    }
    if (const QString problem =
            mask_from_image_problem(session->document(), session->name(), *source.session().image(),
                                    source.session().name());
        !problem.isEmpty()) {
        return {.possible = false, .text = problem};
    }
    const Layer& layer = session->document().layer(model_->layer_at(row));
    const QString name = QStringLiteral("'%1'").arg(to_qstring(layer.name()));
    const bool group = layer.kind() == LayerKind::group;
    QString text = group ? tr("Drop to make %1 the mask of the group %2.").arg(source_name, name)
                         : tr("Drop to make %1 the mask of the layer %2.").arg(source_name, name);
    if (layer.mask()) {
        text += QLatin1Char(' ') + tr("It replaces the mask it has.");
    }
    return {.possible = true, .text = text};
}

namespace {

/// What a drop of process data makes an adjustment layer of: the process and its parameters, or
/// the reason it cannot be one (refusal).
struct DroppedProcess {
    const Process* process = nullptr;
    std::optional<ParameterSet> parameters;
    QString label;
    QString refusal;
};

/// The process that dragged data carries: one process icon (with its settings) or a process of
/// the tool panel (with what a new adjustment layer of it starts with, LayerActions::
/// first_parameters); nothing for data that holds neither.
std::optional<DroppedProcess> dropped_process(const QMimeData& data, const QString& image,
                                              const LayerActions& actions) {
    const QString icon_type = QString::fromLatin1(process_icon_mime_type);
    const QString process_type = QString::fromLatin1(process_mime_type);
    const QString refused = LayersPanel::tr("No adjustment layer was added to %1.").arg(image);
    if (data.hasFormat(icon_type)) {
        const ProcessIconReading reading = read_process_icons(data.data(icon_type));
        if (reading.icons.empty()) {
            return std::nullopt;
        }
        DroppedProcess dropped;
        const ProcessIcon& icon = reading.icons.front();
        dropped.label = icon.label();
        if (reading.icons.size() > 1) {
            dropped.refusal = refused + QLatin1Char(' ') +
                              LayersPanel::tr("An adjustment layer is made of one process icon; "
                                              "drop the icons one at a time.");
        } else if (icon.process == nullptr) {
            dropped.refusal = refused + QLatin1Char(' ') +
                              LayersPanel::tr("%1 is a command, not a process, and cannot be an "
                                              "adjustment layer.")
                                  .arg(dropped.label);
        } else {
            dropped.process = icon.process;
            dropped.parameters = icon.parameters;
        }
        return dropped;
    }
    if (data.hasFormat(process_type)) {
        const QByteArray identifier = data.data(process_type);
        const CatalogueEntry entry = find_entry(
            std::string_view(identifier.constData(), static_cast<std::size_t>(identifier.size())));
        if (!entry) {
            return std::nullopt;
        }
        DroppedProcess dropped;
        dropped.label = entry.label();
        if (entry.process() == nullptr) {
            dropped.refusal = refused + QLatin1Char(' ') +
                              LayersPanel::tr("%1 is a command, not a process, and cannot be an "
                                              "adjustment layer.")
                                  .arg(dropped.label);
        } else {
            dropped.process = entry.process();
            dropped.parameters = actions.first_parameters(*entry.process());
        }
        return dropped;
    }
    return std::nullopt;
}

} // namespace

std::optional<LayerList::DataDrop> LayersPanel::process_drop(const QMimeData& dragged,
                                                             int row) const {
    const ImageSession* session = model_->session();
    if (session == nullptr) {
        return std::nullopt;
    }
    const QString image = QStringLiteral("'%1'").arg(session->name());
    const std::optional<DroppedProcess> dropped = dropped_process(dragged, image, *actions_);
    if (!dropped) {
        return std::nullopt;
    }
    QString refusal = dropped->refusal;
    if (refusal.isEmpty()) {
        refusal = session->adjustment_layer_problem(*dropped->process, *dropped->parameters);
    }
    if (!refusal.isEmpty()) {
        return LayerList::DataDrop{.possible = false, .text = refusal, .refused_on_drop = true};
    }
    if (session->busy()) {
        return LayerList::DataDrop{
            .possible = false,
            .text = tr("A step is running on %1; drop again when it has finished.").arg(image)};
    }
    const auto& selection = session->document().selection();
    const QString mask = selection && selection->enabled()
                             ? QLatin1Char(' ') + tr("The selection becomes its mask.")
                             : QString();
    if (row < 0 || row >= model_->rowCount()) {
        return LayerList::DataDrop{.possible = true,
                                   .text =
                                       tr("Drop to add %1 as an adjustment layer at the top of %2.")
                                           .arg(dropped->label, image) +
                                       mask,
                                   .line = LayerDrop{.gap = 0, .depth = 0, .into = -1}};
    }
    const Layer& layer = session->document().layer(model_->layer_at(row));
    return LayerList::DataDrop{
        .possible = true,
        .text = tr("Drop to add %1 as an adjustment layer directly above the layer '%2'.")
                    .arg(dropped->label, to_qstring(layer.name())) +
                mask,
        .line = LayerDrop{.gap = row, .depth = model_->depth_at(row), .into = -1}};
}

bool LayersPanel::drop_process(const QMimeData& dragged, int row) {
    ImageSession* session = model_->session();
    if (session == nullptr) {
        return false;
    }
    const QString image = QStringLiteral("'%1'").arg(session->name());
    const std::optional<DroppedProcess> dropped = dropped_process(dragged, image, *actions_);
    if (!dropped) {
        return false;
    }
    if (!dropped->refusal.isEmpty()) {
        show_message(dropped->refusal, true);
        return false;
    }
    if (session->adjustment_layer_problem(*dropped->process, *dropped->parameters).isEmpty() &&
        !session->busy()) {
        // New adjustment layers go directly above the active layer: the row's layer, or on the
        // empty part the top row's, so that the layer lands at the top of the stack.
        const int target = row >= 0 && row < model_->rowCount() ? row : 0;
        if (target < model_->rowCount()) {
            actions_->choose(model_->layer_at(target), false);
        }
    }
    // The session refuses what cannot be a layer with its words, as for the menu.
    return actions_->new_adjustment_layer(*dropped->process, *dropped->parameters);
}

bool LayersPanel::drop_mask(const ImageWindow& source, int row) {
    ImageSession* session = model_->session();
    if (session == nullptr || !mask_drop(source, row).possible) {
        return false;
    }
    // The actions report the step's outcome, as for the menu command.
    return session->set_mask_from_image(actions_, model_->layer_at(row), source.session().image(),
                                        source.session().name());
}

std::unique_ptr<QMenu> LayersPanel::context_menu(int row) {
    if (row >= 0 && row < model_->rowCount()) {
        const QModelIndex index = model_->index(row);
        const std::vector<LayerId> selected =
            session() != nullptr ? session()->selected_layers() : std::vector<LayerId>{};
        if (selected.size() > 1 && index.data(LayersModel::selected_role).toBool()) {
            // The menu is for all of them, and for this one where it is for one.
            show_message(QString(), false);
            actions_->select(selected, model_->layer_at(row));
        } else {
            choose_row(row, index.data(LayersModel::mask_selected_role).toBool());
        }
    }
    auto menu = std::make_unique<QMenu>(this);
    menu->setObjectName(QStringLiteral("layers_context_menu"));
    actions_->update_actions();
    actions_->fill_context_menu(menu.get());
    return menu;
}

void LayersPanel::show_context_menu(const QPoint& point) {
    const QModelIndex index = list_->indexAt(point);
    if (!index.isValid() || session() == nullptr) {
        return;
    }
    const std::unique_ptr<QMenu> menu = context_menu(index.row());
    menu->exec(list_->viewport()->mapToGlobal(point));
}

bool LayersPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_->viewport()) {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick: {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            // Only a press that gets to the list can start a drag.
            list_->forget_press();
            const QModelIndex index = list_->indexAt(mouse->position().toPoint());
            if (mouse->button() != Qt::LeftButton || !index.isValid()) {
                break;
            }
            const QPoint point = mouse->position().toPoint();
            if ((mouse->modifiers() & Qt::AltModifier) != 0) {
                // Alt+click on the line between two rows clips the upper layer to the lower one
                // or releases it; elsewhere it is a plain click.
                if (const int line = clip_line_at(point); line >= 0) {
                    if (event->type() == QEvent::MouseButtonPress) {
                        toggle_clipped(line);
                    }
                    return true;
                }
            }
            const RowParts parts =
                index_parts(index, list_->visualRect(index), list_->fontMetrics());
            if (parts.eye.adjusted(-4, -4, 4, 4).contains(point)) {
                // Every click on the eye toggles, also the second of a double-click.
                toggle_visible(index.row());
                return true;
            }
            if (!parts.disclosure.isNull() &&
                parts.disclosure.adjusted(-3, -6, 2, 6).contains(point)) {
                // So does every click on the chevron of a group.
                set_row_expanded(index.row(), !index.data(LayersModel::expanded_role).toBool());
                return true;
            }
            if ((mouse->modifiers() & Qt::ControlModifier) != 0) {
                // Every Ctrl+click selects the row too or takes it out, on its mask as well.
                toggle_selected(index.row());
                return true;
            }
            if ((mouse->modifiers() & Qt::ShiftModifier) != 0) {
                if (!parts.mask.isNull() && parts.mask.contains(point)) {
                    // Every Shift+click on a mask switches it off or on again.
                    toggle_mask(index.row());
                } else {
                    select_to(index.row());
                }
                return true;
            }
            if (event->type() == QEvent::MouseButtonDblClick) {
                open_row(index.row());
                return true;
            }
            choose_row(index.row(), !parts.mask.isNull() && parts.mask.contains(point));
            break;
        }
        case QEvent::MouseMove: {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            const QModelIndex index = list_->indexAt(mouse->position().toPoint());
            if (!index.isValid()) {
                describe(QString());
                break;
            }
            const RowParts parts =
                index_parts(index, list_->visualRect(index), list_->fontMetrics());
            const QPoint point = mouse->position().toPoint();
            if ((mouse->modifiers() & Qt::AltModifier) != 0 && clip_line_at(point) >= 0) {
                describe(tr("Alt+click: clips the layer above the line to the layer below it, so "
                            "that it acts only on that layer and shows only where it shows, or "
                            "releases it."));
            } else if (!parts.clip.isNull() && parts.clip.contains(point)) {
                describe(tr("Bent arrow: the layer is clipped to the layer below it and shows "
                            "only where that layer shows. Alt+click the line between them to "
                            "release it."));
            } else if (parts.eye.adjusted(-4, -4, 4, 4).contains(point)) {
                describe(tr("Eye: shows or hides the layer. Hidden layers take no part in the "
                            "image and in what is saved. Not a step of the history: undo and "
                            "redo leave it as it is."));
            } else if (!parts.disclosure.isNull() &&
                       parts.disclosure.adjusted(-3, -6, 2, 6).contains(point)) {
                describe(tr("Arrow: shows the layers in the group or folds them away. Only "
                            "the list changes, not the image."));
            } else if (!parts.mask.isNull() && parts.mask.contains(point)) {
                describe(index.data(LayersModel::mask_enabled_role).toBool()
                             ? tr("White shows the layer, black hides it and grey blends it. "
                                  "Click to edit the mask. Shift+click to disable its effect. "
                                  "Right-click to hide or show the overlay.")
                             : tr("The mask is disabled. Shift+click to enable it. Click to "
                                  "edit the mask. Right-click to hide or show the overlay."));
            } else {
                // The row's tooltip says it.
                describe(QString());
            }
            break;
        }
        case QEvent::Leave:
            describe(QString());
            break;
        default:
            break;
        }
    } else if (watched == list_ && event->type() == QEvent::KeyPress && !list_->editing()) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const int row = model_->active_row();
        switch (key->key()) {
        case Qt::Key_F2:
            rename_row(row);
            return true;
        case Qt::Key_Delete:
        case Qt::Key_Backspace:
            actions_->action(QStringLiteral("remove_layer"))->trigger();
            return true;
        case Qt::Key_Up:
            choose_row(row - 1);
            return true;
        case Qt::Key_Down:
            choose_row(row + 1);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            open_row(row);
            return true;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
