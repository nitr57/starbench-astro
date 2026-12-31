// SPDX-License-Identifier: GPL-3.0-or-later

#include "steady_text.h"

#include "style.h"
#include "text_popup.h"

#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QTextDocument>
#include <QTextLayout>
#include <QToolTip>

#include <algorithm>

namespace starbench::app {

namespace {

/// The width of the narrowest readable line, in average characters: what a steady text asks
/// for across, so that a long text never makes its window wider.
constexpr int least_characters = 16;

/// What the last line of a cut text keeps of the text beside "Show All", in average characters;
/// a shorter line is left to the text.
constexpr int least_beside_show_all = 8;

/// Lays out a text wrapped to a width as a steady text shows it: at words, and within a word
/// longer than a line; a line break in the text starts a new line. The lines lie a line spacing
/// apart.
void lay_out(QTextLayout& layout, double width, int line_spacing) {
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.beginLayout();
    int index = 0;
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        line.setPosition(QPointF(0.0, static_cast<double>(index) * line_spacing));
        ++index;
    }
    layout.endLayout();
}

/// The text with its line breaks as a text layout takes them.
QString for_layout(QString text) {
    text.replace(QLatin1Char('\n'), QChar::LineSeparator);
    return text;
}

/// What the last line shows of a text that needs more lines: all from its start, in one line.
QString rest_of(const QString& shown, const QTextLine& last) {
    QString rest = shown.mid(last.textStart());
    rest.replace(QChar::LineSeparator, QLatin1Char(' '));
    return rest.simplified();
}

QSize least_size(const QFontMetrics& metrics, int lines, int frame_width, int frame_height) {
    return {metrics.averageCharWidth() * least_characters + frame_width,
            std::max(1, lines) * metrics.lineSpacing() + frame_height};
}

} // namespace

int wrapped_line_count(const QString& text, const QFont& font, int width) {
    if (text.isEmpty()) {
        return 0;
    }
    QTextLayout layout(for_layout(text), font);
    lay_out(layout, std::max(1, width), QFontMetrics(font).lineSpacing());
    return layout.lineCount();
}

int TextReserve::height(const QFont& font, int width) const {
    int lines = std::max(1, least_lines);
    const int most = most_lines > 0 ? std::max(lines, most_lines) : 0;
    for (const QString& text : possible_texts) {
        lines = std::max(lines, wrapped_line_count(text, font, width));
        if (most > 0 && lines >= most) {
            lines = most;
            break;
        }
    }
    return lines * QFontMetrics(font).lineSpacing();
}

// --- SteadyText -----------------------------------------------------------------------------

SteadyText::SteadyText(QWidget* parent) : SteadyText(QString(), parent) {}

SteadyText::SteadyText(const QString& text, QWidget* parent) : QLabel(text, parent) {
    setWordWrap(true);
    // A message can name a file or quote a program: nothing in it is markup.
    setTextFormat(Qt::PlainText);
    setAlignment(Qt::AlignLeft | Qt::AlignTop);
    // As wide as the layout makes it, as high as it keeps: never higher, never lower.
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    // Told where the pointer is without tracking the mouse, for the hand over a cut text.
    setAttribute(Qt::WA_Hover);
}

void SteadyText::set_least_lines(int lines) {
    reserve_.least_lines = std::max(1, lines);
    remeasure();
}

void SteadyText::set_most_lines(int lines) {
    reserve_.most_lines = std::max(0, lines);
    remeasure();
}

void SteadyText::set_possible_texts(const QStringList& texts) {
    reserve_.possible_texts = texts;
    remeasure();
}

int SteadyText::symbol_room_width(const QFont& font) {
    const QFontMetrics metrics(font);
    return std::min(16, metrics.height()) + std::max(4, metrics.averageCharWidth());
}

void SteadyText::set_symbol(std::optional<Icon> symbol, const QColor& colour) {
    if (symbol == symbol_ && colour == symbol_colour_) {
        return;
    }
    symbol_ = symbol;
    symbol_colour_ = colour;
    apply_symbol_room();
    update();
}

void SteadyText::apply_symbol_room() {
    const int room = symbol_ ? symbol_room_width(font()) : 0;
    if (contentsMargins().left() != room) {
        setContentsMargins(room, 0, 0, 0);
    }
}

