import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "kprobe 与 tracepoint：时间轴上发生了什么", "kprobe 靠异常半路拦下来；tracepoint 是作者事先留好的岔道")


def seg(x, y, w, s, c, sub=""):
    f.box(x, y, w, 56, s, c, sub=sub, size=14)


f.text(32, 108, "kprobe + kretprobe（任何函数都能临时装，除了黑名单）", 16, PURPLE, bold=True)
f.line([(32, 214), (1166, 214)], GRAY, 2, head=True)
f.text(1166, 236, "时间", 13, SOFT, "end")
xs = [(32, 130, "调用者 bl", GRAY, ""), (170, 190, "第 1 条是 BRK", RED, "进异常"), (368, 180, "pre_handler", GREEN, "读参数"),
      (556, 180, "执行原指令", GOLD, "单步或模拟"), (744, 200, "函数正常运行", GRAY, "返回地址已换"), (952, 200, "蹦床 → handler", GREEN, "读返回值，回到调用者")]
for x, w, s, c, sub in xs:
    seg(x, 130, w, s, c, sub)
    f.circle(x + w / 2, 214, 5, c)
f.text(265, 252, "原来的指令被挪到旁边保存", 13, SOFT, "middle")

f.text(32, 312, "tracepoint（TRACE_EVENT）：关着的时候", 16, INK, bold=True)
for x, w, s, c, sub in ((32, 300, "函数前半段", GRAY, ""), (340, 190, "nop", GREEN, "static key = 关"), (538, 300, "函数后半段", GRAY, "")):
    seg(x, 328, w, s, c, sub)
f.text(862, 362, "开销约等于一条 nop", 14, GREEN)

f.text(32, 432, "tracepoint：打开后，同一个位置变成跳转", 16, INK, bold=True)
seg(32, 448, 300, "函数前半段", GRAY)
seg(340, 448, 190, "b 到旁路", PURPLE, "static key = 开")
seg(748, 448, 300, "函数后半段", GRAY)
seg(520, 522, 230, "填字段、写缓冲区", PURPLE, "TP_fast_assign")
f.line([(435, 504), (435, 550), (516, 550)], PURPLE, head=True)
f.line([(752, 550), (898, 550), (898, 508)], PURPLE, head=True)
f.footer("能用 tracepoint 就用它：名字和字段稳定、开销小；没有现成的点，才上 kprobe")
f.save(__file__, "ch24_probe")
