import _common  # noqa: F401  (puts tools/ on the path)
from draw import *

f = Fig(1200, 600, "等餐的四种办法，就是等数据的四种办法", "同一家美食街：差别在于「等的时候你在干什么」")


def shop(x, y, name, color=PURPLE, w=150):
    f.rect(x, y, w, 64, WHITE, color, rx=4)
    for i in range(int(w // 25)):
        f.raw(f'<path d="M{x+25*i} {y} h25 v10 q-12.5 12 -25 0 z" fill="{color if i % 2 == 0 else PALE[color]}"/>')
    f.text(x + w / 2, y + 48, name, 13, INK, "middle")


def buzzer(x, y, lit):
    f.circle(x, y, 17, RED if lit else "#94A3B8", INK)
    f.circle(x, y, 6, WHITE, INK)
    if lit:
        for dx, dy in ((-30, -14), (30, -14), (0, -31)):
            f.line([(x + dx * 0.7, y + dy * 0.7), (x + dx, y + dy)], RED, 2.5)


xs = [32, 318, 604, 890]
titles = [("守在柜台前", "忙等（busy polling）", RED), ("拿呼叫器坐下", "阻塞（blocking）", GREEN),
          ("一个呼叫器管三家", "poll / epoll", GREEN), ("留电话号码", "信号（SIGIO）", GOLD)]
for x, (a, b, c) in zip(xs, titles):
    f.rect(x, 92, 278, 410, PALE[c], rx=14)
    f.text(x + 139, 122, a, 17, INK, "middle", bold=True)
    f.text(x + 139, 144, b, 13, SOFT, "middle")

# 1: at the counter, asking again and again
shop(96, 170, "面馆")
f.person(130, 300, RED, 1.4)
for i, y in enumerate((262, 296, 330)):
    f.rect(170, y - 20, 108, 28, WHITE, RED, rx=12)
    f.text(224, y - 1, "好了没？", 13, INK, "middle")
f.text(171, 420, "CPU 一直在问", 14, INK, "middle")
f.text(171, 444, "别人用不了这张嘴和腿", 13, SOFT, "middle")

# 2: sitting with a buzzer
shop(382, 170, "面馆")
f.person(424, 298, GREEN, 1.4)
f.rect(392, 362, 70, 12, "#94A3B8", rx=3)
f.line([(400, 374), (400, 396)], GRAY, 5)
f.line([(454, 374), (454, 396)], GRAY, 5)
buzzer(522, 324, True)
f.arrow(505, 244, 521, 284, PURPLE)
f.text(530, 270, "wake_up", 13, PURPLE, mono=True)
f.text(457, 420, "睡着，不占 CPU", 14, INK, "middle")
f.text(457, 444, "菜好了，呼叫器一震就起身", 13, SOFT, "middle")

# 3: one buzzer, three shops
for i, n in enumerate(("面馆", "饺子", "奶茶")):
    shop(616 + 86 * i, 170, n, GREEN if i == 1 else PURPLE, 76)
    f.line([(654 + 86 * i, 238), (743, 314)], GREEN if i == 1 else LINE, 2.2, dash=None if i == 1 else "5 5")
buzzer(743, 336, True)
f.person(672, 336, GREEN, 1.3)
f.text(743, 420, "哪家先好就去哪家", 14, INK, "middle")
f.text(743, 444, "醒来后问一圈：谁好了？", 13, SOFT, "middle")

# 4: leave a phone number
shop(954, 170, "面馆")
f.person(940, 330, GOLD, 1.3)
f.rect(996, 314, 30, 54, INK, rx=6)
f.rect(1000, 320, 22, 36, PALE[GOLD], rx=2)
f.arrow(1040, 244, 1020, 304, GOLD)
f.text(1048, 278, "来电！", 14, GOLD, bold=True)
for k, s in enumerate(("逛书店", "正在忙别的")):
    f.text(1096, 340 + 22 * k, s, 13, SOFT, "middle")
f.text(1029, 420, "先去做别的事", 14, INK, "middle")
f.text(1029, 444, "电话随时打断你", 13, SOFT, "middle")

f.footer("等待不该烧 CPU：让出座位，并确保「做好了」的那一刻有人能叫到你")
f.save(__file__, "ch08_pager")
