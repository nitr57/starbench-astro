# SPDX-License-Identifier: GPL-3.0-or-later

"""Writes tests/adaptive_histogram_equalisation_reference.h, the expected results for
adaptive_histogram_equalisation.

Run, from the top of the repository,

    python3 -I tests/make_adaptive_histogram_equalisation_reference.py \\
        --output tests/adaptive_histogram_equalisation_reference.h

It needs NumPy. Synthetic images from a seeded generator, finite samples quantised to multiples
of 2^-16 (ties to even). The codes store those integers and three sentinels. Compute in double
throughout, except for rounding each node table once to float and the final samples to float.

Contrast limiting: S. M. Pizer et al., "Adaptive histogram equalization and its variations",
Computer Vision, Graphics, and Image Processing 39 (1987) 355-368, section 4.2,
DOI 10.1016/S0734-189X(87)80186-X. The name CLAHE comes from K. Zuiderveld, Graphics Gems IV
(1994) 474-485 (origin of the name only, chapter not consulted).

Parameters: region_size W = 64..4096 in steps of four (256), contrast_limit S = 1..10 (2),
amount a = 0..1 (0.5), colour = brightness (default) or each_channel. If S = 1 or a = 0,
copy the input bit for bit without processing.

For RGB in brightness mode the working plane is I = ((R + G) + B) / 3, valid where all three
channels are finite. Otherwise process each plane separately, using its own finite samples.
Invalid samples (whole pixels for I) contribute nothing and are copied unchanged. For a valid
value v take c = clamp(v, 0, 1), b = min(n - 1, floor(c * n)), f = (c * n) - b, including
f = 1 at c = 1. Here n is the greatest power of two <= W^2 / 16, clamped to 256..4096, even
at edges. Evaluate the operations as grouped below, with no fused multiply-add.

Blocks of D = W / 4 pixels on a side start at the image origin, cut short at the edges. Node
(i, j) is at the corner (i D, j D) between pixels, i = -1 through ceil(width / D) + 1 and
likewise for j with height. Count bins h in the surrounding four by four blocks, directly here
from the pixels in [i D - W/2, i D + W/2) and likewise in y, intersected with the image.
No padding or reflection. N = sum h. Even one valid sample suffices. For N = 0 use m[k] = k/n.
This rule cannot affect any result. Each valid pixel lies in all 16 windows used for it,
and invalid samples are copied.

For N > 0 set C = (S * N) / n. If max h <= C, use h' = h (full equalisation). Otherwise solve
sum max(h - P, 0) = n * (C - P). With counts d sorted in descending order, indexed from zero,
take the first k = 1..n-1 with d[k] <= P_k, where
    P_k = ((S * N) - sum(d[:k])) / (n - k).
Sum the integer prefix before subtracting it. Only counts strictly above P_k belong to the
prefix. Set P = clamp(P_k, 0, C) for round-off and use
h' = min(h, P) + (C - P), without rounding counts. Form m[k] = sum(h'[:k]) / N, accumulating
in increasing bin order, set m[0] = 0 and m[n] = 1, then round the table as above.

At pixel (x, y) put u = (x + 0.5) / D, i = floor(u), t = u - i. Use nodes i-1 through i+2
with uniform cubic B-spline weights w0..w3. Put s = 1 - t, t2 = t * t, t3 = t2 * t, then
    w0 = ((s * s) * s) / 6
    w1 = (((3 * t3) - (6 * t2)) + 4) / 6
    w2 = ((((-3 * t3) + (3 * t2)) + (3 * t)) + 1) / 6
    w3 = t3 / 6
and likewise for v0..v3 in y. In each row j = 0..3 from top to bottom, let m0..m3 be
the node values m[b] + (f * (m[b+1] - m[b])) from left to right. Form
    row_j = (((w0 * m0) + (w1 * m1)) + (w2 * m2)) + (w3 * m3)
    M = (((v0 * row_0) + (v1 * row_1)) + (v2 * row_2)) + (v3 * row_3).
Copy v bit for bit outside the open interval (0, 1), though it counted at its clamped value.
Otherwise set J = v + (a * (M - v)). In brightness mode these tests apply to I, not individual
components. Copy the whole pixel for unchanged I.

For changed I use with_brightness (multiscale/opponent_colour.h) with positive_plane = true
and sigma from brightness_noise (multiscale/neighbour_noise.h) on the image being treated.
Put low = 2 * sigma, high = 6 * sigma and change = J - I. For each channel r choose the
proposed value z as follows.
    If (positive_plane && I > low && J > 0) is false, use z = r + change.
    Otherwise, if I < high, set t = (I - low) / (high - low), q = (t * t) * (3 - (2 * t)).
        If q < 1, use z = r + (change * ((1 - q) + ((q * r) / I))).
    In all remaining cases (I >= high or q >= 1) use z = r * (J / I).

Let delta = z - r. Take the minimum of 1 and (max(1, r) - r) / delta over positive deltas.
With this common factor L, use r + (L * delta) (copy r at zero, use z at one), capped at
max(1, r) against round-off. This scales the proposed change without reselecting a branch.
There is no lower clip.

Both RGB fixtures need only the ratio branch for changed I. NaNs separate the extra samples
outside (0, 1) from their neighbours. On each float I plane every finite lag-one difference
has magnitude below 0.005, even after quantisation. Any subset has MAD <= 0.010. On the
neighbour noise blur grid the largest 1/sqrt(2 (1 - rho_1)) is below 2.2, hence
6 sigma <= 6 * 1.4826 * 0.010 * 2.2 < 0.196. We check the difference bound and, only where
I changes, I > 0.196 and J > 0, without implementing the noise estimator.
"""

