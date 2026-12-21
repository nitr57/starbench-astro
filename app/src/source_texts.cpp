// SPDX-License-Identifier: GPL-3.0-or-later

#include "source_texts.h"

#include <QCoreApplication>
#include <QObject>
#include <QTranslator>
#include <QVariant>

#include <algorithm>
#include <array>
#include <string_view>

namespace starbench::app {

namespace {

/// The depth of the SourceTexts scopes on this thread; 0 while texts are translated.
thread_local int depth = 0;
/// The depth of those among them that reach everywhere.
thread_local int everywhere_depth = 0;

/// The property of an owner that asks for source texts.
constexpr const char* source_texts_property = "starbench_source_texts";

/// The context of texts that stay translated inside a scope: the console's lines about MCP
/// calls, which the tools write for the user.
constexpr std::string_view console_context = "starbench::app::McpTools";

/// The ends of the names of the classes whose texts stay translated inside a scope that does not
/// reach everywhere: windows, panels and their models, which follow the signals of an image that
/// an MCP call changes and build their texts while it runs.
constexpr std::array<std::string_view, 21> interface_suffixes{
    "Window", "Windows", "Panel",  "Model",   "View",        "Plot",       "Bar",
    "Dialog", "Editor",  "Box",    "Strip",   "Picture",     "Background", "Buttons",
    "Form",   "Dock",    "Header", "Preview", "Arrangement", "Line",       "Overlay"};

/// Whether texts of the context stay translated inside the scopes there are now.
bool stays_translated(std::string_view context) {
    if (context == console_context) {
        return true;
    }
    return everywhere_depth == 0 &&
           std::any_of(interface_suffixes.begin(), interface_suffixes.end(),
                       [context](std::string_view suffix) { return context.ends_with(suffix); });
}

/// Asked first: the source text inside a scope, nothing (the next translator's) outside one.
class SourceTextTranslator final : public QTranslator {
  public:
    using QTranslator::QTranslator;

    [[nodiscard]] bool isEmpty() const override { return false; }

    [[nodiscard]] QString translate(const char* context, const char* source,
                                    const char* /*disambiguation*/, int /*n*/) const override {
        if (depth == 0 || source == nullptr || (context != nullptr && stays_translated(context))) {
            return {};
        }
        // A null text would let the next translator answer; an empty source stays empty.
        const QString text = QString::fromUtf8(source);
        return text.isNull() ? QString(QLatin1String("")) : text;
    }
};

} // namespace

SourceTexts::SourceTexts(bool on, Reach reach)
    : on_(on), everywhere_(on && reach == Reach::everywhere) {
    if (on_) {
        ++depth;
    }
    if (everywhere_) {
        ++everywhere_depth;
    }
}

SourceTexts::~SourceTexts() {
    if (on_) {
        --depth;
    }
    if (everywhere_) {
        --everywhere_depth;
    }
}

bool SourceTexts::active() noexcept { return depth > 0; }

TranslatedTexts::TranslatedTexts() : saved_(depth), saved_everywhere_(everywhere_depth) {
    depth = 0;
    everywhere_depth = 0;
}

TranslatedTexts::~TranslatedTexts() {
    depth = saved_;
    everywhere_depth = saved_everywhere_;
}

void ask_for_source_texts(QObject& owner) { owner.setProperty(source_texts_property, true); }

bool wants_source_texts(const QObject* owner) {
    return owner != nullptr && owner->property(source_texts_property).toBool();
}

QTranslator* install_source_text_translator(QCoreApplication& application) {
    auto* translator = new SourceTextTranslator(&application);
    QCoreApplication::installTranslator(translator);
    return translator;
}

} // namespace starbench::app
