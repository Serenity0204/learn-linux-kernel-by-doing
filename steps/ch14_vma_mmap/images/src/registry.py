import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "地籍处的登记簿和城外的工地",
        "地址空间先在账上批出去，房子（物理页）等到有人来住才盖")

# the office with its cards
f.panel(40, 100, 420, 380, "地籍处：mm_struct", PURPLE)
cards = [("0x0040 0000 起  自家的程序", "r-x　照图纸施工（文件）"),
         ("0x3c23 7000 起  仓库", "rw-　[heap]"),
         ("0xffff a6a3 9000 起  临时用地", "rw-　匿名"),
         ("0xffff cae5 e000 起  工棚", "rw-　[stack]")]
for i, (a, b) in enumerate(cards):
    y = 148 + i * 80
    f.rect(70, y, 360, 66, PALE[GOLD], GOLD, rx=6, shadow=True)
    f.text(86, y + 27, a, 15, bold=True, fit=340)
    f.text(86, y + 51, b, 13, SOFT, fit=340)

f.person(510, 270, BLUE)
f.text(510, 345, "进程", 14, BLUE, "middle", bold=True)
f.text(510, 366, "“给我 64 MB”", 13, INK, "middle")

# the building site
f.panel(580, 100, 580, 380, "工地：物理内存（页帧）", ORANGE)
built = {1, 2, 9, 17, 18, 19, 30}
for i in range(40):
    x = 610 + (i % 8) * 66
    y = 148 + (i // 8) * 56
    if i in built:
        f.rect(x, y, 56, 46, PALE[ORANGE], ORANGE, rx=4)
        f.raw(f'<path d="M{x+10} {y+22} L{x+28} {y+8} L{x+46} {y+22} V{y+38} H{x+10} Z" fill="{ORANGE}"/>')
    else:
        f.rect(x, y, 56, 46, WHITE, LINE, rx=4, dash="4 3")
f.text(870, 450, "实线有房子：这一页已经分到了页帧，页表里有记录", 13, ORANGE, "middle")
f.text(870, 470, "虚线是空地：账上批了，页表还是空的", 13, SOFT, "middle")

f.footer("登记一块地（mmap、brk）只写一张卡，很快；盖房要等第一次访问（缺页，第 15 章）")
f.save(__file__, "ch14_registry")
