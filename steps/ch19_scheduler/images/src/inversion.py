import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "优先级反转：H 被和锁无关的 M 挡住", "同一个 CPU，SCHED_FIFO：H=30，M=20，L=10。横轴是时间（毫秒，示意）")

L, M, H = GRAY, GOLD, BLUE


def bar(x0, x1, y, c, label=""):
    f.rect(x0, y, x1 - x0, 30, PALE[c], c, rx=5)
    if label:
        f.text((x0 + x1) / 2, y + 20, label, 13, INK, "middle", fit=x1 - x0 - 6)


def block(x0, x1, y):
    f.line([(x0, y + 15), (x1, y + 15)], RED, dash="5 5")


def lane(y0, title, color):
    f.panel(32, y0, 1136, 206, "", color)
    f.text(52, y0 + 30, title, 16, color, bold=True)
    for i, n in enumerate(("H", "M", "L")):
        f.text(60, y0 + 70 + i * 40, n, 16, INK, bold=True)


lane(90, "普通互斥锁：H 等了约 350 ms", RED)
y = 140
bar(110, 190, y + 80, L, "持锁")
bar(190, 215, y, H, "")
block(215, 905, y)
bar(215, 795, y + 40, M, "M 占着 CPU 约 300 ms（不碰锁）")
bar(795, 885, y + 80, L, "放锁")
bar(905, 970, y, H, "拿到")
f.text(250, y + 98, "L 被 M 抢走，锁放不掉", 13, RED)

lane(312, "优先级继承：H 只等 L 的临界区，约 50 ms", GREEN)
y = 362
bar(110, 190, y + 80, L, "持锁")
bar(190, 215, y, H, "")
block(215, 310, y)
bar(215, 310, y + 80, H, "L 借用 30")
bar(310, 380, y, H, "拿到")
bar(380, 960, y + 40, M, "M 之后才运行")
f.text(392, y + 98, "rt_mutex_setprio()：放锁后优先级降回 10", 13, GREEN)

f.footer("锁的持有者决定了等待者要等多久。让持有者继承最高等待者的优先级，M 就插不进来。")
f.save(__file__, "ch19_inversion")
