// SPDX-License-Identifier: GPL-3.0-or-later

#include "colour_ranges_panel.h"

#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "style.h"

#include <starbench/colour_ranges.h>
#include <starbench/image.h>

#include <QApplication>
#include <QButtonGroup>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>

namespace starbench::app {

namespace {

constexpr const char* changed_property = "range_changed";

/// The settings of a range that Reset Range sets back.
std::vector<std::string> range_settings(std::size_t range) {
    std::vector<std::string> names;
    for (const char* setting : {"hue_shift", "saturation", "lightness"}) {
        names.push_back(colour_range_parameter(range, setting));
    }
    if (range == free_colour_range) {
        names.insert(names.end(), {"free_start", "free_end", "free_softness"});
    } else {
        names.push_back(colour_range_parameter(range, "width"));
        names.push_back(colour_range_parameter(range, "softness"));
    }
    return names;
}

/// The middle of the free range, from Start to End round the circle.
double free_middle(const ParameterSet& parameters) {
    const double start = parameters.real("free_start");
    double end = parameters.real("free_end");
    if (end < start) {
        end += 360.0;
    }
    return std::fmod((start + end) / 2.0, 360.0);
}

/// The colour a hue gets with a change: turned, stronger or weaker towards the grey of its
/// brightness, brighter or darker; for the band of the changed hues.
QColor changed_colour(double hue, const ColourRangeChange& change) {
    const QColor turned = chroma_hue_colour(std::fmod(hue + change.hue_shift + 720.0, 360.0));
    // The band's colours have chroma 1 about a grey of 1/3: the chroma factor moves the channels
    // from that grey, the lightness factor scales them; shown within 0 to 1.
    const auto channel = [&](double value) {
        const double grey = 1.0 / 3.0;
        const double moved = grey + (value - grey) * change.chroma;
        return static_cast<float>(std::clamp(moved * change.lightness, 0.0, 1.0));
    };
    return QColor::fromRgbF(channel(turned.redF()), channel(turned.greenF()),
                            channel(turned.blueF()));
}

/// A button of a range: its colour as a swatch beside its name, underlined while its range
/// differs from its defaults.
class RangeButton : public QToolButton {
  public:
    using QToolButton::QToolButton;

  protected:
    void paintEvent(QPaintEvent* event) override {
        QToolButton::paintEvent(event);
        if (!property(changed_property).toBool()) {
            return;
        }
        // Under the text, as wide as it with its swatch, in the colour of the text.
        QPainter painter(this);
        const int width = fontMetrics().horizontalAdvance(text()) + iconSize().width() + 4;
        const double left = (this->width() - width) / 2.0;
        const double y = (height() + fontMetrics().height()) / 2.0 + 1.0;
        painter.setPen(QPen(isEnabled() ? text_colour() : disabled_text_colour(), 1.5));
        painter.drawLine(QPointF(left, y), QPointF(left + width, y));
    }
};

QIcon swatch(std::size_t range, int size) {
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(quiet_border_colour(), 1.0));
    if (range == free_colour_range) {
        // Every hue: the free range lies wherever it is put.
        QConicalGradient gradient(QPointF(size / 2.0, size / 2.0), 0.0);
        for (int i = 0; i <= 6; ++i) {
            gradient.setColorAt(i / 6.0, chroma_hue_colour(60.0 * i));
        }
        painter.setBrush(gradient);
    } else {
        painter.setBrush(chroma_hue_colour(colour_ranges()[range].centre));
    }
    painter.drawEllipse(QRectF(1.0, 1.0, size - 2.0, size - 2.0));
    return QIcon(pixmap);
}

} // namespace

// --- The strip ---------------------------------------------------------------------------------

ColourRangeStrip::ColourRangeStrip(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("colour_ranges_strip"));
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ColourRangeStrip::show_settings(const ParameterSet& parameters, std::size_t edited) {
    parameters_ = parameters;
    edited_ = std::min(edited, free_colour_range);
    update();
}

QRectF ColourRangeStrip::area() const {
    // A margin at the sides for the dots and the borders' lines at 0 and 360.
    const double side = fontMetrics().height() / 2.0;
    return {side, 1.0, std::max(1.0, width() - 2.0 * side), height() - 2.0};
}

