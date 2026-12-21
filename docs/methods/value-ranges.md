<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Value ranges

This page holds text moved from the former documentation and is not rewritten yet.

Used by: not written yet

## Symbols

## External tools

<!-- MOVED FROM docs/architecture.md 11077-11088 -->

**Samples outside 0 to 1.** The tools of StarNet, DeepSNR and RC-Astro take samples from 0 to 1
only (the RC-Astro program would rescale the whole image otherwise), so their bridges limit the
copy they write (`ExchangeInput::limit_to_unit_range`): samples above 1 become 1, those below 0
become 0, infinite ones 1 or 0 by sign and samples without a value 0. While writing, in the same
pass over the copy, the bridge counts what it changed, with the highest and lowest finite sample
(`SampleRangeCount`, `starbench/sample_range.h`); once the run has given its result, it reports a
caution (the counts, that what lay beyond 0 to 1 is lost to the tool's result, which is the tool's
own, and to scale the image down before the step and back after it, with the factor) and the
counts as findings
(`SampleRangeFindings`, kind `limited`). A run that limited nothing says nothing. GraXpert and
Siril get every value as it is, and nothing is limited for them. The window, the command line,
`apply` in Python (as a UserWarning) and the MCP tool apply_process (`sample_range`) pass it on.

## Edge cases

## Accuracy

## Sources