import argparse
import sys

import numpy as np

QUANTUM = 65536
SPECIAL = {"nan": -1000001, "positive_infinity": -1000002, "negative_infinity": -1000003}


# --- The method ----------------------------------------------------------------------------------

def bin_count(region_size):
    target = region_size ** 2 // 16
    return min(4096, max(256, 1 << (target.bit_length() - 1)))


def limited(h, total, slope):
    n = len(h)
    cap = slope * total / n
    if h.max() <= cap:
        return h

    # Removing a count above the current threshold only lowers the next threshold.
    # The last candidate is at least the smallest count since slope >= 1.
    d = np.sort(h)[::-1]
    prefix = np.cumsum(d[:-1])
    thresholds = (slope * total - prefix) / np.arange(n - 1, 0, -1)
    p = thresholds[np.flatnonzero(d[1:] <= thresholds)[0]]
    p = min(cap, max(0.0, p))
    return np.minimum(h, p) + (cap - p)


def table(h, slope):
    """Cumulative counts in bin order, before rounding to float."""
    total = int(h.sum())
    n = len(h)
    if total == 0:
        return np.arange(n + 1, dtype=float) / n
    counts = limited(h, total, slope)
    # Rounding in p + (cap - p) can put a clipped bin one ULP above the cap.
    cap = slope * total / n
    assert counts.min() >= 0.0 and counts.max() <= np.nextafter(cap, np.inf)
    assert abs(counts.sum() - total) <= 1e-12 * total
    m = np.empty(n + 1)
    m[0] = 0.0
    m[1:] = np.cumsum(counts, dtype=float) / total
    m[n] = 1.0
    return m