std::optional<double> ColourRangeStrip::hue_at(QPointF point) const {
    const QRectF room = area();
    if (point.x() < room.left() || point.x() >= room.right()) {
        return std::nullopt;
    }
    return std::clamp((point.x() - room.left()) / room.width() * 360.0, 0.0, 359.999);
}

double ColourRangeStrip::x_of(double hue) const {
    const QRectF room = area();
    return room.left() + hue / 360.0 * room.width();
}

std::vector<std::pair<std::size_t, double>> ColourRangeStrip::marks() const {
    std::vector<std::pair<std::size_t, double>> marks;
    if (!parameters_) {
        return marks;
    }
    for (std::size_t range = 0; range < colour_range_count; ++range) {
        if (colour_range_changed(*parameters_, range)) {
            marks.emplace_back(range, range == free_colour_range ? free_middle(*parameters_)
                                                                 : colour_ranges()[range].centre);
        }
    }
    return marks;
}

QSize ColourRangeStrip::sizeHint() const {
    const int line = fontMetrics().height();
    return {line * 24, line * 4};
}

QSize ColourRangeStrip::minimumSizeHint() const {
    const int line = fontMetrics().height();
    return {line * 12, line * 4};
}

void ColourRangeStrip::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRectF room = area();
    const double line = fontMetrics().height();
    // From the top: the weight of the range edited (1.6 lines), the dots of the changed ranges
    // over the hues as they are (0.9 lines each band), and the changed hues.
    const QRectF weight_room(room.left(), room.top(), room.width(), line * 1.6);
    const double band = (room.height() - weight_room.height()) / 2.0;
    const QRectF before(room.left(), weight_room.bottom(), room.width(), band);
    const QRectF after(room.left(), before.bottom(), room.width(), band);
    painter.fillRect(weight_room, field_colour());
    if (!parameters_) {
        return;
    }
    const int columns = std::max(1, static_cast<int>(std::ceil(room.width())));
    QPainterPath weight;
    weight.moveTo(room.left(), weight_room.bottom());
    for (int i = 0; i <= columns; ++i) {
        const double x = room.left() + room.width() * i / columns;
        const double hue = std::min(359.999, 360.0 * i / columns);
        const auto weights = colour_range_weights(*parameters_, hue);
        weight.lineTo(x, weight_room.bottom() - weights[edited_] * (weight_room.height() - 2.0));
        if (i < columns) {
            const QRectF column(x, before.top(), room.width() / columns + 0.5, band);
            painter.fillRect(column, chroma_hue_colour(hue));
            painter.fillRect(column.translated(0.0, band),
                             changed_colour(hue, colour_range_change(*parameters_, hue)));
        }
    }
    weight.lineTo(room.right(), weight_room.bottom());
    weight.closeSubpath();
    painter.setRenderHint(QPainter::Antialiasing);
    QColor fill = accent_colour();
    fill.setAlphaF(0.35F);
    painter.fillPath(weight, fill);
    painter.setPen(QPen(accent_colour(), 1.5));
    painter.drawPath(weight);
    // The borders of the eight fixed ranges, where two neighbours take a hue half each.
    painter.setPen(QPen(secondary_text_colour(), 1.0));
    for (std::size_t range = 0; range < fixed_colour_range_count; ++range) {
        const double from = colour_ranges()[range].centre;
        const double to =
            range + 1 < fixed_colour_range_count ? colour_ranges()[range + 1].centre : 360.0;
        // The border is where the weight of the next range passes a half: found by halving.
        double low = from;
        double high = to;
        const std::size_t next = (range + 1) % fixed_colour_range_count;
        for (int step = 0; step < 30; ++step) {
            const double middle = (low + high) / 2.0;
            const auto weights = colour_range_weights(*parameters_, std::fmod(middle, 360.0));
            (weights[next] >= 0.5 ? high : low) = middle;
        }
        const double x = x_of(std::fmod((low + high) / 2.0, 360.0));
        painter.drawLine(QPointF(x, weight_room.bottom() - line * 0.5),
                         QPointF(x, weight_room.bottom()));
    }
    painter.setPen(QPen(quiet_border_colour(), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(weight_room.united(after));
    // The dots of the changed ranges, over the band of the hues as they are; the edited one
    // larger.
    for (const auto& [range, hue] : marks()) {
        const double radius = line * (range == edited_ ? 0.22 : 0.16);
        const QPointF centre(x_of(hue), weight_room.bottom() - line * 0.25);
        painter.setPen(QPen(field_colour(), 1.5));
        painter.setBrush(text_colour());
        painter.drawEllipse(centre, radius, radius);
    }
}

void ColourRangeStrip::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !parameters_) {
        QWidget::mousePressEvent(event);
        return;
    }
    if (const std::optional<double> hue = hue_at(event->position())) {
        emit range_clicked(colour_range_at(*parameters_, *hue));
    }
}

