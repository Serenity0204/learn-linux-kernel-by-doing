import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 560, "空闲链表就藏在空闲对象里：一个 slab 的内部",
        "一页 4096 字节切成 192 字节的对象，放得下 21 个（图中画 8 个）；对象 1、4、6 空闲")

# the header: struct slab, lives in the struct page array
f.panel(32, 92, 330, 196, "struct slab（就是这页的 struct page）", GOLD)
for i, (k, v) in enumerate((("slab_cache", "→ kmalloc-192"), ("freelist", "→ 对象 4"),
                            ("inuse", "18"), ("objects", "21"), ("slab_list", "挂在 partial 链表上"))):
    f.text(52, 148 + i * 30, k, 15, INK, mono=True)
    f.text(172, 148 + i * 30, v, 15, INK)

x0, w, y = 52, 138, 330
free = {1: "NULL", 4: "→ 6", 6: "→ 1"}
for i in range(8):
    x = x0 + i * w
    color = GREEN if i in free else PURPLE
    f.rect(x, y, w - 4, 76, PALE[color], color, rx=5)
    f.text(x + (w - 4) / 2, y - 8, f"对象 {i}", 14, color, "middle", bold=True)
    if i in free:
        f.rect(x + 8, y + 10, w - 20, 28, WHITE, GREEN, rx=4, sw=1.4)
        f.text(x + (w - 4) / 2, y + 30, "next " + free[i], 14, INK, "middle", mono=True)
        f.text(x + (w - 4) / 2, y + 62, "空闲", 13, GREEN, "middle")
    else:
        f.text(x + (w - 4) / 2, y + 44, "使用中", 14, INK, "middle")


def jump(a, b, lift, color=GREEN):
    xa, xb = x0 + a * w + 67, x0 + b * w + 67
    f.line([(xa, y + 76), (xa, y + 76 + lift), (xb, y + 76 + lift), (xb, y + 77)], color, head=True)


jump(4, 6, 22)
jump(6, 1, 44)
# from the header to the first free object
f.line([(362, 208), (x0 + 4 * w + 40, 208), (x0 + 4 * w + 40, 304)], GOLD, head=True)

f.panel(600, 96, 290, 70, "", GREEN)
f.text(745, 126, "分配：拿 freelist 指的那个，", 14, INK, "middle")
f.text(745, 150, "再把 freelist 改成它的 next", 14, INK, "middle")
f.panel(906, 96, 262, 70, "", RED)
f.text(1037, 126, "越界写进邻居的 next，", 14, INK, "middle")
f.text(1037, 150, "链表就坏了", 14, RED, "middle")
f.footer("记账几乎不花额外内存：对象空闲时内容本来就没用，正好放“下一个空闲对象是谁”")
f.save(__file__, "ch13_slab")
