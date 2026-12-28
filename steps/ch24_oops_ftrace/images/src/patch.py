import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "函数入口的两个 NOP：开跟踪时原地改写", "arm64 用 -fpatchable-function-entry=2 编译，每个可跟踪函数开头预留两条空指令")


def func(x, title, color, ins):
    f.panel(x, 96, 350, 330, title, color)
    for i, (s, c) in enumerate(ins):
        f.box(x + 40, 144 + i * 52, 270, 42, s, c, size=14, mono=True)
    f.text(x + 175, 411, "demo_work()", 14, SOFT, "middle", mono=True)


func(32, "编译出来的样子", GRAY, [("nop", GOLD), ("nop", GOLD), ("函数原来的指令", GRAY), ("...", GRAY), ("ret", GRAY)])
func(425, "启动/加载后，跟踪关着", GREEN, [("mov x9, x30", GOLD), ("nop", GREEN), ("函数原来的指令", GRAY), ("...", GRAY), ("ret", GRAY)])
func(818, "开了跟踪", PURPLE, [("mov x9, x30", GOLD), ("bl ftrace_caller", PURPLE), ("函数原来的指令", GRAY), ("...", GRAY), ("ret", GRAY)])
f.arrow(384, 240, 422, 240, INK)
f.arrow(777, 216, 815, 216, PURPLE, both=True)
f.text(600, 452, "几乎零开销：只多执行一条 mov 和一条 nop", 14, GREEN, "middle")
f.text(993, 452, "记下「谁调用了我」，写进环形缓冲区", 14, PURPLE, "middle")
f.text(207, 452, "两个空位", 14, GOLD, "middle")
f.text(600, 484, "x30 是返回地址：bl 会覆盖它，所以先存进 x9", 14, INK, "middle")
f.footer("跟踪开关改的是机器码本身，关掉时不需要任何 if 判断")
f.save(__file__, "ch24_patch")
