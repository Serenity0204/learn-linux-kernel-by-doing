import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "环形队列的两对屏障", "时间从上往下；一对里缺哪一半，另一半都白写")
f.text(300, 112, "生产者（CPU 0）", 17, PURPLE, "middle", bold=True)
f.text(900, 112, "消费者（CPU 1）", 17, PURPLE, "middle", bold=True)
for x in (300, 900):
    f.line([(x, 124), (x, 500)], LINE, 2)
f.box(150, 140, 300, 40, "写消息到槽位", GRAY)
f.box(150, 206, 300, 46, "smp_store_release(&head)", GREEN, mono=True)
f.box(750, 260, 300, 46, "smp_load_acquire(&head)", GREEN, mono=True)
f.box(750, 326, 300, 40, "读槽位里的消息", GRAY)
f.box(750, 392, 300, 46, "smp_store_release(&tail)", BLUE, mono=True)
f.box(150, 424, 300, 46, "READ_ONCE(tail) 发现有空位", BLUE)
f.box(150, 494, 300, 40, "覆盖这个槽位", GRAY)
f.arrow(452, 232, 746, 280, GREEN, "")
f.text(600, 232, "第一对：消息在 head 之前可见", 14, GREEN, "middle")
f.arrow(748, 418, 454, 446, BLUE, "")
f.text(600, 404, "第二对：读完才归还", 14, BLUE, "middle")
f.text(470, 478, "先读后写，靠控制依赖保序", 13, SOFT)
f.footer("release 把「之前的事」挡在前面，acquire 把「之后的事」挡在后面：成对才有顺序")
f.save(__file__, "ch05_ring")