void SteadyText::paint_symbol(QPainter& painter) const {
    if (!symbol_ || text().isEmpty()) {
        return;
    }
    const QFontMetrics metrics = fontMetrics();
    const int side = std::min(16, metrics.height());
    const int left = frameWidth() + margin();
    const int top = contentsRect().top() + (metrics.lineSpacing() - side) / 2;
    const QColor ink = symbol_colour_.isValid()
                           ? symbol_colour_
                           : palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled,
                                             foregroundRole());
    draw_icon(painter, *symbol_, QRectF(left, top, side, side), ink);
}

int SteadyText::frame_height() const {
    const QMargins margins = contentsMargins();
    return 2 * (frameWidth() + margin()) + margins.top() + margins.bottom();
}

int SteadyText::frame_width() const {
    const QMargins margins = contentsMargins();
    return 2 * (frameWidth() + margin()) + margins.left() + margins.right();
}

int SteadyText::reserved_height(int width) const {
    return reserve_.height(font(), std::max(1, width - frame_width())) + frame_height();
}

QSize SteadyText::sizeHint() const {
    const QSize least =
        least_size(fontMetrics(), reserve_.least_lines, frame_width(), frame_height());
    return {least.width(), kept_ >= 0 ? kept_ : least.height()};
}

QSize SteadyText::minimumSizeHint() const { return sizeHint(); }

bool SteadyText::hasHeightForWidth() const { return true; }

int SteadyText::heightForWidth(int width) const { return reserved_height(width); }

QString SteadyText::plain_text() const {
    if (textFormat() == Qt::RichText ||
        (textFormat() == Qt::AutoText && Qt::mightBeRichText(text()))) {
        QTextDocument document;
        document.setHtml(text());
        return document.toPlainText();
    }
    return text();
}

void SteadyText::set_opens_whole(bool opens) {
    opens_whole_ = opens;
    update();
}

bool SteadyText::cut() const {
    const QRect area = contentsRect();
    if (text().isEmpty() || area.width() <= 0) {
        return false;
    }
    const QFontMetrics metrics = fontMetrics();
    const int spacing = std::max(1, metrics.lineSpacing());
    const int fit = std::max(1, area.height() / spacing);
    const QString shown = for_layout(plain_text());
    QTextLayout layout(shown, font());
    lay_out(layout, area.width(), spacing);
    // Short lines that the last line shows one after the other are all in sight.
    return layout.lineCount() > fit &&
           metrics.horizontalAdvance(rest_of(shown, layout.lineAt(fit - 1))) > area.width();
}

bool SteadyText::click_opens() const { return opens_whole_ && isEnabled() && cut(); }

QRect SteadyText::show_all_rect() const {
    if (!click_opens()) {
        return {};
    }
    const QRect area = contentsRect();
    const QFontMetrics metrics = fontMetrics();
    const int spacing = std::max(1, metrics.lineSpacing());
    const int width = metrics.horizontalAdvance(tr("Show All"));
    if (area.width() - width < metrics.averageCharWidth() * least_beside_show_all) {
        return {};
    }
    const int last = std::max(1, area.height() / spacing) - 1;
    return {area.right() + 1 - width, area.top() + last * spacing, width, spacing};
}

TextPopup* SteadyText::show_all() {
    return click_opens() ? TextPopup::open(plain_text(), *this) : nullptr;
}

bool SteadyText::label_draws() const {
    if (text().isEmpty()) {
        return true;
    }
    if (cut() || QLabel::heightForWidth(width()) > height()) {
        return false;
    }
    // QLabel wraps at words only: a word longer than the line (a path) would run out of sight.
    const QFontMetrics metrics = fontMetrics();
    const int room = contentsRect().width();
    const QStringList words =
        plain_text().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    return std::none_of(words.begin(), words.end(), [&](const QString& word) {
        return metrics.horizontalAdvance(word) > room;
    });
}

void SteadyText::remeasure() {
    if (kept_ < 0) {
        // Not laid out yet: the least lines are all it asks for until it has a width.
        updateGeometry();
        return;
    }
    const int height = reserved_height(width());
    if (height != kept_) {
        kept_ = height;
        updateGeometry();
        emit reserve_changed();
    }
}

