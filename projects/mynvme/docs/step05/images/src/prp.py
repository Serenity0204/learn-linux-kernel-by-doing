import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 720, "PRP：用一串页地址说明数据在哪里", "命令里只有两个地址：PRP1 和 PRP2。页大小 4 KiB")


def pages(x, y, items, color):
    for i, (label, lo, hi) in enumerate(items):
        px = x + i * 128
        f.rect(px, y, 112, 40, WHITE, GRAY, rx=4, sw=1.2)
        f.rect(px + 112 * lo, y, 112 * (hi - lo), 40, PALE[color], color, rx=4, sw=1.4)
        f.text(px + 112 * (lo + hi) / 2, y + 25, label, 13, INK, "middle", mono=True)


# one page
f.panel(32, 90, 1136, 110, "", BLUE)
f.text(52, 116, "① 落在一页里：只用 PRP1", 15, BLUE, bold=True)
f.box(52, 130, 190, 40, "PRP1 = 页 A + 偏移", BLUE, size=13)
f.box(252, 130, 190, 40, "PRP2 = 0", GRAY, size=13)
pages(520, 130, [("页 A", 0.25, 0.75)], BLUE)
f.text(660, 155, "PRP1 可以指向页内任意 4 字节对齐处", 13, SOFT)

# two pages
f.panel(32, 214, 1136, 110, "", GREEN)
f.text(52, 240, "② 跨两页：PRP2 就是第二页的地址", 15, GREEN, bold=True)
f.box(52, 254, 190, 40, "PRP1 = 页 A + 偏移", BLUE, size=13)
f.box(252, 254, 190, 40, "PRP2 = 页 B", GREEN, size=13)
pages(520, 254, [("页 A", 0.5, 1), ("页 B", 0, 0.75)], GREEN)
f.text(790, 279, "两页在物理上不必相邻", 13, SOFT)

# list
f.panel(32, 338, 1136, 292, "", ORANGE)
f.text(52, 366, "③ 超过两页：PRP2 指向一张地址表（PRP list）。实测：读 32 扇区（16 KiB），缓冲区页内偏移 512", 15, ORANGE, bold=True, fit=1100)
f.box(52, 384, 300, 40, "PRP1 = 0x423e9200", BLUE, size=14, mono=True)
f.box(52, 434, 300, 40, "PRP2 = 0x42448000", ORANGE, size=14, mono=True)
f.text(400, 396, "PRP list（在另一页里，每项 8 字节）", 13, SOFT)
for i, a in enumerate(["0x42446000", "0x42445000", "0x4247e000", "0x4244e000"]):
    f.rect(400, 408 + i * 36, 170, 32, PALE[ORANGE], ORANGE, rx=4, sw=1.4)
    f.text(485, 429 + i * 36, a, 13, INK, "middle", mono=True)
f.line([(352, 454), (376, 454), (376, 424), (396, 424)], ORANGE, head=True)
for i, (a, n) in enumerate([("0x423e9200", "3584"), ("0x42446000", "4096"), ("0x42445000", "4096"),
                            ("0x4247e000", "4096"), ("0x4244e000", "512")]):
    y = 384 + i * 42
    f.rect(720, y, 190, 34, PALE[BLUE if i == 0 else ORANGE], BLUE if i == 0 else ORANGE, rx=4, sw=1.4)
    f.text(815, y + 22, a, 13, INK, "middle", mono=True)
    f.text(924, y + 22, n + " 字节", 13, SOFT)
    if i:
        f.line([(570, 424 + (i - 1) * 36), (640, 424 + (i - 1) * 36), (712, y + 17)], ORANGE, sw=1.4, head=True)
f.line([(202, 384), (202, 376), (690, 376), (690, 401), (716, 401)], BLUE, sw=1.4, head=True)
f.text(1010, 442, "合计", 13, SOFT)
f.text(1010, 466, "3584 + 3 × 4096", 14, INK, mono=True)
f.text(1010, 488, "+ 512 = 16384", 14, INK, mono=True)
f.text(52, 610, "五页的地址毫无规律：少写一项、或者按 PRP1 往后累加，数据都会落到别处", 13, SOFT)
f.footer("只有第一个地址可以带页内偏移；后面每一项都必须是页首")
f.save(__file__, "prp")
