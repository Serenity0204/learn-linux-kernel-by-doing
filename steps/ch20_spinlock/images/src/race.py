import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "两次 i++，结果只加了 1", "时间从左向右；i 在内存里，w0 是每个 CPU 自己的寄存器（示意，不是实测时序）")
xs = [200, 360, 520, 680, 840, 1000]
for k, x in enumerate(xs):
    f.circle(x + 65, 106, 13, GRAY, label=str(k + 1), size=13)


def lane(y, name, steps):
    f.text(48, y + 30, name, 16, BLUE, bold=True)
    f.line([(130, y + 24), (1150, y + 24)], LINE, 1.5, dash="4 6")
    for col, ins, reg, color in steps:
        x = xs[col]
        f.box(x, y, 130, 50, ins, color, size=14, mono=True)
        f.text(x + 65, y + 72, reg, 14, SOFT, "middle", mono=True)


lane(140, "CPU 0", [(0, "ldr w0,[i]", "w0 = 5", BLUE), (2, "add w0,#1", "w0 = 6", BLUE),
                    (3, "str w0,[i]", "i ← 6", GREEN)])
lane(380, "CPU 1", [(1, "ldr w0,[i]", "w0 = 5", BLUE), (4, "add w0,#1", "w0 = 6", BLUE),
                    (5, "str w0,[i]", "i ← 6", RED)])

f.text(48, 298, "内存 i", 16, ORANGE, bold=True)
f.cells(200, 268, 160, 48, ["5", "5", "5", ("6", GREEN), ("6", GREEN)], ORANGE, size=20)
f.rect(1000, 268, 130, 48, PALE[RED], RED, rx=4)
f.text(1065, 299, "6 ≠ 7", 19, RED, "middle", bold=True, mono=True)
f.line([(425, 368), (425, 322)], RED, dash="4 4", head=True)
f.text(590, 346, "第 2 步读到的是旧值 5", 14, RED, "middle")
f.text(1000, 346, "第 6 步盖掉了第 4 步", 14, RED, "middle")

f.footer("读、改、写是三条指令，中间任何一处都能插进别人；原子操作要求这三步对别人来说是一步")
f.save(__file__, "ch20_race")
