# SPDX-License-Identifier: GPL-3.0-or-later

# Finishing: a sample script of Starbench, and a model for writing your own.
#
# A script is made of two parts (docs/scripts.md says more):
#
#   1. The block below that begins with the line "# /// script" and ends with "# ///": TOML in
#      comment lines (inline script metadata, PEP 723). Its table [tool.starbench] declares the
#      process: label, summary, and one [[tool.starbench.parameters]] table for each control.
#      Starbench reads it without running the script and builds from it the window, the
#      preview, cancellation and the step in the history.
#   2. A function process(image, parameters, context). It gets the image as a numpy array of
#      float32 with the shape (channels, height, width) and returns the result in that shape.
#
# What this script does: the last touches on a stretched image with familiar sliders. Every
# control is 0 by default, and 0 changes nothing; with all of them at 0 the image comes back bit
# for bit as it went in. The operations run in this order:
#
#   1. Exposure            every channel multiplied by 2 to the power of the stops
#   2. Blacks, Whites      the two ends of the tone range moved
#   3. Shadows, Highlights the dark and the bright tones lifted or lowered, the ends kept
#   4. Contrast            an S-curve around the middle grey 0.5
#   5. Clarity             local contrast of the middle tones (unsharp mask of a large radius)
#   6. Vibrance            saturation, more where a pixel has little of it
#   7. Saturation          saturation, the same everywhere
#
# Steps 2 to 5 change the luminance and keep the hue: the colour differences of a pixel keep
# their direction and grow or shrink with its luminance (with_luminance). Steps 6 and 7 keep the
# luminance. On an image of one channel (or of other than three) the colour steps do nothing.
#
# Samples outside 0 to 1 are allowed in Starbench, and this script never clips them. The tone
# curves of steps 2 to 4 are defined from 0 to 1; outside that range each continues as a
# straight line with the slope it has at the end, so that it keeps rising and samples above 1
# stay apart. Exposure scales them like every other sample. Clarity acts on luminance from 0 to
# 1 and fades out towards both ends, so it leaves samples above 1 alone. Vibrance and
# Saturation may push channels above 1 or below 0; they are kept as they are.
#
# Speed: everything is vectorised numpy, a few passes over the image for each step. Clarity
# costs most, about as much as all other steps together; its time does not depend on the
# radius. The script is not pointwise (Clarity looks at the neighbourhood of a pixel), so
# pointwise = false, and the window previews it by running it on the whole image again after
# each change.
#
# Sources:
#   - Luminance: the weights of ITU-R Recommendation BT.709-6, "Parameter values for the HDTV
#     standards for production and international programme exchange" (2015), item 3.2.
#   - Blacks, Shadows, Highlights, Whites: the four cubic Bernstein basis polynomials
#     (1-x)^3, x(1-x)^2, x^2(1-x), x^3, each added to the identity with a weight small enough to
#     keep the curve rising; see G. Farin, "Curves and Surfaces for CAGD" (5th ed., 2002).
#   - Contrast: the rational bias and gain functions of C. Schlick, "Fast alternatives to
#     Perlin's bias and gain functions", Graphics Gems IV (1994), pp. 401-403.
#   - Clarity: unsharp masking of the luminance with a large radius, as in R. C. Gonzalez and
#     R. E. Woods, "Digital Image Processing" (4th ed., 2018), section 3.6; the Gaussian blur as
#     three box filters in a row, W. M. Wells, "Efficient synthesis of Gaussian filters by
#     cascaded uniform filters", IEEE Trans. PAMI 8(2), 1986, pp. 234-239.
#   - Vibrance: saturation weighted by how unsaturated a pixel is, the generally known meaning of
#     the control in photo editors; the measure of saturation is that of the HSV model,
#     A. R. Smith, "Color gamut transform pairs", SIGGRAPH 1978, pp. 12-19.

