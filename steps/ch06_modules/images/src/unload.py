import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 600, "有人正在执行模块的代码时 rmmod", "时间从左到右。上下两组的区别只有一对 try_module_get() / module_put()")


def lane(y, name):
    f.text(48, y + 27, name, 14, bold=True)
    f.line([(170, y + 22), (1160, y + 22)], LINE, sw=1.5)


f.text(48, 112, "不拿引用", 17, RED, bold=True)
lane(128, "CPU 0 调用者")
lane(188, "CPU 1 rmmod")
f.box(200, 128, 500, 44, "在 user_sample() 里睡着", BLUE)
f.box(330, 188, 150, 44, "refcnt == 0", GRAY, mono=True)
f.box(490, 188, 190, 44, "exit()，释放内存", RED)
f.box(740, 128, 320, 44, "醒来：返回到已释放的地址", RED, solid=True)
f.arrow(702, 150, 736, 150, RED)
f.text(900, 242, "oops：取指令时缺页", 15, RED, "middle")

f.line([(40, 260), (1160, 260)], LINE, sw=1.5, dash="6 5")

f.text(48, 300, "调用前拿引用", 17, GREEN, bold=True)
lane(320, "CPU 0 调用者")
lane(380, "CPU 1 rmmod")
f.box(172, 320, 140, 44, "try_module_get", GREEN, size=13, mono=True)
f.box(322, 320, 440, 44, "在 user_sample() 里睡着（refcnt 1）", BLUE)
f.box(772, 320, 120, 44, "module_put", GREEN, size=13, mono=True)
f.box(430, 380, 260, 44, "refcnt != 0：拒绝", GREEN)
f.text(560, 452, "Resource temporarily unavailable", 14, SOFT, "middle", mono=True)
f.box(940, 380, 200, 44, "再 rmmod：成功", GREEN)

f.footer("引用计数要在进入别人的代码之前加上，在它返回之后放掉")
f.save(__file__, "ch06_unload")
