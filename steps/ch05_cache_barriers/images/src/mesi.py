import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "同一行在两个 CPU 上的状态变化", "变量 x 起初只在内存里；M 已修改、E 独占且干净、S 共享、I 无效")
col = {"M": RED, "E": GOLD, "S": GREEN, "I": GRAY}
steps = [("开始", "I", "I", "内存 x=0"), ("CPU0 读 x", "E", "I", "只有我有：E"),
         ("CPU1 读 x", "S", "S", "两份只读：S"), ("CPU0 写 x=1", "M", "I", "先作废对方"),
         ("CPU1 读 x", "S", "S", "M 方交出数据"), ("CPU1 写 x=2", "I", "M", "轮到对方失效")]
for name, y in (("CPU 0 缓存", 200), ("CPU 1 缓存", 330)):
    f.text(40, y + 32, name, 15, INK, bold=True)
for i, (op, a, b, note) in enumerate(steps):
    x = 190 + i * 164
    f.text(x + 72, 128, op, 14, INK, "middle", bold=True)
    f.line([(x + 72, 140), (x + 72, 190)], LINE, 1.5, dash="4 4")
    for s, y in ((a, 200), (b, 330)):
        f.box(x + 30, y, 84, 54, s, col[s], size=20, bold=True)
    f.text(x + 72, 424, note, 13, SOFT, "middle", fit=160)
    if i:
        f.arrow(x - 40, 162, x + 18, 162, INK)
msgs = [(3, "作废", 256, 328), (4, "数据", 328, 256), (5, "作废", 328, 256)]
for i, label, y0, y1 in msgs:
    x = 190 + i * 164 + 72
    f.arrow(x, y0 + 2, x, y1 - 2, RED, label, dash="6 4")
f.text(40, 470, "读命中（M、E、S）和独占时写（M、E）不用发消息；其余情况都要在核间通信，通常几十纳秒以上", 14, SOFT)
f.footer("写之前必须独占整行：两个核轮流写同一行，行就在两边来回搬（颠簸）")
f.save(__file__, "ch05_mesi")