# /// script
# requires-python = ">=3.9"
# dependencies = ["numpy"]
#
# [tool.starbench]
# api = 1
# label = "Finishing"
# summary = "Last touches on a stretched image: exposure, tones, contrast, clarity and colour."
# description = "Every control is 0 by default and then changes nothing; nothing is clipped."
# keeps_linearity = false
# pointwise = false
#
# [[tool.starbench.parameters]]
# identifier = "exposure"
# label = "Exposure"
# kind = "real"
# default = 0.0
# minimum = -3.0
# maximum = 3.0
# step = 0.05
# decimals = 2
# unit = "stops"
# help = "Multiplies every channel by 2 to this power: +1 doubles. Values above 1 are kept."
#
# [[tool.starbench.parameters]]
# identifier = "blacks"
# label = "Blacks"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "Moves black by up to 0.1, fading to nothing at white. Values below 0 are kept."
#
# [[tool.starbench.parameters]]
# identifier = "whites"
# label = "Whites"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "Moves white by up to 0.1, fading towards black. Above 1 the curve goes on straight."
#
# [[tool.starbench.parameters]]
# identifier = "shadows"
# label = "Shadows"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "Lifts or lowers the dark tones, most at a third; 0, 1 and what is above 1 stay."
#
# [[tool.starbench.parameters]]
# identifier = "highlights"
# label = "Highlights"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "Lifts or lowers the bright tones; 0 and 1 stay, above 1 the curve goes on straight."
#
# [[tool.starbench.parameters]]
# identifier = "contrast"
# label = "Contrast"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "An S-curve around 0.5; 0 and 1 stay, and past them the curve goes on straight."
#
# [[tool.starbench.parameters]]
# identifier = "clarity"
# label = "Clarity"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "Local contrast of the middle tones; negative softens. Pixels with a luminance above 1 are left alone."
#
# [[tool.starbench.parameters]]
# identifier = "clarity_radius"
# label = "Clarity radius"
# kind = "real"
# default = 50.0
# minimum = 5.0
# maximum = 300.0
# step = 1.0
# decimals = 0
# unit = "px"
# scale = "logarithmic"
# help = "Size of the structures Clarity lifts: the blur's standard deviation."
#
# [[tool.starbench.parameters]]
# identifier = "vibrance"
# label = "Vibrance"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "Saturation that acts most where there is little colour. Nothing on monochrome."
#
# [[tool.starbench.parameters]]
# identifier = "saturation"
# label = "Saturation"
# kind = "integer"
# default = 0
# minimum = -100
# maximum = 100
# help = "Saturation of every pixel alike; -100 makes grey. Nothing on monochrome."
# ///

import numpy as np

# The weights of red, green and blue in the luminance (ITU-R BT.709).
LUMINANCE_WEIGHTS = np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)

# Keeps the gain of the colour differences finite near black (with_luminance): at luminance 0 a
# lift to L multiplies them by (L + SOFT_BLACK) / SOFT_BLACK at most.
SOFT_BLACK = np.float32(0.05)

# How far Blacks and Whites move the ends at -100 and +100.
END_SHIFT = 0.1

# The weight of Shadows and Highlights at +-100: below 1, so that the curve still rises at 0
# and 1 (with the slope 0.25 at least) and samples past them stay apart.
RANGE_WEIGHT = 0.75

# The slope of Contrast at the middle grey at +100 (its reciprocal at -100).
CONTRAST_SLOPE = 3.0


