import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "一次分配高峰里，空闲页怎样起落", "示意图：横轴是时间，纵轴是空闲页数量")
L, R, B = 130, 1150, 480
f.line([(L, B), (R, B)], INK, 2, head=True)
f.line([(L, B), (L, 100)], INK, 2, head=True)
f.text(R, B + 22, "时间", 13, SOFT, "end")
f.text(L - 12, 112, "空闲页", 13, SOFT, "end")
for y, name, c in ((230, "high", GREEN), (310, "low", GOLD), (390, "min", ORANGE)):
    f.line([(L, y), (R - 20, y)], c, 1.8, "8 5")
    f.text(L - 12, y + 5, name, 15, c, "end", mono=True, bold=True)

f.rect(330, 100, 500, B - 100, "#F3EEFE", rx=0)
f.text(580, 122, "kswapd 醒着（后台回收）", 14, PURPLE, "middle", bold=True)
f.rect(520, 390, 200, B - 391, PALE[RED], rx=0)
f.text(620, 462, "直接回收：分配者被拖住", 13, RED, "middle", bold=True)
for y, c in ((230, GREEN), (310, GOLD), (390, ORANGE)):
    f.line([(330, y), (830, y)], c, 1.8, "8 5")

f.line([(L, 150), (210, 190), (330, 310), (430, 355), (520, 390)], BLUE, 3)
f.line([(520, 390), (570, 428), (620, 400), (670, 424), (720, 390)], RED, 3)
f.line([(720, 390), (830, 230)], GREEN, 3)
f.line([(830, 230), (930, 215), (1100, 215)], BLUE, 3)
f.circle(330, 310, 7, GOLD)
f.text(318, 340, "① 跌破 low：唤醒", 14, anchor="end")
f.circle(520, 390, 7, RED)
f.text(508, 418, "② 分配比回收快，跌破 min", 14, anchor="end")
f.circle(830, 230, 7, GREEN)
f.text(848, 196, "③ 回到 high：kswapd 睡下", 14)

f.footer("pgsteal_kswapd 多：后台在干活，正常。pgsteal_direct、allocstall 一直涨：进程在替内核收内存，会变慢")
f.save(__file__, "ch16_timeline")
