<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Protected texts of the documentation

Statements on licences, on the origin of data and code, on services and what is sent to them, on
consent and on what is shipped or stored. The test `docs.protected_blocks` holds them to what they
were when they were registered. Their words change only with the word of the project owner; then
`length` and `sha256` change here in the same commit.

Each table is for one area: `<folder>.tsv` for the pages in `docs/<folder>/`, `documents.tsv` for
the documents directly in `docs/` and at the top of the repository. A text may move. Then its file
changes in its row, and the row goes to the table of its new folder.

The test looks at what a reader sees, so not at comments and code blocks. A text has to begin and
end with a sentence, list item or table row, alone or together with the registered texts directly
beside it, so that no words around it can turn it round. The columns are separated by tabs:

| Column | What it holds |
|---|---|
| `id` | The name of the text; it stands once in all tables |
| `class` | `A`: a statement, enforced. `B`: a passage that says a process uses a catalogue or service; these rows are a list for reading, and no test enforces them |
| `file` | Where the text stands now |
| `compare` | `words`: white space is one space each and the target of a relative link is left out; `bytes`: as it stands; `file`: the whole document |
| `times` | How often the text stands in the file; short citations can stand several times |
| `length`, `sha256` | The number of characters of the text compared, and the digest of its UTF-8 form |
| `links` | Where its relative links lead, from the root of the repository, in order; `-` for none |
| `references` | Where its reference links lead, as `label=target`, separated by `; `; `-` for none |
| `first words` | How the text begins, to find it by |
| `kind` | What it is about |

This shows what has changed in the texts of class B:

```sh
python3 tests/docs/check_docs.py --verbose protected_blocks
```
