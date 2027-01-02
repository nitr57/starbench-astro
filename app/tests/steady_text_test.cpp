// SPDX-License-Identifier: GPL-3.0-or-later

// Texts that change without moving anything (steady_text.h): the size hints of a steady text and
// of a place of several, measured again with the width and the font, the cut with its tooltip,
// in both themes; and a walk through every window of the program in which the explanations,
// problems, messages and states change while nothing else moves.

#include "app_test_support.h"
#include "calibration_window.h"
#include "catalogue_download.h"
#include "channel_dialog.h"
#include "channel_split_window.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "help_tip.h"
#include "integration_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "pipeline_window.h"
#include "plate_solve.h"
#include "plate_solve_window.h"
#include "process_catalogue.h"
#include "process_window.h"
#include "settings_dialog.h"
#include "small_widgets.h"
#include "steady_text.h"
#include "style.h"
#include "test_support.h"
#include "text_popup.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QCursor>
#include <QDialog>
#include <QEnterEvent>
#include <QHelpEvent>
#include <QHoverEvent>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTest>
#include <QTextDocumentFragment>
#include <QThreadPool>
#include <QTimer>
#include <QToolTip>
#include <QTranslator>
#include <QVBoxLayout>

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using starbench::app::FloatingProcessWindow;
using starbench::app::HelpTip;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::SteadyText;
using starbench::app::SteadyTextPlace;
using starbench::app::TextPopup;
using starbench::app::Theme;
using starbench::app::test::ScreenRoom;
using starbench::app::test::TestSettings;

namespace {

/// Lets layouts, queued resizes and the windows' own queued work happen.
void settle() {
    for (int i = 0; i < 4; ++i) {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        QApplication::processEvents();
    }
}

/// A text far longer than any place keeps.
QString overlong_text() {
    return QStringLiteral("A text far longer than the place it is shown in, ").repeated(30) +
           QStringLiteral("/a/path/without/spaces/").repeated(10);
}

/// A steady text in a window of its own, the width its layout gives it.
struct Holder {
    explicit Holder(int width) {
        auto* layout = new QVBoxLayout(&window);
        text = new SteadyText(&window);
        layout->addWidget(text);
        layout->addStretch(1);
        window.resize(width, 300);
        window.show();
        settle();
    }

    QWidget window;
    SteadyText* text = nullptr;
};

/// The tooltip a widget shows where the pointer rests on it, or nothing.
QString tooltip_of(QWidget& widget) {
    QToolTip::hideText();
    const QPoint at = widget.rect().center();
    QHelpEvent help(QEvent::ToolTip, at, widget.mapToGlobal(at));
    QApplication::sendEvent(&widget, &help);
    return QToolTip::isVisible() ? QToolTip::text() : QString();
}

/// Whether the image holds a pixel of another colour than its corner: something was drawn.
bool drawn(const QImage& image) {
    const QRgb background = image.pixel(0, image.height() - 1);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixel(x, y) != background) {
                return true;
            }
        }
    }
    return false;
}

/// Sets the theme while it lives, and the one before afterwards.
struct ThemeWhile {
    explicit ThemeWhile(Theme theme) : before(starbench::app::theme()) {
        starbench::app::set_theme(theme);
    }
    ~ThemeWhile() { starbench::app::set_theme(before); }
    ThemeWhile(const ThemeWhile&) = delete;
    ThemeWhile& operator=(const ThemeWhile&) = delete;
    ThemeWhile(ThemeWhile&&) = delete;
    ThemeWhile& operator=(ThemeWhile&&) = delete;

    Theme before;
};

// --- Geometry of whole windows ------------------------------------------------------------

/// Where the window lies and where its parts lie in it: every part shown, except the texts of
/// steady places, which the place itself lays out within its fixed room.
struct Layout {
    QRect window;
    std::map<const QWidget*, QRect> parts;
};

bool in_place(const QWidget* widget) {
    for (const QWidget* up = widget->parentWidget(); up != nullptr; up = up->parentWidget()) {
        if (qobject_cast<const SteadyTextPlace*>(up) != nullptr) {
            return true;
        }
    }
    return false;
}

Layout layout_of(QWidget& top) {
    Layout layout;
    layout.window = top.geometry();
    for (const QWidget* part : top.findChildren<QWidget*>()) {
        if (part->isVisible() && !part->isWindow() && !in_place(part)) {
            layout.parts[part] = QRect(part->mapTo(&top, QPoint(0, 0)), part->size());
        }
    }
    return layout;
}

std::string name_of(const QWidget* widget) {
    return std::string(widget->metaObject()->className()) + " '" +
           widget->objectName().toStdString() + "'";
}

std::string rect_text(const QRect& rect) { return Catch::StringMaker<QRect>::convert(rect); }

