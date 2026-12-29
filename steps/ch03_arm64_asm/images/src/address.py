import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 560, "方括号怎么写，决定读哪一格、基址寄存器变不变", "开始时 x1 = 0x1000；每格 8 字节")
rows = [
    ("ldr x0, [x1, #8]", "基址加偏移", 1, 0, "x0 = 20，x1 还是 0x1000"),
    ("ldr x0, [x1, #8]!", "前变址：先改再读", 1, 1, "x0 = 20，x1 = 0x1008"),
    ("ldr x0, [x1], #8", "后变址：先读再改", 0, 1, "x0 = 10，x1 = 0x1008"),
]
cx, cw = 470, 110
for i in range(4):
    f.text(cx + i * cw + cw / 2, 114, f"0x{0x1000 + i * 8:x}", 13, SOFT, "middle", mono=True)
for r, (code, name, read, newbase, result) in enumerate(rows):
    y = 150 + r * 104
    f.text(40, y + 18, code, 17, INK, mono=True)
    f.text(40, y + 44, name, 14, SOFT)
    values = [(str(10 * (i + 1)), GREEN if i == read else GRAY) for i in range(4)]
    f.cells(cx, y, cw, 40, values, size=16)
    f.text(cx + read * cw + cw / 2, y - 8, "读这格", 13, GREEN, "middle")
    nx = cx + newbase * cw + cw / 2
    f.arrow(nx, y + 74, nx, y + 44, BLUE)
    f.text(nx + 10, y + 70, "x1 之后指这里", 13, BLUE)
    f.text(936, y + 26, result, 14, INK)
f.footer("遍历数组用后变址：ldr x3, [x2], #8 就是 C 的 x3 = *x2++", "压栈用前变址：stp x29, x30, [sp, #-16]!")
f.save(__file__, "ch03_address")
