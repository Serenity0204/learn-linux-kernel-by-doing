import os
import sys
d = os.path.abspath(__file__)
while not os.path.isdir(os.path.join(d, "tools")):
    d = os.path.dirname(d)
sys.path.insert(0, os.path.join(d, "tools"))
from draw import *
f = Fig(1200, 700, "故障从哪一层注进去，就考哪一层", "20 个故障注入场景：左边是一条请求走过的路，右边是在那一段动手脚的办法")

layers = [("应用：dd、cp、fio", BLUE), ("块层：blk-mq", GRAY), ("驱动：queue_rq", PURPLE),
          ("门铃与寄存器", PURPLE), ("控制器", ORANGE), ("完成：CQ 与中断", ORANGE), ("超时与重置", RED)]
faults = [("fio 校验、ext4 在上面跑着时丢命令", "检查：数据一个字节不差，或者明确报错"),
          ("fail_make_request", "错误在块层就返回，驱动看不到"),
          ("drop：命令不进 SQ", "单条、四个进程并发、轮询队列、解绑途中、永远丢"),
          ("inject=noready、badasq、nodb、noiodb", "启用失败、队列地址错、门铃丢失"),
          ("inject=gone、debugfs gone", "加载时或运行中“设备没了”"),
          ("noirq、fail_io_timeout", "中断丢了；完成项被扔掉"),
          ("admin 命令超时时 I/O 在途", "两条超时路径撞在一起")]
for i, ((name, c), (how, what)) in enumerate(zip(layers, faults)):
    y = 92 + 74 * i
    f.box(40, y, 300, 56, name, c, size=15, bold=True)
    if i < 5:
        f.arrow(190, y + 58, 190, y + 72, GRAY)
    f.line([(560, y + 28), (346, y + 28)], RED, head=True, dash="6 4")
    f.rect(566, y, 594, 56, WHITE, RED, rx=8, sw=1.4)
    f.text(582, y + 24, how, 15, INK, bold=True, fit=566)
    f.text(582, y + 45, what, 13, SOFT, fit=566)

f.footer("恢复代码平时不会执行：不主动去弄坏，就不知道它是不是好的")
f.save(__file__, "faults")
