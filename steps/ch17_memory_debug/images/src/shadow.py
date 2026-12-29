from _common import *

f = Fig(1200, 600, "影子内存：每 8 字节用 1 字节记账", "kmalloc(20) 落在 kmalloc-32 的对象里；影子值取自 lab 17/1 的真实报告")
x0, w = 140, 25
f.text(32, 140, "内存", 16, bold=True)
for i in range(40):
    x = x0 + i * w
    c, s = (GREEN, "") if i < 20 else (RED, "")
    if i < 20:
        f.rect(x, 118, w, 40, PALE[GREEN], GREEN, rx=3, sw=1.2)
    elif i < 32:
        f.rect(x, 118, w, 40, PALE[RED], RED, rx=3, sw=1.2)
    else:
        f.rect(x, 118, w, 40, PALE[GRAY], GRAY, rx=3, sw=1.2)
    if i < 32:
        f.text(x + w / 2, 143, str(i), 12, anchor="middle", mono=True)
for a, b, s, c in ((0, 20, "申请的 20 字节", GREEN), (20, 32, "对象尾部的余量", RED), (32, 40, "对象之外", GRAY)):
    f.line([(x0 + a * w + 2, 104), (x0 + b * w - 2, 104)], c, 3)
    f.text(x0 + (a + b) / 2 * w, 96, s, 14, c, "middle")

f.text(32, 262, "影子", 16, bold=True)
vals = [("00", GREEN), ("00", GREEN), ("04", GOLD), ("fc", RED), ("fc", GRAY)]
for i, (v, c) in enumerate(vals):
    x = x0 + i * 8 * w
    f.box(x + 30, 238, 8 * w - 60, 46, v, c, size=20, mono=True)
    f.line([(x + 4, 162), (x + 4, 176), (x + 30, 236)], c, 1.4)
    f.line([(x + 8 * w - 4, 162), (x + 8 * w - 4, 176), (x + 8 * w - 30, 236)], c, 1.4)

items = [
    (GREEN, "00", "这 8 字节全部可访问"),
    (GOLD, "01–07", "只有前 N 个字节可访问（这里是 4）"),
    (RED, "fc", "slab 红区：一碰就报"),
    (GRAY, "fb / fa", "已释放的对象"),
    (GRAY, "f1–f4", "栈变量之间的红区"),
]
for i, (c, v, s) in enumerate(items):
    x, y = 60 + (i % 3) * 380, 330 + (i // 3) * 52
    f.box(x, y, 82, 34, v, c, size=15, mono=True)
    f.text(x + 94, y + 23, s, 14)

f.rect(32, 438, 1136, 64, WHITE, LINE)
f.text(52, 466, "查一次访问：影子地址 = (内存地址 >> 3) + 固定偏移", 15, bold=True)
f.text(52, 490, "访问下标 20 的字节：20 ÷ 8 = 第 2 个影子字节（从 0 数），值 04；20 % 8 = 4，不小于 4 → 越界。", 14)
f.footer("编译器在每次读写前插一段检查；代价是约 1/8 的内存和几倍的时间。")
f.save(__file__, "ch17_shadow")
