import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "一份数据，三个索引", "每条记录只分配一次；三套指针都嵌在记录自己身上")
xs = {"bob": 190, "alice": 440, "carol": 690, "dave": 940}
score = {"bob": 70, "alice": 90, "carol": 55, "dave": 70}
Y = 300
for n, x in xs.items():
    f.panel(x, Y, 150, 112, "", INK)
    f.text(x + 75, Y + 24, f"{n}  {score[n]}", 15, INK, "middle", bold=True)
    for i, (label, c) in enumerate((("node", GREEN), ("hnode", BLUE), ("rb", PURPLE))):
        f.rect(x + 10, Y + 36 + i * 24, 130, 21, PALE[c], c, rx=4, sw=1.2)
        f.text(x + 75, Y + 51 + i * 24, label, 13, INK, "middle", mono=True)

# list: along the top
f.box(36, 118, 96, 40, "list", GREEN, mono=True)
f.line([(132, 138), (210, 138), (210, Y - 4)], GREEN, head=True)
for a, b in (("bob", "alice"), ("alice", "carol"), ("carol", "dave")):
    y = Y + 46
    f.arrow(xs[a] + 152, y, xs[b] - 2, y, GREEN, both=True)
f.text(230, 112, "链表：插入顺序 bob → alice → carol → dave（双向，首尾经表头成环）", 14, GREEN)

# hash buckets: the two names in one bucket are only an illustration
for i, b in enumerate((0, 1, 2)):
    f.box(36, 190 + i * 34, 62, 30, f"[{b}]", BLUE, mono=True, size=13)
f.line([(98, 205), (170, 205), (170, Y + 70), (xs["bob"] - 2, Y + 70)], BLUE, head=True)
f.line([(98, 239), (362, 239), (362, Y + 70), (xs["alice"] - 2, Y + 70)], BLUE, head=True)
f.line([(98, 273), (620, 273), (620, Y + 70), (xs["carol"] - 2, Y + 70)], BLUE, head=True)
f.arrow(xs["carol"] + 152, Y + 70, xs["dave"] - 2, Y + 70, BLUE)
f.text(420, 214, "哈希表：按名字分桶；同一桶里串成 hlist", 14, BLUE)
f.text(420, 236, "（桶号只是示意）", 12, SOFT)

# the tree: by score, drawn below
pos = {"bob": (600, 462), "carol": (420, 514), "alice": (780, 514), "dave": (660, 560)}
for a, b in (("bob", "carol"), ("bob", "alice"), ("alice", "dave")):
    f.line([pos[a], pos[b]], PURPLE, 2.2)
for n, (x, y) in pos.items():
    f.rect(x - 55, y - 17, 110, 34, PALE[PURPLE], PURPLE, rx=17)
    f.text(x, y + 5, f"{score[n]} {n}", 14, INK, "middle")
f.text(900, 468, "红黑树：按（分数，名字）排序", 14, PURPLE)
f.text(900, 492, "中序遍历就是排名", 14, PURPLE)
f.text(260, 446, "下面画的是同样四条记录的 rb 成员", 13, SOFT, "middle")
f.footer("删掉一条记录：三个索引都要摘下来，最后才能 kfree")
f.save(__file__, "ch02_indexes")
