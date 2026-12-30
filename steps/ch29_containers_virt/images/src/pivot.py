import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../tools"))
from draw import *

f = Fig(1200, 560, "pivot_root 换掉整棵挂载树的根", "chroot 只是改了“从哪里开始看”，旧的树还挂着；pivot_root 之后把旧根卸掉，就没有路回去了")


def node(x, y, text, color, w=150):
    f.box(x - w / 2, y, w, 34, text, color, size=13, mono=True)


def tree(x0, title, root, kids, color):
    f.text(x0 + 170, 110, title, 16, color, "middle", bold=True)
    node(x0 + 170, 128, root, color, 190)
    for i, (name, c, sub) in enumerate(kids):
        y = 196 + i * 62
        f.line([(x0 + 95, 162), (x0 + 95, y + 17), (x0 + 140, y + 17)], LINE)
        node(x0 + 220, y, name, c, 160)
        if sub:
            f.text(x0 + 220, y + 50, sub, 12, SOFT, "middle")


tree(32, "① 开始：新 namespace 里的副本", "/  (宿主的根)", [("/proc", GRAY, ""), ("/home", GRAY, ""), ("/tmp/rootfs", BLUE, "bind 到自己，成为挂载点")], GRAY)
tree(422, "② pivot_root(\".\", \".\")", "/  (rootfs)", [("旧根（叠在 / 上）", RED, "还在，还能走进去")], GOLD)
tree(812, "③ umount2(\".\", MNT_DETACH)", "/  (rootfs)", [("/proc（新挂的）", GREEN, "只看得到自己的进程")], GREEN)
f.arrow(378, 145, 422, 145, INK)
f.arrow(768, 145, 812, 145, INK)
f.box(32, 420, 1136, 56, "只做 chroot(\"/tmp/rootfs\")：容器里的 root 再 chroot 一次子目录，然后一路 cd .. 就走出去了（lab 29/1 第 2 步亲手试）", RED, size=14)
f.footer("换根要在自己的挂载 namespace 里做，而且先把 / 设成 private，否则改动会传回宿主机")
f.save(__file__, "ch29_pivot")
