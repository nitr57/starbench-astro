// SPDX-License-Identifier: GPL-3.0-or-later

#include "section_title.h"

#include "style.h"

#include <QApplication>
#include <QCursor>
#include <QEasingCurve>
#include <QEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QStyleOptionFocusRect>

#include <algorithm>
#include <cmath>
#include <vector>

namespace starbench::app {

namespace {

using Measures = SectionTitleMeasures;

FoldTransitions transitions_in_use = FoldTransitions::system;

/// The transitions there are, which finish_all ends.
std::vector<FoldTransition*>& transitions() {
    static std::vector<FoldTransition*> list;
    return list;
}

/// Whether the widget has the keyboard focus and the user moves it with the keyboard.
bool keyboard_focus(const QWidget& widget) {
    return widget.hasFocus() && widget.window() != nullptr &&
           widget.window()->testAttribute(Qt::WA_KeyboardFocusChange);
}

} // namespace

QFont small_text_font(const QFont& font) {
    QFont small = font;
    if (font.pixelSize() > 0) {
        small.setPixelSize(std::max(1, font.pixelSize() - 1));
    } else if (font.pointSizeF() > 0.0) {
        small.setPointSizeF(font.pointSizeF() * 11.0 / 12.0);
    }
    return small;
}

QFont section_title_font(const QFont& font) {
    QFont title = small_text_font(font);
    title.setWeight(title_weight);
    title.setLetterSpacing(QFont::AbsoluteSpacing, 0.2);
    return title;
}

int section_title_height(const QFont& font) {
    return std::max(Measures::band_height,
                    QFontMetrics(section_title_font(font)).height() + Measures::band_padding);
}

void draw_section_chevron(QPainter& painter, QPointF middle, bool open, const QColor& ink) {
    const double half = Measures::chevron_width / 2.0;
    QPainterPath path;
    if (open) {
        path.moveTo(middle.x() - half, middle.y() - half / 2.0);
        path.lineTo(middle.x(), middle.y() + half / 2.0);
        path.lineTo(middle.x() + half, middle.y() - half / 2.0);
    } else {
        path.moveTo(middle.x() - half / 2.0, middle.y() - half);
        path.lineTo(middle.x() + half / 2.0, middle.y());
        path.lineTo(middle.x() - half / 2.0, middle.y() + half);
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(ink, Measures::chevron_line, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    painter.restore();
}

void draw_section_title(QPainter& painter, const QRect& band, const QFont& font,
                        const QString& title, std::optional<bool> open, const QColor& ink,
                        const QColor& chevron_ink, const QString& count) {
    painter.save();
    const int middle = band.top() + band.height() / 2;
    int left = band.left();
    if (open) {
        draw_section_chevron(painter, QPointF(band.left() + Measures::chevron_centre, middle),
                             *open, chevron_ink);
        left += Measures::title_left;
    }
    int right = band.right() + 1;
    if (!count.isEmpty()) {
        right -= Measures::right_margin;
        const QFont count_font = small_text_font(font);
        const int width = QFontMetrics(count_font).horizontalAdvance(count);
        painter.setFont(count_font);
        painter.setPen(muted_text_colour());
        painter.drawText(QRect(right - width, band.top(), width, band.height()),
                         Qt::AlignRight | Qt::AlignVCenter, count);
        right -= width + Measures::count_gap;
    }
    const QFont title_font = section_title_font(font);
    const int width = std::max(0, right - left);
    painter.setFont(title_font);
    painter.setPen(ink);
    painter.drawText(QRect(left, band.top(), width, band.height()),
                     Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                     QFontMetrics(title_font).elidedText(title, Qt::ElideRight, width));
    painter.restore();
}

bool fold_transitions_enabled() {
    switch (transitions_in_use) {
    case FoldTransitions::on:
        return true;
    case FoldTransitions::off:
        return false;
    case FoldTransitions::system:
        break;
    }
    return QApplication::isEffectEnabled(Qt::UI_General);
}

void set_fold_transitions(FoldTransitions transitions) {
    transitions_in_use = transitions;
    if (!fold_transitions_enabled()) {
        FoldTransition::finish_all();
    }
}

// --- SectionTitle -------------------------------------------------------------------------------

namespace {

/// The air a section title of a process window keeps above its band, besides the room between
/// the rows of the form: together the air of every section title.
constexpr int form_title_air = 4;

} // namespace

SectionTitle::SectionTitle(const QString& title, QWidget* parent) : QAbstractButton(parent) {
    setText(title);
    setAccessibleName(title);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void SectionTitle::set_open(bool open) {
    if (open != open_) {
        open_ = open;
        update();
    }
}

void SectionTitle::set_summary(const QString& summary) {
    if (summary != summary_) {
        summary_ = summary;
        update();
    }
}

QRect SectionTitle::band() const { return {0, form_title_air, width(), height() - form_title_air}; }

QSize SectionTitle::sizeHint() const {
    const int width = Measures::title_left +
                      QFontMetrics(section_title_font(font())).horizontalAdvance(text()) +
                      Measures::right_margin;
    return {width, form_title_air + section_title_height(font())};
}

QSize SectionTitle::minimumSizeHint() const { return sizeHint(); }

bool SectionTitle::hitButton(const QPoint& position) const {
    const QRect band = this->band();
    const int right = Measures::title_left +
                      QFontMetrics(section_title_font(font())).horizontalAdvance(text()) +
                      Measures::count_gap;
    return band.contains(position) && position.x() < std::min(right, band.right() + 1);
}

void SectionTitle::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QRect band = this->band();
    painter.fillRect(band, bar_colour());
    // Lit where a click folds, as a panel's header is.
    const bool over = isDown() || (underMouse() && hitButton(mapFromGlobal(QCursor::pos())));
    // The summary of a folded section takes the room the title leaves.
    QString summary;
    if (!open_ && !summary_.isEmpty()) {
        const int room = band.width() - Measures::title_left -
                         QFontMetrics(section_title_font(font())).horizontalAdvance(text()) -
                         Measures::count_gap - Measures::right_margin;
        summary = QFontMetrics(small_text_font(font()))
                      .elidedText(summary_, Qt::ElideRight, std::max(0, room));
    }
    draw_section_title(painter, band, font(), text(), open_,
                       over ? text_colour() : secondary_text_colour(),
                       over ? text_colour() : muted_text_colour(), summary);
    if (keyboard_focus(*this)) {
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(focus_colour(), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(band).adjusted(0.5, 0.5, -0.5, -0.5));
    }
}

void SectionTitle::keyPressEvent(QKeyEvent* event) {
    // Enter folds as well as Space: the title is no button that starts something.
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        event->modifiers() == Qt::NoModifier) {
        if (!event->isAutoRepeat()) {
            click();
        }
        event->accept();
        return;
    }
    QAbstractButton::keyPressEvent(event);
}

bool SectionTitle::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::HoverEnter:
    case QEvent::HoverMove:
    case QEvent::HoverLeave:
        update();
        break;
    default:
        break;
    }
    return QAbstractButton::event(event);
}

