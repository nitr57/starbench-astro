<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Method page template

For mathematics that several processes or procedures share, `docs/methods/<name>.md`. It stands
there once, and the pages that use it link to it. The rules every page follows are in
[Writing the documentation](../documentation.md).

Copy the block and replace what stands in angle brackets. Each part of the method gets a section of
its own between `Symbols` and `Edge cases`, so that other pages can link to it.

````markdown
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# <Name of the method>

Used by: <links to the processes and procedures that use it.>

<Two sentences: what it computes, and why it is shared.>

## Symbols

| Symbol | Meaning |
|---|---|
| $<symbol>$ | <meaning, with its unit> |

## <Name of a part>

<What this part does, in words.>

$$
<formula>
$$

Code: `<file>`, function `<name>`.
Source: [S1].

## Edge cases

- <NaN, empty input, too few values, and what the code does then.>

## Accuracy

<Rounding, error bounds and, for a method with GPU kernels, the bound of each kernel.>

## Sources

- [S1] <Author, title, year, where it was published.> Used for: <part or formula>.
````

## The sections

- **Used by.** Every page that relies on the method, found by looking for the callers in the code.
- **Symbols.** One table for the symbols the sections share. A section may add a small table for
  the symbols used only there. A symbol means the same in every section.
- **The parts.** Words first, then the formula with its two lines, `Code:` and one of
  `Source: [S1]`, `Source: [S1], through <building block>`, `Starbench's derivation: <step>` and
  `Starbench's choice: <reason>`. The
  [process page template](process.md#formulas-and-their-two-lines) explains them and the notation.
  Where the code holds the same method in more than one form, each form is described with its place
  in the code. MAD is the median absolute deviation.
- **Edge cases.** What the code does, checked in the code.
- **Accuracy.** What the result can be off by. For each kernel, say which of the four cases of the
  [process page template](process.md#the-sections) holds: bit-equal (the tests count every NaN as
  equal), within a bound, a fast variant in addition, or CPU only.
- **Sources.** Numbered, each with what it was used for.
