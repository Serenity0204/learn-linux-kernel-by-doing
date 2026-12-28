import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "GICv3：四类中断，三个部件", "号码（INTID）决定类型；SPI 由 Distributor 选 CPU，PPI 和 SGI 本来就属于某个 CPU")

# the chip
f.rect(360, 100, 560, 450, "#FFF6E8", ORANGE, rx=18, sw=2.5)
for i in range(12):
    f.line([(380 + i * 46, 92), (380 + i * 46, 100)], ORANGE, 4)
    f.line([(380 + i * 46, 550), (380 + i * 46, 558)], ORANGE, 4)
f.text(640, 128, "GICv3", 16, ORANGE, "middle", bold=True)

f.panel(380, 150, 230, 290, "Distributor", ORANGE)
f.text(495, 202, "全机一个，管 SPI", 14, INK, "middle")
for i, s in enumerate(("开/关", "优先级", "电平/边沿", "送给哪个 CPU", "pending / active")):
    f.box(398, 216 + i * 42, 194, 32, s, GOLD, size=13)

for n, y in ((0, 150), (1, 300)):
    f.panel(630, y, 130, 140, f"Redist {n}", ORANGE)
    f.text(695, y + 62, "Redistributor", 13, SOFT, "middle")
    f.text(695, y + 88, "管本 CPU 的", 13, INK, "middle")
    f.text(695, y + 108, "SGI、PPI、LPI", 13, INK, "middle")
    f.panel(778, y, 126, 140, "CPU 接口", ORANGE)
    f.text(841, y + 64, "系统寄存器", 13, SOFT, "middle")
    f.text(841, y + 92, "ICC_IAR1", 13, INK, "middle", mono=True)
    f.text(841, y + 116, "ICC_EOIR1", 13, INK, "middle", mono=True)
    f.box(990, y + 26, 160, 90, f"CPU {n}", BLUE, size=17, bold=True)
    f.arrow(906, y + 72, 986, y + 72, ORANGE, "IRQ")
    f.arrow(612, y + 70, 628, y + 70, ORANGE)


def source(y, title, ids, what, color):
    f.rect(36, y, 250, 76, WHITE, color, rx=10, shadow=True)
    f.text(50, y + 24, title, 15, color, bold=True)
    f.text(272, y + 24, ids, 13, INK, "end", mono=True)
    f.text(50, y + 48, what[0], 13)
    f.text(50, y + 66, what[1], 13, SOFT)


source(150, "SPI 共享外设", "32–1019", ("串口、RTC、PCI 的 INTx", "一根线接到 GIC"), ORANGE)
f.arrow(288, 188, 376, 220, ORANGE)
source(250, "PPI 每核私有", "16–31", ("本地时钟、PMU", "每个 CPU 各有一份"), GREEN)
f.arrow(288, 288, 340, 288, GREEN)
source(350, "SGI 软件触发", "0–15", ("核间中断 IPI", "写寄存器就发出"), PURPLE)
f.arrow(288, 388, 340, 388, PURPLE)
source(450, "LPI（经 ITS）", "≥ 8192", ("MSI：设备往地址里", "写一个数"), GOLD)
f.arrow(288, 488, 376, 488, GOLD)
f.box(380, 466, 110, 46, "ITS", GOLD, "翻译 MSI", size=15)
f.line([(492, 488), (618, 488), (618, 446), (690, 446)], GOLD, head=True)
f.line([(342, 388), (342, 138), (695, 138), (695, 148)], GREEN, 1.6, dash="5 4", head=True)
f.text(640, 540, "PPI、SGI 不经过 Distributor 的选路", 13, SOFT, "middle")

f.footer("硬件只告诉 CPU 一个号码：读 ICC_IAR1 拿到 INTID，处理完写 ICC_EOIR1")
f.save(__file__, "ch22_gic")
