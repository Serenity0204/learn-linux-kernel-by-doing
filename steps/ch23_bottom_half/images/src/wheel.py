import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "时间轮：越远的定时器放得越粗", "HZ=250（一个 jiffy 4 ms）时的前几层；每层 64 格，层间粒度差 8 倍")

levels = (("第 0 层", "0 – 252 ms", "4 ms", GREEN, 1),
          ("第 1 层", "252 ms – 2 s", "32 ms", GOLD, 8),
          ("第 2 层", "2 s – 16 s", "256 ms", ORANGE, 64),
          ("第 3 层", "16 s – 2 min", "2 s", RED, 512))
f.text(32, 112, "层", 14, SOFT)
f.text(120, 112, "离现在多远", 14, SOFT)
f.text(262, 112, "一格多宽", 14, SOFT)
f.text(360, 112, "64 个桶（每桶是一条链表）", 14, SOFT)
for i, (name, rng, gran, color, g) in enumerate(levels):
    y = 126 + i * 72
    f.text(32, y + 30, name, 15, color, bold=True)
    f.text(120, y + 30, rng, 14)
    f.text(262, y + 30, gran, 14, color, mono=True)
    hit = {0: 4, 1: 31}.get(i)
    for c in range(32):
        on = c == {0: 3, 1: 24}.get(i)
        f.rect(360 + c * 25, y + 6, 22, 38, color if on else PALE[color], color, rx=3, sw=1)
f.text(1168, 422, "图上每层只画了 32 格", 13, SOFT, "end")

f.arrow(446, 440, 446, 182, GREEN, dash="5 4")
f.text(360, 462, "mod_timer(+10 ms)：第 0 层", 14, GREEN)
f.text(360, 484, "迟到 2–6 ms（实测中位数约 4 ms）", 14, SOFT)
f.arrow(970, 440, 970, 254, GOLD, dash="5 4")
f.text(1168, 462, "mod_timer(+1 s)：第 1 层", 14, GOLD, "end")
f.text(1168, 484, "最多迟到约 36 ms", 14, SOFT, "end")

f.footer("放进去只要算一次下标，删除只要摘链表：快；代价是不准，适合「超时」这种多半会被取消的定时器")
f.save(__file__, "ch23_wheel")
