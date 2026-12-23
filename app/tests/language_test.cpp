// SPDX-License-Identifier: GPL-3.0-or-later

// The language of the program's texts (language.h): the stored keys, which language a choice
// comes to on a system, the setting in Edit › Settings › Appearance, the German translation in
// the program's resources, Qt's own German texts on the standard buttons, that every translation
// keeps the placeholders of its source text, and that lupdate found every text in the context the
// program asks for it.

#include "app_test_support.h"
#include "appearance_panel.h"
#include "language.h"
#include "settings.h"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QLibraryInfo>
#include <QPushButton>
#include <QRegularExpression>
#include <QStringList>
#include <QTemporaryDir>
#include <QTranslator>
#include <QXmlStreamReader>

#include <starbench/process.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace starbench::app;
using starbench::app::test::TestSettings;

TEST_CASE("language: the keys of the choices", "[app][language]") {
    for (const Language language : {Language::system, Language::english, Language::german}) {
        CHECK(language_of_key(language_key(language)) == language);
    }
    CHECK(language_key(Language::german) == QStringLiteral("de"));
    CHECK(language_key(Language::english) == QStringLiteral("en"));
    CHECK(language_key(Language::system) == QStringLiteral("system"));
    // What a newer or a damaged settings file holds falls back to the system's language.
    CHECK(language_of_key(QStringLiteral("xx")) == Language::system);
    CHECK(language_of_key(QString()) == Language::system);
    CHECK(language_name(Language::german) == QStringLiteral("Deutsch"));
    CHECK(language_name(Language::english) == QStringLiteral("English"));
}

TEST_CASE("language: what a choice comes to on a system", "[app][language]") {
    const auto in_use = [](Language language, const QStringList& system) {
        return language_in_use(language, system);
    };
    // The system's languages in their order of preference; one without a translation is passed
    // over, English stops the search.
    CHECK(in_use(Language::system, {QStringLiteral("de-DE"), QStringLiteral("en-US")}) ==
          Language::german);
    CHECK(in_use(Language::system, {QStringLiteral("de_AT")}) == Language::german);
    CHECK(in_use(Language::system, {QStringLiteral("DE")}) == Language::german);
    CHECK(in_use(Language::system, {QStringLiteral("fr-FR"), QStringLiteral("de-CH")}) ==
          Language::german);
    CHECK(in_use(Language::system, {QStringLiteral("en-GB"), QStringLiteral("de-DE")}) ==
          Language::english);
    CHECK(in_use(Language::system, {QStringLiteral("fr-FR")}) == Language::english);
    CHECK(in_use(Language::system, {}) == Language::english);
    // A language chosen explicitly applies whatever the system's.
    CHECK(in_use(Language::english, {QStringLiteral("de-DE")}) == Language::english);
    CHECK(in_use(Language::german, {QStringLiteral("en-US")}) == Language::german);

    CHECK(translation_code(Language::german, {}) == QStringLiteral("de"));
    CHECK(translation_code(Language::system, {QStringLiteral("de-DE")}) == QStringLiteral("de"));
    // English is the language of the source: no translation.
    CHECK(translation_code(Language::english, {QStringLiteral("de-DE")}).isEmpty());
    CHECK(translation_code(Language::system, {QStringLiteral("fr-FR")}).isEmpty());
}

TEST_CASE("language: the texts of a process declaration in another language", "[app][language]") {
    const starbench::Process* process = starbench::find_process("gaussian_blur");
    REQUIRE(process != nullptr);
    const starbench::ProcessDeclaration& english = process->declaration();
    std::vector<std::string> asked;
    const starbench::ProcessDeclaration translated = starbench::translated_declaration(
        english, [&](std::string_view identifier, std::string_view text) {
            CHECK(identifier == "gaussian_blur");
            asked.emplace_back(text);
            return "[" + std::string(text) + "]";
        });
    // Every text a user reads, and nothing that a program or a file names.
    CHECK(translated.identifier == english.identifier);
    CHECK(translated.label == "[" + english.label + "]");
    CHECK(translated.summary == "[" + english.summary + "]");
    CHECK(translated.description == "[" + english.description + "]");
    REQUIRE(translated.parameters.size() == english.parameters.size());
    CHECK(translated.parameters[0].identifier == english.parameters[0].identifier);
    CHECK(translated.parameters[0].label == "[" + english.parameters[0].label + "]");
    CHECK(translated.parameters[0].help == "[" + english.parameters[0].help + "]");
    CHECK(std::find(asked.begin(), asked.end(), "px") != asked.end());

    // The options of a choice: their labels change, their identifiers stay.
    const starbench::Process* stretch = starbench::find_process("arcsinh_stretch");
    REQUIRE(stretch != nullptr);
    const starbench::ProcessDeclaration changed = starbench::translated_declaration(
        stretch->declaration(),
        [](std::string_view, std::string_view text) { return "<" + std::string(text) + ">"; });
    bool found_choice = false;
    for (std::size_t i = 0; i < changed.parameters.size(); ++i) {
        const auto* before =
            std::get_if<starbench::ChoiceParameter>(&stretch->declaration().parameters[i].kind);
        const auto* after = std::get_if<starbench::ChoiceParameter>(&changed.parameters[i].kind);
        if (before == nullptr || after == nullptr || before->options.empty()) {
            continue;
        }
        found_choice = true;
        CHECK(after->default_value == before->default_value);
        for (std::size_t o = 0; o < before->options.size(); ++o) {
            CHECK(after->options[o].identifier == before->options[o].identifier);
            CHECK(after->options[o].label == "<" + before->options[o].label + ">");
        }
    }
    CHECK(found_choice);
    // Without a translator the program's processes keep their English texts.
    CHECK(english.label == "Gaussian Blur");
}

