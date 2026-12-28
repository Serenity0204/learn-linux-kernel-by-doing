import _common  # noqa: F401
from draw import *

f = Fig(1200, 600, "餐厅拼桌：内核怎样发放连续的页",
        "16 张小桌排成一排；客人只能要 1、2、4、8、16 张连在一起的桌子，起点必须是张数的整数倍")


def table(x, color, label):
    f.rect(x, 250, 54, 40, PALE[color], color, rx=5)
    f.line([(x + 12, 290), (x + 12, 306)], color)
    f.line([(x + 42, 290), (x + 42, 306)], color)
    f.text(x + 27, 275, label, 14, INK, "middle", mono=True)


def guest(x, color):
    f.person(x, 214, color, 0.7)


# the head waiter and the book
f.panel(32, 100, 330, 118, "领班的空桌本（free_area）", GOLD)
for i, s in enumerate(("1 张桌：1 号", "2 张桌：2 号起", "4 张桌：4 号起", "8 张桌：8 号起")):
    f.text(52 + (i % 2) * 160, 160 + (i // 2) * 30, s, 14)
f.person(402, 152, GOLD, 1.0)

x0, w = 62, 67
for i in range(16):
    color = PURPLE if i == 0 else GREEN
    table(x0 + i * w, color, str(i))
guest(x0 + 27, PURPLE)
for a, n, s, c in ((0, 1, "1 张", PURPLE), (1, 1, "空 1", GREEN), (2, 2, "空 2", GREEN),
                   (4, 4, "空 4 张", GREEN), (8, 8, "空 8 张", GREEN)):
    left, right = x0 + a * w, x0 + (a + n) * w - 13
    f.line([(left, 318), (left, 328), (right, 328), (right, 318)], c)
    f.text((left + right) / 2, 348, s, 14, c, "middle", bold=True)

f.panel(32, 374, 556, 130, "来了一位客人，只要 1 张", PURPLE)
f.text(52, 432, "没有单桌：把 16 张对半拆，8 张记到本子上；", 14)
f.text(52, 458, "剩下的 8 张再对半拆……直到手里正好 1 张。", 14)
f.text(52, 484, "拆出来的另一半，就是它的“伙伴”。", 14, PURPLE)
f.panel(612, 374, 556, 130, "客人走了", GREEN)
f.text(632, 432, "只看一张桌：伙伴那一半（桌号 XOR 张数）。", 14)
f.text(632, 458, "伙伴也整块空着，就拼回去，再看更大的伙伴；", 14)
f.text(632, 484, "伙伴有人，就停下，记到本子上。", 14, GREEN)
f.footer("拆和拼都只对半进行，所以找“能和谁拼”只要算一次异或，不用搜索整排桌子")
f.save(__file__, "ch12_tables")
