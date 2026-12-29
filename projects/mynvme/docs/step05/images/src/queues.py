import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 620, "建一对 I/O 队列要走的顺序", "全部通过 admin 队列完成；红字是顺序颠倒的后果")
f.box(100, 92, 300, 44, "驱动", PURPLE, bold=True)
f.box(800, 92, 300, 44, "控制器", ORANGE, bold=True)
f.line([(250, 136), (250, 500)], PURPLE, dash="4 5", sw=1.4)
f.line([(950, 136), (950, 500)], ORANGE, dash="4 5", sw=1.4)


def msg(y, text, note, color=PURPLE):
    f.arrow(252, y, 946, y, color)
    f.text(600, y - 9, text, 15, INK, "middle", mono=False, fit=690)
    f.text(600, y + 19, note, 13, SOFT, "middle", fit=690)


msg(178, "① Set Features（Number of Queues）：我想要 N 对", "回答是它实际给几对，可能和你要的不一样")
f.text(60, 232, "分配 SQ、CQ 内存", 13, PURPLE)
msg(248, "② Create I/O CQ（qid 1，CQ 的地址、大小）", "结果要放到哪里")
msg(318, "③ Create I/O SQ（qid 1，SQ 的地址、大小、cqid = 1）", "命令从哪里取；完成项写到 cqid 指的那个 CQ")
f.text(600, 362, "先建 SQ 的话，它引用的 CQ 还不存在：QEMU 回状态 0x4100（Completion Queue Invalid）", 13, RED, "middle", fit=900)
f.rect(300, 378, 600, 36, PALE[GREEN], GREEN, rx=8)
f.text(600, 401, "可以读写了：命令写进 SQ 1，敲 SQ 1 的门铃", 14, INK, "middle")
msg(446, "④ Delete I/O SQ（qid 1）", "拆的时候反过来：先拆引用别人的", GRAY)
msg(496, "⑤ Delete I/O CQ（qid 1）", "这时已经没有 SQ 指着它了", GRAY)
f.footer("CQ 先建后删，SQ 后建先删：任何时刻都没有 SQ 指向一个不存在的 CQ")
f.save(__file__, "queues")
