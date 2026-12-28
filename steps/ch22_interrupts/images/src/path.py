import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "一次中断走过的台阶", "从左到右是时间；越往下，离硬件越远、离你的代码越近")

steps = [
    ("向量表", "el1h_64_irq", "保存寄存器", ORANGE),
    ("进硬中断", "irq_enter_rcu", "换到中断栈", PURPLE),
    ("问 GIC", "gic_handle_irq", "读 ICC_IAR1 → 33", ORANGE),
    ("查号", "generic_handle_domain_irq", "33 → irq_desc", PURPLE),
    ("流控", "handle_fasteoi_irq", "锁 desc、记数", PURPLE),
    ("你的代码", "action->handler()", "应答设备", GREEN),
]
for i, (title, fn, what, c) in enumerate(steps):
    x, y = 32 + i * 118, 100 + i * 62
    f.rect(x, y, 250 if i == 3 else 230, 56, PALE[c], c, rx=8)
    f.text(x + 12, y + 22, title, 14, c, bold=True)
    f.text(x + 12, y + 44, fn, 13, INK, mono=True)
    f.text(x + (250 if i == 3 else 230) - 10, y + 22, what, 12, SOFT, "end")
    if i:
        f.line([(x - 40, y - 6), (x - 40, y + 28), (x - 2, y + 28)], GRAY, head=True)

f.text(800, 122, "回去的路", 16, INK, bold=True)
back = [
    ("① 写 ICC_EOIR1：这个号处理完了", ORANGE),
    ("② irq_exit_rcu：有 softirq 就先做", GOLD),
    ("③ 需要换任务吗？这里可以抢占", RED),
    ("④ 恢复寄存器，eret", ORANGE),
]
for i, (s, c) in enumerate(back):
    f.box(800, 140 + i * 56, 360, 42, s, c, size=14)
    if i:
        f.arrow(980, 140 + i * 56 - 14, 980, 140 + i * 56 - 1, GRAY)
f.line([(854, 438), (920, 438), (920, 352)], GREEN, 2.2, head=True)
f.text(930, 412, "处理函数返回", 13, GREEN)

f.line([(40, 504), (1150, 504)], INK, 2, head=True)
f.rect(40, 514, 150, 24, PALE[BLUE], BLUE)
f.text(115, 531, "原来的任务", 13, INK, "middle")
f.rect(190, 514, 640, 24, PALE[RED], RED)
f.text(510, 531, "本 CPU 中断一直关着（硬中断上下文）：不能睡", 13, INK, "middle")
f.rect(830, 514, 160, 24, PALE[GOLD], GOLD)
f.text(910, 531, "softirq（开中断）", 13, INK, "middle")
f.rect(990, 514, 150, 24, PALE[BLUE], BLUE)
f.text(1065, 531, "原任务或别人", 13, INK, "middle")

f.footer("处理函数每多花 1 µs，本 CPU 上别的中断就晚 1 µs")
f.save(__file__, "ch22_path")
