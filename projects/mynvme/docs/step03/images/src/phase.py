import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 620, "phase 位：CQ 没有 tail 寄存器，怎么知道哪项是新的", "画一个只有 4 项的 CQ。设备每绕一圈，写进去的 P 就翻转一次")

for i in range(4):
    f.text(432 + i * 150, 112, "槽 %d" % i, 14, SOFT, "middle")
f.text(1060, 112, "驱动期待的 phase", 14, SOFT, "middle")


def row(y, title, sub, cells, head, want):
    f.text(40, y + 24, title, 15, INK, bold=True)
    f.text(40, y + 46, sub, 13, SOFT)
    for i, (s, c) in enumerate(cells):
        f.box(362 + i * 150, y, 140, 52, s, c, mono=True, size=14)
    f.line([(432 + head * 150, y + 80), (432 + head * 150, y + 56)], PURPLE, head=True)
    f.text(442 + head * 150, y + 74, "head", 12, PURPLE, mono=True)
    f.box(1000, y, 120, 52, str(want), PURPLE, size=20, mono=True, bold=True)


zero, old, new = ("P=0 空", GRAY), GRAY, ORANGE
row(130, "刚初始化", "内存全 0，phase=1", [zero] * 4, 0, 1)
row(232, "来了 2 项", "P 等于期待值 = 新的", [("P=1 cid0", new), ("P=1 cid1", new), zero, zero], 0, 1)
row(334, "读走，又来 2 项", "读完一圈后期待值变 0", [("P=1 cid0", old), ("P=1 cid1", old), ("P=1 cid2", new), ("P=1 cid3", new)], 2, 1)
row(436, "第二圈", "设备现在写 P=0", [("P=0 cid4", new), ("P=1 cid1", old), ("P=1 cid2", old), ("P=1 cid3", old)], 0, 0)

f.footer("读一项之前只问一句：它的 P 和我期待的一样吗？不一样，就是还没写（或是上一圈的旧货）")
f.save(__file__, "phase")
