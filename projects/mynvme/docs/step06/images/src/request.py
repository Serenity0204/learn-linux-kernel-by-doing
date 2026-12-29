import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 760, "一个请求的一生", "从上往下是时间。左右两列是主机上的两个上下文")
for x, name, c in ((40, "进程（提交）", BLUE), (330, "blk-mq", GRAY), (620, "mynvme", PURPLE), (910, "控制器", ORANGE)):
    f.box(x, 90, 250, 40, name, c, bold=True)
    f.line([(x + 125, 130), (x + 125, 640)], c, dash="3 6", sw=1.2)


def step(x, y, text, color, mono=True, w=250):
    f.rect(x, y, w, 34, PALE[color], color, rx=6, sw=1.4)
    f.text(x + w / 2, y + 22, text, 13, INK, "middle", mono=mono, fit=w - 8)


step(40, 148, "read()（O_DIRECT）", BLUE)
f.arrow(290, 165, 326, 165)
step(330, 148, "分配请求和 tag", GRAY, False)
f.arrow(580, 182, 640, 200)
step(620, 200, "queue_rq()", PURPLE)
step(620, 242, "dma_map_sg + PRP", PURPLE)
step(620, 284, "blk_mq_start_request()", PURPLE)
step(620, 326, "SQE：cid = rq->tag，敲门铃", PURPLE, False)
f.arrow(870, 343, 930, 370, PURPLE)
step(910, 370, "取命令，DMA 数据", ORANGE, False)
step(910, 412, "写 CQ 项，发 MSI-X", ORANGE, False)
f.arrow(908, 440, 872, 466, ORANGE)
f.text(1035, 470, "中断", 13, ORANGE, "middle")
step(620, 468, "mynvme_irq() → 读 CQ", PURPLE, False)
step(620, 510, "blk_mq_tag_to_rq(cid)", PURPLE)
step(620, 552, "blk_mq_complete_request()", PURPLE)
f.arrow(618, 569, 582, 596)
step(330, 596, "调 .complete", GRAY, False)
step(620, 596, "解除映射；end_request()", PURPLE, False)
f.arrow(580, 613, 616, 613)
f.arrow(618, 624, 290, 660, BLUE)
step(40, 650, "read() 返回", BLUE)
f.text(330, 380, "进程在这里睡眠", 13, SOFT)
f.line([(315, 200), (315, 640)], BLUE, sw=1.2, dash="2 4")
f.footer("start_request 之后才可能完成；end_request 之后这个请求和它的 tag 就不再归你")
f.save(__file__, "request")
