import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 660, "ext4 在磁盘上长什么样", "块大小 4 KiB 时的示意；宽度不按比例")

f.text(32, 112, "整个分区切成块组（每组 32768 块 = 128 MiB）", 15, bold=True)
for i, (s, c) in enumerate([("块组 0", PURPLE), ("块组 1", GRAY), ("块组 2", GRAY), ("……", GRAY)]):
    f.box(32 + 180 * i, 126, 172, 40, s, c)

f.text(48, 208, "块组 0 里面", 15, bold=True)
x = 32
for s, w, c in [("超级块", 110, GOLD), ("组描述符表", 130, GOLD), ("块位图", 100, GRAY), ("inode 位图", 120, GRAY),
                ("inode 表（一格 256 字节）", 300, GREEN), ("数据块", 376, ORANGE)]:
    f.box(x, 222, w - 4, 56, s, c, size=14)
    x += w
f.line([(32, 166), (32, 220)], GRAY, dash="4 4")
f.line([(204, 166), (1164, 220)], GRAY, dash="4 4")
f.text(1164, 300, "开启 flex_bg 时，几个组的位图和 inode 表会集中放在第一个组", 13, SOFT, "end")

f.panel(32, 330, 300, 216, "inode 里的 60 字节 i_block", GREEN)
f.cells(52, 382, 130, 34, [("magic f30a", GREEN)], GREEN, 13)
f.cells(182, 382, 130, 34, [("depth 1", GREEN)], GREEN, 13)
for i, s in enumerate(["逻辑 0 起 → 块 9277", "逻辑 678 起 → 块 …"]):
    f.box(52, 430 + 40 * i, 260, 34, s, GREEN, size=13)
f.text(182, 530, "内部节点：下一层在哪个块", 13, SOFT, "middle")

f.panel(440, 330, 300, 216, "叶子块", GREEN)
for i, s in enumerate(["逻辑 0，长 1 → 盘上 9272", "逻辑 2，长 1 → 盘上 9273", "逻辑 4，长 1 → 盘上 …", "……最多 340 项"]):
    f.box(460, 376 + 40 * i, 260, 34, s, GREEN, size=13)
f.arrow(314, 447, 438, 400, GREEN)

f.panel(848, 330, 320, 216, "数据块", ORANGE)
for i, (s, c) in enumerate([("文件块 0 的内容", ORANGE), ("文件块 1：空洞，盘上没有", GRAY), ("文件块 2 的内容", ORANGE), ("文件块 3：空洞", GRAY)]):
    f.box(868, 376 + 40 * i, 280, 34, s, c, size=13)
f.arrow(722, 393, 866, 393, ORANGE)
f.arrow(722, 433, 866, 473, ORANGE)

f.footer("一个 extent 用 12 字节说清一段连续的块；一个节点放不下，就长成树")
f.save(__file__, "ch27_ext4")
