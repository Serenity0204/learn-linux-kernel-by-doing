from _common import *

f = Fig(1200, 540, "kdump 的一生：前两步在风平浪静时做", "从左到右是时间；上面一行是原内核，下面一行是捕获内核")
f.line([(60, 260), (1140, 260)], INK, 2.5, head=True)
f.text(1140, 244, "时间", 13, SOFT, "end")
steps = [
    (60, "① 开机", "crashkernel=128M", "划出一块内存，原内核从此不碰", PURPLE),
    (275, "② 装载", "kexec -p 或系统调用", "内核和 initrd 复制进预留区", PURPLE),
    (490, "③ 崩溃", "panic / oops", "停住其他 CPU，存各自的寄存器", RED),
    (705, "④ 跳转", "不经过固件", "直接进入捕获内核入口", ORANGE),
    (920, "⑤ 存盘", "读 /proc/vmcore", "写到磁盘或网络，然后重启", GREEN),
]
for i, (x, head, sub, note, c) in enumerate(steps):
    f.circle(x + 100, 260, 9, c)
    up = i < 3
    y = 112 if up else 300
    f.line([(x + 100, 260), (x + 100, 222 if up else 298)], c, 1.6)
    f.box(x, y, 208, 74, head, c, sub, 16, bold=True)
    f.text(x + 104, y + 98, note, 13, SOFT, "middle", fit=212)

f.rect(60, 420, 1080, 34, PALE[GRAY], rx=6)
f.rect(200, 420, 150, 34, PALE[GREEN], GREEN, rx=6)
f.text(275, 442, "预留区", 14, INK, "middle")
f.text(720, 442, "原内核的内存：崩溃后捕获内核只读它，不使用它", 14, INK, "middle")
f.footer("捕获内核只活在预留区里，所以旧内存还是出事那一刻的样子")
f.save(__file__, "ch26_timeline")
