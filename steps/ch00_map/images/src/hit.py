import _common  # noqa: F401
from draw import *

f = Fig(1200, 460, "缓存命中和未命中：同一个 read()，走的路差很多",
        "格子里是第 3 节的站号")
names = ("read", "svc", "VFS", "查缓存", "folio", "块层", "驱动", "盘", "睡眠", "中断", "唤醒", "拷贝", "返回")
W = 76


def road(y, label, color, used, note):
    f.text(40, y + 30, label, 16, color, bold=True)
    for i, n in enumerate(names):
        x = 160 + i * W
        if i + 1 in used:
            f.rect(x, y, W - 6, 52, PALE[color], color, rx=8)
            f.text(x + (W - 6) / 2, y + 21, str(i + 1), 13, SOFT, "middle")
            f.text(x + (W - 6) / 2, y + 41, n, 14, INK, "middle")
        else:
            f.rect(x, y, W - 6, 52, WHITE, LINE, rx=8, dash="5 4")
    f.text(160, y + 82, note, 13, SOFT)


road(108, "未命中", RED, range(1, 14), "进内核、查缓存、发命令、睡眠、被中断叫醒、拷贝。慢在盘上，CPU 可以去干别的")
road(232, "命中", GREEN, (1, 2, 3, 4, 12, 13), "查缓存找到最新的页，直接拷给用户。不碰盘、不睡眠、没有中断")
f.footer("页缓存的意义：让大多数 read() 只剩下“进内核、拷贝、出来”")
f.save(__file__, "ch00_hit")
