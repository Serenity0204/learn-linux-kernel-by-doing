import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 620, "容器是同一栋楼里的隔间，虚拟机是另起的房子", "左边所有容器共用一个内核；右边每台虚拟机有自己的内核，下面还垫一层虚拟硬件")
# the office building
f.raw('<path d="M40 130 L310 92 L580 130 Z" fill="#E9DDFE" stroke="#7C3AED" stroke-width="1.8"/>')
f.text(310, 121, "一栋写字楼", 15, PURPLE, "middle", bold=True)
f.rect(56, 130, 508, 330, WHITE, PURPLE, rx=4)
for i, (name, who) in enumerate((("网站", "pid 1: nginx"), ("数据库", "pid 1: postgres"), ("批处理", "pid 1: python"))):
    x = 72 + i * 162
    f.rect(x, 148, 152, 232, PALE[BLUE], BLUE, rx=6)
    f.rect(x + 40, 158, 72, 24, WHITE, BLUE, rx=4)
    f.text(x + 76, 175, name, 13, INK, "middle")
    f.person(x + 76, 222, BLUE)
    f.text(x + 76, 292, who, 12, INK, "middle", mono=True)
    f.text(x + 76, 316, "门牌、走廊自成一套", 12, SOFT, "middle")
    f.circle(x + 76, 351, 17, WHITE, GOLD, "kWh", 12)
f.text(310, 402, "隔墙 = namespace（看得见什么）　电表 = cgroup（能用多少）", 13, INK, "middle")
f.rect(72, 414, 476, 34, PURPLE, rx=6)
f.text(310, 436, "共用的水电管道：一个 Linux 内核", 14, WHITE, "middle", bold=True)
# the houses
for i in range(2):
    x = 640 + i * 262
    f.raw(f'<path d="M{x} 190 L{x+118} 120 L{x+236} 190 Z" fill="#FEE9C7" stroke="#EA8A0B" stroke-width="1.8"/>')
    f.rect(x + 12, 190, 212, 270, WHITE, ORANGE, rx=4)
    f.person(x + 118, 226, BLUE)
    f.text(x + 118, 296, "自己的应用", 14, INK, "middle")
    f.box(x + 30, 312, 176, 44, "自己的内核", PURPLE, size=14)
    f.box(x + 30, 366, 176, 44, "虚拟 CPU、网卡、盘", ORANGE, size=13)
    f.text(x + 118, 438, f"虚拟机 {i + 1}", 14, ORANGE, "middle", bold=True)
f.box(56, 476, 1088, 40, "真实硬件：CPU、内存、网卡、磁盘", ORANGE, size=14)
f.footer("容器省：不用再启动一个内核；虚拟机隔得开：内核出漏洞也只影响自己这一间屋")
f.save(__file__, "ch29_building")
