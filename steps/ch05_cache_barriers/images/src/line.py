import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "地址怎样找到缓存行", "例子：48 KiB、12 路组相联、行长 64 字节的 L1 数据缓存，共 64 组")
f.text(40, 112, "地址 0x7f3a_1234_5a48 的拆法", 15, INK, bold=True)
f.rect(360, 92, 380, 52, PALE[GRAY], GRAY, rx=6)
f.text(550, 116, "tag：其余高位", 15, anchor="middle")
f.text(550, 134, "0x7f3a12345", 13, SOFT, "middle", mono=True)
f.rect(740, 92, 190, 52, PALE[ORANGE], ORANGE, rx=6)
f.text(835, 116, "组号：位 11..6", 14, anchor="middle")
f.text(835, 134, "101001 = 41", 13, SOFT, "middle", mono=True)
f.rect(930, 92, 190, 52, PALE[GREEN], GREEN, rx=6)
f.text(1025, 116, "行内偏移：位 5..0", 14, anchor="middle")
f.text(1025, 134, "001000 = 8", 13, SOFT, "middle", mono=True)

f.text(40, 196, "第 41 组的 12 个位置（way）：同时比较 12 个 tag，对上就是命中", 15, INK, bold=True)
vals = [f"way {i}" for i in range(12)]
for i, v in enumerate(vals):
    hit = i == 5
    f.box(40 + i * 93, 212, 88, 54, v, GREEN if hit else GRAY, "tag 对上" if hit else "", 13)
f.arrow(835, 148, 835, 186, ORANGE)
f.arrow(549, 268, 549, 312, GREEN)

f.text(40, 304, "取出这一行（64 字节），偏移 8 处开始", 15, INK, bold=True)
f.cells(40, 320, 140, 52, [("字节 0..7", GRAY), ("字节 8..15", GREEN), "16..23", "24..31", "32..39", "40..47", "48..55", "56..63"], GRAY, 13, mono=False)

f.text(40, 420, "缓存按整行搬运和记账：两个毫不相干的计数器只要在同一行，硬件就当它们是一件东西", 15, RED, bold=True)
f.cells(40, 436, 140, 52, [("a（CPU0 写）", RED), ("b（CPU1 写）", RED), "", "", "", "", "", ""], RED, 13, mono=False)
f.footer("组号和偏移共 12 位，正好是 4 KiB 页内偏移：这样的 L1 用虚拟地址选组也不会出现别名")
f.save(__file__, "ch05_line")
