import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 640, "七个 bio 合成一个 request", "本章跟踪里 jbd2 写日志的一段：扇区 128 起，每个 bio 8 扇区（4 KiB）")

f.text(32, 120, "① 文件系统提交 bio", 16, PURPLE, bold=True)
for i in range(7):
    f.box(260 + 126 * i, 96, 112, 42, f"{128 + 8 * i} + 8", PURPLE, size=14, mono=True)

f.text(32, 212, "② plug：先攒着", 16, BLUE, bold=True)
f.text(32, 236, "后来的接在尾部（backmerge）", 13, SOFT)
f.rect(252, 180, 898, 76, WHITE, BLUE, dash="6 4")
f.box(264, 196, 874, 44, "一个 request：bio → bio → bio → bio → bio → bio → bio", BLUE, size=14)
for i in range(7):
    f.arrow(316 + 126 * i, 138, 316 + 126 * i, 178, GRAY)

f.text(32, 332, "③ unplug：下发", 16, ORANGE, bold=True)
f.box(264, 304, 874, 48, "128 + 56（28672 字节）", ORANGE, size=16, mono=True)
f.arrow(700, 256, 700, 302, ORANGE, "block_rq_issue", mono=True)

f.text(32, 424, "④ 进硬件队列", 16, ORANGE, bold=True)
f.box(264, 392, 420, 56, "硬件队列：提交者 CPU 对应的那个", ORANGE, "queue_rq() → 设备")
f.box(718, 392, 420, 56, "另一个硬件队列", GRAY, "这次空着")
f.arrow(474, 352, 474, 390, ORANGE)
f.text(32, 490, "⑤ 完成", 16, GREEN, bold=True)
f.box(264, 470, 874, 40, "中断 → 结束 request → 逐个调用 7 个 bio 的 bi_end_io", GREEN, size=14)
f.arrow(474, 448, 474, 468, GREEN)

f.footer("bio 描述“哪些内存、写到哪里”；request 是驱动收到的工作单，可以装下好几个相邻的 bio")
f.save(__file__, "ch27_bio")
