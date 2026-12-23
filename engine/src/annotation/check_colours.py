# SPDX-License-Identifier: GPL-3.0-or-later

"""Computes the colours of the markers and designations of Annotation (kind_colour in scene.cpp)
and checks them.

The hues are assigned so that a marker contrasts with the light of its own kind of object: light
blue for emission nebulae and clusters with nebulae (which glow red), pink for reflection nebulae
(which are blue), yellow for star clusters, amber for galaxies, bluish green for planetary
nebulae, lilac for supernova remnants and a greyish lilac for dark nebulae; a nebula of unknown
kind is light grey. Where a colour's contrast with the halo over a bright core (below) falls short
of 4.5, its CIE L* is raised in steps of 0.25 at the same hue (a* and b* kept, the chroma reduced
only where sRGB requires it) until it reaches 4.5.

The checks, printed:

- the contrast (WCAG 2.x) of each colour with the picture under the dark halo that Annotation
  draws around its lines and letters (grey 0.03 at opacity 0.7), over dark sky, a red and a blue
  nebula and a bright core, and without the halo;
- the smallest colour differences (CIE76) between the kinds, for normal colour vision and as
  protanopia, deuteranopia and tritanopia show them, simulated with the matrices of G. M.
  Machado, M. M. Oliveira and L. A. F. Fernandes, "A Physiologically-based Model for Simulation
  of Color Vision Deficiency", IEEE TVCG 15 (2009) 1291-1298, severity 1.0.

The kinds that stay close in colour (star clusters and galaxies, yellow and amber; emission
nebulae and supernova remnants as deuteranopia shows them; emission and reflection nebulae as
protanopia shows them) have markers of different shapes, so that the colour is never the only
sign.

The style Chart (chart_colour in scene.cpp) has a palette of its own, CHART below, for the seven
kinds of an atlas, with the palette of M. Okabe and K. Ito, "Color Universal Design" (2008), as a
guide, lightened where the halo requires it as above. Its designations stay warm white; the
colour marks the symbol and a small disc before the label. Of seven kinds, the closest pairs are
the galaxies and the globular clusters as tritanopia shows them and the globular clusters and
planetary nebulae as protanopia shows them; their symbols (an ellipse, a circle with a cross, a
circle with spikes) differ.

The lines that lie under the markers, LINES below, are checked as they show over the picture:
each colour laid over it at the opacity it is painted with (the grid 0.2, the dashed borders of
the constellations 0.5, their figure lines 0.65 in Chart, 0.5 in Quiet and 0.45 in Poster, which
has no grid). The figure lines are a calm light blue, apart from the warm borders and the faint
grey grid in hue and lightness for every kind of colour vision, and faint enough that a marker's
colour stays the strongest thing about it. Their contrast with the sky stays low on purpose:
they are guides, not text. Over a blue nebula the figure lines and the grid come close in colour
(both are cool and faint there); the form tells them apart: the grid runs from edge to edge
along the coordinates and is labelled, a figure line joins stars and stops short of them.

Run: python3 -I engine/src/annotation/check_colours.py
"""

import itertools
import math

START = {
    "galaxy": "F2B544",
    "cluster": "F0E442",
    "planetary_nebula": "3FD0A8",
    "emission_nebula": "7CC7F0",
    "reflection_nebula": "E39AC4",
    "supernova_remnant": "C9A7FF",
    "dark_nebula": "B9B2D6",
    "nebula": "D9D9D9",
}
GREYS = {"star": 0.93, "other": 0.80}
CHART = {
    "galaxy": "F2B544",
    "open_cluster": "F0E442",
    "globular_cluster": "FF7F5C",
    "planetary_nebula": "3FD0A8",
    "bright_nebula": "8FB8FF",
    "supernova_remnant": "E39AC4",
    "dark_nebula": "DDDDDD",
}
LINES = {
    "grid": ("CCD1DB", 0.2),
    "border": ("DBC794", 0.5),
    "figure (Chart)": ("8FB0E8", 0.65),
    "figure (Quiet)": ("8FB0E8", 0.5),
    "figure (Poster)": ("8FB0E8", 0.45),
}
HALO = (0.03, 0.03, 0.035)
HALO_OPACITY = 0.7
LEAST_CONTRAST = 4.5
# What the picture may show under a marker; the values are Starbench's choice.
BACKGROUNDS = {
    "dark sky": (0.06, 0.06, 0.07),
    "red nebula": (0.85, 0.25, 0.30),
    "blue nebula": (0.30, 0.48, 0.90),
    "bright core": (0.92, 0.92, 0.92),
}
MACHADO = {
    "protanopia": [[0.152286, 1.052583, -0.204868], [0.114503, 0.786281, 0.099216],
                   [-0.003882, -0.048116, 1.051998]],
    "deuteranopia": [[0.367322, 0.860646, -0.227968], [0.280085, 0.672501, 0.047413],
                     [-0.011820, 0.042940, 0.968881]],
    "tritanopia": [[1.255528, -0.076749, -0.178779], [-0.078411, 0.930809, 0.147602],
                   [0.004733, 0.691367, 0.303900]],
}
WHITE = (0.95047, 1.0, 1.08883)


def linear(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def encoded(c):
    c = min(max(c, 0.0), 1.0)
    return 12.92 * c if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055


def luminance(rgb):
    r, g, b = (linear(c) for c in rgb)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(a, b):
    high, low = sorted((luminance(a), luminance(b)), reverse=True)
    return (high + 0.05) / (low + 0.05)


def lab(rgb):
    r, g, b = (linear(c) for c in rgb)
    xyz = (0.4124 * r + 0.3576 * g + 0.1805 * b, 0.2126 * r + 0.7152 * g + 0.0722 * b,
           0.0193 * r + 0.1192 * g + 0.9505 * b)

    def f(t):
        return t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116

    fx, fy, fz = (f(v / w) for v, w in zip(xyz, WHITE))
    return (116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz))


