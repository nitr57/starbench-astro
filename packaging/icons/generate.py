#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the icon files of the program from the SVG drawings in this folder.

The drawings are the sources; what this script writes is committed beside them, so that a build
needs none of the tools below:

    png/starbench-<size>.png  the application icon at 16, 20, 24 and 32 pixels from the drawings
                              made for those sizes (icon-<size>.svg), and at 40, 48, 64, 128, 256
                              and 512 from icon.svg; the program carries them as resources and
                              the Linux installation as the icons of the hicolor theme
    starbench.ico             for the Windows program (app/windows/starbench.rc.in): the same
                              images at 16, 20, 24, 32, 40, 48 and 64 pixels as 32-bit bitmaps
                              and at 256 as PNG
    Starbench.icns            for Starbench.app on macOS: icon-macos.svg at 16 to 1024 pixels,
                              as PNG, for the sizes 16 to 512 at 1x and 2x

and one file of the program's sources:

    app/src/branding_drawing.cpp
                              the mark of icon.svg (its line, star, the light under the curve and
                              the glow) and the lettering of logo-on-dark.svg as path data, from
                              which the program draws its logo on the empty workspace and its
                              start picture (branding.h) sharp at every size and pixel ratio,
                              without a library for SVG

Needs Inkscape 1.x (rendering) and Python 3 with Pillow (re-encoding the PNGs without the
metadata Inkscape writes, and reading them for the bitmaps of the .ico). The .ico and .icns
containers are written by this script itself: both are a directory of entries followed by the
images, which needs no further tool. The path data needs neither; --drawing writes only it.

Usage: packaging/icons/generate.py [--drawing]   (from anywhere; writes into this folder and
       app/src/branding_drawing.cpp)

Inkscape runs without a display, with its home and cache folders in a temporary folder, so that
it neither needs a desktop session nor touches the user's settings.
"""

import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ElementTree
from pathlib import Path

HERE = Path(__file__).resolve().parent
PNG_DIR = HERE / "png"
DRAWING_CODE = HERE.parent.parent / "app" / "src" / "branding_drawing.cpp"
SVG = "{http://www.w3.org/2000/svg}"

# Sizes with a drawing of their own, and the sizes rendered from icon.svg.
DRAWN_SIZES = (16, 20, 24, 32)
MASTER_SIZES = (40, 48, 64, 128, 256, 512)
ICO_SIZES = (16, 20, 24, 32, 40, 48, 64, 256)
# The types of the entries of an .icns file and the size of the image in each (all PNG).
ICNS_ENTRIES = (
    (b"icp4", 16), (b"icp5", 32), (b"icp6", 64), (b"ic07", 128), (b"ic08", 256),
    (b"ic09", 512), (b"ic10", 1024), (b"ic11", 32), (b"ic12", 64), (b"ic13", 256),
    (b"ic14", 512),
)


def render(inkscape, environment, svg, size, target):
    """Renders svg as a square PNG of size pixels and stores it without metadata."""
    from PIL import Image

    raw = target.with_suffix(".inkscape.png")
    subprocess.run(
        [inkscape, "--export-type=png", f"--export-filename={raw}",
         f"--export-width={size}", f"--export-height={size}", str(svg)],
        env=environment, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with Image.open(raw) as image:
        image = image.convert("RGBA")
        if image.size != (size, size):
            sys.exit(f"{svg.name} rendered at {image.size}, not {size} pixels")
        image.save(target, optimize=True)
    raw.unlink()


def png_bytes(path):
    return path.read_bytes()


def bmp_entry(path):
    """An image of an .ico as a 32-bit bitmap: the header, the colours from the bottom row up
    with the alpha, and the 1-bit mask (all visible, as the alpha decides)."""
    from PIL import Image

    with Image.open(path) as image:
        image = image.convert("RGBA")
        width, height = image.size
        rows = []
        for y in range(height - 1, -1, -1):
            row = bytearray()
            for x in range(width):
                r, g, b, a = image.getpixel((x, y))
                row += bytes((b, g, r, a))
            rows.append(bytes(row))
    mask_stride = ((width + 31) // 32) * 4
    header = struct.pack("<IiiHHIIiiII", 40, width, 2 * height, 1, 32, 0,
                         width * height * 4 + mask_stride * height, 0, 0, 0, 0)
    return header + b"".join(rows) + bytes(mask_stride * height)


def write_ico(target):
    images = []
    for size in ICO_SIZES:
        path = PNG_DIR / f"starbench-{size}.png"
        data = png_bytes(path) if size >= 256 else bmp_entry(path)
        images.append((size, data))
    out = io.BytesIO()
    out.write(struct.pack("<HHH", 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for size, data in images:
        side = 0 if size >= 256 else size
        out.write(struct.pack("<BBBBHHII", side, side, 0, 0, 1, 32, len(data), offset))
        offset += len(data)
    for _, data in images:
        out.write(data)
    target.write_bytes(out.getvalue())


def write_icns(target, rendered):
    body = b""
    for kind, size in ICNS_ENTRIES:
        data = rendered[size]
        body += kind + struct.pack(">I", 8 + len(data)) + data
    target.write_bytes(b"icns" + struct.pack(">I", 8 + len(body)) + body)


# --- Path data for the program ----------------------------------------------------------------

# The operations of a path in the program's data and how many points follow each: move and line
# one, quadratic two, cubic three, close none (branding_drawing.h).
PATH_OPERATIONS = {"M": (0, 1), "L": (1, 1), "Q": (2, 2), "C": (3, 3), "Z": (4, 0)}
NUMBER = r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?"


def path_numbers(d):
    """The path d, in the absolute commands M, L, H, V, Q, C and Z that the drawings use, as the
    program's stream of numbers: each operation followed by its coordinates."""
    tokens = re.findall(r"[A-Za-z]|" + NUMBER, d)
    out = []
    x = y = 0.0
    command = None
    i = 0
    while i < len(tokens):
        if tokens[i].isalpha():
            command = tokens[i]
            i += 1
            if command not in "MLHVQCZ":
                sys.exit(f"path command {command} in a drawing: not read by this script")
            if command == "Z":
                out.append(PATH_OPERATIONS["Z"][0])
                continue
        if command == "H":
            x = float(tokens[i])
            i += 1
            out += [PATH_OPERATIONS["L"][0], x, y]
            continue
        if command == "V":
            y = float(tokens[i])
            i += 1
            out += [PATH_OPERATIONS["L"][0], x, y]
            continue
        operation, points = PATH_OPERATIONS[command]
        values = [float(token) for token in tokens[i:i + 2 * points]]
        i += 2 * points
        out.append(operation)
        out += values
        x, y = values[-2], values[-1]
        if command == "M":
            # Further pairs after a move are lines, as in SVG.
            command = "L"
    return out


