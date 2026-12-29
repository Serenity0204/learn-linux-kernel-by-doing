import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "软中断什么时候跑：硬中断返回时顺手做，做不完交给 ksoftirqd", "一个 CPU 上的时间线，从左往右；长度只是示意")


def bar(y, x, w, color, label, sub=""):
    f.box(x, y, w, 52, label, color, sub=sub, size=14)


f.text(32, 120, "平常：做得完", 16, GREEN, bold=True)
bar(136, 32, 150, BLUE, "任务 A")
bar(136, 186, 120, RED, "硬中断", "关中断")
bar(136, 310, 300, GOLD, "软中断", "开中断，一轮轮做")
bar(136, 614, 160, BLUE, "任务 A")
f.arrow(246, 236, 246, 194, RED)
f.text(246, 254, "raise：置一位", 13, RED, "middle")
f.arrow(330, 236, 330, 194, GOLD)
f.text(400, 254, "irq_exit 看到有位", 13, GOLD, "middle")
f.text(800, 160, "做完了，接着跑被打断的任务", 14, INK)
f.text(800, 182, "任务 A 不知道自己被借用过", 14, SOFT)

f.text(32, 306, "忙时：一直有新活进来", 16, RED, bold=True)
bar(322, 32, 100, BLUE, "任务 A")
bar(322, 136, 70, RED, "硬中断")
x = 210
for i in range(4):
    bar(322, x, 92, GOLD, f"第 {i + 1} 轮" if i < 3 else "…")
    x += 96
bar(322, x, 110, GOLD, "最多 10 轮")
bar(322, x + 114, 120, BLUE, "任务 A")
bar(322, x + 238, 200, PURPLE, "ksoftirqd", "普通线程，和别人一起排队")
f.line([(210, 392), (210, 404), (700, 404), (700, 392)], RED, 2)
f.text(455, 424, "停下的条件：超过 2 ms、超过 10 轮、或该换任务了", 14, RED, "middle")
f.arrow(760, 430, 850, 382, PURPLE)
f.text(690, 450, "还有没做的 → 唤醒 ksoftirqd", 14, PURPLE)

f.rect(32, 472, 1136, 54, "#F5F3FF", PURPLE)
f.text(52, 505, "另外两个入口：进程代码执行 local_bh_enable() 时顺手处理；在中断外 raise 时直接唤醒 ksoftirqd", 14, INK)

f.footer("软中断借用被打断者的时间：快，但会抢走别人的 CPU；设上限并交给线程，是为了不饿死用户进程")
f.save(__file__, "ch23_softirq")