/// What moved between two layouts; empty when nothing did.
std::string moved(const Layout& before, const Layout& after) {
    std::string said;
    if (before.window != after.window) {
        said += "the window " + rect_text(before.window) + " -> " + rect_text(after.window) + "; ";
    }
    for (const auto& [part, place] : before.parts) {
        const auto found = after.parts.find(part);
        if (found == after.parts.end()) {
            said += name_of(part) + " hidden; ";
        } else if (found->second != place) {
            said +=
                name_of(part) + " " + rect_text(place) + " -> " + rect_text(found->second) + "; ";
        }
    }
    for (const auto& [part, place] : after.parts) {
        if (!before.parts.contains(part)) {
            said += name_of(part) + " shown; ";
        }
    }
    return said;
}

/// Whether the same parts are shown: else rows were shown or hidden, which may move the others.
bool same_parts(const Layout& before, const Layout& after) {
    if (before.parts.size() != after.parts.size()) {
        return false;
    }
    for (const auto& [part, place] : before.parts) {
        if (!after.parts.contains(part)) {
            return false;
        }
    }
    return true;
}

/// Answers every message box and chooser of files a step may open, so that nothing waits (the
/// test program's hook answers requests for files before a chooser opens).
struct DialogCloser {
    DialogCloser() {
        timer.setInterval(50);
        QObject::connect(&timer, &QTimer::timeout, [] {
            for (QWidget* widget : QApplication::topLevelWidgets()) {
                if (widget->isVisible() &&
                    (qobject_cast<QMessageBox*>(widget) != nullptr ||
                     qobject_cast<starbench::app::file_dialogs::FileChooserDialog*>(widget) !=
                         nullptr)) {
                    static_cast<QDialog*>(widget)->reject();
                }
            }
        });
        timer.start();
    }
    QTimer timer;
};

void enter(QWidget& widget) {
    QEnterEvent event(QPointF(1.0, 1.0), QPointF(1.0, 1.0),
                      QPointF(widget.mapToGlobal(QPoint(1, 1))));
    QApplication::sendEvent(&widget, &event);
}

void leave(QWidget& widget) {
    QEvent event(QEvent::Leave);
    QApplication::sendEvent(&widget, &event);
}

/// The pointer over every part that explains itself, and the keyboard on it: nothing moves.
void hover_everything(QWidget& top, QWidget& contents) {
    const Layout before = layout_of(top);
    for (QWidget* part : contents.findChildren<QWidget*>()) {
        if (!part->isVisible() || !part->property("starbench_help").isValid()) {
            continue;
        }
        INFO("part " << name_of(part));
        const auto unmoved = [&] {
            settle();
            const std::string said = moved(before, layout_of(top));
            CAPTURE(said);
            CHECK(said.empty());
        };
        enter(*part);
        unmoved();
        leave(*part);
        unmoved();
        if (part->focusPolicy() != Qt::NoFocus) {
            part->setFocus(Qt::TabFocusReason);
            unmoved();
        }
    }
}

/// Every steady text of the window shown empty, short, as its longest known text and far
/// longer: nothing but the text changes, and a known text is never cut. The texts get theirs
/// back.
void cycle_texts(QWidget& top, QWidget& contents) {
    for (SteadyText* text : contents.findChildren<SteadyText*>()) {
        auto* place = qobject_cast<SteadyTextPlace*>(text->parentWidget());
        if (place == nullptr ? !text->isVisible() : !place->isVisible()) {
            continue;
        }
        INFO("text " << name_of(text));
        const QString was = text->text();
        const bool was_hidden = text->isHidden();
        const Layout before = layout_of(top);
        QStringList texts{QString(), QStringLiteral("Short."), overlong_text()};
        texts << text->possible_texts();
        for (const QString& shown : texts) {
            text->setText(shown);
            if (place != nullptr) {
                text->setVisible(!shown.isEmpty());
            }
            settle();
            const std::string said = moved(before, layout_of(top));
            CAPTURE(shown, said);
            CHECK(said.empty());
            if (text->possible_texts().contains(shown) && place == nullptr) {
                CHECK_FALSE(text->cut());
            }
        }
        text->setText(was);
        text->setVisible(!was_hidden);
        settle();
    }
}

/// The steady texts shown whose text is one of their known texts are whole.
void known_texts_whole(QWidget& contents) {
    for (const SteadyText* text : contents.findChildren<SteadyText*>()) {
        if (text->isVisible() && qobject_cast<SteadyTextPlace*>(text->parentWidget()) == nullptr &&
            text->possible_texts().contains(text->text())) {
            INFO("text " << name_of(text) << ": " << text->text().toStdString());
            CHECK_FALSE(text->cut());
        }
    }
}

/// A main window of 1366 by 768 on a screen of 1920 by 1080, with settings of its own.
struct Program {
    explicit Program(const char* name)
        : settings(QStringLiteral("steady-text-") + QString::fromLatin1(name)),
          screen(QRect(0, 0, 1920, 1080)) {
        window = std::make_unique<MainWindow>(pool, settings.settings);
        window->set_confirm_discard(false);
        window->resize(1366, 768);
        window->move(0, 0);
        window->show();
        REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    }

