import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 640, "从 fd 到数据：指针一路指过去", "例子：进程打开 /d/a 两次，又 dup 一次；/d/b 是 a 的硬链接")

f.text(105, 106, "进程的 fd 表", 15, BLUE, "middle", bold=True)
for i, s in enumerate(["fd 3", "fd 4", "fd 5"]):
    f.box(50, 130 + 80 * i, 110, 46, s, BLUE, mono=True)

f.text(340, 106, "struct file", 15, BLUE, "middle", bold=True, mono=True)
f.box(250, 130, 180, 70, "f_pos = 4096", BLUE, "O_RDONLY", mono=True, size=14)
f.box(250, 280, 180, 70, "f_pos = 0", BLUE, "O_RDWR", mono=True, size=14)
f.arrow(160, 153, 248, 160, BLUE)
f.arrow(160, 233, 248, 185, BLUE)
f.text(204, 222, "dup", 13, BLUE, "middle", mono=True)
f.arrow(160, 313, 248, 315, BLUE)

f.text(585, 106, "struct dentry", 15, PURPLE, "middle", bold=True, mono=True)
f.box(510, 130, 150, 60, '"a"', PURPLE, "父目录 d", mono=True)
f.box(510, 280, 150, 60, '"b"', PURPLE, "父目录 d", mono=True)
f.arrow(430, 165, 508, 155, PURPLE)
f.arrow(430, 305, 508, 172, PURPLE)
f.text(585, 372, "（b 还没有人打开）", 13, SOFT, "middle")

f.text(830, 106, "struct inode", 15, GREEN, "middle", bold=True, mono=True)
f.box(750, 190, 160, 100, "ino 18", GREEN, "i_nlink = 2", mono=True)
f.arrow(660, 160, 748, 215, GREEN)
f.arrow(660, 310, 748, 265, GREEN)

f.text(1070, 106, "address_space", 15, PURPLE, "middle", bold=True, mono=True)
f.panel(990, 130, 160, 240, "", PURPLE)
for i, s in enumerate(["folio 0", "folio 1", "folio 4"]):
    f.box(1010, 152 + 64 * i, 120, 46, s, PURPLE, mono=True, size=14)
f.arrow(910, 240, 988, 240, PURPLE, "i_mapping", mono=True, size=12)
f.text(1070, 396, "按文件内偏移索引", 13, SOFT, "middle")

f.panel(250, 420, 660, 110, "", GOLD)
f.text(580, 450, "super_block：这一次挂载（块大小、根 dentry、super_operations）", 15, anchor="middle", bold=True)
f.text(580, 482, "每个 inode 的 i_sb、每个 dentry 的 d_sb 都指向它", 14, SOFT, "middle")
f.text(580, 510, "磁盘文件系统还在这里挂上自己的信息：s_fs_info", 14, SOFT, "middle")
f.arrow(830, 290, 830, 418, GOLD, "i_sb", mono=True)

f.footer("偏移在 file 里，权限和大小在 inode 里，名字在 dentry 里，缓存的数据挂在 inode 上")
f.save(__file__, "ch27_objects")
