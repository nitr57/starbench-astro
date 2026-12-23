// SPDX-License-Identifier: GPL-3.0-or-later

// The Help menu and its window (about_dialog.h): the menu is the last of the bar; the About tab
// shows the engine's version, the licence and a system information that Copy puts on the
// clipboard without paths; the Licences tab lists exactly the notices of the build, which are those
// the packaging writes, with a text for each and the repository's LICENSE for Starbench; the
// Acknowledgements carry the credits the data's terms ask for; Escape closes the window; it fits
// a screen of 1366 × 768; and its links and fills follow the accent scheme. Nothing here depends
// on the fonts or on timing beyond waiting for events. What's New and the program log, which the
// menu opens too, have tests of their own (whats_new_test.cpp, program_log_test.cpp).

#include "about_dialog.h"
#include "app_test_support.h"
#include "command_icons.h"
#include "compute_devices.h"
#include "file_io.h"
#include "main_window.h"
#include "style.h"

#include <starbench/credit.h>
#include <starbench/notices.h>
#include <starbench/process.h>
#include <starbench/star_field.h>
#include <starbench/version.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextFragment>
#include <QThreadPool>
#include <QTreeWidget>

#include <cstdlib>
#include <string>
#include <vector>

using namespace starbench::app;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString read_file(const char* path) {
    QFile file(QString::fromUtf8(path));
    REQUIRE(file.open(QIODevice::ReadOnly | QIODevice::Text));
    return QString::fromUtf8(file.readAll());
}

QString from_utf8(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// The entries of THIRD-PARTY-NOTICES.txt that the build wrote: the parts between the rules,
/// before the licence texts.
QStringList notice_entries(const QString& notices) {
    const QString rule = QString(89, QLatin1Char('-')) + QLatin1Char('\n');
    QStringList parts = notices.split(rule);
    QStringList entries;
    // The header comes first; "Licence texts" and the texts after it end the list.
    for (qsizetype i = 1; i < parts.size(); ++i) {
        if (parts[i].startsWith(QStringLiteral("Licence texts\n"))) {
            break;
        }
        entries << parts[i];
    }
    return entries;
}

/// A main window shown at the size the layouts are checked at.
struct Window {
    explicit Window(const QString& name) : settings(name), window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
    }
    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
};

AboutDialog& open(MainWindow& window, AboutDialog::Page page = AboutDialog::Page::about) {
    AboutDialog* dialog = window.open_about(page);
    REQUIRE(dialog != nullptr);
    REQUIRE(QTest::qWaitForWindowExposed(dialog));
    return *dialog;
}

QLabel& label(const AboutDialog& dialog, const char* name) {
    auto* found = dialog.findChild<QLabel*>(QLatin1String(name));
    REQUIRE(found != nullptr);
    return *found;
}

void settle() {
    QApplication::sendPostedEvents();
    QApplication::processEvents();
}

bool near(const QColor& a, const QColor& b, int tolerance) {
    return std::abs(a.red() - b.red()) <= tolerance &&
           std::abs(a.green() - b.green()) <= tolerance &&
           std::abs(a.blue() - b.blue()) <= tolerance;
}

/// Pixels of the picture within a small distance of a tone of the scheme.
int pixels_of_scheme(const QImage& picture, AccentScheme scheme) {
    const AccentTones& t = accent_tones(scheme);
    const std::vector<QColor> tones{QColor(t.accent), QColor(t.hover), QColor(t.pressed),
                                    QColor(t.focus), QColor(t.muted)};
    const QImage rgb = picture.convertToFormat(QImage::Format_RGB32);
    int count = 0;
    for (int y = 0; y < rgb.height(); ++y) {
        for (int x = 0; x < rgb.width(); ++x) {
            const QColor pixel(rgb.pixel(x, y));
            for (const QColor& tone : tones) {
                if (near(pixel, tone, 6)) {
                    ++count;
                    break;
                }
            }
        }
    }
    return count;
}

/// The colours of the links of a document.
std::vector<QColor> link_colours(const QTextDocument& document) {
    std::vector<QColor> colours;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat format = it.fragment().charFormat();
            if (format.isAnchor() && !format.anchorHref().isEmpty()) {
                colours.push_back(format.foreground().color());
            }
        }
    }
    return colours;
}

} // namespace

