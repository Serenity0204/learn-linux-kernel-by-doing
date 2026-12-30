#!/usr/bin/env python3
"""flame.py folded.txt > flame.svg    Draws a flame graph from "a;b;c <count>" lines.

Run it on your computer. Point at a box in a browser to see its name and share.
"""
import html
import sys
import zlib

WIDTH, ROW = 1200, 18


def main():
    root = {"n": 0, "kids": {}}
    depth = 0
    for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
        stack, _, count = line.rstrip("\n").rpartition(" ")
        if not stack:
            continue
        frames = stack.split(";")
        depth = max(depth, len(frames))
        node = root
        node["n"] += int(count)
        for name in frames:
            node = node["kids"].setdefault(name, {"n": 0, "kids": {}})
            node["n"] += int(count)
    if not root["n"]:
        sys.exit("no samples in " + sys.argv[1])
    height = (depth + 1) * ROW + 30
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{height}" '
           'font-family="monospace" font-size="11">']

    def draw(name, node, x, level):
        w = WIDTH * node["n"] / root["n"]
        if w < 0.3:
            return
        y = height - (level + 1) * ROW
        seed = zlib.crc32(name.encode())
        color = f"rgb({205 + seed % 50},{80 + (seed >> 8) % 120},40)"
        share = f'{name}: {node["n"]} samples, {100 * node["n"] / root["n"]:.1f}%'
        out.append(f'<g><title>{html.escape(share)}</title><rect x="{x:.1f}" y="{y}" '
                   f'width="{max(w - 0.5, 0.3):.1f}" height="{ROW - 1}" fill="{color}"/>')
        if w > 30:
            out.append(f'<text x="{x + 3:.1f}" y="{y + 12}">{html.escape(name[:int((w - 6) / 6.7)])}</text>')
        out.append("</g>")
        # children in alphabetical order: the x axis is not time
        for kid in sorted(node["kids"]):
            draw(kid, node["kids"][kid], x, level + 1)
            x += WIDTH * node["kids"][kid]["n"] / root["n"]

    draw("all", root, 0.0, 0)
    print("\n".join(out) + "\n</svg>")


main()
