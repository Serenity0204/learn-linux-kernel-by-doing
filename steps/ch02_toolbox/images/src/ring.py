import math
import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "kfifo：下标只增不减，用的时候才取模", "size = 8；in 和 out 是“历史上一共放进、取走了多少”")


def ring(cx, cy, title, out, inn):
    f.text(cx, 108, title, 16, INK, "middle", bold=True)
    used = {(out + i) % 8 for i in range(inn - out)}
    for i in range(8):
        a = math.radians(i * 45 - 90)
        x, y = cx + 108 * math.cos(a), cy + 108 * math.sin(a)
        c = PURPLE if i in used else GRAY
        f.circle(x, y, 30, PALE[c] if i in used else WHITE, c)
        f.text(x, y + 6, str(i), 16, INK, "middle", mono=True)
    for val, name, color, r in ((out, "out", BLUE, 178), (inn, "in", GREEN, 178)):
        a = math.radians((val % 8) * 45 - 90)
        if inn % 8 == out % 8:
            a += math.radians(16 if name == "in" else -16)
        x1, y1 = cx + r * math.cos(a), cy + r * math.sin(a)
        x2, y2 = cx + 141 * math.cos(a), cy + 141 * math.sin(a)
        f.arrow(x1, y1, x2, y2, color)
        tx, ty = cx + 192 * math.cos(a), cy + 190 * math.sin(a)
        f.text(tx, ty + 5, name, 16, color, "middle", bold=True, mono=True)
    f.text(cx, cy - 4, f"in = {inn}", 15, GREEN, "middle", mono=True)
    f.text(cx, cy + 20, f"out = {out}", 15, BLUE, "middle", mono=True)


ring(250, 320, "放了 6 个，取了 1 个", 1, 6)
ring(690, 320, "想再放 4 个：只进得去 3 个", 1, 9)
f.panel(900, 150, 270, 330, "手算", GOLD)
lines = ["若 4 个全放进去：", "in - out = 10 - 1 = 9", "", "超过 size = 8，放不下：", "只能再放 8 - 5 = 3 个", "所以 in = 9", "", "下一个槽位", "  in & 7 = 1", "  （out 还占着它：满）"]
for i, s in enumerate(lines):
    f.text(920, 210 + i * 26, s, 14, INK)
f.footer("满：in - out == size；空：in == out。无符号减法在 in 回绕到 0 之后仍然正确")
f.save(__file__, "ch02_ring")
