import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), *[".."] * 6, "tools"))
from draw import *

f = Fig(1200, 660, "把缝撑大，竞争就不再靠运气", "以“只剩 1 张票，两个 CPU 都要买”为例；横轴是时间")


def lane(y, name):
    f.text(48, y + 22, name, 14, SOFT, mono=True)
    f.line([(110, y + 17), (1010, y + 17)], LINE, 1.5)


def seg(x, y, w, label, color, mono=False):
    f.box(x, y, w, 34, label, color, size=13, mono=mono)


f.text(32, 112, "① 平时：缝只有几条指令，另一个 CPU 几乎总是错过", 16, GRAY, bold=True)
lane(128, "CPU0")
lane(170, "CPU1")
seg(140, 128, 110, "查：有票", GRAY)
seg(256, 128, 90, "拿走", GRAY)
seg(620, 170, 130, "查：卖完了", GREEN)
seg(756, 170, 90, "返回", GREEN)
f.text(1160, 156, "结果碰巧是对的", 14, GREEN, "end")

f.text(32, 256, "② 测试：让 CPU0 在缝里等着，等 CPU1 也走到这里", 16, RED, bold=True)
lane(272, "CPU0")
lane(314, "CPU1")
seg(140, 272, 110, "查：有票", RED)
seg(256, 272, 420, "查和用之间的一次慢操作（访问硬件）：停住", ORANGE)
seg(682, 272, 90, "拿走", RED)
seg(330, 314, 130, "查：有票", RED)
seg(466, 314, 300, "慢操作", ORANGE)
seg(772, 314, 90, "拿走", RED)
f.text(1160, 300, "两个都成功：错", 14, RED, "end")

f.text(32, 400, "③ 修好后：“查”和“拿”是一步，缝没有了，停多久都没关系", 16, GREEN, bold=True)
lane(416, "CPU0")
lane(458, "CPU1")
seg(140, 416, 160, "查并拿走", GREEN)
seg(306, 416, 420, "慢操作", ORANGE)
seg(330, 458, 160, "查并拿走：没票", GREEN)
seg(496, 458, 110, "-EBUSY", GREEN, True)
f.text(1160, 444, "恰好一个成功", 14, GREEN, "end")

f.text(600, 540, "测试等的是“另一个 CPU 到了”这件事，不是睡固定的时间；等不到就超时放行", 14, SOFT, "middle")
f.footer("找到缝以后，把它撑到一定撞得上：改之前必然失败，改对了停多久都过")
f.save(__file__, "lab3_window")
