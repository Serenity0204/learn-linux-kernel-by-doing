import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 620, "ARM64 沿帧记录往回走，叶子函数会漏掉一层", "帧记录是栈上的两个 8 字节：上一个帧记录的地址（旧 x29），返回地址（x30）")
f.text(300, 108, "内核栈（上面是高地址）", 15, SOFT, "middle")
rows = (
    (128, "ksys_write() 的帧记录", "返回到 __arm64_sys_write"),
    (214, "vfs_write() 的帧记录", "返回到 ksys_write"),
    (300, "hot_write() 的帧记录", "返回到 vfs_write"),
)
for i, (y, name, ret) in enumerate(rows):
    f.text(48, y + 27, name, 14, PURPLE, bold=True)
    f.cells(300, y, 190, 44, ["旧 x29", ret], PURPLE, 13, mono=False)
for y in (300, 214):
    f.line([(300, y + 22), (276, y + 22), (276, y - 46), (296, y - 46)], PURPLE, head=True)
f.box(48, 410, 430, 70, "record_checksum() 正在运行", ORANGE, "叶子函数：不调别人，没建自己的帧记录", 15)
f.box(560, 410, 130, 32, "pc", GRAY, mono=True)
f.box(560, 448, 130, 32, "x29", GRAY, mono=True)
f.box(560, 486, 130, 32, "x30 (lr)", GRAY, mono=True)
f.arrow(558, 426, 482, 426, GRAY)
# x29 still points at the record of the caller
f.line([(558, 464), (520, 464), (520, 372), (395, 372), (395, 348)], GREEN, head=True)
f.text(714, 506, "返回到 hot_write", 14, RED)
f.panel(780, 108, 388, 320, "perf 记下的调用链", GREEN)
chain = (("record_checksum", "来自 pc", GREEN), ("hot_write", "只在 x30 里：漏掉", RED),
         ("vfs_write", "来自第 1 个帧记录", GREEN), ("ksys_write", "来自第 2 个", GREEN), ("__arm64_sys_write", "来自第 3 个", GREEN))
for i, (name, why, c) in enumerate(chain):
    y = 156 + 52 * i
    f.box(800, y, 180, 38, name, c, mono=True, size=13)
    f.text(994, y + 24, why, 13, c if c == RED else SOFT)
f.footer("x29 指着最近的帧记录；叶子函数没有记录时，它指着的是调用者的，调用者的名字就丢了")
f.save(__file__, "ch25_frames")
