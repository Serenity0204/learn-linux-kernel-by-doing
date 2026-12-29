import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 640, "仓库整箱批发，柜台拆箱零售：slab 在伙伴系统上面",
        "伙伴系统只发整页；slab 分配器进一“箱”页，切成同样大小的小件，一件一件发出去")

# the warehouse
f.panel(32, 96, 250, 440, "仓库：伙伴系统", ORANGE)
for i, (label, h) in enumerate((("4 页的箱子", 96), ("2 页的箱子", 62), ("1 页的箱子", 40))):
    y = 150 + i * 120
    f.rect(96, y, 120, h, PALE[ORANGE], ORANGE, rx=4)
    for k in range(1, {0: 4, 1: 2, 2: 1}[i]):
        f.line([(96, y + k * h / {0: 4, 1: 2}[i]), (216, y + k * h / {0: 4, 1: 2}[i])], ORANGE, 1.2, dash="4 3")
    f.text(156, y + h + 20, label, 14, INK, "middle")

# the counter: one shelf for every kind of goods
f.panel(330, 96, 480, 440, "柜台：每种规格一个 kmem_cache", PURPLE)


def box(x, y, used, total=6):
    for i in range(total):
        f.rect(x + i * 20, y, 18, 30, PALE[PURPLE] if i < used else PALE[GREEN], PURPLE if i < used else GREEN, rx=3, sw=1.2)


for i, name in enumerate(("64 字节", "192 字节", "task_struct")):
    y = 170 + i * 118
    f.text(350, y - 14, name, 15, INK, bold=True)
    f.line([(350, y + 40), (790, y + 40)], PURPLE, 3)
    box(350, y, 6)
    box(494, y, 3 + i % 2)
    box(638, y, 1 + i)
    f.text(410, y + 60, "卖完：先不管", 13, SOFT, "middle")
    f.text(626, y + 60, "开过封、还有货的箱子（partial）", 13, GREEN, "middle")
f.arrow(282, 300, 328, 300, ORANGE)
f.text(305, 288, "进货", 14, ORANGE, "middle")
f.arrow(328, 420, 282, 420, GRAY, dash="6 4")
f.text(305, 442, "整箱", 14, GRAY, "middle")
f.text(305, 462, "空了才退", 14, GRAY, "middle")

# the clerks
f.panel(858, 96, 310, 440, "店员：每个 CPU", BLUE)
for i, y in enumerate((186, 356)):
    f.person(912, y, BLUE, 1.1)
    f.text(912, y + 76, f"CPU {i}", 14, INK, "middle", bold=True)
    f.text(960, y - 8, "手边开着的一箱", 14, INK)
    box(960, y + 6, 2 + i * 2)
    f.text(960, y + 62, "从这里拿，不用排队", 13, GREEN)
f.arrow(814, 250, 856, 250, PURPLE)
f.text(835, 238, "领箱", 14, PURPLE, "middle")
f.footer("大头的账（哪一页空着）归伙伴系统；零头的账（箱里哪一件空着）归 slab；常走的路不排队")
f.save(__file__, "ch13_counter")
