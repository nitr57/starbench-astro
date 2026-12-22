<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Removed part

Used by: [Star Removal (StarNet)](../processes/starnet_star_removal.md),
[Star Removal (StarXTerminator)](../processes/rc_astro_star_removal.md)

A star removal returns the image without its stars. Starbench computes the stars that were taken
out from the image before and after the process, in a form that a blend mode puts back. Both star
removals share this, so that their stars can be kept in the same way from the same run.

## Symbols

| Symbol | Meaning |
|---|---|
| $b$ | sample of the image before the process |
| $a$ | the same sample after the process |
| $p$ | sample of the removed part |

Every sample of every channel is computed on its own.

## Added

The part is the light that is missing after the process.

$$
p = \begin{cases}
b - a & b > a \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/process/removed_part.cpp`, function `removed_part`.
Starbench's derivation: from the blend mode Add, $a + p = b$, solved for $p$; the limit at 0 keeps
the part from falling below 0.

The blend mode Add puts this part back. It fits a linear image, where light adds up. On a stretched
image it puts the stars back just as well as long as nothing is changed in between. If the image
without stars or the stars are made brighter first, the sum can run past white.

## Screened

The blend mode Screen gives $a + p - ap$. It never runs past white as long as both samples lie
between 0 and 1.

$$
p = \begin{cases}
\min\left(\dfrac{b - a}{1 - a}, 1\right) & b > a \text{ and } a < 1 \cr
0 & \text{otherwise}
\end{cases}
$$

Code: `engine/src/process/removed_part.cpp`, function `removed_part`.
Starbench's derivation: from the blend mode Screen, $a + p - ap = b$, solved for $p$; the limits
keep the part between 0 and 1.

It fits a stretched image. The blend modes themselves are described in
[Blend modes](blend-modes.md).

## Which form when

| Image | Form | Blend mode that puts it back |
|---|---|---|
| linear | added | Add |
| stretched, or to be stretched further | screened | Screen |
| linear, with samples above 1 | added; the screened form cuts them off at 1 | Add |

Untouched, both forms give back the image before the process, apart from the cases under
[Edge cases](#edge-cases). They differ when you change the stars or the image without stars before
you put them together again.

## In the program

The process window has a row named **Stars**. It is available while the result of the process is
the starless image and the process acts on the pixels of a single layer. It is off when the process
is asked for the stars alone, when it would act on a mask, and when it is applied to all layers.

| Setting | What becomes of the part |
|---|---|
| **Not kept** | it is not computed |
| **As a layer above, added** | a new layer directly above the layer the process acted on, with the blend mode Add |
| **As a layer above, screened** | the same with the blend mode Screen; a new window starts with this setting |
| **As a separate image, added** | a new unsaved image, named after the image and the part, such as `M42_stars` |
| **As a separate image, screened** | the same in the screened form |

The part is computed in the run of the process itself, so the outside program runs once. A new layer
and its blend mode are steps of the history of their own. The layer the process acted on stays the
active one, and with a separate image the image it acted on stays the active one. An icon made with
the defaults of the process keeps the stars as a new window does. A separate image goes back onto
the starless image through **Layer › New Layer from Another Image**; then set its blend mode to that
of its form.

How to work with the two layers is described in
[External tools](../user/external-tools.md).

An AI assistant connected through the MCP server sets the same choice with the argument
`keep_removed` of `apply_process`. There the part is not kept unless the call asks for it. The
command line and Python do not offer the part.

Code: `app/src/image_session.cpp`, function `apply_to_document`;
`app/src/image_session.h`, type `RemovedPart`.

## Edge cases

- Where the process made a sample brighter, the part is 0. The brighter sample stays when the part
  is put back.
- Where either sample is NaN, the part is 0.
- Where the sample before was plus infinity and the one after is finite, the added part is infinite.
  The screened part is 1 if the sample after lies below 1.
- Where the sample after is minus infinity and the one before is not, the added part is infinite and
  the screened part is 1.
- Where the sample after is 1 or more, nothing can be screened onto it, and the screened part is 0.
- Where the sample before lies above 1 and the one after below 1, the screened part gives back 1 and
  not the sample. The added part gives it back.
- With a selection, the part holds only what the process changed through the selection.
- The two images must have the same size and number of channels. The part has the size of the
  image.

## Accuracy

The part is computed on the CPU in double precision and rounded once to float. The result is the
same, bit for bit, with any number of threads. For samples from 0 to 1,
`tests/removed_part_test.cpp` checks that the image comes back within 1e-7 with the added part and
within 2e-7 with the screened part, wherever the process did not make a sample brighter.

## Sources

The formulas have no source of their own. They are the blend modes Add and Screen, solved for the
layer; the sources of those stand in [Blend modes](blend-modes.md).
