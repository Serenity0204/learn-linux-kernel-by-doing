import _common  # noqa: F401
from draw import *

f = Fig(1200, 690, "卸载时的竞争：work 又把定时器装上了", "timer 回调排一个 work，work 干完又 mod_timer：两边互相启动")


def col(x, title, color, steps):
    f.panel(x, 96, 552, 486, title, color)
    f.text(x + 30, 150, "CPU 0：rmmod", 14, PURPLE, bold=True)
    f.text(x + 292, 150, "CPU 1：kworker", 14, BLUE, bold=True)
    f.line([(x + 276, 138), (x + 276, 566)], LINE, 2, dash="4 4")
    for side, y, text, c in steps:
        sx = x + 20 if side == 0 else x + 286
        f.box(sx, y, 246, 44, text, c, size=13, mono=text.isascii())


col(32, "错：timer_delete_sync 再 cancel_work_sync", RED, (
    (1, 166, "work 正在睡 msleep", BLUE),
    (0, 218, "timer_delete_sync(&t)", PURPLE),
    (0, 270, "cancel_work_sync(&w)", PURPLE),
    (1, 322, "mod_timer(&t, ...)", RED),
    (1, 374, "work 返回", BLUE),
    (0, 426, "模块内存被释放", GRAY),
    (1, 478, "定时器到点，跳进空地", RED),
))
f.text(308, 556, "→ Unable to handle kernel paging request", 13, RED, "middle")

col(616, "对：timer_shutdown_sync 先", GREEN, (
    (1, 166, "work 正在睡 msleep", BLUE),
    (0, 218, "timer_shutdown_sync(&t)", GREEN),
    (0, 270, "cancel_work_sync(&w)", PURPLE),
    (1, 322, "mod_timer 被悄悄忽略", GREEN),
    (1, 374, "work 返回", BLUE),
    (0, 426, "cancel 返回", PURPLE),
    (0, 478, "安全释放", GREEN),
))
f.text(892, 556, "定时器永远装不回去了", 13, GREEN, "middle")

f.footer("先关掉能重新启动别人的那一端（shutdown 之后 mod_timer 无效），再等另一端结束")
f.save(__file__, "ch23_race")
