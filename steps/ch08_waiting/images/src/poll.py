import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "poll() 盯三个设备：挂三个钩子，睡一次", "钩子由驱动的 .poll 调 poll_wait() 挂上；睡觉的是 poll 系统调用本身")

f.rect(32, 96, 250, 428, PALE[BLUE], rx=14)
f.text(157, 124, "进程", 16, BLUE, "middle", bold=True)
f.person(157, 182, BLUE, 1.4)
f.text(157, 270, "poll(fds, 3, -1)", 14, INK, "middle", mono=True)
for i, (s, c) in enumerate((("fd 3  POLLIN ?", GRAY), ("fd 4  POLLIN !", GREEN), ("fd 5  POLLIN ?", GRAY))):
    f.box(54, 296 + 52 * i, 206, 40, s, c, size=14, mono=True)
f.text(157, 484, "返回 1，只有 fd 4 的", 13, SOFT, "middle")
f.text(157, 504, "revents 不为 0", 13, SOFT, "middle")

ys = [120, 262, 404]
for i, (name, has) in enumerate((("键盘", False), ("串口", True), ("传感器", False))):
    y = ys[i]
    c = GREEN if has else GRAY
    f.rect(930, y, 238, 110, WHITE, c, rx=12, shadow=True)
    f.text(1049, y + 30, name + "驱动", 15, INK, "middle", bold=True)
    f.cells(956, y + 50, 38, 34, [("A", GREEN) if has else "", ("B", GREEN) if has else "", "", "", ""], GRAY)
    f.text(1049, y + 102, "缓冲区", 12, SOFT, "middle")
    # wait queue rail with a hook
    f.line([(640, y + 55), (880, y + 55)], PURPLE, 5)
    f.text(760, y + 36, "这个设备的等待队列", 13, PURPLE, "middle")
    f.line([(880, y + 55), (926, y + 55)], PURPLE, 2)
    f.circle(690, y + 74, 12, PALE[c], c)
    f.line([(690, y + 55), (690, y + 62)], c, 3)
    f.line([(678, y + 76), (550, y + 76), (480, 317)], c, 2.2, dash=None if has else "6 5")

f.rect(360, 270, 150, 96, PALE[PURPLE], PURPLE, rx=12)
f.text(435, 298, "do_poll()", 15, INK, "middle", bold=True, mono=True)
f.text(435, 324, "一个任务", 13, INK, "middle")
f.text(435, 346, "三个钩子", 13, INK, "middle")
f.arrow(286, 317, 356, 317, BLUE)
f.text(300, 498, "① 第一圈：逐个调 .poll，挂钩子并看现状", 14, INK)
f.text(300, 520, "② 都没好就睡；被叫醒后再问一圈", 14, INK)

f.footer("poll_wait() 不睡觉，它只是说：「这个队列有动静时叫我」")
f.save(__file__, "ch08_poll")
