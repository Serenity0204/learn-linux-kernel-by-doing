"""Draws the illustrations of the tutorial as SVG. No third-party modules.

    from draw import *
    f = Fig(1200, 520, "标题", "一句话副标题")
    f.box(32, 100, 220, 60, "用户程序", BLUE)
    f.arrow(252, 130, 330, 130, BLUE, label="read()")
    f.footer("这张图要记住的一句话")
    f.save(__file__, "ch07_name")        # writes ../ch07_name.svg

Every text is measured. Text that leaves its box or the figure stops the script with an error.
"""
import html
import os
import sys
import unicodedata

INK, SOFT, LINE, PAPER, WHITE = "#1E293B", "#5B6B82", "#CBD5E1", "#FFFDF8", "#FFFFFF"
# One colour has one meaning in every figure.
BLUE, PURPLE, ORANGE, GREEN, RED, GRAY, GOLD = (
    "#0284C7", "#7C3AED", "#EA8A0B", "#0E9F6E", "#DC2F45", "#64748B", "#B7860B")
#   user     kernel     hardware   good path  error/slow  neutral   notes
PALE = {BLUE: "#D3EEFC", PURPLE: "#E9DDFE", ORANGE: "#FEE9C7", GREEN: "#CFF3E3",
        RED: "#FFE0E3", GRAY: "#E2E8F0", GOLD: "#FBF0C9"}
SANS = "'PingFang SC','Microsoft YaHei','Noto Sans SC','Noto Sans CJK SC','WenQuanYi Zen Hei',sans-serif"
MONO = "'SF Mono',Menlo,Consolas,'DejaVu Sans Mono',monospace"


def width(text, size, mono=False, bold=False):
    """A slightly pessimistic width in pixels."""
    w = 0.0
    for c in text:
        if unicodedata.east_asian_width(c) in "WF":
            w += 1.0
        elif mono:
            w += 0.61
        elif c in "iljt.,:;'|!()[] ":
            w += 0.34
        elif c in "mwMW—…" or c.isupper():
            w += 0.78
        else:
            w += 0.57
    return w * size * (1.04 if bold else 1.0)


