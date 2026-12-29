import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *

f = Fig(1200, 620, "启用控制器：写一位，然后等它回话", "时间从左到右。CC.EN 是我们写的，CSTS.RDY 是控制器回的")

f.text(150, 160, "CC.EN", 16, PURPLE, "end", bold=True, mono=True)
f.text(150, 180, "我们写", 13, SOFT, "end")
f.line([(170, 130), (300, 130), (300, 180), (640, 180), (640, 130), (1000, 130)], PURPLE, 3)
f.text(150, 280, "CSTS.RDY", 16, ORANGE, "end", bold=True, mono=True)
f.text(150, 300, "设备回", 13, SOFT, "end")
f.line([(170, 250), (370, 250), (370, 300), (770, 300), (770, 250), (1000, 250)], ORANGE, 3)
f.text(1010, 135, "1", 14, SOFT)
f.text(1010, 255, "1", 14, SOFT)
f.text(1010, 305, "0", 14, SOFT)

for x in (300, 370, 640, 770):
    f.line([(x, 110), (x, 330)], LINE, 1.4, dash="5 4")
f.text(235, 112, "别人留下的状态", 13, SOFT, "middle")
f.text(300, 350, "① 写 EN=0", 14, INK, "middle", bold=True)
f.text(378, 374, "② 等 RDY=0", 14, INK, "middle", bold=True)
f.text(505, 215, "③ 写 AQA、ASQ、ACQ", 14, PURPLE, "middle", bold=True)
f.text(505, 235, "（要在 EN=1 之前）", 13, SOFT, "middle")
f.text(640, 350, "④ 写 CC，含 EN=1", 14, INK, "middle", bold=True)
f.text(782, 374, "⑤ 等 RDY=1", 14, INK, "middle", bold=True)

f.box(60, 410, 340, 76, "成功：CSTS = 0x1", GREEN, "可以发命令了", bold=True)
f.box(430, 410, 340, 76, "CSTS.CFS = 1（值 0x2）", RED, "配置它不接受：立刻放弃，返回 -EIO", bold=True)
f.box(800, 410, 340, 76, "超过 CAP.TO 还没动静", RED, "返回 -ETIMEDOUT", bold=True)
f.text(600, 508, "⑤ 之后只有这三种结局，驱动三种都要处理", 14, SOFT, "middle")

f.footer("CAP.TO = 15：最多等 15 × 500 ms，我们再加 500 ms 余量，共 8 s")
f.save(__file__, "handshake")
