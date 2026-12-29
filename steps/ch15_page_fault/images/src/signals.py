import _common  # noqa: F401
from draw import *

f = Fig(1200, 520, "SIGSEGV 还是 SIGBUS：看地址落在哪",
        "一个 5 字节的文件，映射 2 页，可读可写、共享")
# the address line
Y = 270
segs = [(40, 250, "没有 VMA", RED), (250, 420, "文件内容\n5 字节", GREEN),
        (420, 600, "同一页的余下部分", GREEN), (600, 950, "第 2 页：VMA 里，文件外", ORANGE),
        (950, 1160, "没有 VMA", RED)]
for x0, x1, s, c in segs:
    f.box(x0, Y, x1 - x0 - 4, 70, s.replace("\n", " "), c, size=14)
for x, s in ((250, "vm_start"), (600, "+4096"), (950, "vm_end = +8192")):
    f.line([(x - 2, Y - 14), (x - 2, Y + 90)], INK, 1.4, dash="4 4")
    f.text(x - 2, Y + 108, s, 13, SOFT, "middle", mono=True)
f.line([(250, 190), (946, 190)], BLUE, 2, head=True, tail=True)
f.text(598, 178, "VMA：mmap 登记的范围（2 页）", 15, BLUE, "middle", bold=True)
results = [(145, "SIGSEGV", "SEGV_MAPERR", RED), (335, "读到内容", "正常缺页", GREEN),
           (510, "读到 0", "写了也不进文件", GREEN), (775, "SIGBUS", "BUS_ADRERR", ORANGE),
           (1055, "SIGSEGV", "SEGV_MAPERR", RED)]
for x, a, b, c in results:
    f.text(x, 132, a, 17, c, "middle", bold=True)
    f.text(x, 154, b, 13, SOFT, "middle")
f.footer("SEGV：这个地址不归你，或不许这样访问；SIGBUS：地址归你，但背后拿不出数据")
f.save(__file__, "ch15_signals")
