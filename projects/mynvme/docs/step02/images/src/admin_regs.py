import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 560, "启用前要交给控制器的三样东西", "寄存器里放的是“设备看到的地址”（dma_addr_t），不是内核指针")

f.panel(32, 92, 440, 374, "BAR0 寄存器", ORANGE)
f.text(52, 160, "AQA  0x001f001f", 16, INK, mono=True)
f.cells(52, 172, 100, 34, [("保留", GRAY), ("ACQS 31", PURPLE), ("保留", GRAY), ("ASQS 31", PURPLE)], size=13, mono=False)
for i, s in enumerate(["31:28", "27:16", "15:12", "11:0"]):
    f.text(102 + i * 100, 222, s, 12, SOFT, "middle", mono=True)
f.text(52, 248, "两个长度都填“项数 − 1”：32 项写 31", 14, SOFT)
f.box(52, 280, 400, 52, "ASQ  0x42524000", PURPLE, mono=True)
f.box(52, 380, 400, 52, "ACQ  0x42523000", PURPLE, mono=True)

f.panel(700, 92, 468, 374, "主内存（dmam_alloc_coherent 分配）", GREEN)
for y, name, size, sub in ((280, "admin SQ", "32 × 64 B = 2 KiB", "q->sq（CPU 用）"), (380, "admin CQ", "32 × 16 B = 512 B", "q->cq（CPU 用）")):
    f.box(820, y, 326, 52, name + "：" + size, GREEN)
    f.text(820, y - 10, sub, 13, BLUE, mono=False)
    f.arrow(452, y + 26, 816, y + 26, PURPLE)
    f.text(586, y + 16, "q->%s_dma（设备用）" % name[-2:].lower(), 13, PURPLE, "middle")
f.text(720, 168, "两块都按页对齐", 14, INK)
f.text(720, 194, "（地址低 12 位是 0）", 14, SOFT)
f.text(720, 228, "内存一开始全是 0", 14, INK)

f.footer("同一块内存有两个地址：CPU 用指针访问，设备用 dma_addr_t 访问")
f.save(__file__, "admin_regs")
