import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "从设备树里的三个数到你的函数", "串口这一根线：房间号 33 是硬件定的，分机号 13 是内核发的")

f.panel(32, 96, 270, 196, "设备树 pl011@9000000", ORANGE)
f.text(167, 148, "interrupts = <0 1 4>;", 14, INK, "middle", mono=True)
f.cells(62, 166, 70, 34, ["0", "1", "4"], ORANGE, 16)
for i, s in enumerate(("SPI", "第 1 号", "高电平")):
    f.text(97 + i * 70, 222, s, 13, SOFT, "middle")
f.box(62, 238, 210, 38, "INTID = 1 + 32 = 33", GOLD, size=15)

f.arrow(304, 194, 380, 194, PURPLE, "翻译")
f.panel(382, 96, 300, 196, "irq_domain（GIC 的）", PURPLE)
f.text(532, 148, "反查表：hwirq → irq_desc", 13, SOFT, "middle")
for i, (hw, irq, hot) in enumerate((("27", "11", False), ("33", "13", True), ("34", "16", False))):
    y = 162 + i * 38
    f.cells(420, y, 100, 30, [(f"hw {hw}", GOLD if hot else GRAY)], size=14)
    f.arrow(524, y + 15, 556, y + 15, GOLD if hot else GRAY)
    f.cells(560, y, 90, 30, [(f"irq {irq}", GREEN if hot else GRAY)], size=14)

f.line([(652, 215), (720, 215), (720, 194), (744, 194)], GREEN, head=True)
f.panel(746, 96, 422, 300, "irq_desc（irq 13）", PURPLE)


def field(y, name, value, color=GRAY):
    f.rect(766, y, 150, 34, PALE[color], color, rx=4)
    f.text(776, y + 22, name, 13, INK, mono=True)
    f.text(928, y + 22, value, 13, INK, mono=True)


field(140, "irq_data", "irq=13 hwirq=33", GOLD)
field(180, "  .chip", "GICv3 (irq_chip)", ORANGE)
field(220, "handle_irq", "handle_fasteoi_irq", GREEN)
field(260, "depth", "0  (not disabled)")
field(300, "action", "first irqaction ↓", BLUE)
f.text(957, 364, "irq_chip：mask / unmask / eoi / set_type", 13, SOFT, "middle")
f.text(957, 386, "换一种控制器，只换这张表", 13, SOFT, "middle")


def action(x, name, fn, dev):
    f.rect(x, 430, 300, 112, WHITE, BLUE, rx=10, shadow=True)
    f.text(x + 150, 456, "irqaction", 14, BLUE, "middle", bold=True)
    for i, (k, v) in enumerate((("handler", fn), ("name", name), ("dev_id", dev))):
        f.text(x + 18, 482 + i * 22, k, 13, SOFT, mono=True)
        f.text(x + 108, 482 + i * 22, v, 13, INK, mono=True)


action(760, "uart-pl011", "pl011_int", "the port")
action(380, "irqwatch", "watch_handler", "&cookie")
f.line([(766, 317), (740, 317), (740, 414), (910, 414), (910, 428)], BLUE, head=True)
f.arrow(758, 486, 682, 486, BLUE, "next")
f.text(206, 478, "共享的线：", 14, INK, "middle")
f.text(206, 502, "链上每个处理函数都会被叫到", 14, RED, "middle")

f.footer("request_irq() 做的事，就是往这条链上挂一个 irqaction；dev_id 是摘它下来的凭据")
f.save(__file__, "ch22_numbers")
