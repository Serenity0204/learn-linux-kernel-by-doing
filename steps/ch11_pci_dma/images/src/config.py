import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "edu 卡的 config space：前 64 字节", "od -A x -t x1 -N 64 config 的真实内容（insmod 之前），多字节的值低位在前")

rows = ["34 12 e8 11 00 00 10 00 10 00 ff 00 00 00 00 00",
        "00 00 00 10 00 00 00 00 00 00 00 00 00 00 00 00",
        "00 00 00 00 00 00 00 00 00 00 00 00 f4 1a 00 11",
        "00 00 00 00 40 00 00 00 00 00 00 00 00 01 00 00"]
paint = {0x00: GOLD, 0x01: GOLD, 0x02: GOLD, 0x03: GOLD, 0x04: RED, 0x05: RED, 0x08: GRAY,
         0x09: BLUE, 0x0a: BLUE, 0x0b: BLUE, 0x10: ORANGE, 0x11: ORANGE, 0x12: ORANGE, 0x13: ORANGE,
         0x34: PURPLE, 0x3d: GREEN}
X, Y, W, H = 130, 130, 62, 46
for c in range(16):
    f.text(X + c * W + W / 2, Y - 10, f"{c:x}", 13, SOFT, "middle", mono=True)
for r, row in enumerate(rows):
    f.text(X - 16, Y + r * (H + 6) + 29, f"0x{r * 16:02x}", 14, SOFT, "end", mono=True)
    for c, b in enumerate(row.split()):
        col = paint.get(r * 16 + c)
        f.rect(X + c * W, Y + r * (H + 6), W - 4, H, PALE[col] if col else WHITE, col or LINE, rx=4)
        f.text(X + c * W + (W - 4) / 2, Y + r * (H + 6) + 29, b, 15, INK if col else SOFT, "middle", mono=True)

notes = [(GOLD, "0x00 厂商号 / 设备号", "1234 : 11e8 —— id_table 按它匹配"),
         (RED, "0x04 command", "0x0000：内存访问、总线主控都还关着"),
         (GRAY, "0x08 revision", "0x10"),
         (BLUE, "0x09 class code", "00 ff 00 → 0x00ff00（未归类）"),
         (ORANGE, "0x10 BAR0", "0x10000000 —— 寄存器在哪"),
         (PURPLE, "0x34 capability 指针", "0x40 —— MSI 等扩展能力的链表头"),
         (GREEN, "0x3d interrupt pin", "01 ＝ INTA")]
for i, (col, name, what) in enumerate(notes):
    x = 60 + (i % 2) * 560
    y = 358 + (i // 2) * 48
    f.rect(x, y, 22, 22, PALE[col], col, rx=4)
    f.text(x + 34, y + 16, name, 15, col, bold=True)
    f.text(x + 224, y + 16, what, 14)

f.footer("前 64 字节的布局是 PCI 规范定好的，所以内核不认识这张卡也能读出它是谁、要多大地址")
f.save(__file__, "ch11_config")
