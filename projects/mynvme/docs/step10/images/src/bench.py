import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *
def draw(out, t):
    """The figure in one language; t(english, chinese) picks the string."""
    f = Fig(1200, 640, t("Polled queues: about twice the IOPS, and no interrupts", "轮询队列上 IOPS 约高一倍，中断次数是 0"),
            t("this driver, 4 KiB random reads, medians of 3 rounds. QEMU emulation: compare relatively only", "本驱动，4 KiB 随机读，三轮中位数。QEMU 软件模拟，只能互相比较"))

    # IOPS, medians of three rounds (projects/mynvme/bench.sh, 2026-12-29)
    groups = [(t("QD 1, 1 job", "深度 1，1 个任务"), (842, 1805, 767)), (t("QD 32, 1 job", "深度 32，1 个任务"), (1292, 2420, 1229)),
              (t("QD 32, 4 jobs", "深度 32，4 个任务"), (4207, 8983, 6716))]
    series = [(t("4 interrupt queues", "4 个中断队列"), PURPLE), (t("2 polled queues (--hipri)", "2 个轮询队列（--hipri）"), GREEN), (t("1 interrupt queue", "1 个中断队列"), GRAY)]
    for i, (name, c) in enumerate(series):
        f.rect(220 + 280 * i, 92, 18, 18, c, rx=3)
        f.text(246 + 280 * i, 106, name, 14, INK)

    base, scale = 500, 360 / 10000
    for v in (0, 2000, 4000, 6000, 8000, 10000):
        y = base - v * scale
        f.line([(100, y), (1150, y)], LINE, sw=1)
        f.text(90, y + 5, str(v), 12, SOFT, "end")
    f.text(40, 128, "IOPS", 13, SOFT)
    for g, (label, values) in enumerate(groups):
        x = 150 + 340 * g
        for i, v in enumerate(values):
            h = v * scale
            f.rect(x + 86 * i, base - h, 74, h, series[i][1], rx=4)
            f.text(x + 86 * i + 37, base - h - 8, str(v), 13, INK, "middle")
        f.text(x + 123, base + 28, label, 14, INK, "middle")

    f.footer(t("Rounds often differ by 20%: only large differences mean something", "三轮之间相差常有两成：只有成倍的差别值得下结论"))
    f.save(__file__, out)


# README.md (GitHub) shows the English one, from the images folder of the project
draw("../../../images/bench_en", lambda en, zh: en)
draw("bench", lambda en, zh: zh)           # the Chinese pages
