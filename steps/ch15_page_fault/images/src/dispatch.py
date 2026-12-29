import _common  # noqa: F401
from draw import *

f = Fig(1200, 650, "handle_pte_fault：看页表项和访问方式分派",
        "行是页表项现在的样子，列是这次访问；格子里是接手的函数")
X = [32, 372, 640, 908]
W = [340, 268, 268, 260]
for i, s in enumerate(["页表项的状态", "匿名 VMA", "文件 VMA（有 vm_ops）", "说明"]):
    f.box(X[i], 92, W[i] - 6, 40, s, GRAY, size=15, bold=True)
rows = [
    ("空（pte_none），读", ("do_anonymous_page", "映射零页", GREEN), ("do_read_fault", "页缓存 + fault-around", GREEN), ("第一次碰到", "")),
    ("空，写私有映射", ("do_anonymous_page", "分新页、清零", GREEN), ("do_cow_fault", "复制出匿名页", GOLD), ("文件不会被改", "")),
    ("空，写共享映射", ("走右列", "背后是 shmem 文件", GRAY), ("do_shared_fault", "page_mkwrite，标脏", GREEN), ("写的就是页缓存", "")),
    ("非空，但 present 位为 0", ("do_swap_page", "从交换区读回", RED), ("do_swap_page", "迁移中等特殊项", GRAY), ("第 16 章讲换出", "")),
    ("在，但只读，这次写", ("do_wp_page", "复用或复制", GOLD), ("do_wp_page", "私有复制，共享放开", GOLD), ("COW 在这里", "")),
    ("在，权限也够", ("只更新位", "access / dirty", GRAY), ("只更新位", "access / dirty", GRAY), ("别的线程刚填好等", "")),
]
for r, (state, a, b, note) in enumerate(rows):
    y = 140 + r * 68
    f.box(X[0], y, W[0] - 6, 60, state, BLUE, size=15)
    for i, (fn, sub, c) in ((1, a), (2, b)):
        f.box(X[i], y, W[i] - 6, 60, fn, c, sub=sub, size=14, mono=fn.startswith("do_"))
    f.text(X[3] + 14, y + 36, note[0], 14, SOFT)
f.footer("先问“页表项是什么样”，再问“是读是写”，最后才轮到 VMA 是匿名还是文件")
f.save(__file__, "ch15_dispatch")
