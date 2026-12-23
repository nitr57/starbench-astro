<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Translations

The graphical program shows its texts in English or in German. Every text stands in the source in
English, and a translation replaces it while the program runs. This page says how a text gets
translated, how the translation file is kept up to date, and how a language is added.

## Files

| File | What it does |
|---|---|
| `app/translations/starbench_de.ts` | the German translation |
| `app/src/language.h`, `app/src/language.cpp` | the languages, the choice among them, installing a translation, the texts of the engine |
| `app/src/source_texts.h`, `app/src/source_texts.cpp` | English texts for the MCP server while the program shows another language |
| `app/src/engine_texts.cpp` | the texts of the engine's declarations in a form that Qt's tool reads; generated |
| `app/src/numbers.h` | `number_locale`, the form of numbers |
| `app/CMakeLists.txt` | the list of translation files and the options of the tools |
| `app/tests/language_test.cpp` | the tests |

## What is translated

- The texts of the graphical program, and in it the labels, help texts, groups and units of the
  engine's processes and of the commands that work on lists of frames.
- Not translated are the command line, Python, the messages of a run from the engine, and options that
  come from files, such as imported curves.
- Identifiers of processes, parameters and options stay as they are in every language.
- Numbers keep the point as the decimal separator in every language (`number_locale`).

## How it works

A translation is a Qt message file,
`app/translations/starbench_<code>.ts`; `qt_add_translations` compiles it with lrelease into
the resources under `:/translations`, so that it is there on every system without files beside
the program, and its target `update_translations` runs lupdate over the sources with the
heuristics that copy translations between contexts switched off, since the same English word
can need different words in two windows ("Light" as a theme and as a frame). The choice is a
setting (`appearance/language`: `system`, `en` or `de`) in Edit › Settings › Appearance;
`main()` reads it before the first window is made and installs the program's translation and,
where Qt is installed with them, Qt's own (`qtbase_<code>`; the packages carry none).

