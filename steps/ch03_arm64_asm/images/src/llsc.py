import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 580, "stxr 失败不是错误：它告诉你「有人抢先了，重做」", "两个 CPU 同时给计数器加 1，初值 5")
y0, y1, mid = 170, 380, 275
for y, name, c in ((y0, "CPU 0", BLUE), (y1, "CPU 1", GREEN)):
    f.text(40, y + 6, name, 17, c, bold=True)
    f.line([(130, y), (1150, y)], LINE, 3)
f.line([(130, mid), (1150, mid)], GOLD, 2, dash="6 5")
f.text(40, mid + 5, "计数器", 14, GOLD)
def op(x, y, code, note, color):
    f.box(x, y - 22, 150, 44, code, color, mono=True, size=14)
    f.text(x + 75, y + (-34 if y == y0 else 46), note, 13, color, "middle")
op(140, y0, "ldxr", "读到 5，开始盯着", BLUE)
op(290, y1, "ldxr", "也读到 5", GREEN)
op(450, y1, "stxr 6", "成功，状态 0", GREEN)
op(610, y0, "stxr 6", "失败，状态 1，没写进去", RED)
op(790, y0, "ldxr", "重来：读到 6", BLUE)
op(960, y0, "stxr 7", "成功", BLUE)
for x, v in ((160, "5"), (600, "6"), (1110, "7")):
    f.circle(x, mid, 20, PALE[GOLD], GOLD, v, 16)
f.arrow(525, y1 - 24, 590, mid + 14, GREEN)
f.arrow(1085, y0 + 24, 1106, mid - 22, BLUE)
f.text(600, 470, "换成 ldr / str：CPU 0 的 str 照样写 6，两次加一只涨 1，就是丢失更新", 15, RED, "middle")
f.footer("LL/SC：读时做记号，写时检查记号还在不在", "LSE 的 ldadd 把读、加、写交给硬件一步完成，不需要这个循环")
f.save(__file__, "ch03_llsc")
