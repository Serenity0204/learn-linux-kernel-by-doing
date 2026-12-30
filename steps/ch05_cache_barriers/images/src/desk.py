import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "两个抄写员，一个档案柜", "每人桌上放着档案页的复印件：读复印件快，改之前要让别人的复印件作废")


def desk(x, i):
    f.panel(x, 96, 430, 330, f"CPU {i} 的桌子", PURPLE)
    f.person(x + 52, 160, PURPLE)
    f.text(x + 52, 228, "抄写员", 13, SOFT, "middle")
    f.box(x + 110, 144, 296, 62, "便签条：写好还没交的改动", GOLD, "store buffer", 14)
    f.box(x + 110, 224, 296, 74, "桌上的复印件（一次整页）", BLUE, "cache，单位是 64 字节的行", 14)
    f.box(x + 110, 316, 296, 62, "来件筐：还没处理的作废通知", GRAY, "invalidate queue", 14)
    f.text(x + 215, 408, "只有自己能看到便签条上的内容", 13, RED, "middle")


desk(40, 0)
desk(730, 1)
f.box(525, 190, 150, 140, "档案柜", ORANGE, "内存（和共享缓存）", 17, bold=True)
f.arrow(474, 260, 521, 260, ORANGE, both=True)
f.arrow(679, 260, 726, 260, ORANGE, both=True)
f.line([(255, 430), (255, 470), (945, 470), (945, 432)], RED, dash="7 5", head=True, tail=True)
f.text(600, 494, "作废通知和页面在两张桌子之间直接传递（缓存一致性协议）", 14, RED, "middle")
f.footer("复印件保证大家最终看到一致的页；便签条和来件筐让「什么时候看到」不再按你写代码的顺序", h=50)
f.save(__file__, "ch05_desk")