// --- FoldTransition -----------------------------------------------------------------------------

/// The cover over the area while a transition runs: the picture of the area with the rows that
/// fold at their height of the moment and what lies below them after their end.
class FoldTransition::Cover final : public QWidget {
  public:
    explicit Cover(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setFocusPolicy(Qt::NoFocus);
        hide();
    }

    QPixmap picture;
    QColor background;
    int top = 0;
    int height = 0;
    /// How much of the rows shows now, from 0 to height.
    double shown = 0.0;

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.fillRect(rect(), background);
        if (picture.isNull()) {
            return;
        }
        const double ratio = picture.devicePixelRatio();
        const double width = picture.width() / ratio;
        const double whole = picture.height() / ratio;
        const double cut = std::round(top + shown);
        // Above the rows and the part of them that shows, where they are.
        painter.drawPixmap(QRectF(0.0, 0.0, width, cut), picture,
                           QRectF(0.0, 0.0, width * ratio, cut * ratio));
        // What lies below them, after the part that shows.
        const double rest = whole - (top + height);
        if (rest > 0.0) {
            painter.drawPixmap(QRectF(0.0, cut, width, rest), picture,
                               QRectF(0.0, (top + height) * ratio, width * ratio, rest * ratio));
        }
    }
};

FoldTransition::FoldTransition(QWidget& area, QObject* parent) : QObject(parent), area_(&area) {
    animation_.setDuration(fold_transition_ms);
    animation_.setEasingCurve(QEasingCurve::OutCubic);
    animation_.setStartValue(0.0);
    animation_.setEndValue(1.0);
    connect(&animation_, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& value) { step(value.toDouble()); });
    connect(&animation_, &QVariantAnimation::finished, this, &FoldTransition::finish);
    area.installEventFilter(this);
    transitions().push_back(this);
}