TEST_CASE("language: the setting in Edit › Settings › Appearance", "[app][language]") {
    TestSettings settings(QStringLiteral("language_setting"));
    CHECK(settings.settings.language() == Language::system);
    AppearancePanel panel(settings.settings);
    auto* box = panel.findChild<QComboBox*>(QStringLiteral("language"));
    REQUIRE(box != nullptr);
    REQUIRE(box->count() == 3);
    CHECK(panel.language_choice() == Language::system);
    // The languages by their own names, the system's choice with the one it comes to.
    CHECK(box->itemText(1) == QStringLiteral("English"));
    CHECK(box->itemText(2) == QStringLiteral("Deutsch"));
    CHECK((box->itemText(0).contains(QStringLiteral("English")) ||
           box->itemText(0).contains(QStringLiteral("Deutsch"))));

    box->setCurrentIndex(box->findData(static_cast<int>(Language::german)));
    CHECK(panel.language_choice() == Language::german);
    // Cancel keeps the stored choice.
    panel.restore();
    CHECK(panel.language_choice() == Language::system);
    CHECK(settings.settings.language() == Language::system);

    box->setCurrentIndex(box->findData(static_cast<int>(Language::german)));
    panel.store();
    CHECK(settings.settings.language() == Language::german);
    CHECK(settings.store.value(QStringLiteral("appearance/language")).toString() ==
          QStringLiteral("de"));
    CHECK(Settings::stored_language(settings.store) == Language::german);

    // A new panel shows what is stored.
    const AppearancePanel again(settings.settings);
    CHECK(again.language_choice() == Language::german);
}

namespace {

/// The text of a standard button as a dialog made now shows it, without the mark of its key.
QString standard_button_text(QDialogButtonBox::StandardButton button) {
    const QDialogButtonBox box(button);
    return box.button(button)->text().remove(QLatin1Char('&'));
}

} // namespace

TEST_CASE("language: without Qt's own translation the standard buttons stay English",
          "[app][language]") {
    const QTemporaryDir empty;
    REQUIRE(empty.isValid());
    CHECK(install_qt_translation(*qApp, QStringLiteral("de"), empty.path()) == nullptr);
    CHECK(standard_button_text(QDialogButtonBox::Cancel) == QStringLiteral("Cancel"));
}

TEST_CASE("language: the standard buttons are German with Qt's own translation",
          "[app][language]") {
    const QString folder = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (!QFile::exists(folder + QStringLiteral("/qtbase_de.qm"))) {
        SKIP("this Qt has no German translation (on Debian and Ubuntu qt6-translations-l10n)");
    }
    const std::unique_ptr<QTranslator> german(
        install_qt_translation(*qApp, QStringLiteral("de"), folder));
    REQUIRE(german != nullptr);
    CHECK(standard_button_text(QDialogButtonBox::Cancel) == QStringLiteral("Abbrechen"));
    CHECK(standard_button_text(QDialogButtonBox::Save) == QStringLiteral("Speichern"));
}

#ifdef STARBENCH_WITH_TRANSLATIONS

TEST_CASE("language: the German translation is in the program's resources", "[app][language]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    CHECK(german.language() == QStringLiteral("de_DE"));
    // A text of the settings and one of the main window's menus.
    CHECK(german.translate("starbench::app::SettingsDialog", "Settings") ==
          QStringLiteral("Einstellungen"));
    CHECK(german.translate("starbench::app::AppearancePanel", "Language:") ==
          QStringLiteral("Sprache:"));
    CHECK(german.translate("starbench::app::MainWindow", "&File") == QStringLiteral("&Datei"));
}

