<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Channel alignment

Images of one target through different filters rarely lie exactly on each other. Channel alignment
moves them so that every star has the same pixel in all of them, before they become one colour image.

## When to use it

There are two cases, and they need different steps.

**Separate images.** You stacked red, green and blue, narrowband filters or a luminance each by itself.
Their stacks are shifted, and perhaps turned, against each other.
[Combine Channels](channels.md) and [LRGB Combination](../processes/lrgb_combination.md) need them on
one grid. Align each stack to one of them. This page is about this case.

**Colours inside one frame.** The stars of a colour camera can have one red and one blue side,
because the air and the optics shift the colours against each other. Switch on **Channels
separately** in [Star Alignment](star_alignment.md) when you align the frames. The page [Channel
alignment](../methods/channel-alignment.md) under Methods explains why this happens, [when to switch
it on](../methods/channel-alignment.md#when-to-switch-it-on) and how the shifts are measured. In the
finished stack the shifts of all frames are already mixed, and one shift per colour cannot take them
apart again.

You can avoid the first case: align the frames of all filters to one common reference before you stack
them, and the stacks lie on each other from the start.

## In the program

There is no window of this name. Open images are aligned with
[Star Alignment](star_alignment.md#in-the-program):

1. Open the stacks and choose Process › Preprocessing › Star Alignment.
2. Add them with Add Open Images..., and choose Marked frame under **Reference**. Mark the stack the
   others are to follow with Set as Reference.
3. Set **Destination** to New images and press **Align**. Each result opens as a new, unsaved image.

Then combine the new images. The stack with the sharpest stars makes a good reference if the others are
to be laid onto it, but any of them will do as long as all follow the same one.

## Method

The function `align_image` of the engine and of Python aligns one image in memory onto another. It
works as Star Alignment does for a frame:

1. The stars of both images are measured, and the 2000 brightest of each are kept. See
   [Star detection](../methods/star-detection.md) and [Star profiles](../methods/star-profiles.md).
2. The stars are paired by the triangles they form, and a transformation is fitted to the pairs. See
   [Star matching](../methods/star-matching.md). No header and no astrometric solution is needed.
3. The image is resampled once onto the pixels of the reference. See
   [Interpolation](../methods/interpolation.md). The result has the size of the reference.

All channels of an image take the same transformation. `align_image` does not shift the colours of a
colour image against each other.

Code: `engine/src/frames/registration.cpp`, function `align_image`.

## Mathematics

The page adds no formulas of its own. The transformation leads from a position in the reference to the
same place of the sky in the image, and is found as in
[Fitting the transformation](../methods/star-matching.md#fitting-the-transformation). The shift, the
rotation and the scale that are reported are those of
[Star Alignment](star_alignment.md#shift-rotation-and-scale). The model for the colours of one frame is
in [Channel alignment](../methods/channel-alignment.md#the-model).

## Edge cases, NaN and colour

**No match.** An image with too few stars, or one that shows another part of the sky, stops with the
message that it cannot be aligned onto the reference, and the reason.

**Places without a source.** A pixel of the result whose place lies outside the image is NaN. Samples
without a value are treated as in
[Interpolation](../methods/interpolation.md#samples-without-a-value).

**Warnings.** The result is made, but look at it before you use it if

- fewer than 10 pairs of stars carry the transformation,
- the residual of the pairs (RMS) is above 1 pixel,
- the scale differs from that of the reference by more than 1 %,
- the image is mirrored (this needs `allow_mirrored`),
- its stars are more than 1.5 times as wide as those of the reference,
- the stars of the reference are narrower than 1.6 pixels, so that resampling widens them noticeably,
- the image is a raw mosaic of a colour camera, whose colours the resampling mixes.

Code: `engine/src/frames/registration.cpp`, functions `match_warnings`, `align_image` and
`undersampled_warning`.

**Header.** The result keeps the keywords of the image. An astrometric solution is replaced by that
of the reference, and the keywords of the area common to a set of frames are removed. A raw mosaic
also loses the keywords of its colour pattern, because its pixels no longer stand behind the filters
these name. HISTORY gets the transformation, the pairs and their residual, and the interpolation.

**Accuracy.** On made-up star fields with shifts, turns, scales, mirror images, shear and
perspective the transformation is within 0.08 pixels of the true one, tested every 8 pixels up to 24
pixels from the edge, and the result is the same for any number of threads
(`tests/star_alignment_test.cpp`).

There is no GPU version; the CPU does the work.

## From the command line and Python

On the command line, `register` aligns separate stacks to one of them:

```sh
starbench-cli register aligned red.xisf blue.xisf --reference green.xisf
```

The option `--align-channels` of the same command aligns the colours inside colour frames.

In Python:

```python
import starbench
green = starbench.load_image("green.xisf")
red = starbench.load_image("red.xisf")
result = starbench.align_image(green, red)
aligned = result["image"]
print(result["pairs"], result["rms_residual"], result["warnings"])
```

`align_image` leaves both images as they are. It returns a dict with the aligned image, the matrix
that leads from the reference to the image, the shift, the rotation and the scale, the number of
pairs, their RMS and largest residual, the number of stars in each image with their median width,
and the warnings. It does not list single stars or pairs. The model, the interpolation, the ringing
limit, the distortion model and the limits of detection and matching are options with the same
defaults as those of Star Alignment.

## Sources

The steps are Starbench's own arrangement. The sources of detection, matching and resampling are named
on the pages linked under [Method](#method).

## See also

- [Star Alignment](star_alignment.md): the window and all options
- [Channel alignment](../methods/channel-alignment.md) under Methods: the shift of each colour in a
  frame, and its measurement
- [Combine Channels](channels.md) and [LRGB Combination](../processes/lrgb_combination.md): the steps
  after
- [Drizzle Integration](drizzle_integration.md): uses the shifts of the colours without resampling
  frames twice
