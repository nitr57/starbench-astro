<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Starlet transform

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## Processes are declared as data

<!-- MOVED FROM docs/architecture.md 1418-1429 -->

  The last five build on `engine/src/multiscale`: separable convolution with the mirror rule at
  the borders and normalised convolution around NaN and infinite samples (`plane_filters.h`),
  the starlet (à trous, B3-spline) transform with its noise factors computed from the filter
  (`starlet.h`), the median over discs (`median_transform.h`) and the opponent colour transform
  (`opponent_colour.h`). The starlet visitor
  holds two planes per channel (three with special values) beyond the input and output, not one
  plane per layer: each process consumes a layer as soon as it is computed and writes the input
  plus or minus its change, never the image rebuilt from the layers. A process that changes
  nothing thus returns the input bit for bit.

  NaN stays NaN and infinities stay infinite in all of them; neither is measured. Results that
  are too large for a float become infinite, never undefined (`process/float_result.h`).

## Edge cases

## Accuracy

## Sources
