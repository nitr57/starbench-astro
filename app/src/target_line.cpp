// SPDX-License-Identifier: GPL-3.0-or-later

#include "target_line.h"

#include "form_layout.h"
#include "icons.h"
#include "style.h"

#include <QComboBox>
#include <QFontMetrics>
#include <QPainter>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace starbench::app {

namespace {

/// The side of the target symbol, and the room between the symbol, the text and the note.
constexpr int symbol_side = 16;
constexpr int gap = 6;

/// Characters of the image's name for which the line asks room; a longer name is cut in its
/// middle where the window is not wider.
constexpr int asked_name_characters = 20;

/// The wording with the name in its place.
QString filled(const QString& wording, const QString& name) {
    QString text = wording;
    return text.replace(TargetLine::name_marker, name);
}

/// The wording with the name cut in its middle so that the text fits width in metrics; when even
/// an ellipsis for the name does not fit, the whole text is cut in its middle, so that its end
/// (the layer, "mask", "through the selection") stays.
QString fitted(const QString& wording, const QString& name, const QFontMetrics& metrics,
               int width) {
    const QString whole = filled(wording, name);
    if (metrics.horizontalAdvance(whole) <= width) {
        return whole;
    }
    const int rest = metrics.horizontalAdvance(filled(wording, QString()));
    const QString cut = metrics.elidedText(name, Qt::ElideMiddle, width - rest);
    if (!cut.isEmpty()) {
        const QString text = filled(wording, cut);
        if (metrics.horizontalAdvance(text) <= width) {
            return text;
        }
    }
    return metrics.elidedText(filled(wording, QString(QChar(0x2026))), Qt::ElideMiddle, width);
}

/// The wording before the chooser and after it, each without the space at the chooser.
std::pair<QString, QString> split_at_chooser(const QString& wording) {
    const qsizetype at = wording.indexOf(TargetLine::chooser_marker);
    if (at < 0) {
        return {wording, QString()};
    }
    return {wording.left(at).trimmed(), wording.mid(at + 1).trimmed()};
}

/// The width the line asks for the wording with a name of name_width and the note after it,
/// without the chooser.
int asked_width(const QString& wording, int name_width, const QString& note,
                const QFontMetrics& metrics) {
    const auto [before, after] = split_at_chooser(wording);
    int width = metrics.horizontalAdvance(filled(before, QString()));
    if (!after.isEmpty()) {
        width += gap + metrics.horizontalAdvance(after);
    }
    if (wording.contains(TargetLine::name_marker)) {
        width += name_width;
    }
    if (!note.isEmpty()) {
        width += gap + metrics.horizontalAdvance(note);
    }
    return width;
}

} // namespace

