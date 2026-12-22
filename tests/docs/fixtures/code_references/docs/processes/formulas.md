<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Formulas and their two lines

Right: a formula in a sentence, $a = b$, and formulas that share the lines.

$$
a = b
$$

$$b = c$$

Code: `engine/src/blur.cpp`, function `blur_row`.
Starbench's choice for $a$: it is short. Starbench's derivation for $b$: from the first.

- In a list:

  $$c = d$$

  Code: `engine/src/blur.cpp`, function `blur_row`.
  Starbench's choice:
  the code gives no reason.

An estimate that no code computes, which is allowed:

$$
a \approx
b
$$

Starbench's derivation: from the first.

## Without code

$$d = e$$

Starbench's choice: it is short.

## Without a reason

$$e = f$$

Code: `engine/src/blur.cpp`, function `blur_row`.

## The lines stand under another heading

$$
f =
g
$$

### Below

Code: `engine/src/blur.cpp`, function `blur_row`.
Starbench's choice:

Starbench's derivation for $g$: .

```text
$$g = h$$
```
