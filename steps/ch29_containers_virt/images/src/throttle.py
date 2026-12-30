import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 500, "cpu.max = 20000 100000：每 100 ms 只能跑 20 ms", "CPU 再空闲，配额用完也得停下来等下一个周期")
X0, PER = 130, 200          # one period of 100 ms is 200 px
f.text(32, 178, "想跑的", 15, INK)
f.text(32, 196, "忙循环", 13, SOFT)
f.rect(X0, 160, 5 * PER, 46, PALE[BLUE], BLUE, rx=4)
f.text(X0 + 2.5 * PER, 189, "一直想用一个完整的 CPU", 14, INK, "middle")
f.text(32, 268, "实际跑的", 15, INK)
for i in range(5):
    x = X0 + i * PER
    f.rect(x, 250, 40, 46, PALE[GREEN], GREEN, rx=3)
    f.text(x + 20, 279, "20", 13, INK, "middle")
    f.rect(x + 40, 250, 160, 46, PALE[RED], RED, rx=3, dash="6 4")
    f.text(x + 120, 279, "被节流 80 ms", 13, RED, "middle")
for i in range(6):
    x = X0 + i * PER
    f.line([(x, 130), (x, 330)], GRAY, 1.2, dash="3 4")
    f.text(x, 350, f"{i * 100} ms", 12, SOFT, "middle", mono=True)
for i in range(5):
    f.arrow(X0 + i * PER + 4, 128, X0 + i * PER + 4, 152, GOLD)
f.text(X0, 112, "每个周期开头，配额重新加满 20 ms", 13, GOLD)
f.text(600, 388, "跑了 500 ms 之后，cpu.stat 里：nr_periods 5、nr_throttled 5、usage_usec ≈ 100000", 14, INK, "middle", mono=False)
f.footer("延迟敏感的服务被 limit 卡住时，看的不是 CPU 使用率，而是 nr_throttled")
f.save(__file__, "ch29_throttle")
