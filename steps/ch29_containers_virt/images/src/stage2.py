import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 560, "两级地址翻译：客户机以为的物理地址还要再翻一次", "lab 29/2 的客户机：64 KiB 内存放在 0x80000000，串口放在 0x09000000")
cols = ((200, "客户机虚拟地址 (GVA)", BLUE), (600, "客户机物理地址 (IPA)", PURPLE), (1000, "真实物理地址 (PA)", ORANGE))
for x, name, c in cols:
    f.text(x, 112, name, 16, c, "middle", bold=True)


def cell(x, y, text, color, h=52):
    f.box(x - 130, y, 260, h, text, color, size=13, mono=False)


cell(200, 140, "MMU 关着：GVA = IPA", GRAY)
cell(600, 140, "0x80000000 内存第 0 页", PURPLE)
cell(1000, 140, "某一页 PA（你 mmap 的那页）", ORANGE)
cell(600, 210, "0x80001000 … 0x8000f000", PURPLE)
cell(1000, 210, "散在各处的页", ORANGE)
cell(600, 330, "0x09000000 串口", RED)
cell(1000, 330, "stage-2 页表里故意没有", RED)
f.arrow(330, 166, 470, 166, BLUE, label="stage 1")
f.arrow(730, 166, 870, 166, ORANGE, label="stage 2")
f.arrow(730, 236, 870, 236, ORANGE)
f.line([(730, 356), (860, 356)], RED, dash="5 4", head=True)
f.text(800, 344, "访问即陷入", 13, RED, "middle")
f.text(200, 250, "客户机自己的页表管", 13, SOFT, "middle")
f.text(200, 270, "（TTBR0_EL1 / TTBR1_EL1）", 13, SOFT, "middle")
f.text(1000, 290, "宿主 KVM 管（VTTBR_EL2），第一次访问才填", 13, SOFT, "middle")
f.box(32, 420, 1136, 56, "同一套机制做两件事：内存按需分给虚拟机（像缺页），设备地址留空就变成“退出给用户态模拟”", GOLD, size=15)
f.footer("客户机看不到真实物理地址，也改不了 stage-2：这是虚拟机隔离的底线")
f.save(__file__, "ch29_stage2")
