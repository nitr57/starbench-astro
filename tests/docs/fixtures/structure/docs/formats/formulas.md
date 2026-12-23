<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Formulas

Right: $a \cdot b$, $\lbrace a \rbrace$ and the code `\,` and `$a\,b$`.

$$
a = \begin{cases} b \thinspace c & c > 0 \cr 0 & c \le 0 \end{cases}
$$

```text
$a\,b$
$\operatorname{med} q$
```

Wrong: $a\,b$ and $\{a\}$.

$$
a = b \\
c
$$

The code `$\operatorname{med} q$` and the formula $\mathrm{med} \thinspace q$ are fine.

Wrong: $\operatorname{round}(x)$.

$$
x = q -
\operatorname{med} q
$$
