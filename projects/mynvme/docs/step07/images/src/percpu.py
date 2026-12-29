import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 660, "每个 CPU 一对队列：中断回到发命令的那个 CPU", "4 个 CPU、4 对 I/O 队列（本项目虚拟机的配置）")
for i in range(4):
    x = 40 + i * 270
    f.box(x, 92, 250, 44, "CPU %d" % i, BLUE, bold=True)
    f.arrow(x + 125, 138, x + 125, 166, BLUE)
    f.box(x, 168, 250, 44, "hctx %d（mq/%d）" % (i, i), GRAY)
    f.arrow(x + 125, 214, x + 125, 242, PURPLE)
    f.rect(x, 244, 250, 112, WHITE, GREEN, rx=10, shadow=True)
    f.text(x + 125, 268, "主机内存里的队列对 %d" % (i + 1), 13, GREEN, "middle", bold=True)
    f.text(x + 14, 298, "SQ", 13, INK, mono=True)
    f.cells(x + 46, 280, 32, 28, ["", "", "", "", "", ""], GREEN)
    f.text(x + 14, 338, "CQ", 13, INK, mono=True)
    f.cells(x + 46, 320, 32, 28, ["", "", "", "", "", ""], GREEN)
    f.arrow(x + 125, 358, x + 125, 398, PURPLE)
    f.arrow(x + 190, 398, x + 190, 358, ORANGE)
    f.text(x + 58, 383, "门铃", 12, PURPLE)
    f.text(x + 198, 383, "DMA", 12, ORANGE)
    f.box(x, 444, 250, 44, "向量 %d → 只投给 CPU %d" % (i + 1, i), ORANGE)
    f.line([(x, 466), (x - 10, 466), (x - 10, 114), (x - 2, 114)], ORANGE, dash="6 4", head=True, sw=1.8)
f.box(40, 400, 1060, 36, "NVMe 控制器：哪个 CQ 用哪个向量，是 Create I/O CQ 时告诉它的", ORANGE, size=14)
f.box(40, 508, 1060, 40, "向量 0 留给 admin 队列（pre_vectors = 1）：不参与 CPU 分配；本驱动轮询 admin，不给它装处理函数", GRAY, size=14)
f.footer("提交和完成在同一个 CPU：队列之间不抢锁，请求的数据还热在缓存里")
f.save(__file__, "percpu")
