from _common import *

f = Fig(1200, 700, "x86_64 的栈：返回地址混在旧垃圾里", "lab 26/2 的一份现场；地址从低（RSP）到高，每格 8 字节，只写了低位")
X, W, H = 190, 250, 30
rows = [
    ("c90", "f579d844", GOLD, "submit 压的 %rbx"), ("c98", "a000016a", GREEN, "返回 lkdx_direct+0x4a"),
    ("cb0", "a0000086", RED, "旧值：prepare 留下的"), ("cb8", "9372b442", GOLD, "direct 压的 %rbx ＝ sector"),
    ("...", "...", GRAY, ""), ("ce0", "a00001e2", GREEN, "返回 lkdx_read+0x52"),
    ("d00", "a0000086", RED, "旧值"), ("...", "...", GRAY, ""),
    ("d28", "bde4b1d2", GOLD, "read 压的 %r12 ＝ req_id"), ("d30", "a0000299", GREEN, "返回 lkdx_request+0x39"),
    ("...", "...", GRAY, ""), ("d50", "a0000316", GREEN, "返回 lkdx_init+0x66"),
    ("d58", "a00002b0", RED, "函数指针，不是返回地址"), ("d70", "812011dc", GREEN, "返回 do_one_initcall+0x6c"),
]
for i, (addr, val, c, note) in enumerate(rows):
    y = 92 + i * (H + 3)
    f.text(X - 12, y + 20, "…" + addr if addr != "..." else "…", 13, SOFT, "end", mono=True)
    f.rect(X, y, W, H, PALE[c], c, rx=4, sw=1.4)
    f.text(X + W / 2, y + 20, val if val != "..." else "⋮", 14, INK, "middle", mono=True)
    f.text(X + W + 16, y + 20, note, 14, c if c != GRAY else SOFT)


def span(first, last, label):
    y1, y2 = 92 + first * (H + 3), 92 + last * (H + 3) + H
    f.line([(800, y1), (816, y1), (816, y2), (800, y2)], PURPLE, 1.8)
    f.text(830, (y1 + y2) / 2 + 5, label, 14, PURPLE)


span(0, 1, "lkdx_submit 的栈帧")
span(2, 5, "lkdx_direct：5 个 push ＋ 0x18")
span(6, 9, "lkdx_read：3 个 push ＋ 0x30")
span(10, 11, "lkdx_request：3 个 push")
span(12, 13, "lkdx_init：3 个 push")
f.text(96, 110, "RSP →", 14, INK, "middle", bold=True)
f.footer("序言告诉你一帧有多大：跳过它，下一格才是返回地址；长得像地址的不一定是", h=44)
f.save(__file__, "ch26_x86stack")
