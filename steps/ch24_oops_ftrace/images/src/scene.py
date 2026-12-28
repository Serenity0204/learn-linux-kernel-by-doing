import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "查一起内核事故，先问清楚要问什么", "四样工具像事故调查的四种证据：有的事先写好，有的出事才有，有的要用时才打开")


def card(x, y, title, color, q, a):
    f.panel(x, y, 270, 420, title, color)
    f.text(x + 135, y + 340, q, 14, INK, "middle")
    f.text(x + 135, y + 372, a, 15, color, "middle", bold=True, mono=True)


# 1: the driver's notebook
card(32, 92, "行车日志", GOLD, "「它走到哪一步了？」", "printk / pr_debug")
f.person(100, 190, GOLD, 1.6)
f.rect(150, 180, 96, 130, "#FFF7D6", GOLD, rx=6)
for i in range(6):
    f.line([(162, 200 + i * 18), (234 - (i % 3) * 12, 200 + i * 18)], GRAY, 2.5)
f.line([(236, 176), (206, 232)], INK, 6)
# 2: the accident report
card(322, 92, "事故报告", RED, "「它死在哪？死时手里有什么？」", "oops")
f.rect(392, 160, 130, 170, WHITE, RED, rx=6, shadow=True)
f.rect(432, 150, 50, 20, GRAY, rx=5)
f.text(457, 194, "Oops #1", 15, RED, "middle", bold=True)
for i, s in enumerate(("pc: ....+0xc", "x0: 0000", "Call trace:")):
    f.text(406, 224 + i * 26, s, 13, INK, mono=True)
f.line([(408, 300), (436, 312), (458, 292), (502, 316)], RED, 3)
# 3: traffic cameras on poles
card(612, 92, "路口监控", PURPLE, "「谁调用了谁？花了多久？」", "ftrace")
f.rect(650, 292, 196, 26, "#CBD5E1", rx=4)
for x in (668, 712, 756, 800):
    f.line([(x, 305), (x + 24, 305)], WHITE, 3)
for x, c in ((680, PURPLE), (806, PURPLE)):
    f.line([(x, 292), (x, 170)], INK, 5)
    f.rect(x - 22, 158, 44, 24, c, rx=5)
    f.circle(x + (14 if x < 700 else -14), 170, 7, WHITE)
f.line([(696, 180), (724, 276), (766, 276)], PURPLE, 1.5, dash="5 4")
f.line([(790, 180), (762, 276)], PURPLE, 1.5, dash="5 4")
f.rect(718, 266, 58, 28, GREEN, rx=8)
f.circle(730, 296, 7, INK)
f.circle(764, 296, 7, INK)
# 4: a camera you mount yourself
card(902, 92, "自带摄像头", GREEN, "「这一处，当时的参数是什么？」", "kprobe")
f.person(964, 190, GREEN, 1.6)
f.rect(1010, 214, 88, 60, INK, rx=8)
f.circle(1054, 244, 20, "#94A3B8", WHITE)
f.rect(1022, 204, 26, 12, INK, rx=3)
f.line([(988, 244), (1010, 244)], "#F8C9A0", 8)
f.line([(1102, 234), (1140, 200)], GREEN, 2, dash="5 4")
f.line([(1102, 252), (1140, 300)], GREEN, 2, dash="5 4")
f.footer("先问问题，再挑工具：出过事看报告，平时记日志，想看过程开监控，想看一个点自己装摄像头")
f.save(__file__, "ch24_scene")
