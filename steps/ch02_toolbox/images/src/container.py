import _common  # noqa: F401
from draw import *

f = Fig(1200, 520, "container_of：从成员的地址倒推整个结构体", "lab 里的 struct person，arm64 上的真实偏移（字节）")
X, S = 90, 12.6  # pixels per byte


def part(a, b, color, label, sub):
    f.rect(X + a * S, 200, (b - a) * S, 84, PALE[color], color, rx=4)
    f.text(X + (a + b) / 2 * S, 236, label, 15, INK, "middle", mono=True, fit=(b - a) * S - 4)
    f.text(X + (a + b) / 2 * S, 262, sub, 12, SOFT, "middle", fit=(b - a) * S - 4)


part(0, 16, GRAY, "name[16]", "16 字节")
part(16, 20, GRAY, "score", "4")
part(20, 24, GOLD, "空", "对齐")
part(24, 40, GREEN, "node", "list_head 16")
part(40, 56, GRAY, "hnode", "16")
part(56, 80, PURPLE, "rb", "rb_node 24")
for off in (0, 16, 20, 24, 40, 56, 80):
    f.line([(X + off * S, 286), (X + off * S, 298)], INK, 1.5)
    f.text(X + off * S, 316, str(off), 13, INK, "middle", mono=True)

f.text(X + 24 * S + 8, 122, "链表只认得 node，手里的指针是它", 14, GREEN)
f.arrow(X + 24 * S, 110, X + 24 * S, 196, GREEN)
f.text(X + 24 * S + 8, 146, "pos = 0x…1018", 15, GREEN, mono=True)

f.text(X + 8, 122, "想要的是结构体开头", 14, RED)
f.arrow(X, 110, X, 196, RED)
f.text(X + 8, 146, "p = 0x…1000", 15, RED, mono=True)

f.line([(X + 24 * S, 340), (X + 24 * S, 366), (X, 366), (X, 336)], RED, 2.4, head=True)
f.text(X + 12 * S, 390, "减去 offsetof(struct person, node) = 24 = 0x18", 14, RED, "middle")
f.text(720, 368, "container_of(pos, struct person, node)", 15, INK, mono=True)
f.text(720, 392, "只是一次减法，偏移在编译时就知道", 14, SOFT)
f.footer("节点嵌在数据里面；要回到数据，用节点地址减去它在结构体里的偏移")
f.save(__file__, "ch02_container")
