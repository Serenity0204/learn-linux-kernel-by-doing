import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 690, "BAR0：控制器的全部“开关面板”，16 KiB", "左边是偏移（字节）；我们只用颜色鲜明的几格，灰色的先不碰")

rows = [
    ("0x0000", "CAP", "8 字节 · 只读：我能做什么", ORANGE, "第 1 步"),
    ("0x0008", "VS", "4 字节 · 只读：规范版本号", ORANGE, "第 1 步"),
    ("0x000c", "INTMS / INTMC", "中断屏蔽（用 MSI-X 时不能碰）", GRAY, ""),
    ("0x0014", "CC", "4 字节 · 读写：我们下的命令（启用、页大小…）", PURPLE, "第 2 步"),
    ("0x001c", "CSTS", "4 字节 · 只读：控制器的回答（RDY、CFS）", ORANGE, "第 2 步"),
    ("0x0024", "AQA", "admin 队列有多长", PURPLE, "第 2 步"),
    ("0x0028", "ASQ", "8 字节：admin SQ 的 DMA 地址", PURPLE, "第 2 步"),
    ("0x0030", "ACQ", "8 字节：admin CQ 的 DMA 地址", PURPLE, "第 2 步"),
]
y = 96
for off, name, what, c, step in rows:
    f.text(150, y + 25, off, 14, SOFT, "end", mono=True)
    f.box(170, y, 230, 38, name, c, mono=True)
    f.text(418, y + 25, what, 14, INK)
    f.text(820, y + 25, step, 13, c, bold=True)
    y += 44
f.text(285, y + 14, "⋮", 18, SOFT, "middle")
y += 26
f.text(150, y + 25, "0x1000", 14, SOFT, "end", mono=True)
for i, (name, c) in enumerate([("SQ0 tail", PURPLE), ("CQ0 head", PURPLE), ("SQ1 tail", GRAY), ("CQ1 head", GRAY)]):
    f.box(170 + i * 118, y, 112, 38, name, c, mono=True, size=13)
f.text(660, y + 25, "doorbell：每个 4 字节", 14, INK)
f.text(820, y + 25, "第 3 步", 13, PURPLE, bold=True)
y += 46
f.text(150, y + 25, "0x2000", 14, SOFT, "end", mono=True)
f.box(170, y, 230, 38, "MSI-X 表", GRAY)
f.text(418, y + 25, "中断向量表（QEMU 放在这里；第 7 步才用）", 14, INK)

f.rect(910, 96, 258, 190, WHITE, GOLD, rx=12, shadow=True)
f.text(926, 126, "怎么访问", 16, GOLD, bold=True)
for i, s in enumerate(["映射后得到 void __iomem *bar", "32 位：readl / writel", "64 位：lo_hi_readq / writeq", "（先低 32 位，再高 32 位）", "地址 = bar + 偏移"]):
    f.text(926, 156 + 26 * i, s, 14, INK)

f.footer("对这块地址的读写不是访问内存，而是直接和设备说话")
f.save(__file__, "bar_map")
