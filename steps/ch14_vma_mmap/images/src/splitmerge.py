import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "一个 VMA 只有一套属性：属性一变就得切开，变回来又合上",
        "vmademo split 的真实过程：从 0x10000000 起的 4 页匿名内存，一格一页")
X, W = 330, 120
rows = [("mmap(4 页, rw-)", ["rw", "rw", "rw", "rw"], [(0, 4)], "1 个 VMA"),
        ("mprotect(第 1 页, r--)", ["rw", "r-", "rw", "rw"], [(0, 1), (1, 2), (2, 4)], "3 个 VMA：切开"),
        ("mprotect(第 1 页, rw-)", ["rw", "rw", "rw", "rw"], [(0, 4)], "1 个 VMA：合并"),
        ("munmap(第 2 页)", ["rw", "rw", "", "rw"], [(0, 2), (3, 4)], "2 个 VMA：挖洞")]
for i in range(4):
    f.text(X + i * W + W / 2, 108, f"第 {i} 页", 14, SOFT, "middle")
for r, (op, cells, vmas, note) in enumerate(rows):
    y = 124 + r * 104
    f.text(40, y + 30, op, 15, mono=False, bold=True)
    for i, v in enumerate(cells):
        x = X + i * W
        if v:
            c = GREEN if v == "rw" else GOLD
            f.rect(x + 3, y, W - 6, 46, PALE[c], c, rx=4)
            f.text(x + W / 2, y + 29, v + "-", 15, anchor="middle", mono=True)
        else:
            f.rect(x + 3, y, W - 6, 46, WHITE, RED, rx=4, dash="4 3")
            f.text(x + W / 2, y + 29, "没映射", 14, RED, "middle")
    for a, b in vmas:
        x1, x2 = X + a * W + 8, X + b * W - 8
        f.line([(x1, y + 54), (x1, y + 64), (x2, y + 64), (x2, y + 54)], PURPLE, 2.4)
    f.text(X + 4 * W + 40, y + 30, note, 15, PURPLE)
f.footer("相邻、标志相同、来源接得上，内核就合并；VMA 的个数有上限（vm.max_map_count）")
f.save(__file__, "ch14_splitmerge")
