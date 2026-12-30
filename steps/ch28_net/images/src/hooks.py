import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "路上的检查站", "一个包能在哪里被看见、被改、被丢；紫色是 netfilter 的 5 个钩子")


def station(x, y, s, c, sub="", w=150):
    f.box(x, y, w, 56, s, c, sub, size=14)


# receive row
f.text(32, 118, "进来", 16, INK, bold=True)
row = [(32, "XDP", GREEN, "还没有 skb"), (207, "抓包点", GRAY, "tcpdump"), (382, "tc ingress", GREEN, "有 skb 了"),
       (557, "PREROUTING", PURPLE, "DNAT 在这"), ]
for x, s, c, sub in row:
    station(x, 132, s, c, sub)
for x in (182, 357, 532):
    f.arrow(x, 160, x + 23, 160, GRAY)
f.arrow(707, 160, 765, 160, GRAY)
f.box(767, 132, 120, 56, "路由判断", GOLD, size=14)
f.arrow(887, 160, 965, 160, GRAY)
station(967, 132, "INPUT", PURPLE, "给本机的")
f.arrow(1042, 188, 1042, 232, GRAY)
station(967, 234, "传输层、socket", BLUE, "然后到进程")

station(752, 300, "FORWARD", PURPLE, "路过的")
f.line([(827, 188), (827, 298)], GRAY, head=True)

station(967, 388, "本机进程发出", BLUE, "路由在下一步之前")
f.arrow(965, 416, 909, 416, GRAY)
station(757, 388, "OUTPUT", PURPLE, "本机发出的")
f.arrow(755, 416, 709, 416, GRAY)
station(557, 388, "POSTROUTING", PURPLE, "SNAT 在这")
f.line([(827, 356), (827, 370), (632, 370), (632, 386)], GRAY, head=True)
f.arrow(555, 416, 534, 416, GRAY)
station(382, 388, "tc egress", GREEN, "然后进 qdisc")
f.arrow(380, 416, 359, 416, GRAY)
station(207, 388, "抓包点", GRAY, "tcpdump")
f.arrow(205, 416, 184, 416, GRAY)
station(32, 388, "驱动、网卡", ORANGE, "出去")
f.text(32, 470, "出去（从右往左读）", 16, INK, bold=True)

f.text(32, 236, "同一个钩子上可以挂很多函数，按优先级从小到大调用：", 14, INK)
for i, (s, c) in enumerate((("-400 分片重组", GRAY), ("-200 conntrack", PURPLE), ("-100 DNAT", PURPLE),
                            ("0 过滤（filter）", PURPLE), ("100 SNAT", PURPLE))):
    f.box(32 + i * 136, 252, 130, 34, s, c, size=12)

f.footer("收包时 tcpdump 在 netfilter 之前：抓得到，不代表没被防火墙丢掉")
f.save(__file__, "ch28_hooks")
