<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Writing the documentation

For everyone who writes or changes a page under `docs/`. The documentation is plain Markdown in
English, read in the repository as it is; no generator turns it into a site.

## Where a page belongs

| Folder | What stands there |
|---|---|
| `docs/user/` | How the program is used: windows, layers, selections, settings |
| `docs/processes/` | One page per process, named by its identifier: `docs/processes/<identifier>.md` |
| `docs/procedures/` | The commands that work on lists of frames, each by its identifier, and further procedures that are no processes |
| `docs/methods/` | Mathematics behind the processes and procedures; most of it is shared by several |
| `docs/formats/` | The files Starbench reads and writes |
| `docs/developer/` | How the program is built, for those who change it |

The command line, Python and scripts have a page each directly in `docs/`, and so have the legal
documents: [Licensing](../licensing.md), [Distribution review of bundled data](../data-licences.md),
[Provenance](../provenance.md) and [Privacy and support](../privacy.md). Every folder has an index,
its `README.md`, which links to every page of the folder. A new page gets its line there in the same
change. A subject is described in one place, and other pages link to it.

## What every page keeps to

- **The code is the source of truth.** A page says what the code does today, checked by reading the
  code and not taken from memory or from an older page. A figure that no test and no comment of the
  code states does not go onto a page. No check enforces this. The one exception is the page
  [Recorded figures](recorded-figures.md), which keeps figures of the former documentation and says
  so.
- **A section on accuracy** says only what a test asserts, and names the file of the test. What a test
  prints without checking it is not a bound.
- **A help text that is wrong** stays in the generated table, which repeats the declaration word for
  word. The text of the page says what the code does, and the help text is corrected in the code.
