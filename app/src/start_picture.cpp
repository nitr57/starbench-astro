// SPDX-License-Identifier: GPL-3.0-or-later

#include "start_picture.h"

#include "branding.h"
#include "file_io.h"
#include "panel_dock.h"
#include "style.h"

#include <starbench/version.h>

#include <QApplication>
#include <QEventLoop>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>
#include <QRgba64>
#include <QScreen>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace starbench::app {

namespace {

/// The start that runs, which report_start_step reaches.
StartRun* current_run = nullptr;

// The layout of the picture, in logical pixels of start_picture_size.
constexpr double lockup_height = 60.0;
constexpr double lockup_centre_y = 138.0;
constexpr double margin = 24.0;
/// The band at the bottom with the step and the licence line, kept free of stars.
constexpr double bottom_band = 64.0;
constexpr int version_pixels = 13;
constexpr int step_pixels = 12;
constexpr int licence_pixels = 11;

/// The greys of the picture: those of the dark theme in either theme, since the picture is a
/// picture of its own on the dark theme's workspace grey.
const ThemeTones& picture_greys() { return theme_tones(Theme::dark); }

// The field of stars: how many are tried, and the seed of the generator that places them, so
// that the picture is the same on every start and every system.
constexpr int star_tries = 520;
constexpr std::uint64_t star_seed = 0x5eed'0f'57a2'be0cULL;

/// A small generator of numbers, splitmix64 (S. Vigna, public domain,
/// https://prng.di.unimi.it/splitmix64.c), whose sequence is the same everywhere, unlike the
/// distributions of the standard library.
class Generator {
  public:
    explicit Generator(std::uint64_t seed) : state_(seed) {}
    /// A number in [0, 1).
    double next() {
        state_ += 0x9e3779b97f4a7c15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
        z ^= z >> 31U;
        return static_cast<double>(z >> 11U) / static_cast<double>(1ULL << 53U);
    }

  private:
    std::uint64_t state_;
};

QFont font_of_pixels(int pixels, QFont::Weight weight = QFont::Normal) {
    QFont font = QApplication::font();
    font.setPixelSize(pixels);
    font.setWeight(weight);
    return font;
}

QRectF lockup_area(QSizeF size) {
    return lockup_rect(QPointF(size.width() / 2.0, lockup_centre_y), lockup_height);
}

/// The stars: points of light with the brightness profile of a star, many faint and few bright,
/// gathered a little along a band across the picture, thinning out towards the bottom band and
/// kept clear of the lock-up.
void paint_stars(QPainter& painter, QSizeF size, const QColor& colour) {
    Generator generator(star_seed);
    const QRectF clear = lockup_area(size).adjusted(-28.0, -36.0, 28.0, 30.0);
    const double field_bottom = size.height() - bottom_band;
    painter.setPen(Qt::NoPen);
    for (int i = 0; i < star_tries; ++i) {
        const double x = generator.next() * size.width();
        const double y = generator.next() * size.height();
        // Brightness by a power law: most stars at the edge of seeing.
        const double brightness = std::pow(generator.next(), 5.0);
        const double keep = generator.next();
        if (y > field_bottom || clear.contains(x, y)) {
            continue;
        }
        // The band rises from the lower left to the upper right; off it the field is sparse,
        // and it thins out further down, so that the field fades before the text.
        const double off_band = (y - (size.height() * 0.78 - x * 0.42)) / (size.height() * 0.22);
        const double density =
            (0.30 + 0.70 * std::exp(-off_band * off_band)) * (1.0 - 0.55 * (y / field_bottom));
        if (keep > density) {
            continue;
        }
        const double radius = 0.8 + 2.6 * brightness;
        const double peak = 0.14 + 0.76 * brightness;
        QRadialGradient profile(QPointF(x, y), radius);
        QColor centre = colour;
        centre.setAlphaF(static_cast<float>(peak));
        QColor shoulder = colour;
        shoulder.setAlphaF(static_cast<float>(peak * 0.28));
        QColor edge = colour;
        edge.setAlphaF(0.0F);
        profile.setColorAt(0.0, centre);
        profile.setColorAt(0.35, shoulder);
        profile.setColorAt(1.0, edge);
        painter.setBrush(profile);
        painter.drawEllipse(QPointF(x, y), radius, radius);
    }
}

/// The surface with the glow behind the mark, drawn at 16 bits a channel and brought to 8 with
/// an ordered dither: the glow spans so few steps of brightness that, drawn at 8 bits, it shows
/// rings.
QImage glowing_surface(QSize pixels, qreal ratio, QPointF centre, double radius,
                       const QColor& colour) {
    QImage deep(pixels, QImage::Format_RGBA64);
    deep.setDevicePixelRatio(ratio);
    deep.fill(QColor(picture_greys().workspace));
    {
        QPainter painter(&deep);
        QRadialGradient glow(centre, radius);
        QColor tone = colour;
        tone.setAlphaF(0.11F);
        glow.setColorAt(0.0, tone);
        tone.setAlphaF(0.04F);
        glow.setColorAt(0.4, tone);
        tone.setAlphaF(0.0F);
        glow.setColorAt(1.0, tone);
        painter.fillRect(QRectF(QPointF(0, 0), QSizeF(pixels) / ratio), glow);
    }
    // A 4 by 4 Bayer matrix: thresholds evenly spread over a cell.
    static constexpr std::array<int, 16> bayer{0, 8,  2, 10, 12, 4, 14, 6,
                                               3, 11, 1, 9,  15, 7, 13, 5};
    QImage out(pixels, QImage::Format_RGB32);
    out.setDevicePixelRatio(ratio);
    for (int y = 0; y < pixels.height(); ++y) {
        const auto* in = reinterpret_cast<const QRgba64*>(deep.constScanLine(y));
        auto* row = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < pixels.width(); ++x) {
            const double threshold =
                (bayer[static_cast<std::size_t>((y % 4) * 4 + x % 4)] + 0.5) / 16.0;
            const auto channel = [threshold](quint16 value) {
                return std::min(255, static_cast<int>(value / 257.0 + threshold));
            };
            row[x] = qRgb(channel(in[x].red()), channel(in[x].green()), channel(in[x].blue()));
        }
    }
    return out;
}

} // namespace

