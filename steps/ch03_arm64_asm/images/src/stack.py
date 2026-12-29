import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 620, "帧记录串成链：从 x29 出发就能列出调用栈", "正在执行 inner()；调用顺序 init → outer → inner；栈向低地址长")
x, w = 420, 360
f.text(x + w / 2, 104, "高地址（栈底方向）", 13, SOFT, "middle")
def frame(y, name, rec, lr, extra=None):
    h = 126 if extra else 92
    f.rect(x, y, w, h, WHITE, GRAY, rx=6)
    f.text(x - 14, y + h / 2 + 5, name + " 的栈帧", 15, INK, "end")
    if extra:
        f.box(x + 10, y + 8, w - 20, 28, extra, GRAY, size=13)
    top = y + h - 80
    f.box(x + 10, top, w - 20, 34, lr, BLUE, size=14)
    f.box(x + 10, top + 38, w - 20, 34, rec, PURPLE, size=14)
    return top + 55
a = frame(116, "init", "+0：更外层的 x29", "+8：返回到 do_one_initcall")
b = frame(220, "outer", "+0：init 的 x29", "+8：返回到 init")
c = frame(324, "inner", "+0：outer 的 x29", "+8：返回到 outer", "局部变量、保存的 x19 等")
for y0, y1 in ((c, b), (b, a)):
    f.line([(x + w - 10, y0), (x + w + 40, y0), (x + w + 40, y1), (x + w - 8, y1)], PURPLE, head=True)
f.arrow(x + w + 150, c, x + w + 44, c, RED)
f.text(x + w + 160, c + 5, "x29", 16, RED, mono=True, bold=True)
f.text(x + w + 100, 260, "顺着 +0 往上走", 14, PURPLE)
f.text(x + w + 100, 282, "每层取一个 +8", 14, BLUE)
f.text(x + w / 2, 470, "低地址（inner 里 sp 指向它这一帧的底部）", 13, SOFT, "middle")
f.footer("dump_stack() 和 oops 里的 Call trace 就是这样走出来的", "内联掉的函数不在链上；叶子函数不建帧记录时，打断它可能漏掉它的调用者")
f.save(__file__, "ch03_stack")
