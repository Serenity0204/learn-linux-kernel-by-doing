import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "一个 16 页块的拆分与合并",
        "数字是块内页号；紫色＝已分配（字母是持有者），绿色＝空闲块（整块画成一格）")
x0, w = 250, 52
for i in range(16):
    f.text(x0 + i * w + w / 2, 100, str(i), 12, SOFT, "middle", mono=True)


def row(y, op, blocks, note, color=INK):
    f.text(40, y + 23, op, 14, color, mono=True)
    for start, n, who in blocks:
        c = PURPLE if who else GREEN
        f.rect(x0 + start * w + 2, y, n * w - 4, 34, PALE[c], c, rx=5)
        f.text(x0 + start * w + n * w / 2, y + 22, who or str(n), 13, INK, "middle", bold=bool(who))
    f.text(x0 + 16 * w + 14, y + 22, note, 13, SOFT)


row(112, "开始", [(0, 16, "")], "o4")
row(166, "A = alloc(0)", [(0, 1, "A"), (1, 1, ""), (2, 2, ""), (4, 4, ""), (8, 8, "")], "拆 4 次")
row(220, "B = alloc(1)", [(0, 1, "A"), (1, 1, ""), (2, 2, "B"), (4, 4, ""), (8, 8, "")], "现成的")
row(274, "C = alloc(0)", [(0, 1, "A"), (1, 1, "C"), (2, 2, "B"), (4, 4, ""), (8, 8, "")], "现成的")
f.line([(40, 325), (1160, 325)], LINE, 1.5, dash="6 5")
row(340, "free(B)", [(0, 1, "A"), (1, 1, "C"), (2, 2, ""), (4, 4, ""), (8, 8, "")], "伙伴忙")
row(394, "free(A)", [(0, 1, ""), (1, 1, "C"), (2, 2, ""), (4, 4, ""), (8, 8, "")], "伙伴忙")
row(448, "free(C)", [(0, 16, "")], "连拼 4 次", GREEN)
f.text(40, 516, "free(C) 的连锁：", 14, GREEN, bold=True)
for i, s in enumerate(("1 XOR 1 = 0", "0 XOR 2 = 2", "0 XOR 4 = 4", "0 XOR 8 = 8")):
    x = 200 + i * 245
    f.box(x, 496, 200, 30, s, GREEN, mono=True, size=14)
    if i:
        f.arrow(x - 43, 511, x - 4, 511, GREEN)
f.footer("分配时从大块上劈，释放时和伙伴拼；伙伴只要有一页在用，这一层就停下")
f.save(__file__, "ch12_split")
