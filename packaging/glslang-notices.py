# SPDX-License-Identifier: GPL-3.0-or-later
"""Inventory glslang's library sources, including platform variants and included headers."""

import argparse
import collections
from pathlib import Path
import re
import sys


def inventory(root):
    if any(p.is_file() for p in root.rglob("NOTICE*")):
        sys.exit("Review upstream NOTICE files before updating glslang")
    groups = collections.defaultdict(list)
    for folder in ("glslang", "SPIRV", "StandAlone"):
        for path in sorted((root / folder).rglob("*")):
            if path.suffix not in {".h", ".hpp", ".cpp", ".c", ".inl", ".y"}:
                continue
            if folder == "StandAlone" and path.suffix == ".cpp":
                continue
            lines = path.read_text(encoding="utf-8-sig").splitlines()
            credits = []
            for i, line in enumerate(lines):
                if re.search(r"copyright.*\d{4}", line, re.I):
                    credit = line.strip(" /*\t")
                    if credit.endswith("Foundation,"):
                        credit += " " + lines[i + 1].strip()
                    credits.append(credit)
            if credits:
                groups[tuple(credits)].append(path.relative_to(root).as_posix())
    if not groups:
        sys.exit("No glslang notices found")
    text = ["SPDX-License-Identifier: BSD-2-Clause AND BSD-3-Clause AND MIT AND Apache-2.0",
            "", "Additional copyright notices for glslang 16.2.0",
            "See glslang LICENSE.txt for the terms, including the Bison exception."]
    for credits, paths in sorted(groups.items()):
        text.extend(["", *credits, *("    " + path for path in paths)])
    return "\n".join(text) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    copy = Path(__file__).parent / "licenses/glslang/COPYRIGHT.txt"
    result = inventory(args.source)
    if args.write:
        copy.write_text(result, encoding="utf-8")
    elif result != copy.read_text(encoding="utf-8"):
        sys.exit("glslang copyright inventory changed. Review before running --write.")