TEST_CASE(
    "help menu: the last menu, with About, What's New, Licences, Acknowledgements and the log",
    "[app][about][main_window]") {
    Window test(QStringLiteral("help-menu"));
    MainWindow& window = test.window;
    const QList<QAction*> menus = window.menuBar()->actions();
    REQUIRE_FALSE(menus.isEmpty());
    REQUIRE(window.help_menu() != nullptr);
    CHECK(menus.back()->menu() == window.help_menu());
    CHECK(menus.back()->text() == QStringLiteral("&Help"));

    QStringList entries;
    for (const QAction* action : window.help_menu()->actions()) {
        if (action->isSeparator()) {
            entries << QString();
            continue;
        }
        entries << action->text();
        CHECK_FALSE(action->statusTip().isEmpty());
    }
    CHECK(entries == QStringList{QStringLiteral("&About Starbench"), QStringLiteral("&What's New"),
                                 QStringLiteral("&Licences"), QStringLiteral("A&cknowledgements"),
                                 QString(), QStringLiteral("Check for &Updates..."),
                                 QStringLiteral("&Tutorials"),
                                 QStringLiteral("Show &Program Log")});
    // On macOS the About entry lands in the application menu.
    CHECK(window.help_menu()->actions().front()->menuRole() == QAction::AboutRole);

    // Each entry opens the one window on its tab.
    window.help_menu()->actions().at(2)->trigger();
    QPointer<AboutDialog> dialog = window.findChild<AboutDialog*>();
    REQUIRE(dialog != nullptr);
    CHECK(dialog->page() == AboutDialog::Page::licences);
    window.help_menu()->actions().at(3)->trigger();
    CHECK(window.findChildren<AboutDialog*>().size() == 1);
    CHECK(dialog->page() == AboutDialog::Page::acknowledgements);
    window.help_menu()->actions().at(1)->trigger();
    CHECK(dialog->page() == AboutDialog::Page::whats_new);
    window.help_menu()->actions().at(0)->trigger();
    CHECK(dialog->page() == AboutDialog::Page::about);
    CHECK(dialog->isModal());
    dialog->reject();
    REQUIRE(wait_until([&] { return dialog.isNull(); }));
}

TEST_CASE("about window: version, licence and the system information that Copy copies",
          "[app][about]") {
    Window test(QStringLiteral("about-window"));
    AboutDialog& dialog = open(test.window);

    CHECK(label(dialog, "about_version").text().contains(to_qstring(starbench::version())));
    const QString licence = label(dialog, "about_licence").text();
    CHECK(licence.contains(QStringLiteral("GNU General Public License")));
    CHECK(licence.contains(QStringLiteral("version 3 or (at your option) any later version")));
    CHECK(licence.contains(QStringLiteral("WITHOUT ANY WARRANTY")));
    // The copyright line and the authors as the repository states them.
    const QString copyright = label(dialog, "about_copyright").text();
    CHECK(copyright.startsWith(from_utf8(starbench::program_copyright())));
    CHECK(copyright.contains(
        from_utf8(starbench::program_authors()).section(QLatin1Char('\n'), 0, 0)));

    const QString information = dialog.system_information_text();
    INFO(information.toStdString());
    CHECK_FALSE(information.isEmpty());
    CHECK(information.contains(QStringLiteral("Starbench: ") + to_qstring(starbench::version())));
    CHECK(information.contains(QString::fromLatin1(qVersion())));
    CHECK(information.contains(QStringLiteral("Platform plugin: offscreen")));
    CHECK(information.contains(QStringLiteral("In use: ") + test.window.devices().current().name));
    for (const starbench::GpuDeviceInfo& device : test.window.devices().devices().devices) {
        CHECK(information.contains(to_qstring(device.driver_version)));
    }
    // Local paths stay in the window.
    const QString settings_file =
        QDir::toNativeSeparators(test.settings.settings.store().fileName());
    CHECK_FALSE(information.contains(settings_file));
    const auto qt = label(dialog, "about_qt_copyright").text();
    CHECK(qt.contains(QStringLiteral("The Qt Company Ltd.")));
    CHECK(qt.contains(QStringLiteral("GNU LGPL v3")));
    CHECK(qt.contains(QStringLiteral("GNU GPL v3")));
    const auto* raw = dialog.findChild<QLabel*>(QStringLiteral("about_libraw_copyright"));
    if (const auto* notice = starbench::find_third_party_notice("libraw")) {
        REQUIRE(raw != nullptr);
        CHECK(raw->text().contains(from_utf8(starbench::libraw_copyright)));
        CHECK(raw->text().contains(QStringLiteral("Licences > LibRaw")));
        CHECK(raw->text().contains(QStringLiteral("GNU LGPL v2.1")));
        const auto text = starbench::notice_text(*notice);
        CHECK(text.find(starbench::libraw_copyright) != std::string::npos);
    } else {
        CHECK(raw == nullptr);
    }

    QGuiApplication::clipboard()->clear();
    QTest::mouseClick(&dialog.copy_button(), Qt::LeftButton);
    CHECK(QGuiApplication::clipboard()->text() == information);
    CHECK_FALSE(label(dialog, "system_information_copied").text().isEmpty());

    // A path that does not fit is cut in its middle and whole in its tooltip.
    dialog.resize(320, dialog.height());
    settle();
    QLabel* shown = nullptr;
    for (QLabel* candidate : dialog.findChildren<QLabel*>()) {
        if (candidate->toolTip() == settings_file) {
            shown = candidate;
        }
    }
    REQUIRE(shown != nullptr);
    CHECK(shown->text() != settings_file);
    CHECK(shown->text().contains(QChar(0x2026)));
    dialog.reject();
}

