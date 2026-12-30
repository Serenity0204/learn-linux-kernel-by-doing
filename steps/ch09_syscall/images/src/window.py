from _common import *

f = Fig(1200, 560, "系统调用像银行柜台：你递单子，里面的人办事", "客户进不了金库；能做的事只有单子上印好的那几种")
f.rect(32, 96, 400, 366, "#F0F9FF", BLUE, rx=12)
f.text(232, 122, "大厅：用户态（EL0）", 16, BLUE, "middle", bold=True)
f.person(120, 210, BLUE, 1.3)
f.text(120, 292, "客户 = 你的程序", 14, INK, "middle")
f.rect(212, 160, 196, 236, WHITE, GOLD, rx=8, shadow=True)
f.text(310, 186, "业务单", 16, GOLD, "middle", bold=True)
for i, (k, v) in enumerate([("业务号 x8", "64 (write)"), ("第 1 项 x0", "fd = 1"), ("第 2 项 x1", "缓冲区地址"), ("第 3 项 x2", "长度 15")]):
    y = 208 + i * 44
    f.text(226, y + 14, k, 13, SOFT)
    f.rect(226, y + 20, 168, 22, "#FBF0C9", rx=4)
    f.text(310, y + 36, v, 13, INK, "middle")

f.rect(468, 96, 54, 366, PALE[GRAY], GRAY, rx=6)
for i, c in enumerate("防弹玻璃"):
    f.text(495, 150 + i * 30, c, 18, GRAY, "middle", bold=True)
f.rect(452, 282, 86, 60, WHITE, ORANGE, rx=8)
f.text(495, 307, "递单口", 13, ORANGE, "middle", bold=True)
f.text(495, 328, "svc #0", 13, INK, "middle", mono=True)
f.arrow(410, 312, 450, 312, ORANGE)
f.arrow(540, 312, 590, 312, ORANGE)

f.rect(558, 96, 610, 366, "#F5F3FF", PURPLE, rx=12)
f.text(863, 122, "柜台里：内核态（EL1）", 16, PURPLE, "middle", bold=True)
steps = [("抄单留底", "寄存器存进 pt_regs"), ("查业务目录", "sys_call_table[x8]"), ("核对材料", "检查参数，不信客户"),
         ("把材料抄进来办", "copy_from_user"), ("回执", "x0 = 结果或 -错误码")]
for i, (a, b) in enumerate(steps):
    y = 142 + i * 62
    f.circle(618, y + 24, 15, PURPLE, label=str(i + 1))
    f.box(648, y, 250, 48, a, PURPLE)
    f.text(920, y + 30, b, 14, SOFT)
    if i < 4:
        f.arrow(773, y + 49, 773, y + 61, PURPLE)
f.footer("单子上写的地址和长度都只是客户的说法：办事员要自己核对，并且把内容抄进柜台里再看。")
f.save(__file__, "ch09_window")