def number_text(value, digits=4):
    text = f"{value:.{digits}f}".rstrip("0")
    text = text + "0" if text.endswith(".") else text
    return "0.0" if text == "-0.0" else text


def array_code(name, numbers):
    lines = []
    line = "   "
    for value in numbers:
        item = f" {number_text(value)}f,"
        if len(line) + len(item) > 100:
            lines.append(line)
            line = "   "
        line += item
    lines.append(line)
    return f"constexpr float {name}[] = {{\n" + "\n".join(lines) + "\n};\n"


def colour_code(text):
    if not re.fullmatch(r"#[0-9a-fA-F]{6}", text or ""):
        sys.exit(f"colour {text} is not of the form #rrggbb")
    return "0x" + text[1:].lower()


def element(tree, kind, identifier):
    for found in tree.iter(SVG + kind):
        if found.get("id") == identifier:
            return found
    sys.exit(f"no {kind} with the id {identifier}")


def gradient_stops(tree, identifier):
    """The colour and opacity of the first and the last stop of a gradient in one colour."""
    for kind in ("linearGradient", "radialGradient"):
        for found in tree.iter(SVG + kind):
            if found.get("id") == identifier:
                stops = [(stop.get("stop-color"), float(stop.get("stop-opacity")))
                         for stop in found.iter(SVG + "stop")]
                if len({colour for colour, _ in stops}) != 1:
                    sys.exit(f"the gradient {identifier} is expected in one colour")
                return stops[0][0], stops[0][1], stops[-1][1]
    sys.exit(f"no gradient {identifier}")


def mark_transform(text):
    """The transform of the logo's mark, translate(a b) scale(s) translate(c d), as the scale s
    and the offsets of x' = s x + dx and y' = s y + dy."""
    match = re.fullmatch(rf"translate\(({NUMBER}) ({NUMBER})\) scale\(({NUMBER})\) "
                         rf"translate\(({NUMBER}) ({NUMBER})\)", text)
    if not match:
        sys.exit(f"the mark of the logo has a transform this script does not read: {text}")
    a, b, scale, c, d = (float(value) for value in match.groups())
    return scale, a + scale * c, b + scale * d