class Fig:
    def __init__(self, w, h, title, subtitle=""):
        self.w, self.h, self.out, self.markers, self.errors = w, h, [], set(), []
        self.raw(f'<rect x="1" y="1" width="{w-2}" height="{h-2}" rx="16" fill="{PAPER}" stroke="{LINE}"/>')
        self.text(32, 44, title, 22, bold=True)
        if subtitle:
            self.text(32, 70, subtitle, 14, SOFT)

    def raw(self, svg):
        self.out.append(svg)

    def text(self, x, y, s, size=15, color=INK, anchor="start", bold=False, mono=False, fit=None):
        """anchor: start, middle or end. fit: the widest this text may be."""
        if size < 12:
            self.errors.append(f"{s!r}: size {size} is too small to read")
        w = width(s, size, mono, bold)
        left = x - {"start": 0, "middle": w / 2, "end": w}[anchor]
        if left < 8 or left + w > self.w - 8 or y > self.h - 6 or y < size:
            self.errors.append(f"{s!r} leaves the figure: x {left:.0f}..{left+w:.0f}, y {y}")
        if fit and w > fit:
            self.errors.append(f"{s!r} needs {w:.0f}px but has {fit:.0f}px")
        self.raw(f'<text x="{x:g}" y="{y:g}" font-size="{size}" fill="{color}" text-anchor="{anchor}"'
                 + (' font-weight="700"' if bold else "") + (f' font-family="{MONO}"' if mono else "")
                 + f' xml:space="preserve">{html.escape(s)}</text>')

    def rect(self, x, y, w, h, fill=WHITE, stroke=None, rx=8, sw=1.8, shadow=False, dash=None):
        self.raw(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{rx}" fill="{fill}"'
                 + (f' stroke="{stroke}" stroke-width="{sw}"' if stroke else "")
                 + (f' stroke-dasharray="{dash}"' if dash else "") + (' filter="url(#shadow)"' if shadow else "") + "/>")

    def box(self, x, y, w, h, label="", color=GRAY, sub="", size=15, mono=False, solid=False, bold=False):
        """A coloured box with one centred label and an optional second line."""
        self.rect(x, y, w, h, color if solid else PALE[color], None if solid else color)
        ink = WHITE if solid else INK
        mid = y + h / 2 + size * 0.36
        if label:
            self.text(x + w / 2, mid - (10 if sub else 0), label, size, ink, "middle", bold, mono, fit=w - 12)
        if sub:
            self.text(x + w / 2, mid + 11, sub, 13, ink if solid else SOFT, "middle", fit=w - 12)

    def panel(self, x, y, w, h, title="", color=GRAY):
        """A white card with a coloured title, for grouping."""
        self.rect(x, y, w, h, WHITE, color, rx=12, shadow=True)
        if title:
            self.text(x + w / 2, y + 30, title, 16, color, "middle", bold=True, fit=w - 20)

    def cells(self, x, y, w, h, values, color=GRAY, size=14, mono=True):
        """A row of cells. A value is text, or (text, colour). An empty text is an empty cell."""
        for i, v in enumerate(values):
            s, c = v if isinstance(v, tuple) else (v, color)
            self.rect(x + i * w, y, w, h, PALE[c] if s else WHITE, c, rx=4, sw=1.4)
            if s:
                self.text(x + i * w + w / 2, y + h / 2 + size * 0.36, s, size, INK, "middle", mono=mono, fit=w - 2)

    def line(self, points, color=INK, sw=2.2, dash=None, head=False, tail=False):
        mark = ""
        if head or tail:
            self.markers.add(color)
            m = f"url(#m{color[1:]})"
            mark = (f' marker-end="{m}"' if head else "") + (f' marker-start="{m}"' if tail else "")
        pts = " ".join(f"{a:g},{b:g}" for a, b in points)
        self.raw(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="{sw}"'
                 + (f' stroke-dasharray="{dash}"' if dash else "") + mark + "/>")

    def arrow(self, x1, y1, x2, y2, color=INK, label="", dash=None, size=13, dy=-8, both=False, mono=False):
        self.line([(x1, y1), (x2, y2)], color, dash=dash, head=True, tail=both)
        if label:
            if x1 == x2:
                self.text(x1 + 10, (y1 + y2) / 2 + 5, label, size, color, mono=mono)
            else:
                self.text((x1 + x2) / 2, min(y1, y2) + dy, label, size, color, "middle", mono=mono, fit=abs(x2 - x1) + 30)

    def circle(self, x, y, r, fill, stroke=None, label="", size=14):
        self.raw(f'<circle cx="{x:g}" cy="{y:g}" r="{r:g}" fill="{fill}"' + (f' stroke="{stroke}" stroke-width="1.8"' if stroke else "") + "/>")
        if label:
            self.text(x, y + size * 0.36, label, size, WHITE if not stroke else INK, "middle", bold=True)

    def person(self, x, y, color=BLUE, s=1.0):
        """A small figure. (x, y) is the middle of the head."""
        self.circle(x, y, 13 * s, "#F8C9A0", color)
        self.raw(f'<path d="M{x-20*s:g} {y+46*s:g} q0 {-28*s:g} {20*s:g} {-28*s:g} q{20*s:g} 0 {20*s:g} {28*s:g} z" fill="{color}"/>')

    def footer(self, *lines, h=None):
        """The grey bar at the bottom: the sentence to remember. A line may be (text, colour)."""
        h = h or 20 + 26 * len(lines)
        y = self.h - h - 24
        self.rect(32, y, self.w - 64, h, "#F1F5F9", rx=10)
        for i, line in enumerate(lines):
            s, c = line if isinstance(line, tuple) else (line, INK)
            self.text(self.w / 2, y + 28 + 26 * i, s, 15, c, "middle", fit=self.w - 90)

    def save(self, script, name):
        if self.errors:
            sys.exit(f"{name}:\n  " + "\n  ".join(self.errors))
        marks = "".join(f'<marker id="m{c[1:]}" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="6.5" markerHeight="6.5" '
                        f'orient="auto-start-reverse"><path d="M0 0L10 5L0 10z" fill="{c}"/></marker>' for c in sorted(self.markers))
        shadow = ('<filter id="shadow" x="-10%" y="-10%" width="120%" height="130%"><feDropShadow dx="0" dy="2" '
                  'stdDeviation="3" flood-color="#334155" flood-opacity="0.16"/></filter>')
        path = os.path.join(os.path.dirname(os.path.abspath(script)), "..", name + ".svg")
        with open(path, "w", encoding="utf-8") as f:
            f.write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.w} {self.h}" width="{self.w}" height="{self.h}" '
                    f'font-family="{SANS}">\n<defs>{marks}{shadow}</defs>\n' + "\n".join(self.out) + "\n</svg>\n")
        print(os.path.normpath(path))
