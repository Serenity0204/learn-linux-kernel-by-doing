"""The rcu_node tree."""
import _common  # noqa: F401
from draw import *

f = Fig(1200, 540, "静止状态沿树往上报：64 个 CPU 只要 4 个叶子加 1 个根", "每个节点的 qsmask 里，一位代表一个还没报到的孩子（kernel/rcu/tree.h，每个叶子默认管 16 个 CPU）")

f.box(480, 96, 240, 62, "根 rcu_node", PURPLE, "qsmask = 0b0110", size=16, bold=True)
leaves = (("CPU 0–15", "已全部报到", GREEN), ("CPU 16–31", "还差 CPU 17", ORANGE),
          ("CPU 32–47", "还差 2 个", ORANGE), ("CPU 48–63", "已全部报到", GREEN))
for i, (name, state, c) in enumerate(leaves):
    x = 60 + i * 285
    f.box(x, 226, 225, 62, "叶子 " + name, c, state, size=15)
    f.arrow(x + 112, 226, 510 + i * 60, 160, c, dash="6 4" if c == ORANGE else None)
    colors = [GREEN] * 8
    if i == 1:
        colors[1] = ORANGE
    if i == 2:
        colors[2] = colors[5] = ORANGE
    for j in range(8):
        f.rect(x + 4 + j * 27.5, 328, 24, 30, PALE[colors[j]], colors[j], rx=4, sw=1.4)
    f.text(x + 112, 380, "各 CPU 的 rcu_data（画 8 个示意）", 12, SOFT, "middle")
    f.arrow(x + 112, 326, x + 112, 292, c)

f.text(32, 420, "一个 CPU 经过静止状态 → 清掉叶子里自己的位。叶子清零 → 清根里那一位。根清零 → 这个宽限期结束。", 15)
f.text(32, 446, "好处：64 个 CPU 不用都去抢同一把锁，每个叶子最多 16 个在争。", 15)
f.footer("宽限期的开始和结束由内核线程 rcu_preempt 管；回调挂在每个 CPU 自己的链表上，到期后分批执行")
f.save(__file__, "ch21_tree")