TEST_CASE("language: engine_texts.cpp lists the texts of the engine's processes",
          "[app][language]") {
    // STARBENCH_WRITE_ENGINE_TEXTS=1 writes the file anew, after a process changed its texts.
    const QString path = QStringLiteral(STARBENCH_TRANSLATIONS_DIR "/../src/engine_texts.cpp");
    const std::string expected = engine_texts_source();
    if (std::getenv("STARBENCH_WRITE_ENGINE_TEXTS") != nullptr) {
        QFile out(path);
        REQUIRE(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        out.write(expected.data(), static_cast<qint64>(expected.size()));
    }
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    const QByteArray found = file.readAll();
    // Not a CHECK of the whole text, which would print both files.
    const bool current = found.toStdString() == expected;
    INFO("app/src/engine_texts.cpp is out of date: run this test with "
         "STARBENCH_WRITE_ENGINE_TEXTS=1, then the target update_translations");
    CHECK(current);
    CHECK(engine_text_context("invert") == "starbench::app::processes::invert");
}

TEST_CASE("language: the German translation names the processes of the engine", "[app][language]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    CHECK(german.translate("starbench::app::processes::faint_stars", "Faint Stars") ==
          QStringLiteral("Schwache Sterne"));
    CHECK(german.translate("starbench::app::processes::gaussian_blur", "Gaussian Blur") ==
          QStringLiteral("Gaußsche Weichzeichnung"));
    CHECK(german.translate("starbench::app::processes::invert", "Invert") ==
          QStringLiteral("Invertieren"));
}

namespace {

/// The placeholders of a text: %1 to %99 and %n, each once however often it occurs, sorted.
/// QString::arg puts its text at every place of a placeholder, so a translation may name one more
/// or less often than the source, but must not lose or add one.
QStringList placeholders(const QString& text) {
    static const QRegularExpression pattern(QStringLiteral("%(\\d{1,2}|n)"));
    QStringList found;
    for (auto match = pattern.globalMatch(text); match.hasNext();) {
        found << match.next().captured(0);
    }
    found.sort();
    found.removeDuplicates();
    return found;
}

} // namespace

TEST_CASE("language: the contexts of the texts and the placeholders of the translations",
          "[app][language]") {
    QFile file(QStringLiteral(STARBENCH_TRANSLATIONS_DIR "/starbench_de.ts"));
    REQUIRE(file.open(QIODevice::ReadOnly));
    QXmlStreamReader xml(&file);
    QString context;
    QString source;
    bool numerus_message = false;
    std::size_t translated = 0;
    std::vector<std::string> untranslated;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) {
            continue;
        }
        if (xml.name() == QStringLiteral("name")) {
            context = xml.readElementText();
            // A context lupdate could not resolve (an alias, a helper it does not follow): the
            // program asks for its texts under another context, so they would stay English.
            INFO("context: " << context.toStdString());
            CHECK(!context.isEmpty());
            CHECK(context != QStringLiteral("starbench::app"));
            CHECK(context != QStringLiteral("Texts"));
            CHECK((context.startsWith(QStringLiteral("starbench::app::")) ||
                   !context.contains(QStringLiteral("::"))));
        } else if (xml.name() == QStringLiteral("message")) {
            numerus_message =
                xml.attributes().value(QStringLiteral("numerus")) == QStringLiteral("yes");
        } else if (xml.name() == QStringLiteral("source")) {
            source = xml.readElementText();
        } else if (xml.name() == QStringLiteral("translation") && numerus_message) {
            // Its forms follow, each checked by itself.
            continue;
        } else if (xml.name() == QStringLiteral("translation") ||
                   xml.name() == QStringLiteral("numerusform")) {
            const bool numerus = xml.name() == QStringLiteral("numerusform");
            const QString text = xml.readElementText();
            if (text.isEmpty()) {
                untranslated.push_back(context.toStdString() + ": " + source.toStdString());
                continue;
            }
            ++translated;
            QStringList expected = placeholders(source);
            QStringList got = placeholders(text);
            // A plural form may say "one" in words instead of %n.
            if (numerus) {
                expected.removeAll(QStringLiteral("%n"));
                got.removeAll(QStringLiteral("%n"));
            }
            INFO(context.toStdString()
                 << ": " << source.toStdString() << " -> " << text.toStdString());
            CHECK(got == expected);
        }
    }
    REQUIRE(!xml.hasError());
    CHECK(translated > 0);
    // A gap is no failure, since the program shows the English text there, but it is named.
    if (!untranslated.empty()) {
        std::string list;
        for (std::size_t i = 0; i < std::min<std::size_t>(untranslated.size(), 20); ++i) {
            list += "\n  " + untranslated[i];
        }
        WARN(untranslated.size() << " texts without a German translation, the first of them:"
                                 << list);
    }
}

#endif
