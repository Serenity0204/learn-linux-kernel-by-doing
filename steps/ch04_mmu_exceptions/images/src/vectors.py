import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "异常向量表：16 个入口，硬件按两个问题挑一个", "问题一：异常来自哪里（行）？问题二：是哪一类（列）？每个格子 128 字节，整张表 2 KiB")

cols = [("同步", "指令自己引起"), ("IRQ", "设备中断"), ("FIQ", "快速中断"), ("SError", "异步错误")]
rows = [("当前级别，用 SP_EL0", "el1t", "Linux 不这样运行"),
        ("当前级别，用 SP_ELx", "el1h", "在内核里出事"),
        ("更低级别，AArch64", "el0t_64", "64 位程序出事"),
        ("更低级别，AArch32", "el0t_32", "32 位程序出事")]
x0, y0, cw, ch = 330, 130, 170, 74
for i, (a, b) in enumerate(cols):
    f.text(x0 + i * cw + cw / 2, y0 - 26, a, 16, INK, "middle", bold=True)
    f.text(x0 + i * cw + cw / 2, y0 - 8, b, 12, SOFT, "middle")
f.text(x0 + 4 * cw + 24, y0 - 8, "偏移", 13, SOFT)
for r, (a, p, note) in enumerate(rows):
    y = y0 + r * ch
    f.text(x0 - 16, y + 30, a, 15, INK, "end", bold=True)
    f.text(x0 - 16, y + 52, note, 13, SOFT, "end")
    for i, suffix in enumerate(["sync", "irq", "fiq", "error"]):
        x = x0 + i * cw
        c = GRAY
        if r == 2 and i < 2:
            c = BLUE
        if r == 1 and i < 2:
            c = PURPLE
        f.rect(x + 4, y + 6, cw - 8, ch - 12, PALE[c], c, rx=6, sw=3 if (r, i) == (2, 0) else 1.4)
        f.text(x + cw / 2, y + 34, f"{p}_{suffix}", 13, INK, "middle", mono=True)
        f.text(x + cw / 2, y + 54, f"+0x{r * 0x200 + i * 0x80:03x}", 12, SOFT, "middle", mono=True)
    f.text(x0 + 4 * cw + 24, y + 42, f"0x{r * 0x200:03x} 起", 13, SOFT, mono=True)

f.footer("硬件按来源和类别跳到 VBAR_EL1 + 偏移。缺页和系统调用走同一个入口 el0t_64_sync，靠 ESR 区分", h=46)
f.save(__file__, "ch04_vectors")
