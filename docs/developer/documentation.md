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
| `docs/methods/` | Mathematics that several processes or procedures share |
| `docs/formats/` | The files Starbench reads and writes |
| `docs/developer/` | How the program is built, for those who change it |

The command line, Python and scripts have a page each directly in `docs/`, and so have the legal
documents: [Licensing](../licensing.md), [Distribution review of bundled data](../data-licences.md),
[Provenance](../provenance.md) and [Privacy and support](../privacy.md). Every folder has an index,
its `README.md`, which links to every page of the folder. A new page gets its line there in the same
change. A subject is described in one place, and other pages link to it.

## What every page keeps to

- **The code is the source of truth.** A page says what the code does today, checked by reading the
  code and not taken from memory or from an older page.
- **Formulas show where they come from.** Under each stands the file and function that computes it,
  and the source it was taken from or the reason Starbench has for it. The
  [process page template](templates/process.md#formulas-and-their-two-lines) gives the exact form.
- **Names of outside programs** appear only under a heading `Sources`, and never on pages for users.
  Programs that Starbench itself starts are the exception: they are named as Starbench names them,
  on the pages of their bridges, which are called `<task> (<program>)`, and where a text of
  Starbench on another page names them, such as the help of a parameter in a generated table.
- **No comparisons** with another program or library, neither of results nor of behaviour.
- **Protected statements** on licences, data, services and consent are moved word for word, never
  reworded. A change to one needs the word of the project owner.
- **Outside texts** are not taken over, not even closely reworded. A method is explained in our own
  words and its source cited; see [Provenance](../provenance.md).
- **Examples** hold no real paths, names or observing sites; see
  [Privacy and support](../privacy.md).
- The first line is the SPDX comment, followed by an empty line and the title, the only heading of
  the first level.

## Templates

- [Process page](templates/process.md), with the variant for a preprocessing command
- [Method page](templates/method.md)
- [Bridge page](templates/bridge.md)

A page that has no text yet consists of the title, the headings of its template and, directly under
the title, this line:

```text
This page is not written yet.
```

In the header line under it, `not written yet` marks what is still to be filled in. The line under
the title goes when the first text arrives. Generated blocks do not count as text.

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

One of the checks written in Python runs without a build too, for example
`python3 tests/docs/check_docs.py links`.

| Test | What it checks |
|---|---|
| `docs.links` | Relative links and images lead to files, and every reference link has a definition that is used |
| `docs.anchors` | The `#fragment` of a link names a heading of its target |
| `docs.source_references` | Documents named in the code, the build files and the texts of the program exist, and a section named beside `docs/architecture.md` is a row of its table of former sections |
| `docs.checker` | Names of outside programs stand only where they may, and no wording compares with them |
| `docs.protected_blocks` | Protected statements stand unchanged where they belong |
| `docs.structure` | First line, title, headings of the template and markers of a page, its entry in the index, and the line for pages without text |
| `docs.parameters` | The generated blocks say what the declarations in the code say |
| `docs.process_coverage` | Every process and every preprocessing command has its page with its title and markers, linked from the index, and no page stands for a process or a command that does not exist |
| `docs.checker_selftest` | The checks written in Python find what is wrong in the small examples of `tests/docs/fixtures` |

`docs.checker` takes the names from the list in `tests/credits_test.cpp`. An exception to a check is
an entry with its reason in `tests/docs/allowances.tsv`; an entry that is no longer needed is
reported too. The protected statements are listed in `tests/docs/protected-blocks.tsv`.

## The graphical program

<!-- MOVED FROM docs/architecture.md 13714-13728 -->

- **What's New** (`whats_new.{h,cpp}`). `CHANGELOG.md` at the top of the repository lists what
  each version added, changed and fixed for users, in the manner of Keep a Changelog: first the
  changes not yet in a published version under `## [Unreleased]` (left out when there are none),
  then one section per published version, the newest first, headed `## [<version>] - <date>`;
  each with the groups `### Added`, `### Changed`, `### Fixed` (or the format's other names) and
  entries of plain sentences, without links. A change goes under Unreleased when it is made.
  Every version gets its section: publishing renames Unreleased to the new version with its date
  and raises the version in the top-level `CMakeLists.txt` in the same commit.
  `whats_new_test.cpp` fails when the first published section is not the program's version (so
  when either step is missing), when Unreleased is not first or has no entry, when a section has
  no entry or when the file leaves the form. The file is a resource of the program; the What's
  New tab shows it as headings and lists: the unreleased changes first, under a heading that
  says they are in this build and not yet in a published version, then the section of the
  running version, marked "this version", then the older ones. Nothing shows by itself after an
  update.
