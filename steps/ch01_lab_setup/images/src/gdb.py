import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 600, "GDB 隔着一根网线控制整台虚拟机", "符号和源码在主机的 vmlinux 里；寄存器和内存在 QEMU 里")
f.rect(32, 100, 420, 396, "#0F172A", rx=12)
f.text(52, 128, "终端 2：gdb-multiarch vmlinux", 14, "#94A3B8", mono=True)
for i, (s, c) in enumerate((("(gdb) target remote :1234", WHITE), ("(gdb) break start_kernel", WHITE),
                            ("(gdb) continue", WHITE), ("Breakpoint 1, start_kernel ()", "#4ADE80"),
                            ("(gdb) bt", WHITE), ("#0 start_kernel ()", "#4ADE80"),
                            ("#1 __primary_switched ()", "#4ADE80"))):
    f.text(52, 166 + 30 * i, s, 14, c, mono=True)
f.rect(52, 400, 380, 70, WHITE, rx=8)
f.text(242, 428, "vmlinux = 地图", 15, INK, "middle", bold=True)
f.text(242, 452, "地址 ↔ 函数名、行号、类型", 13, SOFT, "middle")

f.arrow(460, 240, 640, 240, GREEN, "读内存、设断点", both=False)
f.arrow(640, 296, 460, 296, ORANGE, "停下了、寄存器值")
f.text(550, 336, "GDB 远程协议", 13, SOFT, "middle")
f.text(550, 356, "TCP 端口 1234", 13, SOFT, "middle")

f.panel(650, 100, 518, 396, "终端 1：env/vm gdb（QEMU -s -S）", ORANGE)
f.text(680, 164, "寄存器", 14, INK, bold=True)
f.cells(760, 146, 180, 30, ["pc"], ORANGE)
f.cells(940, 146, 180, 30, ["sp"], GRAY)
f.text(680, 216, "客户机内存里的内核代码（每格一个函数）", 14, INK, bold=True)
for i, (name, addr) in enumerate((("primary_entry", "…808fc088"), ("start_kernel", "…80910a28"), ("__primary_switched", "…80918a38"))):
    y = 232 + 56 * i
    hit = name == "start_kernel"
    f.rect(760, y, 360, 46, PALE[RED] if hit else PALE[PURPLE], RED if hit else PURPLE, rx=6)
    f.text(776, y + 29, name, 14, mono=True)
    f.text(1106, y + 29, addr, 13, SOFT, "end", mono=True)
    if hit:
        f.circle(730, y + 23, 14, RED)
        f.text(730, y + 62, "断点", 13, RED, "middle")
f.line([(850, 176), (850, 188), (1144, 188), (1144, 311), (1124, 311)], ORANGE, 2.2, head=True)
f.text(909, 436, "-S：上电先冻住，等 GDB 说继续", 13, INK, "middle")
f.text(909, 462, "-s：在 1234 端口开 GDB 服务", 13, INK, "middle")
f.footer("客户机里不装任何调试器，内核自己也不知道有人在看")
f.save(__file__, "ch01_gdb")
