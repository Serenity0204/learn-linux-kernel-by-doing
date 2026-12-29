from _common import *

f = Fig(1200, 620, "一座仓库，五种查错办法", "内核内存像一排排货位：错法不同，请的人也不同")
# the shelves
f.panel(32, 92, 770, 270, "仓库（内核内存）", PURPLE)
xs = [56, 200, 344, 488, 632]
for i, x in enumerate(xs):
    f.rect(x, 150, 10, 90, PALE[RED], RED, rx=3, sw=1.4)
    f.box(x + 14, 150, 110, 90, "货位 %d" % (i + 1), [PURPLE, PURPLE, GRAY, PURPLE, ORANGE][i],
          ["在用", "在用", "刚退还", "在用", "抽中的特殊货位"][i])
f.rect(776, 150, 10, 90, PALE[RED], RED, rx=3, sw=1.4)
f.text(56, 268, "红色隔条 = 红区（redzone）：货位之间谁都不许碰", 13, RED)
f.text(56, 292, "“刚退还”的货位先扣在暂扣区，不马上给别人 = 隔离区（quarantine）", 13, GRAY)
f.text(56, 316, "特殊货位四周是上锁的空房，一碰就报警 = KFENCE 的守护页", 13, ORANGE)
f.text(56, 340, "大量货位在用，却没有一张单子指向它 = 泄漏", 13, GOLD)

rows = [
    (GREEN, "门口保安（KASAN）", "每次进出都查通行图，当场拦下"),
    (BLUE, "收货质检（slab_debug）", "退货时查封条和填充物，事后发现"),
    (ORANGE, "抽查员（KFENCE）", "几万件里挑一件严查，开销极小"),
    (GOLD, "盘点员（kmemleak）", "顺着所有单据找，找不到主人的就是丢了"),
    (PURPLE, "调度本（lockdep）", "记下每个人拿钥匙的先后，发现能互相卡住"),
]
for i, (c, name, what) in enumerate(rows):
    y = 96 + i * 82
    f.person(850, y + 20, c, 0.75)
    f.text(882, y + 24, name, 15, c, bold=True)
    f.text(882, y + 48, what, 12, SOFT)

f.text(40, 400, "钥匙柜（锁）", 15, bold=True)
f.cells(40, 416, 130, 40, [("账户锁 A", PURPLE), ("账户锁 B", PURPLE), ("统计锁", PURPLE)], size=14, mono=False)
f.text(40, 488, "甲拿着 A 等 B，乙拿着 B 等 A，两人都走不了（死锁）。调度本不等他们撞上。", 14)
f.footer("工具分两类：盯每一次访问的很贵但当场抓；抽查和事后对账的便宜，但会漏或离现场很远。")
f.save(__file__, "ch17_scene")