def linear_from_lab(lightness, a, b):
    def f_inverse(t):
        return t ** 3 if t ** 3 > 0.008856 else (t - 16 / 116) / 7.787

    fy = (lightness + 16) / 116
    x = WHITE[0] * f_inverse(fy + a / 500)
    y = f_inverse(fy)
    z = WHITE[2] * f_inverse(fy - b / 200)
    return (3.2406 * x - 1.5372 * y - 0.4986 * z, -0.9689 * x + 1.8758 * y + 0.0415 * z,
            0.0557 * x - 0.2040 * y + 1.0570 * z)


def at_lightness(lightness, a, b):
    scale = 1.0
    while not all(-1e-4 <= c <= 1 + 1e-4 for c in linear_from_lab(lightness, a * scale,
                                                                  b * scale)):
        scale *= 0.98
    return tuple(round(encoded(c), 3) for c in linear_from_lab(lightness, a * scale, b * scale))


def under_halo(background):
    return tuple(HALO_OPACITY * h + (1 - HALO_OPACITY) * c for h, c in zip(HALO, background))


def readable(hex_colour):
    """The colour, its L* raised at the same hue until its contrast over a bright core suffices;
    and the L* it was raised to, or None."""
    rgb = tuple(round(int(hex_colour[i:i + 2], 16) / 255, 3) for i in (0, 2, 4))
    core = under_halo(BACKGROUNDS["bright core"])
    if contrast(rgb, core) >= LEAST_CONTRAST:
        return rgb, None
    lightness, a, b = lab(rgb)
    while True:
        lightness += 0.25
        colour = at_lightness(lightness, a, b)
        if contrast(colour, core) >= LEAST_CONTRAST:
            return colour, lightness


def simulated(rgb, deficiency):
    if deficiency == "normal":
        return rgb
    values = [linear(c) for c in rgb]
    matrix = MACHADO[deficiency]
    return tuple(encoded(sum(matrix[i][j] * values[j] for j in range(3))) for i in range(3))


def contrasts(colour):
    with_halo = " ".join(f"{contrast(colour, under_halo(b)):5.2f}" for b in BACKGROUNDS.values())
    without = " ".join(f"{contrast(colour, b):5.2f}" for b in BACKGROUNDS.values())
    return f"{with_halo} | {without}"


def differences(colours, kinds):
    for deficiency in ("normal", "protanopia", "deuteranopia", "tritanopia"):
        pairs = sorted((math.dist(lab(simulated(colours[a], deficiency)),
                                  lab(simulated(colours[b], deficiency))), a, b)
                       for a, b in itertools.combinations(kinds, 2))
        print(f"{deficiency:12s} smallest differences: " +
              ", ".join(f"{a}/{b} {d:.1f}" for d, a, b in pairs[:3]))


def main():
    colours = {}
    print("start colour, colour used (L* where raised); contrast with the halo over " +
          ", ".join(BACKGROUNDS) + "; without the halo")
    for kind, hex_colour in START.items():
        colour, raised = readable(hex_colour)
        colours[kind] = colour
        note = f" L* {raised:.2f}" if raised is not None else ""
        print(f"{kind:18s} #{hex_colour} {colour}{note} | {contrasts(colour)}")
    for kind, grey in GREYS.items():
        colours[kind] = (grey, grey, grey)
        print(f"{kind:18s} {colours[kind]} | {contrasts(colours[kind])}")
    differences(colours, [kind for kind in START if kind not in ("nebula", "dark_nebula")])
    print()
    print("Chart")
    chart = {}
    for kind, hex_colour in CHART.items():
        colour, raised = readable(hex_colour)
        chart[kind] = colour
        note = f" L* {raised:.2f}" if raised is not None else ""
        print(f"{kind:18s} #{hex_colour} {colour}{note} | {contrasts(colour)}")
    differences(chart, list(CHART))
    print()
    lines()


def rgb_of(hex_colour):
    return tuple(int(hex_colour[i:i + 2], 16) / 255 for i in (0, 2, 4))


def laid_over(colour, opacity, background):
    return tuple(opacity * c + (1 - opacity) * b for c, b in zip(colour, background))


def lines():
    print("Lines: contrast of each line, at its opacity, with " + ", ".join(BACKGROUNDS))
    for name, (hex_colour, opacity) in LINES.items():
        shown = " ".join(
            f"{contrast(laid_over(rgb_of(hex_colour), opacity, b), b):5.2f}"
            for b in BACKGROUNDS.values())
        print(f"{name:18s} #{hex_colour} at {opacity:.2f} | {shown}")
    figures = [name for name in LINES if name.startswith("figure")]
    print("Differences (CIE76) from the grid (g) and the borders (b), as they show, of " +
          ", ".join(figures))
    for background_name, background in BACKGROUNDS.items():
        shown = {name: laid_over(rgb_of(hex_colour), opacity, background)
                 for name, (hex_colour, opacity) in LINES.items()}
        cells = []
        for deficiency in ("normal", "protanopia", "deuteranopia", "tritanopia"):
            def seen(name):
                return lab(simulated(shown[name], deficiency))
            cells.append(f"{deficiency[:5]} " + " ".join(
                f"{other[:1]}{math.dist(seen(figure), seen(other)):.0f}"
                for figure in figures
                for other in ("grid", "border")))
        print(f"{background_name:12s} " + " | ".join(cells))


if __name__ == "__main__":
    main()
