import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 600, "kmem_cache_alloc()：一层层往下走，越往下越贵",
        "CONFIG_SLUB_CPU_PARTIAL 打开时的顺序；绝大多数分配停在第一级台阶")

steps = [
    (GREEN, "1  本 CPU 的 freelist", "取链表头，改指针", "一次本地 cmpxchg，不加锁，不关中断"),
    (GREEN, "2  本 CPU 的 slab、partial", "换一条链表接着拿", "只加本 CPU 的 local_lock"),
    (GOLD, "3  本 node 的 partial", "从公用链表领一个 slab", "要抢 list_lock（所有 CPU 共用）"),
    (RED, "4  向伙伴系统要新页", "alloc_pages + 切对象 + ctor", "可能回收、规整、睡眠（看 GFP）"),
]
for i, (c, title, what, cost) in enumerate(steps):
    x, y = 40 + i * 230, 100 + i * 92
    f.rect(x, y, 430, 80, PALE[c], c, rx=10)
    f.text(x + 16, y + 26, title, 16, INK, bold=True)
    f.text(x + 16, y + 49, what, 14, INK)
    f.text(x + 16, y + 70, cost, 14, c if c != GOLD else INK)
    if i < 3:
        f.line([(x + 30, y + 80), (x + 30, y + 132), (x + 228, y + 132)], GRAY, head=True)
        f.text(x + 40, y + 122, "这级空了", 13, GRAY)
f.person(610, 118, BLUE, 0.8)
f.text(638, 126, "调用者从这里进来", 14, BLUE)
f.arrow(590, 126, 474, 126, BLUE)
f.footer("快路径只碰本 CPU 的数据；锁和伙伴系统只在“手边没货”时才出场")
f.save(__file__, "ch13_paths")
