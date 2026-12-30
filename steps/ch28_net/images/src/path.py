import _common  # noqa: F401
from draw import *

f = Fig(1200, 700, "一个包的去程和回程", "像寄快递：左边从上往下寄出去，右边从下往上收进来")

out = [("寄件人写好东西", "write() / send()", BLUE), ("前台收件", "socket 层 sock_sendmsg", PURPLE),
       ("分箱、编号", "TCP tcp_sendmsg", PURPLE), ("贴面单、选路", "IP ip_queue_xmit", PURPLE),
       ("排队等装车", "qdisc __dev_queue_xmit", PURPLE), ("司机装车", "驱动 ndo_start_xmit", GREEN),
       ("货车开走", "DMA 环 → 网卡", ORANGE)]
back = [("收件人拆开看", "read() / recv()", BLUE), ("放进取件柜、打电话", "socket 队列 + 唤醒", PURPLE),
        ("按编号拼好、回执", "TCP tcp_v4_rcv", PURPLE), ("查地址：是我的吗", "IP ip_rcv", PURPLE),
        ("同一家的并成一箱", "GRO", PURPLE), ("分拣员成批搬", "NAPI 轮询（软中断）", GREEN),
        ("货车按门铃", "网卡 → DMA 环 → 硬中断", ORANGE)]

f.text(300, 104, "发送", 16, INK, "middle", bold=True)
f.text(900, 104, "接收", 16, INK, "middle", bold=True)
for i in range(7):
    y = 118 + i * 68
    for x, rows, yy in ((90, out, y), (690, back, y)):
        life, code, c = rows[i]
        f.rect(x, yy, 420, 50, PALE[c], c)
        f.text(x + 14, yy + 31, life, 15, INK, bold=True, fit=170)
        f.text(x + 406, yy + 31, code, 13, INK, "end", mono=False, fit=220)
    if i < 6:
        f.arrow(300, y + 50, 300, y + 67, GRAY)
        f.arrow(900, y + 67, 900, y + 50, GRAY)
f.line([(510, 551), (600, 551), (690, 551)], ORANGE, 3, dash="8 6", head=True)
f.text(600, 540, "网线", 14, ORANGE, "middle")

f.footer("发送大多在调用者自己的进程上下文里做完；接收从中断开始，和读它的进程是两条线")
f.save(__file__, "ch28_path")
