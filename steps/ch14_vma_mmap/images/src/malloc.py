import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "malloc(64 MB) 之后，账面和实际差了多远",
        "vmademo malloc 在虚拟机里量到的 VmSize 和 VmRSS")
steps = ["开始", "malloc(64 MB)", "写了 16 MB", "写满 64 MB", "free 之后"]
size = [996, 66536, 66536, 66536, 996]
rss = [328, 416, 16800, 65952, 412]
X0, W, Y0, H = 120, 1020, 460, 330


def y(v):
    return Y0 - v / 70000 * H


for mb in (0, 16, 32, 48, 64):
    yy = y(mb * 1024)
    f.line([(X0, yy), (X0 + W, yy)], LINE, 1)
    f.text(X0 - 10, yy + 5, f"{mb} MB", 13, SOFT, "end")
w = W / len(steps)
for i, s in enumerate(steps):
    x = X0 + i * w
    for j, (v, c) in enumerate(((size[i], PURPLE), (rss[i], ORANGE))):
        bx = x + 34 + j * 68
        top = min(y(v), Y0 - 3)
        f.rect(bx, top, 62, Y0 - top, PALE[c], c, rx=3)
        f.text(bx + 31, top - 8 - (0 if j == 0 else 0), f"{v}" , 13, c, "middle")
    f.text(x + w / 2, Y0 + 26, s, 15, anchor="middle", bold=True)
f.rect(150, 96, 22, 14, PALE[PURPLE], PURPLE, rx=2)
f.text(182, 109, "VmSize：VMA 加起来有多大（kB）", 14)
f.rect(480, 96, 22, 14, PALE[ORANGE], ORANGE, rx=2)
f.text(512, 109, "VmRSS：真正占着的物理内存（kB）", 14)
f.footer("malloc 成功只说明地址批下来了；内存是写到哪一页，才给哪一页")
f.save(__file__, "ch14_malloc")