void ColourRangeStrip::mouseMoveEvent(QMouseEvent* event) {
    emit hue_hovered(hue_at(event->position()));
    QWidget::mouseMoveEvent(event);
}

void ColourRangeStrip::leaveEvent(QEvent* /*event*/) { emit hue_hovered(std::nullopt); }

// --- The pick on the image ---------------------------------------------------------------------

/// Over the target's view while picking: takes the left button's click (see the top of
/// colour_ranges_panel.h).
class ColourRangesOverlay final : public QWidget {
  public:
    ColourRangesOverlay(ColourRangesPanel& panel, ImageView& view)
        : QWidget(&view), panel_(panel), view_(view) {
        setObjectName(QStringLiteral("colour_ranges_overlay"));
        setAttribute(Qt::WA_NoSystemBackground);
        setAttribute(Qt::WA_TranslucentBackground);
        setMouseTracking(true);
        setGeometry(view.rect());
        set_picking(false);
        view.installEventFilter(this);
    }

    [[nodiscard]] ColourRangesPanel& panel() const noexcept { return panel_; }

    void set_picking(bool picking) {
        setAttribute(Qt::WA_TransparentForMouseEvents, !picking);
        if (picking) {
            setCursor(Qt::CrossCursor);
        } else {
            unsetCursor();
        }
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == &view_ && event->type() == QEvent::Resize) {
            setGeometry(view_.rect());
        }
        return false;
    }

    void paintEvent(QPaintEvent* /*event*/) override {}

    void mousePressEvent(QMouseEvent* event) override {
        picked_ = false;
        if (event->button() == Qt::LeftButton && panel_.picking()) {
            // A click on the image is the pick's, whether it found a hue or not.
            picked_ = true;
            panel_.pick_at(event->position());
            event->accept();
            return;
        }
        event->ignore();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (picked_ && event->button() == Qt::LeftButton) {
            picked_ = false;
            event->accept();
            return;
        }
        event->ignore();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        panel_.hover(true);
        event->setAccepted(picked_);
    }

    void leaveEvent(QEvent* /*event*/) override { panel_.hover(false); }

  private:
    ColourRangesPanel& panel_;
    ImageView& view_;
    bool picked_ = false;
};

// --- The panel ---------------------------------------------------------------------------------