    /// Opens an image and makes it the active one.
    void open_image() {
        const std::filesystem::path path =
            starbench::test::fresh_directory("app_steady_text") / "image.fits";
        starbench::save_image(starbench::app::test::linear_image(120, 80, 3), path);
        const std::u8string text = path.u8string();
        window->open_files({QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                                              static_cast<qsizetype>(text.size()))});
        REQUIRE(starbench::app::test::wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->active_image_window() != nullptr);
        settle();
    }

    QThreadPool pool;
    TestSettings settings;
    ScreenRoom screen;
    std::unique_ptr<MainWindow> window;
};

/// Every translation 40 per cent longer than its source, as translations into other languages
/// often are: the words of its start again, without the marks of arguments and mnemonics.
class LongerTranslator : public QTranslator {
  public:
    [[nodiscard]] bool isEmpty() const override { return false; }

    [[nodiscard]] QString translate(const char* /*context*/, const char* source,
                                    const char* /*disambiguation*/, int /*n*/) const override {
        const QString text = QString::fromUtf8(source);
        if (text.isEmpty()) {
            return text;
        }
        QString more = text.left((text.size() * 2 + 4) / 5);
        more.remove(QLatin1Char('%'));
        more.remove(QLatin1Char('&'));
        more.remove(QLatin1Char('<'));
        more.remove(QLatin1Char('>'));
        return text + QLatin1Char(' ') + more;
    }
};

} // namespace

// --- The widgets ------------------------------------------------------------------------------

TEST_CASE("steady text: its size hints do not depend on its text", "[app][steady_text]") {
    for (const Theme theme : {Theme::dark, Theme::light}) {
        const ThemeWhile in_theme(theme);
        Holder holder(320);
        SteadyText& text = *holder.text;
        text.set_least_lines(2);
        settle();
        const QSize hint = text.sizeHint();
        const QSize least = text.minimumSizeHint();
        const int for_width = text.heightForWidth(text.width());
        const QRect place = text.geometry();
        CHECK(hint.height() == 2 * text.fontMetrics().lineSpacing());
        for (const QString& shown : {QStringLiteral("Short."), overlong_text(), QString(),
                                     QStringLiteral("<b>Rich</b> text")}) {
            text.setText(shown);
            settle();
            CHECK(text.sizeHint() == hint);
            CHECK(text.minimumSizeHint() == least);
            CHECK(text.heightForWidth(text.width()) == for_width);
            CHECK(text.geometry() == place);
            // Drawn in both ways: by the label where the text fits, cut by the widget where not.
            if (!shown.isEmpty()) {
                CHECK(drawn(text.grab().toImage()));
            }
        }
        // Never wider than a short line asks, whatever the text.
        text.setText(overlong_text());
        CHECK(text.sizeHint().width() < 20 * text.fontMetrics().averageCharWidth());
    }
}

TEST_CASE("steady text: the room is measured again with the width and the font",
          "[app][steady_text]") {
    Holder holder(400);
    SteadyText& text = *holder.text;
    const QString longest = QStringLiteral("The longest text it can show, of a few words that "
                                           "take more than one line at this width of the place.");
    text.set_possible_texts({QStringLiteral("Short."), longest});
    settle();
    QSignalSpy changed(&text, &SteadyText::reserve_changed);
    const int wide = text.height();
    CHECK(wide == text.reserved_height(text.width()));
    CHECK(wide >= starbench::app::wrapped_line_count(longest, text.font(), text.width()) *
                      text.fontMetrics().lineSpacing());

    // Narrower: more lines.
    holder.window.resize(200, 300);
    settle();
    const int narrow = text.height();
    CHECK(narrow > wide);
    CHECK(narrow == text.reserved_height(text.width()));
    CHECK(changed.count() >= 1);
    text.setText(longest);
    settle();
    CHECK_FALSE(text.cut());

    // A larger font: taller again.
    QFont larger = text.font();
    larger.setPointSizeF(larger.pointSizeF() * 1.5);
    text.setFont(larger);
    settle();
    CHECK(text.height() > narrow);
    CHECK(text.height() == text.reserved_height(text.width()));
    CHECK_FALSE(text.cut());

    // A text changes nothing.
    const auto count = changed.count();
    text.setText(QStringLiteral("Another text."));
    settle();
    CHECK(changed.count() == count);

    // The most lines bound the room; a longer known text is then cut.
    text.set_most_lines(2);
    settle();
    CHECK(text.height() == 2 * text.fontMetrics().lineSpacing());
    text.setText(longest);
    CHECK(text.cut());
}

