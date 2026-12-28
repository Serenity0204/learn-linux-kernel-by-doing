import _common  # noqa: F401
from draw import *

f = Fig(1200, 620, "酒店前台：客人按铃，总机分拣，服务员处理", "设备＝房间里的客人，GIC＝总机，CPU＝服务员")


def bell(x, y, lit):
    f.raw(f'<path d="M{x-16} {y} q0 -22 16 -22 q16 0 16 22 z" fill="{PALE[RED] if lit else PALE[GRAY]}" '
          f'stroke="{RED if lit else GRAY}" stroke-width="2"/>')
    f.line([(x - 22, y + 3), (x + 22, y + 3)], INK, 2.5)
    f.circle(x, y - 25, 4, RED if lit else GRAY)
    if lit:
        for dx in (-1, 1):
            f.line([(x + 23 * dx, y - 22), (x + 33 * dx, y - 30)], RED, 2)


for i, (name, dev, lit) in enumerate((("房间 33", "串口", False), ("房间 34", "时钟芯片", False), ("房间 36", "edu 卡", True))):
    y = 112 + i * 124
    f.rect(40, y, 210, 104, WHITE, ORANGE, rx=8, shadow=True)
    f.text(56, y + 26, name, 15, ORANGE, bold=True)
    f.text(56, y + 48, dev, 14)
    f.person(95, y + 68, ORANGE, 0.65)
    bell(200, y + 72, lit)
    f.line([(250, y + 60), (300, y + 60), (300, 290), (400, 290)], RED if lit else LINE, 3 if lit else 2, head=lit)

f.panel(402, 130, 320, 320, "总机（GIC）", ORANGE)
f.text(562, 186, "一排指示灯，每个房间号一盏", 13, SOFT, "middle")
for r in range(3):
    for c in range(6):
        n = 30 + r * 6 + c
        on = n == 36
        f.circle(437 + c * 50, 214 + r * 48, 12, RED if on else PALE[GRAY], None if on else GRAY)
        f.text(437 + c * 50, 242 + r * 48, str(n), 12, RED if on else SOFT, "middle", mono=True)
f.text(562, 378, "记下谁在响，按急缓排队", 14, INK, "middle")
f.text(562, 404, "挑一个服务员通知他", 14, INK, "middle")
f.text(562, 430, "同一盏灯，处理完才能再派", 14, INK, "middle")

f.arrow(724, 220, 830, 190, ORANGE, "拍肩膀")
f.panel(832, 110, 328, 176, "服务员 CPU 0", BLUE)
f.person(884, 178, PURPLE, 1.0)
f.box(940, 156, 196, 40, "放下手里的活", GOLD, size=14)
f.box(940, 204, 196, 40, "问总机：几号房？", ORANGE, size=14)
f.text(996, 270, "查「分机号本」→ 处理", 14, INK, "middle")
f.panel(832, 302, 328, 148, "服务员 CPU 1", BLUE)
f.person(884, 370, BLUE, 1.0)
f.text(940, 376, "继续做自己的事", 14, SOFT)
f.text(940, 402, "一次中断只交给一个人", 14, SOFT)

f.footer("按铃代替敲门查房：没事时没人花力气；接铃要快，费时的活记下来交给别人做")
f.save(__file__, "ch22_desk")
