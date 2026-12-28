import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "一个窗口，四种等法", "窗口＝临界区，一次只能办一个人；区别在于等的人盯着什么看")


def window(x, y, holder=PURPLE):
    f.rect(x, y, 90, 70, "#EEF2F7", GRAY, rx=6)
    f.text(x + 45, y + 18, "窗口", 13, SOFT, "middle")
    f.person(x + 45, y + 36, holder, 0.6)


def card(x, y, title, color):
    f.panel(x, y, 556, 220, title, color)


card(32, 92, "test-and-set：挤在门口抢", RED)
window(66, 150)
for i, (px, py) in enumerate([(220, 165), (258, 215), (292, 155), (330, 205)]):
    f.person(px, py, BLUE, 0.85)
    f.arrow(px - 20, py + 8, 160, 185 + i * 4, RED)
f.text(380, 172, "门一开，谁手快谁进", 14, INK)
f.text(380, 198, "不讲先来后到", 14, RED)
f.text(380, 224, "每次推门都打扰别人", 14, RED)

card(612, 92, "ticket：取号，看同一块叫号屏", GOLD)
window(646, 150)
f.rect(760, 138, 110, 40, INK, rx=6)
f.text(815, 165, "叫号 7", 17, WHITE, "middle", bold=True)
for i, n in enumerate((8, 9, 10)):
    px = 800 + i * 80
    f.person(px, 214, BLUE, 0.85)
    f.box(px - 18, 260, 36, 24, str(n), GOLD, size=13, mono=True)
    f.line([(px, 199), (828 + i * 6, 180)], GOLD, 1.5, dash="4 4", head=True)
f.text(960, 160, "先到先办", 14, GREEN)
f.text(796, 303, "号一变，所有人都抬头看屏", 14, RED)

card(32, 328, "MCS：排成一队，只看前面那个人", GREEN)
window(66, 390)
for i in range(4):
    px = 220 + i * 90
    f.person(px, 410, BLUE, 0.85)
    f.arrow(px - 24, 418, px - 62 if i else 162, 418, GREEN)
f.text(310, 490, "前面的人办完，回头拍一下后面的人", 14, INK, "middle")
f.text(310, 518, "每次交接只惊动一个人", 14, GREEN, "middle")

card(612, 328, "qspinlock：第一个站门边，再多才排队", PURPLE)
window(646, 390)
f.rect(752, 388, 62, 88, PALE[GOLD], GOLD, rx=6, dash="5 4")
f.person(783, 410, BLUE, 0.85)
f.text(783, 494, "候补位", 13, GOLD, "middle")
for i in range(3):
    px = 890 + i * 80
    f.person(px, 410, BLUE, 0.85)
    f.arrow(px - 24, 418, px - 54 if i else 820, 418, GREEN)
f.text(890, 528, "只有一个人等时，不用排队这套手续", 14, INK, "middle")

f.footer("锁从左上走到右下：先解决公平（取号），再解决打扰（排队），最后让两人抢的情况更省（候补位）")
f.save(__file__, "ch20_window")