TEST_CASE("steady text: a text longer than its room is cut, whole in its tooltip",
          "[app][steady_text]") {
    for (const Theme theme : {Theme::dark, Theme::light}) {
        const ThemeWhile in_theme(theme);
        Holder holder(300);
        SteadyText& text = *holder.text;
        text.set_least_lines(2);
        text.setText(QStringLiteral("Fits."));
        settle();
        CHECK_FALSE(text.cut());
        CHECK(tooltip_of(text).isEmpty());
        text.setText(overlong_text());
        settle();
        CHECK(text.cut());
        CHECK(tooltip_of(text) == overlong_text());
        // Markup in a message is part of it; rich text, where an owner asks for it, is cut as
        // its plain text.
        const QString marked = QStringLiteral("/data/<b>M 31</b>/1.fits: ") + overlong_text();
        text.setText(marked);
        CHECK(text.cut());
        CHECK(QTextDocumentFragment::fromHtml(tooltip_of(text)).toPlainText() == marked);
        text.setTextFormat(Qt::RichText);
        text.setText(QStringLiteral("<b>Bold</b> ") + overlong_text());
        CHECK(text.cut());
        CHECK(tooltip_of(text) == QStringLiteral("Bold ") + overlong_text());
        QToolTip::hideText();
    }
}

