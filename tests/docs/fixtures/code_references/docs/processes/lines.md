<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Lines on code and sources

Right:

Code: `engine/src/blur.cpp`, function `blur_row`.
Source: [S1].

1. A step.

   Code: `engine/src/blur.cpp`, functions `blur_row()` and
   `Blur::run`; `engine/src/other.cpp`, function `other`.
   Source: [S1], through the blur.

Code: `engine/src/blur.{h,cpp}`, type `Blur`.
Starbench's choice: it is short.

Code: `engine/src/blur.cpp`, function `blur_row`.
Starbench's derivation: from the formula above, solved for `gone`.

Code: `engine/src/blur.cpp`, functions `after_literals` and `Blur`; `engine/src/table.py`, functions
`table` and `after_hash`.

```text
Code: `engine/src/gone.cpp`, function `gone`.
```

Wrong:

Code: `engine/src/gone.cpp`, function `blur_row`.
Source: [S7].

Code: `engine/src/blur.cpp`, function `gone`.
Source: a book.

- Code: `engine/src/blur.cpp`, function `blur`.

Code: `engine/src/blur.cpp`, function `blur_row`; `engine/src/other.cpp`, function `blur_row`.

Code: `engine/src/blur.cpp`.

Code: `engine/src/blur.cpp`; `engine/src/other.cpp`, function `other`.

Code: function `blur_row`.

Code: `engine/src/blur.cpp`, functions `in_comment`, `in_block`, `in_string` and `in_raw`.

Code: `engine/src/table.py`, functions `in_docstring` and `in_remark`.

## Sources

- [S1] A book. Used for: the blur.
- [S2] Another book. Used for: nothing.
- [S1] The same number again.
