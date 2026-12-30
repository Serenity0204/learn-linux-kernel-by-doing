import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 600, "fifo0：一个节点、一张表、几个函数、一块内存",
        "echo 写进去的字节留在内核里，之后由 cat 读走。标号是在第几步做出来的")

# user space
f.panel(32, 100, 250, 390, "用户程序", BLUE)
f.box(60, 160, 194, 54, "echo hi > …", BLUE, mono=True)
f.box(60, 300, 194, 54, "cat /dev/fifo0", BLUE, mono=True)
f.box(60, 410, 194, 54, "cat …/fifo0/len", BLUE, mono=True)

# the node and the table
f.panel(350, 100, 260, 390, "fifo_fops：函数表", PURPLE)
f.box(376, 150, 208, 40, ".open  .release  ①", PURPLE, mono=True, size=14)
f.box(376, 200, 208, 40, ".write  ②", PURPLE, mono=True, size=14)
f.box(376, 300, 208, 40, ".read  ②", PURPLE, mono=True, size=14)
f.box(376, 350, 208, 40, ".unlocked_ioctl  ⑤", PURPLE, mono=True, size=14)
f.box(376, 414, 208, 48, "len_show()  ⑥", PURPLE, sub="走 sysfs，不走这张表", mono=True, size=14)

f.arrow(254, 190, 376, 218, BLUE)
f.text(316, 182, "write", 13, BLUE, "middle", mono=True)
f.arrow(254, 327, 376, 320, BLUE)
f.text(316, 310, "read", 13, BLUE, "middle", mono=True)
f.arrow(254, 437, 376, 437, BLUE)

# the data
f.panel(720, 100, 448, 390, "内核内存", GREEN)
f.text(944, 162, "fifo_lock  ④：改下面的东西之前先拿它", 14, GOLD, "middle", bold=True)
f.rect(744, 180, 400, 190, "#FFFFFF", GOLD, rx=10, sw=2, dash="7 5")
f.text(944, 214, "fifo  ③：64 字节的环形缓冲区", 15, INK, "middle", bold=True)
f.cells(776, 236, 42, 44, ["h", "i", "\\n", "", "", "", "", ""], GREEN, 16)
f.text(797, 302, "out = 0", 13, GREEN, "middle", mono=True)
f.text(923, 302, "in = 3", 13, GREEN, "middle", mono=True)
f.text(944, 346, "里面有 in − out = 3 个字节", 14, SOFT, "middle")
f.box(768, 414, 352, 48, "users：现在开着几个  ①", GRAY, size=14)

f.arrow(584, 220, 744, 240, PURPLE)
f.text(662, 212, "copy_from_user", 13, PURPLE, "middle", mono=True)
f.arrow(744, 320, 584, 320, PURPLE)
f.text(662, 346, "copy_to_user", 13, PURPLE, "middle", mono=True)

f.footer("数据属于驱动，不属于任何一次打开：echo 退出以后，那 3 个字节还在")
f.save(__file__, "ch07_lab1_parts")
