import _common  # noqa: F401
from draw import *

f = Fig(1200, 640, "同样四个 VMA：旧的红黑树加链表，和现在的 maple tree",
        "6.1 起的做法：一个节点里放一排分界点，空洞也直接记在树里")

f.panel(40, 100, 500, 440, "6.0 以前：红黑树 + 双向链表", GRAY)
nodes = {"A": (130, 260), "B": (230, 190), "C": (340, 260), "D": (440, 330)}
labels = {"A": "A 1–3", "B": "B 5–8", "C": "C 8–9", "D": "D 14–20"}
for a, b in (("B", "A"), ("B", "C"), ("C", "D")):
    f.line([nodes[a], nodes[b]], GRAY, 2)
for k, (x, y) in nodes.items():
    f.rect(x - 46, y - 22, 92, 44, PALE[GRAY], GRAY, rx=20)
    f.text(x, y + 5, labels[k], 14, anchor="middle")
for i, k in enumerate("ABCD"):
    f.box(80 + i * 112, 412, 76, 40, k, GOLD)
    if i < 3:
        f.arrow(156 + i * 112, 432, 192 + i * 112, 432, GOLD, both=True)
f.text(290, 396, "按地址顺序再串一遍，方便找下一个", 13, SOFT, "middle")
f.text(290, 490, "查找要逐层跳节点，每跳一次多半是一次缓存未命中", 13, RED, "middle")
f.text(290, 514, "两套指针要一起维护，读者不好做到无锁", 13, RED, "middle")

f.panel(570, 100, 590, 440, "现在：maple tree（示意：一个叶节点）", GREEN)
f.text(600, 176, "分界点（pivot）：每一段的最后一个地址", 14, SOFT)
piv = ["0", "2", "4", "7", "8", "13", "19", "max"]
vals = ["空", "A", "空", "B", "C", "空", "D", "空"]
for i, (p, v) in enumerate(zip(piv, vals)):
    x = 600 + i * 66
    f.rect(x, 190, 66, 36, PALE[GOLD], GOLD, rx=2)
    f.text(x + 33, 213, p, 14, anchor="middle", mono=True)
    color = GRAY if v == "空" else GREEN
    f.line([(x + 33, 226), (x + 33, 262)], color, 1.6, head=True)
    f.rect(x + 4, 266, 58, 50, WHITE if v == "空" else PALE[GREEN], color, rx=6, dash="4 3" if v == "空" else None)
    f.text(x + 33, 296, v, 15, anchor="middle", bold=v != "空", color=SOFT if v == "空" else INK)
f.text(600, 362, "查地址 6：在一小段连续内存里比分界点，", 15)
f.text(600, 388, "4 < 6 ≤ 7，就是 B。", 15)
f.text(600, 432, "64 位上节点 256 字节，叶节点最多 16 段，树很矮", 14, GREEN)
f.text(600, 458, "空闲区间本身就是条目：mmap 找空位不用另外记账", 14, GREEN)
f.text(600, 484, "改节点时换新的、旧的等 RCU 宽限期：读者可以不拿锁", 14, GREEN)
f.text(600, 510, "区间用页号示意，实际存的是字节地址", 13, SOFT)
f.footer("一个节点管一排区间：比较多、跳转少，对缓存友好")
f.save(__file__, "ch14_maple")
