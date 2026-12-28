import _common  # noqa: F401
from draw import *

f = Fig(1200, 660, "放一次锁，要惊动几个 CPU？", "CPU0 放锁，CPU1～3 在等；方框里是各 CPU 缓存中正在盯着的缓存行（cache line）")


def cpu(x, y, i, line, color, note):
    f.rect(x, y, 112, 112, WHITE, GRAY, rx=10, shadow=True)
    f.text(x + 56, y + 24, f"CPU{i}", 14, INK, "middle", bold=True)
    for k in range(5):
        f.line([(x - 8, y + 26 + k * 16), (x, y + 26 + k * 16)], GRAY, 3)
    f.box(x + 8, y + 38, 96, 36, line, color, size=13)
    f.text(x + 56, y + 98, note, 13, color if color != GRAY else SOFT, "middle")


f.text(40, 112, "ticket：大家盯同一行", 17, RED, bold=True)
f.box(420, 130, 360, 50, "lock：owner | next", ORANGE, size=15, mono=True)
for i, (line, c, note) in enumerate([("owner++", PURPLE, "写：放锁"), ("作废", RED, "重新读取"),
                                     ("作废", RED, "重新读取"), ("作废", RED, "重新读取")]):
    x = 250 + i * 200
    cpu(x, 224, i, line, c, note)
    if i:
        f.arrow(600, 182, x + 56, 220, RED, dash="6 4")
    else:
        f.arrow(x + 56, 222, 530, 182, PURPLE)
f.text(1130, 270, "3 个都失效", 15, RED, "end", bold=True)
f.text(1130, 296, "只有 1 个能进", 14, SOFT, "end")

f.line([(32, 362), (1168, 362)], LINE, 1.5)
f.text(40, 394, "MCS：各盯自己的节点", 17, GREEN, bold=True)
nodes = [("写 node1", PURPLE, "放锁"), ("node1", GREEN, "被叫到"),
         ("node2", GRAY, "缓存没动"), ("node3", GRAY, "缓存没动")]
for i, (line, c, note) in enumerate(nodes):
    x = 250 + i * 200
    cpu(x, 418, i, line, c, note)
f.line([(306, 416), (306, 398), (506, 398), (506, 416)], PURPLE, head=True)
f.text(406, 392, "locked = 1", 13, PURPLE, "middle", mono=True)
f.text(1130, 464, "只有 1 个失效", 15, GREEN, "end", bold=True)
f.text(1130, 490, "别人照旧转圈", 14, SOFT, "end")

f.footer("等待者为 N 时，ticket 每次交接要让 N 个缓存各取一次新行；MCS 只让下一个取一次")
f.save(__file__, "ch20_bounce")
