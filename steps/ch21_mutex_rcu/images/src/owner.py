"""The mutex owner word and the three paths of mutex_lock()."""
import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "mutex 的锁字：一个指针加三个标志位", "task_struct 至少按缓存行对齐，指针低位本来就是 0，正好拿来放标志（kernel/locking/mutex.h）")

f.text(32, 116, "atomic_long_t owner", 15, mono=True)
f.rect(240, 94, 520, 52, PALE[PURPLE], PURPLE, rx=4)
f.text(500, 126, "持锁任务的 task_struct 指针（高位）", 15, anchor="middle")
for i, (name, bit, c) in enumerate((("PICKUP", "位 2", GOLD), ("HANDOFF", "位 1", GOLD), ("WAITERS", "位 0", GOLD))):
    x = 760 + i * 130
    f.rect(x, 94, 130, 52, PALE[c], c, rx=4)
    f.text(x + 65, 118, name, 14, anchor="middle", mono=True)
    f.text(x + 65, 138, bit, 12, SOFT, "middle")

rows = [
    (GREEN, "① 快路径", "owner == 0", "一次 cmpxchg 把 0 换成 current", "没人用锁时只有这一条"),
    (ORANGE, "② 乐观自旋", "持锁者正在别的 CPU 上跑", "不睡，盯着 owner 等它放", "排 OSQ 队，每次只让一个人盯锁字"),
    (RED, "③ 慢路径", "持锁者睡了，或自己该让出 CPU", "进 wait_list，设状态，schedule()", "解锁者看到 WAITERS 才去叫人"),
]
f.text(150, 190, "走哪条", 14, SOFT, "middle", bold=True)
f.text(400, 190, "什么时候", 14, SOFT, "middle", bold=True)
f.text(690, 190, "做什么", 14, SOFT, "middle", bold=True)
f.text(1000, 190, "要点", 14, SOFT, "middle", bold=True)
for i, (c, name, when, what, note) in enumerate(rows):
    y = 204 + i * 72
    f.box(32, y, 236, 56, name, c, size=17, bold=True)
    f.box(280, y, 240, 56, when, GRAY, size=14)
    f.box(532, y, 316, 56, what, c, size=14)
    f.text(1010, y + 33, note, 14, anchor="middle")
    if i < 2:
        f.arrow(150, y + 56, 150, y + 72, GRAY)

f.rect(32, 428, 1136, 86, "#FFFFFF", GOLD, rx=10)
f.text(50, 456, "饿着的等待者怎么办：队首被叫醒却又没抢到，就置 HANDOFF。", 15)
f.text(50, 484, "持锁者解锁时看到它，不把 owner 清零，而是直接写成队首的指针并置 PICKUP，别人抢不走。", 15)
f.footer("只有 owner 指针等于自己的任务才能解锁；这是 mutex 和二值信号量最大的区别")
f.save(__file__, "ch21_owner")
