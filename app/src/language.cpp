// SPDX-License-Identifier: GPL-3.0-or-later

#include "language.h"

#include "source_texts.h"

#include <QCoreApplication>
#include <QLatin1String>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

#include <starbench/frame_commands.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/process.h>

#include <array>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace starbench::app {

namespace {

/// The languages with their keys, which are also the codes of their translations and the
/// language part of the system's language tags.
struct Known {
    Language language;
    const char* code;
};

constexpr std::array<Known, 2> known_languages{{
    {Language::english, "en"},
    {Language::german, "de"},
}};

/// The language part of a tag: "de" of "de-DE", "de_AT" or "de".
QString language_part(const QString& tag) {
    qsizetype end = 0;
    while (end < tag.size() && tag[end] != QLatin1Char('-') && tag[end] != QLatin1Char('_')) {
        ++end;
    }
    return tag.left(end).toLower();
}

} // namespace

QString language_key(Language language) {
    for (const Known& known : known_languages) {
        if (known.language == language) {
            return QString::fromLatin1(known.code);
        }
    }
    return QStringLiteral("system");
}

Language language_of_key(const QString& key) {
    for (const Known& known : known_languages) {
        if (key == QLatin1String(known.code)) {
            return known.language;
        }
    }
    return default_language;
}

QString language_name(Language language) {
    switch (language) {
    case Language::english:
        return QStringLiteral("English");
    case Language::german:
        return QStringLiteral("Deutsch");
    case Language::system:
        break;
    }
    return QString();
}

Language language_in_use(Language language, const QStringList& system_languages) {
    if (language != Language::system) {
        return language;
    }
    // The first language the user's system prefers that the program has texts in; one the
    // program lacks is passed over, so that a system set to French, then German, shows German.
    for (const QString& tag : system_languages) {
        const Language found = language_of_key(language_part(tag));
        if (found != Language::system) {
            return found;
        }
    }
    return Language::english;
}

QString translation_code(Language language, const QStringList& system_languages) {
    const Language in_use = language_in_use(language, system_languages);
    return in_use == Language::english ? QString() : language_key(in_use);
}

QTranslator* install_qt_translation(QCoreApplication& application, const QString& code,
                                    const QString& folder) {
    auto* translator = new QTranslator(&application);
    if (!translator->load(QStringLiteral("qtbase_") + code, folder)) {
        delete translator;
        return nullptr;
    }
    QCoreApplication::installTranslator(translator);
    return translator;
}

bool install_translations(QCoreApplication& application, Language language) {
    const QString code = translation_code(language, QLocale::system().uiLanguages());
    if (code.isEmpty()) {
        return false;
    }
    // Qt's own texts first, so that the program's take precedence where both have one (the
    // translator installed last is asked first).
    install_qt_translation(application, code, QLibraryInfo::path(QLibraryInfo::TranslationsPath));
    auto* own = new QTranslator(&application);
    if (!own->load(QStringLiteral(":/translations/starbench_") + code)) {
        delete own;
        return false;
    }
    QCoreApplication::installTranslator(own);
    // Last, so that it is asked first: the English of the source for the MCP server.
    install_source_text_translator(application);
    // The labels, help and options of the engine's processes, under the context
    // engine_text_context gives them in engine_texts.cpp.
    starbench::set_declaration_translator(translated_engine_text);
    return true;
}

std::string engine_text_context(std::string_view process) {
    return "starbench::app::processes::" + std::string(process);
}

std::string translated_engine_text(std::string_view process, std::string_view text) {
    const std::string context = engine_text_context(process);
    const std::string source(text);
    // A process made during an MCP call is the program's as any other: its declaration is
    // translated (the server takes Process::source_declaration).
    const TranslatedTexts translated;
    return QCoreApplication::translate(context.c_str(), source.c_str()).toStdString();
}

ProcessDeclaration translated_command_declaration(const ProcessDeclaration& declaration) {
    return translated_frame_command(declaration, translated_engine_text);
}

namespace {

/// text as a C++ string literal.
std::string literal(std::string_view text) {
    std::string result = "\"";
    for (const char c : text) {
        switch (c) {
        case '\\':
            result += "\\\\";
            break;
        case '"':
            result += "\\\"";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\t':
            result += "\\t";
            break;
        default:
            result += c;
        }
    }
    return result + "\"";
}

} // namespace

std::string engine_texts_source() {
    std::string source =
        "// SPDX-License-Identifier: GPL-3.0-or-later\n"
        "\n"
        "// The texts of the engine's process declarations and of the commands that work on\n"
        "// frame files, for lupdate: the program asks for their translations when it makes\n"
        "// the processes and the commands' forms (language.cpp). Made by\n"
        "// engine_texts_source; do not edit, see docs/developer/translations.md.\n"
        "\n"
        "// clang-format off\n"
        "\n"
        "#include <QtGlobal>\n"
        "\n"
        "namespace {\n"
        "\n"
        "[[maybe_unused]] const char* const engine_texts[] = {\n";
    // The texts written for each context.
    std::map<std::string, std::set<std::string, std::less<>>> written;
    for (const starbench::Process* process : starbench::all_processes()) {
        const std::string& identifier = process->declaration().identifier;
        const std::string context = literal(engine_text_context(identifier));
        source += "    // " + identifier + "\n";
        std::set<std::string, std::less<>> seen;
        static_cast<void>(starbench::translated_declaration(
            process->declaration(), [&](std::string_view, std::string_view text) {
                if (seen.insert(std::string(text)).second) {
                    written[context].insert(std::string(text));
                    source += "    QT_TRANSLATE_NOOP(" + context + ", " + literal(text) + "),\n";
                }
                return std::string(text);
            }));
    }
    // The commands that work on frame files, each with the texts it is asked for under its own
    // context: Drizzle Integration asks for those it takes over from Integration under
    // Integration's.
    for (const starbench::ProcessDeclaration* declaration :
         starbench::frame_command_declarations()) {
        const std::string& identifier = declaration->identifier;
        const std::string context = literal(engine_text_context(identifier));
        source += "    // " + identifier + "\n";
        std::set<std::string, std::less<>> seen;
        static_cast<void>(starbench::translated_frame_command(
            *declaration, [&](std::string_view process, std::string_view text) {
                if (process == identifier && seen.insert(std::string(text)).second) {
                    written[context].insert(std::string(text));
                    source += "    QT_TRANSLATE_NOOP(" + context + ", " + literal(text) + "),\n";
                }
                return std::string(text);
            }));
    }
    // The settings of the processes of Preprocessing whose declarations are no command's (Frame
    // Review, Combine Channels) or add to one (Integration's rejection by count), under the
    // context of the process: the texts not written above.
    for (const starbench::preprocessing::ProcessId id :
         starbench::preprocessing::all_process_ids()) {
        const starbench::ProcessDeclaration& declaration =
            starbench::preprocessing::process_declaration(id);
        const std::string& identifier = declaration.identifier;
        const std::string context = literal(engine_text_context(identifier));
        std::string texts;
        static_cast<void>(starbench::translated_frame_command(
            declaration, [&](std::string_view process, std::string_view text) {
                if (process == identifier && written[context].insert(std::string(text)).second) {
                    texts += "    QT_TRANSLATE_NOOP(" + context + ", " + literal(text) + "),\n";
                }
                return std::string(text);
            }));
        if (!texts.empty()) {
            source += "    // " + identifier + " in Preprocessing\n" + texts;
        }
    }
    source += "};\n"
              "\n"
              "} // namespace\n";
    return source;
}

} // namespace starbench::app
