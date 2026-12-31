# SPDX-License-Identifier: GPL-3.0-or-later
"""Check a synthetic Wayland client trace from an isolated test session.

Run Ctrl+C, Meta+F11, Meta, then all four Ctrl+Meta orderings with
one successful paste per attempt, and finally Meta again. Use a blank
test client with no other keyboard input. Do not capture a real session.
"""
import re
import sys


def check(lines):
    events = []
    for line in lines:
        match = re.search(r"wl_keyboard#\d+\.(key|modifiers)\(([^)]+)\)", line)
        if not match:
            continue
        fields = [int(x) for x in match[2].split(",")]
        if match[1] == "key":
            events.append(("key", fields[2], fields[3]))
        else:
            if events or fields[1]:
                events.append(("mods", fields[1]))

    def sequence(mod, mask, key=None):
        return ([("key", mod, 1), ("mods", mask)]
                + ([] if key is None else [("key", key, 1), ("key", key, 0)])
                + [("key", mod, 0), ("mods", 0)])

    # Left Ctrl = 29, Left Meta = 125, C = 46, F11 = 87, V = 47.
    meta = sequence(125, 64)
    expected = (sequence(29, 4, 46) + sequence(125, 64, 87) + meta
                + sequence(29, 4, 47) * 4 + meta)
    if events != expected:
        raise ValueError("Unexpected key or modifier events in synthetic trace")


if __name__ == "__main__":
    check(sys.stdin)
    print("Remote input sequence passed")
