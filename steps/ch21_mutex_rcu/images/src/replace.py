"""Copy and replace on a list."""
import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "改一个链表节点：复制、改副本、换上、等人走、释放", "读者任何时刻沿 next 走，看到的都是一个完整的节点：要么旧的 B，要么新的 B′")


def node(x, y, name, val, c):
    f.rect(x, y, 120, 50, PALE[c], c, rx=6)
    f.text(x + 60, y + 22, name, 15, anchor="middle", bold=True)
    f.text(x + 60, y + 42, val, 13, anchor="middle", mono=True)


def stage(y, title, sub):
    f.text(32, y + 30, title, 16, bold=True)
    f.text(32, y + 56, sub, 13, SOFT)


stage(92, "① 复制并改副本", "B′ 还没人看得到")
stage(232, "② list_replace_rcu", "一次写指针换上")
stage(388, "③ 过了宽限期", "没人拿着 B 了")

# stage 1
for x, n, v, c in ((330, "A", "val=1", BLUE), (560, "B", "val=2", BLUE), (790, "C", "val=3", BLUE)):
    node(x, 100, n, v, c)
f.arrow(450, 125, 556, 125, INK)
f.arrow(680, 125, 786, 125, INK)
node(560, 162, "B′", "val=20", GREEN)
f.arrow(680, 187, 800, 154, GREEN, dash="6 4")

# stage 2
node(330, 240, "A", "val=1", BLUE)
node(560, 240, "B", "val=2", GOLD)
node(790, 240, "C", "val=3", BLUE)
node(560, 310, "B′", "val=20", GREEN)
f.line([(390, 290), (390, 335), (556, 335)], GREEN, head=True)
f.arrow(680, 265, 786, 265, GOLD, dash="6 4")
f.line([(680, 335), (850, 335), (850, 294)], GREEN, head=True)
f.text(940, 262, "B 的 next 不动：", 14)
f.text(940, 286, "正停在 B 上的读者", 14)
f.text(940, 310, "还能走到 C", 14)

# stage 3
node(330, 396, "A", "val=1", BLUE)
node(560, 396, "B′", "val=20", GREEN)
node(790, 396, "C", "val=3", BLUE)
f.arrow(450, 421, 556, 421, INK)
f.arrow(680, 421, 786, 421, INK)
node(560, 458, "B", "kfree", RED)
f.text(696, 488, "现在释放才安全", 14, RED)

f.footer("写者之间仍然要用自己的锁（mutex 或自旋锁）排队；RCU 只管读者和回收")
f.save(__file__, "ch21_replace")
