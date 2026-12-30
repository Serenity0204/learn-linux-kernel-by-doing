import _common  # noqa: F401
from draw import *

f = Fig(1200, 690, "TCP：建连接的两个队列，关连接的 TIME_WAIT", "时间从上往下；服务端调过 listen(fd, backlog)")

f.text(130, 108, "客户端", 16, BLUE, "middle", bold=True)
f.text(560, 108, "服务端内核", 16, PURPLE, "middle", bold=True)
f.line([(130, 120), (130, 560)], BLUE, 2)
f.line([(560, 120), (560, 560)], PURPLE, 2)
msgs = [(140, 170, True, "SYN"), (190, 220, False, "SYN+ACK"), (240, 270, True, "ACK"),
        (380, 405, True, "FIN（先关的一方）"), (415, 440, False, "ACK"), (450, 475, False, "FIN"),
        (485, 510, True, "ACK")]
for y1, y2, right, s in msgs:
    a, b = (130, 560) if right else (560, 130)
    f.line([(a, y1), (b, y2)], INK, 2, head=True)
    f.text(345, (y1 + y2) / 2 - 8, s, 14, INK, "middle")

f.rect(40, 512, 180, 44, PALE[GOLD], GOLD)
f.text(130, 540, "TIME_WAIT 60 秒", 14, INK, "middle")

f.panel(640, 124, 520, 130, "半连接队列（SYN_RECV）", ORANGE)
f.text(660, 184, "收到 SYN 后放进一个小的 request_sock", 14, INK)
f.text(660, 208, "条数超过 backlog：改用 SYN cookie 或丢弃 SYN", 14, INK)
f.text(660, 232, "攻击者只发 SYN，就是想把这里塞满", 13, SOFT)
f.arrow(562, 170, 636, 170, ORANGE)

f.panel(640, 268, 520, 130, "全连接队列（等 accept）", GREEN)
f.text(660, 328, "收到最后的 ACK：建好真正的 socket，排在这里", 14, INK)
f.text(660, 352, "满了（超过 backlog）：丢，让对方重传", 14, INK)
f.text(660, 376, "ss -ltn：Recv-Q 是排队数，Send-Q 是上限", 13, SOFT)
f.arrow(562, 272, 636, 300, GREEN)
f.arrow(900, 398, 900, 428, GREEN)
f.box(760, 430, 280, 42, "accept() 取走一个", BLUE, size=14)

f.text(640, 516, "TIME_WAIT 在先发 FIN 的一方，用来：", 14, INK, bold=True)
f.text(640, 540, "① 最后的 ACK 丢了，还能重发；② 让旧连接的迟到包消失", 14, INK)

f.footer("半连接满和全连接满是两回事：ListenOverflows 只数全连接满，ListenDrops 两种都数")
f.save(__file__, "ch28_tcp")