TEST_CASE("licences: the list is the one the packaging writes, each with its text",
          "[app][about]") {
    Window test(QStringLiteral("about-licences"));
    AboutDialog& dialog = open(test.window, AboutDialog::Page::licences);
    CHECK(dialog.page() == AboutDialog::Page::licences);

    const std::span<const starbench::ThirdPartyNotice> notices = starbench::third_party_notices();
    QTreeWidget& list = dialog.licence_list();
    REQUIRE(list.topLevelItemCount() == static_cast<int>(notices.size()) + 1);
    CHECK(list.topLevelItem(0)->text(0) == QStringLiteral("Starbench"));
    CHECK(list.topLevelItem(0)->text(2) == QStringLiteral("GPL-3.0-or-later"));

    // The entries of the notices that the build wrote as a package writes them: the same, in the
    // same order, as the program's table.
    const QStringList entries = notice_entries(read_file(STARBENCH_NOTICES_FILE));
    REQUIRE(entries.size() == static_cast<qsizetype>(notices.size()));
    for (std::size_t i = 0; i < notices.size(); ++i) {
        const starbench::ThirdPartyNotice& notice = notices[i];
        INFO(std::string(notice.identifier));
        QTreeWidgetItem* item = list.topLevelItem(static_cast<int>(i) + 1);
        CHECK(item->text(0) == from_utf8(notice.name));
        CHECK(item->text(2) == from_utf8(notice.licence));
        CHECK(entries[static_cast<qsizetype>(i)] == from_utf8(notice.entry) + QLatin1Char('\n'));
    }

    // Starbench's own licence is the repository's LICENSE, whole.
    dialog.choose_licence(0);
    CHECK(dialog.licence_text().toPlainText() == read_file(STARBENCH_SOURCE_LICENSE));
    // Every other entry has a text: its entry, its licence texts and the GPL where it applies.
    for (int row = 1; row < list.topLevelItemCount(); ++row) {
        const starbench::ThirdPartyNotice& notice = notices[static_cast<std::size_t>(row) - 1];
        INFO(std::string(notice.identifier));
        list.setCurrentItem(list.topLevelItem(row));
        const QString text = dialog.licence_text().toPlainText();
        CHECK(text.startsWith(from_utf8(notice.entry)));
        for (const starbench::NoticeText& licence : notice.texts) {
            CHECK_FALSE(licence.text.empty());
            CHECK(text.contains(from_utf8(licence.text)));
        }
        if (notice.program_licence) {
            CHECK(text.contains(from_utf8(starbench::program_licence())));
        }
    }
    CHECK(dialog.licence_text().isReadOnly());

    // The button of the About tab shows Starbench's licence.
    dialog.choose_licence(2);
    dialog.show_page(AboutDialog::Page::about);
    auto* button = dialog.findChild<QPushButton*>(QStringLiteral("about_licence_text"));
    REQUIRE(button != nullptr);
    button->click();
    CHECK(dialog.page() == AboutDialog::Page::licences);
    CHECK(list.currentItem() == list.topLevelItem(0));
    dialog.reject();
}

