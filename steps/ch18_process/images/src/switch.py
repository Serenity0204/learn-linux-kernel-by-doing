import _common  # noqa: F401
from draw import *

f = Fig(1200, 680, "切换任务就是换一套寄存器和一个栈",
        "arm64 的 cpu_switch_to(prev, next)：存 13 个寄存器，装 13 个寄存器，改 sp 和 sp_el0")


def task(x, name, color):
    f.panel(x, 104, 340, 470, name, color)
    f.text(x + 20, 162, "task_struct（slab 对象）", 14, bold=True)
    f.box(x + 20, 172, 300, 34, "thread_info、__state、mm …", color, size=13)
    f.rect(x + 20, 212, 300, 90, PALE[GOLD], GOLD)
    f.text(x + 170, 234, "thread.cpu_context", 14, anchor="middle", mono=True, bold=True)
    f.text(x + 170, 262, "x19 … x28", 14, anchor="middle", mono=True)
    f.text(x + 170, 288, "fp   sp   pc(lr)", 14, anchor="middle", mono=True)
    f.text(x + 20, 336, "内核栈（16 KiB，单独分配）", 14, bold=True)
    f.box(x + 20, 346, 300, 52, "pt_regs（栈顶）", BLUE, "进内核时保存的用户寄存器", 13)
    f.box(x + 20, 402, 300, 46, "系统调用、__schedule() 的帧", color, size=13)
    f.box(x + 20, 452, 300, 46, "cpu_switch_to 之前的最后一帧", color, size=13)
    f.rect(x + 20, 502, 300, 54, WHITE, LINE, dash="5 4")
    f.text(x + 170, 534, "空闲部分，向下生长", 13, SOFT, "middle")


task(32, "prev：让出 CPU", PURPLE)
task(828, "next：上场", GREEN)

f.panel(440, 104, 320, 320, "CPU", ORANGE)
for i, (r, what) in enumerate([("x19–x28、x29、lr", "被调用者保存的寄存器"), ("sp", "当前用哪个内核栈"),
                               ("sp_el0", "current 指向谁"), ("TTBR", "哪套用户页表（switch_mm）")]):
    y = 148 + i * 66
    f.box(462, y, 276, 56, r, ORANGE, what, 14, mono=True)

f.arrow(460, 176, 354, 250, RED)
f.text(434, 200, "① 存", 15, RED, "end", bold=True)
f.arrow(846, 250, 740, 176, GREEN)
f.text(766, 200, "② 装", 15, GREEN, bold=True)

f.panel(440, 444, 320, 130, "x0–x18 为什么不存？", GOLD)
f.text(600, 502, "对编译器来说这是一次函数调用：", 14, anchor="middle")
f.text(600, 528, "调用者要保的值已经在栈上了", 14, anchor="middle")
f.text(600, 554, "用户寄存器在 pt_regs 里", 14, anchor="middle")
f.footer("cpu_switch_to 由 prev 调用，却返回到 next 上次离开的地方")
f.save(__file__, "ch18_switch")
