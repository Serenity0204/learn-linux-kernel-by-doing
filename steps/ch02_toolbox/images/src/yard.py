import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "进内核这个工地，先认五样东西", "从左到右：找得到地方、听得懂行话、用现成零件、过验收、把改动交上去")


def station(x, title, color, lines, under):
    f.panel(x, 100, 212, 380, title, color)
    for i, s in enumerate(lines):
        f.text(x + 106, 320 + i * 26, s, 13, INK, "middle", mono=True, fit=200)
    f.rect(x + 12, 422, 188, 42, PALE[color], color, rx=8)
    f.text(x + 106, 448, under, 13, INK, "middle", fit=180)


station(30, "工地地图", GRAY, ["git grep", "cscope / clangd", "git log -S"], "第 3 节")
f.rect(70, 160, 132, 110, PALE[GOLD], GOLD, rx=4)
f.line([(80, 250), (110, 200), (140, 225), (190, 172)], GOLD, 2.5, dash="5 4")
f.circle(190, 172, 7, RED)
f.circle(80, 250, 7, GREEN)

station(262, "行话手册", PURPLE, ["typeof  ({ })", "container_of", "ERR_PTR  goto"], "第 4、5 节")
for i in range(3):
    f.rect(316 + i * 34, 165 + i * 4, 30, 100 - i * 4, PALE[PURPLE], PURPLE, rx=3)
    f.line([(321 + i * 34, 182 + i * 4), (341 + i * 34, 182 + i * 4)], PURPLE, 2)

station(494, "标准零件架", GREEN, ["list  hlist", "rbtree", "kfifo"], "第 6—9 节")
for j, y in enumerate((172, 214, 256)):
    f.line([(520, y + 16), (680, y + 16)], GRAY, 4)
    if j == 0:
        for i in range(4):
            f.rect(528 + i * 38, y - 8, 26, 20, PALE[GREEN], GREEN, rx=3)
            if i < 3:
                f.line([(554 + i * 38, y + 2), (566 + i * 38, y + 2)], GREEN, 2, head=True)
    elif j == 1:
        for x2, y2 in ((600, y - 8), (568, y + 8), (632, y + 8)):
            f.circle(x2, y2, 7, PALE[GREEN], GREEN)
        f.line([(594, y - 5), (574, y + 4)], GREEN, 1.8)
        f.line([(606, y - 5), (626, y + 4)], GREEN, 1.8)
    else:
        f.circle(600, y - 2, 15, PALE[GREEN], GREEN)
        f.circle(600, y - 2, 6, WHITE, GREEN)

station(726, "验收员", ORANGE, ["checkpatch.pl", "sparse  W=1", "KUnit"], "第 10 节")
f.person(832, 190, ORANGE, 1.1)
f.rect(860, 200, 46, 60, WHITE, INK, rx=4)
for i in range(3):
    f.line([(867, 214 + i * 14), (874, 220 + i * 14), (898, 208 + i * 14)], GREEN, 2)

station(958, "图纸寄送处", BLUE, ["format-patch", "get_maintainer", "send-email"], "第 11 节")
for i in range(3):
    y = 162 + i * 38
    f.rect(1018 + i * 6, y, 92, 30, PALE[BLUE], BLUE, rx=3)
    f.line([(1018 + i * 6, y), (1064 + i * 6, y + 17), (1110 + i * 6, y)], BLUE, 1.5)

for x in (243, 475, 707, 939):
    f.arrow(x, 290, x + 18, 290, INK)
f.footer("写内核代码难的常常不是语法，而是不认识路、零件和规矩")
f.save(__file__, "ch02_yard")