Qt's own translation (`qtbase_<code>.qm`) holds the texts of the standard buttons, such as Cancel and
Save, and of Qt's dialogs. `install_qt_translation` loads it from the folder that Qt names for its
translations. A package carries the German one if the list of Qt sources names its archive
([Packaging](packaging.md#packages)); on Debian and Ubuntu it is in the package
`qt6-translations-l10n`. Without the file those texts stay English, and the program gives no message.

With `system` the program takes the first of the system's interface languages that it has, where
English counts as one, and English when it has none of them (`language_in_use`). A change takes effect at
the next start, because the windows keep the texts they were made with.

After a change of the texts in the source, `cmake --build <build folder> --target update_translations`
brings the file up to date. New texts come in without a translation, and texts that no longer exist
are taken out. Qt Linguist or a text editor fills in the new ones.

`-DSTARBENCH_WITH_TRANSLATIONS=OFF` builds a program whose own texts are English only and needs no
Linguist tools. Standard buttons can still be translated where Qt is installed with its
translations.

## Writing a text in the source

lupdate reads the source; it does not run it. It finds a text only where the literal stands in the
call:

- In a class with `Q_OBJECT`, write `tr("...")`.
- In other files, declare `struct Texts { Q_DECLARE_TR_FUNCTIONS(<context>) };` and write
  `Texts::tr("...")`. `app/src/whats_new.cpp` is an example.
- With `QCoreApplication::translate`, write the context out as a literal too.
- Mark a text that is kept in a table with `QT_TRANSLATE_NOOP`.
- A function that takes a `const char*` and translates it hides its texts from the tool.
- Name the class itself in `X::tr`, not an alias made with `using`.
- Write a constant at namespace scope as `constexpr std::size_t name{value};`, not with `=`, where a
  `Texts::tr` follows. After the other form lupdate loses its place in the namespaces.

A text the tool puts into a wrong context stays English in the program. The test of the contexts, see
[below](#what-the-tests-check), finds the usual cases.

## Texts of the engine

The engine does not use Qt, and its declarations are English. `install_translations` hands it a
translator (`set_declaration_translator`). Each `Process` applies it to its declaration when it is made
(`translated_declaration`). `Process::source_declaration` keeps the English one, and the engine names a
process by it in its messages. See [Process declarations](process-declarations.md).

The commands on lists of frames declare their settings in
`engine/include/starbench/frame_commands.h`. The windows make a translated copy of a declaration with
`translated_command_declaration`.

Each process and each command is a context of its own, `starbench::app::processes::<identifier>`.
Drizzle Integration asks for the settings it takes over from Integration under the context of
Integration, so a word that the two use for different things can be translated differently.

lupdate cannot read the declarations. `engine_texts_source` writes their texts to
`app/src/engine_texts.cpp`: those of the processes, then those of the commands, then the settings that
only [Preprocessing](preprocessing.md) has. After a change to a text of a declaration, write the file
anew and then update the translations:

```sh
STARBENCH_WRITE_ENGINE_TEXTS=1 ctest --preset dev -R '^app\.language: engine_texts'
cmake --build --preset dev --target update_translations
```

A test fails while the file is out of date.

## Texts for the MCP server

The [MCP server](mcp-server.md) answers in English whatever language the program shows. There is no
second copy of the texts:

- While a `SourceTexts` scope lives on a thread, `tr()` gives the text of the source there. The server
  runs each call in one.
- Inside it, the console lines that the server's tools write for the user stay translated, and so do
  the texts of windows, panels and their models. `SourceTexts::Reach::everywhere` takes in the windows,
  panels and models too.
- A `TranslatedTexts` scope switches back, around names that land in a document and around signals
  that windows follow.
- A step that outlives its call builds its messages in English when its owner asked for that
  (`ask_for_source_texts`).
- A declaration that is made once and kept is made with `made_translated`; `made_in_source_texts`
  makes the English copy for the server.

A text that only the server gives is an English literal without `tr()`.

## Adding a language

1. In `app/src/language.h` add a value to `Language`. In `app/src/language.cpp` add it with its code to
   `known_languages` and with its own name to `language_name`. The code is the key in the settings, the
   language part of the system's language tags and the end of the file name.
2. Add `translations/starbench_<code>.ts` to `TS_FILES` in `app/CMakeLists.txt`.
3. Add the language to the list in `app/src/appearance_panel.cpp`, which fills the choice in Edit ›
   Settings › Appearance.
4. Run the target `update_translations`, which writes the file, and fill in the translations with Qt
   Linguist or a text editor.
5. Let the packages carry Qt's translation of the language too: `cmake/StarbenchDeployQt.cmake` copies
   the file, and `cmake/StarbenchPackageFinish.cmake` knows it by its name.
6. In `app/tests/language_test.cpp`, extend the tests of the keys and of the choice, which count the
   languages, and the tests that read the German file.

## What the tests check

`app/tests/language_test.cpp`:

- The keys of the choices, and which language a choice comes to for a list of system languages.
- The choice in the settings: stored, restored by Cancel, shown again.
- `translated_declaration` changes every text a user reads and no identifier.
- `app/src/engine_texts.cpp` holds what the declarations say now.
- The German file is in the resources and translates samples of the program and of the engine.
- The standard buttons are German with Qt's own translation and English without it. The first part is
  skipped where Qt is installed without its translations.
- Every translation has the placeholders of its source text, `%1` to `%99` and `%n`, but may repeat one
  more or less often. A plural form may leave out `%n`.
- No text stands in an empty context or in one that lupdate could not resolve.

An entry without a translation is no failure: the program then shows the English text. The test gives
the number of such entries and names the first 20 in a warning, which `ctest -V` shows.
`app/tests/mcp_tools_test.cpp` checks that the server answers in English while the program is in
German.

## See also

- [Process declarations](process-declarations.md)
- [Building](building.md)
- [Testing](testing.md)