TEST_CASE("acknowledgements: the credits that the data's terms ask for", "[app][about]") {
    Window test(QStringLiteral("about-acknowledgements"));
    AboutDialog& dialog = open(test.window, AboutDialog::Page::acknowledgements);
    const QString text = dialog.acknowledgements().toPlainText();
    INFO(text.toStdString());
    for (const char* phrase :
         {"ESA/Gaia/DPAC", "CC BY-NC 3.0 IGO",
          "This work has made use of data from the European Space Agency (ESA) mission Gaia",
          "Gaia Data Processing and Analysis Consortium (DPAC",
          "participating in the Gaia Multilateral Agreement", "Prusti et al. (2016)",
          "Vallenari et al. (2023)",
          "This research has made use of the VizieR catalogue access tool, CDS, Strasbourg, "
          "France (DOI: 10.26093/cds/vizier)",
          "Mikulski Archive for Space Telescopes (MAST)",
          "Space Telescope Science Institute (STScI)", "doi:10.17909/t9-khb7-4049",
          "Creative Commons Attribution 4.0", "Bohlin", "Kinney",
          "on the pages of the processes and methods"}) {
        INFO(phrase);
        CHECK(text.contains(QString::fromUtf8(phrase)));
    }
    // The H-alpha all-sky map of Gradient Removal by Reference: the paper, its three surveys and
    // the CDS's service and HiPS.
    for (const char* phrase :
         {"H-alpha all-sky map", "Finkbeiner", "ODbL-1.0", "10.26093/cds/aladin/3a4t-avb",
          "Virginia Tech Spectral-Line Survey", "Southern H-Alpha Sky Survey Atlas",
          "Wisconsin H-Alpha Mapper", "National Science Foundation",
          "This research made use of hips2fits"}) {
        INFO(phrase);
        CHECK(text.contains(QString::fromUtf8(phrase)));
    }
    CHECK(text.contains(QStringLiteral("IAU and Sky & Telescope")));
    CHECK(text.contains(QStringLiteral("Olaf Frohn modified some lines for d3-celestial "
                                       "(BSD-3-Clause)")));
    // Links open in the browser on a click, and nothing opens them otherwise.
    CHECK(dialog.acknowledgements().openExternalLinks());
    CHECK_FALSE(link_colours(*dialog.acknowledgements().document()).empty());
    dialog.reject();
}

TEST_CASE("acknowledgements: the methods and code from other projects, from the declarations",
          "[app][about]") {
    Window test(QStringLiteral("about-credits"));
    AboutDialog& dialog = open(test.window, AboutDialog::Page::acknowledgements);
    const QString text = dialog.acknowledgements().toPlainText();
    INFO(text.toStdString());
    CHECK(text.contains(QStringLiteral("Methods and code from other projects")));
    // Every credit of a process and of a command, after its label, with licence and address.
    std::vector<QString> lines;
    for (const starbench::Process* process : starbench::all_processes()) {
        for (const starbench::Credit& credit : process->declaration().credits) {
            lines.push_back(to_qstring(process->declaration().label) + QStringLiteral(": ") +
                            to_qstring(starbench::credit_full_text(credit)));
        }
    }
    for (const starbench::app::IconCommand& command : starbench::app::icon_commands()) {
        for (const starbench::Credit& credit : command.declaration().credits) {
            lines.push_back(command.label() + QStringLiteral(": ") +
                            to_qstring(starbench::credit_full_text(credit)));
        }
    }
    for (const starbench::Credit& credit : starbench::star_field_credits()) {
        lines.push_back(QStringLiteral("Star Measurement: ") +
                        to_qstring(starbench::credit_full_text(credit)));
    }
    // Calibration credits the test across the colours of its cosmetic correction; Gradient
    // Removal by Reference the H-alpha all-sky map and the service it comes from; Annotation
    // both the file of constellation lines and the original charts. Integration and Drizzle
    // Integration credit the area, Drizzle Integration also the order of its steps, Star Stretch
    // its colour settings and method.
    CHECK(lines.size() == 34);
    CHECK(text.contains(QStringLiteral("Calibration: Idea of the test across the colours")));
    for (const QString& line : lines) {
        INFO(line.toStdString());
        CHECK(text.contains(line));
    }
    CHECK(text.contains(QStringLiteral("Debayer: Code: RCD of librtprocess")));
    CHECK(text.contains(QStringLiteral("Annotation: Data of the constellation lines")));
    // The addresses are links.
    const QString html = dialog.acknowledgements().toHtml();
    CHECK(html.contains(QStringLiteral("href=\"https://github.com/setiastro/setiastrosuitepro\"")));
    CHECK(html.contains(
        QStringLiteral("href=\"https://www.iau.org/IAU/Astronomy-FAQs/Constellations.aspx\"")));
    dialog.reject();
}

