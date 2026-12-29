import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 540, "31 个通用寄存器，按调用约定分工", "每个都是 64 位；写成 w0 时只用低 32 位，高 32 位清零")
X, W, H = 40, 138, 50
groups = [
    (range(0, 8), BLUE), ([8], GRAY), (range(9, 16), GRAY), ([16, 17], GOLD), ([18], RED),
    (range(19, 29), GREEN), ([29], PURPLE), ([30], PURPLE)]
color = {i: c for r, c in groups for i in r}
for i in range(31):
    col, row = i % 8, i // 8
    f.box(X + col * W, 96 + row * (H + 10), W - 10, H, f"x{i}" + (" fp" if i == 29 else " lr" if i == 30 else ""),
          color[i], mono=True, size=16)
f.box(X + 7 * W, 96 + 3 * (H + 10), W - 10, H, "sp", ORANGE, mono=True, size=16)
legend = [
    (BLUE, "x0–x7", "参数和返回值"), (GREEN, "x19–x28", "被调用者保存：用了要还原"),
    (GRAY, "x8–x15", "调用者保存：bl 之后就当没了"), (PURPLE, "x29、x30", "帧指针、返回地址"),
    (GOLD, "x16、x17", "链接器生成的跳板会用"), (RED, "x18", "平台寄存器，内核里别碰"),
    (ORANGE, "sp", "栈指针（不是 x31）；函数调用处按 16 对齐")]
for k, (c, name, text) in enumerate(legend):
    x, y = 40 + (k % 2) * 560, 354 + (k // 2) * 30
    f.rect(x, y, 18, 18, PALE[c], c, rx=4)
    f.text(x + 28, y + 14, name, 14, INK, mono=True)
    f.text(x + 128, y + 14, text, 14, SOFT)
f.footer("另外还有 pc（不能当普通寄存器读写）和 PSTATE 里的标志位 N Z C V")
f.save(__file__, "ch03_regs")