def process(image, parameters, context):
    """The entry point that Starbench calls: image (channels, height, width), float32."""
    exposure = float(parameters["exposure"])
    blacks = parameters["blacks"] / 100.0
    whites = parameters["whites"] / 100.0
    shadows = parameters["shadows"] / 100.0
    highlights = parameters["highlights"] / 100.0
    contrast = parameters["contrast"] / 100.0
    clarity = parameters["clarity"] / 100.0
    radius = float(parameters["clarity_radius"])
    vibrance = parameters["vibrance"] / 100.0
    saturation = parameters["saturation"] / 100.0

    result = image
    if exposure != 0.0:
        result = result * np.float32(2.0 ** exposure)
    context.progress(0.1)

    tone_moved = blacks != 0.0 or whites != 0.0 or shadows != 0.0 or highlights != 0.0
    if tone_moved or contrast != 0.0 or clarity != 0.0:
        before = luminance(result)
        after = before
        if blacks != 0.0 or whites != 0.0:
            after = ends(after, blacks, whites)
        if shadows != 0.0 or highlights != 0.0:
            after = shadows_highlights(after, shadows, highlights)
        if contrast != 0.0:
            after = s_curve(after, contrast)
        context.progress(0.3)
        if clarity != 0.0:
            after = local_contrast(after, clarity, radius, context)
        result = with_luminance(result, before, after)
    context.progress(0.8)

    colour = result.shape[0] == 3
    if colour and vibrance != 0.0:
        result = vibrance_applied(result, vibrance)
    if colour and saturation != 0.0:
        result = saturation_applied(result, saturation)
    if not colour and (vibrance != 0.0 or saturation != 0.0):
        context.message("Vibrance and Saturation do nothing on an image without three channels.")
    context.progress(1.0)
    return result.astype(np.float32, copy=False)


def luminance(image):
    """The luminance of each pixel: the weighted sum of red, green and blue, or the mean of the
    channels of an image that does not have three."""
    if image.shape[0] == 3:
        return np.tensordot(LUMINANCE_WEIGHTS, image, axes=1).astype(np.float32)
    return image.mean(axis=0, dtype=np.float32)


def with_luminance(image, before, after):
    """The image with its luminance changed from before to after, the hue kept.

    Each channel c is the luminance y and a colour difference c - y. The result is
    after + g (c - y): the luminance becomes after, and the colour differences keep their
    direction (the hue) and are scaled by g. With g = after / before the channels would simply be
    multiplied by the ratio, which keeps the saturation but grows without bound near black; so g
    is (after + SOFT_BLACK) / (before + SOFT_BLACK), both taken as 0 where they are negative,
    which is about the ratio for bright pixels and stays finite near and below black. Written as
    g c + (after - g before), a pixel whose luminance did not change stays bit for bit."""
    if image.shape[0] == 1:
        return after[np.newaxis]
    gain = (np.maximum(after, 0.0) + SOFT_BLACK) / (np.maximum(before, 0.0) + SOFT_BLACK)
    offset = after - gain * before
    result = image * gain
    result += offset
    return result


def curve_with_straight_ends(x, curve, slope_at_0, slope_at_1):
    """curve(x) for x from 0 to 1; below 0 and above 1 the straight lines through curve(0) and
    curve(1) with the slopes the curve has there, so that nothing is clipped."""
    # Below 0 the clipped x is 0 and min(x, 0) = x; above 1 the clipped x is 1 and
    # max(x - 1, 0) = x - 1; in between both added terms are 0.
    result = curve(np.clip(x, 0.0, 1.0))
    result += np.float32(slope_at_0) * np.minimum(x, 0.0)
    result += np.float32(slope_at_1) * np.maximum(x - 1.0, 0.0)
    return result


def ends(x, blacks, whites):
    """Blacks and Whites: the identity plus END_SHIFT times (1-x)^3 and x^3. The slope stays at
    least 0.7, so the curve keeps rising."""
    def curve(t):
        return t + END_SHIFT * (blacks * (1.0 - t) ** 3 + whites * t ** 3)
    return curve_with_straight_ends(x, curve, 1.0 - 3.0 * END_SHIFT * blacks,
                                    1.0 + 3.0 * END_SHIFT * whites)


def shadows_highlights(x, shadows, highlights):
    """Shadows and Highlights: the identity plus a x(1-x)^2 + b x^2(1-x), with a and b the
    controls times RANGE_WEIGHT. The slope, 1 + a (1-x)(1-3x) + b (2x - 3x^2), is linear in a and
    b and at least 0 at the four corners a, b = +-1; with RANGE_WEIGHT below 1 it stays above 0,
    so the curve keeps rising, also past 0 and 1. 0 and 1 stay."""
    a = RANGE_WEIGHT * shadows
    b = RANGE_WEIGHT * highlights

    def curve(t):
        return t + a * t * (1.0 - t) ** 2 + b * t * t * (1.0 - t)
    return curve_with_straight_ends(x, curve, 1.0 + a, 1.0 - b)