def drawing_code():
    """The source of app/src/branding_drawing.cpp."""
    icon = ElementTree.parse(HERE / "icon.svg")
    logo = ElementTree.parse(HERE / "logo-on-dark.svg")
    profile = element(icon, "path", "profile")
    star = element(icon, "path", "star")
    light = element(icon, "path", "light")
    glow = element(icon, "circle", "glow")
    light_colour, light_top, light_bottom = gradient_stops(icon, "light-fill")
    glow_colour, glow_centre, glow_edge = gradient_stops(icon, "glow-fill")
    view_box = [float(value) for value in logo.getroot().get("viewBox").split()]
    scale, dx, dy = mark_transform(element(logo, "g", "mark").get("transform"))
    name = element(logo, "g", "name")
    descriptor = element(logo, "g", "descriptor")

    def letters(group):
        numbers = []
        for path in group.iter(SVG + "path"):
            numbers += path_numbers(path.get("d"))
        return numbers

    def listed(values):
        return ", ".join(number_text(float(value), 6) for value in values)

    arrays = "\n".join([
        array_code("profile", path_numbers(profile.get("d"))),
        array_code("star", path_numbers(star.get("d"))),
        array_code("light", path_numbers(light.get("d"))),
        array_code("name", letters(name)),
        array_code("descriptor", letters(descriptor)),
    ])
    return f"""// SPDX-License-Identifier: GPL-3.0-or-later

// Made by packaging/icons/generate.py from icon.svg and logo-on-dark.svg there: change the
// drawings and run the script rather than editing this file.

#include "branding_drawing.h"

namespace starbench::app {{

namespace {{

// clang-format off
{arrays}// clang-format on

}} // namespace

const BrandingDrawing& branding_drawing() {{
    static const BrandingDrawing drawing{{
        .profile = profile,
        .profile_width = {number_text(float(profile.get("stroke-width")))},
        .profile_colour = {colour_code(profile.get("stroke"))},
        .star = star,
        .star_colour = {colour_code(star.get("fill"))},
        .light = light,
        .light_colour = {colour_code(light_colour)},
        .light_opacity = {{{listed([light_top, light_bottom])}}},
        .glow_centre = {{{listed([glow.get("cx"), glow.get("cy")])}}},
        .glow_radius = {number_text(float(glow.get("r")))},
        .glow_colour = {colour_code(glow_colour)},
        .glow_opacity = {{{listed([glow_centre, glow_edge])}}},
        .logo_box = {{{listed(view_box)}}},
        .mark_to_logo = {{{listed([scale, dx, dy])}}},
        .name = name,
        .name_colour = {colour_code(name.get("fill"))},
        .descriptor = descriptor,
        .descriptor_colour = {colour_code(descriptor.get("fill"))},
    }};
    return drawing;
}}

}} // namespace starbench::app
"""


def main():
    if sys.argv[1:] not in ([], ["--drawing"]):
        sys.exit("usage: generate.py [--drawing]")
    DRAWING_CODE.write_bytes(drawing_code().encode("utf-8"))
    if sys.argv[1:] == ["--drawing"]:
        return
    inkscape = shutil.which("inkscape")
    if not inkscape:
        sys.exit("Inkscape 1.x is needed (inkscape on the PATH)")
    PNG_DIR.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="starbench-icons-") as temporary:
        work = Path(temporary)
        environment = {key: value for key, value in os.environ.items()
                       if key not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS")}
        for key in ("HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME",
                    "XDG_RUNTIME_DIR"):
            folder = work / key.lower()
            folder.mkdir(mode=0o700)
            environment[key] = str(folder)

        for size in DRAWN_SIZES:
            render(inkscape, environment, HERE / f"icon-{size}.svg", size,
                   PNG_DIR / f"starbench-{size}.png")
        for size in MASTER_SIZES:
            render(inkscape, environment, HERE / "icon.svg", size,
                   PNG_DIR / f"starbench-{size}.png")
        write_ico(HERE / "starbench.ico")

        macos = {}
        for size in sorted({size for _, size in ICNS_ENTRIES}):
            target = work / f"macos-{size}.png"
            render(inkscape, environment, HERE / "icon-macos.svg", size, target)
            macos[size] = png_bytes(target)
        write_icns(HERE / "Starbench.icns", macos)


if __name__ == "__main__":
    main()
