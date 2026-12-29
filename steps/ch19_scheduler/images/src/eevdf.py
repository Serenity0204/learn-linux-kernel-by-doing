import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "EEVDF：先看资格，再看期限", "三个 nice 0 任务（权重相同）的 vruntime 画在一根轴上；平均值是 V")


def px(v):
    return 100 + (v - 6) * 58


def axis(y):
    f.line([(80, y), (1140, y)], INK, head=True)
    for v in range(6, 24, 2):
        f.line([(px(v), y - 5), (px(v), y + 5)], INK, sw=1.4)
        f.text(px(v), y + 24, str(v), 12, SOFT, "middle", mono=True)
    f.text(1150, y - 10, "vruntime (ms)", 12, SOFT, "end")


Y = 330
f.rect(px(6), 130, px(10) - px(6), Y - 130, PALE[GREEN], rx=4)
f.text((px(6) + px(10)) / 2, 155, "有资格：v ≤ V", 15, GREEN, "middle", bold=True)
f.text((px(6) + px(10)) / 2, 176, "（欠它时间）", 13, GREEN, "middle")
axis(Y)
f.line([(px(10), 120), (px(10), Y + 8)], PURPLE, dash="6 5")
f.text(px(10), 115, "V = 10（加权平均）", 14, PURPLE, "middle", bold=True)

tasks = [("A", 7, 9, 14, GREEN), ("B", 9, 7, 12, GREEN), ("C", 14, 2, 17, RED)]
for i, (n, v, unused, d, c) in enumerate(tasks):
    y = 205 + i * 42
    f.line([(px(v), y), (px(d), y)], c, sw=5)
    f.circle(px(v), y, 13, c, label=n)
    f.line([(px(d), y - 10), (px(d), y + 10)], c, sw=4)
    f.text(px(d) + 10, y + 5, f"期限 {d}", 13, c, bold=True)
    lag = 10 - v
    f.text(px(19), y + 5, f"lag = V − v = {lag:+d} ms", 14, c, mono=True)

f.text(100, 400, "圆点：虚拟时间 v。横条：这次申请的一片 r（A 要 7 ms，B、C 各要 3 ms；权重是 1）。横条末端：虚拟期限 d = v + r/w。", 14, INK)
f.text(100, 430, "A 和 B 有资格。期限 B = 12 < A = 14，所以选 B —— 尽管 A 的 vruntime 更小（经典 CFS 会选 A）。", 15, GREEN, bold=True)
f.text(100, 458, "C 多跑了（lag 为负），要等 V 追上 14 才重新有资格。", 14, RED)

f.footer("vruntime 保证长期公平，期限决定这一刻谁先：请求越短（slice 小），期限越早，越先得到 CPU。")
f.save(__file__, "ch19_eevdf")
