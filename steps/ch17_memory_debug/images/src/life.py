from _common import *

f = Fig(1200, 640, "一个对象被释放以后", "同一个错（释放后再写），四种内核看到的时刻不同")
f.arrow(230, 108, 1150, 108, INK)
f.text(1150, 98, "时间", 13, SOFT, "end")
for x, s in ((330, "kfree(p)"), (520, "别人 kmalloc"), (760, "旧指针写 *p"), (1000, "再一次分配或校验")):
    f.line([(x, 108), (x, 520)], LINE, 1.4, dash="5 5")
    f.text(x, 98, s, 13, anchor="middle", mono=s.startswith("kfree"))


def lane(y, name, color):
    f.text(32, y + 6, name, 15, color, bold=True)


def seg(a, b, y, s, color):
    f.box(a, y - 20, b - a, 40, s, color, size=13)


lane(160, "什么都不开", RED)
seg(335, 515, 160, "空闲", GRAY)
seg(525, 995, 160, "已发给别人：新主人的数据被悄悄改掉", RED)
f.text(1010, 165, "以后在别处崩", 13, RED)

lane(250, "slab_debug=FZPU", BLUE)
seg(335, 515, 250, "填 0x6b", BLUE)
seg(525, 755, 250, "假设发出去的是别的对象", GRAY)
seg(765, 995, 250, "写坏了毒值", GOLD)
seg(1005, 1150, 250, "发现并报告", GREEN)
f.text(770, 292, "栈是校验者的，不是写坏者的", 12, SOFT)

lane(350, "KASAN", GREEN)
seg(335, 755, 350, "隔离区：不再发给别人，影子标成 fb", GREEN)
seg(765, 995, 350, "当场报告", GREEN)
f.text(770, 392, "给出分配、释放、访问三段栈", 12, SOFT)

lane(450, "KFENCE（抽中时）", ORANGE)
seg(335, 755, 450, "这个对象独占一页，释放后整页不可访问", ORANGE)
seg(765, 995, 450, "缺页异常 → 报告", GREEN)
f.text(335, 492, "没抽中的对象和“什么都不开”一样", 12, SOFT)

f.footer("隔离区和守护页的目的相同：让旧指针碰到的不是别人的数据，而是一个会报警的地方。")
f.save(__file__, "ch17_life")