void SteadyText::resizeEvent(QResizeEvent* event) {
    QLabel::resizeEvent(event);
    if (kept_ < 0) {
        kept_ = 0;
    }
    remeasure();
}

void SteadyText::changeEvent(QEvent* event) {
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        apply_symbol_room();
        remeasure();
    }
    if (event->type() == QEvent::EnabledChange) {
        pressed_ = false;
    }
}

bool SteadyText::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip && cut()) {
        // The whole text, where the place cuts it; a tooltip would take markup in it as such.
        const QString whole = plain_text();
        QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(),
                           Qt::mightBeRichText(whole) ? Qt::convertFromPlainText(whole) : whole,
                           this);
        return true;
    }
    if (event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverMove) {
        update_pointer();
    }
    if (event->type() == QEvent::Hide) {
        // No release comes for a button that went down before.
        pressed_ = false;
    }
    return QLabel::event(event);
}

void SteadyText::update_pointer() {
    const bool hand = click_opens();
    if (hand == hand_) {
        return;
    }
    hand_ = hand;
    if (hand) {
        owners_pointer_ =
            testAttribute(Qt::WA_SetCursor) ? std::optional<QCursor>(cursor()) : std::nullopt;
        setCursor(Qt::PointingHandCursor);
    } else if (owners_pointer_) {
        setCursor(*owners_pointer_);
    } else {
        unsetCursor();
    }
}

void SteadyText::mousePressEvent(QMouseEvent* event) {
    pressed_ = false;
    if (event->button() != Qt::LeftButton || !click_opens()) {
        QLabel::mousePressEvent(event);
        return;
    }
    // Not the label's, which would select in the text as it would lie without the cut. What lies
    // below still gets the press where the text is not selectable, as before: it brings the
    // window to the front.
    pressed_ = true;
    event->setAccepted((textInteractionFlags() & Qt::TextSelectableByMouse) != 0);
}

void SteadyText::mouseMoveEvent(QMouseEvent* event) {
    if (!pressed_) {
        QLabel::mouseMoveEvent(event);
    }
}

void SteadyText::mouseReleaseEvent(QMouseEvent* event) {
    if (!pressed_ || event->button() != Qt::LeftButton) {
        QLabel::mouseReleaseEvent(event);
        return;
    }
    pressed_ = false;
    if (rect().contains(event->position().toPoint())) {
        show_all();
    }
}

void SteadyText::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !click_opens()) {
        QLabel::mouseDoubleClickEvent(event);
    }
}

void SteadyText::paintEvent(QPaintEvent* event) {
    if (underMouse()) {
        // The text can change under a pointer that rests.
        update_pointer();
    }
    if (label_draws()) {
        QLabel::paintEvent(event);
        if (symbol_) {
            QPainter painter(this);
            paint_symbol(painter);
        }
        return;
    }
    // Wrapped also within long words, and cut with an ellipsis at the end of the last line that
    // fits, before "Show All".
    QPainter painter(this);
    painter.setPen(
        palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, foregroundRole()));
    const QRect area = contentsRect();
    const QFontMetrics metrics = fontMetrics();
    const int spacing = std::max(1, metrics.lineSpacing());
    const QString shown = for_layout(plain_text());
    QTextLayout layout(shown, font());
    lay_out(layout, area.width(), spacing);
    const int count = layout.lineCount();
    const int fit = std::max(1, area.height() / spacing);
    const int lines = std::min(count, fit);
    const QRect show_all = show_all_rect();
    const int last_width = show_all.isEmpty()
                               ? area.width()
                               : show_all.left() - metrics.averageCharWidth() - area.left();
    for (int i = 0; i < lines; ++i) {
        const QTextLine line = layout.lineAt(i);
        if (i == lines - 1 && lines < count) {
            painter.drawText(QRect(area.left(), area.top() + i * spacing, last_width, spacing),
                             static_cast<int>(Qt::AlignLeft | Qt::AlignTop) | Qt::TextSingleLine,
                             metrics.elidedText(rest_of(shown, line), Qt::ElideRight, last_width));
        } else {
            line.draw(&painter, QPointF(area.topLeft()));
        }
    }
    paint_symbol(painter);
    if (!show_all.isEmpty()) {
        QFont link = font();
        link.setUnderline(true);
        painter.setFont(link);
        painter.setPen(underMouse() ? accent_hover_colour() : accent_colour());
        painter.drawText(show_all,
                         static_cast<int>(Qt::AlignLeft | Qt::AlignTop) | Qt::TextSingleLine,
                         tr("Show All"));
    }
}