def node_tables(bins, valid, region_size, slope, step):
    """Count each window independently. Index zero in either direction denotes node -1."""
    height, width = bins.shape
    n = bin_count(region_size)
    half = region_size // 2

    def windows(length):
        for i in range(-1, (length + step - 1) // step + 2):
            yield slice(max(0, i * step - half), min(length, i * step + half))

    rows, columns = list(windows(height)), list(windows(width))
    tables = np.empty((len(rows), len(columns), n + 1), dtype=np.float32)
    for j, ys in enumerate(rows):
        for i, xs in enumerate(columns):
            window = bins[ys, xs][valid[ys, xs]]
            h = np.bincount(window, minlength=n)
            m = table(h, slope)
            assert m[0] == 0.0 and m[-1] == 1.0 and np.all(m[1:] >= m[:-1])
            tables[j, i] = m
    return tables.astype(float)


def spline(length, step):
    u = (np.arange(length) + 0.5) / step
    i = u.astype(int)
    t = u - i
    square = t * t
    cube = square * t
    s = 1.0 - t
    weights = (s * s * s / 6.0, (3 * cube - 6 * square + 4) / 6.0,
               (-3 * cube + 3 * square + 3 * t + 1) / 6.0, cube / 6.0)
    return i, weights


def interpolate(tables, bins, fraction, step):
    height, width = bins.shape
    i, wx = spline(width, step)
    j, wy = spline(height, step)
    result = np.zeros_like(fraction)
    for dy in range(4):
        row = np.zeros_like(fraction)
        for dx in range(4):
            nodes = (j[:, None] + dy, i + dx)
            left = tables[nodes + (bins,)]
            right = tables[nodes + (bins + 1,)]
            row += wx[dx] * (left + fraction * (right - left))
        result += wy[dy][:, None] * row
    return result


def plane_result(plane, region_size, contrast_limit, amount):
    valid = np.isfinite(plane)
    n = bin_count(region_size)
    step = region_size // 4
    scaled = np.clip(np.where(valid, plane, 0.0), 0.0, 1.0) * n
    bins = np.minimum(scaled.astype(int), n - 1)
    tables = node_tables(bins, valid, region_size, contrast_limit, step)
    mapped = interpolate(tables, bins, scaled - bins, step)
    change = valid & (plane > 0.0) & (plane < 1.0)
    out = plane.copy()
    out[change] += amount * (mapped[change] - plane[change])
    assert np.array_equal(out[~change].view(np.uint64), plane[~change].view(np.uint64))
    return out


def brightness_result(rgb, **settings):
    valid = np.isfinite(rgb).all(axis=0)
    r, g, b = rgb[:, valid]
    intensity = np.full(valid.shape, np.nan)
    intensity[valid] = (r + g + b) / 3.0
    changed = plane_result(intensity, **settings)
    use = valid & (changed != intensity)
    # Bound sigma including the float rounding in brightness_noise.
    for axis in (0, 1):
        assert np.nanmax(abs(np.diff(intensity.astype(np.float32), axis=axis))) < 0.005
    assert 6 * 1.4826 * 0.010 * 2.2 < 0.196 < intensity[use].min()
    assert changed[use].min() > 0.0

    original = rgb[:, use]
    proposed = original * (changed[use] / intensity[use])
    delta = proposed - original
    ceiling = np.maximum(1.0, original)
    limits = np.ones_like(delta)
    np.divide(ceiling - original, delta, out=limits, where=delta > 0.0)
    factor = np.minimum(1.0, limits.min(axis=0))
    assert np.any((factor > 0.0) & (factor < 1.0))
    assert np.any(factor == 0.0)
    result = np.where(factor == 1.0, proposed, original + factor * delta)
    result[:, factor == 0.0] = original[:, factor == 0.0]
    out = rgb.copy()
    out[:, use] = np.minimum(result, ceiling)
    assert np.all(out[:, valid] <= np.maximum(1.0, rgb[:, valid]))
    assert np.array_equal(out[:, ~use].view(np.uint64), rgb[:, ~use].view(np.uint64))
    return out


def equalise(image, colour, **settings):
    if settings["contrast_limit"] == 1.0 or settings["amount"] == 0.0:
        return image.copy()
    if image.shape[0] == 3 and colour == "brightness":
        return brightness_result(image, **settings)
    return np.stack([plane_result(p, **settings) for p in image])


# --- The test images -----------------------------------------------------------------------------

def quantised(planes):
    finite = np.isfinite(planes)
    codes = np.rint(np.where(finite, planes, 0.0) * QUANTUM).astype(np.int32)
    codes[np.isnan(planes)] = SPECIAL["nan"]
    codes[np.isposinf(planes)] = SPECIAL["positive_infinity"]
    codes[np.isneginf(planes)] = SPECIAL["negative_infinity"]
    return codes, np.where(finite, codes / QUANTUM, planes)


def gaussian(x, y, cx, cy, sx, sy):
    return np.exp(-0.5 * (((x - cx) / sx) ** 2 + ((y - cy) / sy) ** 2))


def scene():
    """A sloping sky, an extended object with a nucleus, stars and noise."""
    y, x = np.mgrid[:67, :75].astype(float)
    sky = 0.06 + 0.001 * x + 0.0004 * y
    sky += 0.58 * gaussian(x, y, 42, 30, 13, 7) + 0.22 * gaussian(x, y, 42, 30, 2, 2)
    for cx, cy, peak, s in [(6, 8, 0.78, 0.9), (33, 54, 0.6, 1.4), (67, 25, 0.73, 1.1),
                            (59, 5, 0.51, 0.7), (15, 43, 0.85, 0.8)]:
        sky += peak * gaussian(x, y, cx, cy, s, s)
    sky += np.random.default_rng(41).uniform(-0.009, 0.009, sky.shape)
    return quantised(sky[None])


def special():
    """Odd step and incomplete blocks. The one-sample window has negligible weight."""
    plane = np.random.default_rng(42).uniform(0.06, 0.35, (35, 35))
    plane[3, :7] = [-0.125, 0.0, 1.0, 1.25, np.nan, np.inf, -np.inf]
    plane[-1, -1] = np.nan
    plane[-1, 17:-2] = np.inf
    return quantised(plane[None])


def island():
    """All 16 contributing windows contain just the central sample."""
    plane = np.full((1, 7, 9), np.nan)
    plane[0, 3, 4] = 60.5 / 256
    return quantised(plane)


def small():
    y, x = np.mgrid[:30, :40].astype(float)
    plane = 0.15 + 0.7 * gaussian(x, y, 18, 12, 9, 6)
    return quantised((plane + np.random.default_rng(43).uniform(-0.005, 0.005, x.shape))[None])


def colour(edges=False):
    """Vary the colour at nearly constant local brightness, including saturated highlights."""
    y, x = np.mgrid[:20, :30].astype(float)
    sky = 0.265 + 0.0038 * x + 0.0009 * y
    sky += np.random.default_rng(44).uniform(-0.0004, 0.0004, x.shape)
    red = 0.18 * gaussian(x, y, 9, 11, 5, 4)
    blue = 0.25 * gaussian(x, y, 19, 7, 3, 5)
    rgb = np.stack([sky + red, sky - red - blue, sky + blue])
    for channel, row, peak in [(0, 5, 0.98), (1, 8, 0.995), (2, 12, 0.99),
                               (0, 16, 1.0), (1, 18, 1.05)]:
        rgb[:, row, 28] = (3.0 * sky[row, 28] - peak) / 2.0
        rgb[channel, row, 28] = peak
    rgb[2, 3, 5] = np.nan
    if edges:
        # Keep the four brightnesses out of lag-one pairs, but in the histograms.
        rgb[:, :2, :8] = np.nan
        for x, intensity in enumerate((-0.125, 0.0, 1.0, 1.125)):
            rgb[:, 0, 2 * x] = (intensity + 0.25, intensity, intensity - 0.25)
    return quantised(rgb)


IMAGES = {
    "scene": scene(),
    "special": special(),
    "small": small(),
    "centre": quantised(np.full((1, 7, 9), 60.5 / 256)),
    "boundary": quantised(np.full((1, 7, 9), 61.0 / 256)),
    # Every even bin has two samples, exactly at the cap, and every odd bin is empty.
    "at_cap": quantised((2 * (np.arange(256).reshape(1, 16, 16) % 128) + 0.5) / 256),
    "colour": colour(),
    "tiny": quantised(np.array([[[0.08, 0.13, 0.27], [0.19, 0.52, 0.91]]])),
    "island": island(),
    "colour_edges": colour(edges=True),
}

DEFAULTS = dict(region_size=256, contrast_limit=2.0, amount=0.5, colour="brightness")
CASES = [
    ("sky", "scene", dict(region_size=64, amount=1.0)),
    ("half amount", "scene", dict(region_size=64, contrast_limit=3.5)),
    ("special values", "special", dict(region_size=68, amount=1.0)),
    ("smaller than the window", "small", dict(region_size=128, amount=1.0)),
    ("bin centre", "centre", dict(region_size=64, amount=1.0)),
    ("bin boundary", "boundary", dict(region_size=64, amount=1.0)),
    ("full equalisation", "at_cap", dict(region_size=64, amount=1.0)),
    ("each channel", "colour", dict(region_size=64, amount=1.0, colour="each_channel")),
    ("brightness", "colour", dict(region_size=64, amount=1.0)),
    ("defaults", "small", {}),
    ("512 bins", "small", dict(region_size=124, contrast_limit=2.3, amount=0.73)),
    ("tiny image", "tiny", dict(region_size=64, amount=1.0)),
    ("single valid pixel", "island", dict(region_size=64, amount=1.0)),
    ("2048 bins", "small", dict(region_size=200, amount=1.0)),
    ("bin limit", "small", dict(region_size=512, amount=1.0)),
    ("brightness half amount", "colour_edges", dict(region_size=64)),
]


def check_method():
    assert bin_count(200) == 2048 and bin_count(512) == 4096
    rgb = IMAGES["colour_edges"][1]
    assert np.array_equal(rgb[:, 0, :8:2].mean(axis=0), [-0.125, 0.0, 1.0, 1.125])

    for neutral in (dict(contrast_limit=1.0), dict(amount=0.0)):
        for name in ("special", "colour"):
            image = IMAGES[name][1]
            result = equalise(image, **dict(DEFAULTS, **neutral))
            assert np.array_equal(image.view(np.uint64), result.view(np.uint64))

    # A constant 3 x 3 image at 0.25 with region size 64. The clipped bin rounds
    # one double above the cap when the excess is added back.
    h = np.zeros(256, dtype=int)
    h[64] = 9
    m = table(h, 1.7)
    assert abs(m[64] - 0.25 * (1.0 - 0.7 / 255)) < 1e-13

    # One occupied bin: P/N = (S-1)/(n-1). The uniform part has mass 1-P/N,
    # and the remaining mass P/N enters the curve in proportion to the bin fraction.
    for name in ("centre", "boundary"):
        image = IMAGES[name][1]
        v = image.flat[0]
        for n in (256, 1024, 2048, 4096):
            b = int(n * v)
            fraction = n * v - b
            h = np.zeros(n, dtype=int)
            h[b] = image.size
            for slope in (2.0, 3.5, 10.0):
                m = table(h, slope)
                mapped = m[b] + fraction * (m[b + 1] - m[b])
                expected = v + (slope - 1.0) / (n - 1) * (fraction - v)
                assert abs(mapped - expected) < 1e-13


# --- Output --------------------------------------------------------------------------------------

def float_text(value):
    if np.isnan(value):
        return "std::numeric_limits<float>::quiet_NaN()"
    if np.isinf(value):
        return ("-" if value < 0 else "") + "std::numeric_limits<float>::infinity()"
    return np.format_float_positional(np.float32(value), unique=True, trim="0") + "F"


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


def generate():
    check_method()
    out = [
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "",
        "// Generated by tests/make_adaptive_histogram_equalisation_reference.py. Do not edit.",
        "// Synthetic images and the expected results computed in double by NumPy, with node",
        "// tables and final samples rounded to float.",
        "",
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstddef>",
        "#include <cstdint>",
        "#include <limits>",
        "#include <span>",
        "#include <string_view>",
        "",
        "namespace starbench::test::equalisation_reference {",
        "",
    ]
    for name, code in SPECIAL.items():
        out.append(f"inline constexpr std::int32_t {name}_code = {code};")
    out.extend([
        "",
        "/// Planes of height rows of width samples. Except for the codes above, "
        "sample = code / 65536.0F.",
        "struct Input {",
        "    std::string_view name;",
        "    std::size_t width;",
        "    std::size_t height;",
        "    std::size_t channels;",
        "    std::span<const std::int32_t> codes;",
        "};",
        "",
        "/// The settings of a case and its expected result, planes as in Input.",
        "struct Case {",
        "    std::string_view name;",
        "    std::string_view input;",
        "    std::int64_t region_size;",
        "    double contrast_limit;",
        "    double amount;",
        "    std::string_view colour;",
        "    std::span<const float> expected;",
        "};",
        "",
        "// clang-format off",
    ])
    for name, (codes, _) in IMAGES.items():
        out.append(f"inline constexpr std::int32_t {name}_codes[] = {{")
        out.extend(array_lines(codes.ravel(), str))
        out.append("};")
    case_rows = []
    for name, image, changes in CASES:
        settings = dict(DEFAULTS, **changes)
        result = equalise(IMAGES[image][1], **settings)
        array = "expected_" + name.replace(" ", "_")
        out.append(f"inline constexpr float {array}[] = {{")
        out.extend(array_lines(result.ravel(), float_text))
        out.append("};")
        case_rows.append((name, image, settings, array))
    out.append("")
    out.append(f"inline constexpr std::array<Input, {len(IMAGES)}> inputs{{{{")
    for name, (codes, _) in IMAGES.items():
        channels, height, width = codes.shape
        out.append(f'    {{"{name}", {width}, {height}, {channels}, {name}_codes}},')
    out.append("}};")
    out.append("")
    out.append(f"inline constexpr std::array<Case, {len(case_rows)}> cases{{{{")
    for name, image, s, array in case_rows:
        out.append(f'    {{"{name}", "{image}", {s["region_size"]}, {s["contrast_limit"]!r}, '
                   f'{s["amount"]!r}, "{s["colour"]}",')
        out.append(f'     {array}}},')
    out.append("}};")
    out.append("// clang-format on")
    out.append("")
    out.append("} // namespace starbench::test::equalisation_reference")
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