TargetLine::TargetLine(QWidget* parent)
    : QWidget(parent), wording_(QString(name_marker)), pin_(new QToolButton(this)),
      chooser_(new QComboBox(this)) {
    setObjectName(QStringLiteral("target_line"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    chooser_->setObjectName(QStringLiteral("target_chooser"));
    chooser_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    chooser_->hide();
    // Its text is part of the line's.
    connect(chooser_, &QComboBox::currentIndexChanged, this, [this] {
        place_chooser();
        update();
    });
}

void TargetLine::set_target(const QString& wording, const QString& name, const QString& note,
                            const QString& file) {
    wording_ = wording;
    name_ = name;
    note_ = note;
    chooser_->setVisible(shows_chooser());
    place_chooser();
    // The whole of what the line may show cut, and the file of the image.
    QString tip = text();
    if (!note_.isEmpty()) {
        tip += QStringLiteral(" (") + note_ + QLatin1Char(')');
    }
    if (!file.isEmpty()) {
        tip += QLatin1Char('\n') + file;
    }
    setToolTip(tip);
    setAccessibleName(tip);
    updateGeometry();
    update();
}

QString TargetLine::text() const {
    QString text = filled(wording_, name_);
    return text.replace(chooser_marker, chooser_->currentText());
}

bool TargetLine::shows_chooser() const { return wording_.contains(chooser_marker); }

QSize TargetLine::chooser_size() const {
    return chooser_->minimumSize().isEmpty() ? chooser_->sizeHint() : chooser_->minimumSize();
}

TargetLine::Parts TargetLine::parts(int room, const QFontMetrics& metrics) const {
    Parts parts;
    if (!shows_chooser()) {
        parts.before = fitted(wording_, name_, metrics, room);
        parts.end = metrics.horizontalAdvance(parts.before);
        return parts;
    }
    const auto [before, after] = split_at_chooser(wording_);
    const int chooser_width = chooser_size().width();
    const int after_width = after.isEmpty() ? 0 : gap + metrics.horizontalAdvance(after);
    // The chooser and the text after it stay whole; the text before gives way.
    parts.before =
        fitted(before, name_, metrics, std::max(0, room - gap - chooser_width - after_width));
    parts.chooser_left = metrics.horizontalAdvance(parts.before) + gap;
    parts.after = after;
    parts.after_left = parts.chooser_left + chooser_width + gap;
    parts.end = parts.chooser_left + chooser_width + after_width;
    return parts;
}

int TargetLine::pin_room() const {
    if (pin_->isHidden()) {
        return 0;
    }
    const QSize size = pin_->minimumSize().isEmpty() ? pin_->sizeHint() : pin_->minimumSize();
    return form_layout::column_spacing + size.width();
}

int TargetLine::text_room(int width) const { return width - symbol_side - gap - pin_room(); }

void TargetLine::set_least_asked(const QString& wording, const QString& note) {
    least_wording_ = wording;
    least_note_ = note;
    updateGeometry();
}

QSize TargetLine::sizeHint() const {
    const QFontMetrics metrics = fontMetrics();
    // A name counts with at most asked_name_characters average characters.
    const int longest_name = metrics.averageCharWidth() * asked_name_characters;
    const int name = std::min(metrics.horizontalAdvance(name_), longest_name);
    const int chooser = shows_chooser() ? gap + chooser_size().width() : 0;
    const int text = std::max(asked_width(wording_, name, note_, metrics) + chooser,
                              asked_width(least_wording_, longest_name, least_note_, metrics));
    return {symbol_side + gap + text + pin_room(), minimumSizeHint().height()};
}

QSize TargetLine::minimumSizeHint() const {
    const QFontMetrics metrics = fontMetrics();
    // The pin's own size, not its geometry: before a layout has placed it, that is a default
    // one, and the line would change its height when the pin is placed.
    const int pin_height =
        pin_->isHidden()
            ? 0
            : (pin_->minimumSize().isEmpty() ? pin_->sizeHint() : pin_->minimumSize()).height();
    // The chooser's height whether it shows or not, so that the line keeps its height.
    const auto [before, after] = split_at_chooser(wording_);
    int text = metrics.horizontalAdvance(filled(before, QString(QChar(0x2026))));
    if (shows_chooser()) {
        text += gap + chooser_size().width() +
                (after.isEmpty() ? 0 : gap + metrics.horizontalAdvance(after));
    }
    return {symbol_side + gap + text + pin_room(),
            std::max({metrics.height(), symbol_side, pin_height, chooser_size().height()})};
}

void TargetLine::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QFontMetrics metrics = fontMetrics();
    const int room = text_room(width());
    draw_icon(painter, Icon::target,
              QRectF(0.0, (height() - symbol_side) / 2.0, symbol_side, symbol_side),
              icon_ink(palette(), isEnabled() ? QIcon::Normal : QIcon::Disabled, QIcon::Off));
    const Parts shown = parts(room, metrics);
    const int left = symbol_side + gap;
    const int flags = Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine;
    painter.setPen(
        palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::WindowText));
    painter.drawText(QRect(left, 0, room, height()), flags, shown.before);
    if (!shown.after.isEmpty()) {
        painter.drawText(QRect(left + shown.after_left, 0, room - shown.after_left, height()),
                         flags, shown.after);
    }
    if (note_.isEmpty()) {
        return;
    }
    // The note gives way first: in what the text leaves, cut at its end.
    const int note_left = shown.end + gap;
    const QString note = metrics.elidedText(note_, Qt::ElideRight, room - note_left);
    if (!note.isEmpty()) {
        painter.setPen(muted_text_colour());
        painter.drawText(QRect(left + note_left, 0, room - note_left, height()), flags, note);
    }
}

void TargetLine::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    place_pin();
    place_chooser();
}

void TargetLine::place_chooser() {
    if (!shows_chooser()) {
        return;
    }
    const QSize size = chooser_size();
    const Parts shown = parts(text_room(width()), fontMetrics());
    chooser_->setGeometry(symbol_side + gap + shown.chooser_left, (height() - size.height()) / 2,
                          size.width(), size.height());
}

void TargetLine::place_pin() {
    // At its own size, which the line does not take from a layout.
    const QSize size = pin_->minimumSize().isEmpty() ? pin_->sizeHint() : pin_->minimumSize();
    pin_->setGeometry(width() - size.width(), (height() - size.height()) / 2, size.width(),
                      size.height());
}

} // namespace starbench::app
