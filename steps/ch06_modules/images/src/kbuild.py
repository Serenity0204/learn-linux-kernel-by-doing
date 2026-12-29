import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 600, "两个 .c 文件怎样变成一个 .ko", "make -C <内核编译目录> M=<你的目录> modules 做的事，从左到右")

# lanes
for y, h, name in [(100, 170, "你写的"), (286, 190, "Kbuild 生成的")]:
    f.rect(32, y, 1136, h, "#F8FAFC", LINE, rx=10, sw=1)
    f.text(46, y + 24, name, 14, SOFT, bold=True)

f.box(60, 140, 190, 40, "lkdstat_main.c", BLUE, mono=True)
f.box(60, 200, 190, 40, "lkdstat_table.c", BLUE, mono=True)
f.box(330, 140, 190, 40, "lkdstat_main.o", GRAY, mono=True)
f.box(330, 200, 190, 40, "lkdstat_table.o", GRAY, mono=True)
f.arrow(252, 160, 326, 160, label="编译")
f.arrow(252, 220, 326, 220, label="编译")
f.box(600, 170, 190, 40, "lkdstat.o", GRAY, mono=True)
f.line([(522, 160), (560, 160), (560, 190), (596, 190)], head=True)
f.line([(522, 220), (560, 220), (560, 190)])
f.text(694, 232, "链接：合成一个目标文件", 13, SOFT, "middle")

f.box(600, 330, 190, 56, "modpost", GOLD, "检查 + 生成")
f.arrow(694, 244, 694, 326, GOLD)
f.box(330, 320, 200, 76, "Module.symvers", PURPLE, "内核导出了什么、CRC、GPL", size=14)
f.arrow(532, 358, 596, 358, PURPLE)
f.box(860, 330, 190, 56, "lkdstat.mod.c", GRAY, "再编译成 .mod.o", size=14, mono=True)
f.arrow(792, 358, 856, 358, GOLD)
f.text(320, 424, "modpost 写进 .mod.c 的：名字、依赖哪些模块（depends）、每个外部符号的 CRC（__versions）", 13)
f.text(320, 448, "版本串 vermagic 也在这一步链进来。拼错函数名、缺 MODULE_LICENSE、用了不该用的符号，都在这里报错", 13)

f.box(860, 170, 190, 56, "lkdstat.ko", GREEN, "ELF 可重定位文件", mono=True)
f.arrow(792, 190, 856, 190, GREEN)
f.arrow(955, 326, 955, 230, GREEN)
f.text(965, 282, "链接在一起", 13, GREEN)
f.box(1066, 170, 86, 56, "签名", GRAY, "可选", size=14)
f.arrow(1052, 198, 1062, 198, GRAY)

f.footer(".ko 是一个还没定下地址的目标文件，外加一些给内核看的说明书")
f.save(__file__, "ch06_kbuild")
