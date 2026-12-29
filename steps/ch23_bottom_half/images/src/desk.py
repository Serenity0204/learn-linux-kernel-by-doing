import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "前台接铃只记一笔，活分给后面三种帮手", "硬中断要快；剩下的按「急不急、会不会睡」分给不同的人")

# the front desk
f.panel(32, 100, 290, 420, "前台：硬中断", RED)
f.person(175, 180, RED, 1.2)
f.rect(70, 250, 214, 70, PALE[ORANGE], ORANGE)
f.circle(105, 285, 16, ORANGE, label="铃")
f.text(130, 291, "响了：先说「收到」", 14)
for i, s in enumerate(("应答设备", "抄下要紧的数", "写张条子，递出去", "几微秒就回来接铃")):
    f.text(70, 358 + i * 32, "· " + s, 14)
f.text(70, 498, "这时别的铃进不来", 14, RED)

# softirq: the clerk at the desk
f.panel(350, 100, 250, 420, "手边的托盘：软中断", GOLD)
for i, s in enumerate(("网络收包", "定时器到点", "tasklet 的条子")):
    y = 170 + i * 62
    f.raw(f'<g transform="rotate({(-3, 2, -1)[i]} 475 {y + 22})">')
    f.rect(385, y, 180, 46, "#FFF4C2", GOLD, rx=3, shadow=True)
    f.text(475, y + 29, s, 15, INK, "middle")
    f.raw("</g>")
f.text(475, 388, "前台放下铃立刻自己办", 14, INK, "middle")
f.text(475, 420, "不能离开柜台去等东西", 14, RED, "middle")
f.text(475, 452, "条子太多就叫替班", 14, INK, "middle")
f.text(475, 484, "（ksoftirqd 线程）", 14, SOFT, "middle")

# workqueue: the back office
f.panel(628, 100, 310, 420, "后勤部：workqueue", GREEN)
for i, (x, s) in enumerate(((690, "忙"), (783, "等货中"), (876, "忙"))):
    f.person(x, 190, GREEN if s != "等货中" else GRAY, 1.0)
    f.text(x, 262, s, 14, GRAY if s == "等货中" else GREEN, "middle")
f.text(783, 310, "kworker：真正的员工（线程）", 14, INK, "middle")
f.box(654, 330, 258, 44, "任务单排队", GREEN, size=14)
f.text(783, 408, "可以睡、可以等锁、可以分配内存", 14, GREEN, "middle")
f.text(783, 440, "一个人睡下，再叫一个人顶上", 14, INK, "middle")
f.text(783, 474, "派活要换人，慢一点", 14, SOFT, "middle")

# alarm clocks
f.panel(966, 100, 202, 420, "闹钟：定时器", BLUE)
for y, name, sub, color in ((165, "普通闹钟", "timer_list", BLUE), (330, "秒表", "hrtimer", PURPLE)):
    f.circle(1067, y + 45, 38, WHITE, color)
    f.line([(1067, y + 45), (1067, y + 18)], color, 3)
    f.line([(1067, y + 45), (1087, y + 55)], color, 3)
    f.text(1067, y + 108, name, 15, color, "middle", bold=True)
    f.text(1067, y + 130, sub, 13, SOFT, "middle", mono=True)
f.text(1067, 498, "到点也只递条子", 14, INK, "middle")

f.footer("接铃的人不能睡，托盘里的条子也不能睡；要睡的活必须交给后勤部（线程）")
f.save(__file__, "ch23_desk")
