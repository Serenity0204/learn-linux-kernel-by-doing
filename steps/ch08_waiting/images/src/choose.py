import _common  # noqa: F401
from draw import *

f = Fig(1200, 560, "该用哪一种等法", "从上往下问自己；前两行是内核内部怎么等，后四行是用户程序怎么等")

rows = [
    ("内核里要等「某个条件」成立", "wait_event_interruptible()", "数据到了、有空位了", PURPLE),
    ("内核里只等「一件事做完」一次", "completion", "固件下载完、线程结束", PURPLE),
    ("用户只等一个设备", "阻塞 read() / write()", "cat、大多数小程序", GREEN),
    ("用户同时等很多个 fd", "epoll（少量可用 poll）", "服务器、事件循环", GREEN),
    ("用户在忙别的，想被打断一下", "fasync + SIGIO", "老程序；现在少用", GOLD),
    ("要批量提交大量 I/O", "io_uring", "高性能存储与网络", GRAY),
]
f.text(250, 108, "你的情况", 14, SOFT, "middle", bold=True)
f.text(650, 108, "用什么", 14, SOFT, "middle", bold=True)
f.text(990, 108, "例子", 14, SOFT, "middle", bold=True)
for i, (q, a, e, c) in enumerate(rows):
    y = 124 + 58 * i
    f.circle(56, y + 22, 15, c, label=str(i + 1))
    f.box(86, y, 330, 44, q, GRAY, size=14)
    f.arrow(420, y + 22, 486, y + 22, c)
    f.box(492, y, 320, 44, a, c, size=15, bold=True)
    f.text(990, y + 27, e, 14, INK, "middle")

f.footer("驱动实现阻塞、O_NONBLOCK、.poll 三样，poll / select / epoll 全部能用")
f.save(__file__, "ch08_choose")
