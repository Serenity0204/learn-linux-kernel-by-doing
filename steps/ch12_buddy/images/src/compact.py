import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "迁移类型和内存规整：能搬的页才收得拢",
        "每个大框是一个 pageblock（示意：8 页；我们的虚拟机里是 1024 页）")
KIND = {"M": (BLUE, "用"), "U": (RED, "核"), ".": (GREEN, "")}


def blocks(y, patterns, names):
    for b, (pat, name) in enumerate(zip(patterns, names)):
        x = 190 + b * 330
        f.rect(x - 8, y - 8, 8 * 36 + 16, 56, WHITE, GRAY, rx=8, shadow=True)
        for i, k in enumerate(pat):
            c, s = KIND[k]
            f.rect(x + i * 36 + 2, y, 32, 40, PALE[c], c, rx=4)
            if s:
                f.text(x + i * 36 + 18, y + 26, s, 13, INK, "middle")
        f.text(x + 144, y + 68, name, 13, SOFT, "middle")


names = ("MOVABLE 块", "MOVABLE 块", "UNMOVABLE 块")
f.text(40, 134, "规整之前", 16, bold=True)
blocks(112, ("M.M.M.M.", "M.M.M.M.", "U.U.U.U."), names)
f.text(40, 156, "空闲 12 页", 13, RED)
f.text(40, 176, "最大连续 1 页", 13, RED)

f.text(40, 250, "规整进行", 16, bold=True)
for i in range(4):
    x = 538 + 36 * (2 * i + 1)
    f.line([(208 + i * 72, 196), (208 + i * 72, 232), (x, 262), (x, 298)], BLUE, 1.6, head=True)
f.text(850, 246, "迁移扫描器从低地址找能搬的页，", 14, BLUE)
f.text(850, 270, "空闲扫描器从高地址找落脚点", 14, GREEN)

f.text(40, 334, "规整之后", 16, bold=True)
blocks(312, ("........", "MMMMMMMM", "U.U.U.U."), names)
f.text(40, 414, "得到一个连续 8 页的块", 13, GREEN)

f.panel(190, 420, 470, 100, "用户页（蓝）能搬", BLUE)
f.text(425, 478, "进程只用虚拟地址：改页表项，指向新页即可", 14, INK, "middle")
f.text(425, 502, "页的内容和虚拟地址都不变", 13, SOFT, "middle")
f.panel(690, 420, 478, 100, "内核页（红）搬不动", RED)
f.text(929, 478, "指针直接指向线性映射地址，它和物理地址绑定", 14, INK, "middle")
f.text(929, 502, "内核不知道谁存了这个指针", 13, SOFT, "middle")
f.footer("所以内核按“能不能搬”给 pageblock 分类：不让搬不动的页散落到每一个角落")
f.save(__file__, "ch12_compact")
