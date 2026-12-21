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
  Bridges are the exception: they are called `<task> (<program>)`, as the program itself calls them.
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

The sections `Parameters` and `GPU` of a process page or a page of a preprocessing command hold a
pair of markers each, with the identifier of the page:

```markdown
<!-- BEGIN GENERATED PARAMETERS <identifier> -->
<!-- END GENERATED PARAMETERS <identifier> -->
```

The markers of the section `GPU` say `GPU` in place of `PARAMETERS`. What stands between two markers
is generated from the declaration in the code. Do not write there by hand; notes go below the block.

## Checks

The checks are tests of the build and need the Python interface (`STARBENCH_WITH_PYTHON`):

```sh
ctest --preset dev -R '^docs\.'
```

One check alone runs without a build, for example `python3 tests/docs/check_docs.py links`.

| Test | What it checks |
|---|---|
| `docs.links` | Relative links and images lead to files, and every reference link has a definition that is used |
| `docs.anchors` | The `#fragment` of a link names a heading of its target |
| `docs.source_references` | Documents named in the code, the build files and the texts of the program exist |
| `docs.checker` | Names of outside programs stand only where they may, and no wording compares with them |
| `docs.protected_blocks` | Protected statements stand unchanged where they belong |
| `docs.structure` | First line, title, headings of the template and markers of a page, its entry in the index, and the line for pages without text |
| `docs.checker_selftest` | The checks above find what is wrong in the small examples of `tests/docs/fixtures` |

`docs.checker` takes the names from the list in `tests/credits_test.cpp`. An exception to a check is
an entry with its reason in `tests/docs/allowances.tsv`; an entry that is no longer needed is
reported too. The protected statements are listed in `tests/docs/protected-blocks.tsv`.
