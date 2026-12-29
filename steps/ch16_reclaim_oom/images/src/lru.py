import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "经典 LRU：两级链表，给第二次机会",
        "匿名页和文件页各有一对链表；回收只从不活跃链表的尾部拿")


def lane(y, title, color, tag):
    f.rect(230, y, 760, 74, PALE[color], color, rx=10)
    f.text(40, y + 34, title, 16, color, bold=True)
    f.text(40, y + 56, tag, 13, SOFT)
    f.text(246, y + 43, "头（新）", 13, SOFT)
    f.text(974, y + 43, "尾（旧）", 13, SOFT, "end")
    f.cells(330, y + 18, 70, 38, ["P", "P", "P", "P", "…", "P", "P", "P"], color)


lane(130, "活跃 active", GREEN, "不会直接被回收")
lane(320, "不活跃 inactive", GOLD, "候选者")

f.arrow(314, 96, 314, 316, GRAY)
f.text(332, 112, "新读入、新分配的页先进不活跃链表", 14, GRAY)
f.arrow(560, 318, 560, 208, GREEN)
f.text(574, 242, "又被访问：晋升", 14, GREEN, bold=True)
f.text(574, 262, "read() 第二次 → folio_mark_accessed()", 13, SOFT)
f.arrow(940, 206, 940, 318, RED)
f.text(926, 280, "活跃太多：降级", 14, RED, "end", bold=True)
f.text(926, 300, "inactive_is_low() 时从尾部挪下来", 13, SOFT, "end")

f.box(1040, 322, 130, 70, "回收", RED, "释放页帧")
f.arrow(992, 357, 1036, 357, RED)
f.line([(905, 396), (905, 446), (380, 446), (380, 398)], GOLD, 2.4, head=True)
f.text(642, 470, "尾部发现页表访问位置 1：清掉位，记一个标记，回到头部再走一圈", 14, GOLD, "middle")
f.text(642, 492, "这就是第二次机会", 14, GOLD, "middle", bold=True)

f.footer("一次性读过的大文件只流过不活跃链表，冲不掉活跃链表里的常用页")
f.save(__file__, "ch16_lru")
