from _common import *

f = Fig(1200, 620, "kmemleak：从根出发，顺着“看起来像指针”的值走", "走不到的对象就报泄漏；它只认内核虚拟地址")
f.panel(32, 92, 250, 420, "根（扫描起点）", GRAY)
for i, s in enumerate(["模块和内核的 .data/.bss", "每个任务的内核栈", "每 CPU 变量", "struct page 数组"]):
    f.box(48, 140 + i * 86, 218, 56, s, GRAY, size=13)


def obj(x, y, s, sub, c):
    f.box(x, y, 210, 62, s, c, sub, size=15)


obj(380, 130, "A：链表头指着", "扫到指针，变灰再扫内容", GREEN)
obj(680, 130, "B：A 里指着", "通过 A 找到", GREEN)
obj(380, 250, "C：值是 p+40", "指到对象内部也算数", GREEN)
obj(380, 370, "D：指针丢了", "没有任何值落在它里面", RED)
obj(680, 370, "E：其实还在用", "值不像指向它：误报", GOLD)

f.arrow(266, 168, 378, 160, GREEN)
f.arrow(590, 161, 678, 161, GREEN)
f.arrow(266, 254, 378, 278, GREEN)
f.line([(785, 194), (785, 368)], GOLD, dash="6 5", head=True)
f.text(797, 286, "只记了物理地址", 13, GOLD)

f.panel(920, 92, 248, 420, "两种结果", PURPLE)
f.box(940, 140, 208, 56, "可达 = 不报", GREEN)
f.box(940, 214, 208, 56, "不可达且超过 5 秒", RED, "报 unreferenced object", size=14)
f.text(940, 312, "会漏报：旧值残留在栈里", 13)
f.text(940, 342, "会误报：指针被编码、", 13)
f.text(940, 366, "或放在没扫描的地方", 13)
f.text(940, 390, "（如 alloc_pages 的页）", 13)
f.footer("保守扫描：宁可把数当指针（漏报），也不会猜类型；所以“没报”不能证明没漏。")
f.save(__file__, "ch17_scan")
