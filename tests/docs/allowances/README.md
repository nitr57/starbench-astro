<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# What the checks of the documentation let pass

Each table holds the exceptions for one area, so that writers of different pages do not meet in one
file: `<folder>.tsv` for the pages in `docs/<folder>/`, `documents.tsv` for the documents directly
in `docs/` and at the top of the repository, `code.tsv` for everything else. An entry that has
nothing to allow any more is reported, and so is one in the table of another area. The columns are
separated by tabs:

| Column | What it holds |
|---|---|
| `kind` | `exempt`: the check leaves the file out, whose name may hold `*`; `allow`: something in it |
| `check` | The check, such as `checker` for `docs.checker` |
| `file` | The path from the root of the repository |
| `text` | See below; `-` for `exempt` |
| `until` | What removes the entry, such as a step of the documentation overhaul; `-` if it stays |
| `reason` | Why it is right, or who decides |

What `text` holds depends on the check:

- For `checker`, the wording that is reported in double braces, with a few words before and behind
  it from the same sentence: `masters of {{other programs}} carry large`. White space, line breaks
  and the marks of a quotation do not count, and the rest of the line may change. An entry allows
  one place; a second one with the same words needs a second entry. This prints the entries that the
  reported problems would need, for the reason to be filled in:

  ```sh
  python3 tests/docs/check_docs.py --entries checker
  ```

- For the other checks, the target of the link, the document, the section, the path or the formula
  that is reported. Such an entry holds for the whole file.
