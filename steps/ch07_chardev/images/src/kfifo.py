import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

import math

f = Fig(1200, 660, "KFIFO：in 和 out 只增不减，用的时候才取余数", "容量 8 的环。下标 = 计数器 & 7；已用 = in − out；空位 = 8 − 已用")
R, r = 128, 70


def ring(cx, cy, data, in_, out):
    for i in range(8):
        a0, a1 = math.radians(i * 45 - 112.5), math.radians(i * 45 - 67.5)
        pts = [(cx + R * math.cos(a0), cy + R * math.sin(a0)), (cx + R * math.cos(a1), cy + R * math.sin(a1)),
               (cx + r * math.cos(a1), cy + r * math.sin(a1)), (cx + r * math.cos(a0), cy + r * math.sin(a0))]
        d = (f"M{pts[0][0]:.1f} {pts[0][1]:.1f} A{R} {R} 0 0 1 {pts[1][0]:.1f} {pts[1][1]:.1f} "
             f"L{pts[2][0]:.1f} {pts[2][1]:.1f} A{r} {r} 0 0 0 {pts[3][0]:.1f} {pts[3][1]:.1f} z")
        fill = PALE[GREEN] if data[i] else WHITE
        f.raw(f'<path d="{d}" fill="{fill}" stroke="{GREEN if data[i] else GRAY}" stroke-width="1.6"/>')
        a = math.radians(i * 45 - 90)
        mid = (R + r) / 2
        if data[i]:
            f.text(cx + mid * math.cos(a), cy + mid * math.sin(a) + 6, data[i], 18, INK, "middle", bold=True, mono=True)
        f.text(cx + 56 * math.cos(a), cy + 56 * math.sin(a) + 4, str(i), 12, SOFT, "middle", mono=True)

    def pointer(index, label, color, shift):
        a = math.radians(index * 45 - 90 + shift)
        x1, y1 = cx + 172 * math.cos(a), cy + 172 * math.sin(a)
        x2, y2 = cx + (R + 5) * math.cos(a), cy + (R + 5) * math.sin(a)
        f.arrow(x1, y1, x2, y2, color)
        tx, ty = cx + 190 * math.cos(a), cy + 190 * math.sin(a)
        f.text(tx, ty + 5, label, 14, color, "middle", bold=True, mono=True)

    same = (in_ & 7) == (out & 7)
    pointer(in_ & 7, "in", PURPLE, 11 if same else 0)
    pointer(out & 7, "out", BLUE, -11 if same else 0)


panels = [
    ("① 写入 ABCDE", ["A", "B", "C", "D", "E", "", "", ""], 5, 0, "in = 5　out = 0", "已用 5，空位 3"),
    ("② 读走 3 个", ["", "", "", "D", "E", "", "", ""], 5, 3, "in = 5　out = 3", "已用 2，空位 6"),
    ("③ 再写 FGHIJ", ["I", "J", "", "D", "E", "F", "G", "H"], 10, 3, "in = 10　out = 3", "已用 7，下一个写 10 & 7 = 2"),
]
for k, (title, data, in_, out, nums, note) in enumerate(panels):
    cx = 212 + 388 * k
    f.text(cx, 110, title, 17, INK, "middle", bold=True)
    ring(cx, 320, data, in_, out)
    f.rect(cx - 140, 506, 280, 62, "#F1F5F9", GRAY)
    f.text(cx, 531, nums, 15, INK, "middle", bold=True, mono=True)
    f.text(cx, 555, note, 13, SOFT, "middle")

f.footer("大小是 2 的幂，所以“取余数”只要一次 &；in − out 用无符号减法，计数器溢出也照样正确")
f.save(__file__, "ch07_kfifo")
