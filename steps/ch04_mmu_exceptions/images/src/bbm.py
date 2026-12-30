import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "换掉一个映射：先拆，清掉所有 CPU 的旧记忆，再装", "时间从左到右；写时复制把页框 A 换成页框 B 时的顺序（break-before-make）")

f.text(40, 176, "CPU 0（改页表）", 15, INK, bold=True)
f.text(40, 336, "CPU 1（同一进程的线程）", 15, INK, bold=True, fit=200)
f.line([(250, 210), (1160, 210)], LINE, 2, head=True)
f.line([(250, 370), (1160, 370)], LINE, 2, head=True)

steps = [(260, 150, "① 写 0", "项无效", RED), (420, 150, "② dsb ishst", "让 ① 可见", GRAY),
         (580, 170, "③ tlbi …is", "广播作废", ORANGE), (760, 150, "④ dsb ish", "等全部完成", GRAY),
         (920, 160, "⑤ 写新项", "指向 B", GREEN)]
for x, w, a, b, c in steps:
    f.box(x, 130, w - 14, 66, a, c, b, size=15)

f.box(260, 300, 300, 54, "TLB 里还是旧项：访问到 A", GOLD)
f.box(760, 300, 160, 54, "碰到就缺页", RED, "进内核等锁")
f.box(930, 300, 210, 54, "重走页表：访问到 B", GREEN)
f.arrow(660, 198, 660, 366, ORANGE)
f.text(672, 250, "硬件广播：不用发中断，", 13, ORANGE)
f.text(672, 270, "CPU 1 的旧项失效", 13, ORANGE)

f.line([(260, 400), (260, 414), (906, 414), (906, 400)], GRAY)
f.text(583, 436, "① 到 ⑤ 之间页表里没有这个映射：TLB 里没有旧项的访问会缺页", 14, INK, "middle")

f.panel(40, 456, 1120, 76, "", RED)
f.text(60, 486, "如果跳过 ①③，直接把 A 改成 B：有的 CPU 或同一个 CPU 的不同访问还在用 A，有的已经用 B。", 15, INK)
f.text(60, 514, "架构对这种情况不保证结果（可能读到混合的数据，或报 TLB 冲突异常）。", 15, INK)

f.footer("改权限可以直接改再 tlbi；换页框、换内存类型、换映射大小，必须先拆后装", h=46)
f.save(__file__, "ch04_bbm")
