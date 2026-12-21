<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Balanced Stretch

This page holds text moved from the former documentation and is not rewritten yet.

`balanced_stretch` · Menu: Stretch · Linear data: not written yet · GPU: not written yet

## When to use it

## In the program

<!-- MOVED FROM README.md 641-646 -->

For a gentle first stretch of a linear image, choose **Stretch › Balanced Stretch**. The upper
plot shows the input histogram and the curve shared by all channels. The lower plot predicts
the result. Start with **Target median** at 0.20. Increase **Shadow reserve** if faint dust
disappears into black, or reduce **Strength** to leave more room for further adjustments.
Switch off **Automatic white point** to keep white at 1. Check both ends of the histogram
with Preview before applying the stretch. You can also use it as an adjustment layer.

## Parameters

<!-- BEGIN GENERATED PARAMETERS balanced_stretch -->

| Parameter | Identifier | Type and values | Default | Meaning |
|---|---|---|---|---|
| Target median | `target_median` | real number from 0.01 to 0.5 | `0.2` | Sky brightness at full strength. Start at 0.20 and raise it to reveal fainter structure along with more background noise. |
| Strength | `strength` | real number from 0 to 1 | `1` | How far the black point, white point and sky level move towards their targets. At zero, values in the range from 0 to 1 stay unchanged. |
| Shadow reserve | `shadow_reserve` | real number from 0 to 1 | `0.1` | Extra room below the fitted black point as a fraction of its distance from the sky. Increase it to protect faint shadows or lower it for more contrast. |
| Automatic white point | `auto_white` | `true` or `false` | `true` | Use the brightest finite sample as white, with a minimum of twice the sky level. White stays at 1 if the sky is already the brightest value or the estimate reaches 1. Switch off to keep white at 1. |

<!-- END GENERATED PARAMETERS balanced_stretch -->

## Method

<!-- MOVED FROM docs/architecture.md 459-473 -->

  - **Balanced Stretch** (`balanced_stretch`) measures each channel with positive finite
    samples. It divides the interval from zero to the channel median into 16384 equal bins.
    From the cumulative counts it takes the lower bin edges at ranks
    `floor((n - 1) i / 1000)` for `i = 1, …, 10`. A least-squares line through brightness
    against rank fraction estimates the foot at zero. The estimate stays between zero and
    the first of those edges. If all ten ranks occupy one bin the estimate is zero.
    The lowest foot across channels and the mean of their medians define a common curve.
    Shadow reserve lowers the foot by a fraction of its distance to that mean. Automatic
    white uses the highest finite sample, at least twice the mean and at most 1, keeping
    white at 1 when the highest sample equals the mean. Strength interpolates black, white
    and sky brightness from 0, 1 and the mean to these points and Target median. The usual
    midtone transfer maps the mean to that brightness. The editor measures on a worker
    thread and reuses the result for all settings. For white below 1 it knows the exact
    count from the peak, even when the peak falls inside a histogram bin. See
    [Provenance](../provenance.md) for the idea from S. Dimant's EZ Soft Stretch.

## Mathematics

## Edge cases, NaN and colour

## GPU

<!-- BEGIN GENERATED GPU balanced_stretch -->

The process has a reference path for a GPU device. Its result differs from the CPU result by at most 5E-07 in every finite sample. NaN and infinities stand at the same samples in both.

<!-- END GENERATED GPU balanced_stretch -->

## From the command line and Python

## Sources

## See also
