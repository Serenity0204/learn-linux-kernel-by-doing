import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "设备树里的节点，由不同的人变成不同总线上的设备",
        "lab 10/2 里的几个节点（树是硬件清单，不是代码）")
f.panel(32, 100, 560, 396, "设备树", GRAY)
nodes = [(0, "/", GRAY), (1, "lkd-panel@a000000", PURPLE), (1, "pl061@9030000   (arm,primecell)", GOLD),
         (1, "lkd-i2c", PURPLE), (2, "temp@48", GREEN), (1, "chosen, memory@40000000", GRAY)]
for i, (d, s, c) in enumerate(nodes):
    y = 148 + i * 56
    f.box(60 + d * 50, y, 380, 40, s, c, mono=True, size=14)
f.line([(84, 188), (84, 448), (108, 448)], GRAY, sw=1.6)
right = [(204, "platform 设备 a000000.lkd-panel", "of_platform_default_populate()", PURPLE, 440, 224),
         (270, "amba 设备 9030000.pl061", "同一遍扫描，看到 primecell", GOLD, 440, 280),
         (336, "platform 设备 lkd-i2c", "同一遍扫描", PURPLE, 440, 336),
         (402, "i2c 设备 0-0048", "控制器驱动注册时，I2C 核心扫它的子节点", GREEN, 490, 392)]
for y, a, b, c, x0, y0 in right:
    f.box(700, y - 26 + 8, 468, 54, a, c, sub=b, size=14)
    f.arrow(x0, y0, 700, y + 9, c)
f.text(934, 476, "chosen、memory 由启动代码自己读，不生成设备", 13, SOFT, "middle")
f.footer("能自己枚举的总线（PCI、USB）不用写进设备树；焊死在板子上、问不出来的硬件才要写。")
f.save(__file__, "ch10_dt")