StartPictureUse start_picture_use(bool setting, bool switched_off_by_environment, bool files_given,
                                  bool mcp, const QString& platform) {
    StartPictureUse use;
    use.shown = setting && !switched_off_by_environment &&
                platform != QStringLiteral("offscreen") && platform != QStringLiteral("minimal");
    use.least_time = use.shown && !files_given && !mcp;
    return use;
}

std::chrono::milliseconds start_picture_step_time_from_environment() {
    bool whole = false;
    const qlonglong value = qgetenv(start_picture_step_time_variable).trimmed().toLongLong(&whole);
    if (!whole || value <= 0) {
        return std::chrono::milliseconds{0};
    }
    return std::min(std::chrono::milliseconds{value}, start_picture_longest_step_time);
}

bool start_picture_switched_off_by_environment() {
    const QByteArray value = qgetenv(start_picture_variable);
    return !value.isEmpty() && value != "0";
}

QString start_picture_licence_line() {
    return QCoreApplication::translate("starbench::app::StartPicture",
                                       "Copyright 2026 the Starbench Astro authors · "
                                       "GPL-3.0-or-later");
}

QPixmap start_picture_artwork(QSize size, qreal ratio) {
    const QSize pixels(static_cast<int>(std::ceil(size.width() * ratio)),
                       static_cast<int>(std::ceil(size.height() * ratio)));
    const QSizeF area(size);
    const LockupColours colours = logo_colours();
    const QRectF lockup = lockup_area(area);
    // A soft glow of the logo's teal around the mark, wide and faint.
    QPixmap pixmap = QPixmap::fromImage(glowing_surface(
        pixels, ratio, QPointF(lockup.left() + lockup.height() * 0.62, lockup.center().y()),
        area.width() * 0.62, colours.profile));
    pixmap.setDevicePixelRatio(ratio);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    paint_stars(painter, area, colours.star);
    paint_lockup(painter, lockup, colours, MarkLight::glowing);

    // The version under the end of the lock-up.
    painter.setFont(font_of_pixels(version_pixels));
    painter.setPen(QColor(picture_greys().secondary_text));
    const QString version =
        QCoreApplication::translate("starbench::app::StartPicture", "Version %1")
            .arg(to_qstring(starbench::version()));
    const QFontMetricsF version_metrics(painter.font());
    painter.drawText(
        QRectF(lockup.left(), lockup.bottom() + 14.0, lockup.width(), version_metrics.height()),
        Qt::AlignRight | Qt::AlignVCenter, version);

    // The licence line at the bottom right.
    painter.setFont(font_of_pixels(licence_pixels));
    painter.setPen(QColor(picture_greys().muted_text));
    const QFontMetricsF licence_metrics(painter.font());
    painter.drawText(QRectF(margin, area.height() - margin - licence_metrics.height(),
                            area.width() - 2.0 * margin, licence_metrics.height()),
                     Qt::AlignRight | Qt::AlignVCenter, start_picture_licence_line());

    // The frame: one device pixel inside the edge, in the separator grey.
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(QPen(QColor(picture_greys().separator), 0.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(0.0, 0.0, area.width() - 1.0 / ratio, area.height() - 1.0 / ratio));
    return pixmap;
}

QScreen* start_screen(const QSettings& store) {
    const QByteArray geometry =
        store.value(QString::fromLatin1(PanelArrangement::geometry_key)).toByteArray();
    if (!geometry.isEmpty()) {
        // Where the main window will lie: the stored place, as the window will restore it.
        QWidget probe;
        if (probe.restoreGeometry(geometry)) {
            if (QScreen* screen = QGuiApplication::screenAt(probe.geometry().center())) {
                return screen;
            }
        }
    }
    return QGuiApplication::primaryScreen();
}

StartPicture::StartPicture(QScreen* screen) : QSplashScreen(screen) {
    setObjectName(QStringLiteral("start_picture"));
    const qreal ratio = screen != nullptr ? screen->devicePixelRatio() : devicePixelRatioF();
    setPixmap(start_picture_artwork(start_picture_size, ratio));
    if (screen != nullptr) {
        const QRect available = screen->availableGeometry();
        move(available.center() -
             QPoint(start_picture_size.width() / 2, start_picture_size.height() / 2));
    }
}

void StartPicture::show_step(const QString& step) {
    step_ = step;
    if (isVisible()) {
        repaint();
    }
    emit step_changed(step_);
}

void StartPicture::drawContents(QPainter* painter) {
    const QFont font = font_of_pixels(step_pixels);
    const QFontMetricsF metrics(font);
    // The step at the bottom left, leaving the licence line its room.
    const QFontMetricsF licence_metrics(font_of_pixels(licence_pixels));
    const double room =
        width() - 3.0 * margin - licence_metrics.horizontalAdvance(start_picture_licence_line());
    painter->setFont(font);
    painter->setPen(QColor(picture_greys().secondary_text));
    painter->drawText(QRectF(margin, height() - margin - metrics.height(), room, metrics.height()),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      metrics.elidedText(step_, Qt::ElideRight, room));
}

void StartPicture::mousePressEvent(QMouseEvent* event) {
    emit skipped();
    QSplashScreen::mousePressEvent(event);
}

void StartPicture::keyPressEvent(QKeyEvent* event) {
    emit skipped();
    event->accept();
}

void report_start_step(const QString& step) {
    if (current_run != nullptr) {
        current_run->step(step);
    }
}

StartRun::StartRun(StartPicture* picture, bool least_time, Clock clock, Wait wait)
    : picture_(picture), least_time_(least_time), clock_(std::move(clock)), wait_(std::move(wait)) {
    current_run = this;
    shown_at_ = clock_();
    if (picture_ != nullptr) {
        skip_ = QObject::connect(picture_, &StartPicture::skipped, picture_,
                                 [this] { skipped_ = true; });
        picture_->show();
        // Once, so that the picture is on the screen before the start goes on without the event
        // loop.
        QCoreApplication::processEvents();
    }
}

StartRun::~StartRun() {
    QObject::disconnect(skip_);
    if (current_run == this) {
        current_run = nullptr;
    }
}

void StartRun::set_step_time(std::chrono::milliseconds time) {
    step_time_ = std::max(time, std::chrono::milliseconds{0});
    // The picture as it appears, before its first step.
    hold();
}

void StartRun::hold() {
    if (picture_ != nullptr && step_time_.count() > 0 && !skipped_) {
        wait_(step_time_, *picture_);
    }
}

void StartRun::step(const QString& text) {
    if (picture_ != nullptr) {
        picture_->show_step(text);
        hold();
    }
}

void StartRun::before_show() {
    if (picture_ == nullptr || !least_time_ || skipped_) {
        return;
    }
    const auto shown_for =
        std::chrono::duration_cast<std::chrono::milliseconds>(clock_() - shown_at_);
    if (shown_for < start_picture_least_time) {
        waited_ = start_picture_least_time - shown_for;
        wait_(waited_, *picture_);
    }
}

void StartRun::done(QWidget& window) {
    if (current_run == this) {
        current_run = nullptr;
    }
    if (picture_ != nullptr) {
        picture_->finish(&window);
    }
}

void StartRun::wait_or_skip(std::chrono::milliseconds time, StartPicture& picture) {
    QEventLoop loop;
    QTimer::singleShot(time, &loop, &QEventLoop::quit);
    QObject::connect(&picture, &StartPicture::skipped, &loop, &QEventLoop::quit);
    loop.exec();
}

} // namespace starbench::app
