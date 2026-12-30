import _common  # noqa: F401
from draw import *

f = Fig(1200, 700, "走一次页表：0x0000200000000123", "4 KiB 页、48 位地址：9 + 9 + 9 + 9 位下标，加 12 位页内偏移（描述符是 Lab 04/1 读到的真实值）")

fields = [("位 63–48", "0x0000", "选 TTBR0", GRAY, 40, 170),
          ("47–39", "64", "0 级下标", PURPLE, 222, 185),
          ("38–30", "0", "1 级下标", PURPLE, 415, 185),
          ("29–21", "0", "2 级下标", PURPLE, 608, 185),
          ("20–12", "0", "3 级下标", PURPLE, 801, 185),
          ("11–0", "0x123", "页内偏移", ORANGE, 994, 166)]
for bits, val, what, c, x, w in fields:
    f.text(x + w / 2, 106, bits, 13, SOFT, "middle", mono=False)
    f.box(x, 114, w, 56, val, c, what, size=17, mono=True)

tables = [("0 级表", "第 64 项", "0x…422ef403", "一项管 512 GiB"),
          ("1 级表", "第 0 项", "0x…422d9403", "一项管 1 GiB"),
          ("2 级表", "第 0 项", "0x…422d6403", "一项管 2 MiB"),
          ("3 级表", "第 0 项", "0x…480edf43", "一项管 4 KiB")]
for i, (name, idx, desc, span) in enumerate(tables):
    x = 222 + i * 193
    f.panel(x, 236, 170, 196, name, PURPLE)
    for k in range(5):
        hit = k == 2
        f.rect(x + 14, 280 + k * 24, 142, 22, PALE[GREEN] if hit else WHITE, GREEN if hit else LINE, rx=3, sw=1.4)
    f.text(x + 85, 343, desc, 13, INK, "middle", mono=True)
    f.text(x + 85, 418, f"{idx} · {span}", 12, SOFT, "middle", fit=160)
    f.arrow(x + 40, 172, x + 40, 232, PURPLE)
    if i:
        f.line([(x - 37, 339), (x - 12, 339), (x - 12, 258), (x - 2, 258)], GREEN, head=True)

f.box(40, 300, 140, 76, "TTBR0_EL1", ORANGE, "根表的物理地址", mono=True)
f.arrow(182, 338, 220, 338, ORANGE)

f.box(801, 500, 170, 68, "0x480ed000", ORANGE, "页框（末级项里）", mono=True)
f.arrow(886, 434, 886, 498, GREEN)
f.box(994, 500, 166, 68, "0x480ed123", GREEN, "物理地址", mono=True, bold=True)
f.arrow(973, 534, 992, 534, GREEN)
f.arrow(1077, 172, 1077, 498, ORANGE)
f.text(1070, 214, "偏移原样抄过来", 13, ORANGE, "end")

f.text(40, 520, "前三项低两位是 11：下一级表在哪。", 14, INK)
f.text(40, 548, "末级项低两位也是 11：这就是页。", 14, INK)

f.footer("一次 TLB 未命中，硬件最多读 4 次内存，才能开始真正要做的那一次访问", h=46)
f.save(__file__, "ch04_walk")