FoldTransition::~FoldTransition() {
    std::erase(transitions(), this);
    animation_.stop();
    if (area_ != nullptr) {
        area_->removeEventFilter(this);
    }
}

void FoldTransition::prepare(int top) {
    finish();
    if (!fold_transitions_enabled() || area_ == nullptr || !area_->isVisible() ||
        area_->parentWidget() == nullptr) {
        return;
    }
    before_ = area_->grab();
    top_ = top;
}

void FoldTransition::start(int height, bool opening) {
    if (before_.isNull() || !top_ || height <= 0 || area_ == nullptr ||
        !fold_transitions_enabled()) {
        before_ = QPixmap();
        top_.reset();
        return;
    }
    if (cover_ == nullptr) {
        cover_ = new Cover(area_->parentWidget());
        cover_->setObjectName(QStringLiteral("fold_transition"));
    }
    Cover* cover = this->cover();
    // What shows behind the area: its own fill, or that of the first widget around it that
    // fills its background (a form's rows lie on their window's background).
    for (const QWidget* widget = area_; widget != nullptr; widget = widget->parentWidget()) {
        if (widget->autoFillBackground() || widget->isWindow()) {
            cover->background = widget->palette().color(widget->backgroundRole());
            break;
        }
    }
    cover->picture = std::move(before_);
    before_ = QPixmap();
    cover->top = *top_;
    top_.reset();
    opening_ = opening;
    rows_ = height;
    ended_ = false;
    cover->height = opening ? 0 : height;
    cover->shown = opening ? 0.0 : height;
    place_cover();
    cover->show();
    cover->raise();
    animation_.start();
}

FoldTransition::Cover* FoldTransition::cover() const { return static_cast<Cover*>(cover_.data()); }

void FoldTransition::step(double progress) {
    Cover* cover = this->cover();
    if (cover == nullptr || !cover->isVisible()) {
        return;
    }
    if (opening_ && !ended_ && animation_.currentTime() > 0) {
        // The area shows its end state by now (a window has taken its new height): the picture
        // of the opened rows.
        ended_ = true;
        if (area_ != nullptr) {
            place_cover();
            cover->picture = area_->grab();
        }
    }
    if (opening_ && !ended_) {
        // The picture from before, which the first moment of the opening shows anyway.
        cover->height = 0;
        cover->shown = 0.0;
    } else {
        cover->height = rows_;
        cover->shown = (opening_ ? progress : 1.0 - progress) * rows_;
    }
    cover->update();
}

bool FoldTransition::running() const { return cover_ != nullptr && cover_->isVisible(); }

void FoldTransition::finish() {
    animation_.stop();
    before_ = QPixmap();
    top_.reset();
    if (Cover* cover = this->cover()) {
        cover->hide();
        cover->picture = QPixmap();
    }
}

void FoldTransition::finish_all() {
    for (FoldTransition* transition : std::vector(transitions())) {
        transition->finish();
    }
}

void FoldTransition::place_cover() {
    if (cover_ != nullptr && area_ != nullptr) {
        cover_->setGeometry(area_->geometry());
    }
}

bool FoldTransition::eventFilter(QObject* watched, QEvent* event) {
    if (watched == area_ && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        place_cover();
    } else if (watched == area_ && event->type() == QEvent::Hide) {
        finish();
    }
    return QObject::eventFilter(watched, event);
}

} // namespace starbench::app
