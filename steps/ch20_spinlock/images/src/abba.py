import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "AB-BA：没撞上，lockdep 也能看出来", "左：真的撞上时的样子；右：lockdep 只记“拿着谁的时候又拿了谁”")


def lock(x, y, name, color):
    f.raw(f'<path d="M{x-18} {y} v-16 a18 18 0 0 1 36 0 v16" fill="none" stroke="{color}" stroke-width="7"/>')
    f.rect(x - 32, y - 2, 64, 50, color, rx=8)
    f.text(x, y + 30, name, 22, WHITE, "middle", bold=True)


f.panel(32, 92, 556, 392, "撞上了：两边都转圈", RED)
f.person(110, 232, BLUE)
f.text(110, 300, "CPU0", 15, BLUE, "middle", bold=True)
f.person(510, 232, PURPLE)
f.text(510, 300, "CPU1", 15, PURPLE, "middle", bold=True)
lock(310, 170, "A", BLUE)
lock(310, 350, "B", PURPLE)
f.arrow(136, 224, 272, 190, GREEN)
f.text(190, 188, "① 拿着", 14, GREEN, "middle")
f.arrow(484, 270, 348, 372, GREEN)
f.text(456, 344, "② 拿着", 14, GREEN, "middle")
f.arrow(136, 270, 272, 372, RED, dash="7 5")
f.text(176, 344, "③ 等", 14, RED, "middle")
f.arrow(484, 224, 348, 190, RED, dash="7 5")
f.text(428, 188, "④ 等", 14, RED, "middle")
f.text(310, 452, "要时机刚好才发生，测试常常碰不到", 14, INK, "middle")

f.panel(612, 92, 556, 392, "lockdep 的依赖图：出现环就报", PURPLE)
lock(740, 260, "A", BLUE)
lock(1040, 260, "B", PURPLE)
f.line([(770, 244), (830, 190), (950, 190), (1010, 244)], GREEN, 3, head=True)
f.text(890, 176, "周一早上：拿着 A 拿 B", 14, GREEN, "middle")
f.line([(1010, 312), (950, 366), (830, 366), (770, 312)], RED, 3, head=True)
f.text(890, 394, "一小时后：拿着 B 拿 A", 14, RED, "middle")
f.text(890, 282, "A → B → A", 18, RED, "middle", bold=True, mono=True)
f.text(890, 452, "两条路径先后各走一次就够了", 14, INK, "middle")

f.footer("规矩：所有代码按同一个顺序拿锁；节点是锁类（lock class），不是某一把锁")
f.save(__file__, "ch20_abba")
