import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "一页内存的地址簿：node → zone → pageblock → page",
        "实测：512 MiB 的 QEMU 虚拟机。每往下一层，就把上一层放大一格")


def zoom(x1, x2, y1, a, b, y2, color):
    f.line([(x1, y1), (a, y2)], color, 1.4, dash="5 4")
    f.line([(x2, y1), (b, y2)], color, 1.4, dash="5 4")


def tag(y, name, what):
    f.text(40, y, name, 17, PURPLE, bold=True)
    f.text(40, y + 22, what, 13, SOFT)


tag(122, "node 0", "一组离 CPU 一样近的内存")
f.box(250, 100, 910, 48, "pg_data_t：PFN 0x40000 ~ 0x5ffff（131072 页 = 512 MiB）", PURPLE)
zoom(250, 1160, 148, 250, 1160, 192, PURPLE)
tag(214, "zone", "按硬件的地址限制分段")
f.box(250, 192, 610, 48, "DMA：这台机器的全部内存", ORANGE)
for i, n in enumerate(("DMA32：空", "Normal：空", "Movable：空")):
    f.rect(868 + i * 98, 192, 92, 48, WHITE, GRAY, rx=6, dash="5 4")
    f.text(914 + i * 98, 221, n, 12, SOFT, "middle")
zoom(330, 392, 240, 250, 1160, 292, ORANGE)
tag(314, "pageblock", "1024 页 = 4 MiB，贴类型标签")
for i, (name, c) in enumerate((("Movable", BLUE), ("Movable", BLUE), ("Unmovable", RED), ("Movable", BLUE),
                               ("Reclaimable", GOLD), ("Movable", BLUE), ("…", GRAY))):
    f.box(250 + i * 130, 292, 124, 48, name, c, size=14)
zoom(510, 634, 340, 250, 1160, 392, RED)
tag(414, "page", "4 KiB 的页帧，编号叫 PFN")
for i in range(14):
    used = i in (0, 1, 2, 3, 8)
    c = PURPLE if used else GREEN
    f.rect(250 + i * 65, 392, 60, 48, PALE[c], c, rx=4)
    f.text(280 + i * 65, 421, "…" if i == 13 else str(i), 13, INK, "middle", mono=True)
f.arrow(280, 484, 280, 444, GOLD)
f.panel(250, 484, 910, 56, "", GOLD)
f.text(705, 517, "每个页帧配一个 64 字节的 struct page，记录它的状态：64 / 4096 ≈ 1.6% 的内存花在记账上", 15, INK, "middle")
f.footer("page_zone(page)、page_to_nid(page)、page_to_pfn(page)：从一页反查它在这张地图上的位置")
f.save(__file__, "ch12_map")
