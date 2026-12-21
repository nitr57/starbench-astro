<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Translations

This page holds text moved from the former documentation and is not rewritten yet.

## The graphical program

<!-- MOVED FROM docs/architecture.md 11593-11650 -->

- **Language** (`language.{h,cpp}`). Every text for the user is English in the source and goes
  through `tr()` (or `QCoreApplication::translate` with the context written out, since lupdate
  reads the context from the call and not from a constant). lupdate finds a text only where the
  literal stands in such a call: a helper that takes a `const char*` and translates it hides its
  texts, so a file whose functions are not members of a class with `Q_OBJECT` declares
  `struct Texts { Q_DECLARE_TR_FUNCTIONS(<context>) };` and calls `Texts::tr("...")`, and a text
  kept in a table is marked with `QT_TRANSLATE_NOOP`. A class is named itself in `X::tr`, not
  through a `using` alias, which lupdate does not resolve; and lupdate loses its place in the
  namespaces after a namespace-scope `constexpr std::size_t name = value;`, which is written
  `name{value}` where a `Texts::tr` follows. A translation is a Qt message file,
  `app/translations/starbench_<code>.ts`; `qt_add_translations` compiles it with lrelease into
  the resources under `:/translations`, so that it is there on every system without files beside
  the program, and its target `update_translations` runs lupdate over the sources with the
  heuristics that copy translations between contexts switched off, since the same English word
  can need different words in two windows ("Light" as a theme and as a frame). The choice is a
  setting (`appearance/language`: `system`, `en` or `de`) in Edit › Settings › Appearance;
  `main()` reads it before the first window is made and installs the program's translation and,
  where Qt is installed with them, Qt's own (`qtbase_<code>`; the packages carry none). System
  takes the first of the system's interface languages that has a translation, English where an
  earlier one is English or none has one. A change applies at the next start, as windows keep
  the texts they were made with. Numbers keep the point as the decimal separator in every
  language (`number_locale`). `language_test.cpp` checks that every translation keeps the
  placeholders (`%1`, `%n`) of its source text.
  The engine stays without Qt and its declarations English: `install_translations` hands it a
  translator (`set_declaration_translator`), which every `Process` applies to its declaration
  when it is made (`translated_declaration`: the label, summary and description of the process,
  and the labels, help, groups and units of its parameters and fixed options; identifiers are
  kept). Each process is its own context, `starbench::app::processes::<id>`. lupdate cannot read
  the engine's tables, so `engine_texts.cpp` lists their texts with `QT_TRANSLATE_NOOP`; it is
  generated, and a test fails when it differs from the declarations: run the app tests with
  `STARBENCH_WRITE_ENGINE_TEXTS=1` to rewrite it, then `update_translations`. Messages of a run,
  the command line and Python stay English; options that come from files (imported curves) are
  not translated. A process keeps the English declaration beside the translated one
  (`Process::source_declaration`), and the engine's own messages name the process by its English
  label. The commands that work on frame files (Calibration, Cosmetic Correction, Debayer, Star
  Alignment, Local Normalisation, Integration, Drizzle Integration, Plate Solve and Masters)
  declare their settings in the engine too (`starbench/frame_commands.h`), each with its
  conversion into the engine's options; their windows make a translated copy once
  (`translated_command_declaration`), under the context `starbench::app::processes::<id>` of the
  command, and `engine_texts.cpp` lists their texts after those of the processes. Drizzle
  Integration asks for the texts of the settings it takes over from Integration under
  Integration's context, so that a word both use for different things (Scale) is said in each as
  in its own command.
  The MCP server answers in English in every language (`source_texts.{h,cpp}`): the translator
  installed last, and so asked first, gives the source text of every `tr()` on a thread while a
  `SourceTexts` scope lives there. The tools run each call, and the continuations of its steps,
  in one; a step's owner asks for it (`ask_for_source_texts`), so that the session's messages
  about the step are English too. The same strings serve both: there is no second copy of a
  text. Texts stay translated where the user reads them: the console lines the tools write
  (`McpTools`), the windows, panels and models that follow an image while a call changes it (by
  the ends of their class names, unless a scope reaches everywhere), and inside a
  `TranslatedTexts` scope, which the program opens around the signals windows follow and around
  names and texts that land in a document (generated names such as "Composite", "Layer", the
  copy's name, the name of a kept part, the start of a history). Declarations made once and kept,
  such as those of the program's own commands, are made translated (`made_translated`); the
  server describes them from their English copies (`made_in_source_texts`, or the engine's
  declaration for the commands of `frame_commands.h`). Texts that only the
  server gives are English literals without `tr()` and need no translation.
