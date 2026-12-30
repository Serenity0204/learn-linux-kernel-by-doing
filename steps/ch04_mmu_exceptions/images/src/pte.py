import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "末级描述符的 64 位：0x00e80000480edf43", "一个写过的用户匿名页；下面每一格是一个字段和它在这一项里的值")


def field(x, y, w, bits, val, name, c):
    f.text(x + w / 2, y - 8, bits, 12, SOFT, "middle", mono=True)
    f.rect(x, y, w, 46, PALE[c], c, rx=4, sw=1.4)
    f.text(x + w / 2, y + 29, val, 15, INK, "middle", mono=True, fit=w - 4)
    f.text(x + w / 2, y + 68, name, 13, INK, "middle", fit=w + 4)


f.text(40, 112, "高位：软件位和执行权限", 15, INK, bold=True)
x = 40
for bits, val, name, c, w in [("63", "0", "保留", GRAY, 70), ("62–59", "0", "键等", GRAY, 90),
                              ("58–56", "0", "软件用", GRAY, 90), ("55", "1", "脏（软件）", GOLD, 130),
                              ("54", "1", "UXN", RED, 110), ("53", "1", "PXN", RED, 110),
                              ("52", "0", "连续提示", GRAY, 110), ("51", "1", "DBM/可写", GOLD, 130),
                              ("50–48", "0", "其他", GRAY, 90), ("47–32", "0x0000", "输出地址高位", ORANGE, 180)]:
    field(x, 146, w, bits, val, name, c)
    x += w + 1

f.text(40, 290, "低位：输出地址和访问属性", 15, INK, bold=True)
x = 40
for bits, val, name, c, w in [("31–12", "0x480ed", "输出地址（页框号）", ORANGE, 230), ("11", "1", "nG", BLUE, 80),
                              ("10", "1", "AF 访问过", GREEN, 110), ("9–8", "11", "SH 内部共享", GRAY, 130),
                              ("7", "0", "AP[2] 只读", RED, 120), ("6", "1", "AP[1] 用户", BLUE, 120),
                              ("5", "0", "NS", GRAY, 60), ("4–2", "000", "AttrIndx", PURPLE, 130),
                              ("1–0", "11", "页，有效", GREEN, 130)]:
    field(x, 324, w, bits, val, name, c)
    x += w + 1

f.text(40, 450, "读出来：用户可访问、可写、不可执行、普通内存（MAIR 第 0 项）、TLB 项带 ASID、访问过、写过。", 15, INK)
f.text(40, 478, "55–58 是架构留给软件的位，硬件不看；Linux 在 55 记“脏”。", 15, INK)

f.footer("权限不在 VMA 里等硬件查：硬件只看这 64 位", h=46)
f.save(__file__, "ch04_pte")
