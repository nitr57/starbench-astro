<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Process page template

For the page of a process, `docs/processes/<identifier>.md`, with a variant for the commands of the
preprocessing. Bridges to outside programs have a [template of their own](bridge.md), and
mathematics that several processes share goes on a [method page](method.md). The rules every page
follows are in [Writing the documentation](../documentation.md).

Copy the block and replace what stands in angle brackets. All sections stay, in this order; under
one that has nothing to say, say that in a sentence.

````markdown
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# <Name in the program>

`<identifier>` · Menu: <group> · Linear data: <yes, no or either> · GPU: <one of the cases below>

<One or two sentences: what the process does to the image.>

## When to use it

- <A situation, in the words of someone who has such an image.>
- <When not to use it, and the page of what to use instead.>

## In the program

<The window: its sections and editors, and what the preview shows.>

## Parameters

<!-- BEGIN GENERATED PARAMETERS <identifier> -->
<!-- END GENERATED PARAMETERS <identifier> -->

<Notes on parameters that the table cannot hold.>

## Method

1. <A step in words.>

   Code: `<file>`, function `<name>`.

## Mathematics

| Symbol | Meaning |
|---|---|
| $<symbol>$ | <meaning, with its unit> |

$$
<formula>
$$

Code: `<file>`, function `<name>`.
Source: [S1].

## Edge cases, NaN and colour

- NaN: <what becomes of it.>
- Values outside 0 to 1: <what becomes of them.>
- Colour, alpha and further channels: <how each is treated.>
- Selection and mask: <how they act.>

## GPU

<!-- BEGIN GENERATED GPU <identifier> -->
<!-- END GENERATED GPU <identifier> -->

<Which path the program takes when: previews and kept steps in the windows, the command line, Python
and the MCP server.>

<Why the bound is what it is.>

## From the command line and Python

- `starbench-cli apply <identifier> <input> <output>`; see [Command line](../cli.md).
- `starbench.<identifier>(image, …)`; see [Python](../python.md).

## Sources

- [S1] <Author, title, year, where it was published.> Used for: <step or formula>.

## See also

- <Links to related pages.>
````

## The sections

- **Title and header line.** The title is the label of the declaration, letter for letter. The
  header line gives the identifier, the group of the menu **Process**, whether the process is meant
  for linear data, and where it runs on the GPU. The GPU field takes one of four cases:
  - `bit-equal`: the GPU gives the result of the CPU bit for bit. The tests count every NaN as
    equal to every other NaN; the section `GPU` says so.
  - `within <bound>`: the regular GPU path may differ from the CPU by at most this bound.
  - one of these two, followed by `, fast variant`: there is also a fast variant, with a bound of
    its own. Where it is the only GPU path, write `CPU, fast variant`.
  - `CPU only`: there is no GPU path.
- **When to use it.** Situations the reader recognises, and where the process is the wrong choice.
- **In the program.** What the window offers beyond its parameters. A process without parameters
  that runs no outside program and no script has no window: it applies at once when it is chosen.
  Say that here.
- **Parameters.** The table between the markers is generated. Below it stands only what the
  table cannot hold, such as how two parameters act together.
- **Method.** The steps in words, for a reader who skips the mathematics. Each step names the
  function that does it.
- **Mathematics.** The symbol table first, then the formulas, each with its two lines (below).
  Mathematics that has a method page is linked, not repeated.
- **Edge cases, NaN and colour.** What the code does with unusual samples and with each kind of
  channel, checked in the code and not assumed.
- **GPU.** The block between the markers is generated and says which paths there are. Below it
  stands when the program takes which of them, checked in the code: in the windows for previews and
  for the steps it keeps, on the command line (`--gpu-accuracy`), in Python and through the MCP
  server. Then the reason for the bound and where the analysis is written.
- **From the command line and Python.** One call each. The example uses made-up file names.
- **Sources.** What the method is taken from, numbered `[S1]`, `[S2]`, each with what it was used
  for, and the credits the declaration names. If there is none, say so.
- **See also.** Processes used before, after or instead, and the method pages.

## Formulas and their two lines

- `$…$` within a sentence, `$$…$$` as a paragraph of its own with an empty line before and after.
  No macros, no numbering, and no formulas in headings.
- In a formula, a backslash stands only before a command made of letters. Markdown can take a
  backslash before another character away before the formula is drawn: write `\thinspace` for a
  small space, `\lbrace` and `\rbrace` for braces, `\lvert` and `\rvert` for bars, and `\cr` at
  the end of a row of `cases`. The test `docs.structure` reports the other forms.
- GitHub rejects `\operatorname`. Write function names in upright letters with `\mathrm`,
  for example `\mathrm{round}(x)` or `\mathrm{med} \thinspace q`.
- Every page with mathematics has a symbol table. A page that describes several methods may add a
  small table to a section for the symbols used only there; a symbol never means two things on one
  page. MAD is the median absolute deviation.
- Under each formula stands where the code computes it. Formulas that follow one another and are
  computed by the same function may share the two lines, which then stand under the last of them:

  `` Code: `<file>`, function `<name>`. ``

  The file is a path from the root of the repository. Line numbers go out of date and are left out.
  Every name in backticks after a file is a function or type that stands in this file, so other
  words stay without them. A second file follows after a semicolon, with its own names:

  `` Code: `<file>`, functions `<name>` and `<name>`; `<file>`, type `<name>`. ``

  The test `docs.code_references` checks both, and that the sources used and listed are the same.
- The next line says where the formula comes from, in one of four forms:
  - `Source: [S1]`: the code cites the source at this place.
  - `Source: [S1], through <building block>`: a building block the process uses cites it. The
    building block named is the place in the code that cites the source.
  - `Starbench's derivation: <from which formula, by which step>`: the formula follows by algebra
    from one on the page or from a cited one, and the page or the code shows the step.
  - `Starbench's choice: <reason>`: no source was found, and this is why it is done so. That no
    source is cited does not prove that Starbench derived it; do not claim that.

  Where a source gives only a part of a formula, the line says which:
  `Source: [S1] for <part>; <the rest> is Starbench's choice: <reason>`.

## Variant for a preprocessing command

For the commands that work on lists of frames, `docs/procedures/<identifier>.md`. The header line
gives the command of `starbench-cli` in place of the linear data, and the section `Frames and files`
says which frames the command takes, what it expects of them, and which files it writes under which
names. A command that is not in the menu **Process** says in the header line where it is. The section
`GPU` is written by hand, because the declaration of a command says nothing about the GPU: which part
of the work can run there, with which option, and within which bound. The other sections are those
of a process.

````markdown
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# <Name in the program>

`<identifier>` · Menu: <group> · Command: `starbench-cli <command>` · GPU: <as for a process>

<One or two sentences: what the command makes of the frames.>

## When to use it

## In the program

## Frames and files

## Parameters

<!-- BEGIN GENERATED PARAMETERS <identifier> -->
<!-- END GENERATED PARAMETERS <identifier> -->

## Method

## Mathematics

## Edge cases, NaN and colour

## GPU

## From the command line and Python

## Sources

## See also
````

The pages of the other procedures, which have no declaration, follow the process page without the
header line and without the sections `Parameters` and `GPU`, whose blocks are generated from a
declaration.
