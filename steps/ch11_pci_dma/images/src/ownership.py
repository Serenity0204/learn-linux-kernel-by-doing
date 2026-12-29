import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "streaming 映射：缓冲区同一时刻只归一方", "DMA_FROM_DEVICE、经过 bounce buffer 的情况：原来内容是 0x11，卡要写入 0xaa")

X = [190, 340, 600, 790, 1000, 1160]
for x, name in zip(X[1:5], ["map", "DMA 完成", "sync_for_cpu", "unmap"]):
    f.line([(x, 122), (x, 500)], LINE, 1.6, dash="5 5")
    f.text(x, 114, name, 14, PURPLE, "middle", mono=True, bold=True)

def row(y, name):
    f.text(40, y + 28, name, 15, bold=True)

row(132, "缓冲区归谁")
f.box(X[0], 132, X[1] - X[0], 44, "CPU", BLUE)
f.box(X[1], 132, X[3] - X[1], 44, "设备（CPU 别碰）", ORANGE)
f.box(X[3], 132, X[5] - X[3], 44, "CPU", BLUE)

row(208, "卡的 DMA")
f.line([(X[0], 230), (X[5], 230)], LINE, 2)
f.box(X[1] + 20, 208, X[2] - X[1] - 20, 44, "约 100 ms 后写入", ORANGE, size=14)

row(300, "bounce 副本")
f.box(X[1], 300, X[2] - X[1], 46, "0x11", GRAY, mono=True)
f.box(X[2], 300, X[4] - X[2], 46, "0xaa（设备写在这里）", ORANGE, size=14)

row(400, "你的缓冲区")
f.box(X[0], 400, X[3] - X[0], 46, "0x11", GRAY, mono=True)
f.box(X[3], 400, X[5] - X[3], 46, "0xaa", GREEN, mono=True)

f.arrow(X[1] + 14, 398, X[1] + 14, 350, GRAY, "复制")
f.arrow(X[3] - 14, 350, X[3] - 14, 398, GREEN)
f.text(X[3] - 24, 379, "复制", 13, GREEN, "end")
f.text((X[2] + X[3]) / 2 - 30, 482, "这时读：拿到 0x11（错）", 15, RED, "middle")
f.line([((X[2] + X[3]) / 2 - 30, 464), ((X[2] + X[3]) / 2 - 30, 450)], RED, 2, head=True)
f.text((X[3] + X[4]) / 2 + 40, 482, "这时读：0xaa（对）", 15, GREEN, "middle")

f.footer("sync 和 unmap 才是“把数据交还给 CPU”的动作；DMA 做完了，不等于你读得到", "没有 bounce buffer 的一致性机器上两行恰好是同一块内存，写错了也看不出来")
f.save(__file__, "ch11_ownership")
