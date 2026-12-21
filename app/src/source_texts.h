// SPDX-License-Identifier: GPL-3.0-or-later

// Texts in the English of the source while the program shows another language: everything the
// MCP server gives out (mcp_tools.h) is English, whatever language the user chose, since the
// assistants that read it are addressed in English and the tool descriptions are English.
//
// One mechanism, not a second copy of each text: while a SourceTexts lives on a thread, tr() and
// QCoreApplication::translate on that thread give the source text, through a translator that
// install_source_text_translator installs in front of the program's own. The texts of the
// context starbench::app::McpTools, the console's lines about MCP calls, which the tools write
// for the user, stay translated, and so do those of windows, panels and their models (classes
// named ...Window, ...Panel, ...Model and the like), which follow the signals of an image while a
// call changes it; a scope that reaches everywhere gives theirs in English too, for the few texts
// of such classes that the server gives out. Code that builds a text for the MCP server builds it
// inside a scope (McpTools runs every call in one); a scope does not span the making of names that
// land in a document, such as the default names of layers (TranslatedTexts). A step that an
// MCP call runs on an image (image_session.h) builds its messages and refusals so when its owner
// asks for source texts (ask_for_source_texts). The texts of the engine's process declarations
// come from Process::source_declaration instead.

#pragma once

#include <QString>

class QCoreApplication;
class QObject;
class QTranslator;

namespace starbench::app {

/// Gives the source texts on this thread while it lives (when on is true); scopes nest.
class SourceTexts {
  public:
    /// How far a scope reaches: the classes that are no windows, panels or models, or every
    /// class but McpTools.
    enum class Reach { server, everywhere };

    explicit SourceTexts(bool on = true, Reach reach = Reach::server);
    ~SourceTexts();
    SourceTexts(const SourceTexts&) = delete;
    SourceTexts& operator=(const SourceTexts&) = delete;
    SourceTexts(SourceTexts&&) = delete;
    SourceTexts& operator=(SourceTexts&&) = delete;

    /// Whether texts are given in the source's English on this thread now.
    [[nodiscard]] static bool active() noexcept;

  private:
    bool on_;
    bool everywhere_;
};

/// Translates again on this thread while it lives, inside a SourceTexts scope: around the
/// emission of signals that windows follow and around names that land in a document.
class TranslatedTexts {
  public:
    TranslatedTexts();
    ~TranslatedTexts();
    TranslatedTexts(const TranslatedTexts&) = delete;
    TranslatedTexts& operator=(const TranslatedTexts&) = delete;
    TranslatedTexts(TranslatedTexts&&) = delete;
    TranslatedTexts& operator=(TranslatedTexts&&) = delete;

  private:
    int saved_;
    int saved_everywhere_;
};

/// What make() returns, made with the texts in the user's language also inside a SourceTexts
/// scope: for what is made once and kept, such as the declarations of the program's own commands.
template <typename Make> [[nodiscard]] auto made_translated(Make make) {
    const TranslatedTexts translated;
    return make();
}

/// What make() returns, made with the source texts: the English copy of such a declaration for
/// the MCP server.
template <typename Make> [[nodiscard]] auto made_in_source_texts(Make make) {
    const SourceTexts english;
    return make();
}

/// Generated descriptions of what an image came from are kept in the user's language for
/// the history panel and in English for MCP. Names supplied by the user stay verbatim.
struct ImageOrigin {
    QString shown;
    QString english;

    template <typename Make> static ImageOrigin from(Make make) {
        const TranslatedTexts translated;
        const QString shown = make();
        const SourceTexts source(true, SourceTexts::Reach::everywhere);
        return {shown, make()};
    }
};

/// Marks owner (an MCP call) as one for which the texts of its steps are source texts.
void ask_for_source_texts(QObject& owner);
/// Whether owner asked for source texts; false for null.
[[nodiscard]] bool wants_source_texts(const QObject* owner);

/// Installs the translator that gives source texts inside a SourceTexts scope; it must come after
/// every other translator, since the translator installed last is asked first. Once per
/// application; install_translations calls it. Returns it, owned by the application.
QTranslator* install_source_text_translator(QCoreApplication& application);

} // namespace starbench::app
