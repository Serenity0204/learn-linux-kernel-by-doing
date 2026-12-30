import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "邮局分拣：信封上的编号，不是房子的位置", "寄信人只写编号；分拣员逐级查目录，才知道信该送到哪里")

f.person(90, 200, BLUE, 1.3)
f.text(90, 290, "寄信人", 15, INK, "middle", bold=True)
f.text(90, 312, "（程序）", 13, SOFT, "middle")
f.box(160, 190, 150, 66, "编号 A-7-3-9", BLUE, "虚拟地址")

names = [("总目录", "0 级表"), ("分区目录", "1 级表"), ("街道目录", "2 级表"), ("门牌目录", "3 级表")]
for i, (a, b) in enumerate(names):
    x = 370 + i * 140
    f.box(x, 186, 112, 74, a, PURPLE, b)
    if i:
        f.arrow(x - 28, 223, x - 2, 223, PURPLE)
f.arrow(312, 223, 368, 223, BLUE)
f.arrow(904, 223, 950, 223, GREEN)
f.box(952, 186, 200, 74, "真正的房子", ORANGE, "物理地址（页框）")

f.box(470, 96, 300, 48, "分拣员手边的便签：TLB", GREEN, size=15)
f.line([(235, 188), (235, 120), (468, 120)], GREEN, head=True)
f.line([(772, 120), (1052, 120), (1052, 184)], GREEN, head=True)
f.text(300, 108, "记过就直接送", 13, GREEN)

f.box(160, 320, 150, 60, "总册在哪？", GRAY, "TTBR 寄存器")
f.line([(312, 350), (426, 350), (426, 262)], GRAY, head=True)
f.text(440, 344, "用户的总册每个进程一本（TTBR0），内核的总册全体共用一本（TTBR1）", 14, INK)

f.line([(706, 262), (706, 402)], RED, head=True)
f.text(718, 392, "查不到，或者这个编号不许这样用", 13, RED)
f.box(560, 406, 300, 66, "按铃叫主管：内核", RED, "异常")
f.box(160, 406, 340, 66, "退件单：原因 + 编号", GOLD, "ESR_EL1 和 FAR_EL1")
f.arrow(558, 439, 502, 439, RED)
f.line([(862, 439), (988, 439), (988, 262)], GREEN, head=True)
f.text(998, 342, "补好目录，", 13, GREEN)
f.text(998, 362, "同一封信再投一次", 13, GREEN)

f.footer("编号到房子的对应关系全写在目录里；目录改了，便签必须跟着撕掉", h=46)
f.save(__file__, "ch04_post")
