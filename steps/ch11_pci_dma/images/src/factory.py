import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "街对面的外包加工厂", "你只下单和收货，搬货、加工都是对面的事")

# left: your office and your warehouse
f.panel(40, 100, 330, 196, "你的办公室（CPU）", BLUE)
f.person(110, 176, PURPLE, 1.2)
f.text(165, 180, "驱动代码", 15)
f.text(165, 204, "写单子、按按钮", 14, SOFT)
f.text(165, 228, "不亲手搬货", 14, SOFT)
f.panel(40, 320, 330, 210, "你的仓库（RAM）", GRAY)
for r in range(2):
    for c in range(4):
        hot = (r, c) == (1, 2)
        f.rect(70 + c * 70, 368 + r * 66, 60, 54, PALE[GREEN] if hot else "#F1F5F9", GREEN if hot else GRAY, rx=4)
        if hot:
            f.text(100 + c * 70, 400 + r * 66, "货", 16, GREEN, "middle", bold=True)
f.text(205, 514, "货架上的某一格 = 驱动的缓冲区", 13, SOFT, "middle")

# the street
f.rect(418, 100, 84, 430, "#E2E8F0", rx=6)
for y in range(118, 520, 44):
    f.rect(456, y, 8, 24, WHITE, rx=2)
f.text(460, 548, "PCIe 总线", 14, GRAY, "middle")

# right: the factory
f.rect(560, 100, 600, 430, WHITE, ORANGE, rx=10, sw=2.4, shadow=True)
f.text(860, 130, "加工厂（edu 卡）", 17, ORANGE, "middle", bold=True)
f.box(590, 150, 250, 70, "门牌和营业执照", GOLD, "config space：1234:11e8", 15)
f.box(590, 258, 250, 92, "外墙上的控制面板", ORANGE, "BAR0 里的寄存器", 15)
for i, name in enumerate(("src", "dst", "count", "cmd")):
    f.circle(618 + i * 66, 368, 8, ORANGE)
    f.text(618 + i * 66, 398, name, 13, ORANGE, "middle", mono=True)
f.box(930, 250, 200, 110, "工作台", ORANGE, "卡内 4 KiB 缓冲区", 16)
f.person(968, 432, ORANGE, 1.2)
f.text(1025, 440, "搬运工", 15, ORANGE, bold=True)
f.text(1025, 464, "DMA engine", 14, SOFT, mono=True)

f.arrow(372, 190, 586, 190, GOLD, "先查门牌")
f.line([(372, 250), (530, 250), (530, 304), (586, 304)], BLUE, 2.4, head=True)
f.text(530, 240, "按按钮（MMIO）", 13, BLUE, "middle")
f.line([(372, 456), (905, 456), (905, 340), (926, 340)], GREEN, 3.5, head=True, tail=True)
f.text(700, 446, "搬运工自己过街搬货（DMA）", 14, GREEN, "middle")
f.text(700, 484, "他认的是“收货地址”＝ DMA 地址", 13, SOFT, "middle")

f.footer("CPU 通过控制面板下命令；大批数据由设备的 DMA engine 自己搬")
f.save(__file__, "ch11_factory")
