import _common  # noqa: F401
from draw import *

f = Fig(1200, 650, "qspinlock 的 32 位：三个时刻", "高位在左；NR_CPUS < 16K 时的布局（include/asm-generic/qspinlock_types.h）")
X, CW = 260, [360, 90, 250, 200]
heads = [("tail_cpu + 1", "位 18–31"), ("tail_idx", "位 16–17"), ("pending 字节", "位 8–15"), ("locked 字节", "位 0–7")]
x = X
for w, (a, b) in zip(CW, heads):
    f.text(x + w / 2, 108, a, 15, PURPLE, "middle", bold=True)
    f.text(x + w / 2, 128, b, 13, SOFT, "middle", mono=False)
    x += w


def word(y, title, sub, vals, value, cpus):
    f.text(40, y + 22, title, 16, INK, bold=True)
    f.text(40, y + 46, sub, 13, SOFT)
    x = X
    for w, (s, c) in zip(CW, vals):
        f.box(x + 3, y, w - 6, 52, s, c, size=17, mono=True)
        x += w
    f.text(X, y + 76, "val = " + value, 14, ORANGE, mono=True)
    x = X + 210
    for label, color in cpus:
        f.person(x, y + 70, color, 0.45)
        f.text(x + 14, y + 78, label, 13, INK)
        x += 70 + width(label, 13)


word(150, "① 只有 CPU0", "一次 cmpxchg 就拿到", [("0", GRAY), ("0", GRAY), ("0", GRAY), ("1", GREEN)],
     "0x00000001", [("CPU0 持有", GREEN)])
word(280, "② CPU1 也来了", "占候补位，不排队", [("0", GRAY), ("0", GRAY), ("1", GOLD), ("1", GREEN)],
     "0x00000101", [("CPU0 持有", GREEN), ("CPU1 盯 locked 字节", GOLD)])
word(410, "③ CPU2 也来了", "候补位满了，进 MCS 队", [("3（= CPU2）", BLUE), ("0", GRAY), ("1", GOLD), ("1", GREEN)],
     "0x000c0101", [("CPU0 持有", GREEN), ("CPU1 候补", GOLD), ("CPU2 队头，盯整个 val", BLUE)])

f.footer("放锁只把 locked 字节写成 0；接着候补者置 locked、清 pending；队头要等这两个字节都为 0 才能拿锁")
f.save(__file__, "ch20_word")
