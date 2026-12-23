# SPDX-License-Identifier: GPL-3.0-or-later

"""Writes tests/dynamic_range_compression_reference.h, the expected results with which
tests/dynamic_range_compression_test.cpp checks the process dynamic_range_compression.

Run, from the top of the repository,

    python3 -I tests/make_dynamic_range_compression_reference.py \\
        --output tests/dynamic_range_compression_reference.h

It needs NumPy. The test images are synthetic and made here: smooth shapes, stars and noise from
a seeded generator, quantised to multiples of 2^-16 so that the C++ test reads exactly the same
samples (it gets them as whole numbers). The expected results are computed in double precision
by the plain NumPy implementation of the method below, written from the description in
docs/processes/dynamic_range_compression.md, and stored rounded to float.

The method, in short (the process's file says more). One pass on a plane y with values in 0..1:

    c_0 = 1 - y
    c_{j+1} = c_j smoothed with h = (1, 4, 6, 4, 1) / 16, taps 2^j apart, rows and columns,
              the border reflected with the edge sample repeated (... c b a | a b c ...)
    J = sum over j < layers of (1 - c_j / c_{j+1}), a term 1 where c_{j+1} is not above 0;
        where the kernel, 4 * 2^j + 1 samples wide, is wider than the shorter side of the
        plane, c_{j+1} = 0 and the term is 1 - c_j / 1e-7
    N = (J - min J) / (max J - min J) over the whole image and all planes (0 if flat)
    pass(y) = y^(1 - overdrive) N, then the midtones balance (none; automatic: the midtone
              transfer function that brings the median of the pass's result back to the median
              of its input y, both over all planes together; manual: the given midtone)

With smoothing "median", c_{j+1} is instead the median scale of radius 2^j of c_j (median_scale
below: the mean of the medians over the discs dx^2 + dy^2 <= r^2 and <= r^2 + r, by sorting every
window), at every scale, none being too wide; the rest is the same.

Iterations repeat the pass, every second one on 1 - x with the result inverted back when
inverted_iterations is on; the lightness mask mixes the pass's input and its balanced result,
weighted by L* / 100 of the input's pixel where the pass has red, green and blue, else by the input
itself. Then the two ringing corrections (fine_correction and broad_correction
below), and the amount mixes the result with the input. Colour: the three channels
together, the CIE L* of CIE L*a*b* (sRGB decoded, the sRGB matrix adapted to D50, D50 white), or
the HSL lightness (max + min) / 2; with preserve_hue the channels together and then the hue
angle of CIE LCh taken from the input, and the chroma multiplied by t^2 (3 - 2 t), t = (d - 2^-20)
/ (2^-8 - 2^-20) limited to 0..1 and d the largest less the smallest sample of the input's pixel:
no colour where the input is grey, all of it from d = 2^-8 on.
"""

import argparse
import sys

import numpy as np

H = np.array([1.0, 4.0, 6.0, 4.0, 1.0]) / 16.0
QUANTUM = 65536


# --- The method ----------------------------------------------------------------------------------

def reflected(n, offset):
    """Positions 0 .. n-1 moved by offset, reflected at the borders with the edge sample
    repeated, and again beyond one length (period 2n)."""
    i = np.mod(np.arange(n) + offset, 2 * n)
    return np.where(i >= n, 2 * n - 1 - i, i)


def smooth_axis(c, j, axis):
    """One pass of the smoothing at scale j along an axis. The sum is taken as
    centre 6/16, then the outer pair 1/16, then the inner pair 4/16, as the engine does."""
    n = c.shape[axis]
    s = 2 ** j
    take = lambda offset: np.take(c, reflected(n, offset), axis=axis)
    out = c * H[2]
    out = out + (take(-2 * s) + take(2 * s)) * H[0]
    out = out + (take(-s) + take(s)) * H[1]
    return out


def smooth(c, j):
    """Columns first, then rows."""
    return smooth_axis(smooth_axis(c, j, 0), j, 1)


def kernel_fits(j, shape):
    """Whether the kernel at scale j, 4 * 2^j + 1 samples wide, fits into the shorter side."""
    return 4 * 2 ** j + 1 <= min(shape)