ColourRangesPanel::ColourRangesPanel(ParameterForm& form, ProcessWindow& window)
    : QWidget(&window), form_(form), window_(window) {
    setObjectName(QStringLiteral("colour_ranges_panel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, form_layout::section_spacing - form_layout::row_spacing);
    layout->setSpacing(form_layout::row_spacing);

    strip_ = new ColourRangeStrip(this);
    layout->addWidget(strip_);

    // The ranges in two rows: the eight fixed ones in the order of the circle, then Free.
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(spacing::tight);
    grid->setVerticalSpacing(spacing::tight);
    auto* group = new QButtonGroup(this);
    group->setExclusive(true);
    const int icon = fontMetrics().height() * 3 / 4;
    for (std::size_t range = 0; range < colour_range_count; ++range) {
        auto* button = new RangeButton(this);
        button->setObjectName(QStringLiteral("colour_range_") +
                              to_qstring(colour_ranges()[range].identifier));
        button->setText(range_name(range));
        button->setIcon(swatch(range, icon));
        button->setIconSize(QSize(icon, icon));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setCheckable(true);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        group->addButton(button, static_cast<int>(range));
        grid->addWidget(button, static_cast<int>(range / 5), static_cast<int>(range % 5));
        buttons_.at(range) = button;
    }
    layout->addLayout(grid);
    connect(group, &QButtonGroup::idClicked, this,
            [this](int id) { set_edited(static_cast<std::size_t>(id)); });

    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    pick_ = new QPushButton(tr("Pick on Image"), this);
    pick_->setObjectName(QStringLiteral("colour_ranges_pick"));
    pick_->setCheckable(true);
    set_button_look(*pick_, ButtonLook::normal);
    reset_range_ = new QPushButton(tr("Reset Range"), this);
    reset_range_->setObjectName(QStringLiteral("colour_ranges_reset_range"));
    set_button_look(*reset_range_, ButtonLook::quiet);
    reset_all_ = new QPushButton(tr("Reset All Ranges"), this);
    reset_all_->setObjectName(QStringLiteral("colour_ranges_reset_all"));
    set_button_look(*reset_all_, ButtonLook::quiet);
    row->addWidget(pick_);
    row->addStretch(1);
    row->addWidget(reset_range_);
    row->addWidget(reset_all_);
    layout->addLayout(row);

    connect(pick_, &QPushButton::toggled, this, &ColourRangesPanel::set_picking);
    connect(reset_range_, &QPushButton::clicked, this, [this] { reset_ranges({edited_}); });
    connect(reset_all_, &QPushButton::clicked, this, [this] {
        std::vector<std::size_t> all;
        for (std::size_t range = 0; range < colour_range_count; ++range) {
            all.push_back(range);
        }
        reset_ranges(all);
    });
    connect(strip_, &ColourRangeStrip::range_clicked, this, &ColourRangesPanel::set_edited);
    connect(strip_, &ColourRangeStrip::hue_hovered, this, [this](std::optional<double> hue) {
        emit strip_hint_changed(hue ? hue_text(*hue) : QString());
    });
    connect(&form_, &ParameterForm::changed, this, &ColourRangesPanel::settings_changed);
    connect(&form_, &ParameterForm::parameters_set, this, &ColourRangesPanel::settings_set);

    escape_ = new QShortcut(QKeySequence(Qt::Key_Escape), &window_);
    escape_->setContext(Qt::WidgetWithChildrenShortcut);
    escape_->setEnabled(false);
    connect(escape_, &QShortcut::activated, this, [this] { set_picking(false); });

    // The range shown is the range edited: no row of its own.
    form_.hide_parameter(QStringLiteral("shown_range"));
    edited_ = free_colour_range;
    set_edited(0);
    settings_set();
    update_state();
}

ColourRangesPanel::~ColourRangesPanel() {
    set_watching_keys(false);
    if (filtered_ != nullptr) {
        filtered_->removeEventFilter(this);
    }
    delete overlay_.data();
}

ImageSession* ColourRangesPanel::session() const { return window_.target(); }

QString ColourRangesPanel::range_name(std::size_t range) const {
    // The title of the range's section, as the program's language has it.
    const QString identifier = to_qstring(colour_range_parameter(range, "hue_shift"));
    const QString group = form_.section_of_parameter(identifier);
    return group.isEmpty() ? to_qstring(colour_ranges()[range].label) : group;
}

bool ColourRangesPanel::marked(const QToolButton& button) {
    return button.property(changed_property).toBool();
}

void ColourRangesPanel::set_edited(std::size_t range) {
    range = std::min(range, free_colour_range);
    {
        const QSignalBlocker blocker(buttons_.at(range)->group());
        buttons_.at(range)->setChecked(true);
    }
    if (range == edited_) {
        return;
    }
    edited_ = range;
    for (std::size_t other = 0; other < colour_range_count; ++other) {
        const QString group =
            form_.section_of_parameter(to_qstring(colour_range_parameter(other, "hue_shift")));
        if (other == range && form_.section_folded(group)) {
            form_.fold_section(group, false);
        }
        form_.hide_section(group, other != range);
    }
    follow_shown_range();
    strip_->show_settings(form_.parameters(), edited_);
    emit window_.size_hint_changed();
}

void ColourRangesPanel::settings_changed() {
    // The user chose Result: Weight of a range: the range edited is shown. Settings set as a
    // whole bring their own range shown (settings_set).
    if (!setting_ && !form_.setting_all()) {
        follow_shown_range();
    }
    update_marks();
}

void ColourRangesPanel::settings_set() {
    if (setting_) {
        update_marks();
        return;
    }
    const ParameterSet parameters = form_.parameters();
    if (parameters.choice("result") == "weight") {
        const std::string shown = parameters.choice("shown_range");
        for (std::size_t range = 0; range < colour_range_count; ++range) {
            if (colour_ranges()[range].identifier == shown) {
                set_edited(range);
            }
        }
    }
    update_marks();
}

void ColourRangesPanel::follow_shown_range() {
    ParameterSet parameters = form_.parameters();
    const std::string edited(colour_ranges()[edited_].identifier);
    if (parameters.choice("result") != "weight" || parameters.choice("shown_range") == edited) {
        return;
    }
    parameters.set_from_text("shown_range", edited);
    setting_ = true;
    form_.set_parameters(parameters);
    setting_ = false;
}

void ColourRangesPanel::reset_ranges(const std::vector<std::size_t>& ranges) {
    ParameterSet parameters = form_.parameters();
    const ParameterSet defaults(parameters.declaration());
    for (const std::size_t range : ranges) {
        for (const std::string& name : range_settings(range)) {
            parameters.set(name, defaults.value(name));
        }
    }
    if (parameters != form_.parameters()) {
        setting_ = true;
        form_.set_parameters(parameters);
        setting_ = false;
    }
    update_marks();
}

void ColourRangesPanel::update_marks() {
    const ParameterSet parameters = form_.parameters();
    bool any = false;
    for (std::size_t range = 0; range < colour_range_count; ++range) {
        const bool changed = colour_range_changed(parameters, range);
        any = any || changed;
        QToolButton* button = buttons_.at(range);
        if (button->property(changed_property).toBool() != changed) {
            button->setProperty(changed_property, changed);
            button->update();
        }
    }
    reset_range_->setEnabled(colour_range_changed(parameters, edited_));
    reset_all_->setEnabled(any);
    strip_->show_settings(parameters, edited_);
}

void ColourRangesPanel::update_state() {
    pick_->setEnabled(session() != nullptr);
    if (picking_ && suspended()) {
        set_picking(false);
    }
    update_overlay();
    update_marks();
}

bool ColourRangesPanel::suspended() const {
    const ImageSession* target = session();
    return target != nullptr && target->preview_owner() != nullptr &&
           target->preview_owner() != &window_;
}

std::optional<double> ColourRangesPanel::hue_at_pixel(QPointF image_point) const {
    const ImageSession* target = session();
    if (target == nullptr || target->image() == nullptr) {
        return std::nullopt;
    }
    const Image& image = *target->image();
    if (image.channels() < 3 || image_point.x() < 0.0 || image_point.y() < 0.0) {
        return std::nullopt;
    }
    const auto x = static_cast<std::size_t>(image_point.x());
    const auto y = static_cast<std::size_t>(image_point.y());
    if (x >= image.width() || y >= image.height()) {
        return std::nullopt;
    }
    std::array<double, 3> sum{};
    int count = 0;
    for (std::size_t j = y > 0 ? y - 1 : 0; j <= std::min(y + 1, image.height() - 1); ++j) {
        for (std::size_t i = x > 0 ? x - 1 : 0; i <= std::min(x + 1, image.width() - 1); ++i) {
            std::array<double, 3> pixel{};
            bool finite = true;
            for (std::size_t c = 0; c < 3; ++c) {
                pixel[c] = static_cast<double>(image.at(i, j, c));
                finite = finite && std::isfinite(pixel[c]);
            }
            if (finite) {
                for (std::size_t c = 0; c < 3; ++c) {
                    sum[c] += pixel[c];
                }
                ++count;
            }
        }
    }
    if (count == 0) {
        return std::nullopt;
    }
    return colour_hue(sum[0] / count, sum[1] / count, sum[2] / count);
}

bool ColourRangesPanel::pick_at(QPointF widget_point) {
    const ImageView* view = pick_view();
    if (view == nullptr || session() == nullptr || suspended()) {
        return false;
    }
    const QPointF point = view->image_point_at(widget_point);
    const auto width = static_cast<double>(session()->document().width());
    const auto height = static_cast<double>(session()->document().height());
    if (point.x() < 0.0 || point.y() < 0.0 || point.x() >= width || point.y() >= height) {
        return false;
    }
    const std::optional<double> hue = hue_at_pixel(point);
    if (!hue) {
        emit hint_changed(tr("Pick on Image: the pixels there are grey or have no value, so they "
                             "have no hue; click on a coloured part. Esc stops picking."));
        return false;
    }
    ParameterSet parameters = form_.parameters();
    if (edited_ == free_colour_range) {
        // Centred on the hue, its length kept: the end follows from the rounded start, so that
        // both move alike across 0/360. The whole circle stays the whole circle (0 to 360),
        // since equal ends would be a single hue.
        const double start = parameters.real("free_start");
        double end = parameters.real("free_end");
        if (end < start) {
            end += 360.0;
        }
        const double length = end - start;
        const auto wrapped = [](double angle) {
            const double value = std::fmod(angle + 720.0, 360.0);
            return std::round(value * 10.0) / 10.0;
        };
        if (length >= 360.0) {
            parameters.set("free_start", 0.0);
            parameters.set("free_end", 360.0);
        } else {
            const double new_start = wrapped(*hue - length / 2.0);
            parameters.set("free_start", new_start);
            parameters.set("free_end", wrapped(new_start + length));
        }
        if (parameters != form_.parameters()) {
            form_.set_parameters(parameters);
        }
    } else {
        set_edited(colour_range_at(parameters, *hue));
    }
    set_picking(false);
    emit pick_message(
        tr("Picked the hue %1°: %2.").arg(QString::number(*hue, 'f', 0), range_name(edited_)));
    return true;
}

void ColourRangesPanel::set_picking(bool picking) {
    const bool refused = picking && suspended();
    if (picking && (pick_view() == nullptr || refused)) {
        picking = false;
    }
    if (picking) {
        // One window picks on an image at a time.
        for (QObject* child : pick_view()->children()) {
            if (auto* other = dynamic_cast<ColourRangesOverlay*>(child);
                other != nullptr && &other->panel() != this && other->panel().picking()) {
                other->panel().set_picking(false);
            }
        }
    }
    picking_ = picking;
    {
        const QSignalBlocker blocker(pick_);
        pick_->setChecked(picking);
    }
    escape_->setEnabled(picking);
    set_watching_keys(picking);
    if (overlay_ != nullptr) {
        overlay_->set_picking(picking_ && !space_);
    }
    emit hint_changed(picking ? pick_hint() : QString());
    if (refused) {
        emit pick_message(tr("Another window's preview is shown on the image, in its own "
                             "coordinates: Pick on Image waits until it ends."));
    }
}

void ColourRangesPanel::set_watching_keys(bool watching) {
    if (watching == watching_keys_) {
        return;
    }
    watching_keys_ = watching;
    space_ = false;
    if (watching) {
        qApp->installEventFilter(this);
    } else {
        qApp->removeEventFilter(this);
    }
}

QString ColourRangesPanel::pick_hint() const {
    return edited_ == free_colour_range
               ? tr("Pick on Image: click on a colour of the image to centre the free range on "
                    "its hue. Esc stops picking.")
               : tr("Pick on Image: click on a colour of the image to edit the range that takes "
                    "its hue. Esc stops picking.");
}

QString ColourRangesPanel::hue_text(double hue) const {
    const ParameterSet parameters = form_.parameters();
    const auto weights = colour_range_weights(parameters, hue);
    QStringList parts;
    for (std::size_t range = 0; range < colour_range_count; ++range) {
        if (weights[range] > 0.0) {
            parts << tr("%1 %2 %").arg(range_name(range),
                                       QString::number(std::round(weights[range] * 100.0), 'f', 0));
        }
    }
    return tr("Hue %1°: %2. A click edits the range that takes it most.")
        .arg(QString::number(hue, 'f', 0), parts.join(QStringLiteral(" · ")));
}

void ColourRangesPanel::hover(bool over) {
    if (picking_) {
        emit hint_changed(over ? pick_hint() : QString());
    }
}

ImageView* ColourRangesPanel::pick_view() const {
    return overlay_ != nullptr ? static_cast<ImageView*>(overlay_->parentWidget()) : nullptr;
}

void ColourRangesPanel::update_overlay() {
    ImageView* view = nullptr;
    if (ImageSession* target = session(); target != nullptr && isVisible()) {
        if (auto* image_window = qobject_cast<ImageWindow*>(target->parent())) {
            view = &image_window->view();
        }
    }
    if (overlay_ != nullptr && overlay_->parentWidget() != view) {
        delete overlay_.data();
    }
    if (filtered_ != nullptr && filtered_.data() != view) {
        filtered_->removeEventFilter(this);
        filtered_ = nullptr;
    }
    if (view != nullptr && overlay_ == nullptr) {
        overlay_ = new ColourRangesOverlay(*this, *view);
        overlay_->show();
    }
    if (view != nullptr && filtered_ == nullptr) {
        filtered_ = view;
        view->installEventFilter(this);
    }
    if (view == nullptr && picking_) {
        set_picking(false);
    }
    if (overlay_ != nullptr) {
        overlay_->set_picking(picking_ && !space_);
        overlay_->raise();
    }
}

void ColourRangesPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    update_overlay();
}

void ColourRangesPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    update_overlay();
}

