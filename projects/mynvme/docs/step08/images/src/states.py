import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 640, "控制器只有三个状态", "谁把它推向下一个状态；每个状态下，请求会怎样")

def state(x, color, name, lines):
    f.panel(x, 190, 300, 200, "", color)
    f.text(x + 150, 228, name, 22, color, "middle", bold=True, mono=True)
    for i, s in enumerate(lines):
        f.text(x + 150, 268 + 28 * i, s, 14, INK, "middle", fit=284)

state(60, GREEN, "LIVE", ["请求照常进 SQ", "超时处理函数先收 CQ，", "再发 Abort"])
state(450, PURPLE, "RESETTING", ["reset_work 正在处理", "新请求在块层排队（quiesce）", "超时处理函数只说“晚点再问”"])
state(840, RED, "DEAD", ["不会再出去", "queue_rq 直接返回错误", "磁盘标记为 dead"])

f.arrow(362, 250, 446, 250, PURPLE)
f.text(404, 184, "一个请求超时，", 13, PURPLE, "middle")
f.text(404, 202, "Abort 没中止它", 13, PURPLE, "middle")
f.arrow(446, 340, 362, 340, GREEN)
f.text(404, 412, "重置成功：", 13, GREEN, "middle")
f.text(404, 430, "重发在途请求", 13, GREEN, "middle")
f.arrow(752, 290, 836, 290, RED)
f.text(794, 412, "启用或建队列", 13, RED, "middle")
f.text(794, 430, "失败", 13, RED, "middle")
f.line([(210, 186), (210, 128), (990, 128), (990, 184)], RED, head=True)
f.text(600, 116, "admin 命令超时；或同一个请求重置后又超时", 14, RED, "middle")

f.box(60, 466, 1080, 52, "进入 RESETTING 或 DEAD 都要排上同一个 reset_work：同一时刻只有一个地方在收拾在途请求", GOLD, size=15)
f.footer("每个在途请求恰好有一个结局：收到完成、重发，或者以错误结束")
f.save(__file__, "states")
