import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 600, "图书馆里的四种卡片", "VFS 的四个对象各记一件事：馆、书、书名、这一次借阅")

# reader
f.person(90, 210, BLUE, 1.3)
f.text(90, 305, "读者 = 进程", 15, anchor="middle", bold=True)
f.text(90, 327, "手里的号码牌 = fd", 13, SOFT, "middle")

def card(x, y, title, name, lines, color):
    f.rect(x, y, 228, 158, PALE[color], color, rx=10, shadow=True)
    f.text(x + 114, y + 30, title, 16, anchor="middle", bold=True)
    f.text(x + 114, y + 52, name, 14, color, "middle", mono=True, bold=True)
    for i, s in enumerate(lines):
        f.text(x + 114, y + 82 + 23 * i, s, 13, anchor="middle", fit=214)

card(190, 130, "借阅单", "struct file", ["这次读到第几页", "只读还是可写", "每借一次开一张"], BLUE)
card(470, 130, "书名索引卡", "struct dentry", ["名字 → 哪本书", "上一级书架是谁", "放在手边的抽屉里备查"], PURPLE)
card(750, 130, "书的档案卡", "struct inode", ["多大、谁的、权限", "内容放在哪些架位", "上面没有书名"], GREEN)
for x1, x2 in ((160, 188), (420, 468), (700, 748)):
    f.arrow(x1, 208, x2, 208, INK)

card(750, 340, "分馆总登记簿", "struct super_block", ["用的是哪套编目规则", "架位多大、总共多少", "一次挂载一本"], GOLD)
f.arrow(864, 290, 864, 338, GOLD, "属于")

# shelves and cart
f.panel(190, 340, 508, 158, "手推车 = 页缓存", PURPLE)
f.cells(214, 390, 76, 44, ["页 0", "页 1", "", "页 3", "", ""], PURPLE, mono=False)
f.text(444, 468, "读过、写过的页先放在车上，下次不用再跑书库", 13, SOFT, "middle")
f.arrow(750, 260, 702, 360, GREEN)
f.text(716, 316, "内容", 13, GREEN, "end")
f.panel(1010, 340, 158, 158, "书库 = 磁盘", ORANGE)
for i in range(3):
    f.rect(1030, 388 + 32 * i, 118, 24, PALE[ORANGE], ORANGE, rx=4)
f.arrow(980, 260, 1060, 338, ORANGE, "架位号")

f.footer("名字和内容分开记：一本书可以有两张书名卡（硬链接），同一本书可以同时被借阅单指向多次")
f.save(__file__, "ch27_library")
