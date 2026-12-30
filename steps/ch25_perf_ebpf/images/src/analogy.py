import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 560, "想知道一条路上发生了什么，有三种办法", "perf stat 数个数，perf record 抽样，ftrace、perf trace、bpftrace 逐件记录")
# the road
f.rect(32, 330, 1136, 90, "#E2E8F0", rx=4)
f.line([(40, 375), (1160, 375)], WHITE, 3, dash="22,18")
for x, c in ((90, BLUE), (240, PURPLE), (390, BLUE), (540, BLUE), (700, PURPLE), (860, BLUE), (1020, PURPLE)):
    f.rect(x, 344, 70, 26, c, rx=8)
    f.circle(x + 16, 372, 7, INK)
    f.circle(x + 54, 372, 7, INK)
cols = (
    (60, GREEN, "计数（counting）", "路口装一个计数器", ["过一辆加 1，最后读一个数", "几乎不花钱，但不知道是谁"], "perf stat"),
    (440, GOLD, "抽样（sampling）", "航拍机每隔一段时间拍一张", ["照片里谁多，谁占路的时间就长", "两张之间发生的事看不到"], "perf record"),
    (820, RED, "跟踪（tracing）", "每辆车过卡口都登记", ["一件不漏，能按车牌筛选", "车越多，登记越花时间"], "ftrace、bpftrace"),
)
for x, c, title, sub, lines, tool in cols:
    f.panel(x, 92, 320, 190, title, c)
    f.text(x + 160, 150, sub, 15, anchor="middle", bold=True)
    for i, s in enumerate(lines):
        f.text(x + 160, 182 + 24 * i, s, 14, SOFT, "middle")
    f.box(x + 70, 232, 180, 34, tool, c, mono=True, size=14)
    f.arrow(x + 160, 286, x + 160, 334, c)
f.text(600, 446, "车 = 正在发生的事件或正在运行的指令", 14, SOFT, "middle")
f.footer("先数，看问题有多大；再抽样，看时间花在哪；最后只对可疑的地方逐件记录")
f.save(__file__, "ch25_analogy")
