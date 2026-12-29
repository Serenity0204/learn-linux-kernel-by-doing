import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "一台跑步机，一本账", "管理员看账挑人：欠着时间的人里面，谁的“应还时刻”最早，谁先上")

# the treadmill
f.panel(40, 100, 330, 280, "跑步机（CPU）", ORANGE)
f.rect(90, 300, 230, 22, PALE[ORANGE], ORANGE, rx=10)
f.circle(110, 311, 7, ORANGE)
f.circle(300, 311, 7, ORANGE)
f.line([(300, 300), (330, 210), (290, 200)], ORANGE, sw=5)
f.person(200, 230, BLUE, 1.4)
f.text(205, 350, "正在跑：甲（current）", 15, INK, "middle", bold=True)

# the manager and the ledger
f.person(480, 210, PURPLE, 1.4)
f.text(480, 300, "管理员（调度器）", 15, PURPLE, "middle", bold=True)
f.text(480, 322, "每 4 ms 看一眼表", 13, SOFT, "middle")
f.arrow(440, 232, 378, 232, PURPLE, "叫下来", dy=-10)

f.panel(590, 100, 570, 280, "账本（运行队列 cfs_rq）", PURPLE)
cols = [(610, "谁"), (690, "会员等级(权重)"), (860, "欠他(lag)"), (990, "应还时刻(deadline)")]
for x, t in cols:
    f.text(x, 160, t, 14, SOFT, bold=True)
rows = [("甲", "1024", "−2 ms（多跑了）", "14", RED),
        ("乙", "1024", "+1 ms", "12", GREEN),
        ("丙", "1024", "+1 ms", "20", GREEN)]
for i, (who, w, lag, dl, c) in enumerate(rows):
    y = 180 + i * 48
    f.rect(602, y, 546, 40, PALE[c], rx=6)
    f.text(616, y + 26, who, 16, INK, bold=True)
    f.text(710, y + 26, w, 14, INK, mono=True)
    f.text(860, y + 26, lag, 14, c, bold=True)
    f.text(1040, y + 26, dl, 14, INK, mono=True)
f.text(616, 356, "绿行有资格上（欠他时间）；红行多用了，先等着。三人权重相同，lag 加起来是 0", 13, SOFT)

# the queue
f.text(100, 420, "等着的人：", 15, INK)
for i, (n, c) in enumerate((("乙", GREEN), ("丙", GREEN))):
    f.person(230 + i * 80, 410, c, 1.0)
    f.text(230 + i * 80, 478, n, 15, INK, "middle", bold=True)
f.text(420, 440, "下一个是乙：有资格，而且应还时刻（12）比丙（20）早", 15, GREEN, bold=True)

f.footer("调度器不按“谁排得久”挑人，而是按账本：先看资格，再看期限。")
f.save(__file__, "ch19_treadmill")
