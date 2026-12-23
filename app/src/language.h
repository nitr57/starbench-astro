// SPDX-License-Identifier: GPL-3.0-or-later

// The language of the program's texts. Every text for the user is written in English in the
// source and goes through tr(); a translation is a Qt message file (app/translations/
// starbench_<language>.ts), compiled by the build and carried in the program's resources under
// :/translations, so that it is there on every system without files beside the program. The
// user chooses in Edit › Settings › Appearance: the system's language, where a translation for
// it exists, or one of the languages explicitly. The choice applies at the next start, since
// windows that exist keep the texts they were built with.

#pragma once

#include <QString>
#include <QStringList>

#include <starbench/process_declaration.h>

#include <string>
#include <string_view>

class QCoreApplication;
class QTranslator;

namespace starbench::app {

/// The language the user chose.
enum class Language {
    /// The first of the system's interface languages that the program has a translation for,
    /// English otherwise.
    system,
    english,
    german,
};

inline constexpr Language default_language = Language::system;

/// The key under which a choice is stored ("system", "en", "de"), and back; an unknown key is
/// the default.
[[nodiscard]] QString language_key(Language language);
[[nodiscard]] Language language_of_key(const QString& key);

/// The name of a language in that language ("English", "Deutsch"), as a list of languages shows
/// it, so that a user who cannot read the current one finds their own.
[[nodiscard]] QString language_name(Language language);

/// The code of the translation to use ("de"), or an empty text for the English of the source.
/// system_languages are the system's interface languages in order of preference, as
/// QLocale::uiLanguages gives them ("de-DE", "en-US", ...); only Language::system looks at them.
[[nodiscard]] QString translation_code(Language language, const QStringList& system_languages);

/// The language whose texts the program shows for a choice on this system: English or one of
/// the translations.
[[nodiscard]] Language language_in_use(Language language, const QStringList& system_languages);

/// Installs Qt's own translation for a language code ("de"), the texts of the standard buttons and
/// of Qt's dialogs, from its file qtbase_<code>.qm in folder. The packages carry the German one
/// (cmake/StarbenchDeployQt.cmake). Returns the translator, which the application owns, or null
/// when the file is not there; Qt's texts then stay English.
QTranslator* install_qt_translation(QCoreApplication& application, const QString& code,
                                    const QString& folder);

/// Installs the translations for the choice on the application, the program's own and, where its
/// file is found, Qt's (install_qt_translation). Call it once, before the first
/// window is made and before the first process of the engine is asked for, whose declaration
/// texts it translates as well (starbench::set_declaration_translator). Returns whether the
/// program's translation was found and installed; nothing is installed for English.
bool install_translations(QCoreApplication& application, Language language);

/// The context of the translations of the texts of the engine's process process in
/// engine_texts.cpp, such as "starbench::app::processes::invert".
[[nodiscard]] std::string engine_text_context(std::string_view process);

/// text of the engine's process (or command) process in the user's language: its translation
/// under engine_text_context(process), also inside a SourceTexts scope. The translator of the
/// engine's declarations (starbench::set_declaration_translator).
[[nodiscard]] std::string translated_engine_text(std::string_view process, std::string_view text);

/// A declaration of a command that works on frame files (starbench/frame_commands.h) in the
/// user's language, its texts translated as those of the engine's processes are
/// (starbench::translated_frame_command with translated_engine_text). The windows make it once
/// and keep it.
[[nodiscard]] ProcessDeclaration
translated_command_declaration(const ProcessDeclaration& declaration);

/// The source of engine_texts.cpp: every text the declarations of the engine's processes and of
/// the commands that work on frame files show a user, each process's or command's under its
/// context, in the form lupdate reads. A test compares it with the file and writes it where asked
/// to (see docs/developer/translations.md).
[[nodiscard]] std::string engine_texts_source();

} // namespace starbench::app
