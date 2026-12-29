import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 520, "把 CAP = 0x004018200f0107ff 拆开", "64 位按字段切开；下面是 QEMU 实际给的值（宽度只是示意，不按比例）")

fields = [  # bits, name, raw value, meaning, width
    ("55:52", "MPSMAX", "4", "最大页 64 KiB", 150),
    ("51:48", "MPSMIN", "0", "最小页 4 KiB", 150),
    ("44:37", "CSS", "0xc1", "支持 NVM 命令集", 170),
    ("35:32", "DSTRD", "0", "doorbell 间隔 4 B", 170),
    ("31:24", "TO", "0x0f", "15 × 500 ms", 150),
    ("16", "CQR", "1", "队列须物理连续", 140),
    ("15:0", "MQES", "0x07ff", "最多 2048 项", 150),
]
x = 40
for bits, name, val, mean, w in fields:
    f.text(x + w / 2, 118, "bit " + bits, 13, SOFT, "middle", mono=True)
    f.box(x, 130, w - 10, 60, name, ORANGE, mono=True, bold=True)
    f.line([(x + (w - 10) / 2, 192), (x + (w - 10) / 2, 216)], ORANGE, head=True)
    f.box(x, 220, w - 10, 46, val, GRAY, mono=True, size=17)
    f.text(x + (w - 10) / 2, 292, mean, 13, INK, "middle", fit=w - 2)
    x += w

f.rect(40, 320, 1120, 108, WHITE, PURPLE, rx=12, shadow=True)
f.text(60, 350, "代码里不要自己移位，用 <linux/nvme.h> 的宏", 15, PURPLE, bold=True)
f.text(60, 380, "NVME_CAP_TIMEOUT(cap)  →  ((cap) >> 24) & 0xff  →  15", 15, INK, mono=True)
f.text(60, 408, "NVME_CAP_STRIDE(cap)   →  ((cap) >> 32) & 0xf   →  0", 15, INK, mono=True)

f.footer("驱动里的超时、页大小、doorbell 地址都从 CAP 算出来，不写死")
f.save(__file__, "cap_fields")
