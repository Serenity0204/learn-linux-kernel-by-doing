import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../../../../tools"))
from draw import *

f = Fig(1200, 620, "write() 返回了，数据在哪里？", "ext4 默认的 data=ordered 模式")

f.text(32, 118, "不调 fsync", 16, bold=True)
f.arrow(40, 190, 1165, 190, GRAY)
for x, t, a, b, c in [(60, "0 秒", "write() 返回", "只在页缓存，脏", RED),
                      (330, "每 5 秒", "回写线程醒来", "挑够老的脏页写", PURPLE),
                      (620, "约 30 秒后", "数据过期，写盘", "dirty_expire_centisecs", ORANGE),
                      (930, "提交之后", "元数据进了日志", "这时掉电才不丢", GREEN)]:
    f.circle(x, 190, 8, c)
    f.text(x - 8, 166, t, 13, SOFT)
    f.text(x - 8, 222, a, 15, c, bold=True)
    f.text(x - 8, 245, b, 13, SOFT)
f.rect(60, 262, 870, 14, PALE[RED], RED, rx=4)
f.text(495, 298, "这段时间掉电：数据可能丢", 14, RED, "middle")

f.text(32, 350, "调 fsync(fd)：当场按顺序做完，做完才返回", 16, bold=True)
x = 32
for n, a, b, c in [("1", "写数据页", "到数据区，等完成", ORANGE), ("2", "写日志内容", "描述块、元数据副本", PURPLE),
                   ("3", "冲刷盘缓存", "PREFLUSH", RED), ("4", "写提交块", "FUA：落盘才算完", GREEN),
                   ("5", "fsync 返回", "写错过就返回错误", BLUE)]:
    f.box(x, 372, 200, 86, a, c, b)
    f.circle(x + 6, 376, 14, c, label=n, size=13)
    if n != "5":
        f.arrow(x + 200, 415, x + 232, 415, INK)
    x += 233
f.text(600, 500, "盘里面还有一层易失缓存：第 3、4 步保证提交块不会跑到它所描述的内容前面", 14, SOFT, "middle")

f.footer("write() 只保证别的进程读得到；fsync() 返回成功才保证掉电后还在")
f.save(__file__, "ch27_fsync")
