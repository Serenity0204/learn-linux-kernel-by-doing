import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 620, "open() 负责接线，之后每次 read() 直达你的函数", "以 cdev 为例：从 /dev 里的节点走到驱动，一共经过四个结构体")


def struct(x, y, w, name, rows, color):
    """A structure drawn as a card: a title bar and one field per row. Returns the row centres."""
    f.rect(x, y, w, 36 + 30 * len(rows), WHITE, color, rx=8, shadow=True)
    f.rect(x, y, w, 34, PALE[color], color, rx=8)
    f.text(x + w / 2, y + 23, name, 14, INK, "middle", bold=True, mono=True, fit=w - 8)
    mids = []
    for i, s in enumerate(rows):
        f.text(x + 14, y + 56 + 30 * i, s, 13, INK, mono=True, fit=w - 20)
        mids.append(y + 51 + 30 * i)
    return mids


def step(x, y, n, color=PURPLE):
    f.circle(x, y, 13, color, label=str(n), size=13)


# the node in /dev
f.rect(40, 148, 212, 148, WHITE, BLUE, rx=8, shadow=True)
f.raw(f'<path d="M222 148 L252 178 L222 178 z" fill="{PALE[BLUE]}" stroke="{BLUE}" stroke-width="1.8"/>')
f.text(56, 176, "/dev/xxx", 15, BLUE, bold=True, mono=True)
f.text(56, 208, "类型: c（字符设备）", 13)
f.text(56, 236, "设备号: 主 : 次", 13)
f.text(56, 264, "没有任何数据内容", 13, SOFT)
f.text(146, 320, "磁盘或 devtmpfs 上的节点", 13, SOFT, "middle")

a = struct(330, 148, 230, "struct inode", ["i_rdev  设备号", "i_fop = def_chr_fops", "i_cdev  （缓存）"], PURPLE)
b = struct(664, 148, 190, "cdev_map", ["设备号 → cdev", "由 cdev_add() 登记"], GRAY)
c = struct(952, 148, 206, "struct cdev", ["ops", "owner"], PURPLE)

f.arrow(252, 222, 326, 222, BLUE)
step(289, 200, 1, BLUE)
f.arrow(560, a[0], 660, a[0], PURPLE)
step(610, a[0] - 22, 2)
f.arrow(854, b[0], 948, b[0], PURPLE)
step(901, b[0] - 22, 3)

d = struct(330, 374, 230, "struct file", ["f_op", "f_pos", "private_data"], PURPLE)
e = struct(952, 374, 206, "file_operations", [".open", ".read", ".write"], GREEN)

f.arrow(1055, 244, 1055, 370, PURPLE)
f.text(1068, 314, "ops", 13, PURPLE, mono=True)
# replace_fops: f_op now points at the driver's table
f.line([(560, d[0]), (760, d[0]), (760, e[0]), (948, e[0])], GREEN, 3, head=True)
step(760, 354, 4, GREEN)
f.text(782, 350, "replace_fops()", 13, GREEN, mono=True)
f.text(782, 372, "f_op 换成驱动的表", 13, GREEN)

# user process
f.rect(40, 392, 212, 100, PALE[BLUE], BLUE)
f.text(146, 420, "用户程序", 14, INK, "middle", bold=True)
f.text(146, 448, "fd = 3", 14, INK, "middle", mono=True)
f.text(146, 476, "read(fd, buf, n)", 13, BLUE, "middle", mono=True)
f.arrow(252, 440, 326, 440, BLUE)
f.text(290, 430, "fd", 13, BLUE, "middle", mono=True)

f.footer("①②③④ 只在 open() 时走一遍；以后 read() 只做：fd → file → f_op->read")
f.save(__file__, "ch07_open_path")