def s_curve(x, contrast):
    """Contrast: Schlick's gain function, which keeps 0, 0.5 and 1 and has the slope m at 0.5
    and 1/m at 0 and 1, with m = CONTRAST_SLOPE to the power of contrast."""
    slope = CONTRAST_SLOPE ** contrast
    k = slope - 1.0

    def half(u):
        # Schlick's bias on 0..1: rises from 0 to 1 with the slope 1/slope at 0, slope at 1.
        return u / (np.float32(k) * (1.0 - u) + 1.0)

    def curve(t):
        # The lower half for t up to 0.5 and the upper half, mirrored, above it; distance from
        # the nearer end, so that each half is computed only from 0 to 1. Both are exact: 2t
        # below the middle, and 2 - 2t above it, where 2t lies between 1 and 2; a faint t keeps
        # its value.
        u = np.where(t <= 0.5, 2.0 * t, 2.0 - 2.0 * t)
        bent = 0.5 * half(u)
        return np.where(t <= 0.5, bent, 1.0 - bent)
    return curve_with_straight_ends(x, curve, 1.0 / slope, 1.0 / slope)


def local_contrast(x, clarity, radius, context):
    """Clarity: x plus clarity times its difference to a blurred copy, weighted by 4x(1-x), which
    is 1 at the middle grey and 0 at 0 and 1 and beyond them."""
    blurred = gaussian_blur(x, radius, context)
    weight = np.clip(4.0 * x * (1.0 - x), 0.0, 1.0)
    return x + np.float32(clarity) * weight * (x - blurred)


def gaussian_blur(plane, sigma, context):
    """An approximately Gaussian blur of the standard deviation sigma: three box filters in a row
    in each direction (Wells 1986). Each box filter takes the same time whatever its width,
    since it is computed from running sums."""
    width = int(round(np.sqrt(4.0 * sigma * sigma + 1.0)))
    half_width = max(width // 2, 1)
    blurred = plane
    for step in range(3):
        blurred = box_filter(blurred, half_width, axis=0)
        blurred = box_filter(blurred, half_width, axis=1)
        context.progress(0.3 + 0.15 * (step + 1))
    return blurred


def box_filter(plane, half_width, axis):
    """The mean over 2 half_width + 1 samples along the axis, the image mirrored at its edges."""
    padding = [(0, 0), (0, 0)]
    padding[axis] = (half_width + 1, half_width)
    padded = np.pad(plane, padding, mode="symmetric")
    sums = np.cumsum(padded, axis=axis, dtype=np.float64)
    width = 2 * half_width + 1
    if axis == 0:
        window = sums[width:, :] - sums[:-width, :]
    else:
        window = sums[:, width:] - sums[:, :-width]
    return (window / width).astype(np.float32)


def vibrance_applied(image, vibrance):
    """Vibrance: the distance of each channel from the luminance multiplied by
    1 + vibrance (1 - s), where s is the pixel's saturation as in the HSV model,
    (max - min) / max, from 0 for grey to 1 for a pure colour."""
    y = luminance(image)
    largest = image.max(axis=0)
    smallest = image.min(axis=0)
    saturated = np.clip((largest - smallest) / np.maximum(np.abs(largest), 1e-6), 0.0, 1.0)
    factor = 1.0 + np.float32(vibrance) * (1.0 - saturated)
    return y + factor * (image - y)


def saturation_applied(image, saturation):
    """Saturation: the distance of each channel from the luminance multiplied by
    1 + saturation; the luminance stays, since its weights add up to 1."""
    y = luminance(image)
    return y + np.float32(1.0 + saturation) * (image - y)
