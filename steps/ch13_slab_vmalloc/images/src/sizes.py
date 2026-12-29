import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 580, "kmalloc 按档发货：你要多少，实际占多少",
        "实心是你要的字节，浅色是白占的部分；横条按占用量的比例画在各自的格子里")

f.text(48, 108, "请求", 15, SOFT)
f.text(150, 108, "实际占用", 15, SOFT)
f.text(1010, 108, "来自", 15, SOFT)
rows = [(1, 8, "kmalloc-8"), (100, 128, "kmalloc-128"), (130, 192, "kmalloc-192"),
        (513, 1024, "kmalloc-1k"), (4097, 8192, "kmalloc-8k"), (8193, 16384, "伙伴系统，order 2"),
        (100000, 131072, "伙伴系统，order 5")]
for i, (ask, got, src) in enumerate(rows):
    y = 124 + i * 50
    c = ORANGE if "伙伴" in src else PURPLE
    f.text(120, y + 22, str(ask), 15, INK, "end", mono=True)
    f.rect(150, y, 640, 32, PALE[c], c, rx=4, sw=1.4)
    f.rect(150, y, max(4, 640 * ask / got), 32, c, rx=4)
    f.text(806, y + 22, f"{got} 字节", 15, INK)
    waste = 100 * (got - ask) // got
    f.text(912, y + 22, f"浪费 {waste}%", 14, RED if waste >= 30 else SOFT)
    f.text(1010, y + 22, src, 14, c)
f.footer("刚好跨过一档的大小最亏；超过 8192 字节就不走 slab，直接向伙伴系统要整页")
f.save(__file__, "ch13_sizes")
