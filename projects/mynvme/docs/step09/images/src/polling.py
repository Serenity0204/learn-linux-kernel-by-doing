import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 660, "谁发现命令做完了：中断，还是自己去看", "上：中断队列。下：轮询队列（poll_queues > 0，io_uring IOPOLL 或 fio --hipri）")

def lane(y, label, color):
    f.text(40, y + 26, label, 14, color, bold=True)

f.panel(32, 92, 1136, 210, "", PURPLE)
f.text(52, 122, "中断", 18, PURPLE, bold=True)
lane(134, "进程的 CPU", BLUE)
lane(194, "控制器", ORANGE)
f.box(170, 134, 130, 40, "提交", BLUE, size=14)
f.box(304, 134, 460, 40, "睡眠：CPU 去跑别的任务", GRAY, size=14)
f.box(836, 134, 110, 40, "中断处理", RED, size=14)
f.box(950, 134, 100, 40, "唤醒", RED, size=14)
f.box(1054, 134, 96, 40, "返回", BLUE, size=14)
f.box(304, 194, 520, 40, "执行命令，把完成项写进 CQ", ORANGE, size=14)
f.arrow(826, 214, 880, 178, ORANGE)
f.text(880, 218, "发 MSI-X", 13, ORANGE)
f.text(600, 278, "红色部分是中断的代价：打断、保存现场、唤醒、重新调度", 14, RED, "middle")

f.panel(32, 322, 1136, 210, "", GREEN)
f.text(52, 352, "轮询", 18, GREEN, bold=True)
lane(364, "进程的 CPU", BLUE)
lane(424, "控制器", ORANGE)
f.box(170, 364, 130, 40, "提交", BLUE, size=14)
for i in range(10):
    f.box(304 + 52 * i, 364, 50, 40, "看CQ", GREEN, size=12)
f.box(828, 364, 96, 40, "返回", BLUE, size=14)
f.box(304, 424, 520, 40, "执行命令，把完成项写进 CQ（这个 CQ 不发中断）", ORANGE, size=14)
f.arrow(826, 444, 854, 408, ORANGE, dash="5 4")
f.text(600, 504, "快一点发现，代价是这段时间 CPU 一直在转圈，什么别的都不做", 14, INK, "middle")

f.footer("轮询是拿 CPU 换延迟：盘越快，中断的固定开销占得越大，越划算")
f.save(__file__, "polling")