bool ColourRangesPanel::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    // While picking, the keys of the whole program: Space held pans, wherever the focus is.
    if (watching_keys_ && (type == QEvent::KeyPress || type == QEvent::KeyRelease)) {
        if (const auto* key = static_cast<QKeyEvent*>(event); key->key() == Qt::Key_Space) {
            if (!key->isAutoRepeat() && space_ != (type == QEvent::KeyPress)) {
                space_ = type == QEvent::KeyPress;
                if (overlay_ != nullptr) {
                    overlay_->set_picking(picking_ && !space_);
                }
            }
            // Space does not press the button while it picks: it is the pan's.
            return watched == pick_;
        }
    }
    if (watching_keys_ && type == QEvent::ApplicationDeactivate) {
        space_ = false;
        if (overlay_ != nullptr) {
            overlay_->set_picking(picking_);
        }
        return false;
    }
    if (watched != filtered_.data() ||
        (type != QEvent::ShortcutOverride && type != QEvent::KeyPress)) {
        return QWidget::eventFilter(watched, event);
    }
    // Escape over the image is the picking's only while it picks.
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() != Qt::Key_Escape || !picking_) {
        return false;
    }
    if (type == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    set_picking(false);
    return true;
}

std::vector<std::pair<QWidget*, QString>> ColourRangesPanel::helped_parts() const {
    std::vector<std::pair<QWidget*, QString>> parts{
        {strip_, tr("The colour circle: at the top the weight of the range edited at each hue, "
                    "below it the hues as they are and as the settings change them. A dot marks "
                    "each range changed; a click edits the range that takes the hue clicked.")},
        {pick_, tr("Pick on Image: then a click on a colour in the target image edits the range "
                   "that takes its hue, or centres the free range on it. Esc or the button "
                   "again stop picking; Space held pans.")},
        {reset_range_, tr("Reset Range: sets the settings of the range edited back to their "
                          "defaults.")},
        {reset_all_, tr("Reset All Ranges: sets the settings of every range back to their "
                        "defaults; the protection and the result stay.")},
    };
    for (std::size_t range = 0; range < colour_range_count; ++range) {
        parts.emplace_back(
            buttons_.at(range),
            range == free_colour_range
                ? tr("%1: edit the free range, from Start to End anywhere on the circle, which "
                     "acts on top of the eight. Underlined where it is changed.")
                      .arg(range_name(range))
                : tr("%1: edit the settings of this range; the others keep theirs. Underlined "
                     "where it is changed.")
                      .arg(range_name(range)));
    }
    return parts;
}

} // namespace starbench::app
