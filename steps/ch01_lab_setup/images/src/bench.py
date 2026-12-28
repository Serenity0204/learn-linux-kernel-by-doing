import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 600, "在试车台上玩发动机，而不是拿上班开的车", "QEMU 是试车台：发动机怎么炸，炸的都只是台架上的这一台")

# the daily car, left
f.rect(32, 100, 300, 400, PALE[GRAY], rx=14)
f.text(182, 130, "你的电脑 = 上班开的车", 15, INK, "middle", bold=True)
f.raw(f'<path d="M70 330 q4 -40 40 -46 l36 -50 h80 l40 50 q36 4 40 46 z" fill="{PALE[BLUE]}" stroke="{BLUE}" stroke-width="2"/>')
f.circle(115, 335, 24, "#334155"); f.circle(115, 335, 9, LINE)
f.circle(255, 335, 24, "#334155"); f.circle(255, 335, 9, LINE)
f.text(182, 400, "里面的东西不能坏", 14, INK, "middle")
f.text(182, 424, "内核一崩，整台机器停摆", 13, RED, "middle")

# the test bench
f.rect(360, 100, 808, 400, WHITE, ORANGE, rx=14, shadow=True)
f.text(764, 130, "试车台 = QEMU（用软件假装出油路、仪表、开关）", 15, ORANGE, "middle", bold=True)
f.rect(392, 392, 500, 22, "#94A3B8", rx=4)
for x in (420, 850):
    f.rect(x, 414, 18, 58, "#94A3B8", rx=3)

# the engine
f.rect(520, 262, 230, 130, PALE[PURPLE], PURPLE, rx=14, sw=2.4)
for i in range(4):
    f.rect(538 + 52 * i, 224, 38, 40, PALE[PURPLE], PURPLE, rx=6)
f.circle(750, 330, 30, WHITE, PURPLE); f.circle(750, 330, 8, PURPLE)
f.text(628, 320, "发动机 = 内核", 16, INK, "middle", bold=True)
f.text(628, 346, "Image", 14, SOFT, "middle", mono=True)

# gauges
for x, name in ((436, "串口"), (436, "磁盘")):
    y = 206 if name == "串口" else 306
    f.circle(x, y, 34, WHITE, ORANGE)
    f.line([(x, y), (x + 18, y - 18)], RED, 3)
    f.text(x, y + 56, "假" + name, 13, ORANGE, "middle")
f.line([(472, 206), (520, 272)], ORANGE, 3)
f.line([(472, 306), (520, 330)], ORANGE, 3)

# toolbox with the first tool
f.rect(930, 306, 200, 130, PALE[BLUE], BLUE, rx=8, sw=2.2)
f.raw(f'<path d="M990 306 v-20 h80 v20" fill="none" stroke="{BLUE}" stroke-width="6"/>')
f.text(1030, 346, "随车工具箱", 15, INK, "middle", bold=True)
f.text(1030, 370, "= initramfs", 13, SOFT, "middle", mono=True)
f.rect(948, 386, 164, 36, WHITE, BLUE, rx=6)
f.text(1030, 409, "第一个接手的：/init", 13, BLUE, "middle")

# the diagnostic tablet
f.rect(930, 156, 200, 96, INK, rx=10)
f.text(1030, 186, "诊断仪 = GDB", 14, WHITE, "middle", bold=True)
f.line([(950, 224), (972, 224), (984, 204), (1000, 240), (1014, 218), (1110, 218)], "#4ADE80", 2.4)
f.line([(930, 236), (760, 280)], GREEN, 2.4, dash="6 5", head=True)
f.footer("三样东西缺一不可：内核 Image、根文件系统、QEMU。弄坏了，关掉重来只要几秒")
f.save(__file__, "ch01_bench")
