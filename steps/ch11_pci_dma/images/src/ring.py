import math
import _common  # noqa: F401
from draw import *

f = Fig(1200, 680, "NVMe 式的命令队列", "两个环放在 coherent 内存里，CPU 和设备各走各的指针，doorbell 在 BAR 里")


def ring(cx, cy, cells, title):
    for i, (label, col) in enumerate(cells):
        a = -math.pi / 2 + i * math.pi / 4
        x, y = cx + 100 * math.cos(a), cy + 100 * math.sin(a)
        f.circle(x, y, 33, PALE[col] if col else WHITE, col or GRAY)
        f.text(x, y + 5, label, 13, INK, "middle", mono=True)
    f.text(cx, cy + 5, title, 16, INK, "middle", bold=True)


ring(225, 270, [("", None), ("", None), ("cmd", GREEN), ("cmd", GREEN), ("cmd", GREEN), ("", None), ("", None), ("", None)], "SQ 提交队列")
f.text(372, 252, "head：设备取到这", 13, ORANGE)
f.arrow(368, 259, 340, 266, ORANGE)
f.text(40, 404, "tail：CPU 写到这", 13, BLUE)
f.arrow(92, 388, 134, 346, BLUE)

ring(645, 270, [("P=1", GRAY), ("P=1", GRAY), ("P=1", GREEN), ("P=0", None), ("P=0", None), ("P=0", None), ("P=0", None), ("P=0", None)], "CQ 完成队列")
f.text(792, 312, "head：CPU", 13, BLUE)
f.text(792, 330, "下一个读这里", 13, BLUE)
f.arrow(822, 296, 781, 278, BLUE)
f.text(645, 420, "灰＝读过了　绿＝P（phase）等于本轮期望值，是新完成项", 13, SOFT, "middle")

f.panel(900, 118, 270, 150, "BAR 里的 doorbell", ORANGE)
f.box(920, 164, 230, 40, "SQ tail doorbell", BLUE, size=14, mono=True)
f.box(920, 214, 230, 40, "CQ head doorbell", BLUE, size=14, mono=True)

f.panel(900, 294, 270, 270, "PRP：数据页在哪", GREEN)
f.box(918, 338, 234, 34, "PRP1 → 数据页 0", GREEN, size=14)
f.box(918, 380, 234, 34, "PRP2 → 清单页", GOLD, size=14)
for i in range(3):
    f.box(958, 424 + i * 40, 194, 32, f"清单[{i}] → 数据页 {i + 1}", GRAY, size=13)
f.line([(930, 414), (930, 440), (954, 440)], GOLD, 2, head=True)

steps = [(BLUE, "① CPU 在 SQ 写命令"), (BLUE, "② writel() 更新 tail doorbell"), (ORANGE, "③ 设备 DMA 取命令、搬数据"),
         (ORANGE, "④ 设备写 CQE，翻 phase"), (BLUE, "⑤ CPU 读到后写 CQ head doorbell")]
for i, (col, text) in enumerate(steps):
    f.rect(50 + (i % 3) * 280, 458 + (i // 3) * 52, 268, 40, PALE[col], col)
    f.text(50 + (i % 3) * 280 + 134, 483 + (i // 3) * 52, text, 14, INK, "middle")

f.footer("描述符走 coherent 内存，数据页走 streaming 映射，doorbell 走 MMIO：本章三样东西在这里合到一起")
f.save(__file__, "ch11_ring")