TEST_CASE("steady text: a click on a cut text opens it whole, to read and copy",
          "[app][steady_text]") {
    const auto popup_of = [](const QWidget& widget) {
        settle();
        return widget.findChild<TextPopup*>();
    };
    for (const Theme theme : {Theme::dark, Theme::light}) {
        const ThemeWhile in_theme(theme);
        Holder holder(300);
        SteadyText& text = *holder.text;
        text.set_least_lines(2);

        // A text that fits is no link and opens nothing.
        text.setText(QStringLiteral("Fits."));
        settle();
        CHECK(text.show_all_rect().isEmpty());
        CHECK(text.show_all() == nullptr);
        QTest::mouseClick(&text, Qt::LeftButton);
        CHECK(popup_of(text) == nullptr);

        // A cut one says so at the end of its last line, and opens wherever it is clicked.
        text.setText(overlong_text());
        settle();
        const QRect link = text.show_all_rect();
        CHECK(text.contentsRect().contains(link));
        CHECK(link.right() == text.contentsRect().right());
        CHECK(link.top() == text.contentsRect().top() + text.fontMetrics().lineSpacing());
        // The words are drawn there in the colour of links, clear of the text before them.
        const QImage shown = text.grab().toImage();
        const auto inked = [&](const QRect& area, const QColor& ink) {
            for (int y = area.top(); y <= area.bottom(); ++y) {
                for (int x = area.left(); x <= area.right(); ++x) {
                    if (shown.pixelColor(x, y).rgb() == ink.rgb()) {
                        return true;
                    }
                }
            }
            return false;
        };
        CHECK(inked(link, text.underMouse() ? starbench::app::accent_hover_colour()
                                            : starbench::app::accent_colour()));
        const QRect gap(link.left() - 3, link.top(), 2, link.height());
        const QColor ground = shown.pixelColor(gap.left(), link.bottom());
        for (int y = gap.top(); y <= gap.bottom(); ++y) {
            CHECK(shown.pixelColor(gap.left(), y) == ground);
            CHECK(shown.pixelColor(gap.right(), y) == ground);
        }
        const QRect before = holder.window.geometry();
        const QRect place = text.geometry();
        QTest::mouseClick(&text, Qt::RightButton);
        CHECK(popup_of(text) == nullptr);
        for (const QPoint& at : {link.center(), QPoint(2, 2)}) {
            QTest::mouseClick(&text, Qt::LeftButton, Qt::NoModifier, at);
            const QPointer<TextPopup> popup = popup_of(text);
            REQUIRE(popup != nullptr);
            CHECK(popup->isVisible());
            CHECK(popup->text() == overlong_text());
            // Neither the window nor the place moves for it.
            CHECK(holder.window.geometry() == before);
            CHECK(text.geometry() == place);
            // Every line is in sight, without a scroll bar.
            CHECK(popup->view()->verticalScrollBar()->maximum() == 0);
            CHECK(popup->width() > text.width());
            QGuiApplication::clipboard()->clear();
            popup->copy_button()->click();
            CHECK(QGuiApplication::clipboard()->text() == overlong_text());
            QTest::keyClick(popup->view(), Qt::Key_Escape);
            settle();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            CHECK(popup == nullptr);
        }

        // Pressed on the text and let go beside it: no click.
        QTest::mousePress(&text, Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
        QTest::mouseRelease(&text, Qt::LeftButton, Qt::NoModifier, QPoint(2, -20));
        CHECK(popup_of(text) == nullptr);

        // Markup in a message is part of it, and rich text opens as plain text.
        const QString marked = QStringLiteral("/data/<b>M 31</b>/1.fits: ") + overlong_text();
        text.setText(marked);
        settle();
        TextPopup* message = text.show_all();
        REQUIRE(message != nullptr);
        CHECK(message->text() == marked);
        message->close();
        text.setTextFormat(Qt::RichText);
        text.setText(QStringLiteral("<b>Bold</b> ") + overlong_text());
        settle();
        TextPopup* rich = text.show_all();
        REQUIRE(rich != nullptr);
        CHECK(rich->text() == QStringLiteral("Bold ") + overlong_text());
        rich->close();
    }
}

TEST_CASE("steady text: the opened text shows its last line in every font", "[app][steady_text]") {
    // Room for every text, so that neither a scroll bar nor the edge of the screen has a part.
    const ScreenRoom screen(QRect(0, 0, 4000, 4000));
    // Lines higher than the font's line spacing: rounded sizes, and characters of another font.
    const QString mixed =
        QStringLiteral("/data/astro/\u661f\u4e91/\u592a\u967d \U0001F52D/M31.fits: ");
    // A carriage return alone, as some programs end their lines, begins one too.
    const std::array<QString, 5> texts{
        overlong_text(), mixed.repeated(12), QStringLiteral("One\nTwo\n\nFour\n").repeated(8),
        QStringLiteral("One\rTwo\r\rFour\r").repeated(8), QString(200, QLatin1Char('/'))};
    for (const double points : {9.0, 10.0, 11.0, 12.5, 13.0, 17.0}) {
        for (std::size_t i = 0; i < texts.size(); ++i) {
            CAPTURE(points, i);
            Holder holder(300);
            holder.window.move(100, 100);
            QFont font = holder.text->font();
            font.setPointSizeF(points);
            holder.text->setFont(font);
            holder.text->setText(texts.at(i));
            settle();
            REQUIRE(holder.text->cut());
            TextPopup* popup = holder.text->show_all();
            REQUIRE(popup != nullptr);
            settle();
            CHECK(popup->view()->verticalScrollBar()->maximum() == 0);
            // The text lies over the text it completes, also where it is short.
            const QPoint off =
                popup->view()->mapToGlobal(QPoint(0, 0)) - holder.text->mapToGlobal(QPoint(0, 0));
            CHECK(off.x() == 0);
            CHECK(off.y() == 0);
            popup->close();
        }
    }
}

TEST_CASE("steady text: what a click does to the pointer and the selection", "[app][steady_text]") {
    Holder holder(300);
    SteadyText& text = *holder.text;
    const auto hover = [&] {
        QHoverEvent event(QEvent::HoverMove, QPointF(5, 5), QPointF(5, 5), QPointF(4, 4));
        QCoreApplication::sendEvent(&text, &event);
    };
    // The hand over a cut text, then the owner's pointer again, or none.
    text.setText(overlong_text());
    settle();
    hover();
    CHECK(text.cursor().shape() == Qt::PointingHandCursor);
    text.setText(QStringLiteral("Fits."));
    hover();
    CHECK_FALSE(text.testAttribute(Qt::WA_SetCursor));
    text.setCursor(Qt::WhatsThisCursor);
    text.setText(overlong_text());
    hover();
    CHECK(text.cursor().shape() == Qt::PointingHandCursor);
    text.setText(QStringLiteral("Fits."));
    hover();
    CHECK(text.cursor().shape() == Qt::WhatsThisCursor);

    // Hidden between the press and the release: the next text can be selected at once.
    text.setTextInteractionFlags(Qt::TextSelectableByMouse);
    text.setText(overlong_text());
    settle();
    QTest::mousePress(&text, Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
    text.hide();
    text.setText(QStringLiteral("Fits here."));
    text.show();
    settle();
    QTest::mousePress(&text, Qt::LeftButton, Qt::NoModifier, QPoint(1, 5));
    QTest::mouseMove(&text, QPoint(text.width() - 2, 5));
    QTest::mouseRelease(&text, Qt::LeftButton, Qt::NoModifier, QPoint(text.width() - 2, 5));
    CHECK(text.selectedText() == QStringLiteral("Fits here."));

    // Neither a disabled place nor one whose click belongs to its owner offers the text.
    text.setText(overlong_text());
    settle();
    text.setEnabled(false);
    CHECK(text.show_all_rect().isEmpty());
    CHECK(text.show_all() == nullptr);
    text.setEnabled(true);
    CHECK_FALSE(text.show_all_rect().isEmpty());
    text.set_opens_whole(false);
    CHECK(text.cut());
    CHECK(text.show_all_rect().isEmpty());
    CHECK(text.show_all() == nullptr);
    text.set_opens_whole(true);

    // Short lines that one line shows one after the other are not cut.
    text.setText(QStringLiteral("One.\nTwo."));
    settle();
    CHECK_FALSE(text.cut());
    CHECK(text.show_all_rect().isEmpty());

    // Where a fraction of a pixel is missing there is an ellipsis, and so the whole to open.
    for (int letters = 1; letters <= 60; ++letters) {
        const QString tail(letters, QLatin1Char('t'));
        const QString line = QStringLiteral("An illustration ") + tail;
        const int width = QFontMetrics(text.font()).horizontalAdvance(line);
        const starbench::app::CutText shown(QStringLiteral("An illustration\n") + tail, text.font(),
                                            width, 1);
        CAPTURE(letters, width);
        CHECK(shown.cut() ==
              (QFontMetrics(text.font()).elidedText(line, Qt::ElideRight, width) != line));
    }

    // Copied as it is, with its no-break spaces.
    const QString spaced = QStringLiteral("M\u00a031 ") + overlong_text();
    text.setText(spaced);
    settle();
    TextPopup* popup = text.show_all();
    REQUIRE(popup != nullptr);
    popup->copy_button()->click();
    CHECK(QGuiApplication::clipboard()->text() == spaced);
    popup->close();
}

TEST_CASE("steady text: a text longer than half the screen opens with a scroll bar",
          "[app][steady_text]") {
    const ScreenRoom screen(QRect(0, 0, 800, 600));
    Holder holder(300);
    holder.window.move(700, 500);
    holder.text->setText(overlong_text().repeated(12));
    settle();
    TextPopup* popup = holder.text->show_all();
    REQUIRE(popup != nullptr);
    settle();
    // Moved in from the corner of the screen, and the end of the text can be reached.
    CHECK(QRect(0, 0, 800, 600).contains(popup->geometry()));
    CHECK(popup->view()->verticalScrollBar()->maximum() > 0);
    popup->close();
}

TEST_CASE("steady text: a long problem of a window of a fixed size opens whole",
          "[app][steady_text]") {
    Program program("fixed-size");
    program.open_image();
    ProcessWindow* process =
        program.window->open_process_window(starbench::app::test::process("green_cast_removal"));
    REQUIRE(process != nullptr);
    settle();
    REQUIRE_FALSE(process->resizable());
    auto* frame = qobject_cast<FloatingProcessWindow*>(process->window());
    if (frame == nullptr) {
        frame = qobject_cast<FloatingProcessWindow*>(process->parentWidget());
    }
    REQUIRE(frame != nullptr);
    SteadyText* message = process->message_label();
    message->setText(overlong_text());
    message->show();
    settle();
    REQUIRE(message->cut());
    const Layout before = layout_of(*frame);
    QTest::mouseClick(message, Qt::LeftButton, Qt::NoModifier, message->show_all_rect().center());
    settle();
    const QPointer<TextPopup> popup = message->findChild<TextPopup*>();
    REQUIRE(popup != nullptr);
    CHECK(popup->text() == overlong_text());
    CHECK(popup->view()->verticalScrollBar()->maximum() == 0);
    const std::string said = moved(before, layout_of(*frame));
    CAPTURE(said);
    CHECK(said.empty());
    popup->close();
}

TEST_CASE("steady text: a place of several texts keeps its size whichever shows",
          "[app][steady_text]") {
    QWidget window;
    auto* layout = new QVBoxLayout(&window);
    auto* place = new SteadyTextPlace(&window);
    SteadyText* problem = place->add_text(QStringLiteral("problem"), Qt::red);
    SteadyText* message = place->add_text(QStringLiteral("message"), Qt::black);
    place->set_least_lines(3);
    auto* button = new QPushButton(QStringLiteral("Below"), &window);
    layout->addWidget(place);
    layout->addWidget(button);
    window.resize(300, 200);
    window.show();
    settle();
    const int spacing = place->fontMetrics().lineSpacing();
    CHECK(place->height() == 3 * spacing);
    const QRect below = button->geometry();
    const QSize hint = place->sizeHint();

    const auto unmoved = [&] {
        settle();
        CHECK(button->geometry() == below);
        CHECK(place->sizeHint() == hint);
        CHECK(place->height() == 3 * spacing);
    };
    problem->setText(QStringLiteral("A problem."));
    problem->show();
    unmoved();
    CHECK(problem->geometry() == place->rect());
    message->setText(QStringLiteral("A message."));
    message->show();
    unmoved();
    // One below the other: the problem its line, the message the rest.
    CHECK(problem->geometry() == QRect(0, 0, place->width(), spacing));
    CHECK(message->geometry() == QRect(0, spacing, place->width(), 2 * spacing));
    // A long problem leaves the message a line, and is cut.
    problem->setText(overlong_text());
    unmoved();
    CHECK(message->geometry().height() == spacing);
    CHECK(problem->cut());
    problem->hide();
    unmoved();
    CHECK(message->geometry() == place->rect());
    message->hide();
    unmoved();
}

TEST_CASE("help tip: the explanation of what is under the pointer is in its tooltip",
          "[app][steady_text][help_tip]") {
    QWidget window;
    auto* layout = new QVBoxLayout(&window);
    auto* control = new QPushButton(QStringLiteral("Control"), &window);
    auto* label = new QLabel(QStringLiteral("Label"), &window);
    auto* gap = new QWidget(&window);
    gap->setMinimumHeight(40);
    layout->addWidget(control);
    layout->addWidget(label);
    layout->addWidget(gap);
    auto* tip = new HelpTip(&window);
    window.resize(300, 300);
    window.show();
    settle();
    const auto plain = [](QWidget& widget) { return starbench::app::test::tooltip_of(widget); };
    // Nothing to say, nothing shown.
    CHECK(plain(*control).isEmpty());
    // The explanation alone, whole however long.
    tip->set_text(overlong_text());
    CHECK(plain(*control) == overlong_text());
    // A control's own tooltip comes first, the explanation below it; the same text once.
    control->setToolTip(QStringLiteral("Own."));
    tip->set_text(QStringLiteral("What it does."));
    CHECK(plain(*control) == QStringLiteral("Own.\nWhat it does."));
    tip->set_text(QStringLiteral("Own."));
    CHECK(plain(*control) == QStringLiteral("Own."));
    // Without an explanation, the control's tooltip as Qt shows it.
    tip->set_text(QString());
    CHECK(plain(*control) == QStringLiteral("Own."));
    // The fallback where nothing explains the place, not on a widget that is no container.
    tip->set_fallback(QStringLiteral("What the window does."));
    CHECK(plain(*gap) == QStringLiteral("What the window does."));
    CHECK(plain(window) == QStringLiteral("What the window does."));
    CHECK(plain(*label).isEmpty());
    CHECK(plain(*control) == QStringLiteral("Own."));
    // Of nested scopes, the innermost explains.
    auto* inner = new HelpTip(gap);
    inner->set_text(QStringLiteral("Inner."));
    tip->set_text(QStringLiteral("Outer."));
    CHECK(plain(*gap) == QStringLiteral("Inner."));
    CHECK(plain(*label) == QStringLiteral("Outer."));
    QToolTip::hideText();
}

TEST_CASE("help tip: a visible tooltip follows the item under the pointer",
          "[app][steady_text][help_tip]") {
    QListWidget list;
    list.addItems({QStringLiteral("A"), QStringLiteral("B")});
    list.item(0)->setToolTip(QStringLiteral("Layer A"));
    list.item(1)->setToolTip(QStringLiteral("Layer B"));
    auto* tip = new HelpTip(&list);
    list.show();
    settle();
    const auto point = [&](int row) { return list.visualItemRect(list.item(row)).center(); };
    QWidget& viewport = *list.viewport();
    QCursor::setPos(viewport.mapToGlobal(point(0)));
    tip->set_text(QStringLiteral("Eye"));
    REQUIRE(starbench::app::test::tooltip_of(viewport, point(0)) == QStringLiteral("Layer A\nEye"));

    // No new ToolTip event from Qt yet. The control may change or stay the same.
    QCursor::setPos(viewport.mapToGlobal(point(1)));
    tip->set_text(QStringLiteral("Mask"));
    const auto visible = [] {
        return QTextDocumentFragment::fromHtml(QToolTip::text()).toPlainText();
    };
    CHECK(visible() == QStringLiteral("Layer B\nMask"));
    QCursor::setPos(viewport.mapToGlobal(point(0)));
    tip->set_text(QStringLiteral("Mask"));
    CHECK(visible() == QStringLiteral("Layer A\nMask"));
    QToolTip::hideText();
}

// --- The windows ----------------------------------------------------------------------------

TEST_CASE("steady text: no process window moves while its texts change",
          "[app][steady_text][process_window]") {
    Program program("processes");
    MainWindow& window = *program.window;
    const DialogCloser closer;
    for (const starbench::Process* process : starbench::all_processes()) {
        const std::string& identifier = process->declaration().identifier;
        INFO("process " << identifier);
        ProcessWindow* opened = window.open_process_window(*process);
        FloatingProcessWindow* floating = window.floating_window_of(opened);
        REQUIRE(floating != nullptr);
        floating->activate();
        settle();
        known_texts_whole(*opened);

        // The pointer and the keyboard on every control.
        hover_everything(*floating, *opened);

        // Every choice and switch through its values: where rows are shown or hidden the
        // window may change; else nothing moves.
        for (const auto& parameter : process->declaration().parameters) {
            auto* control =
                opened->findChild<QWidget*>(starbench::app::to_qstring(parameter.identifier));
            if (control == nullptr || !control->isVisible()) {
                continue;
            }
            INFO("parameter " << parameter.identifier);
            if (auto* choice = qobject_cast<QComboBox*>(control)) {
                const int was = choice->currentIndex();
                for (int index = 0; index < choice->count(); ++index) {
                    // What the user can choose: no separators.
                    if (!choice->model()
                             ->flags(choice->model()->index(index, choice->modelColumn()))
                             .testFlag(Qt::ItemIsEnabled)) {
                        continue;
                    }
                    const Layout before = layout_of(*floating);
                    choice->setCurrentIndex(index);
                    settle();
                    const Layout after = layout_of(*floating);
                    if (same_parts(before, after)) {
                        CAPTURE(index, moved(before, after));
                        CHECK(moved(before, after).empty());
                    }
                }
                choice->setCurrentIndex(was);
            } else if (auto* box = qobject_cast<QCheckBox*>(control)) {
                for (int i = 0; i < 2; ++i) {
                    const Layout before = layout_of(*floating);
                    box->toggle();
                    settle();
                    const Layout after = layout_of(*floating);
                    if (same_parts(before, after)) {
                        CAPTURE(moved(before, after));
                        CHECK(moved(before, after).empty());
                    }
                }
            }
            settle();
        }

        // The problems, messages and states, short and long.
        cycle_texts(*floating, *opened);
        floating->close();
        settle();
    }
}

TEST_CASE("steady text: the windows of files, Plate Solve and the catalogue download keep still",
          "[app][steady_text]") {
    Program program("file-windows");
    MainWindow& window = *program.window;
    const DialogCloser closer;
    std::vector<QPointer<QWidget>> opened;
    opened.emplace_back(window.open_preprocessing_window());
    opened.emplace_back(window.open_calibration_window());
    opened.emplace_back(window.open_integration_window());
    // Plate Solve opens for an image.
    program.open_image();
    opened.emplace_back(window.plate_solve().open_window());
    window.open_entry(starbench::app::find_entry("combine_channels"));
    window.open_entry(starbench::app::find_entry("split_channels"));
    settle();
    opened.emplace_back(window.findChild<starbench::app::ChannelCombineWindow*>());
    opened.emplace_back(window.findChild<starbench::app::ChannelSplitWindow*>());
    opened.emplace_back(window.open_catalogue_download());
    settle();
    for (std::size_t i = 0; i < opened.size(); ++i) {
        INFO("window " << i);
        const QPointer<QWidget>& contents = opened[i];
        REQUIRE(contents != nullptr);
        QWidget& top = *contents->window();
        INFO("window " << name_of(contents));
        REQUIRE(top.isVisible());
        settle();
        known_texts_whole(*contents);
        hover_everything(top, *contents);
        cycle_texts(top, *contents);
    }
}

TEST_CASE("steady text: the settings keep still while their states change", "[app][steady_text]") {
    Program program("settings");
    MainWindow& window = *program.window;
    const DialogCloser closer;
    QPointer<starbench::app::SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    settle();
    auto* tabs = dialog->findChild<QTabWidget*>();
    REQUIRE(tabs != nullptr);
    for (int page = 0; page < tabs->count(); ++page) {
        INFO("page " << tabs->tabText(page).toStdString());
        tabs->setCurrentIndex(page);
        settle();
        known_texts_whole(*tabs->widget(page));
        cycle_texts(*dialog, *tabs->widget(page));
    }
    dialog->reject();
    settle();
}

TEST_CASE("steady text: the room comes from the texts as translated, also 40 per cent longer",
          "[app][steady_text]") {
    LongerTranslator longer;
    REQUIRE(QCoreApplication::installTranslator(&longer));
    {
        Program program("translated");
        MainWindow& window = *program.window;
        const DialogCloser closer;
        for (const char* identifier :
             {"midtone_stretch", "spectrophotometric_colour_calibration", "starnet_star_removal",
              "generalised_hyperbolic_stretch", "gradient_removal", "reference_gradient_removal"}) {
            INFO("process " << identifier);
            ProcessWindow* opened =
                window.open_process_window(starbench::app::test::process(identifier));
            FloatingProcessWindow* floating = window.floating_window_of(opened);
            REQUIRE(floating != nullptr);
            settle();
            // Without an image, the window says so in its message place: whole.
            for (const SteadyText* text : opened->message_place()->texts()) {
                if (text->isVisible()) {
                    CAPTURE(text->text());
                    CHECK_FALSE(text->cut());
                }
            }
            known_texts_whole(*opened);
            hover_everything(*floating, *opened);
            cycle_texts(*floating, *opened);
            floating->close();
            settle();
        }
        QPointer<starbench::app::SettingsDialog> dialog = window.open_settings();
        REQUIRE(dialog != nullptr);
        auto* tabs = dialog->findChild<QTabWidget*>();
        REQUIRE(tabs != nullptr);
        for (int page = 0; page < tabs->count(); ++page) {
            tabs->setCurrentIndex(page);
            settle();
            known_texts_whole(*tabs->widget(page));
        }
        dialog->reject();
        QWidget* preprocessing = window.open_preprocessing_window();
        settle();
        known_texts_whole(*preprocessing);
        cycle_texts(*preprocessing->window(), *preprocessing);
    }
    QCoreApplication::removeTranslator(&longer);
}