TEST_CASE("about window: the logo is drawn from the program's logo", "[app][about]") {
    Window test(QStringLiteral("about-logo"));
    AboutDialog& dialog = open(test.window);
    QWidget* logo = dialog.findChild<QWidget*>(QStringLiteral("about_logo"));
    REQUIRE(logo != nullptr);
    // The lock-up of packaging/icons/logo-on-dark.svg is about seven times as wide as high; the
    // fallback, the icon with the name beside it, is narrower.
    CHECK(logo->sizeHint().width() > 6 * logo->sizeHint().height());
    // Its mark and descriptor in the logo's own teal, its name in its own light grey.
    const QImage picture = logo->grab().toImage().convertToFormat(QImage::Format_RGB32);
    int teal = 0;
    int name = 0;
    for (int y = 0; y < picture.height(); ++y) {
        for (int x = 0; x < picture.width(); ++x) {
            const QColor pixel(picture.pixel(x, y));
            teal += near(pixel, QColor(0x2f, 0xb5, 0xa6), 2) ? 1 : 0;
            name += near(pixel, QColor(0xe9, 0xf1, 0xf0), 2) ? 1 : 0;
        }
    }
    CHECK(teal > 50);
    CHECK(name > 50);
    dialog.reject();
}

TEST_CASE("about window: Escape closes it", "[app][about]") {
    Window test(QStringLiteral("about-escape"));
    for (const AboutDialog::Page page :
         {AboutDialog::Page::about, AboutDialog::Page::whats_new, AboutDialog::Page::licences,
          AboutDialog::Page::acknowledgements}) {
        QPointer<AboutDialog> dialog = &open(test.window, page);
        // Also with the focus in the text of a licence.
        if (page == AboutDialog::Page::licences) {
            dialog->licence_text().setFocus();
        }
        QTest::keyClick(dialog->focusWidget() != nullptr ? dialog->focusWidget() : dialog.data(),
                        Qt::Key_Escape);
        CHECK(wait_until([&] { return dialog.isNull(); }));
    }
}

TEST_CASE("about window: fits a screen of 1366 × 768", "[app][about]") {
    Window test(QStringLiteral("about-size"));
    AboutDialog& dialog = open(test.window);
    const QSize screen(1366, 768);
    CHECK(dialog.width() <= screen.width());
    CHECK(dialog.height() <= screen.height());
    // The least it can be is far below that: the pages scroll and the paths are cut.
    CHECK(dialog.minimumSizeHint().width() <= screen.width());
    CHECK(dialog.minimumSizeHint().height() <= screen.height());
    dialog.resize(dialog.minimumSizeHint());
    settle();
    CHECK(dialog.width() <= screen.width());
    CHECK(dialog.height() <= screen.height());
    dialog.reject();
}

TEST_CASE("about window: links and fills follow the accent scheme", "[app][about][accent]") {
    const AccentScheme before = accent_scheme();
    Window test(QStringLiteral("about-accent"));
    AboutDialog& dialog = open(test.window);
    for (const AccentScheme scheme : {AccentScheme::teal, AccentScheme::violet}) {
        INFO("scheme " << accent_scheme_key(scheme).toStdString());
        test.settings.settings.set_accent(scheme);
        settle();
        for (const QColor& colour : link_colours(*dialog.acknowledgements().document())) {
            CHECK(colour == accent_colour());
        }
        const AccentScheme other =
            scheme == AccentScheme::teal ? AccentScheme::violet : AccentScheme::teal;
        // The logo keeps its own colours, as the program's icon does; the rest of the window
        // has no tone of the other scheme.
        QWidget* logo = dialog.findChild<QWidget*>(QStringLiteral("about_logo"));
        REQUIRE(logo != nullptr);
        for (const AboutDialog::Page page :
             {AboutDialog::Page::about, AboutDialog::Page::whats_new, AboutDialog::Page::licences,
              AboutDialog::Page::acknowledgements}) {
            dialog.show_page(page);
            logo->hide();
            settle();
            CHECK(pixels_of_scheme(dialog.grab().toImage(), other) == 0);
            logo->show();
        }
    }
    test.settings.settings.set_accent(before);
    dialog.reject();
}
