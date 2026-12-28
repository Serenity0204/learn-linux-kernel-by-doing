import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "从 pc 走到源码的那一行", "符号 + 偏移 → 指令 → 源码行；指令里的 #24 再指出是哪个结构体成员")

f.box(32, 100, 420, 56, "pc : demo_store.constprop.0+0xc/0x20", PURPLE, size=14, mono=True)
f.text(470, 124, "函数开头往后 0xc 字节；整个函数 0x20 字节", 14, INK)
f.text(470, 148, "arm64 每条指令 4 字节，所以是第 4 条", 14, SOFT)

f.text(32, 196, "模块里这个函数的指令（objdump -d oopsdemo.ko）", 15, INK, bold=True)
for i, (off, ins, c) in enumerate((("+0x0", "nop", GRAY), ("+0x4", "nop", GRAY), ("+0x8", "mov  w1, #0x2a", GRAY),
                                   ("+0xc", "str  w1, [x0, #24]", RED), ("+0x10", "ret", GRAY))):
    y = 212 + i * 40
    f.text(84, y + 23, off, 14, SOFT, "end", mono=True)
    f.box(96, y, 250, 34, ins, c, size=14, mono=True)

f.arrow(346, 349, 440, 349, RED)
f.text(346, 440, "faddr2line 或 gdb 的 list *", 13, SOFT)
f.rect(444, 320, 330, 96, "#0F172A", rx=8)
f.text(460, 345, "oopsdemo.c:27  demo_store(d, val)", 13, "#94A3B8", mono=True)
f.text(460, 373, "29:  d->last = val;", 15, WHITE, mono=True, bold=True)
f.text(460, 400, "    ^ 需要 -g 的调试信息", 13, "#94A3B8", mono=True)

f.text(830, 196, "struct demo_dev（gdb: ptype /o）", 15, INK, bold=True)
for i, (off, name, size, c) in enumerate((("0", "name[16]", 70, GRAY), ("16", "hits", 46, GRAY), ("24", "last", 46, RED), ("28", "（填充）", 34, GRAY))):
    y = 212 + sum((70, 46, 46, 34)[:i])
    f.text(878, y + 16, off, 14, RED if off == "24" else SOFT, "end", mono=True)
    f.box(890, y, 220, size, name, c, size=14, mono=True)
f.arrow(774, 373, 884, 365, RED)

f.box(96, 456, 320, 50, "x0 = 0000000000000000", BLUE, size=15, mono=True)
f.text(440, 488, "+", 24, INK, "middle")
f.box(466, 456, 200, 50, "24 = 0x18", RED, size=15, mono=True)
f.text(692, 488, "=", 24, INK, "middle")
f.box(720, 456, 390, 50, "出错地址 0000000000000018", RED, size=15)
f.footer("手算能对上（基址寄存器 + 偏移 = 出错地址），才算找对了坏指针")
f.save(__file__, "ch24_pc2line")
