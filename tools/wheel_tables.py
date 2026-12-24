# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes the app's copy of the lamp's colour wheels and their Christmas colours (WheelTables.java) from src/wheels.h, the one source the daemon
compiles, so the app and the daemon can't drift apart.
    python3 tools/wheel_tables.py SRC/wheels.h OUT/WheelTables.java
"""
import re
import sys


def main(src, out):
    text = open(src, encoding="utf-8").read()
    tables = {}
    for m in re.finditer(r"\b(KIA|HYUNDAI)_([RGB])\[64\]\s*=\s*\{([^}]*)\}", text):
        name, body = m.group(1) + "_" + m.group(2), m.group(3)
        values = [int(v) for v in body.replace("\n", " ").split(",") if v.strip()]
        if len(values) != 64 or not all(0 <= v <= 255 for v in values):
            sys.exit(f"wheel_tables: {name} in {src} must hold 64 values from 0 to 255")
        tables[name] = values
    for m in re.finditer(r"\b(KIA|HYUNDAI)_XMAS\[4\]\s*=\s*\{([^}]*)\}", text):
        values = [int(v) for v in m.group(2).split(",")]
        if len(values) != 4 or not all(0 <= v < 64 for v in values):
            sys.exit(f"wheel_tables: {m.group(1)}_XMAS in {src} must hold 4 wheel indexes from 0 to 63")
        tables[m.group(1) + "_XMAS"] = values
    want = [m + "_" + c for m in ("KIA", "HYUNDAI") for c in ("R", "G", "B", "XMAS")]
    missing = [n for n in want if n not in tables]
    if missing:
        sys.exit("wheel_tables: not found in %s: %s" % (src, ", ".join(missing)))
    lines = ["// Generated from src/wheels.h by tools/wheel_tables.py: edit that file, not this one.",
             "package ambientplus.app;", "", "final class WheelTables {", "    private WheelTables() { }"]
    for n in want:
        lines.append("    static final int[] %s = {%s};" % (n, ",".join(str(v) for v in tables[n])))
    lines.append("}")
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
