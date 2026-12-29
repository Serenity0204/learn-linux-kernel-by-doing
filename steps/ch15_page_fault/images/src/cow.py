import _common  # noqa: F401
from draw import *

f = Fig(1200, 650, "fork 之后：第一次写的人复制，剩下的人直接复用",
        "一页匿名内存的页表项和引用数，按时间从左到右")
cols = ["① fork 之前", "② fork 之后", "③ 父进程写", "④ 子进程写"]
X = [190 + i * 248 for i in range(4)]
for i, s in enumerate(cols):
    f.text(X[i] + 110, 112, s, 16, anchor="middle", bold=True)
f.text(40, 178, "父进程 PTE", 15, BLUE, bold=True)
f.text(40, 278, "子进程 PTE", 15, BLUE, bold=True)
f.text(40, 400, "页帧 A", 15, PURPLE, bold=True)
f.text(40, 488, "页帧 B", 15, PURPLE, bold=True)
parent = [("→ A　可写", GREEN), ("→ A　只读", GOLD), ("→ B　可写", GREEN), ("→ B　可写", GREEN)]
child = [("还没有子进程", GRAY), ("→ A　只读", GOLD), ("→ A　只读", GOLD), ("→ A　可写", GREEN)]
a = [("内容 a　引用 1", "独占", GREEN), ("内容 a　引用 2", "不独占", GOLD), ("内容 a　引用 1", "只剩子进程", GOLD), ("内容 c　引用 1", "复用：不复制", GREEN)]
b = [None, None, ("内容 b　引用 1", "新分配并复制", RED), ("内容 b　引用 1", "父进程独占", GREEN)]
for i in range(4):
    x = X[i]
    f.box(x, 150, 220, 46, parent[i][0], parent[i][1])
    f.box(x, 250, 220, 46, child[i][0], child[i][1])
    f.box(x, 364, 220, 66, a[i][0], a[i][2], sub=a[i][1])
    if b[i]:
        f.box(x, 452, 220, 66, b[i][0], b[i][2], sub=b[i][1])
    else:
        f.rect(x, 452, 220, 66, WHITE, LINE, dash="5 5")
f.footer("复制只发生在 ③；④ 时 A 的引用数又回到 1，内核把它直接改回可写")
f.save(__file__, "ch15_cow")
