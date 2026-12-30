import _common  # noqa: F401
from draw import *

f = Fig(1200, 700, "一次 read()：13 站路，从用户程序走到硬盘再回来",
        "文件在 ext4 上、还不在页缓存里；ARM64 + NVMe。编号和正文第 3 节一致")


def band(y, h, name, color):
    f.rect(24, y, 1152, h, PALE[color], rx=14)
    f.text(34, y + 20, name, 14, color, bold=True)


band(88, 92, "用户态", BLUE)
band(188, 280, "内核", PURPLE)
band(476, 126, "硬件", ORANGE)


def stop(n, x, y, a, b, color, w=134):
    f.rect(x - w / 2, y, w, 66, WHITE, color, rx=14, shadow=True)
    f.circle(x - w / 2 + 2, y + 2, 14, color, None, str(n), 14)
    f.text(x, y + 29, a, 15, INK, "middle", True, fit=w - 16)
    f.text(x, y + 51, b, 13, SOFT, "middle", fit=w - 10)


TOP, LOW = 232, 368
xs = (110, 300, 472, 644, 816, 1030)
f.person(70, 120, s=0.8)
stop(1, 176, 104, "read()", "libc 发起", BLUE, 130)
stop(13, 350, 104, "返回", "x0 = 4096", BLUE, 130)
for n, x, a, b in zip(range(2, 8), xs, ("系统调用", "VFS", "ext4", "新 folio", "块层", "驱动"),
                      ("svc 进内核", "fd → file", "缓存里没有", "挂进页缓存", "bio → request", "写 SQ、敲门铃")):
    stop(n, x, TOP, a, b, PURPLE)
stop(9, 1030, LOW, "睡眠", "CPU 换别人", PURPLE)
stop(10, 752, LOW, "中断", "读完成队列", PURPLE)
stop(11, 552, LOW, "完成", "唤醒 readit", PURPLE)
stop(12, 300, LOW, "拷贝", "到用户缓冲区", PURPLE)
stop(8, 900, 510, "NVMe 盘", "DMA 写进内存页", ORANGE, 150)

# the road
f.arrow(120, 172, 110, TOP - 6, BLUE)
for a, b in zip(xs, xs[1:]):
    f.arrow(a + 69, TOP + 33, b - 69, TOP + 33, PURPLE)
f.arrow(1070, TOP + 68, 1070, LOW - 6, PURPLE)
f.line([(975, TOP + 68), (975, 344), (900, 344), (900, 504)], ORANGE, 2.6, head=True)
f.text(912, 494, "门铃", 13, ORANGE)
f.line([(824, 543), (752, 543), (752, LOW + 72)], RED, 2.6, head=True)
f.text(742, 506, "完成后发 MSI-X", 13, RED, "end")
f.arrow(683, LOW + 33, 621, LOW + 33, PURPLE)
f.arrow(483, LOW + 33, 369, LOW + 33, PURPLE)
f.line([(231, LOW + 33), (205, LOW + 33), (205, 199), (350, 199), (350, 176)], GREEN, 2.6, head=True)
f.text(40, 524, "8 和 9 是同时进行的：", 14, INK, bold=True)
f.text(40, 550, "盘在搬数据的时候，CPU 去跑别的进程。", 14)
f.text(40, 576, "数据已在页缓存里时，5–11 站全部跳过。", 14, GREEN)
f.footer("一个 read() 穿过四层软件和两次特权级切换；大部分时间花在第 8 站等盘")
f.save(__file__, "ch00_map")
