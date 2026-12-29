import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "缺页像按需复印的活页册",
        "目录里登记了的页，等你翻到那一页才去复印")
# the reader and the binder
f.person(92, 190, BLUE)
f.text(92, 262, "读者（进程）", 15, anchor="middle", bold=True)
f.panel(180, 110, 300, 390, "你的活页册（页表）", PURPLE)
rows = [("第 1 页", "公用白纸", GRAY), ("第 2 页", "自己的复印件", GREEN),
        ("第 3 页", "空槽：还没印", RED), ("第 4 页", "和同桌共看（只读）", GOLD),
        ("第 5 页", "空槽：还没印", RED)]
for i, (n, s, c) in enumerate(rows):
    y = 158 + i * 62
    f.rect(204, y, 252, 48, PALE[c], c, rx=6)
    f.text(218, y + 30, n, 14, bold=True)
    f.text(440, y + 30, s, 14, anchor="end")
# the librarian
f.person(610, 190, PURPLE)
f.text(610, 262, "管理员（内核）", 15, anchor="middle", bold=True)
f.arrow(482, 300, 560, 300, RED, "翻到空槽")
f.arrow(560, 344, 482, 344, GREEN, "印好装上", dy=22)
f.panel(700, 110, 468, 180, "目录（VMA）", BLUE)
for i, s in enumerate(["第 1–3 页：草稿纸，可读可写", "第 4–5 页：《手册》里的两页",
                       "目录里没有的页码：直接轰出去"]):
    f.text(724, 170 + i * 34, s, 15)
f.panel(700, 320, 468, 180, "原件在哪", ORANGE)
for i, s in enumerate(["白纸：全馆只有一张，大家一起看", "书库里的原书（磁盘上的文件）",
                       "阅览室书架上的复印底稿（页缓存）"]):
    f.text(724, 380 + i * 34, s, 15)
f.arrow(662, 210, 698, 210, PURPLE)
f.arrow(662, 380, 698, 380, PURPLE)
f.footer("翻页的人不知道管理员跑了一趟；他只觉得这一页翻得慢了一点")
f.save(__file__, "ch15_binder")