// --- SteadyTextPlace ------------------------------------------------------------------------

SteadyTextPlace::SteadyTextPlace(QWidget* parent) : QWidget(parent) {
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

SteadyText* SteadyTextPlace::add_text(const QString& name, const QColor& colour) {
    auto* text = new SteadyText(this);
    text->setObjectName(name);
    QPalette colours = text->palette();
    colours.setColor(QPalette::WindowText, colour);
    text->setPalette(colours);
    text->hide();
    text->installEventFilter(this);
    texts_.push_back(text);
    remeasure();
    place_texts();
    return text;
}

void SteadyTextPlace::set_least_lines(int lines) {
    reserve_.least_lines = std::max(1, lines);
    remeasure();
}

void SteadyTextPlace::set_possible_texts(const QStringList& texts) {
    reserve_.possible_texts = texts;
    remeasure();
}

int SteadyTextPlace::reserved_height(int width) const {
    TextReserve reserve = reserve_;
    reserve.least_lines = std::max(reserve.least_lines, static_cast<int>(texts_.size()));
    return reserve.height(font(), std::max(1, width));
}

QSize SteadyTextPlace::sizeHint() const {
    const QSize least = least_size(
        fontMetrics(), std::max(reserve_.least_lines, static_cast<int>(texts_.size())), 0, 0);
    return {least.width(), kept_ >= 0 ? kept_ : least.height()};
}

QSize SteadyTextPlace::minimumSizeHint() const { return sizeHint(); }

bool SteadyTextPlace::hasHeightForWidth() const { return true; }

int SteadyTextPlace::heightForWidth(int width) const { return reserved_height(width); }

void SteadyTextPlace::remeasure() {
    if (kept_ < 0) {
        updateGeometry();
        return;
    }
    const int height = reserved_height(width());
    if (height != kept_) {
        kept_ = height;
        updateGeometry();
        emit reserve_changed();
    }
}

void SteadyTextPlace::place_texts() {
    std::vector<SteadyText*> shown;
    for (SteadyText* text : texts_) {
        if (text->isHidden()) {
            // Ready for when it is shown alone.
            text->setGeometry(rect());
        } else {
            shown.push_back(text);
        }
    }
    const int spacing = std::max(1, fontMetrics().lineSpacing());
    const int total = std::max(1, height() / spacing);
    int used = 0;
    for (std::size_t i = 0; i < shown.size(); ++i) {
        SteadyText& text = *shown[i];
        const bool last = i + 1 == shown.size();
        // Every text after this one keeps at least a line.
        const int after = static_cast<int>(shown.size() - i - 1);
        const int room = std::max(1, total - used - after);
        // A text with a symbol has the width beside the symbol's room.
        const QMargins margins = text.contentsMargins();
        const int needed = std::max(
            1, wrapped_line_count(text.plain_text(), text.font(),
                                  std::max(1, width() - margins.left() - margins.right())));
        const int lines = last ? room : std::min(needed, room);
        const int top = used * spacing;
        text.setGeometry(0, top, width(),
                         last ? std::max(spacing, height() - top) : lines * spacing);
        used += lines;
    }
}

bool SteadyTextPlace::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::ShowToParent || event->type() == QEvent::HideToParent) {
        place_texts();
    }
    return QWidget::eventFilter(watched, event);
}

bool SteadyTextPlace::event(QEvent* event) {
    if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show ||
        event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        // A text changed (its label asks for a new layout), or the place is shown again.
        if (event->type() != QEvent::LayoutRequest && event->type() != QEvent::Show) {
            remeasure();
        }
        place_texts();
    }
    return QWidget::event(event);
}

void SteadyTextPlace::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (kept_ < 0) {
        kept_ = 0;
    }
    remeasure();
    place_texts();
}

} // namespace starbench::app
