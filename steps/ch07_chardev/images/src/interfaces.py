import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

import math

f = Fig(1200, 572, "同一个驱动，四扇门", "先问“这是什么东西”，再决定从哪扇门递出去")

doors = [
    (40, BLUE, "/dev", "数据流", ["传很多数据", "二进制、读写、ioctl、mmap", "程序依赖它，不能乱改"]),
    (326, GREEN, "/sys", "一个文件一个值", ["设备的属性和开关", "cat 读、echo 写", "是稳定的 ABI"]),
    (612, GOLD, "/proc", "状态报告", ["进程信息和老接口", "一页给人看的文字", "驱动新接口尽量别放这里"]),
    (898, GRAY, "debugfs", "后门工具箱", ["只给开发者调试", "格式随便、随时可改", "正式功能不能依赖它"]),
]
for x, c, name, what, lines in doors:
    w, mid = 262, x + 131
    f.rect(x, 96, w, 374, WHITE, c, rx=14, shadow=True)
    f.text(mid, 130, name, 20, c, "middle", bold=True, mono=True)
    f.text(mid, 156, what, 15, INK, "middle")
    f.rect(x + 16, 174, w - 32, 180, PALE[c], rx=10)
    for i, s in enumerate(lines):
        f.circle(x + 26, 384 + 30 * i, 3.5, c)
        f.text(x + 38, 389 + 30 * i, s, 13, INK, fit=w - 44)

# /dev: a pipe with bytes flowing through it
f.rect(62, 232, 218, 64, WHITE, BLUE, rx=6, sw=3)
for x in (52, 274):
    f.rect(x, 222, 16, 84, BLUE, rx=4)
for i, b in enumerate("68656c6c"[i:i + 2] for i in range(0, 8, 2)):
    f.rect(80 + 48 * i, 248, 36, 32, PALE[BLUE], BLUE, rx=4)
    f.text(98 + 48 * i, 269, b, 14, INK, "middle", mono=True)
f.arrow(96, 326, 246, 326, BLUE)

# /sys: a dial and a switch
f.circle(420, 262, 46, WHITE, GREEN)
for k in range(9):
    a = math.radians(150 + 30 * k)
    f.line([(420 + 52 * math.cos(a), 262 + 52 * math.sin(a)), (420 + 60 * math.cos(a), 262 + 60 * math.sin(a))], GREEN, 2)
f.line([(420, 262), (444, 232)], GREEN, 6)
f.circle(420, 262, 8, GREEN)
f.rect(500, 232, 40, 66, WHITE, GREEN, rx=20)
f.circle(520, 252, 15, GREEN)
f.text(420, 340, "times = 3", 14, INK, "middle", mono=True)
f.text(520, 340, "on/off", 14, INK, "middle", mono=True)

# /proc: a printed report
f.raw(f'<path d="M688 190 h92 l26 26 v122 h-118 z" fill="{WHITE}" stroke="{GOLD}" stroke-width="2"/>')
f.raw(f'<path d="M780 190 v26 h26 z" fill="{PALE[GOLD]}" stroke="{GOLD}" stroke-width="2"/>')
for i, s in enumerate(["minor: 257", "times: 3", "reads: 4"]):
    f.text(699, 248 + 28 * i, s, 14, INK, mono=True)

# debugfs: a magnifying glass over a counter
f.rect(942, 214, 120, 54, WHITE, GRAY, rx=8)
f.text(1002, 248, "reads 4", 15, INK, "middle", mono=True)
f.line([(1096, 310), (1128, 342)], INK, 10)
f.circle(1070, 284, 38, "none", INK)
f.text(1070, 290, "?", 22, INK, "middle", bold=True)

f.footer("数据走 /dev，设置走 /sys，调试走 debugfs；/proc 留给进程信息和历史接口")
f.save(__file__, "ch07_interfaces")
