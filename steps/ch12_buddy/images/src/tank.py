import _common  # noqa: F401
from draw import *

f = Fig(1200, 650, "水位线：空闲页少到什么程度，谁出手",
        "空闲页像水箱里的水；数字来自 512 MiB 虚拟机的 /proc/zoneinfo（单位：页）")
X, W = 90, 300
f.rect(X, 100, W, 430, WHITE, INK, rx=14, sw=2.5)
f.rect(X + 3, 160, W - 6, 367, PALE[BLUE], rx=10)
f.text(X + W / 2, 190, "空闲页很多（开机时 120697）", 14, BLUE, "middle")
f.line([(X + 20, 134), (X + W - 20, 134)], BLUE, 1.5, dash="3 5")
for y, name, n, c in ((230, "high", "1056", GREEN), (318, "low", "880", GOLD), (406, "min", "704", ORANGE),
                      (480, "原子分配的底线", "264", RED)):
    f.line([(X - 14, y), (X + W + 46, y)], c, 2.5)
    f.text(X + 16, y - 8, name, 15, c, bold=True)
    f.text(X + W - 16, y - 8, n, 15, c, "end", mono=True)


def note(y, h, title, lines, color):
    f.rect(470, y, 690, h, PALE[color], color, rx=10)
    f.text(490, y + 24, title, 15, color, bold=True)
    for i, s in enumerate(lines):
        f.text(490, y + 46 + i * 20, s, 13)
    f.arrow(468, y + h / 2, X + W + 52, y + h / 2, color)


note(108, 74, "low 之上：快速路径", ("直接从空闲链表拿，谁也不惊动。",), BLUE)
note(194, 74, "回到 high：kswapd 睡下", ("后台回收到这里为止。",), GREEN)
note(278, 80, "跌破 low：唤醒 kswapd", ("本次分配照常进行（可以用到 min），回收在后台做。",), GOLD)
note(368, 80, "跌破 min：分配者自己动手（慢速路径）", ("能睡的分配：直接回收、内存规整；还不行才轮到 OOM。",), ORANGE)
note(458, 72, "保留区：只给不能等的人", ("GFP_ATOMIC 可以把 min 打到 3/8：704 → 264。",), RED)
f.person(1110, 214, GREEN, 0.7)
f.person(1110, 298, GOLD, 0.7)
f.person(1110, 390, ORANGE, 0.7)
f.footer("水位不是上限，是触发器：low 叫后台的人，min 让分配者自己干活")
f.save(__file__, "ch12_tank")
