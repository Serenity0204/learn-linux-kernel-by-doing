import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "调度类是一架梯子，从上往下问", "pick_next_task() 从最高一级开始问“你有要运行的吗”，第一个答应的赢")

rows = [("stop", "stop_sched_class", "内核自用：迁移线程、热插拔", "用户不能选", GRAY),
        ("dl", "dl_sched_class", "SCHED_DEADLINE：运行时间/期限/周期，先到期先跑", "sched_setattr", RED),
        ("rt", "rt_sched_class", "SCHED_FIFO、SCHED_RR：优先级 1–99", "chrt", ORANGE),
        ("fair", "fair_sched_class", "SCHED_NORMAL、BATCH、IDLE：按 nice 分时间（EEVDF）", "绝大多数任务", GREEN),
        ("ext", "ext_sched_class", "SCHED_EXT：BPF 写的调度器（本书内核没开）", "sched_ext", BLUE),
        ("idle", "idle_sched_class", "每个 CPU 的 idle 任务，永远有得选", "swapper/N", GRAY)]
for i, (short, name, what, how, c) in enumerate(rows):
    y = 100 + i * 66
    x = 60 + i * 26
    f.rect(x, y, 1040 - i * 26, 56, PALE[c], c)
    f.text(x + 20, y + 34, short, 18, c, bold=True)
    f.text(x + 90, y + 34, name, 14, INK, mono=True)
    f.text(x + 300, y + 34, what, 14, INK, fit=620 - i * 10)
    f.text(1080, y + 34, how, 13, SOFT, "end")
f.arrow(34, 112, 34, 470, PURPLE)
f.text(30, 496, "询问顺序", 13, PURPLE)

f.footer("高一级只要有可运行的任务，低一级就得等。所以一个忙的 FIFO 任务能挡住所有普通任务。")
f.save(__file__, "ch19_classes")
