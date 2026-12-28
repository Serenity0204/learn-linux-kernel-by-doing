import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "任务在几个「地方」之间走动", "ps 里的字母，说的是它现在在哪里")

# run queue bench
f.rect(32, 96, 330, 250, PALE[BLUE], rx=14)
f.text(197, 124, "候位长椅 = 运行队列", 16, BLUE, "middle", bold=True)
f.text(197, 146, "TASK_RUNNING，ps：R", 13, SOFT, "middle")
for x in (90, 170, 250):
    f.person(x, 230, BLUE, 1.2)
f.rect(60, 286, 270, 14, "#94A3B8", rx=4)
for x in (80, 310):
    f.line([(x, 300), (x, 326)], GRAY, 6)

# cpu seat
f.rect(480, 96, 240, 250, PALE[GREEN], rx=14)
f.text(600, 124, "座位 = CPU", 16, GREEN, "middle", bold=True)
f.text(600, 146, "也是 TASK_RUNNING，ps：R", 13, SOFT, "middle")
f.rect(548, 180, 104, 110, WHITE, GREEN, rx=10, shadow=True)
f.person(600, 222, GREEN, 1.3)
f.rect(560, 290, 80, 16, ORANGE, rx=4)
f.text(600, 332, "一个 CPU 一个座位", 13, INK, "middle")

f.arrow(366, 196, 476, 196, BLUE, "被选中")
f.arrow(476, 262, 366, 262, GRAY, "被抢占")

# lounge
f.rect(838, 96, 330, 250, PALE[GOLD], rx=14)
f.text(1003, 124, "休息室（有呼叫器，也有门铃）", 15, GOLD, "middle", bold=True)
f.text(1003, 146, "TASK_INTERRUPTIBLE，ps：S", 13, SOFT, "middle")
f.person(940, 230, GOLD, 1.3)
f.circle(1010, 262, 12, RED, INK)
f.text(985, 190, "z z", 18, SOFT)
f.rect(1088, 196, 48, 30, WHITE, INK, rx=8)
f.circle(1112, 211, 8, GOLD)
f.text(1112, 246, "信号门铃", 13, INK, "middle")
f.text(1003, 318, "数据来了或信号来了，都会起身", 13, INK, "middle")
f.arrow(724, 214, 834, 214, GOLD, "等数据")

# operating room
f.rect(838, 374, 330, 180, PALE[RED], rx=14)
f.text(1003, 402, "手术室（门铃被拔掉）", 15, RED, "middle", bold=True)
f.text(1003, 424, "TASK_UNINTERRUPTIBLE，ps：D", 13, SOFT, "middle")
f.rect(930, 486, 140, 14, "#94A3B8", rx=4)
f.person(955, 466, RED, 0.8)
f.line([(970, 478), (1060, 478)], RED, 12)
f.text(1003, 532, "只认 wake_up；kill -9 也要等它出来", 13, INK, "middle")
f.line([(700, 350), (700, 440), (834, 440)], RED, head=True)
f.text(712, 430, "等磁盘之类", 13, RED)

# killable side door
f.rect(420, 446, 250, 108, WHITE, PURPLE, rx=12, dash="6 4")
f.text(545, 474, "TASK_KILLABLE", 14, PURPLE, "middle", bold=True, mono=True)
f.text(545, 498, "手术室留一扇小门：", 13, INK, "middle")
f.text(545, 518, "只有致命信号叫得动", 13, INK, "middle")
f.text(545, 538, "ps 里同样显示 D", 13, SOFT, "middle")
f.line([(670, 500), (834, 500)], PURPLE, dash="6 4", head=True)

# the way back
f.line([(838, 330), (780, 330), (780, 368), (250, 368), (250, 350)], PURPLE, head=True)
f.text(430, 392, "wake_up()：回到长椅排队，不是直接坐上 CPU", 14, PURPLE, "middle")

f.footer("睡着的任务不占 CPU；叫醒只是让它重新排队")
f.save(__file__, "ch08_states")
