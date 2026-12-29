import _common  # noqa: F401
from draw import *

f = Fig(1200, 650, "workqueue 是队列的名字，干活的是按 CPU 共享的 worker 池", "你只和上面一排打交道；下面的线程由内核按需创建和回收（cmwq）")

f.text(32, 112, "你用的：workqueue", 15, GREEN, bold=True)
for x, name, sub in ((32, "events", "schedule_work() 用它"), (330, "你的队列 A", "alloc_workqueue(WQ_PERCPU)"),
                     (628, "你的队列 B", "WQ_UNBOUND 或有序"), (926, "events_bh", "WQ_BH")):
    f.box(x, 126, 244, 64, name, GREEN, sub=sub, bold=True)

f.text(545, 236, "内核管的：worker_pool", 15, PURPLE, bold=True)
pools = ((32, "CPU 0 的池", "普通 + 高优先级"), (330, "CPU 1 的池", "普通 + 高优先级"),
         (628, "不绑核的池", "按属性和节点分"), (926, "CPU 0/1 的 BH 池", "没有线程"))
for x, name, sub in pools:
    color = GOLD if x == 926 else PURPLE
    f.panel(x, 272, 244, 190, "", color)
    f.text(x + 122, 300, name, 15, color, "middle", bold=True)
    f.text(x + 122, 322, sub, 13, SOFT, "middle")

for x, a, b in ((32, "kworker/0:0", "kworker/0:1"), (330, "kworker/1:0", "kworker/1:1"), (628, "kworker/u4:0", "kworker/u4:1")):
    for i, s in enumerate((a, b)):
        f.box(x + 34, 338 + i * 48, 176, 38, s, BLUE if i == 0 else GRAY, mono=True, size=13)
f.box(960, 338, 176, 86, "软中断里执行", GOLD, sub="HI / TASKLET", size=14)

# pwq links
for x1, x2, c in ((100, 110, GREEN), (210, 390, GREEN), (400, 180, GREEN), (500, 470, GREEN),
                  (750, 750, GREEN), (1048, 1048, GREEN)):
    f.line([(x1, 190), (x2, 270)], c, 2, head=True)
f.text(775, 226, "每条绿线是一个 pool_workqueue", 13, INK)
f.text(775, 246, "max_active 记在它上面", 13, SOFT)

f.box(32, 488, 838, 46, "rescuer：每个 WQ_MEM_RECLAIM 队列一个保底线程，内存紧到建不出 worker 时出手", RED, size=14)
f.box(890, 488, 280, 46, "idle 超过 5 分钟的 worker 回收", GRAY, size=14)

f.footer("一个 work 睡下，池发现没人在跑，就唤醒另一个 worker：所以 work 里可以睡，又不用自己建线程")
f.save(__file__, "ch23_cmwq")
