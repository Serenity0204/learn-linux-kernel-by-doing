import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 620, "丢了一条命令之后的几秒钟", "drop=1、io_timeout=2 秒时发生的事（从左到右是时间，不按比例）")
rows = [(150, "进程 dd", BLUE), (250, "blk-mq", GRAY), (350, "驱动", PURPLE), (450, "控制器", ORANGE)]
for y, name, c in rows:
    f.text(52, y + 5, name, 16, c, bold=True)
    f.line([(150, y), (1160, y)], LINE, sw=1.5)

f.rect(170, 134, 960, 32, PALE[BLUE], BLUE)
f.text(650, 155, "在 read() 里睡着，什么都不知道", 14, INK, "middle")

f.box(170, 228, 110, 44, "发请求", GRAY, size=14)
f.box(170, 328, 110, 44, "queue_rq", PURPLE, size=14, mono=True)
f.arrow(296, 350, 350, 446, RED, dash="6 4")
f.text(360, 450 - 10, "命令丢了", 14, RED)
f.line([(290, 250), (460, 250)], GRAY, dash="5 4")
f.text(375, 238, "计时 2 秒", 14, GRAY, "middle")
f.box(464, 228, 100, 44, "超时", RED, size=14)
f.box(420, 328, 130, 44, "① 收 CQ", PURPLE, size=14)
f.box(560, 328, 130, 44, "② Abort", PURPLE, size=14)
f.box(700, 328, 130, 44, "③ 重置", PURPLE, size=14)
f.box(840, 328, 130, 44, "④ 重排", PURPLE, size=14)
f.arrow(625, 376, 625, 440, ORANGE, both=True)
f.text(625, 476, "result=1：没中止", 13, ORANGE, "middle")
f.arrow(765, 376, 765, 440, ORANGE, both=True)
f.text(765, 476, "停用、再启用", 13, ORANGE, "middle")
f.box(880, 228, 110, 44, "再发一次", GRAY, size=14)
f.arrow(945, 276, 1010, 446, GREEN)
f.arrow(1040, 446, 1100, 172, GREEN)
f.text(1010, 476, "这次做完了", 13, GREEN, "middle")

f.text(650, 526, "停用之后设备不再做 DMA，这时才能解除缓冲区的映射、把请求放回队列", 15, INK, "middle")
f.footer("进程只觉得这次读慢了两三秒；数据是对的")
f.save(__file__, "lost")
