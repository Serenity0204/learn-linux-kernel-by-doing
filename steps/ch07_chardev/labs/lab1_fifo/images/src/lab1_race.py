import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 660, "两个写者不加锁：B 写的 bb 整个没了，还多出两个旧字节",
        "开始时 in = 0。A 要写 aaa，B 要写 bb。时间从上往下走")
f.text(60, 112, "时刻", 14, SOFT, "middle", bold=True)
f.text(230, 112, "写者 A", 16, BLUE, "middle", bold=True)
f.text(520, 112, "写者 B", 16, RED, "middle", bold=True)
f.text(718, 112, "in", 14, SOFT, "middle", bold=True, mono=True)
f.text(960, 112, "缓冲区的下标 0–4（? 是旧内容）", 14, SOFT, "middle", bold=True)

old = [("?", GRAY)] * 5
rows = [
    ("读到 in = 0", "", "0", old),
    ("开始复制（缺页，被换下）", "读到 in = 0", "0", old),
    ("", "把 bb 复制到下标 0、1", "0", [("b", RED), ("b", RED)] + old[2:]),
    ("把 aaa 复制到下标 0、1、2", "", "0", [("a", BLUE)] * 3 + old[3:]),
    ("in += 3", "", "3", [("a", BLUE)] * 3 + old[3:]),
    ("", "in += 2", "5", [("a", BLUE)] * 3 + old[3:]),
]
for i, (a, b, n, cells) in enumerate(rows):
    y = 130 + i * 66
    f.circle(60, y + 24, 15, PALE[GRAY], GRAY, str(i + 1))
    if a:
        f.box(100, y, 260, 48, a, BLUE, size=14)
    if b:
        f.box(390, y, 260, 48, b, RED, size=14)
    f.text(718, y + 30, n, 17, INK, "middle", bold=True, mono=True)
    f.cells(810, y + 4, 60, 40, cells, GRAY, 16)

f.line([(992, 512), (992, 522), (1108, 522), (1108, 512)], RED, 2)
f.text(1050, 546, "读者照样读出这两个旧字节", 13, RED, "middle")

f.footer("「看 in → 复制 → 改 in」必须一口气做完：这一整段要用同一把锁包住")
f.save(__file__, "ch07_lab1_race")
