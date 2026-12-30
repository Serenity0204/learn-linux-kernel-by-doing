import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 540, "抽样看得见什么，看不见什么", "一个进程在一个 CPU 上的时间线；竖线是定时器抽样（cpu-clock）")
X, W = 180, 960
def span(y, a, b, color, label=""):
    f.box(X + a * 40, y, (b - a) * 40, 46, label, color, size=14)

f.text(40, 138, "进程在做什么", 15, bold=True)
span(112, 0, 6, BLUE, "parse()")
span(112, 6, 9, PURPLE, "read() 前半")
span(112, 9, 16, GRAY, "睡眠：等磁盘")
span(112, 16, 19, PURPLE, "关中断区间")
span(112, 19, 24, BLUE, "parse()")
f.text(40, 232, "定时器到点", 15, bold=True)
ticks = [0.8 + 1.5 * i for i in range(16)]
for t in ticks:
    x = X + t * 40
    if 9 <= t < 16:
        f.line([(x, 206), (x, 250)], LINE, 2, dash="4,4")
    elif 16 <= t < 19:
        f.line([(x, 206), (x, 236)], RED, 2, dash="4,4")
    else:
        f.line([(x, 206), (x, 250)], GREEN, 3)
f.text(40, 312, "记下的样本", 15, bold=True)
for t in ticks:
    if 9 <= t < 16:
        continue
    late = 16 <= t < 19
    x = X + (19.1 + (t - 16) * 0.22 if late else t) * 40
    f.circle(x, 306, 6, RED if late else GREEN)
f.line([(X + 17 * 40, 244), (X + 19.1 * 40, 296)], RED, head=True)
f.arrow(X + 9 * 40, 340, X + 16 * 40, 340, GRAY, both=True)
f.text(X + 12.5 * 40, 364, "一个样本也没有：off-CPU 时间", 14, SOFT, "middle")
f.text(X + 19.9 * 40, 364, "中断开了才记下，账算错地方（打滑）", 14, RED, "middle")
f.panel(32, 388, 1136, 62)
f.text(600, 425, "想看“睡了多久、为什么睡”，要跟踪调度事件 sched_switch，不能靠 on-CPU 抽样", 15, anchor="middle")
f.footer("火焰图的宽度是 CPU 时间的份额，不是用户等了多久")
f.save(__file__, "ch25_sampling")
