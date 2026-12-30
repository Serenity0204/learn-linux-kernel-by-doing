import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "sk_buff：一张描述卡，加一块缓冲区", "协议头往前加、往后剥，只挪指针，不搬数据")

f.text(32, 108, "缓冲区（以发送为例，从低地址到高地址）", 15, INK, bold=True)
segs = [(60, 190, "headroom 空着", GRAY), (250, 100, "以太网 14", ORANGE), (350, 100, "IP 20", PURPLE),
        (450, 100, "TCP 32", PURPLE), (550, 200, "数据（线性部分）", BLUE), (750, 130, "tailroom", GRAY),
        (880, 240, "skb_shared_info", GOLD)]
for x, w, s, c in segs:
    f.rect(x, 150, w, 54, PALE[c], c, rx=3)
    f.text(x + w / 2, 182, s, 14, INK, "middle", fit=w - 8)
for x, name in ((60, "head"), (250, "data"), (750, "tail"), (880, "end")):
    f.arrow(x, 126, x, 148, INK)
    f.text(x + 6, 134, name, 14, INK, mono=True)
f.text(155, 225, "skb_push() 把 data 往左挪", 13, SOFT, "middle")
f.text(815, 225, "skb_put() 把 tail 往右挪", 13, SOFT, "middle")
f.text(1000, 225, "nr_frags、frags[]、gso_size", 13, SOFT, "middle")

for i, y in enumerate((262, 316)):
    f.box(960, y, 160, 40, f"页里的一段 {i}", BLUE, size=14)
    f.line([(940, 204), (940, y + 20), (958, y + 20)], GOLD, head=True)
f.text(750, 290, "非线性部分：数据还散在别的页里", 14, INK, "middle")
f.text(750, 314, "skb->len = 线性长度 + data_len", 13, INK, "middle", mono=True)

f.panel(40, 380, 540, 180, "skb_clone()：两张卡，一份数据", GREEN)
f.box(70, 430, 130, 42, "sk_buff A", PURPLE, size=14, mono=True)
f.box(70, 490, 130, 42, "sk_buff B", PURPLE, size=14, mono=True)
f.box(360, 454, 190, 54, "同一块缓冲区", BLUE, "dataref = 2", size=14)
f.arrow(200, 451, 358, 470, GREEN)
f.arrow(200, 511, 358, 492, GREEN)
f.panel(620, 380, 540, 180, "skb_copy()：两张卡，两份数据", RED)
f.box(650, 430, 130, 42, "sk_buff A", PURPLE, size=14, mono=True)
f.box(650, 490, 130, 42, "sk_buff C", PURPLE, size=14, mono=True)
f.box(920, 430, 210, 42, "原缓冲区", BLUE, size=14)
f.box(920, 490, 210, 42, "新缓冲区（复制来的）", RED, size=14)
f.arrow(780, 451, 918, 451, GRAY)
f.arrow(780, 511, 918, 511, RED)

f.footer("只读就 clone；要改数据，先确认它归你独有（skb_cow、skb_ensure_writable）")
f.save(__file__, "ch28_skb")
