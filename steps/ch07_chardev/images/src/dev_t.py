import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 444, "设备号：一个 32 位整数切成两段", "内核里的 dev_t：高 12 位是主设备号，低 20 位是次设备号。例子是 demo 的 10 : 257")

major, minor = 10, 257
bits = f"{major:012b}{minor:020b}"
x0, w = 56, 34
for i, b in enumerate(bits):
    color = PURPLE if i < 12 else ORANGE
    f.rect(x0 + i * w, 142, w, 52, PALE[color] if b == "1" else WHITE, color, rx=4, sw=1.4)
    f.text(x0 + i * w + w / 2, 175, b, 18, INK, "middle", bold=b == "1", mono=True)

for i, n in ((0, "31"), (11, "20"), (12, "19"), (31, "0")):
    f.text(x0 + i * w + w / 2, 132, n, 12, SOFT, "middle", mono=True)


def brace(a, b, color, head, sub):
    left, right, mid = x0 + a * w + 3, x0 + b * w - 3, x0 + (a + b) * w / 2
    f.line([(left, 204), (left, 216), (right, 216), (right, 204)], color, 2)
    f.line([(mid, 216), (mid, 228)], color, 2)
    f.text(mid, 252, head, 16, color, "middle", bold=True)
    f.text(mid, 276, sub, 13, SOFT, "middle")


brace(0, 12, PURPLE, "主设备号 MAJOR = 10", "决定交给谁处理：10 是 misc")
brace(12, 32, ORANGE, "次设备号 MINOR = 257（= 256 + 1）", "驱动自己决定含义：第几个设备")

f.rect(56, 304, 1088, 46, PALE[GOLD], GOLD)
f.text(600, 333, "MKDEV(10, 257) = (10 << 20) | 257 = 10485760 + 257 = 10486017 = 0x00A00101", 16, INK, "middle", mono=True)

f.footer("拆开用 MAJOR(dev) / MINOR(dev)，拼起来用 MKDEV()；不要自己写移位")
f.save(__file__, "ch07_dev_t")