- **Formulas show where they come from.** Under each stands the file and function that computes it,
  and the source it was taken from or the reason Starbench has for it. The
  [process page template](templates/process.md#formulas-and-their-two-lines) gives the exact form. After
  `Starbench's choice:` stands a reason that the code gives, or the words "the code gives no reason".
- **Names of outside programs** appear only under a heading `Sources`, and never on pages for users.
  Programs that Starbench itself starts are the exception: they are named as Starbench names them,
  on the pages of their bridges, which are called `<task> (<program>)`, on
  [External tools](../user/external-tools.md) and the [index of the user pages](../user/README.md),
  and where a text of Starbench on another page names them, such as the help of a parameter in a
  generated table. A page may also link to the page of a bridge by its title, which names the program,
  in `See also` and `Used by:`. It says nothing of its own about the program there.
- **No comparisons** with another program or library, neither of results nor of behaviour.
- **Protected statements** on licences, data, services and consent are moved word for word, never
  reworded. A change to one needs the word of the project owner. No sentence beside one corrects,
  limits or explains it. Whoever finds that it disagrees with the code tells the project owner.
- **Outside texts** are not taken over, not even closely reworded. A method is explained in our own
  words and its source cited; see [Provenance](../provenance.md).
- **Examples** hold no real paths, names or observing sites; see
  [Privacy and support](../privacy.md). Write a home folder as `~/`: the check before a release
  (`packaging/compliance.py`) reports a path under `/home/`, `/Users/` or `C:\Users\` in which a
  name and a further slash follow, an invented name too.
- The first line is the SPDX comment, followed by an empty line and the title, the only heading of
  the first level.

## Templates

- [Process page](templates/process.md), with the variant for a preprocessing command
- [Method page](templates/method.md)
- [Bridge page](templates/bridge.md)
- [User page](templates/user.md) and [format page](templates/format.md), of whose sections a page
  takes those it needs

## The state of a page

A page is in one of three states, and `docs.structure` checks that it says which:

| State | Line directly under the title | What it holds |
|---|---|---|
| Not written | `This page is not written yet.` | The headings of its template. Generated blocks do not count as text |
| Moved text | `This page holds text moved from the former documentation and is not rewritten yet.` | Text of the former documents, each piece under its origin mark, `<!-- MOVED FROM <file> <lines> -->` |
| Written | neither | Text of its own |

In the header line and the line `Used by:`, `not written yet` marks what is still to be filled in.
Whoever writes a page takes each origin mark away with the text under it, and the line under the
title with the last one. A written page then has nothing left of its skeleton: no origin mark, no
`not written yet`, no section without text (a generated block is enough for `Parameters` and `GPU`)
and none of the places in angle brackets of its template. Such a place may remain inside a generated
block, and it and the words `not written yet` inside a protected statement of either class, which can
hold the same words.

A page has no HTML comments other than the SPDX line, origin marks and the markers of generated
blocks.

## Generated blocks

The section `Parameters` of a process page, a bridge page or a page of a preprocessing command holds
a pair of markers with the identifier of the page:

```markdown
<!-- BEGIN GENERATED PARAMETERS <identifier> -->
<!-- END GENERATED PARAMETERS <identifier> -->
```

The section `GPU` of a process page holds a second pair, which says `GPU` in place of `PARAMETERS`.
Pages of bridges and of preprocessing commands have none: their declarations do not say what can run
on a GPU, so that section is written by hand.

The pages of Calibration and Debayer hold a further pair in the section `Parameters`, which says
`PREPROCESSING`: a table of the settings that act otherwise in a run of Preprocessing, from
`settings_in_run` in `engine/src/preprocessing/preprocessing_settings.cpp`. The check of a run warns by
the same list.

What stands between two markers is generated from the declaration in the code, with the help texts
word for word. Do not write there by hand; notes go below the block. The table leaves out, and the
page says below it where a reader needs it:

- the options of a list that the program puts together when it runs, such as imported curves or the
  versions of an installed tool; the table names the command that prints them;
- the examples of a text of which one has several lines, and those of point lists;
  `starbench-cli describe` prints them;
- the names, functions and operators of a text in a language of its own, as Pixel Math has.

The column `Used when` holds the whole condition: that of the parameter and those of the parameters
it names. For a preprocessing command, a paragraph above the table says where its names and defaults
hold and that other ways to run the command can differ; the page names the differences.

The block `GPU` says which paths there are and how far their results may differ. When the program
takes which path is written by hand below it.

After a change to a declaration, this writes the blocks anew:

```sh
cmake --build <build folder> --target update_documentation
```

A new process or command needs its page first, made from its template and linked from the index of
the folder. The text of the blocks is made by `tests/docs/declaration_blocks.cpp`.

## Checks

The checks are tests of the build. All but `docs.parameters` and `docs.process_coverage` need the
Python interface (`STARBENCH_WITH_PYTHON`):

```sh
ctest --preset dev -R '^docs\.'
```

Each check written in Python also runs without a build, for example
`python3 tests/docs/check_docs.py links`.

| Test | What it checks |
|---|---|
| `docs.links` | Relative links and images lead to files, and every reference link has one definition, which is used |
| `docs.anchors` | The `#fragment` of a link names a heading of its target; in a file that is not Markdown it is a line, `#L12` |
| `docs.source_references` | Documents named in the code, the build files and the texts of the program exist, and a section named beside a page of `docs/` is a heading of it, or beside `docs/architecture.md` a row of its table of former sections. "The README" and "the architecture document" without a file name are reported. It does not notice "the documentation", nor a file that exists and no longer holds what the text says of it |
| `docs.code_references` | The file of a line `Code:` exists and has the functions and types the line names; the sources a page uses and those it lists are the same; paths of the repository in backticks exist. A name counts only where it stands outside comments and strings of the file. After a displayed formula the line `Code:` and the one on its source or reason follow before the next heading, and `Starbench's choice:` and `Starbench's derivation:` are followed by words. It does not notice a name that the file only calls, or a formula that has no lines of its own while a later one under the same heading has them |
| `docs.checker` | The names of `restricted_names` in `tests/credits_test.cpp` stand in citations only, or nowhere; and wording that compares, such as "like", "as in" or "faster than", is reported beside the name of another program. Programs of the class `other` in `programs.tsv` stand under `Sources` only on the pages of processes and methods, and nowhere on pages for users. Outside `docs/developer/` and `docs/architecture.md`, a link to the page of a bridge has its title as its text and stands in `See also` or `Used by:`. Of `CHANGELOG.md` it reads the topmost version for comparisons; older entries are not edited. It does not check where the programs that Starbench starts are named, nor any program on the other pages |
| `docs.protected_blocks` | Protected statements stand unchanged where they belong, visible to the reader, as whole sentences and with the same links |
| `docs.structure` | The state of a page; its first line, title, headings of the template and markers; no other HTML comments; Markdown escapes and `\operatorname` in [formulas](templates/process.md#formulas-and-their-two-lines); its entry in the index, with its title and, for a process, its group of the menu, whether or not text follows the link |
| `docs.parameters` | The generated blocks say what the declarations in the code say |
| `docs.process_coverage` | Every process and every preprocessing command has its page with its title and markers, linked from the index, and no page stands for a process or a command that does not exist |
| `docs.checker_selftest` | The checks written in Python find what is wrong in the small examples of `tests/docs/fixtures` |

Three tables hold what the checks have to know. Whoever writes a page edits only the files of its
folder:

- `tests/docs/allowances/<folder>.tsv`: the exceptions, each with its reason ([how an entry
  looks](../../tests/docs/allowances/README.md)). An entry that is no longer needed is reported too.
  `check_docs.py --entries checker` prints the entries the reported wording would need.
- `tests/docs/protected/<folder>.tsv`: the protected statements ([what the columns
  mean](../../tests/docs/protected/README.md)). The rows of class B are a list for reading, which no
  test enforces, but their words are the project owner's as well.
- `tests/docs/programs.tsv`: the names of outside programs, scripts and libraries that
  `docs.checker` knows. A page that names one for the first time adds it there. The check asks for
  the name where a page other than the legal documents gives an address of the program on GitHub or
  GitLab, and where `tests/credits_test.cpp` credits its work. Any other name that is missing it does
  not notice. The names of the class `restricted` have to be those of `restricted_names` in
  `tests/credits_test.cpp`.

For the documents directly in `docs/` and at the top of the repository, the file is `documents.tsv`.

## The list of changes

`CHANGELOG.md` at the top of the repository lists what each version added, changed and fixed for
users. Its form is that of Keep a Changelog:

- First come the changes not yet in a published version, under `## [Unreleased]`. The section is left
  out when there are none.
- Then comes one section for each published version, the newest first, headed
  `## [<version>] - <date>`.
- A section has groups: `### Added`, `### Changed`, `### Deprecated`, `### Removed`, `### Fixed` and
  `### Security`, of which it takes those it needs.
- An entry is `- ` with plain sentences for users, without links. Its further lines are indented by two
  spaces. No line is longer than 100 characters.

A change goes under Unreleased when it is made. Every version gets its section: publishing renames
Unreleased to the new version with its date and raises the version in the top-level `CMakeLists.txt`
in the same commit.

`app/tests/whats_new_test.cpp` fails when

- the first published section is not the version of the program, so when one of the two steps is
  missing;
- Unreleased is not first, or a section has no entry;
- a line is too long, or the file leaves the form. `app/src/whats_new.cpp` reads it and names the first
  line that does not fit.

The file is a resource of the program; the What's
New tab shows it as headings and lists: the unreleased changes first, under a heading that
says they are in this build and not yet in a published version, then the section of the
running version, marked "this version", then the older ones. Nothing shows by itself after an
update.

## See also

- [Testing](testing.md)
- [Process declarations](process-declarations.md)
- [Provenance](../provenance.md)