def plain_median(values):
    """The middle value of the values sorted along the first axis, or the mean of the two middle
    values for an even count."""
    s = np.sort(values, axis=0)
    n = s.shape[0]
    if n % 2 == 1:
        return s[n // 2]
    return (s[n // 2 - 1] + s[n // 2]) / 2.0


def median_scale(c, radius):
    """One scale of the median transform: at every sample the mean of the median over the disc
    dx^2 + dy^2 <= r^2 and the median over the disc dx^2 + dy^2 <= r^2 + r, the border reflected
    with the edge sample repeated (the test images have no NaN or infinite sample)."""
    h, w = c.shape
    inner, outer = [], []
    for dy in range(-radius, radius + 1):
        for dx in range(-radius, radius + 1):
            d2 = dx * dx + dy * dy
            if d2 > radius * radius + radius:
                continue
            shifted = c[reflected(h, dy)][:, reflected(w, dx)]
            outer.append(shifted)
            if d2 <= radius * radius:
                inner.append(shifted)
    return (plain_median(np.stack(inner)) + plain_median(np.stack(outer))) / 2.0


def detail_sum(y, layers, smoothing="wavelet"):
    c = 1.0 - y
    total = np.zeros_like(y)
    for j in range(layers):
        if smoothing == "median":
            # True medians at every scale: none is too wide for the plane.
            c1 = median_scale(c, 2 ** j)
            positive = c1 > 0
            total += np.where(positive, 1.0 - c / np.where(positive, c1, 1.0), 1.0)
            c = c1
            continue
        if not kernel_fits(j, y.shape):
            total += 1.0 - c / 1e-7
            c = np.zeros_like(c)
            continue
        c1 = smooth(c, j)
        positive = c1 > 0
        total += np.where(positive, 1.0 - c / np.where(positive, c1, 1.0), 1.0)
        c = c1
    return total


def one_pass(planes, layers, overdrive, smoothing="wavelet"):
    """planes: (planes, height, width); one normalisation over all of them."""
    j = np.stack([detail_sum(p, layers, smoothing) for p in planes])
    lo, hi = j.min(), j.max()
    n = np.zeros_like(j) if not hi > lo else (j - lo) / (hi - lo)
    return planes ** (1.0 - overdrive) * n


def mtf(m, x):
    return (m - 1.0) * x / ((2.0 * m - 1.0) * x - m)


def into_range(x):
    """x unchanged if it lies within 0..1, else scaled linearly so that its least value becomes 0
    and its greatest 1 (all planes together)."""
    lo, hi = x.min(), x.max()
    if lo < 0.0 or hi > 1.0:
        return np.clip((x - lo) / (hi - lo), 0.0, 1.0) if hi > lo else np.clip(x, 0.0, 1.0)
    return x


def upper_median(plane):
    """The value at rank n / 2 of the n samples sorted: the upper of the two middle values."""
    s = np.sort(plane.ravel())
    return s[s.size // 2]


def fine_correction(x, planes, amount):
    """The ratio of the result x to the input, scaled to 0..1 over all planes, less its median in
    each plane, subtracted 10 times the amount."""
    d = x.min() + 0.001
    q = (x + d) / (planes + d)
    lo, hi = q.min(), q.max()
    if not hi > lo:
        return x
    q = (q - lo) / (hi - lo)
    return into_range(x - 10.0 * amount * np.stack([p - upper_median(p) for p in q]))


def coarse_levels(y, layers, smoothing="wavelet"):
    """The sum of c_k (c_0 = 1 - y, smoothed k times as in detail_sum) for k = layers - 1,
    layers and layers + 1, each only where its last kernel, 4 * 2^(k-1) + 1 samples wide, fits
    into the smaller side of the plane; with the medians all three."""
    c = 1.0 - y
    total = np.zeros_like(y)
    for j in range(layers + 1):
        if smoothing == "median":
            c = median_scale(c, 2 ** j)
            if j + 1 >= layers - 1:
                total += c
            continue
        c = smooth(c, j)
        if j + 1 >= layers - 1 and kernel_fits(j, y.shape):
            total += c
    return total


def broad_correction(x, planes, amount, layers, smoothing="wavelet"):
    """The amount times 1 - (A - min A) / (max A - min A) added, with A = 3 x + the coarse
    levels of the input: the more, the darker x lies against the large-scale input."""
    a = np.stack([3.0 * xp + coarse_levels(p, layers, smoothing) for xp, p in zip(x, planes)])
    lo, hi = a.min(), a.max()
    m = 1.0 - (a - lo) / (hi - lo) if hi > lo else np.ones_like(a)
    return into_range(x + amount * m)


def compress(planes, layers=6, iterations=1, inverted_iterations=True, overdrive=0.0,
             lightness_mask=False, midtones="automatic", midtones_balance=0.5, amount=1.0,
             fine_ringing=0.0, broad_ringing=0.0, smoothing="wavelet"):
    x = planes.copy()
    for k in range(iterations):
        inverted = inverted_iterations and k % 2 == 1
        y = 1.0 - x if inverted else x
        z = one_pass(y, layers, overdrive, smoothing)
        if midtones == "automatic":
            a, b = np.median(z), np.median(y)
            if 0.0 < a < 1.0 and 0.0 < b < 1.0:
                z = mtf(a * (1.0 - b) / (a * (1.0 - b) + b * (1.0 - a)), z)
        elif midtones == "manual":
            z = mtf(midtones_balance, z)
        if lightness_mask:
            # Weighted by L* / 100 of the pixel for red, green and blue, else by y itself.
            w = to_lab(y)[0] / 100.0 if y.shape[0] == 3 else y
            z = y + w * (z - y)
        x = 1.0 - z if inverted else z
    if fine_ringing > 0.0:
        x = fine_correction(x, planes, fine_ringing)
    if broad_ringing > 0.0:
        x = broad_correction(x, planes, broad_ringing, layers, smoothing)
    return amount * x + (1.0 - amount) * planes


# --- Colour --------------------------------------------------------------------------------------

# The matrix from linear sRGB to XYZ adapted to the D50 white with the Bradford transform, to
# seven decimals; its row sums are the white.
M50 = np.array([[0.4360747, 0.3850649, 0.1430804],
                [0.2225045, 0.7168786, 0.0606169],
                [0.0139322, 0.0971045, 0.7141733]])
W50 = M50.sum(axis=1)
EPSILON = 216.0 / 24389.0
KAPPA = 24389.0 / 27.0


def decode(v):
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def encode(v):
    return np.where(v <= 0.0031308, 12.92 * v, 1.055 * np.maximum(v, 0.0) ** (1.0 / 2.4) - 0.055)


def lab_f(t):
    return np.where(t > EPSILON, np.cbrt(t), (KAPPA * t + 16.0) / 116.0)


def lab_f_inverse(u):
    return np.where(u ** 3 > EPSILON, u ** 3, (116.0 * u - 16.0) / KAPPA)


def to_lab(rgb):
    xyz = np.tensordot(M50, decode(rgb), 1)
    fx, fy, fz = (lab_f(xyz[i] / W50[i]) for i in range(3))
    return np.stack([116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)])


def from_lab(lab):
    fy = (lab[0] + 16.0) / 116.0
    fx = fy + lab[1] / 500.0
    fz = fy - lab[2] / 200.0
    xyz = np.stack([lab_f_inverse(fx) * W50[0], lab_f_inverse(fy) * W50[1],
                    lab_f_inverse(fz) * W50[2]])
    return encode(np.tensordot(np.linalg.inv(M50), xyz, 1))


def hsl_with_lightness(rgb, lightness):
    high, low = rgb.max(0), rgb.min(0)
    old = (high + low) / 2.0
    d = high - low
    s = np.where(d <= 0, 0.0, np.where(old <= 0.5, d / np.maximum(high + low, 1e-30),
                                       d / np.maximum(2.0 - high - low, 1e-30)))
    new_high = np.where(lightness <= 0.5, lightness * (1.0 + s), lightness + s - lightness * s)
    new_low = 2.0 * lightness - new_high
    t = np.where(d > 0, (rgb - low) / np.where(d > 0, d, 1.0), 0.0)
    return new_low + t * (new_high - new_low)


def compress_image(image, colour="rgb", preserve_hue=False, **settings):
    """image: (channels, height, width) in 0..1."""
    if image.shape[0] != 3 or colour == "rgb":
        out = compress(image, **settings)
        if image.shape[0] == 3 and preserve_hue:
            before, after = to_lab(image), to_lab(out)
            t = np.clip((image.max(0) - image.min(0) - 2.0 ** -20) / (2.0 ** -8 - 2.0 ** -20),
                        0.0, 1.0)
            chroma = t ** 2 * (3.0 - 2.0 * t) * np.hypot(after[1], after[2])
            hue = np.arctan2(before[2], before[1])
            out = np.clip(from_lab(np.stack([after[0], chroma * np.cos(hue),
                                             chroma * np.sin(hue)])), 0.0, 1.0)
        return out
    if colour == "lightness":
        lab = to_lab(image)
        lab[0] = 100.0 * compress(lab[0][None] / 100.0, **settings)[0]
        return np.clip(from_lab(lab), 0.0, 1.0)
    lightness = (image.max(0) + image.min(0)) / 2.0
    return np.clip(hsl_with_lightness(image, compress(lightness[None], **settings)[0]), 0.0, 1.0)


# --- The test images -----------------------------------------------------------------------------

def quantised(planes):
    codes = np.rint(np.clip(planes, 0.0, 1.0) * QUANTUM).astype(np.int64)
    return codes, codes.astype(np.float64) / QUANTUM


def gaussian(x, y, cx, cy, sx, sy=None):
    sy = sx if sy is None else sy
    return np.exp(-0.5 * (((x - cx) / sx) ** 2 + ((y - cy) / sy) ** 2))


def scene():
    """A sky with a slope, a bright core with a nucleus and a dark lane, stars and noise."""
    y, x = np.mgrid[0:24, 0:36].astype(float)
    sky = 0.06 + 0.04 * x / 35.0 + 0.02 * y / 23.0
    core = 0.86 * gaussian(x, y, 22.0, 11.0, 5.0, 4.0)
    core *= 1.0 - 0.25 * gaussian(x, y, 25.0, 0.0, 1.2, 1e9)
    core += 0.08 * gaussian(x, y, 21.0, 11.0, 1.0)
    stars = sum(p * gaussian(x, y, cx, cy, s) for cx, cy, p, s in
                [(5, 4, 0.7, 0.8), (30, 19, 0.5, 1.0), (12, 18, 0.9, 0.7), (33, 3, 0.3, 0.6)])
    noise = np.random.default_rng(11).uniform(-0.008, 0.008, x.shape)
    return quantised((sky + core + stars + noise)[None])


def white():
    """A slope with a white square, a white pixel and a white line."""
    y, x = np.mgrid[0:20, 0:30].astype(float)
    plane = 0.2 + 0.5 * x / 29.0 + np.random.default_rng(12).uniform(-0.01, 0.01, x.shape)
    plane[4:8, 18:22] = 1.0
    plane[6, 9] = 1.0
    plane[15, 3:11] = 1.0
    return quantised(plane[None])


def tiny():
    """An image far smaller than the reach of six layers."""
    return quantised(np.random.default_rng(13).uniform(0.1, 0.9, (1, 5, 7)))


def colour():
    """Coloured blobs, one close to white, and a white star on a sky."""
    y, x = np.mgrid[0:18, 0:28].astype(float)
    planes = np.array([0.10, 0.09, 0.11])[:, None, None] * np.ones((3, 18, 28))
    for (r, g, b), cx, cy, s in [((1.0, 0.5, 0.2), 7, 9, 3.0), ((0.3, 0.8, 0.5), 15, 6, 2.5),
                                 ((0.4, 0.45, 1.0), 21, 12, 3.5)]:
        blob = 0.85 * gaussian(x, y, cx, cy, s)
        planes += np.array([r, g, b])[:, None, None] * blob
    planes += np.array([0.98, 0.97, 0.99])[:, None, None] * gaussian(x, y, 24, 3, 0.7)
    planes += np.random.default_rng(14).uniform(-0.006, 0.006, planes.shape)
    return quantised(planes)


def nearly_grey():
    """The blobs of colour() with every second pixel of every second row grey or close to it: the
    distance of its brightest from its darkest sample goes up to 1.25 times 2^-8."""
    planes = colour()[1].copy()
    random = np.random.default_rng(15)
    pixels = planes[:, ::2, ::2]
    count = pixels[0].size
    distance = np.linspace(0.0, 320.0, count).reshape(pixels[0].shape) / QUANTUM
    place = random.uniform(0.0, 1.0, pixels.shape)
    place = (place - place.min(0)) / (place.max(0) - place.min(0))
    pixels[:] = random.uniform(0.1, 0.99, pixels[0].shape) + distance * place
    return quantised(planes)


IMAGES = {"scene": scene(), "white": white(), "tiny": tiny(), "colour": colour(),
          "nearly grey": nearly_grey()}

NONE = {"midtones": "none"}
CASES = [
    ("defaults", "scene", {}),
    ("two layers", "scene", dict(NONE, layers=2)),
    ("six layers", "scene", dict(NONE)),
    ("eight layers", "scene", dict(NONE, layers=8)),
    ("two iterations, inverted", "scene", dict(NONE, iterations=2)),
    ("two iterations, not inverted", "scene", dict(NONE, iterations=2,
                                                   inverted_iterations=False)),
    ("three iterations, inverted, with the mask", "scene",
     dict(NONE, iterations=3, lightness_mask=True)),
    ("overdrive 0.5", "scene", dict(NONE, overdrive=0.5)),
    ("overdrive 1", "scene", dict(NONE, overdrive=1.0)),
    ("lightness mask", "scene", dict(NONE, lightness_mask=True)),
    ("manual midtones balance 0.3", "scene", {"midtones": "manual", "midtones_balance": 0.3}),
    ("amount 0.5", "scene", {"amount": 0.5}),
    ("white pixels, defaults", "white", {}),
    ("white pixels, no midtones balance", "white", dict(NONE)),
    ("smaller than the reach", "tiny", {}),
    ("colour, channels together", "colour", {}),
    ("colour, channels together, no midtones balance", "colour", dict(NONE)),
    ("colour, lightness", "colour", {"colour": "lightness"}),
    ("colour, intensity", "colour", {"colour": "intensity"}),
    ("colour, preserve hue", "colour", {"preserve_hue": True}),
    ("nearly grey pixels, preserve hue", "nearly grey", {"preserve_hue": True}),
    ("nearly grey pixels, preserve hue, three layers, two iterations", "nearly grey",
     {"preserve_hue": True, "layers": 3, "iterations": 2}),
    ("fine ringing correction", "scene", dict(NONE, fine_ringing=0.02)),
    ("fine ringing correction out of range", "scene", dict(NONE, fine_ringing=0.4)),
    ("broad ringing correction", "scene", dict(NONE, layers=2, broad_ringing=0.25)),
    ("broad ringing correction out of range", "white", {"layers": 2, "broad_ringing": 1.0}),
    ("broad ringing correction, one smoothing too wide", "scene",
     dict(NONE, layers=3, broad_ringing=0.4)),
    ("broad ringing correction, all smoothings too wide", "scene",
     dict(NONE, broad_ringing=0.4)),
    ("both corrections, two iterations, automatic balance", "scene",
     {"layers": 2, "iterations": 2, "fine_ringing": 0.01, "broad_ringing": 0.5}),
    ("both corrections, manual balance, amount 0.6", "scene",
     {"midtones": "manual", "midtones_balance": 0.3, "fine_ringing": 0.015,
      "broad_ringing": 0.3, "amount": 0.6}),
    ("both corrections, smaller than the reach", "tiny",
     {"fine_ringing": 0.05, "broad_ringing": 0.2}),
    ("colour, channels together, both corrections", "colour",
     {"layers": 3, "fine_ringing": 0.02, "broad_ringing": 0.3}),
    ("colour, lightness, both corrections", "colour",
     {"colour": "lightness", "layers": 3, "fine_ringing": 0.02, "broad_ringing": 0.3}),
    ("colour, intensity, both corrections", "colour",
     {"colour": "intensity", "layers": 3, "fine_ringing": 0.02, "broad_ringing": 0.3}),
    ("colour, preserve hue, both corrections", "colour",
     {"preserve_hue": True, "layers": 3, "fine_ringing": 0.02, "broad_ringing": 0.3}),
    # Every kernel fits into these images: the balance in each pass, without and with the mask.
    ("three layers, two iterations, automatic balance", "scene", {"layers": 3, "iterations": 2}),
    ("three iterations not inverted, automatic balance, the mask", "scene",
     {"layers": 3, "iterations": 3, "inverted_iterations": False, "lightness_mask": True}),
    ("three layers, two iterations, manual balance 0.3, the mask", "scene",
     {"layers": 3, "iterations": 2, "lightness_mask": True, "midtones": "manual",
      "midtones_balance": 0.3}),
    ("colour, three layers, two iterations, overdrive, the mask", "colour",
     {"layers": 3, "iterations": 2, "overdrive": 0.4, "lightness_mask": True}),
    ("colour, lightness, three layers, two iterations", "colour",
     {"colour": "lightness", "layers": 3, "iterations": 2}),
    # The lightness mask of colour images, every kernel fitting: in RGB by the pixel's L*.
    ("colour, three layers, the mask", "colour", {"layers": 3, "lightness_mask": True}),
    ("colour, mask, three iterations not inverted", "colour",
     {"layers": 3, "iterations": 3, "inverted_iterations": False, "lightness_mask": True,
      "midtones": "manual", "midtones_balance": 0.3}),
    ("colour, mask, two iterations, both corrections", "colour",
     {"layers": 3, "iterations": 2, "lightness_mask": True, "fine_ringing": 0.02,
      "broad_ringing": 0.3}),
    ("colour, mask, preserve hue, two iterations", "colour",
     {"layers": 3, "iterations": 2, "lightness_mask": True, "preserve_hue": True}),
    ("colour, mask, no balance, overdrive 1", "colour",
     dict(NONE, layers=2, iterations=2, overdrive=1.0, lightness_mask=True)),
    ("colour, lightness, mask, two iterations", "colour",
     {"colour": "lightness", "layers": 3, "iterations": 2, "lightness_mask": True}),
    ("colour, intensity, mask, two iterations", "colour",
     {"colour": "intensity", "layers": 3, "iterations": 2, "lightness_mask": True}),
    # The median smoothing, 2 to 4 layers (radii 1 to 8, to 16 for the broad correction).
    ("medians, two layers", "scene", dict(NONE, layers=2, smoothing="median")),
    ("medians, three layers", "scene", {"layers": 3, "smoothing": "median"}),
    ("medians, four layers", "scene", dict(NONE, layers=4, smoothing="median")),
    ("medians, four layers, automatic balance", "scene", {"layers": 4, "smoothing": "median"}),
    ("medians, white pixels", "white", {"layers": 3, "smoothing": "median"}),
    ("medians, smaller than the discs", "tiny", {"layers": 4, "smoothing": "median"}),
    ("medians, two iterations, the mask", "scene",
     {"layers": 3, "iterations": 2, "lightness_mask": True, "smoothing": "median"}),
    ("medians, three iterations not inverted, overdrive 0.5", "scene",
     dict(NONE, layers=3, iterations=3, inverted_iterations=False, overdrive=0.5,
          smoothing="median")),
    ("medians, manual balance 0.3, amount 0.6", "scene",
     {"layers": 2, "midtones": "manual", "midtones_balance": 0.3, "amount": 0.6,
      "smoothing": "median"}),
    ("medians, both corrections", "scene",
     {"layers": 3, "fine_ringing": 0.02, "broad_ringing": 0.3, "smoothing": "median"}),
    ("medians, broad correction, four layers", "scene",
     dict(NONE, layers=4, broad_ringing=0.4, smoothing="median")),
    ("medians, both corrections, smaller than the discs", "tiny",
     {"layers": 3, "fine_ringing": 0.05, "broad_ringing": 0.2, "smoothing": "median"}),
    ("medians, colour", "colour", {"layers": 3, "smoothing": "median"}),
    ("medians, colour, mask, two iterations, both corrections", "colour",
     {"layers": 3, "iterations": 2, "lightness_mask": True, "fine_ringing": 0.02,
      "broad_ringing": 0.3, "smoothing": "median"}),
    ("medians, colour, lightness", "colour",
     {"colour": "lightness", "layers": 3, "smoothing": "median"}),
    ("medians, colour, intensity, mask", "colour",
     {"colour": "intensity", "layers": 2, "lightness_mask": True, "smoothing": "median"}),
    ("medians, colour, preserve hue, four layers", "colour",
     {"preserve_hue": True, "layers": 4, "smoothing": "median"}),
]

DEFAULTS = dict(layers=6, iterations=1, inverted_iterations=True, overdrive=0.0,
                lightness_mask=False, midtones="automatic", midtones_balance=0.5, amount=1.0,
                fine_ringing=0.0, broad_ringing=0.0, colour="rgb", preserve_hue=False,
                smoothing="wavelet")


# --- Output --------------------------------------------------------------------------------------

def float_text(value):
    text = np.format_float_positional(np.float32(value), unique=True, trim="0")
    return text + "F"


def array_lines(values, text):
    lines = []
    line = "    "
    for value in values:
        item = text(value) + ","
        if len(line) + len(item) + 1 > 100:
            lines.append(line.rstrip())
            line = "    "
        line += item + " "
    if line.strip():
        lines.append(line.rstrip())
    return lines


def identifier(name):
    return "".join(ch if ch.isalnum() else "_" for ch in name).replace("__", "_").strip("_")


def cpp_bool(value):
    return "true" if value else "false"


def generate():
    out = [
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "",
        "// Generated by tests/make_dynamic_range_compression_reference.py; do not edit. Synthetic",
        "// test images (samples = code / 65536) and the results of dynamic_range_compression for",
        "// them, computed in double precision by the NumPy implementation in that script and",
        "// rounded to float.",
        "",
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstddef>",
        "#include <cstdint>",
        "#include <span>",
        "#include <string_view>",
        "",
        "namespace starbench::test::compression_reference {",
        "",
        "/// A test image: planes of height rows of width samples, each sample code / 65536.",
        "struct Input {",
        "    std::string_view name;",
        "    std::size_t width;",
        "    std::size_t height;",
        "    std::size_t channels;",
        "    std::span<const std::uint32_t> codes;",
        "};",
        "",
        "/// The settings of a case and its expected result, planes as in Input.",
        "struct Case {",
        "    std::string_view name;",
        "    std::string_view input;",
        "    std::int64_t layers;",
        "    std::int64_t iterations;",
        "    bool inverted_iterations;",
        "    double overdrive;",
        "    bool lightness_mask;",
        "    std::string_view midtones;",
        "    double midtones_balance;",
        "    double fine_ringing;",
        "    double broad_ringing;",
        "    double amount;",
        "    std::string_view colour;",
        "    bool preserve_hue;",
        "    std::string_view smoothing;",
        "    std::span<const float> expected;",
        "};",
        "",
        "// The data are kept as written here, so that formatting the tree leaves them unchanged.",
        "// clang-format off",
    ]
    for name, (codes, _) in IMAGES.items():
        out.append(f"inline constexpr std::uint32_t {identifier(name)}_codes[] = {{")
        out.extend(array_lines(codes.ravel(), str))
        out.append("};")
    case_rows = []
    for name, image, changes in CASES:
        settings = dict(DEFAULTS, **changes)
        _, samples = IMAGES[image]
        colour_settings = {k: settings.pop(k) for k in ("colour", "preserve_hue")}
        result = compress_image(samples, **colour_settings, **settings)
        array = "expected_" + identifier(name)
        out.append(f"inline constexpr float {array}[] = {{")
        out.extend(array_lines(result.ravel(), float_text))
        out.append("};")
        settings.update(colour_settings)
        case_rows.append((name, image, settings, array))
    out.append("")
    out.append(f"inline constexpr std::array<Input, {len(IMAGES)}> inputs{{{{")
    for name, (codes, _) in IMAGES.items():
        channels, height, width = codes.shape
        out.append(f'    {{"{name}", {width}, {height}, {channels}, '
                   f'{identifier(name)}_codes}},')
    out.append("}};")
    out.append("")
    out.append(f"inline constexpr std::array<Case, {len(case_rows)}> cases{{{{")
    for name, image, s, array in case_rows:
        out.append(f'    {{"{name}", "{image}", {s["layers"]}, {s["iterations"]}, '
                   f'{cpp_bool(s["inverted_iterations"])}, {s["overdrive"]!r}, '
                   f'{cpp_bool(s["lightness_mask"])},')
        out.append(f'     "{s["midtones"]}", {s["midtones_balance"]!r}, {s["fine_ringing"]!r}, '
                   f'{s["broad_ringing"]!r}, {s["amount"]!r},')
        out.append(f'     "{s["colour"]}", {cpp_bool(s["preserve_hue"])}, "{s["smoothing"]}", '
                   f'{array}}},')
    out.append("}};")
    out.append("// clang-format on")
    out.append("")
    out.append("} // namespace starbench::test::compression_reference")
    return "\n".join(out) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--output", required=True)
    arguments = parser.parse_args()
    text = generate()
    with open(arguments.output, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
