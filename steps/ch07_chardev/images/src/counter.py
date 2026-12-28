import os
import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "tools"))
from draw import *

f = Fig(1200, 620, "驱动就像一个服务窗口", "用户程序只能排在窗外；东西要经过递物口，由办事员亲手搬进搬出")

# the two sides of the wall
f.rect(32, 96, 470, 424, PALE[BLUE], rx=14)
f.rect(560, 96, 608, 424, PALE[PURPLE], rx=14)
f.text(54, 126, "大厅 = 用户态", 16, BLUE, bold=True)
f.text(1146, 126, "柜台里面 = 内核态", 16, PURPLE, "end", bold=True)

# the glass wall with a tray slot
f.rect(502, 96, 58, 250, "#EAF6FB", GRAY, rx=4)
f.rect(502, 414, 58, 106, "#EAF6FB", GRAY, rx=4)
for y in (130, 190, 250):
    f.line([(514, y + 34), (546, y)], WHITE, 4)

# the window number plate
f.rect(444, 160, 176, 66, WHITE, INK, rx=10, shadow=True)
f.text(532, 186, "窗口号 = 设备号", 13, SOFT, "middle")
f.text(532, 214, "10 : 257", 22, INK, "middle", bold=True, mono=True)

# the hand-over tray with a parcel
f.rect(452, 396, 158, 16, "#94A3B8", rx=6)
f.rect(500, 366, 62, 30, PALE[GOLD], GOLD, rx=3)
f.line([(531, 366), (531, 396)], GOLD, 2)
f.rect(464, 424, 134, 66, WHITE, INK, rx=10, shadow=True)
f.text(531, 445, "递物口", 14, INK, "middle", bold=True)
f.text(531, 464, "copy_to_user", 12, INK, "middle", mono=True)
f.text(531, 480, "copy_from_user", 12, INK, "middle", mono=True)

# the customer and two people in the queue
f.person(360, 300, BLUE, 1.7)
f.person(190, 318, GRAY, 1.3)
f.person(96, 318, GRAY, 1.3)
f.text(360, 408, "顾客 = 用户程序", 15, INK, "middle", bold=True)
f.text(143, 408, "排队的其他进程", 13, SOFT, "middle")

# speech bubble
f.rect(196, 156, 214, 68, WHITE, BLUE, rx=16)
f.raw(f'<path d="M330 222 L350 256 L360 222 z" fill="{WHITE}" stroke="{BLUE}" stroke-width="1.8"/>')
f.line([(332, 222), (358, 222)], WHITE, 3)
f.text(303, 184, "“给我 100 个字节”", 15, INK, "middle")
f.text(303, 208, "read(fd, buf, 100)", 13, BLUE, "middle", mono=True)

# the clerk behind the counter
f.person(690, 290, PURPLE, 1.8)
f.text(690, 400, "办事员 = 驱动", 15, INK, "middle", bold=True)
f.text(690, 422, "只按规定的几种业务办事", 13, SOFT, "middle")

# the service menu
f.rect(792, 146, 176, 212, WHITE, PURPLE, rx=8, shadow=True)
f.text(880, 174, "业务清单", 15, PURPLE, "middle", bold=True)
f.text(880, 194, "file_operations", 12, SOFT, "middle", mono=True)
for i, s in enumerate(["open      挂号", "read      取件", "write     寄件", "ioctl     特殊业务", "release   销号"]):
    f.line([(808, 208 + 29 * i), (952, 208 + 29 * i)], "#E2E8F0", 1.2)
    f.text(814, 228 + 29 * i, s, 13, INK)

# the store room: shelves with parcels
f.text(1070, 162, "仓库 = 内核缓冲区", 14, INK, "middle", bold=True)
f.rect(994, 176, 152, 236, "#F8F5FF", PURPLE, rx=6)
for row in range(3):
    y = 244 + 76 * row
    f.line([(1000, y), (1140, y)], PURPLE, 4)
    for col in range(3):
        if (row, col) not in ((0, 2), (2, 1), (2, 2)):
            x = 1008 + 45 * col
            f.rect(x, y - 36, 34, 32, PALE[GOLD], GOLD, rx=3)
            f.line([(x + 17, y - 36), (x + 17, y - 4)], GOLD, 1.5)

# the clerk carries data through the slot
f.arrow(652, 381, 578, 381, GREEN)
f.arrow(490, 381, 404, 362, GREEN)

f.footer("顾客永远进不了仓库；办事员也绝不照着顾客给的地址直接伸手，一律走递物口")
f.save(__file__, "ch07_counter")
