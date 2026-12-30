import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "两边都读到 0：store buffer 里的写还没出门", "开始时 x = y = 0。每个 CPU 先写自己的变量，再读对方的")


def cpu(x, i, mine, other):
    f.panel(x, 96, 430, 270, f"CPU {i}", PURPLE)
    f.box(x + 30, 146, 370, 44, f"① {mine} = 1        ② r{i} = {other}", GRAY, mono=True, size=15)
    f.box(x + 30, 212, 180, 58, f"{mine} = 1", GOLD, "store buffer：排队中", 15, mono=True)
    f.box(x + 220, 212, 180, 58, f"{other} = 0", BLUE, "自己的缓存", 15, mono=True)
    f.arrow(x + 310, 272, x + 310, 312, BLUE)
    f.text(x + 300, 334, f"② 读到旧值 r{i} = 0", 15, RED, "middle")
    f.line([(x + 120, 272), (x + 120, 420)], GOLD, dash="6 4", head=True)
    f.text(x + 132, 402, "③ 之后才写进缓存", 13, SOFT)


cpu(40, 0, "x", "y")
cpu(730, 1, "y", "x")
f.box(40, 424, 1120, 56, "一致的内存系统：x = 0，y = 0（两个写都还没到）", ORANGE, size=15)
f.text(600, 516, "r0 = 0 且 r1 = 0：任何「四步按某种顺序交错」的解释都得不出这个结果", 15, RED, "middle", bold=True)
f.footer("x86 只有这一种重排（读越过先前的写），所以它也需要 smp_mb()；ARM64 允许更多")
f.save(__file__, "ch05_storebuf")
