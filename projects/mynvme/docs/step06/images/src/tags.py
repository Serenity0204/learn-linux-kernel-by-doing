import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 520, "完成项怎么找回它的请求：tag 当命令号", "提交时把 rq->tag 写进 command_id；设备原样带回")
f.text(52, 118, "blk-mq 的 tag 表（每个硬件队列一张，这里画前 8 格，共 63 格）", 14, GRAY, bold=True)
vals = ["空", "空", ("读 A", GREEN), "空", "空", ("写 B", GREEN), "空", "空"]
for i in range(8):
    f.text(100 + i * 96, 142, str(i), 13, SOFT, "middle", mono=True)
f.cells(52, 150, 96, 42, [v if isinstance(v, tuple) else (v, GRAY) for v in vals], GRAY, mono=False)

f.text(52, 252, "SQ 里的命令", 14, PURPLE, bold=True)
f.box(52, 266, 260, 40, "read，command_id = 2", PURPLE, mono=False)
f.box(322, 266, 260, 40, "write，command_id = 5", PURPLE)
f.arrow(182, 264, 292, 196, PURPLE)
f.arrow(452, 264, 580, 196, PURPLE)

f.text(52, 356, "CQ 里的完成项（顺序可以和提交不同）", 14, ORANGE, bold=True)
f.box(52, 370, 260, 40, "command_id = 5，成功", ORANGE)
f.box(322, 370, 260, 40, "command_id = 2，成功", ORANGE)

f.box(690, 262, 470, 44, "rq = blk_mq_tag_to_rq(tags, cqe.command_id)", PURPLE, mono=True, size=14)
f.box(690, 326, 470, 84, "", RED)
f.text(706, 354, "设备给的数字不能直接信：", 14, INK, bold=True)
f.text(706, 378, "超出范围 → 返回 NULL；那一格没有在途请求 → 丢弃并报错", 13, INK, fit=440)
f.text(706, 398, "不检查就会结束一个不相干的请求，甚至访问已释放的内存", 13, SOFT, fit=440)
f.arrow(586, 390, 686, 292, ORANGE)
f.footer("tag 在请求结束前不会分给别人，所以同一队列里的在途命令号不会重复")
f.save(__file__, "tags")
