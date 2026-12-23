<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Format page template

For a page on a kind of file that Starbench reads or writes, `docs/formats/<name>.md`. The reader
wants to read or write such files with a program of their own, or to know what a file keeps. The
rules every page follows are in [Writing the documentation](../documentation.md).

Copy the block and replace what stands in angle brackets. A page leaves out the sections it does not
need: a published format, such as FITS, is not described anew, only what Starbench makes of it.

````markdown
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# <Kind of file>

<One or two sentences: what the file holds, its extension, and which part of the program writes
it.>

## Format

<The structure, then a table of the fields or keywords: name, type, unit, meaning, and whether it
can be missing.>

## Example

<A short file, with made-up names and values.>

## Writing

- <What is written when, with which precision, and how an existing file is replaced.>

## Reading

- <What is accepted, what is refused with which message, and what becomes of unknown fields.>

## Versions

- <The number of the version, and what changed with each.>

## Sources

- [S1] <The specification, with its version and section.> Used for: <part of the format>.
````

## What belongs on such a page

- **What stands in the file**, checked in the code that writes and reads it, so that another program
  can be written from the page alone.
- **No class names, source files or tests.** They belong on the pages of the
  [developer documentation](../README.md).
- **Files from elsewhere** are described by what stands in them ("a file without the keyword"), not
  by the name of the program that wrote them.
