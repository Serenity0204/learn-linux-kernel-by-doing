import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "丢失的唤醒：先看、再睡，中间有一道缝", "时间从左向右；上一排是读者（CPU 0），下一排是写者（CPU 1）")


def lane(y, who, color):
    f.text(48, y + 27, who, 14, color, bold=True)
    f.line([(150, y + 22), (1150, y + 22)], LINE, 1.5, dash="4 6")


def step(x, y, w, label, color, sub=""):
    f.box(x, y, w, 44, label, color, sub, size=13, mono=False)


# wrong
f.rect(32, 92, 1136, 222, "#FFF5F6", RED, rx=12)
f.text(52, 118, "错：先检查条件，后设状态", 16, RED, bold=True)
lane(132, "读者", BLUE)
lane(206, "写者", PURPLE)
step(160, 132, 180, "① 看：没数据", BLUE)
step(360, 206, 150, "② 放入数据", PURPLE)
step(525, 206, 200, "③ wake_up()：没人睡", PURPLE)
step(745, 132, 190, "④ 状态 = 睡眠", RED)
step(950, 132, 190, "⑤ schedule()", RED)
f.rect(360, 132, 365, 44, PALE[GOLD], GOLD, rx=6, dash="5 4")
f.text(542, 159, "缝：读者还以为没数据", 13, INK, "middle")
f.text(1045, 202, "永远睡下去", 15, RED, "middle", bold=True)
f.text(600, 290, "数据已经在那里，唤醒也发过了，只是发给了一个还没睡的人", 14, INK, "middle")

# right
f.rect(32, 332, 1136, 232, "#F2FCF8", GREEN, rx=12)
f.text(52, 358, "对：先设状态（并挂进队列），后检查条件", 16, GREEN, bold=True)
lane(372, "读者", BLUE)
lane(446, "写者", PURPLE)
step(160, 372, 190, "① 进队列，状态 = 睡眠", GREEN)
step(365, 372, 150, "② 看：没数据", BLUE)
step(530, 446, 140, "③ 放入数据", PURPLE)
step(685, 446, 200, "④ wake_up()", PURPLE)
step(900, 372, 240, "⑤ schedule() 立刻返回", GREEN)
f.arrow(785, 444, 785, 398, GREEN)
f.line([(785, 398), (898, 398)], GREEN, head=True)
f.text(775, 392, "把状态改回 RUNNING", 13, GREEN, "end")
f.text(600, 540, "唤醒落在缝里也没事：它改掉了状态，schedule() 不会让读者睡着；醒来后再看一次条件", 14, INK, "middle")

f.footer("顺序：登记 → 设状态 → 检查 → 睡。写者的顺序：改条件 → wake_up")
f.save(__file__, "ch08_lost_wakeup")
