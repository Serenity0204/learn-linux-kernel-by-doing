import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 520, "bug1：唤醒发生时，读者还没进名单", "时间从左往右。时间戳来自 kprobe 记录（秒）")
X = {3.057: 250, 3.144: 520, 3.380: 830}
f.text(60, 188, "读者 cat", 16, BLUE, bold=True)
f.text(60, 328, "写者 sh", 16, GREEN, bold=True)

f.box(190, 154, 150, 56, "看到 len = 0", BLUE, size=14)
f.box(352, 154, 440, 56, "slow_work(300)：睡在 msleep 里", GRAY, sub="状态 D，不在 readq 上", size=15)
f.box(804, 154, 140, 56, "登记到 readq", BLUE, size=14)
f.box(956, 154, 196, 56, "schedule()：睡下", RED, sub="再没人来叫", size=14)

f.box(420, 294, 140, 56, "len = 2", GREEN, size=15, mono=True)
f.box(572, 294, 190, 56, "wake_up(readq)", GREEN, sub="名单是空的", size=14)

f.arrow(640, 290, 640, 216, RED, dash="6 5")
f.text(652, 262, "这一喊没人听见", 13, RED)

f.line([(190, 392), (1140, 392)], GRAY, 2, head=True)
for x, label in ((352, "3.057 msleep"), (500, "3.144 写和唤醒"), (874, "3.380 prepare_to_wait")):
    f.line([(x, 384), (x, 400)], GRAY, 2)
    f.text(x, 420, label, 13, SOFT, "middle", mono=False)

f.footer("「看条件」之后、「登记」之前是一条缝；登记之后必须再看一次")
f.save(__file__, "ch08_lab2_lost")
