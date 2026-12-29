import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 620, "vmalloc：虚拟地址连续，物理页东一个西一个",
        "页框号取自后面演示模块的一次真实运行：三页分别是 0x42210、0x42213、0x42212")

x0, w = 250, 150
f.text(48, 140, "vmalloc 区的", 15, PURPLE, bold=True)
f.text(48, 162, "虚拟地址", 15, PURPLE, bold=True)
for i in range(3):
    f.box(x0 + i * w, 118, w - 6, 56, f"第 {i} 页", PURPLE)
f.rect(x0 + 3 * w, 118, w - 6, 56, PALE[RED], RED, rx=8, dash="6 4")
f.text(x0 + 3 * w + 72, 143, "保护页", 15, RED, "middle", bold=True)
f.text(x0 + 3 * w + 72, 163, "不映射", 13, RED, "middle")
f.text(x0 + 4 * w + 10, 143, "越界一写就", 14, RED)
f.text(x0 + 4 * w + 10, 165, "当场 oops", 14, RED)

f.rect(250, 232, 560, 44, PALE[GOLD], GOLD)
f.text(530, 260, "init_mm 的页表：一页一个表项（分配时现填）", 15, INK, "middle")

f.text(48, 372, "物理内存", 15, ORANGE, bold=True)
cells = ["", "", "0x42210", "", "0x42212", "0x42213", "", ""]
px, pw = 180, 120
for i, s in enumerate(cells):
    f.rect(px + i * pw, 348, pw - 6, 44, PALE[ORANGE] if s else WHITE, ORANGE, rx=4, sw=1.4)
    if s:
        f.text(px + i * pw + 57, 376, s, 14, INK, "middle", mono=True)


def mid(i):
    return px + i * pw + 57


for k, (page, lane) in enumerate(((2, 312), (5, 326), (4, 300))):
    vx = x0 + k * w + 72
    f.line([(vx, 174), (vx, 231)], PURPLE, head=True)
    f.line([(vx, 276), (vx, lane), (mid(page), lane), (mid(page), 347)], PURPLE, head=True)

f.panel(48, 424, 530, 108, "对比：kmalloc、alloc_pages", GREEN)
f.text(313, 484, "用现成的线性映射：虚拟 = 物理 + 固定偏移，", 14, INK, "middle")
f.text(313, 510, "物理必然连续；不建页表，可以给 DMA 映射", 14, INK, "middle")
f.panel(620, 424, 548, 108, "vmalloc 多花的钱", RED)
f.text(894, 484, "分配时改页表，释放时拆页表、刷 TLB；", 14, INK, "middle")
f.text(894, 510, "访问多占 TLB 项；要能睡眠", 14, INK, "middle")
f.footer("只要虚拟地址连续就够用时，vmalloc 不怕碎片；需要物理连续或要在中断里分配时，它帮不上")
f.save(__file__, "ch13_vmalloc")
