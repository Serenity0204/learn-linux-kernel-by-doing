import _common  # noqa: F401
from draw import *

f = Fig(1200, 650, "电平中断＋线程：为什么要 IRQF_ONESHOT", "设备只在线程里才被安抚下来时，线一直是高的")


def wave(y, points, color):
    f.line([(x, y - 40 * v) for x, v in points], color, 3)


f.text(32, 120, "没有 ONESHOT（假设内核放行）", 16, RED, bold=True)
f.text(40, 176, "中断线", 14, ORANGE)
wave(190, [(150, 0), (220, 0), (220, 1), (1130, 1)], ORANGE)
f.text(40, 230, "CPU", 14, PURPLE)
x = 220
while x < 1100:
    f.rect(x, 210, 34, 30, PALE[RED], RED, rx=3)
    f.text(x + 17, 230, "硬", 13, INK, "middle")
    x += 44
f.text(660, 268, "硬处理只唤醒线程就返回 → 线还是高的 → 立刻又进来。线程永远排不上。", 14, RED, "middle")

f.line([(32, 290), (1168, 290)], LINE, 1.5)
f.text(32, 326, "有 ONESHOT", 16, GREEN, bold=True)
f.text(40, 382, "中断线", 14, ORANGE)
wave(396, [(150, 0), (220, 0), (220, 1), (800, 1), (800, 0), (1130, 0)], ORANGE)
f.text(40, 436, "屏蔽位", 14, GOLD)
f.rect(262, 418, 620, 26, PALE[GOLD], GOLD, rx=4)
f.text(572, 436, "GIC 里这一号被 mask：线再高也不送", 13, INK, "middle")
f.text(40, 488, "CPU", 14, PURPLE)
f.rect(222, 468, 40, 30, PALE[PURPLE], PURPLE, rx=3)
f.text(242, 488, "硬", 13, INK, "middle")
f.rect(266, 468, 130, 30, PALE[GRAY], GRAY, rx=3)
f.text(331, 488, "别的任务", 13, INK, "middle")
f.rect(400, 468, 478, 30, PALE[GREEN], GREEN, rx=3)
f.text(639, 488, "irq/N-xxx 线程：可以睡，慢慢读设备、应答", 13, INK, "middle")
f.rect(882, 468, 248, 30, PALE[GRAY], GRAY, rx=3)
f.text(1006, 488, "别的任务", 13, INK, "middle")
f.line([(800, 360), (800, 466)], GREEN, 1.6, dash="4 4")
f.text(812, 366, "应答设备，线落下", 13, GREEN)
f.line([(880, 446), (880, 516)], GOLD, 1.6, dash="4 4")
f.text(880, 534, "thread_fn 返回后才 unmask", 13, GOLD, "middle")

f.footer("ONESHOT＝硬处理返回后先别开这一号，等线程做完；共享这条线的其他设备也一起等")
f.save(__file__, "ch22_oneshot")
