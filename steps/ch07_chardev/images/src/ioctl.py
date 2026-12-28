import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 570, "ioctl 命令号是打包好的四个字段", "例子：FIFO_IOC_GET_LEN = _IOR(0xE9, 1, int) = 0x8004E901")

fields = [
    (56, 130, PURPLE, "dir  2 位", "31–30", "10", "方向 = 2", "内核 → 用户（_IOR）"),
    (198, 440, ORANGE, "size  14 位", "29–16", "00 0000 0000 0100", "大小 = 4", "参数类型 int 的字节数"),
    (650, 242, GOLD, "type  8 位", "15–8", "1110 1001", "魔数 = 0xE9", "区分是哪个驱动的命令"),
    (904, 240, BLUE, "nr  8 位", "7–0", "0000 0001", "序号 = 1", "这个驱动的第几个命令"),
]
for x, w, c, name, rng, bits, value, meaning in fields:
    mid = x + w / 2
    f.text(mid, 116, name, 15, c, "middle", bold=True)
    f.text(mid, 138, "位 " + rng, 12, SOFT, "middle")
    f.rect(x, 150, w, 66, PALE[c], c, rx=6)
    f.text(mid, 190, bits, 18, INK, "middle", mono=True)
    f.arrow(mid, 222, mid, 254, c)
    f.text(mid, 278, value, 16, INK, "middle", bold=True)
    f.text(mid, 302, meaning, 12, SOFT, "middle", fit=w + 8)

# the parcel label
f.text(56, 356, "三个常见命令拼出来的结果", 15, INK, bold=True)
rows = [("_IOR(0xE9, 1, int)", "10", "4", "E9", "01", "0x8004E901"),
        ("_IO(0xE9, 2)", "00", "0", "E9", "02", "0x0000E902"),
        ("_IOW(0xE9, 3, int)", "01", "4", "E9", "03", "0x4004E903")]
heads = ["写法", "dir", "size", "type", "nr", "命令号"]
xs = [56, 360, 480, 600, 720, 840]
ws = [304, 120, 120, 120, 120, 304]
for x, w, h in zip(xs, ws, heads):
    f.rect(x, 368, w, 26, "#F1F5F9", LINE, rx=0, sw=1)
    f.text(x + w / 2, 386, h, 13, SOFT, "middle")
for j, row in enumerate(rows):
    for x, w, v in zip(xs, ws, row):
        f.rect(x, 394 + 24 * j, w, 24, WHITE, LINE, rx=0, sw=1)
        f.text(x + w / 2, 411 + 24 * j, v, 13, INK, "middle", mono=True)

f.footer("驱动收到不认识的命令号，回 -ENOTTY")
f.save(__file__, "ch07_ioctl")
