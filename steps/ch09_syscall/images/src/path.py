from _common import *

f = Fig(1200, 620, "一次 write() 的往返：从 C 库到内核，再回来", "Linux 6.18，ARM64；从左上往下走，再从右下往上回")
f.rect(32, 92, 1136, 92, "#F0F9FF", BLUE, rx=10)
f.text(52, 118, "用户态 EL0", 15, BLUE, bold=True)
f.rect(32, 196, 1136, 320, "#F5F3FF", PURPLE, rx=10)
f.text(52, 222, "内核态 EL1", 15, PURPLE, bold=True)
f.box(170, 108, 190, 60, "write(1, buf, 15)", BLUE, "C 库的函数", 14, mono=True)
f.box(400, 108, 190, 60, "x8=64; svc #0", ORANGE, "寄存器 + 一条指令", 14, mono=True)
f.box(850, 108, 280, 60, "返回值 < 0 ? errno", BLUE, "x0 在 -4095..-1 之间就是错误", 14)
f.arrow(360, 138, 398, 138, BLUE)

down = [(238, "el0t_64_sync", "异常向量：存寄存器到 pt_regs"), (298, "el0t_64_sync_handler", "读 ESR_EL1：原因是 SVC"),
        (358, "el0_svc → do_el0_svc", "开中断；scno = x8"), (418, "invoke_syscall", "查表，下标经 array_index_nospec")]
for y, a, b in down:
    f.box(180, y, 420, 48, a, PURPLE, b, 14, mono=True)
for y, *_ in down[:-1]:
    f.arrow(390, y + 48, 390, y + 60, PURPLE)
f.line([(495, 168), (495, 188), (140, 188), (140, 262), (178, 262)], ORANGE, head=True)

f.box(700, 418, 430, 48, "__arm64_sys_write(regs)", GREEN, "拆出参数 → ksys_write → vfs_write", 14, mono=True)
f.arrow(602, 442, 698, 442, GREEN, "间接调用")
f.box(700, 318, 430, 64, "返回前看一眼 thread flags", GOLD, "要调度？有信号？→ 先处理（第 19、18 章）", 14)
f.box(700, 238, 430, 48, "kernel_exit：恢复寄存器，eret", PURPLE, "", 14)
f.arrow(915, 418, 915, 384, GREEN, "x0 = 15")
f.arrow(915, 318, 915, 288, PURPLE)
f.line([(915, 238), (915, 170)], ORANGE, head=True)
f.text(926, 208, "回到 svc 的下一条指令", 13, ORANGE)
f.footer("进内核只有一个门（svc），进来之后靠 x8 这一个数决定做什么；出门前内核顺便处理欠下的事。")
f.save(__file__, "ch09_path")
