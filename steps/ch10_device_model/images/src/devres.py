import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "devres：probe 里借的东西记在一个账本上，解绑时倒着还",
        "devm_ 开头的函数：成功一次，账本上多一笔")
steps = [("devm_kzalloc()", "内存"), ("devm_platform_ioremap_resource()", "寄存器映射"),
         ("devm_gpiod_get()", "GPIO"), ("devm_request_irq()", "中断")]
f.text(250, 112, "probe 从上往下借", 16, BLUE, "middle", bold=True)
f.text(640, 112, "账本（一个栈）", 16, GOLD, "middle", bold=True)
f.text(975, 112, "从下往上还", 16, GREEN, "middle", bold=True)
undo = ["4  释放内存", "3  解除映射", "2  归还 GPIO", "1  释放中断"]
for i, (call, what) in enumerate(steps):
    y = 132 + i * 70
    f.box(60, y, 380, 52, call, BLUE, mono=True, size=14)
    f.arrow(440, y + 26, 508, y + 26, BLUE)
    f.box(510, y, 260, 52, what, GOLD)
    f.arrow(770, y + 26, 840, y + 26, GREEN)
    f.box(842, y, 240, 52, undo[i], GREEN)
f.arrow(1130, 390, 1130, 140, GREEN)
f.text(600, 440, "两种时候清账：probe 返回错误；remove() 返回之后", 15, INK, "middle")
f.footer("后借的先还：中断处理函数还在用寄存器和内存时，它们一定还在。")
f.save(__file__, "ch10_devres")
