import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *
import math

f = Fig(1200, 720, "一条命令走六步", "两个环都在主内存里；画的是 8 项（实际 32 项）")


def ring(cx, cy, title, marks):
    f.text(cx, cy - 6, title, 18, GREEN, "middle", bold=True)
    for i in range(8):
        a = math.radians(i * 45 - 90)
        x, y = cx + 112 * math.cos(a), cy + 112 * math.sin(a)
        c, s = marks.get(i, (GRAY, ""))
        f.rect(x - 27, y - 19, 54, 38, PALE[c], c, rx=6)
        f.text(x, y + 5, s or str(i), 13, INK, "middle", mono=True)


ring(330, 300, "SQ", {2: (PURPLE, "cmd")})
f.text(330, 318, "提交队列", 13, SOFT, "middle")
ring(870, 300, "CQ", {2: (ORANGE, "cqe")})
f.text(870, 318, "完成队列", 13, SOFT, "middle")

f.arrow(545, 252, 474, 290, PURPLE)
f.text(500, 222, "① 驱动在 tail 处", 14, PURPLE)
f.text(500, 242, "写命令", 14, PURPLE)

f.arrow(330, 462, 330, 432, PURPLE)
f.text(330, 482, "② 驱动把新 tail（3）写进 SQ doorbell", 14, PURPLE, "middle")
f.arrow(474, 312, 545, 350, ORANGE)
f.text(500, 372, "③ 设备从 head 处", 14, ORANGE)
f.text(500, 392, "取走这条命令", 14, ORANGE)

f.arrow(1085, 252, 1014, 290, ORANGE)
f.text(1040, 222, "④ 设备写完成项，", 14, ORANGE)
f.text(1040, 242, "带上 phase 位", 14, ORANGE)
f.arrow(1014, 312, 1085, 350, PURPLE)
f.text(1030, 372, "⑤ 驱动在 head 处", 14, PURPLE)
f.text(1030, 392, "看到新的 phase", 14, PURPLE)
f.arrow(870, 462, 870, 432, PURPLE)
f.text(870, 482, "⑥ 驱动把新 head（3）写进 CQ doorbell", 14, PURPLE, "middle")

rows = [("", "SQ（提交）", "CQ（完成）"), ("tail：往里放的人推", "驱动", "设备"), ("head：往外取的人推", "设备", "驱动")]
for r, row in enumerate(rows):
    for c, s in enumerate(row):
        col = GRAY if r == 0 or c == 0 else (PURPLE if s == "驱动" else ORANGE)
        f.box(240 + c * 240, 508 + r * 40, 232, 34, s, col, size=14)

f.footer("驱动只写自己推的那一端到 doorbell；它看不到设备内部，只能从主内存里读结果")
f.save(__file__, "rings")
