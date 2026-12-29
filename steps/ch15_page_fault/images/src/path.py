import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "一次缺页走过的路", "从一条读写指令到页表填好，再回到同一条指令重新执行")
lanes = [("用户程序", BLUE), ("CPU / MMU", ORANGE), ("arch/arm64", PURPLE), ("mm/memory.c", PURPLE)]
for i, (name, c) in enumerate(lanes):
    y = 100 + i * 108
    f.rect(32, y, 1136, 96, WHITE, LINE, rx=8, sw=1)
    f.rect(32, y, 130, 96, PALE[c], c, rx=8)
    f.text(97, y + 53, name, 15, anchor="middle", bold=True, fit=124)


def node(x, lane, title, sub, c, w=190):
    y = 116 + lane * 108
    f.box(x, y, w, 64, title, c, sub=sub, size=14)


node(182, 0, "ldr / str", "访问虚拟地址", BLUE, 150)
node(182, 1, "查页表失败", "写 ESR_EL1、FAR_EL1", ORANGE, 180)
node(370, 2, "el0_da → do_mem_abort", "按 ESR 查 fault_info 表", PURPLE, 230)
node(622, 2, "do_page_fault", "锁住 VMA，查权限", PURPLE, 200)
node(622, 3, "handle_mm_fault", "走到页表项", PURPLE, 200)
node(852, 3, "分页、读盘或复制", "填页表项", GREEN, 190)
node(970, 0, "同一条指令重做", "这次成功", GREEN, 180)
f.arrow(272, 180, 272, 224, ORANGE)
f.line([(362, 256), (485, 256), (485, 332)], ORANGE, head=True)
f.arrow(600, 364, 620, 364, PURPLE)
f.arrow(722, 396, 722, 440, PURPLE)
f.arrow(822, 472, 850, 472, PURPLE)
f.line([(1042, 472), (1100, 472), (1100, 182)], GREEN, head=True)
f.text(1090, 300, "eret 返回", 14, GREEN, "end")
f.text(852, 362, "地址或权限不对：发信号", 14, RED)
f.arrow(824, 372, 850, 372, RED)
f.footer("异常返回后 PC 没有前进：硬件把失败的那条指令再执行一遍")
f.save(__file__, "ch15_path")
