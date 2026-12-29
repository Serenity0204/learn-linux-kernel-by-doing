import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "一张书桌：内存不够时，哪本书先收走",
        "桌面是物理内存；收书的人是回收代码；书有两种来路，收法不同")

# the desk
f.rect(60, 130, 700, 300, "#F6E7C8", ORANGE, rx=14, sw=2.5)
f.text(80, 158, "书桌（物理内存）", 16, ORANGE, bold=True)


def book(x, y, color, name, note):
    f.rect(x, y, 120, 86, PALE[color], color, rx=6, sw=2)
    f.line([(x + 12, y + 2), (x + 12, y + 84)], color, 3)
    f.text(x + 66, y + 38, name, 14, anchor="middle", bold=True)
    f.text(x + 66, y + 62, note, 12, SOFT, "middle")


f.text(80, 190, "常翻的（活跃链表）", 14, GREEN, bold=True)
book(80, 200, BLUE, "自己的笔记", "匿名页")
book(216, 200, GRAY, "借来的书", "文件页")
f.text(80, 320, "很久没翻的（不活跃链表）：先从这里收", 14, RED, bold=True)
book(80, 330, GRAY, "借来的书", "没改过：干净页")
book(216, 330, GRAY, "批注过的书", "脏页")
book(352, 330, BLUE, "旧草稿", "匿名页")

f.person(560, 232, PURPLE, 1.3)
f.text(560, 318, "图书管理员 kswapd", 14, PURPLE, "middle", bold=True)
f.text(560, 340, "桌面快满了就来收", 13, SOFT, "middle")
f.person(690, 232, BLUE, 1.1)
f.text(690, 318, "读者自己", 14, BLUE, "middle", bold=True)
f.text(690, 340, "没空位就自己收", 13, SOFT, "middle")

f.box(850, 130, 300, 92, "书架（磁盘上的文件）", GRAY, "原件在架上，随时能再借")
f.box(850, 338, 300, 92, "抽屉（swap）", RED, "笔记没有原件，只能收进抽屉")

f.line([(140, 418), (140, 462), (820, 462), (820, 200), (846, 200)], GREEN, 2.4, head=True)
f.text(480, 484, "干净的借来的书：直接拿走，不用做任何事", 14, GREEN, "middle")
f.line([(412, 418), (412, 444), (780, 444), (780, 384), (846, 384)], RED, 2.4, head=True)
f.text(1000, 468, "写进抽屉要花时间", 13, RED, "middle")
f.text(1000, 270, "批注过的书：先抄回原件", 13, GOLD, "middle")
f.text(1000, 290, "（回写），之后才能拿走", 13, GOLD, "middle")

f.footer("收走哪本，看两件事：多久没翻了（LRU），收走要花多少代价（文件页还是匿名页）")
f.save(__file__, "ch16_desk")
