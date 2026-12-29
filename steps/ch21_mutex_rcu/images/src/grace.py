"""A grace period on a timeline."""
import _common  # noqa: F401
from draw import *

f = Fig(1200, 540, "宽限期只等「已经开始」的读者", "时间向右；写者在 t0 摘下旧对象，到 t1 才能放心释放")

X0, X1 = 340, 770
for y, name in ((130, "CPU 0 读者 A"), (185, "CPU 1 读者 B"), (240, "CPU 2 读者 C"), (295, "CPU 3 写者")):
    f.text(32, y + 24, name, 15)
    f.line([(160, y + 36), (1168, y + 36)], LINE, 1.2)

f.rect(X0, 112, X1 - X0, 232, "#F3EFFD", PURPLE, rx=8, dash="6 4")
f.text((X0 + X1) / 2, 370, "宽限期（grace period）", 16, PURPLE, "middle", bold=True)

f.box(200, 132, 380, 36, "读临界区（拿到的是旧对象）", BLUE, size=13)
f.box(280, 187, 490, 36, "读临界区（拿到的是旧对象）", BLUE, size=13)
f.box(520, 242, 500, 36, "读临界区：开始得晚，只看得到新对象", GREEN, size=13)
f.box(180, 297, 130, 36, "做好新对象", GRAY, size=13)
f.box(314, 297, 52, 36, "换上", ORANGE, size=13)
f.box(370, 297, 396, 36, "synchronize_rcu()：写者在睡", PURPLE, size=13)
f.box(774, 297, 140, 36, "kfree(旧)", RED, size=13)

f.text(X0, 100, "t0", 15, PURPLE, "middle", bold=True, mono=True)
f.text(X1, 100, "t1", 15, PURPLE, "middle", bold=True, mono=True)
f.line([(X1, 112), (X1, 344)], PURPLE, 2)

f.text(32, 404, "静止状态（quiescent state）：一个肯定不在读临界区里的时刻，例如上下文切换、空闲、回到用户态。", 15)
f.text(32, 430, "t0 之后每个 CPU 都经过一次静止状态（且被抢占的读者都退出了），t0 之前开始的读者就一定结束了。", 15)
f.footer("读者 C 跨过了 t1 也没关系：它从来没拿到过旧对象")
f.save(__file__, "ch21_grace")
