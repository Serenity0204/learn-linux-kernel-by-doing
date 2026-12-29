import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 560, "CPU 只在手边干活：内存里的东西要先端上来", "ARM64 是 load/store 架构：运算指令只碰寄存器")
# the pantry
f.panel(32, 96, 380, 350, "仓库 = 内存", GRAY)
for r in range(5):
    y = 146 + r * 52
    f.text(52, y + 26, f"0x{0x1000 + r * 8:x}", 13, SOFT, mono=True)
    f.box(130, y, 262, 40, ["3", "9", "2", "-4", "……"][r], GRAY, mono=True)
f.text(222, 428, "很大，但走一趟很远", 13, SOFT, "middle")
# the bench
f.panel(600, 96, 568, 350, "灶台 = CPU 核心", PURPLE)
f.person(668, 180, PURPLE, 1.2)
f.text(668, 262, "厨师", 14, INK, "middle")
f.text(668, 282, "（执行单元）", 13, SOFT, "middle")
f.text(940, 156, "手边的 31 个小碗 = 寄存器 x0–x30", 14, INK, "middle")
for i, (n, v) in enumerate([("x0", "-4"), ("x1", "3"), ("x2", "0x1008"), ("x3", "9")]):
    x = 762 + i * 98
    f.box(x, 174, 88, 46, v, BLUE, mono=True)
    f.text(x + 44, 240, n, 13, SOFT, "middle", mono=True)
f.text(1152, 240, "……", 14, SOFT, "end")
f.box(762, 286, 374, 46, "add  x0, x1, x3", PURPLE, mono=True)
f.text(949, 358, "切、拌只在小碗里做", 14, SOFT, "middle")
f.box(762, 378, 374, 46, "贴在墙上的纸条 = 栈（内存里，sp 指着）", GOLD, size=14)
# the two trips
f.arrow(412, 218, 600, 218, GREEN, "ldr  x3, [x2]", size=14, mono=True)
f.text(506, 242, "端上来", 14, GREEN, "middle")
f.arrow(600, 316, 412, 316, ORANGE, "str  x0, [x2]", size=14, mono=True)
f.text(506, 340, "放回去", 14, ORANGE, "middle")
f.footer("x86 可以 add [mem], eax 一条改内存；ARM64 要 ldr、add、str 三条，中间别人可能插进来")
f.save(__file__, "ch03_kitchen")
